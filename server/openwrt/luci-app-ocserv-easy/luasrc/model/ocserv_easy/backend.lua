-- SPDX-License-Identifier: GPL-3.0-or-later
-- Management use cases: authorize revisions and compose explicit query/runtime/transaction boundaries.
local uci = require "luci.model.uci"
local logic = require "ocserv.logic"
logic.require(logic.settings_contract==7,"interface_mismatch")
local access_proxy = require "ocserv.access_proxy"
local guard = require "luci.model.ocserv_easy.guard"
local run = require("ocserv.process").run
local storage = require "ocserv.storage"
local configuration = require "luci.model.ocserv_easy.configuration"
local query_cache = require "luci.model.ocserv_easy.query_cache"
local proxy = require "luci.model.ocserv_easy.proxy"
local distribution = require "luci.model.ocserv_easy.client_distribution"
local reader = require "luci.model.ocserv_easy.state_reader"
local service = require "luci.model.ocserv_easy.service_runtime"
local transactions = require "luci.model.ocserv_easy.service_transaction"
local read = storage.read
local occtl = "/usr/bin/occtl"
local M = {status=reader.status,summary=reader.summary,data=reader.data,client_status=reader.client_status}

local change_user=require("luci.model.ocserv_easy.account_action").new({
    running=service.running,capabilities=service.capabilities,transaction=transactions.transaction,commit=transactions.commit})
local apply_settings=require("luci.model.ocserv_easy.settings_action").new({
    running=service.running,transaction=transactions.transaction,commit=transactions.commit,commit_firewall=transactions.commit_firewall,
    reload_firewall=service.reload_firewall,initcerts=service.initcerts,restart=service.restart,wait_running=service.wait_running,wait_proxy=service.wait_proxy})
local function connect_proxy(s,name)
    logic.require(not guard.active(),"guard_settings_locked")
    logic.require(service.running() and (s.config.auth or "plain")=="plain" and s.config.proxy_arp~="1","guard_requires_routed_vpn")
    local changes=s.cursor:changes(name)
    logic.require(not changes or not next(changes[name] or changes),"pending_changes")
    local settings=logic.settings(s.config,s.dns,s.routes)
    local values=logic.validate_settings(settings)
    for line in (s.extra.."\n"):gmatch("([^\n]*)\n") do
        logic.require(not line:match("^%s*device%s*="),"custom_override")
    end
    local path="/etc/"..name.."/ucode/hijack.ut"
    local before=read(path); local after=proxy.ingress(before)
    local pool=values.ipaddr.."/"..logic.prefix(values.netmask)
    local changed=proxy.connect(s.cursor,name,pool,values.ip6addr,true)
    if not changed and before==after then
        -- A startup event can arrive before service_started finishes generating
        -- rules. Wait without another restart when the configuration is current.
        return proxy.ready(name,true) and {effect="unchanged",proxy=name} or false
    end
    s.proxy_raw=read("/etc/config/"..name)
    logic.require(s.proxy_raw,"write_failed")
    return transactions.transaction(s,true,function()
        proxy.connect(s.cursor,name,pool,values.ip6addr)
        require("luci.model.ocserv_easy.guard_log").add("proxy_connect","start",name)
        storage.keep("/etc/ocserv/easy-backup/"..name..".uci",s.proxy_raw)
        storage.keep("/etc/ocserv/easy-backup/"..name.."-hijack.ut",before)
        if changed then
            logic.require(s.cursor:commit(name),"write_failed")
            configuration.replace(s.journal,name,s.proxy_raw,read(s.stage.."/"..name))
        end
        configuration.replace(s.journal,name.."_template",before,after)
        configuration.mark_proxy(s.journal,name)
        logic.require(run({"/etc/init.d/"..name,"restart"},90)==0,"guard_proxy_failed")
        service.wait_proxy(name,true,"guard_proxy_failed")
        return {effect="proxy_connected",proxy=name}
    end,false,name)
end
function M.sync_proxy()
    -- Root-only lifecycle hook; do not change another editor's staged settings.
    local lease=require "luci.model.ocserv_easy.lease"
    local lock,code=lease.acquire()
    if not lock and code=="busy" then return false end
    logic.require(lock,code)
    local ok,result=pcall(function()
        if not service.running() or guard.active() then return {effect="unchanged"} end
        transactions.recover_locked(false)
        local s=reader.snapshot()
        if (s.config.auth or "plain")~="plain" or s.config.proxy_arp=="1" then return {effect="unchanged"} end
        if s.config.account_policy=="1" and s.config.proxy_mode=="gateway" then return {effect="unchanged"} end
        local selected=proxy.select(s.cursor)
        if s.config.account_policy=="1" then
            local settings=logic.settings(s.config,s.dns,s.routes)
            local plan=access_proxy.plan(s.cursor,settings,read)
            logic.require(plan and selected==plan.name,"access_requires_proxy")
            logic.require(access_proxy.matches(s.cursor,plan),"access_proxy_acl_conflict")
            return proxy.ready(selected,true) and {effect="unchanged",proxy=selected} or false
        end
        if not selected then return {effect="unchanged"} end
        logic.require(proxy.supports(selected),"guard_proxy_unsupported")
        if not proxy.needs_ingress(selected) then return {effect="unchanged"} end
        local detected,name=pcall(proxy.detect,s.cursor)
        if not detected then
            -- Enabled but not running yet is transient, not successful sync.
            if type(name)=="table" and name.code=="guard_requires_proxy" then return false end
            error(name,0)
        end
        -- Do not require existing hijack rules before enabling proxy/DNS ingress:
        -- a running core with proxy.enabled=0 has no nft table to wait for.
        logic.require(logic.supported_version(service.version(true)),"upgrade_required")
        local changes=s.cursor:changes("ocserv")
        logic.require(not changes or not next(changes.ocserv or changes),"pending_changes")
        return connect_proxy(s,name)
    end)
    lease.release(lock)
    if not ok then error(result,0) end
    return result
end
function M.proxy_status()
    local c=uci.cursor()
    if c:get("ocserv","config","account_policy")=="1" and c:get("ocserv","config","proxy_mode")=="gateway" then
        return {mode="gateway",proxy="gateway",gateway=c:get("ocserv","config","proxy_gateway"),dns=c:get("ocserv","config","proxy_dns")}
    end
    local name=proxy.select(c)
    logic.require(name,"guard_requires_proxy")
    local result=proxy.diagnostics(c,name)
    result.proxy=name
    return result
end
function M.action(request,admin)
    logic.require(type(request)=="table" and type(request.action)=="string","bad_request")
    local lease=require "luci.model.ocserv_easy.lease"
    local lock,code=lease.acquire()
    logic.require(lock,code)
    local ok,result=pcall(function()
        transactions.recover_locked(false)
        local s=reader.snapshot()
        logic.require(request.revision==s.revision,"stale_revision")
        local current_version=service.version(true)
        logic.require(current_version~="unknown","version_unavailable")
        logic.require(logic.supported_version(current_version),"upgrade_required")
        -- Pending UCI deltas from another editor must be reviewed there first.
        for _,package in ipairs((request.action=="settings" or request.action=="settings_plan") and require("ocserv.proxy_registry").packages() or {"ocserv"}) do
            local changes=s.cursor:changes(package)
            logic.require(not changes or not next(changes[package] or changes),"pending_changes")
        end
        if request.action=="save_user" or request.action=="delete_user" then return change_user(s,request) end
        if request.action=="guard" then return guard.begin(request.command,admin,request.token) end
        if request.action=="initcerts" then service.initcerts(); return {effect="certificates_initialized"} end
        if request.action=="client_profile" then
            local server,cert_mode,platform=distribution.validate(s,reader.rendered(s),request.server,request.cert_mode,request.platform)
            if server==(s.config.easy_public_url or "") and cert_mode==(s.config.easy_cert_mode or "pin") and platform==(s.config.easy_client_platform or "windows") then return {effect="unchanged"} end
            return transactions.transaction(s,service.running(),function()
                logic.require(s.cursor:set("ocserv","config","easy_public_url",server),"write_failed")
                logic.require(s.cursor:set("ocserv","config","easy_cert_mode",cert_mode),"write_failed")
                logic.require(s.cursor:set("ocserv","config","easy_client_platform",platform),"write_failed")
                transactions.commit(s)
                return {effect="profile_settings_saved"}
            end)
        end
        if request.action=="settings" or request.action=="settings_plan" then
            logic.require(not guard.active(),"guard_settings_locked")
            return apply_settings(s,request)
        end
        if request.action=="disconnect" then
            logic.require(type(request.id)=="string" and request.id:match("^%d+$") and tonumber(request.id)>0 and tonumber(request.id)<=2147483647,"bad_request")
            query_cache.invalidate("online")
            local code,output=run({occtl,"disconnect","id",request.id},5)
            logic.require(code==0 and not output:lower():find("could not",1,true),"disconnect_failed")
            return {effect="disconnected"}
        end
        if request.action=="service" then
            local command=request.command
            logic.require(command=="start" or command=="stop" or command=="restart" or command=="enable" or command=="disable","bad_action")
            if service.running() and (command=="stop" or command=="restart") then logic.require(request.allow_restart==true,"restart_confirmation_required") end
            if command=="start" or command=="restart" then service.initcerts() end
            if command=="start" or command=="stop" or command=="restart" then query_cache.invalidate("online") end
            logic.require(run({"/etc/init.d/ocserv",command},15)==0,"service_failed")
            if command=="start" or command=="restart" then service.wait_running(true,"service_failed")
            elseif command=="stop" then service.wait_running(false,"service_failed") end
            return {effect="service_changed"}
        end
        logic.fail("bad_action")
    end)
    if ok and result and (result.effect=="guard_queued" or result.effect=="guard_restoring") then
        query_cache.invalidate("online")
    end
    lease.release(lock)
    if not ok then error(result,0) end
    return result
end
function M.account_cli(name,password,mode)
    logic.require(logic.username(name),"invalid_username")
    logic.require(logic.password(password),"invalid_password")
    local s=reader.snapshot()
    local target
    for _,user in ipairs(s.users) do if user.name==name then logic.require(not target,"duplicate_user"); target=user end end
    return M.action({action="save_user",revision=s.revision,id=target and target.id or "",name=name,
        group=target and target.group or "*",enabled=not target or type(target.password)~="string" or target.password:sub(1,1)~="!",
        access=mode or target and target.access or "direct",password=password})
end
function M.recover(boot)
    if not configuration.pending() then return true end
    local lease=require "luci.model.ocserv_easy.lease"
    local lock,code=lease.acquire()
    if not lock and code=="busy" then return false end
    logic.require(lock,code)
    local ok,result=pcall(transactions.recover_locked,boot)
    lease.release(lock)
    if not ok then error(result,0) end
    return true
end
function M.export(kind,url,platform)
    local s=reader.snapshot()
    return distribution.export(s,reader.rendered(s),kind,url,platform)
end
return M

-- SPDX-License-Identifier: GPL-3.0-or-later
local nixio = require "nixio"
local fs = require "nixio.fs"
local uci = require "luci.model.uci"
local logic = require "ocserv.logic"
logic.require(logic.settings_contract==6,"interface_mismatch")
local access=require "ocserv.access"
local access_proxy=require "ocserv.access_proxy"
local guard = require "luci.model.ocserv_easy.guard"
local run = require("ocserv.process").run
local storage = require "ocserv.storage"
local configuration = require "luci.model.ocserv_easy.configuration"
local query_cache = require "luci.model.ocserv_easy.query_cache"
local proxy = require "luci.model.ocserv_easy.proxy"
local client_profile = require "luci.model.ocserv_easy.client_profile"
local distribution = require "luci.model.ocserv_easy.client_distribution"
local online_query = require "luci.model.ocserv_easy.online_query"
local read, directory = storage.read, storage.directory
local M = {}
local config_path="/etc/config/ocserv"
local template_path="/etc/ocserv/ocserv.conf.template"
local local_path="/etc/ocserv/ocserv.conf.local"
local passwd_path="/var/etc/ocpasswd"
local firewall_path="/etc/config/firewall"
local occtl="/usr/bin/occtl"

local function version(fresh)
    if not fresh then
        return query_cache.get("version",query_cache.identity("/usr/sbin/ocserv"),300,function()
            local value=version(true)
            return {version=value,cacheable=value~="unknown"}
        end).version
    end
    local code,output=run({"/usr/sbin/ocserv","--version"},2)
    return code==0 and output:match("OpenConnect VPN Server%s+([^%s]+)") or "unknown"
end
local function running()
    local pid=(read("/var/run/ocserv.pid",64) or ""):match("^%s*(%d+)%s*$")
    if not pid then return false end
    -- ocserv rewrites argv to "ocserv-main"; /proc/PID/exe still identifies it.
    local executable=fs.readlink("/proc/"..pid.."/exe")
    return executable=="/usr/sbin/ocserv" or executable=="/usr/sbin/ocserv (deleted)"
end
local function capabilities()
    return query_cache.get("capabilities",query_cache.identity(occtl),300,function()
        local code,help=run({occtl,"--help"},1)
        -- Some occtl releases print only switches for --help; command help is separate.
        if not help:find("terminate user",1,true) then
            local commands; code,commands=run({occtl,"help"},1); help=help..commands
        end
        local terminate=help:find("terminate user",1,true)~=nil
        -- A temporary process failure is not evidence of an unsupported server.
        return {terminate=terminate,cacheable=terminate or code==0}
    end)
end
local function snapshot()
    local raw=read(config_path) or ""
    local firewall_raw=read(firewall_path)
    local c=uci.cursor()
    logic.require(c:load("ocserv") and c:get("ocserv","config")=="ocserv","unknown_schema")
    local firewall_loaded=c:load("firewall") == true
    local users,dns,routes={},{},{}
    c:foreach("ocserv","ocservusers",function(s) users[#users+1]={id=s[".name"],name=s.name,group=s.group,password=s.password,access=s.access or "direct"} end)
    c:foreach("ocserv","dns",function(s) dns[#dns+1]={id=s[".name"],ip=s.ip} end)
    c:foreach("ocserv","routes",function(s) routes[#routes+1]={id=s[".name"],ip=s.ip,netmask=s.netmask} end)
    local config=c:get_all("ocserv","config")
    -- LuCI reads can overlap a commit (including an editor outside our lease).
    -- Never attach a newer file revision to fields loaded from older contents.
    logic.require(raw==(read(config_path) or "") and firewall_raw==read(firewall_path),"stale_revision")
    local template=read(template_path) or ""
    local extra=read(local_path) or ""
    return {cursor=c,config=config,users=users,dns=dns,routes=routes,raw=raw,
        firewall_loaded=firewall_loaded,firewall_raw=firewall_raw,template=template,extra=extra,
        revision=logic.revision(raw,"\0",firewall_raw or "","\0",template,"\0",extra)}
end
local function rendered(s)
    return logic.render(s.template,s.extra,s.config,s.dns,s.routes,
        {domain=s.cursor:get_first("dhcp","dnsmasq","domain","")})
end
function M.status(fresh) return online_query.status(running(),fresh,false) end
function M.summary()
    local result=online_query.status(running(),false,true)
    result.online=nil
    return result
end
function M.data(admin,permissions)
    local s=snapshot(); local state=M.summary()
    state.version=version()
    state.api_version=7
    state.ui_version=require("luci.model.ocserv_easy.package_version").read()
    state.permissions=permissions or {write=true,settings=true,guard=true}
    state.supported=logic.supported_version(state.version)
    state.capabilities=capabilities()
    state.revision=s.revision
    state.firewall_sync=s.firewall_loaded and s.firewall_raw~=nil
    state.users=logic.public_users(s.users)
    state.settings=logic.settings(s.config,s.dns,s.routes)
    state.transport={mptcp_kernel=require("ocserv.transport").mptcp_kernel(read("/proc/sys/net/mptcp/enabled",16))}
    state.settings_supported=(s.config.auth or "plain")=="plain" and s.config.proxy_arp~="1"
    state.autostart=run({"/etc/init.d/ocserv","enabled"},1)==0
    state.installation_pending=fs.access("/etc/ocserv/easy-install-pending")==true
    state.client_profile={cert_mode=s.config.easy_cert_mode or "pin",platform=s.config.easy_client_platform or "windows"}
    state.client_targets=client_profile.targets()
    state.guard=guard.status(admin,false)
    return state
end
-- Slow, optional capabilities never prevent reading the saved configuration.
function M.client_status()
    local s=snapshot()
    local ok,value=pcall(rendered,s)
    local trust,ready=distribution.status(s,ok and value or nil)
    if not ok then
        local code=type(value)=="table" and value.code or "invalid_settings"
        for _,mode in ipairs({"pin","profile","address"}) do trust[mode]={available=false,error=code} end
    end
    return {api_version=7,revision=s.revision,client_trust=trust,certificates_ready=ready}
end
local function commit(s)
    logic.require(s.cursor:commit("ocserv"),"write_failed")
    local candidate=read(s.stage.."/ocserv")
    logic.require(candidate,"write_failed")
    configuration.replace(s.journal,"ocserv",s.raw,candidate)
end
local function commit_firewall(s)
    logic.require(s.firewall_loaded and s.firewall_raw~=nil,"firewall_unavailable")
    logic.require(s.cursor:commit("firewall"),"write_failed")
    local candidate=read(s.stage.."/firewall")
    logic.require(candidate,"write_failed")
    configuration.replace(s.journal,"firewall",s.firewall_raw,candidate)
end
local function backup(s,old_passwd,include_firewall)
    local path="/etc/ocserv/easy-backup"
    directory(path)
    storage.keep(path.."/ocserv.uci",s.raw)
    storage.keep(path.."/ocserv.conf.template",s.template)
    storage.keep(path.."/ocserv.conf.local",s.extra)
    if old_passwd then storage.keep(path.."/ocpasswd",old_passwd) end
    if include_firewall and s.firewall_raw then storage.keep(path.."/firewall.uci",s.firewall_raw) end
end
local function reload_firewall(mark)
    mark()
    logic.require(run({"/sbin/fw4","check"},10)==0,"firewall_check_failed")
    logic.require(run({"/etc/init.d/firewall","reload"},20)==0,"firewall_reload_failed")
end
local wait_running
local function wait_proxy(name,managed,code)
    for _=1,30 do if proxy.ready(name,managed) then return end nixio.poll({},1000) end
    logic.fail(code)
end
local function recover_locked(boot)
    local state=configuration.restore(boot)
    if not state then return end
    if not boot and (state.service or state.access) then query_cache.invalidate("online") end
    if not boot and state.access then
        logic.require(run({"/etc/init.d/ocserv","stop"},15)==0,"rollback_failed")
        wait_running(false,"rollback_failed")
        require("ocserv.access_runtime").prepare()
    end
    if not boot and state.firewall then
        logic.require(run({"/sbin/fw4","check"},10)==0,"rollback_failed")
        logic.require(run({"/etc/init.d/firewall","reload"},20)==0,"rollback_failed")
    end
    if not boot and state.proxy then
        logic.require(run({"/etc/init.d/"..state.proxy,"restart"},90)==0,"rollback_failed")
        if uci.cursor():get(state.proxy,"config",require("ocserv.proxy_registry").get(state.proxy).option)=="1" then
            wait_proxy(state.proxy,false,"rollback_failed")
        end
    end
    if not boot and state.service then
        logic.require(run({"/etc/init.d/ocserv",state.was_running and "restart" or "stop"},15)==0,"rollback_failed")
        wait_running(state.was_running,"rollback_failed")
    end
    configuration.finish()
end
local function transaction(s,was_running,operation,include_firewall,proxy_name)
    s.old_passwd=read(passwd_path)
    backup(s,s.old_passwd,include_firewall)
    local files={ocserv=s.raw}
    if include_firewall then files.firewall=s.firewall_raw end
    if proxy_name then files[proxy_name]=s.proxy_raw end
    return configuration.with_stage(files,function(cursor,stage)
        s.cursor,s.stage=cursor,stage
        s.journal=configuration.begin(was_running)
        local function mark_service()
            configuration.mark(s.journal,"service")
            query_cache.invalidate("online")
        end
        local function mark_firewall() configuration.mark(s.journal,"firewall") end
        local ok,result=pcall(operation,mark_service,mark_firewall)
        if not ok then
            -- Recovery uses durable snapshots, never the disposable UCI cursor.
            local restored=pcall(recover_locked,false)
            if not restored then logic.fail("rollback_failed") end
            error(result,0)
        end
        configuration.finish()
        return result
    end)
end
wait_running=function(expected,code)
    -- procd may return before the daemon writes its pidfile.
    for _=1,30 do if running()==expected then return end nixio.poll({},100) end
    logic.fail(code)
end
local function initcerts()
    -- First-time RSA generation on routers can exceed a normal service timeout.
    logic.require(run({"/etc/init.d/ocserv","initcerts"},90)==0,"certificate_init_failed")
end
local function restart(mark)
    mark()
    logic.require(run({"/etc/init.d/ocserv","restart"},15)==0,"restart_failed")
    wait_running(true,"restart_failed")
end
local change_user=require("luci.model.ocserv_easy.account_action").new({
    running=running,capabilities=capabilities,transaction=transaction,commit=commit})
local apply_settings=require("luci.model.ocserv_easy.settings_action").new({
    running=running,transaction=transaction,commit=commit,commit_firewall=commit_firewall,
    reload_firewall=reload_firewall,initcerts=initcerts,restart=restart,wait_running=wait_running,wait_proxy=wait_proxy})
local function connect_proxy(s,name)
    logic.require(not guard.active(),"guard_settings_locked")
    logic.require(running() and (s.config.auth or "plain")=="plain" and s.config.proxy_arp~="1","guard_requires_routed_vpn")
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
    return transaction(s,true,function()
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
        wait_proxy(name,true,"guard_proxy_failed")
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
        if not running() or guard.active() then return {effect="unchanged"} end
        recover_locked(false)
        local s=snapshot()
        if (s.config.auth or "plain")~="plain" or s.config.proxy_arp=="1" then return {effect="unchanged"} end
        if s.config.account_policy=="1" and s.config.proxy_mode=="gateway" then return {effect="unchanged"} end
        local selected=proxy.select(s.cursor)
        if s.config.account_policy=="1" then
            local settings=logic.settings(s.config,s.dns,s.routes)
            local plan=access_proxy.plan(s.cursor,settings,read)
            if settings.proxy_mode=="gateway" then return {effect="unchanged"} end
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
        logic.require(logic.supported_version(version(true)),"upgrade_required")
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
        recover_locked(false)
        local s=snapshot()
        logic.require(request.revision==s.revision,"stale_revision")
        local current_version=version(true)
        logic.require(current_version~="unknown","version_unavailable")
        logic.require(logic.supported_version(current_version),"upgrade_required")
        -- Pending UCI deltas from another editor must be reviewed there first.
        for _,package in ipairs((request.action=="settings" or request.action=="settings_plan") and require("ocserv.proxy_registry").packages() or {"ocserv"}) do
            local changes=s.cursor:changes(package)
            logic.require(not changes or not next(changes[package] or changes),"pending_changes")
        end
        if request.action=="save_user" or request.action=="delete_user" then return change_user(s,request) end
        if request.action=="guard" then return guard.begin(request.command,admin,request.token) end
        if request.action=="initcerts" then initcerts(); return {effect="certificates_initialized"} end
        if request.action=="client_profile" then
            local server,cert_mode,platform=distribution.validate(s,rendered(s),request.server,request.cert_mode,request.platform)
            if server==(s.config.easy_public_url or "") and cert_mode==(s.config.easy_cert_mode or "pin") and platform==(s.config.easy_client_platform or "windows") then return {effect="unchanged"} end
            return transaction(s,running(),function()
                logic.require(s.cursor:set("ocserv","config","easy_public_url",server),"write_failed")
                logic.require(s.cursor:set("ocserv","config","easy_cert_mode",cert_mode),"write_failed")
                logic.require(s.cursor:set("ocserv","config","easy_client_platform",platform),"write_failed")
                commit(s)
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
            if running() and (command=="stop" or command=="restart") then logic.require(request.allow_restart==true,"restart_confirmation_required") end
            if command=="start" or command=="restart" then initcerts() end
            if command=="start" or command=="stop" or command=="restart" then query_cache.invalidate("online") end
            logic.require(run({"/etc/init.d/ocserv",command},15)==0,"service_failed")
            if command=="start" or command=="restart" then wait_running(true,"service_failed")
            elseif command=="stop" then wait_running(false,"service_failed") end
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
    local s=snapshot()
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
    local ok,result=pcall(recover_locked,boot)
    lease.release(lock)
    if not ok then error(result,0) end
    return true
end
function M.export(kind,url,platform)
    local s=snapshot()
    return distribution.export(s,rendered(s),kind,url,platform)
end
return M

-- SPDX-License-Identifier: GPL-3.0-or-later
local nixio = require "nixio"
local fs = require "nixio.fs"
local uci = require "luci.model.uci"
local logic = require "ocserv.logic"
logic.require(logic.settings_contract==4,"interface_mismatch")
local access=require "ocserv.access"
local access_proxy=require "ocserv.access_proxy"
local guard = require "luci.model.ocserv_easy.guard"
local firewall = require "luci.model.ocserv_easy.firewall"
local run = require("ocserv.process").run
local storage = require "ocserv.storage"
local configuration = require "luci.model.ocserv_easy.configuration"
local query_cache = require "luci.model.ocserv_easy.query_cache"
local proxy = require "luci.model.ocserv_easy.proxy"
local sessions = require "luci.model.ocserv_easy.occtl"
local runtime = require "ocserv.runtime"
local client_profile = require "luci.model.ocserv_easy.client_profile"
local distribution = require "luci.model.ocserv_easy.client_distribution"
local online_query = require "luci.model.ocserv_easy.online_query"
local read, atomic, directory, random_bytes = storage.read, storage.atomic, storage.directory, storage.random
local M = {}
local config_path="/etc/config/ocserv"
local template_path="/etc/ocserv/ocserv.conf.template"
local local_path="/etc/ocserv/ocserv.conf.local"
local passwd_path="/var/etc/ocpasswd"
local runtime_path="/var/etc/ocserv.conf"
local firewall_path="/etc/config/firewall"
local work="/var/run/ocserv-easy"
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
    c:foreach("ocserv","ocservusers",function(s) users[#users+1]={id=s[".name"],name=s.name,group=s.group,password=s.password,access=access.mode(s.access)} end)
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
    state.api_version=6
    state.ui_version=require("luci.model.ocserv_easy.package_version").read()
    state.permissions=permissions or {write=true,settings=true,guard=true}
    state.supported=logic.supported_version(state.version)
    state.capabilities=capabilities()
    state.revision=s.revision
    state.firewall_sync=s.firewall_loaded and s.firewall_raw~=nil
    state.users=logic.public_users(s.users)
    state.settings=logic.settings(s.config,s.dns,s.routes)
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
    return {api_version=6,revision=s.revision,client_trust=trust,certificates_ready=ready}
end
local function hash_password(password)
    local alphabet="./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
    local bytes=random_bytes(16); local salt={}
    for i=1,16 do local p=bytes:byte(i)%64+1; salt[i]=alphabet:sub(p,p) end
    local hashed=nixio.crypt(password,"$6$"..table.concat(salt).."$")
    logic.require(type(hashed)=="string" and hashed:match("^%$6%$[^$]+%$[./A-Za-z0-9]+$"),"hash_failed")
    return hashed
end
local function write_users(s,users)
    local keep={}
    for _,user in ipairs(users) do
        local id=user.id
        if not id then id=s.cursor:add("ocserv","ocservusers"); logic.require(id,"write_failed") end
        keep[id]=true
        if user.name then
            logic.require(s.cursor:set("ocserv",id,"name",user.name),"write_failed")
            logic.require(s.cursor:set("ocserv",id,"group",user.group or "*"),"write_failed")
            logic.require(s.cursor:set("ocserv",id,"password",user.password),"write_failed")
            logic.require(s.cursor:set("ocserv",id,"access",access.mode(user.access)),"write_failed")
        end
    end
    for _,user in ipairs(s.users) do if not keep[user.id] then logic.require(s.cursor:delete("ocserv",user.id),"write_failed") end end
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
local function change_user(s,request)
    logic.require((s.config.auth or "plain")=="plain","plain_auth_required")
    local was_running=running()
    if was_running then logic.require(logic.standard_auth(read(runtime_path) or ""),"custom_auth_file") end
    local users,revoke=logic.change_user(s.users,request,hash_password)
    if logic.equal(users,s.users) then return {effect="unchanged"} end
    if was_running and revoke then logic.require(capabilities().terminate,"upgrade_required") end
    return transaction(s,was_running,function(mark)
        write_users(s,users); commit(s)
        if s.config.account_policy=="1" then
            directory(access.directory)
            local settings=logic.settings(s.config,s.dns,s.routes)
            for _,user in ipairs(users) do
                if user.name==request.name then
                local value=access.profile(settings,user,s.dns)
                local path=access.directory.."/"..user.name
                local before=read(path)
                if before~=value then configuration.replace(s.journal,"user_"..user.name,before,value) end
                end
            end
            if revoke then
                -- Revoke is irreversible. A failed transaction must restart the
                -- restored daemon rather than leave old sessions silently gated.
                mark()
                require("ocserv.access_runtime").revoke(revoke)
            end
        end
        if not fs.stat("/var/etc") then logic.require(fs.mkdir("/var/etc","755"),"write_failed") end
        configuration.replace(s.journal,"passwd",s.old_passwd,logic.passwd(users))
        local effect=was_running and "updated_live" or "saved"
        if was_running and revoke then
            mark()
            local code=run({occtl,"terminate","user",revoke},5)
            if code~=0 then
                -- occtl also returns 1 when an offline user has no remaining cookies.
                -- Verify the complete session list before treating that case as success.
                logic.require(sessions.absent(revoke),"terminate_failed")
            end
            effect="terminated"
        end
        return {effect=effect}
    end)
end
local managed={}
for _,key in ipairs({"tcp-port","udp-port","max-clients","max-same-clients","dpd","ipv4-network","ipv4-netmask","ipv6-network","dns","route","auth","compression","predictable-ips","cisco-client-compat","default-domain"}) do managed[key]=true end
for _,key in ipairs({"server-cert","server-key","split-dns","tunnel-all-dns","ping-leases"}) do managed[key]=true end
local function apply_settings(s,request)
    local values,dns,routes=logic.validate_settings(request.settings)
    for line in (s.extra.."\n"):gmatch("([^\n]*)\n") do
        logic.require(not managed[line:match("^%s*([%w-]+)%s*=")],"custom_override")
    end
    local previous=logic.settings(s.config,s.dns,s.routes)
    local proposed=logic.settings(values,dns,routes)
    -- Plan from the same bytes that the durable transaction will compare.
    -- Proxy editors do not share the VPN management lease. Include selection in
    -- the snapshot so switching engines cannot race an account-policy write.
    local proxy_files={}
    for _,name in ipairs(require("ocserv.proxy_registry").names(true)) do
        proxy_files[name]=read("/etc/config/"..name) or false
        s.cursor:unload(name)
        if proxy_files[name] then logic.require(s.cursor:load(name),"access_requires_proxy") end
    end
    local proxy_plan=access_proxy.plan(s.cursor,values,read)
    for name,raw in pairs(proxy_files) do logic.require(raw==(read("/etc/config/"..name) or false),"stale_revision") end
    local proxy_name=proxy_plan and proxy_plan.name
    s.proxy_raw=proxy_name and proxy_files[proxy_name] or nil
    local proxy_changed=not access_proxy.matches(s.cursor,proxy_plan)
    if values.account_policy=="1" then
        logic.require(proxy.select(s.cursor)==proxy_name,"access_requires_proxy")
        require("ocserv.access_runtime").topology(proposed)
    end
    if proxy_plan then logic.require(s.proxy_raw,"access_requires_proxy") end
    local proxy_enabled=proxy_name and s.cursor:get(proxy_name,"config",require("ocserv.proxy_registry").get(proxy_name).option)=="1"
    proposed.easy_public_url=previous.easy_public_url
    local firewall_aligned=s.firewall_loaded and s.firewall_raw~=nil and firewall.matches(s.cursor,previous)
    -- The published address is export metadata, independent of the live listener.
    if logic.equal(previous,proposed) and firewall_aligned and not proxy_changed then
        if values.easy_public_url==previous.easy_public_url then return {effect="unchanged"} end
        return transaction(s,running(),function()
            logic.require(s.cursor:set("ocserv","config","easy_public_url",values.easy_public_url),"write_failed")
            commit(s)
            return {effect="address_saved"}
        end)
    end
    if logic.equal(previous,proposed) and not proxy_changed then
        logic.require(s.firewall_loaded and s.firewall_raw~=nil,"firewall_unavailable")
        return transaction(s,running(),function(_,mark_firewall)
            if values.easy_public_url~=previous.easy_public_url then
                logic.require(s.cursor:set("ocserv","config","easy_public_url",values.easy_public_url),"write_failed")
                commit(s)
            end
            local ok,code=firewall.apply(s.cursor,previous); logic.require(ok,code)
            commit_firewall(s)
            reload_firewall(mark_firewall)
            return {effect="firewall_repaired"}
        end,true)
    end
    local config={}; for key,value in pairs(s.config) do config[key]=value end
    for key,value in pairs(values) do config[key]=value end
    local domain=s.cursor:get_first("dhcp","dnsmasq","domain","")
    local candidate=logic.render(s.template,s.extra,config,dns,routes,{domain=domain})
    logic.require(logic.standard_auth(candidate),"custom_auth_file")
    local was_running=running()
    if was_running then logic.require(request.allow_restart==true,"restart_confirmation_required") end
    initcerts()
    runtime.check(candidate,logic.passwd(s.users),work.."/check")
    logic.require(s.firewall_loaded and s.firewall_raw~=nil,"firewall_unavailable")
    return transaction(s,was_running,function(mark,mark_firewall)
        local account_change=previous.account_policy=="1" or values.account_policy=="1"
        if account_change and was_running then
            mark()
            logic.require(run({"/etc/init.d/ocserv","stop"},15)==0,"service_failed")
            wait_running(false,"service_failed")
        end
        for key,value in pairs(values) do logic.require(s.cursor:set("ocserv","config",key,value),"write_failed") end
        for _,row in ipairs(s.dns) do logic.require(s.cursor:delete("ocserv",row.id),"write_failed") end
        for _,row in ipairs(s.routes) do logic.require(s.cursor:delete("ocserv",row.id),"write_failed") end
        for _,row in ipairs(dns) do
            local id=s.cursor:add("ocserv","dns"); logic.require(id and s.cursor:set("ocserv",id,"ip",row.ip),"write_failed")
        end
        for _,row in ipairs(routes) do
            local id=s.cursor:add("ocserv","routes")
            logic.require(id and s.cursor:set("ocserv",id,"ip",row.ip) and s.cursor:set("ocserv",id,"netmask",row.netmask),"write_failed")
        end
        commit(s)
        if proxy_changed then
            configuration.mark_proxy(s.journal,proxy_name)
            access_proxy.apply(s.cursor,proxy_plan)
            logic.require(s.cursor:commit(proxy_name),"write_failed")
            configuration.replace(s.journal,proxy_name,s.proxy_raw,read(s.stage.."/"..proxy_name))
            if proxy_plan.file then
                configuration.replace(s.journal,proxy_name.."_template",proxy_plan.file.before,proxy_plan.file.after)
            end
        end
        if account_change then
            configuration.mark(s.journal,"access")
            require("ocserv.access_runtime").prepare()
        end
        local ok,code=firewall.apply(s.cursor,values); logic.require(ok,code)
        commit_firewall(s)
        reload_firewall(mark_firewall)
        if proxy_changed then
            logic.require(run({"/etc/init.d/"..proxy_name,"restart"},90)==0,"guard_proxy_failed")
            if proxy_enabled then wait_proxy(proxy_name,values.account_policy=="1","guard_proxy_failed") end
        end
        if was_running then restart(mark) end
        return {effect=was_running and "restarted" or "saved"}
    end,true,proxy_name)
end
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
        local selected=proxy.select(s.cursor)
        if s.config.account_policy=="1" then
            local settings=logic.settings(s.config,s.dns,s.routes)
            local plan=access_proxy.plan(s.cursor,settings,read)
            logic.require(plan and selected==plan.name,"access_requires_proxy")
            logic.require(access_proxy.matches(s.cursor,plan),"access_proxy_acl_conflict")
            return proxy.ready(selected,true) and {effect="unchanged",proxy=selected} or false
        end
        if not selected or selected=="openclash" then return {effect="unchanged"} end
        logic.require(proxy.supports(selected),"guard_proxy_unsupported")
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
        for _,package in ipairs(request.action=="settings" and {"ocserv","firewall","openclash","nikki","momo"} or {"ocserv"}) do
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
        if request.action=="settings" then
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
        group=target and target.group or "*",enabled=not target or target.password:sub(1,1)~="!",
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

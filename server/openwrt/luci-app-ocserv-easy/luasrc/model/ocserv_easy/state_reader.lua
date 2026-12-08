-- SPDX-License-Identifier: GPL-3.0-or-later
-- Read projections share a revision-consistent snapshot and never initiate writes.
local fs = require "nixio.fs"
local uci = require "luci.model.uci"
local logic = require "ocserv.logic"
local read = require("ocserv.storage").read
local run = require("ocserv.process").run
local guard = require "luci.model.ocserv_easy.guard"
local service = require "luci.model.ocserv_easy.service_runtime"
local client_profile = require "luci.model.ocserv_easy.client_profile"
local distribution = require "luci.model.ocserv_easy.client_distribution"
local online_query = require "luci.model.ocserv_easy.online_query"
local config_path = "/etc/config/ocserv"
local firewall_path = "/etc/config/firewall"
local template_path = "/etc/ocserv/ocserv.conf.template"
local local_path = "/etc/ocserv/ocserv.conf.local"
local M = {}

function M.snapshot()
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
function M.rendered(s)
    return logic.render(s.template,s.extra,s.config,s.dns,s.routes,
        {domain=s.cursor:get_first("dhcp","dnsmasq","domain","")})
end
function M.status(fresh) return online_query.status(service.running(),fresh,false) end
function M.summary()
    local result=online_query.status(service.running(),false,true)
    result.online=nil
    return result
end
function M.data(admin,permissions)
    local s=M.snapshot(); local state=M.summary()
    state.version=service.version()
    state.api_version=8
    state.ui_version=require("luci.model.ocserv_easy.package_version").read()
    state.permissions=permissions or {write=true,settings=true,guard=true}
    state.supported=logic.supported_version(state.version)
    state.capabilities=service.capabilities()
    state.revision=s.revision
    state.firewall_sync=s.firewall_loaded and s.firewall_raw~=nil
    state.users=logic.public_users(s.users)
    state.settings=logic.settings(s.config,s.dns,s.routes)
    local capacity_ok,capacity=pcall(require("ocserv.capacity").describe,state.settings)
    state.capacity=capacity_ok and capacity or false
    local bandwidth_ok,bandwidth=pcall(require("ocserv.bandwidth").plan,state.settings)
    state.bandwidth=bandwidth_ok and bandwidth or false
    state.offloading=require("ocserv.offloading").status(s.cursor,state.settings.account_policy=="1")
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
    local s=M.snapshot()
    local ok,value=pcall(M.rendered,s)
    local trust,ready=distribution.status(s,ok and value or nil)
    if not ok then
        local code=type(value)=="table" and value.code or "invalid_settings"
        for _,mode in ipairs({"pin","profile","address"}) do trust[mode]={available=false,error=code} end
    end
    return {api_version=8,revision=s.revision,client_trust=trust,certificates_ready=ready}
end
return M

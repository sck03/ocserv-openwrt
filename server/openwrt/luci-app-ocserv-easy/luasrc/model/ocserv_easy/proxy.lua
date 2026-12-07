-- SPDX-License-Identifier: GPL-3.0-or-later
-- Proxy-specific configuration; the guard owns persistence and rollback.
local fs=require "nixio.fs"
local json=require "luci.jsonc"
local logic=require "ocserv.logic"
local run=require("ocserv.process").run
local registry=require "ocserv.proxy_registry"
local runtime=require "ocserv.proxy_runtime"
local M={}
function M.supports(name) local entry=registry.get(name); return entry and entry.adapter~=nil or false end
function M.needs_ingress(name)
    local entry=registry.get(name)
    return entry and entry.runtime and entry.runtime.ingress~=nil or false
end
function M.running(name)
    local entry=logic.require(registry.get(name),"guard_state_invalid")
    -- OpenClash and Nikki share Mihomo; Momo and HomeProxy share sing-box.
    -- Only a running instance owned by this procd service counts.
    local code,out=run({"/bin/ubus","call","service","list",json.stringify({name=name})},3)
    local data=code==0 and json.parse(out)
    local instances=type(data)=="table" and type(data[name])=="table" and data[name].instances
    local instance=type(instances)=="table" and instances[name]
    if entry.adapter then return type(instance)=="table" and instance.running==true end
    for _,owned in pairs(type(instances)=="table" and instances or {}) do
        if type(owned)=="table" and owned.running==true then return true end
    end
    return false
end
function M.select(c)
    local selected
    for _,name in ipairs(registry.names()) do
        local entry=registry.get(name)
        local enabled=entry.option and c:get(name,"config",entry.option)=="1"
        if enabled or not entry.adapter and fs.access("/etc/init.d/"..name) and M.running(name) then
            logic.require(not selected,"guard_proxy_conflict")
            selected=name
        end
    end
    return selected
end
function M.detect(c)
    local selected=M.select(c)
    logic.require(not selected or M.supports(selected),"guard_proxy_unsupported")
    logic.require(selected and fs.access("/etc/init.d/"..selected) and M.running(selected),"guard_requires_proxy")
    if registry.get(selected).runtime.modes then
        logic.require(c:get(selected,"config","core_only")~="1" and c:get(selected,"proxy"),"guard_proxy_mode")
        local tcp,udp=c:get(selected,"proxy","tcp_mode"),c:get(selected,"proxy","udp_mode")
        logic.require((tcp=="redirect" or tcp=="tproxy" or tcp=="tun") and (udp=="tproxy" or udp=="tun"),"guard_proxy_mode")
    end
    return selected
end
function M.label(name) local entry=registry.get(name); return entry and entry.label or name end
function M.ready(name,managed)
    return M.running(name) and (not managed or runtime.ready(name))
end
function M.diagnostics(c,name)
    local result={running=M.running(name),label=M.label(name),supported=M.supports(name),targets={}}
    if result.supported and result.running then
        for key,value in pairs(runtime.diagnostics(c,name)) do result[key]=value end
    end
    return result
end
function M.ingress(before)
    return require("ocserv.proxy_template").ingress(before)
end
function M.connect(c,name,pool,ipv6,dry_run)
    -- Put the VPN rule first, so a LAN-wide catch-all ACL cannot bypass it.
    -- Other ACLs, LAN interfaces, router traffic and subscription rules stay intact.
    local id="lansyra_vpn"
    local existing=c:get_all(name,id)
    logic.require(not existing or existing[".type"]=="lan_access_control","guard_section_conflict")
    local changed=false
    local function set(section,key,value)
        if not logic.equal(c:get(name,section,key) or false,value or false) then
            if not dry_run then
                if value then logic.require(c:set(name,section,key,value),"write_failed")
                else logic.require(c:delete(name,section,key),"write_failed") end
            end
            changed=true
        end
    end
    if not existing then
        if not dry_run then logic.require(c:set(name,id,"lan_access_control"),"write_failed") end
        changed=true
    end
    for _,key in ipairs({"enabled","lan_proxy","ipv4_proxy","ipv4_dns_hijack"}) do set("proxy",key,"1") end
    if ipv6~="" then
        for _,key in ipairs({"ipv6_proxy","ipv6_dns_hijack"}) do set("proxy",key,"1") end
    end
    for _,key in ipairs({"enabled","dns","proxy"}) do set(id,key,"1") end
    set(id,"ip",{pool}); set(id,"ip6",ipv6~="" and {ipv6} or false)
    -- A preexisting section with our name must never broaden access by MAC.
    set(id,"mac",false)
    local first
    c:foreach(name,"lan_access_control",function(s) first=first or s[".name"] end)
    if first~=id then
        if not dry_run then logic.require(c:reorder(name,id,0),"write_failed") end
        changed=true
    end
    return changed
end
function M.plan(c,info,option,whole,read)
    local name=info.proxy
    local pool=info.pool.."/"..info.prefix
    local adapter=logic.require(registry.get(name),"guard_state_invalid").adapter
    logic.require(adapter=="openclash" or adapter=="ucode","guard_proxy_unsupported")
    if adapter=="openclash" then
        option(name,"config","lan_ac_mode","1")
        option(name,"config","lan_ac_white_ips",{pool})
        option(name,"config","lan_ac_white_macs",false)
        -- Firewall DNS redirection retains the source address in Fake-IP mode.
        option(name,"config","enable_redirect_dns","2")
        return
    end
    local path="/etc/"..name.."/ucode/hijack.ut"
    local before=read(path)
    -- Upstream resolves logical interfaces via ubus, which cannot describe
    -- ocserv's future per-session devices. Seed the native ifname interval set
    -- once; it then covers reconnects and proxy restarts without a polling job.
    local after=M.ingress(before)
    logic.require(not c:get(name,"lansyra_guard"),"guard_section_conflict")
    for _,key in ipairs({"enabled","lan_proxy","ipv4_proxy","ipv4_dns_hijack"}) do option(name,"proxy",key,"1") end
    option(name,"proxy","lan_inbound_interface",false)
    -- Keep existing ACL sections in place and only suspend them, preserving
    -- their order and any later unrelated edits when the guard is disabled.
    c:foreach(name,"lan_access_control",function(s) option(name,s[".name"],"enabled","0") end)
    whole(name,"lansyra_guard",{[".type"]="lan_access_control",enabled="1",ip={pool},dns="1",proxy="1"})
    return {path=path,before=before,after=after}
end
return M

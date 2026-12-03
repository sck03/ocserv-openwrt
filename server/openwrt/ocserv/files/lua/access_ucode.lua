-- SPDX-License-Identifier: GPL-3.0-or-later
-- Nikki and Momo share the upstream lan_access_control and hijack template ABI.
local logic=require "ocserv.logic"
local access=require "ocserv.access"
local template=require "ocserv.proxy_template"
local M={section="lansyra_accounts"}
local options={"enabled","lan_proxy","ipv4_proxy","ipv4_dns_hijack"}
local ids={direct="lansyra_accounts_direct",proxy="lansyra_accounts_proxy"}
local function list(value)
    if type(value)=="table" then return {unpack(value)} end
    return type(value)=="string" and value~="" and {value} or {}
end
local function section(pool,mode)
    return {[".type"]="lan_access_control",enabled="1",ip={pool},dns=mode=="proxy" and "1" or "0",proxy=mode=="proxy" and "1" or "0"}
end
local function equal(actual,wanted)
    if not actual or not wanted then return not actual and not wanted end
    for key,value in pairs(wanted) do if not logic.equal(actual[key],value) then return false end end
    for key in pairs(actual) do if key:sub(1,1)~="." and wanted[key]==nil then return false end end
    return true
end
function M.plan(c,s,name,read)
    local marker=c:get_all(name,M.section)
    logic.require(not marker or marker[".type"]=="lansyra_access","access_proxy_acl_conflict")
    if marker then
        logic.require(type(marker.direct)=="string" and type(marker.proxy)=="string" and type(marker.home)=="string" and
            (marker.home_added=="0" or marker.home_added=="1") and
            (marker.template_added=="0" or marker.template_added=="1"),"access_proxy_acl_conflict")
        for _,key in ipairs(options) do logic.require(type(marker["before_"..key])=="string","access_proxy_acl_conflict") end
    end
    for mode,id in pairs(ids) do
        logic.require(equal(c:get_all(name,id),marker and section(marker[mode],mode)),"access_proxy_acl_conflict")
    end
    local enabled=s.account_policy=="1"
    if not enabled and not marker then return end
    local result={name=name,values={},sections={}}
    local reserved={}
    for _,value in ipairs(list(c:get(name,"proxy","reserved_ip"))) do
        if not marker or marker.home_added~="1" or value~=marker.home then reserved[#reserved+1]=value end
    end
    result.values.reserved_ip=reserved
    for _,key in ipairs(options) do
        local current=c:get(name,"proxy",key) or ""
        result.values[key]=marker and current=="1" and marker["before_"..key] or current
    end
    local path="/etc/"..name.."/ucode/hijack.ut"
    local before=(read or require("ocserv.storage").read)(path)
    local base=marker and marker.template_added=="1" and template.ingress(before,true) or before
    result.file={path=path,before=before,after=base}
    if enabled then
        logic.require(c:get(name,"config","core_only")~="1" and c:get(name,"proxy"),"guard_proxy_mode")
        local tcp,udp=c:get(name,"proxy","tcp_mode"),c:get(name,"proxy","udp_mode")
        logic.require((tcp=="redirect" or tcp=="tproxy" or tcp=="tun") and (udp=="tproxy" or udp=="tun"),"guard_proxy_mode")
        local pools=access.validate(s,"all")
        local after=template.ingress(base)
        result.file.after=after
        local owned={[".type"]="lansyra_access",direct=pools.direct.cidr,proxy=pools.proxy.cidr,home=s.home_network,
            home_added="1",template_added=after~=base and "1" or "0"}
        for _,value in ipairs(reserved) do if value==s.home_network then owned.home_added="0" end end
        if owned.home_added=="1" then reserved[#reserved+1]=s.home_network end
        for _,key in ipairs(options) do owned["before_"..key]=result.values[key];result.values[key]="1" end
        result.marker=owned
        for mode,id in pairs(ids) do result.sections[id]=section(pools[mode].cidr,mode) end
    end
    return result
end
function M.matches(c,plan)
    for key,value in pairs(plan.values) do
        local current=c:get(plan.name,"proxy",key)
        if type(value)=="table" then current=list(current) else current=current or "" end
        if not logic.equal(current,value) then return false end
    end
    if not equal(c:get_all(plan.name,M.section),plan.marker) then return false end
    for _,id in pairs(ids) do if not equal(c:get_all(plan.name,id),plan.sections[id]) then return false end end
    if plan.marker then
        local order={}
        c:foreach(plan.name,"lan_access_control",function(row) order[#order+1]=row[".name"] end)
        if order[1]~=ids.direct or order[2]~=ids.proxy then return false end
    end
    return plan.file.before==plan.file.after
end
function M.apply(c,plan)
    local name=plan.name
    for key,value in pairs(plan.values) do
        if value=="" or type(value)=="table" and #value==0 then
            if c:get(name,"proxy",key) then logic.require(c:delete(name,"proxy",key),"write_failed") end
        else logic.require(c:set(name,"proxy",key,value),"write_failed") end
    end
    local function write(id,value)
        if c:get(name,id) then logic.require(c:delete(name,id),"write_failed") end
        if value then
            logic.require(c:set(name,id,value[".type"]),"write_failed")
            for key,entry in pairs(value) do if key~=".type" then logic.require(c:set(name,id,key,entry),"write_failed") end end
        end
    end
    write(M.section,plan.marker)
    for _,id in pairs(ids) do write(id,plan.sections[id]) end
    if plan.marker then
        logic.require(c:reorder(name,ids.proxy,0) and c:reorder(name,ids.direct,0),"write_failed")
    end
end
return M

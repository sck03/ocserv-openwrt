-- SPDX-License-Identifier: GPL-3.0-or-later
-- OpenClash ACL adapter. Preserve existing physical-LAN access semantics.
local logic=require "ocserv.logic"
local access=require "ocserv.access"
local M={section="lansyra_accounts"}
local function list(value)
    if type(value)=="table" then return value end
    return type(value)=="string" and value~="" and {value} or {}
end
local function range(value)
    if value:find(":",1,true) then return nil end -- IPv6 cannot match our pools.
    local a,b=value:match("^([%d.]+)%-([%d.]+)$")
    if a then
        a,b=logic.ipv4(a),logic.ipv4(b)
        logic.require(a and b and a<=b,"access_proxy_acl_conflict")
        return {first=a,last=b}
    end
    local address,mask=value:match("^([^/]+)/([^/]+)$")
    address,mask=address or value,mask or "32"
    local ip,p=logic.ipv4(address),logic.prefix(mask)
    logic.require(ip and p,"access_proxy_acl_conflict")
    local first=math.floor(ip/2^(32-p))*2^(32-p)
    return {first=first,last=first+2^(32-p)-1}
end
local function without(values,value,remove)
    local result={}
    for _,item in ipairs(list(values)) do if not remove or item~=value then result[#result+1]=item end end
    return result
end
local function add(values,value)
    for _,item in ipairs(values) do if item==value then return false end end
    values[#values+1]=value
    return true
end
function M.plan(c,s)
    local marker=c:get_all("openclash",M.section)
    logic.require(not marker or marker[".type"]=="lansyra_access","access_proxy_acl_conflict")
    if marker then
        logic.require((marker.added=="0" or marker.added=="1") and
            (marker.home_added=="0" or marker.home_added=="1") and
            type(marker.pool)=="string" and type(marker.home)=="string" and
            type(marker.dns_before)=="string","access_proxy_acl_conflict")
        logic.require(range(marker.pool) and range(marker.home),"access_proxy_acl_conflict")
    end
    local enabled=s.account_policy=="1"
    if not enabled and not marker then return nil end
    local mode=c:get("openclash","config","lan_ac_mode") or "0"
    logic.require(mode=="0" or mode=="1","access_proxy_acl_conflict")
    logic.require(not marker or marker.mode==mode,"access_proxy_acl_conflict")
    local key=mode=="0" and "lan_ac_black_ips" or "lan_ac_white_ips"
    local values=without(c:get("openclash","config",key),marker and marker.pool,marker and marker.added=="1")
    local destinations=without(c:get("openclash","config","wan_ac_black_ips"),marker and marker.home,marker and marker.home_added=="1")
    local current_dns=c:get("openclash","config","enable_redirect_dns") or ""
    local dns=marker and current_dns=="2" and marker.dns_before or current_dns
    local result={key=key,values=values,destinations=destinations,dns=dns}
    if enabled then
        logic.require(c:get("openclash","config","enable")=="1","access_requires_openclash")
        local pools=access.validate(s,"all")
        local forbidden=mode=="0" and pools.proxy or pools.direct
        for _,value in ipairs(values) do
            local interval=range(value)
            logic.require(not interval or not access.overlap(interval,forbidden),"access_proxy_acl_conflict")
        end
        local pool=mode=="0" and pools.direct.cidr or pools.proxy.cidr
        result.marker={[".type"]="lansyra_access",mode=mode,pool=pool,added=add(values,pool) and "1" or "0",
            home=s.home_network,home_added=add(destinations,s.home_network) and "1" or "0",dns_before=dns}
        result.dns="2"
    end
    return result
end
function M.matches(c,plan)
    if not plan then return true end
    local marker=c:get_all("openclash",M.section)
    if not logic.equal(list(c:get("openclash","config",plan.key)),plan.values) or
        not logic.equal(list(c:get("openclash","config","wan_ac_black_ips")),plan.destinations) or
        (c:get("openclash","config","enable_redirect_dns") or "")~=plan.dns then return false end
    if not plan.marker then return not marker end
    if not marker then return false end
    for key,value in pairs(plan.marker) do if marker[key]~=value then return false end end
    return true
end
function M.apply(c,plan)
    if not plan then return end
    local function set(section,key,value)
        if value=="" or type(value)=="table" and #value==0 then
            if c:get("openclash",section,key) then logic.require(c:delete("openclash",section,key),"write_failed") end
        else logic.require(c:set("openclash",section,key,value),"write_failed") end
    end
    set("config",plan.key,plan.values)
    set("config","wan_ac_black_ips",plan.destinations)
    set("config","enable_redirect_dns",plan.dns)
    if c:get("openclash",M.section) then logic.require(c:delete("openclash",M.section),"write_failed") end
    if plan.marker then
        logic.require(c:set("openclash",M.section,"lansyra_access"),"write_failed")
        for key,value in pairs(plan.marker) do if key~=".type" then logic.require(c:set("openclash",M.section,key,value),"write_failed") end end
    end
end
return M

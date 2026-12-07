-- SPDX-License-Identifier: GPL-3.0-or-later
-- Read-only runtime evidence. Provider identity and chain names live in the registry.
local json=require "luci.jsonc"
local logic=require "ocserv.logic"
local run=require("ocserv.process").run
local registry=require "ocserv.proxy_registry"
local storage=require "ocserv.storage"
local M={}
local function ingress_ready(name)
    local entry=logic.require(registry.get(name),"guard_state_invalid").runtime
    if not entry or not entry.ingress then return true end
    -- procd can be running even if template generation or TUN startup failed.
    local code,out=run({"/usr/sbin/nft","list","set","inet",entry.table or name,entry.ingress},3)
    return code==0 and (out or ""):find('"vpns*"',1,true)~=nil
end
local function target_ports(data,kind)
    local ports,seen={},{}
    for _,item in ipairs(type(data)=="table" and type(data.nftables)=="table" and data.nftables or {}) do
        local rule=type(item)=="table" and item.rule
        for _,expr in ipairs(type(rule)=="table" and type(rule.expr)=="table" and rule.expr or {}) do
            local value=type(expr)=="table" and expr[kind]
            local raw=type(value)=="table" and value.port
            local port=(type(raw)=="number" or type(raw)=="string") and tonumber(raw)
            if port and port>=1 and port<=65535 and port%1==0 and not seen[port] then
                seen[port]=true; ports[#ports+1]=port
            end
        end
    end
    table.sort(ports)
    return ports
end
local function listeners(wanted)
    local sockets={}
    for _,protocol in ipairs({"tcp","udp"}) do
        local found,remaining,known={},0,true
        for _ in pairs(wanted) do remaining=remaining+1 end
        sockets[protocol]=found
        for _,suffix in ipairs({"","6"}) do
            if remaining==0 then break end
            -- Busy routers can have socket tables larger than the configuration
            -- file budget. Stream at most 4 MiB per table and retain only targets.
            local ok,complete=pcall(storage.scan_lines,"/proc/net/"..protocol..suffix,function(line)
                local port,state=line:match("^%s*%d+:%s+%x+:(%x+)%s+%x+:%x+%s+(%x+)")
                port=port and tonumber(port,16)
                if wanted[port] and not found[port] and state==(protocol=="tcp" and "0A" or "07") then
                    found[port]=true; remaining=remaining-1
                end
                return remaining>0
            end,4194304)
            if not ok or not complete then known=false end
        end
        found.known=known
    end
    return sockets
end
function M.ready(name)
    if not ingress_ready(name) then return false end
    -- The interface set can exist before DNS rules finish generating.
    -- OpenClash also starts its core before installing firewall DNS hijacking.
    local entry=logic.require(registry.get(name),"guard_state_invalid").runtime
    if not entry then return false end
    local code,out=run({"/usr/sbin/nft","-j","list","chain","inet",entry.table or name,entry.dns},3)
    local data=code==0 and json.parse(out)
    local ports=target_ports(data,"redirect")
    if #ports==0 then return false end
    local wanted={}
    for _,port in ipairs(ports) do wanted[port]=true end
    local sockets=listeners(wanted)
    for _,port in ipairs(ports) do
        if not sockets.tcp[port] or not sockets.udp[port] then return false end
    end
    return true
end
-- On-demand diagnostics only: use generated nft targets, never mixed-port,
-- subscription contents or defaults that would become stale after a port edit.
function M.diagnostics(c,name)
    local entry=logic.require(registry.get(name),"guard_state_invalid").runtime
    local result={targets={}}
    if not entry then return result end
    if entry.ingress then result.ingress_ready=ingress_ready(name) end
    if entry.modes then
        result.tcp_mode=c:get(name,"proxy","tcp_mode")
        result.udp_mode=c:get(name,"proxy","udp_mode")
    end
    local wanted={}
    local function targets(chain,kind,label)
        local code,out=run({"/usr/sbin/nft","-j","list","chain","inet",entry.table or name,chain},3)
        local data=code==0 and json.parse(out)
        local target={label=label,available=type(data)=="table" and type(data.nftables)=="table",ports={}}
        for _,port in ipairs(target_ports(data,kind)) do
            wanted[port]=true
            target.ports[#target.ports+1]={port=port}
        end
        result.targets[chain]=target
    end
    targets(entry.dns,"redirect","DNS")
    if entry.redirect and (not entry.modes or result.tcp_mode=="redirect") then targets(entry.redirect,"redirect","Redirect") end
    if entry.tproxy and (not entry.modes or result.tcp_mode=="tproxy" or result.udp_mode=="tproxy") then targets(entry.tproxy,"tproxy","TPROXY") end
    local sockets=listeners(wanted)
    for _,target in pairs(result.targets) do
        for _,port in ipairs(target.ports) do
            for _,protocol in ipairs({"tcp","udp"}) do
                if sockets[protocol][port.port] then port[protocol]=true
                elseif sockets[protocol].known then port[protocol]=false end
            end
        end
    end
    if result.tcp_mode=="tun" or result.udp_mode=="tun" then
        -- Both upstream init scripts use table 81 when the option is absent.
        local routing_table=tonumber(c:get(name,"routing","tun_route_table") or entry.tun_default)
        result.tun={}
        if routing_table and routing_table>=1 and routing_table<=4294967295 and routing_table%1==0 then
            result.tun.table=routing_table
            local code,out=run({"/sbin/ip","-j","-4","route","show","table",tostring(routing_table)},3)
            local routes=code==0 and json.parse(out)
            for _,route in ipairs(type(routes)=="table" and routes or {}) do
                if type(route)=="table" and route.dst=="default" and type(route.dev)=="string" then
                    result.tun.device=route.dev
                    break
                end
            end
            code,out=run({"/sbin/ip","-j","-4","rule","show"},3)
            local rules=code==0 and json.parse(out)
            if type(rules)=="table" then result.tun.rule=false end
            for _,rule in ipairs(type(rules)=="table" and rules or {}) do
                if type(rule)=="table" and tonumber(rule.table)==routing_table and rule.fwmark~=nil then result.tun.rule=true end
            end
        end
    end
    return result
end
return M

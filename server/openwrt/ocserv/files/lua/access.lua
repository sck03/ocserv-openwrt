-- SPDX-License-Identifier: GPL-3.0-or-later
-- Pure account egress policy; no UCI, filesystem or process dependencies.
local M = {}
M.directory = "/var/etc/ocserv-users"
M.rules = "/var/etc/ocserv-access.nft"
M.table = "lansyra_access"
M.route_table = "177"
M.proxy_route_table="187"
M.priorities = {home="1100", direct="1101", proxy="1102"}
M.defaults = {account_policy="0", proxy_ipaddr="10.78.0.0", proxy_netmask="255.255.255.0",
    home_network="", direct_gateway="", direct_dns="", proxy_mode="auto", proxy_gateway="", proxy_dns=""}
local function logic() return require "ocserv.logic" end
function M.valid_mode(value) return value==nil or value=="direct" or value=="proxy" end
function M.mode(value)
    value = value or "direct"
    logic().require(value=="direct" or value=="proxy", "invalid_access_mode")
    return value
end
function M.pool(address, mask)
    local l=logic()
    local ip,p=l.ipv4(address),l.prefix(mask)
    l.require(ip and ip>0 and ip<3758096384 and math.floor(ip/16777216)~=127 and p and p>=8 and p<=30, "invalid_pool")
    l.require(ip%2^(32-p)==0, "pool_not_network")
    return {address=address, prefix=p, first=ip, last=ip+2^(32-p)-1, cidr=address.."/"..p}
end
function M.contains(pool, address)
    local n=logic().ipv4(address)
    return n and n>pool.first and n<pool.last
end
function M.overlap(a,b) return a.first<=b.last and b.first<=a.last end
function M.validate(s, route_mode)
    local l=logic()
    l.require(s.account_policy=="0" or s.account_policy=="1", "invalid_settings")
    l.require(s.proxy_mode==nil or s.proxy_mode=="auto" or s.proxy_mode=="gateway", "invalid_proxy_mode")
    if s.account_policy~="1" then return end
    l.require(s.ip6addr=="" and route_mode=="all", "access_requires_ipv4_full_tunnel")
    local address,mask=s.home_network:match("^([^/]+)/([^/]+)$")
    local home=M.pool(address,mask)
    local direct,proxy=M.pool(s.ipaddr,s.netmask),M.pool(s.proxy_ipaddr,s.proxy_netmask)
    l.require(not M.overlap(direct,proxy) and not M.overlap(direct,home) and not M.overlap(proxy,home), "access_pool_overlap")
    l.require(M.contains(home,s.direct_gateway) and M.contains(home,s.direct_dns), "access_invalid_gateway_dns")
    if s.proxy_mode=="gateway" then
        l.require(M.contains(home,s.proxy_gateway) and M.contains(home,s.proxy_dns),"access_invalid_proxy_gateway")
    end
    s.proxy_netmask=l.mask(proxy.prefix)
    s.home_network=home.cidr
    return {home=home,direct=direct,proxy=proxy}
end
function M.profile(s, user, dns)
    if s.account_policy~="1" then return nil end
    local pools=M.validate(s,"all")
    local pool=pools[M.mode(user.access)]
    local rows={"# Generated account policy; edit this account in LuCI.\n",
        "ipv4-network = "..pool.address.."\nipv4-netmask = "..logic().mask(pool.prefix).."\n",
        "route = default\nroute = "..pools.home.cidr.."\n"}
    if M.mode(user.access)=="direct" then rows[#rows+1]="dns = "..s.direct_dns.."\n"
    elseif s.proxy_mode=="gateway" then rows[#rows+1]="dns = "..s.proxy_dns.."\n"
    else for _,row in ipairs(dns) do rows[#rows+1]="dns = "..row.ip.."\n" end end
    return table.concat(rows)
end
function M.nft(s,device)
    local pools=M.validate(s,"all")
    logic().require(type(device)=="string" and #device<=15 and device:match("^[A-Za-z0-9_.-]+$"),"access_topology_changed")
    local t=M.table
    -- Reload replaces chains but preserves session sets. Numeric interface
    -- indices cannot grant access to a later tunnel reusing the same name.
    local lines={"add table inet "..t}
    for _,name in ipairs({"direct","proxy"}) do
        lines[#lines+1]="add set inet "..t.." "..name.." { typeof meta iif . ip saddr; }"
    end
    local function chain(name,body,kind,hook,priority)
        lines[#lines+1]="add chain inet "..t.." "..name.." { type "..kind.." hook "..hook.." priority "..priority.."; policy accept; }"
        lines[#lines+1]="flush chain inet "..t.." "..name
        for _,rule in ipairs(body) do lines[#lines+1]="add rule inet "..t.." "..name.." "..rule end
    end
    local direct='iifname "vpns*" meta iif . ip saddr @direct '
    chain("source", {
        'iifname != "vpns*" ip saddr { '..pools.direct.cidr..", "..pools.proxy.cidr..' } drop',
        'iifname "vpns*" meta nfproto != ipv4 drop',
        'iifname "vpns*" meta iif . ip saddr @direct return',
        'iifname "vpns*" meta iif . ip saddr @proxy return',
        'iifname "vpns*" drop'}, "filter","prerouting","-310")
    local proxy='iifname "vpns*" meta iif . ip saddr @proxy '
    local dns={direct..'meta l4proto { tcp, udp } th dport 53 dnat ip to '..s.direct_dns}
    if s.proxy_mode=="gateway" then dns[#dns+1]=proxy..'meta l4proto { tcp, udp } th dport 53 dnat ip to '..s.proxy_dns end
    chain("dns",dns,"nat","prerouting","-110")
    chain("local_services", {direct..'fib daddr type local drop'}, "filter","prerouting","-190")
    chain("after_proxy", {direct..'meta mark set 0',
        'iifname "vpns*" meta iif . ip saddr @proxy ip daddr '..pools.home.cidr..' meta mark set 0',
        direct..'fib daddr type local drop'}, "filter","prerouting","-90")
    if s.proxy_mode=="gateway" then
        chain("gateway",{proxy.."meta mark set 0",proxy.."fib daddr type local drop"},"filter","prerouting","-89")
    else
        chain("gateway",{},"filter","prerouting","-89")
    end
    local forward={
        direct..'oifname != "'..device..'" drop',
        direct..'ct status dnat meta l4proto { tcp, udp } th dport != 53 drop',
        direct..'ct status dnat ip daddr != '..s.direct_dns..' drop'}
    if s.proxy_mode=="gateway" then
        forward[#forward+1]=proxy..'oifname != "'..device..'" drop'
        forward[#forward+1]=proxy..'ct status dnat meta l4proto { tcp, udp } th dport != 53 drop'
        forward[#forward+1]=proxy..'ct status dnat ip daddr != '..s.proxy_dns..' drop'
    end
    chain("forward",forward,"filter","forward","-10")
    chain("nat", {'iifname "vpns*" oifname "'..device..'" ip saddr { '..pools.direct.cidr..", "..pools.proxy.cidr..' } masquerade'}, "nat","postrouting","99")
    return table.concat(lines,"\n").."\n"
end
return M

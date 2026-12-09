-- SPDX-License-Identifier: GPL-3.0-or-later
-- Pure policy and rendering shared by service startup and management.
local M = {}
M.settings_contract = 7
local access = require "ocserv.access"

function M.fail(code) error({ code = code }, 0) end
function M.require(ok, code) if not ok then M.fail(code) end return ok end
-- jsonc converts JSON null to nil, losing array tails and explicit fields.
-- Actions, recovery journals and occtl replies have no nullable fields.
-- Skip string spans in C instead of visiting every snapshot byte in Lua.
function M.json_has_null(value)
    if not value:find("null",1,true) then return false end
    local quoted,offset=false,1
    while true do
        local i=value:find(quoted and '[\\"]' or '[n"]',offset)
        if not i then return false end
        local byte=value:byte(i)
        if byte==34 then quoted=not quoted
        elseif not quoted and value:sub(i,i+3)=="null" then return true end
        offset=i+(quoted and byte==92 and 2 or 1)
    end
end
-- JSON objects and sparse tables must not silently lose entries in ipairs().
function M.array(value, limit)
    if type(value) ~= "table" then return false end
    local size, count = #value, 0
    if limit and size > limit then return false end
    for key in pairs(value) do
        if type(key) ~= "number" or key % 1 ~= 0 or key < 1 or key > size then return false end
        count = count + 1
    end
    return count == size
end
function M.equal(a,b)
    if type(a)~=type(b) then return false end
    if type(a)~="table" then return a==b end
    for k,v in pairs(a) do if not M.equal(v,b[k]) then return false end end
    for k in pairs(b) do if a[k]==nil then return false end end
    return true
end
function M.supported_version(value)
    if type(value)~="string" then return false end
    local major,minor,patch=value:match("^(%d+)%.(%d+)%.(%d+)")
    return major~=nil and (tonumber(major)>1 or tonumber(major)==1 and
        (tonumber(minor)>6 or tonumber(minor)==6 and tonumber(patch)>=1))
end
function M.text(value, limit)
    return type(value) == "string" and #value <= (limit or 1024) and not value:find("[%z\1-\31\127]")
end
function M.username(value)
    return M.text(value, 64) and value:match("^[A-Za-z0-9][A-Za-z0-9_.@-]*$") ~= nil
end
function M.group(value)
    return M.text(value, 128) and (value == "*" or value:match("^[A-Za-z0-9_.@-]+[,A-Za-z0-9_.@-]*$") ~= nil)
end
function M.password(value)
    -- Byte limits agree with the server's crypt interface. Never trim a password.
    return M.text(value, 128) and #value >= 8
end
function M.ipv4(value)
    if type(value) ~= "string" then return nil end
    local a,b,c,d = value:match("^(%d+)%.(%d+)%.(%d+)%.(%d+)$")
    if not a then return nil end
    local n = 0
    for _, part in ipairs({a,b,c,d}) do
        if #part > 3 or (#part > 1 and part:sub(1,1) == "0") or tonumber(part) > 255 then return nil end
        n = n * 256 + tonumber(part)
    end
    return n
end
local function ipv6_key(value)
    if not M.text(value, 39) or not value:find(":", 1, true) or value:find("[^0-9a-fA-F:]") then return nil end
    if value:find(":::", 1, true) or value:sub(1,1)==":" and value:sub(1,2)~="::" or
       value:sub(-1)==":" and value:sub(-2)~="::" then return nil end
    local first = value:find("::", 1, true)
    if first and value:find("::", first + 2, true) then return nil end
    local parts = {}
    for part in value:gmatch("[^:]+") do
        if #part > 4 then return nil end
        parts[#parts+1]=string.format("%04x",tonumber(part,16))
    end
    if first then
        if #parts>=8 then return nil end
        local left=0
        for _ in value:sub(1,first-1):gmatch("[^:]+") do left=left+1 end
        table.insert(parts,left+1,string.rep("0000",8-#parts))
    elseif #parts~=8 then return nil end
    return table.concat(parts)
end
function M.ipv6(value) return ipv6_key(value)~=nil end
local function unicast6(key)
    return key and key~=string.rep("0",32) and key~=string.rep("0",31).."1" and
        key:sub(1,2)~="ff" and not key:match("^fe[89ab]")
end
local function network6(key,prefix)
    if not key or not prefix or prefix<0 or prefix>128 then return false end
    local whole,remaining=math.floor(prefix/4),prefix%4
    if remaining>0 then
        whole=whole+1
        if tonumber(key:sub(whole,whole),16)%2^(4-remaining)~=0 then return false end
    end
    return key:sub(whole+1):match("^0*$")~=nil
end
local function address_key(value)
    local v4=M.ipv4(value)
    if v4 then return "4:"..tostring(v4) end
    local v6=ipv6_key(value)
    return v6 and "6:"..v6 or value
end
function M.prefix(mask)
    if type(mask) ~= "string" then return nil end
    if mask:match("^%d+$") then
        local p = tonumber(mask)
        if p <= 32 then return p end
        return nil
    end
    local n = M.ipv4(mask)
    if not n then return nil end
    for p = 0,32 do if n == 4294967296 - 2^(32-p) then return p end end
end
function M.mask(prefix)
    local n = 4294967296 - 2^(32-prefix)
    local parts = {}
    for i = 3,0,-1 do parts[#parts+1] = tostring(math.floor(n/256^i)%256) end
    return table.concat(parts, ".")
end
function M.domain(value)
    if not M.text(value, 253) or value == "" or value:find("[^A-Za-z0-9.-]") then return false end
    if value:find("..", 1, true) then return false end
    for label in value:gmatch("[^.]+") do
        if #label > 63 or not label:match("^[A-Za-z0-9]") or not label:match("[A-Za-z0-9]$") then return false end
    end
    return value:sub(1,1) ~= "." and value:sub(-1) ~= "."
end
function M.url(value)
    if not M.text(value, 512) then return nil end
    local authority = value:match("^https://([^/]+)/?$")
    if not authority then return nil end
    local host, port
    if authority:sub(1,1) == "[" then
        host, port = authority:match("^%[([^%]]+)%]:(%d+)$")
        if not host then host = authority:match("^%[([^%]]+)%]$") end
        if not host or not M.ipv6(host) then return nil end
    else
        host, port = authority:match("^([^:]+):(%d+)$")
        if not host then host = authority end
        if not M.domain(host) then return nil end
        if host:match("^[%d.]+$") and not M.ipv4(host) then return nil end
    end
    if port and (#port > 5 or tonumber(port) < 1 or tonumber(port) > 65535) then return nil end
    return value:gsub("/$", ""), host
end
function M.revision(...)
    -- Optimistic concurrency token, not a password hash or an authentication token.
    -- Consume bounded files separately instead of allocating a combined snapshot.
    local a, b, size = 1, 7, 0
    for part=1,select("#",...) do
        local value=select(part,...)
        size=size+#value
        for i=1,#value do local c=value:byte(i); a=(a*131+c)%4294967296; b=(b*65599+c)%4294967296 end
    end
    -- OpenWrt Lua uses a signed 32-bit lua_Integer and rejects %x arguments
    -- above INT_MAX. Format each checksum as two bounded 16-bit halves.
    return string.format("%04x%04x%04x%04x%08x",math.floor(a/65536),a%65536,math.floor(b/65536),b%65536,size)
end
function M.password_hash(value)
    return M.text(value,512) and value:match("^%$[A-Za-z0-9]+%$[^:%s]+%$[./A-Za-z0-9]+$")~=nil
end
function M.user_group(value) if value==nil or value=="" then return "*" end return value end
function M.user_status(u)
    local password=type(u.password)=="string" and u.password or ""
    local group=M.user_group(u.group)
    local valid_name,valid_group=M.username(u.name),M.group(group)
    local valid_password=M.password_hash((password:gsub("^!+","")))
    local valid_access=access.valid_mode(u.access)
    return {id=u.id, name=type(u.name)=="string" and u.name or "",
        group=type(group)=="string" and group or "", invalid_group=not valid_group,
        invalid_name=not valid_name,
        access=valid_access and access.mode(u.access) or "invalid", invalid_access=not valid_access,
        enabled=valid_name and valid_group and valid_access and valid_password and password:sub(1,1)~="!",
        needs_password=not valid_password}
end
function M.public_users(users)
    local rows = {}
    for _, u in ipairs(users) do rows[#rows+1]=M.user_status(u) end
    return rows
end
function M.passwd(users)
    local seen, rows = {}, {}
    for _, u in ipairs(users) do
        if M.username(u.name) then
            M.require(not seen[u.name], "duplicate_user")
            seen[u.name] = true
            local status=M.user_status(u)
            -- Keep malformed records repairable without admitting them to auth.
            local group=status.invalid_group and "*" or status.group
            local password=not status.invalid_group and not status.invalid_access and not status.needs_password and u.password or "!"
            rows[#rows+1] = u.name .. ":" .. group .. ":" .. password .. "\n"
        end
    end
    return table.concat(rows)
end
function M.change_user(users, request, hash_password)
    M.require(type(request) == "table", "bad_request")
    M.require(request.action == "save_user" or request.action == "delete_user", "bad_action")
    local target, index
    local copy = {}
    for i,u in ipairs(users) do
        copy[i] = { id=u.id, name=u.name, group=u.group, password=u.password, access=u.access }
        if request.id and request.id ~= "" and u.id == request.id then target=copy[i]; index=i end
    end
    M.require(not request.id or request.id == "" or target, "user_not_found")
    local revoke
    if request.action == "delete_user" then
        M.require(target, "user_not_found")
        revoke = target.name
        table.remove(copy, index)
    else
        M.require(M.username(request.name), "invalid_username")
        M.require(M.group(request.group or "*"), "invalid_group")
        M.require(type(request.enabled) == "boolean", "bad_request")
        local mode=access.mode(request.access or (target and target.access))
        for _,u in ipairs(copy) do M.require(u == target or u.name ~= request.name, "duplicate_user") end
        local password = request.password
        if password==nil then password="" end
        M.require(type(password) == "string", "invalid_password")
        M.require(target or password ~= "", "password_required")
        if password ~= "" then M.require(M.password(password), "invalid_password") end
        local previous = target and type(target.password)=="string" and target.password or ""
        M.require(password~="" or M.password_hash((previous:gsub("^!+",""))),"password_required")
        local encoded = password ~= "" and hash_password(password) or previous:gsub("^!+", "")
        M.require(M.password_hash(encoded), "hash_failed")
        if not request.enabled then encoded = "!" .. encoded end
        if target and (target.name ~= request.name or (target.access or "direct")~=mode or (target.group or "*") ~= (request.group or "*") or
           (target.password ~= encoded and not (previous:sub(1,1)=="!" and request.enabled and password==""))) then revoke=target.name end
        target = target or {}
        if not index then copy[#copy+1]=target end
        target.name=request.name; target.group=request.group or "*"; target.password=encoded
        target.access=mode
    end
    M.passwd(copy)
    return copy, M.username(revoke) and revoke or nil
end

M.defaults = { budget_upload_kbps="0", budget_download_kbps="0", upload_kbps="0", download_kbps="0", port="10443", udp_port="", max_clients="32", max_same="1", dpd="60", udp="1", compression="0", listen_mptcp="0",
    cisco_compat="1", predictable_ips="1", ipaddr="10.77.0.0", netmask="255.255.255.0", ip6addr="", default_domain="", easy_public_url="",
    ping_leases="0",server_cert="/etc/ocserv/server-cert.pem",server_key="/etc/ocserv/server-key.pem" }
for key,value in pairs(access.defaults) do M.defaults[key]=value end
local numbers={budget_upload_kbps={0,1000000},budget_download_kbps={0,1000000},upload_kbps={0,1000000},download_kbps={0,1000000},port={1,65535},max_clients={1,4096},max_same={1,64},dpd={10,3600}}
local flags={udp=true,compression=true,cisco_compat=true,predictable_ips=true,ping_leases=true,listen_mptcp=true}
local certificate_modes={pin=true,address=true,profile=true}
function M.validate_client_profile(server,cert_mode)
    M.require(M.text(server,512),"invalid_url")
    if not server:find("://",1,true) then server="https://"..server end
    server=M.url(server)
    M.require(server,"invalid_url")
    M.require(certificate_modes[cert_mode],"invalid_cert_mode")
    return server,cert_mode
end
function M.settings(config, dns, routes)
    local s={dns={},routes={}}
    for key,value in pairs(M.defaults) do s[key] = config[key] or value end
    for _,row in ipairs(dns) do if row.ip and row.ip~="" then s.dns[#s.dns+1]=row.ip end end
    for _,row in ipairs(routes) do if row.ip and row.ip~="" then s.routes[#s.routes+1]=row.ip.."/"..(row.netmask or "") end end
    s.route_mode = #s.routes == 0 and "all" or "split"
    return s
end
-- Shared by the runtime renderer, settings transactions and public profile distribution.
function M.validate_dns(url, ipv6_pool, addresses)
    local normalized,host=M.url(url)
    M.require(url=="" or normalized, "invalid_url")
    M.require(M.array(addresses,3) and #addresses>=1, "invalid_dns")
    local endpoint=address_key(host)
    local dns,seen,has_ipv4={},{},false
    for _,address in ipairs(addresses) do
        local number=M.ipv4(address)
        M.require((number and number>0 and number<3758096384 and math.floor(number/16777216)~=127) or
            unicast6(ipv6_key(address)), "invalid_dns")
        local key=address_key(address)
        M.require(key~=endpoint, "dns_is_endpoint")
        M.require(not seen[key], "duplicate_dns")
        seen[key]=true
        has_ipv4=has_ipv4 or number~=nil
        dns[#dns+1]={ip=address}
    end
    M.require(ipv6_pool~="" or has_ipv4, "ipv4_dns_required")
    return dns
end
function M.validate_settings(input)
    M.require(type(input)=="table", "bad_request")
    for key in pairs(input) do
        M.require(M.defaults[key]~=nil or key=="dns" or key=="routes" or key=="route_mode", "invalid_settings")
    end
    local out={}
    for key,default in pairs(M.defaults) do
        local value=input[key]
        if value==nil then value=default end
        M.require(M.text(value,512), "invalid_settings")
        if numbers[key] then
            local n=value:match("^%d+$") and tonumber(value)
            M.require(n and n>=numbers[key][1] and n<=numbers[key][2], "invalid_"..key)
            value=tostring(n)
        elseif flags[key] then M.require(value=="0" or value=="1", "invalid_settings") end
        out[key]=value
    end
    if out.udp_port~="" then
        M.require(out.udp_port:match("^%d+$") and tonumber(out.udp_port)>=1 and tonumber(out.udp_port)<=65535, "invalid_port")
    end
    M.require(tonumber(out.max_same)<=tonumber(out.max_clients), "invalid_client_limit")
    local ip=M.ipv4(out.ipaddr); local prefix=M.prefix(out.netmask)
    M.require(ip and ip>0 and ip<3758096384 and math.floor(ip/16777216)~=127 and prefix and prefix>=8 and prefix<=30, "invalid_pool")
    M.require(ip%2^(32-prefix)==0, "pool_not_network")
    out.netmask=M.mask(prefix)
    if out.ip6addr~="" then
        local address,p=out.ip6addr:match("^(.+)/(%d+)$")
        local key=ipv6_key(address)
        p=tonumber(p)
        M.require(unicast6(key) and p and p>=16 and p<=112 and network6(key,p), "invalid_ipv6_pool")
    end
    M.require(out.default_domain=="" or M.domain(out.default_domain), "invalid_domain")
    for _, key in ipairs({"server_cert","server_key"}) do
        M.require(out[key]:match("^/[%w%._/%-]+$") and not out[key]:find("/../",1,true) and not out[key]:match("/%.%.$"), "invalid_certificate_path")
    end
    local dns=M.validate_dns(out.easy_public_url,out.ip6addr,input.dns)
    M.require(input.route_mode=="all" or input.route_mode=="split", "invalid_route_mode")
    local routes={}
    if input.route_mode=="split" then
        M.require(M.array(input.routes,128) and #input.routes>=1, "invalid_routes")
        local seen={}
        for _,route in ipairs(input.routes) do
            M.require(M.text(route,100), "invalid_routes")
            local address,mask=route:match("^([^/]+)/([^/]+)$")
            local number=M.ipv4(address); local p=M.prefix(mask)
            if number then
                M.require(p and number%2^(32-p)==0, "invalid_routes")
                mask=M.mask(p)
            else
                M.require(mask and mask:match("^%d+$") and network6(ipv6_key(address),tonumber(mask)), "invalid_routes")
                M.require(out.ip6addr~="", "route_needs_ipv6")
                mask=tostring(tonumber(mask))
            end
            -- Equivalent spelling must not multiply UCI sections or advertised
            -- routes. Keep the first occurrence and preserve distinct prefixes.
            local key=address_key(address).."/"..mask
            if not seen[key] then
                seen[key]=true
                routes[#routes+1]={ip=address,netmask=mask}
            end
        end
    end
    access.validate(out,input.route_mode)
    require("ocserv.capacity").validate(out)
    require("ocserv.bandwidth").plan(out)
    return out,dns,routes
end
local resource_directives = {
    ["rx-data-per-sec"]=true, ["tx-data-per-sec"]=true, ["max-clients"]=true,
    ["max-same-clients"]=true, ["ipv4-network"]=true, ["ipv4-netmask"]=true,
}
function M.render(template, extra, config, dns, routes, context)
    context=context or {}
    M.require((config.auth or "plain")=="plain", "plain_auth_required")
    M.require(config.proxy_arp~="1", "proxy_arp_managed")
    for line in ((extra or "").."\n"):gmatch("([^\n]*)\n") do
        M.require(not line:match("^%s*split%-dns%s*=") and
            not line:match("^%s*tunnel%-all%-dns%s*="), "unsupported_dns_policy")
        local key=line:match("^%s*([%w-]+)%s*=")
        M.require(not resource_directives[key], "custom_override")
        if (config.budget_upload_kbps or "0")~="0" or (config.budget_download_kbps or "0")~="0" or
            (config.upload_kbps or "0")~="0" or (config.download_kbps or "0")~="0" then
            M.require(not ({["config-per-user"]=true,["config-per-group"]=true,
                ["default-user-config"]=true,["default-group-config"]=true})[key] and
                not line:match("^%s*%["),"custom_override")
        end
        if config.account_policy=="1" then
            M.require(not ({["config-per-user"]=true,["config-per-group"]=true,["connect-script"]=true,
                ["disconnect-script"]=true,["default-user-config"]=true,["default-group-config"]=true,
                ["ipv6-network"]=true,["ipv4-network"]=true,["ipv4-netmask"]=true,
                ["auth"]=true,["enable-auth"]=true,["device"]=true,["no-route"]=true,["route"]=true,["dns"]=true,
                ["explicit-ipv4"]=true,["restrict-user-to-routes"]=true,["append-routes"]=true,
                ["proxy-proto"]=true,["ipv6-subnet-prefix"]=true})[key] and
                not line:match("^%s*%["),"custom_override")
        end
    end
    local function value(key) return config[key] or M.defaults[key] end
    local function flag(key) return value(key)=="1" and "true" or "false" end
    local domain=value("default_domain")
    if domain=="" then domain=context.domain or "" end
    M.require(domain=="" or M.domain(domain), "invalid_domain")
    local bandwidth=require("ocserv.bandwidth").plan(M.settings(config,dns,routes))
    local values={ PORT=value("port"), UDP_PORT=value("udp_port")~="" and value("udp_port") or value("port"),
        UPLOAD=tostring(bandwidth.upload.bytes_per_second), DOWNLOAD=tostring(bandwidth.download.bytes_per_second),
        ENABLE_UPLOAD=bandwidth.upload.bytes_per_second>0 and "" or "#", ENABLE_DOWNLOAD=bandwidth.download.bytes_per_second>0 and "" or "#",
        MAX_CLIENTS=value("max_clients"), MAX_SAME=value("max_same"), DPD=value("dpd"),
        AUTH="plain[passwd=/var/etc/ocpasswd]", DYNDNS="true", LISTEN_MPTCP=flag("listen_mptcp"),
        PREDICTABLE_IPS=flag("predictable_ips"), DEFAULT_DOMAIN=domain, ENABLE_DEFAULT_DOMAIN=domain~="" and "" or "#",
        CISCO_COMPAT=flag("cisco_compat"),
        PING_LEASES=flag("ping_leases"), UDP=value("udp")=="1" and "" or "#", COMPRESSION=value("compression")=="1" and "" or "#",
        IPV4ADDR=value("ipaddr"), NETMASK=value("netmask"), IPV6ADDR=value("ip6addr"),
        ENABLE_IPV6=value("ip6addr")~="" and "" or "#",
        SERVER_CERT=value("server_cert"), SERVER_KEY=value("server_key"),
        USER_CONFIG=access.directory,
        USER_CONFIG_PREFIX=config.account_policy=="1" and "" or "#" }
    for _,value in pairs(values) do M.require(M.text(value,512) and not value:find("[~&]"), "unsafe_config_value") end
    local output={template:gsub("|([A-Z0-9_]+)|",function(key) M.require(values[key]~=nil,"unknown_template"); return values[key] end),
        "\n",extra or "","\n"}
    for _,row in ipairs(routes) do output[#output+1]="route = "..row.ip.."/"..row.netmask.."\n" end
    for _,row in ipairs(dns) do output[#output+1]="dns = "..row.ip.."\n" end
    if config.account_policy=="1" then
        output[#output+1]="connect-script = /usr/libexec/ocserv-access\ndisconnect-script = /usr/libexec/ocserv-access\n"
    end
    return table.concat(output)
end
function M.standard_auth(runtime)
    local count=0
    for line in (runtime.."\n"):gmatch("([^\n]*)\n") do
        if line:match("^%s*auth%s*=") then
            if not line:match('^%s*auth%s*=%s*"plain%[passwd=/var/etc/ocpasswd%]"%s*$') then return false end
            count=count+1
        end
    end
    return count==1
end
return M

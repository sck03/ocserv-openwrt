-- SPDX-License-Identifier: GPL-3.0-or-later
-- Address capacity is a configuration bound, never a hardware throughput claim.
local M={}
local function pool(address,mask)
    local p=require("ocserv.access").pool(address,mask)
    -- Network, broadcast and the server's local tunnel address are reserved.
    return {cidr=p.cidr,clients=2^(32-p.prefix)-3}
end
function M.describe(settings)
    local direct=pool(settings.ipaddr,settings.netmask)
    local result={direct=direct,total=direct.clients}
    if settings.account_policy=="1" then
        result.proxy=pool(settings.proxy_ipaddr,settings.proxy_netmask)
        result.total=result.total+result.proxy.clients
    end
    return result
end
function M.validate(settings)
    local result=M.describe(settings)
    require("ocserv.logic").require(tonumber(settings.max_clients)<=result.total,"pool_capacity_exceeded")
    return result
end
return M

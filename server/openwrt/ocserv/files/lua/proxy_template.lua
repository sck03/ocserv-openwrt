-- SPDX-License-Identifier: GPL-3.0-or-later
-- Upstream logical interfaces cannot represent ocserv's future session devices.
local logic=require "ocserv.logic"
local M={seed='const lan_inbound_device = ["vpns*"]; /* Lansyra VPN ingress */'}
function M.ingress(before,remove)
    logic.require(type(before)=="string","guard_proxy_template")
    local _,anchors=before:gsub("const lan_inbound_device = ","")
    logic.require(anchors==1,"guard_proxy_template")
    local first,last=before:find(M.seed,1,true)
    if first then
        if remove then return before:sub(1,first-1).."const lan_inbound_device = [];"..before:sub(last+1) end
        return before
    end
    logic.require(not remove,"guard_proxy_template")
    local after,count=before:gsub("const lan_inbound_device = %[%];",M.seed)
    logic.require(count==1,"guard_proxy_template")
    return after
end
return M

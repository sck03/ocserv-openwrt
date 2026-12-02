-- SPDX-License-Identifier: GPL-3.0-or-later
-- Managed baseline firewall sections shared by installation and LuCI updates.
-- Keep this module free of UCI side effects so it can be tested with Lua 5.1.
local M = {}

M.names = {
    zone = "ocserv_vpn",
    forwarding = "ocserv_vpn_to_lan",
    nat = "ocserv_vpn_nat",
    entry = "ocserv_vpn_entry",
    entry_udp = "ocserv_vpn_entry_udp",
    access = "ocserv_account_policy",
}

function M.sections(settings)
    local logic = require "ocserv.logic"
    local sections = {
        [M.names.zone] = {
            [".type"] = "zone",
            name = "ocvpn",
            device = {"vpns+"},
            input = "ACCEPT",
            output = "ACCEPT",
            forward = "REJECT",
            mtu_fix = "1",
        },
        [M.names.forwarding] = {
            [".type"] = "forwarding",
            src = "ocvpn",
            dest = "lan",
        },
        [M.names.nat] = {
            [".type"] = "nat",
            name = "ocserv VPN source NAT",
            src = "lan",
            src_ip = settings.ipaddr .. "/" .. tostring(logic.prefix(settings.netmask)),
            proto = "all",
            family = "ipv4",
            target = "MASQUERADE",
        },
        [M.names.entry] = {
            [".type"] = "rule",
            name = "Allow ocserv from LAN",
            src = "lan",
            proto = "tcp",
            dest_port = settings.port,
            target = "ACCEPT",
        },
    }
    if settings.udp == "1" then
        sections[M.names.entry_udp] = { [".type"]="rule", name="Allow ocserv UDP from LAN",
            src="lan", proto="udp", dest_port=settings.udp_port ~= "" and settings.udp_port or settings.port, target="ACCEPT" }
    end
    if settings.account_policy=="1" then
        sections[M.names.access]={[".type"]="include",type="nftables",path=require("ocserv.access").rules,
            position="ruleset-prepend",enabled="1"}
    end
    return sections
end

local function compatible(actual, expected)
    if not actual then return true end
    if actual[".type"] ~= expected[".type"] then return false end
    if actual.name and expected.name and actual.name ~= expected.name then return false end
    return true
end

function M.matches(cursor, settings)
    local logic = require "ocserv.logic"
    for id, expected in pairs(M.sections(settings)) do
        local actual = cursor:get_all("firewall", id)
        if not actual or not compatible(actual, expected) then return false end
        for key, value in pairs(expected) do
            if key ~= ".type" and not logic.equal(actual[key], value) then return false end
        end
        -- These named sections belong to the baseline. An extra selector or
        -- enabled=0 can silently disable an otherwise matching rule.
        for key in pairs(actual) do
            if key:sub(1, 1) ~= "." and expected[key] == nil then return false end
        end
    end
    if settings.udp ~= "1" and cursor:get_all("firewall", M.names.entry_udp) then return false end
    if settings.account_policy~="1" and cursor:get_all("firewall",M.names.access) then return false end
    if settings.account_policy=="1" then
        local aligned=true
        cursor:foreach("firewall","defaults",function(row)
            if row.flow_offloading~="0" or row.flow_offloading_hw~="0" then aligned=false end
        end)
        if not aligned then return false end
    end
    return true
end

function M.apply(cursor, settings)
    local sections = M.sections(settings)
    -- Detect all ownership conflicts before changing the cursor.
    for id, expected in pairs(sections) do
        local actual = cursor:get_all("firewall", id)
        if actual and not compatible(actual, expected) then
            return nil, "firewall_section_conflict"
        end
    end
    for _,id in ipairs({M.names.entry_udp,M.names.access}) do
        local actual=cursor:get_all("firewall",id)
        if not sections[id] and actual then
            local owned=id==M.names.entry_udp and actual[".type"]=="rule" and actual.name=="Allow ocserv UDP from LAN" or
                id==M.names.access and actual[".type"]=="include" and actual.path==require("ocserv.access").rules
            if not owned then return nil,"firewall_section_conflict" end
            if not cursor:delete("firewall",id) then return nil,"write_failed" end
        end
    end
    if settings.account_policy=="1" then
        cursor:foreach("firewall","defaults",function(row)
            for _,key in ipairs({"flow_offloading","flow_offloading_hw"}) do
                if not cursor:set("firewall",row[".name"],key,"0") then require("ocserv.logic").fail("write_failed") end
            end
        end)
    end
    for id, expected in pairs(sections) do
        local actual = cursor:get_all("firewall", id)
        if not actual then
            if not cursor:set("firewall", id, expected[".type"]) then
                return nil, "write_failed"
            end
        end
        for key in pairs(actual or {}) do
            if key:sub(1, 1) ~= "." and expected[key] == nil and not cursor:delete("firewall", id, key) then
                return nil, "write_failed"
            end
        end
        for key, value in pairs(expected) do
            if key ~= ".type" and not cursor:set("firewall", id, key, value) then
                return nil, "write_failed"
            end
        end
    end
    return true
end

return M

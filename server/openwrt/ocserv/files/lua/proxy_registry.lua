-- SPDX-License-Identifier: GPL-3.0-or-later
-- Shared service identity and capabilities. A shared core binary
-- does not imply shared configuration, ingress rules or rollback semantics.
local ucode_runtime={dns="lan_dns_hijack",redirect="lan_redirect",tproxy="lan_tproxy",
    ingress="lan_inbound_device",modes=true,tun_default="81"}
local entries={
    {name="openclash",label="OpenClash",option="enable",adapter="openclash",
        runtime={table="fw4",dns="openclash_dns_redirect",redirect="openclash",tproxy="openclash_mangle"}},
    {name="nikki",label="Nikki",option="enabled",adapter="ucode",runtime=ucode_runtime},
    {name="momo",label="Momo",option="enabled",adapter="ucode",runtime=ucode_runtime},
    {name="passwall",label="PassWall"},
    {name="passwall2",label="PassWall 2"},
    {name="homeproxy",label="HomeProxy"},
    {name="shadowsocksr",label="SSR Plus+"}
}
local M={}
function M.get(name)
    for _,entry in ipairs(entries) do if entry.name==name then return entry end end
end
function M.names(managed)
    local names={}
    for _,entry in ipairs(entries) do
        if not managed or entry.adapter then names[#names+1]=entry.name end
    end
    return names
end
function M.packages()
    local names={"ocserv","firewall"}
    for _,name in ipairs(M.names(true)) do names[#names+1]=name end
    return names
end
function M.paths()
    local paths={}
    for _,name in ipairs(M.names(true)) do
        paths[name]="/etc/config/"..name
        if M.get(name).adapter=="ucode" then
            paths[name.."_template"]="/etc/"..name.."/ucode/hijack.ut"
        end
    end
    return paths
end
return M

-- SPDX-License-Identifier: GPL-3.0-or-later
-- Shared service identity and capabilities. A shared core binary
-- does not imply shared configuration, ingress rules or rollback semantics.
local entries={
    {name="openclash",label="OpenClash",option="enable",adapter="openclash",dns_table="fw4",dns_chain="openclash_dns_redirect"},
    {name="nikki",label="Nikki",option="enabled",adapter="ucode",dns_table="nikki",dns_chain="lan_dns_hijack"},
    {name="momo",label="Momo",option="enabled",adapter="ucode",dns_table="momo",dns_chain="lan_dns_hijack"},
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

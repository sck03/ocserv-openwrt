-- SPDX-License-Identifier: GPL-3.0-or-later
-- Account policy dispatch. Adapters own only their explicit ACL/options/template.
local logic=require "ocserv.logic"
local registry=require "ocserv.proxy_registry"
local M={section="lansyra_accounts"}
function M.select(c,s)
    local enabled,owner
    for _,name in ipairs(registry.names(true)) do
        if c:get(name,"config",registry.get(name).option)=="1" then
            logic.require(s.account_policy~="1" or s.proxy_mode=="gateway" or not enabled,"guard_proxy_conflict"); enabled=name
        end
        if c:get_all(name,M.section) then
            logic.require(not owner,"access_proxy_acl_conflict"); owner=name
        end
    end
    if s.account_policy~="1" then return owner end
    if s.proxy_mode=="gateway" then
        logic.require(not owner,"access_proxy_changed")
        return nil
    end
    logic.require(enabled,"access_requires_proxy")
    -- Changing engines is explicit: disable account policy before switching.
    logic.require(not owner or owner==enabled,"access_proxy_changed")
    return enabled
end
local function adapter(name)
    local entry=logic.require(registry.get(name),"access_requires_proxy")
    logic.require(type(entry.adapter)=="string" and entry.adapter:match("^[a-z_]+$"),"access_requires_proxy")
    return require("ocserv.access_"..entry.adapter)
end
function M.plan(c,s,read)
    local name=M.select(c,s)
    if not name then return end
    local result=adapter(name).plan(c,s,name,read)
    if result then result.name=name end
    return result
end
function M.matches(c,plan)
    return not plan or adapter(plan.name).matches(c,plan)
end
function M.apply(c,plan)
    if plan then adapter(plan.name).apply(c,plan) end
end
return M

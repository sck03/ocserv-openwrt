-- SPDX-License-Identifier: GPL-3.0-or-later
-- One durable, bounded journal. Callers hold the shared backend/guard lease.
-- Candidates are rendered by UCI in a private directory before live replacement.
local fs = require "nixio.fs"
local json = require "luci.jsonc"
local logic = require "ocserv.logic"
local storage = require "ocserv.storage"
local registry = require "ocserv.proxy_registry"
local M = {}
local root = "/etc/ocserv/easy-transaction"
local statefile = root .. "/state.json"
local paths = { ocserv = "/etc/config/ocserv", firewall = "/etc/config/firewall", passwd = "/var/etc/ocpasswd" }
for name,path in pairs(registry.paths()) do paths[name]=path end
setmetatable(paths,{__index=function(_,name)
    local user=type(name)=="string" and name:match("^user_(.+)$")
    if user and logic.username(user) then return require("ocserv.access").directory.."/"..user end
end})

local function save(state) storage.atomic(statefile, json.stringify(state)) end
local function file(name, suffix) return root .. "/" .. name .. "." .. suffix end

-- Own the complete temporary UCI lifetime, including setup and journal failures.
-- This directory is disposable; durable recovery files above are never removed here.
function M.with_stage(files, operation)
    local stage = "/var/run/ocserv-easy/config-stage"
    local packages = registry.packages()
    local ok, result = pcall(function()
        storage.directory(stage)
        storage.directory(stage .. "/delta")
        for _, name in ipairs(packages) do
            fs.remove(stage .. "/delta/" .. name)
            if files[name] then storage.atomic(stage .. "/" .. name, files[name]) end
        end
        -- The LuCI rpcd bridge ignores directory arguments. Require native UCI
        -- and verify isolation before loading or modifying any configuration.
        local cursor = require("uci").cursor(stage, stage .. "/delta")
        logic.require(cursor:get_confdir() == stage and cursor:get_savedir() == stage .. "/delta", "write_failed")
        for _, name in ipairs(packages) do
            if files[name] then logic.require(cursor:load(name), "write_failed") end
        end
        return operation(cursor, stage)
    end)
    for _, name in ipairs(packages) do
        fs.remove(stage .. "/" .. name)
        fs.remove(stage .. "/delta/" .. name)
    end
    if not ok then error(result, 0) end
    return result
end

function M.pending() return fs.access(statefile) == true end

function M.begin(was_running)
    logic.require(not M.pending(), "recovery_pending")
    storage.directory(root)
    local state = { version = 2, files = {}, was_running = was_running, service = false, firewall = false }
    save(state)
    return state
end

function M.mark(state, key)
    logic.require(key == "service" or key == "firewall" or key=="access", "rollback_failed")
    if not state[key] then state[key] = true; save(state) end
end
function M.mark_proxy(state,name)
    logic.require(registry.get(name) and registry.get(name).adapter,"rollback_failed")
    state.proxy=name; save(state)
end

function M.replace(state, name, before, after)
    local path = paths[name]
    logic.require(path and (after==false or type(after)=="string" and #after<=storage.limit), "file_too_large")
    logic.require((storage.read(path) or false) == (before or false), "stale_revision")
    for _, item in ipairs(state.files) do logic.require(item.name ~= name, "write_failed") end
    if (before or false) == after then return end
    if before then storage.keep(file(name, "before"), before) end
    if after~=false then storage.atomic(file(name, "after"), after) end
    state.files[#state.files + 1] = { name = name, existed = before ~= nil and before ~= false, deleted = after==false }
    save(state) -- Recovery is durable before any live file is changed.
    if after==false then storage.remove(path) else storage.atomic(path, after) end
end

function M.finish()
    local pending=storage.read(statefile)
    pending=pending and json.parse(pending)
    storage.remove(statefile)
    -- Once the marker is durably removed, these recovery copies are obsolete.
    -- Cleanup failure must not turn a completed transaction into a rollback.
    for name in pairs(paths) do
        for _,suffix in ipairs({"before","after"}) do
            local path=file(name,suffix)
            if fs.access(path) then fs.remove(path) end
        end
    end
    for _,item in ipairs(type(pending)=="table" and pending.files or {}) do
        if type(item.name)=="string" and item.name:match("^user_") and paths[item.name] then
            for _,suffix in ipairs({"before","after"}) do fs.remove(file(item.name,suffix)) end
        end
    end
end

function M.restore(boot)
    local raw = storage.read(statefile)
    if not raw then return nil end
    logic.require(not logic.json_has_null(raw), "rollback_failed")
    local state = json.parse(raw)
    logic.require(type(state) == "table" and state.version == 2 and logic.array(state.files, 10) and
        type(state.was_running) == "boolean" and
        (state.proxy==nil or registry.get(state.proxy) and registry.get(state.proxy).adapter) and
        (state.access==nil or type(state.access)=="boolean") and
        type(state.service) == "boolean" and type(state.firewall) == "boolean", "rollback_failed")
    local changes, seen = {}, {}
    -- Check every file before restoring any. Never overwrite a later editor.
    for _, item in ipairs(state.files) do
        logic.require(type(item) == "table" and paths[item.name] and not seen[item.name] and
            type(item.existed) == "boolean" and type(item.deleted)=="boolean", "rollback_failed")
        seen[item.name] = true
        local before = item.existed and storage.read(file(item.name, "before")) or false
        local after = false
        if not item.deleted then after=storage.read(file(item.name, "after")) end
        logic.require((not item.existed or before) and (item.deleted or after), "rollback_failed")
        -- /var is rebuilt on boot. Its password file is derived from the UCI
        -- configuration restored here, then regenerated by the service start.
        -- Live recovery still detects missing or externally edited files.
        local volatile = boot and (item.name == "passwd" or item.name:match("^user_"))
        local current = not volatile and (storage.read(paths[item.name]) or false)
        logic.require(volatile or current == before or current == after, "rollback_failed")
        -- Keep only the bytes still needed for recovery, not a second copy of
        -- every live file or originals that have already been restored.
        if not volatile and current ~= before then changes[#changes + 1] = { path = paths[item.name], before = before } end
    end
    for _, item in ipairs(changes) do
        if item.before == false then storage.remove(item.path, "rollback_failed")
        else storage.atomic(item.path, item.before) end
    end
    return state -- Keep the journal until runtime services have also recovered.
end

return M

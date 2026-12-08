-- SPDX-License-Identifier: GPL-3.0-or-later
-- Runtime transaction ownership and recovery. Callers hold the management lease.
local uci = require "luci.model.uci"
local logic = require "ocserv.logic"
local run = require("ocserv.process").run
local storage = require "ocserv.storage"
local configuration = require "luci.model.ocserv_easy.configuration"
local query_cache = require "luci.model.ocserv_easy.query_cache"
local service = require "luci.model.ocserv_easy.service_runtime"
local read, directory = storage.read, storage.directory
local passwd_path = "/var/etc/ocpasswd"
local M = {}

function M.commit(s)
    logic.require(s.cursor:commit("ocserv"),"write_failed")
    local candidate=read(s.stage.."/ocserv")
    logic.require(candidate,"write_failed")
    configuration.replace(s.journal,"ocserv",s.raw,candidate)
end
function M.commit_firewall(s)
    logic.require(s.firewall_loaded and s.firewall_raw~=nil,"firewall_unavailable")
    logic.require(s.cursor:commit("firewall"),"write_failed")
    local candidate=read(s.stage.."/firewall")
    logic.require(candidate,"write_failed")
    configuration.replace(s.journal,"firewall",s.firewall_raw,candidate)
end
local function backup(s,old_passwd,include_firewall)
    local path="/etc/ocserv/easy-backup"
    directory(path)
    storage.keep(path.."/ocserv.uci",s.raw)
    storage.keep(path.."/ocserv.conf.template",s.template)
    storage.keep(path.."/ocserv.conf.local",s.extra)
    if old_passwd then storage.keep(path.."/ocpasswd",old_passwd) end
    if include_firewall and s.firewall_raw then storage.keep(path.."/firewall.uci",s.firewall_raw) end
end
function M.recover_locked(boot)
    local state=configuration.restore(boot)
    if not state then return end
    if not boot and (state.service or state.access) then query_cache.invalidate("online") end
    if not boot and state.access then
        logic.require(run({"/etc/init.d/ocserv","stop"},15)==0,"rollback_failed")
        service.wait_running(false,"rollback_failed")
        require("ocserv.access_runtime").prepare()
    end
    if not boot and state.firewall then
        logic.require(run({"/sbin/fw4","check"},10)==0,"rollback_failed")
        logic.require(run({"/etc/init.d/firewall","reload"},20)==0,"rollback_failed")
    end
    if not boot and state.proxy then
        logic.require(run({"/etc/init.d/"..state.proxy,"restart"},90)==0,"rollback_failed")
        if uci.cursor():get(state.proxy,"config",require("ocserv.proxy_registry").get(state.proxy).option)=="1" then
            service.wait_proxy(state.proxy,false,"rollback_failed")
        end
    end
    if not boot and state.service then
        logic.require(run({"/etc/init.d/ocserv",state.was_running and "restart" or "stop"},15)==0,"rollback_failed")
        service.wait_running(state.was_running,"rollback_failed")
    end
    configuration.finish()
end
function M.transaction(s,was_running,operation,include_firewall,proxy_name)
    s.old_passwd=read(passwd_path)
    backup(s,s.old_passwd,include_firewall)
    local files={ocserv=s.raw}
    if include_firewall then files.firewall=s.firewall_raw end
    if proxy_name then files[proxy_name]=s.proxy_raw end
    return configuration.with_stage(files,function(cursor,stage)
        s.cursor,s.stage=cursor,stage
        s.journal=configuration.begin(was_running)
        local function mark_service()
            configuration.mark(s.journal,"service")
            query_cache.invalidate("online")
        end
        local function mark_firewall() configuration.mark(s.journal,"firewall") end
        local ok,result=pcall(operation,mark_service,mark_firewall)
        if not ok then
            -- Recovery uses durable snapshots, never the disposable UCI cursor.
            local restored=pcall(M.recover_locked,false)
            if not restored then logic.fail("rollback_failed") end
            error(result,0)
        end
        configuration.finish()
        return result
    end)
end
return M

-- SPDX-License-Identifier: GPL-3.0-or-later
-- Service observations and bounded lifecycle commands; never owns a configuration transaction.
local nixio = require "nixio"
local fs = require "nixio.fs"
local logic = require "ocserv.logic"
local run = require("ocserv.process").run
local read = require("ocserv.storage").read
local query_cache = require "luci.model.ocserv_easy.query_cache"
local occtl = "/usr/bin/occtl"
local M = {}

function M.version(fresh)
    if not fresh then
        return query_cache.get("version",query_cache.identity("/usr/sbin/ocserv"),300,function()
            local value=M.version(true)
            return {version=value,cacheable=value~="unknown"}
        end).version
    end
    local code,output=run({"/usr/sbin/ocserv","--version"},2)
    return code==0 and output:match("OpenConnect VPN Server%s+([^%s]+)") or "unknown"
end
function M.running()
    local pid=(read("/var/run/ocserv.pid",64) or ""):match("^%s*(%d+)%s*$")
    if not pid then return false end
    -- ocserv rewrites argv to "ocserv-main"; /proc/PID/exe still identifies it.
    local executable=fs.readlink("/proc/"..pid.."/exe")
    return executable=="/usr/sbin/ocserv" or executable=="/usr/sbin/ocserv (deleted)"
end
function M.capabilities()
    return query_cache.get("capabilities",query_cache.identity(occtl),300,function()
        local code,help=run({occtl,"--help"},1)
        -- Some occtl releases print only switches for --help; command help is separate.
        if not help:find("terminate user",1,true) then
            local commands; code,commands=run({occtl,"help"},1); help=help..commands
        end
        local terminate=help:find("terminate user",1,true)~=nil
        -- A temporary process failure is not evidence of an unsupported server.
        return {terminate=terminate,cacheable=terminate or code==0}
    end)
end
function M.reload_firewall(mark)
    mark()
    logic.require(run({"/sbin/fw4","check"},10)==0,"firewall_check_failed")
    logic.require(run({"/etc/init.d/firewall","reload"},20)==0,"firewall_reload_failed")
end
function M.wait_proxy(name,managed,code)
    local proxy = require "luci.model.ocserv_easy.proxy"
    for _=1,30 do if proxy.ready(name,managed) then return end nixio.poll({},1000) end
    logic.fail(code)
end
function M.wait_running(expected,code)
    -- procd may return before the daemon writes its pidfile.
    for _=1,30 do if M.running()==expected then return end nixio.poll({},100) end
    logic.fail(code)
end
function M.initcerts()
    -- First-time RSA generation on routers can exceed a normal service timeout.
    logic.require(run({"/etc/init.d/ocserv","initcerts"},90)==0,"certificate_init_failed")
end
function M.restart(mark)
    mark()
    logic.require(run({"/etc/init.d/ocserv","restart"},15)==0,"restart_failed")
    M.wait_running(true,"restart_failed")
end
return M

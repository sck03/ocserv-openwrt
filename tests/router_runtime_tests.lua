-- Opt-in on OpenWrt: run with the installed Lua/UCI/nixio and service modules.
-- Only the private temporary directory is written; router settings are read.
local nixio = require "nixio"
local fs = require "nixio.fs"
local storage = require "ocserv.storage"
local runtime = require "ocserv.runtime"
local run = require("ocserv.process").run
local root = "/tmp/lansyra-runtime-check-" .. nixio.getpid()
assert(not fs.stat(root), "Temporary directory already exists")
storage.directory(root)
local checks = {}
local function passed(label)
    checks[#checks + 1] = label
    print("PASS " .. label)
end
local ok, failure = xpcall(function()
    local cursor = require("uci").cursor()
    local config, passwd = runtime.render(cursor)
    assert(type(config) == "string" and type(passwd) == "string")
    runtime.check(config, passwd, root .. "/check")
    assert(not fs.stat(root .. "/check.conf") and not fs.stat(root .. "/check.passwd"))
    passed("native UCI cursor renders and real ocserv validates the current configuration")

    assert(run({"/bin/sh", "-c", "exit 7"}, 5) == 7)
    assert(run({"/bin/sh", "-c", "printf runtime-ok"}, 5) == 0)
    assert(run({"sh", "-c", "exit 0"}, 5) == 127)
    passed("nixio execv uses explicit paths and preserves command status")
    local start = nixio.sysinfo().uptime
    assert(run({"/bin/sh", "-c", "sleep 20"}, 1) == 124)
    assert(nixio.sysinfo().uptime - start < 5)
    passed("the real process runner enforces deadlines")

    local path = root .. "/storage"
    for _, value in ipairs({"", "UTF-8: 测试\n", string.rep("x", 131072)}) do
        storage.atomic(path, value)
        assert(storage.read(path) == value)
        assert(fs.stat(path).modestr:sub(-9) == "rw-------")
    end
    storage.remove(path)
    assert(storage.read(path) == nil)
    passed("atomic writes, empty files, permissions, read limits and directory sync use native nixio")

    -- Native anonymous UCI identities must survive save/reload; use only this
    -- private config directory, never the router's live firewall defaults.
    storage.directory(root .. "/delta")
    storage.atomic(root .. "/ocserv", "config ocserv 'config'\n")
    storage.atomic(root .. "/firewall", "config defaults\n option flow_offloading '1'\n")
    local offloading = require "ocserv.offloading"
    local function staged()
        local c = require("uci").cursor(root, root .. "/delta")
        assert(c:load("ocserv") and c:load("firewall"))
        return c
    end
    local c = staged()
    local plan = offloading.plan(c, true)
    assert(plan.impact == "disable" and #plan.add == 1)
    offloading.apply(c, plan)
    assert(c:commit("ocserv") and c:commit("firewall"))
    c = staged()
    assert(not offloading.plan(c, true).changed)
    offloading.apply(c, offloading.plan(c, false))
    assert(c:commit("ocserv") and c:commit("firewall"))
    c = staged()
    c:foreach("firewall", "defaults", function(row)
        assert(row.flow_offloading == "1" and row.flow_offloading_hw == nil)
    end)
    offloading.apply(c, offloading.plan(c, true))
    assert(c:commit("ocserv") and c:commit("firewall"))
    c = staged()
    c:foreach("firewall", "defaults", function(row)
        assert(c:set("firewall", row[".name"], "flow_offloading_hw", "1"))
    end)
    assert(c:commit("firewall"))
    c = staged()
    plan = offloading.plan(c, false)
    assert(plan.preserved == 1)
    offloading.apply(c, plan)
    assert(c:commit("ocserv") and c:commit("firewall"))
    c = staged()
    assert(not offloading.plan(c, false).changed)
    c:foreach("firewall", "defaults", function(row)
        assert(row.flow_offloading == "1" and row.flow_offloading_hw == "1")
    end)
    passed("native UCI offloading capture is idempotent, restores absent options and preserves external edits")
end, function(err)
    return type(err) == "table" and err.code or tostring(err)
end)
if fs.stat(root .. "/delta") then
    for name in fs.dir(root .. "/delta") do
        if name ~= "." and name ~= ".." then assert(fs.remove(root .. "/delta/" .. name)) end
    end
    assert(fs.rmdir(root .. "/delta"))
end
for name in fs.dir(root) do
    if name ~= "." and name ~= ".." then assert(fs.remove(root .. "/" .. name)) end
end
assert(fs.rmdir(root))
if not ok then io.stderr:write("FAIL ", failure, "\n"); os.exit(1) end
print(require("luci.jsonc").stringify({passed = #checks, checks = checks}))

-- SPDX-License-Identifier: GPL-3.0-or-later
-- Public trust material must describe the certificate actually served by ocserv.
local logic = require "ocserv.logic"
local storage = require "ocserv.storage"
local run = require("ocserv.process").run
local M = {}
local ca_path = "/etc/ocserv/ca.pem"

local function public_pem(raw)
    if type(raw)~="string" or #raw==0 or #raw>65536 then return false end
    local position,count=1,0
    while true do
        local first,last=raw:find("%-%-%-%-%-BEGIN CERTIFICATE%-%-%-%-%-",position)
        if not first then return count>0 and raw:sub(position):match("^[ \t\r\n]*$")~=nil end
        if not raw:sub(position,first-1):match("^[ \t\r\n]*$") then return false end
        local close,finish=raw:find("%-%-%-%-%-END CERTIFICATE%-%-%-%-%-",last+1)
        if not close or not raw:sub(last+1,close-1):match("^[A-Za-z0-9+/=\r\n]+$") then return false end
        count=count+1
        if count>64 then return false end
        position=finish+1
    end
end

local function path(rendered, directive)
    local certificate
    for line in (rendered .. "\n"):gmatch("([^\n]*)\n") do
        logic.require(not line:match("^%s*%[vhost:"), "pin_unavailable")
        local path = line:match("^%s*" .. directive .. "%s*=%s*(.-)%s*$")
        if path then
            logic.require(not certificate, "pin_unavailable")
            certificate = path:match('^"(.*)"$') or path
        end
    end
    logic.require(certificate and certificate:sub(1, 1) == "/", "pin_unavailable")
    return certificate
end
function M.certificate(rendered) return path(rendered,"server%-cert") end
function M.paths(rendered)
    return {certificate=M.certificate(rendered),key=path(rendered,"server%-key")}
end
function M.check(rendered)
    local paths=M.paths(rendered)
    local certificate,key=storage.read(paths.certificate,65536),storage.read(paths.key,65536)
    logic.require(certificate and #certificate>0 and key and #key>0,"certificate_pair_invalid")
    local code,output=run({"/usr/libexec/ocserv-certcheck",paths.certificate,paths.key},15)
    local pin=code==0 and output:match("^(pin%-sha256:[A-Za-z0-9+/]+=)%s*$")
    logic.require(pin and #pin==55,"certificate_pair_invalid")
    logic.require(certificate==storage.read(paths.certificate,65536) and key==storage.read(paths.key,65536),"stale_revision")
    return pin
end

function M.ca(rendered, hostname)
    local certificate = M.certificate(rendered)
    local ca = storage.read(ca_path, 65536)
    local leaf = storage.read(certificate, 65536)
    logic.require(public_pem(ca), "ca_unavailable")
    logic.require(leaf and not leaf:find("PRIVATE KEY", 1, true), "ca_certificate_mismatch")
    -- Explicit trust anchors only; do not accept an unrelated system root.
    local arguments = {"/usr/bin/certtool", "--verify", "--verify-purpose", "1.3.6.1.5.5.7.3.1",
        "--load-ca-certificate", ca_path, "--infile", certificate}
    if hostname then arguments[#arguments+1] = "--verify-hostname"; arguments[#arguments+1] = hostname end
    local code = run(arguments, 8)
    logic.require(code == 0, "ca_certificate_mismatch")
    logic.require(ca == storage.read(ca_path, 65536) and leaf == storage.read(certificate, 65536), "stale_revision")
    return ca
end

return M

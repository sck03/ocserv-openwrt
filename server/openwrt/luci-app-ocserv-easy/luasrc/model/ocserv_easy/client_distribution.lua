-- SPDX-License-Identifier: GPL-3.0-or-later
-- Trust capabilities and export validation share one application service.
local nixio = require "nixio"
local logic = require "ocserv.logic"
local cache = require "luci.model.ocserv_easy.query_cache"
local material = require "luci.model.ocserv_easy.certificate_material"
local profile = require "luci.model.ocserv_easy.client_profile"
local M = {}
local function capability(check, fallback)
    local ok, err = pcall(check)
    return {available=ok, error=not ok and (type(err)=="table" and err.code or fallback) or nil}
end
function M.status(s, rendered)
    if not rendered then return {},false end
    local identity=s.revision..":"..cache.identity("/etc/ocserv/ca.pem")
    local ok,paths=pcall(material.paths,rendered)
    if ok then identity=identity..":"..cache.identity(paths.certificate)..":"..cache.identity(paths.key) end
    local trust=cache.get("client-trust",identity,300,function()
        local pair=capability(function() material.check(rendered) end,"certificate_pair_invalid")
        local value={
            pin=pair,
            profile=pair.available and capability(function() material.ca(rendered) end,"ca_unavailable") or pair,
            address=pair,
        }
        -- A failed probe is not a lasting statement about installed trust material.
        value.cacheable=value.pin.available and value.profile.available
        return value
    end)
    return trust,trust.pin.available
end
function M.validate(s,rendered,url,mode,platform)
    local server,cert_mode,target=profile.validate(url,mode,platform,logic.settings(s.config,s.dns,{}))
    local pin=material.check(rendered)
    local value
    if cert_mode=="pin" then value=pin
    elseif cert_mode=="profile" then
        local _,hostname=logic.url(server)
        value=nixio.bin.b64encode(material.ca(rendered,hostname))
    end
    return server,cert_mode,target,value
end
function M.export(s,rendered,kind,url,platform)
    logic.require(kind=="ca" or kind=="profile" or kind=="address" or kind=="pin","bad_request")
    if kind=="ca" then material.check(rendered); return material.ca(rendered),"ca.pem" end
    local server,mode,_,value=M.validate(s,rendered,url,kind,platform)
    return profile.encode(server,mode,value),"Lansyra.vpn"
end
return M

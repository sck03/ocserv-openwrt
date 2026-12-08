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
    return {available=ok, cacheable=ok, error=not ok and (type(err)=="table" and err.code or fallback) or nil}
end
function M.status(s, rendered)
    if not rendered then return {},false end
    local identity=s.revision
    local ok,paths=pcall(material.paths,rendered)
    if ok then identity=identity..":"..cache.identity(paths.certificate)..":"..cache.identity(paths.key) end
    local pair=cache.get("client-pair",identity,300,function()
        return capability(function() material.check(rendered) end,"certificate_pair_invalid")
    end)
    -- Successful pair checks survive a missing/invalid CA. Failed capabilities
    -- remain retryable; exports always validate current material again.
    local ca=pair.available and cache.get("client-ca",identity..":"..cache.identity("/etc/ocserv/ca.pem"),300,function()
        return capability(function() material.ca(rendered) end,"ca_unavailable")
    end) or pair
    local trust={pin=pair,profile=ca,address=pair}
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

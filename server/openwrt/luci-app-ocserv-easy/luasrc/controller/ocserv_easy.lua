-- SPDX-License-Identifier: GPL-3.0-or-later
module("luci.controller.ocserv_easy", package.seeall)

function index()
    if not require("nixio.fs").access("/etc/config/ocserv") then return end
    entry({"admin","vpn"},firstchild(),"VPN",45).dependent=false
    local base={"admin","vpn","ocserv"}
    local page=entry(base,call("page"),"岚序 Lansyra",50)
    page.dependent=false
    page.acl_depends={"luci-app-ocserv-easy"}
    for _,item in ipairs({{"data",call("data")},{"status",call("status")},{"online",call("online")},{"client-status",call("client_status")},{"guard-status",call("guard_status")},{"guard-log",call("guard_log")},{"proxy-status",call("proxy_status")},{"operation",call("operation")},{"action",post("action")},{"download",post("download")}}) do
        local child=entry({"admin","vpn","ocserv",item[1]},item[2])
        child.leaf=true
        child.acl_depends={"luci-app-ocserv-easy"}
    end
end
local function can_write(package)
    local context=require("luci.dispatcher").context
    local result=require("luci.util").ubus("session","access",{
        ubus_rpc_session=context.authsession,scope="uci",object=package or "ocserv",["function"]="write"})
    return type(result)=="table" and result.access==true
end
local function response(operation)
    local http=require "luci.http"
    http.header("Cache-Control","no-store")
    http.header("X-Content-Type-Options","nosniff")
    local ok,result=xpcall(operation,function(err)
        if type(err)=="table" and type(err.code)=="string" then return err end
        -- Only code locations are logged. Do not log request bodies, UCI values
        -- or an exception message which could contain a password.
        pcall(function() require("nixio").syslog("err","ocserv-easy: "..debug.traceback("backend failure",2):gsub("\n"," | ")) end)
        return {code="internal_error"}
    end)
    http.prepare_content("application/json")
    if ok then http.write_json({ok=true,data=result})
    else
        local code=type(result)=="table" and result.code or "internal_error"
        http.status(code=="forbidden" and 403 or code=="stale_revision" and 409 or 400,"Request failed")
        http.write_json({ok=false,error=code})
    end
end
function page()
    require("luci.http").header("Cache-Control","no-store")
    require("luci.template").render("ocserv_easy/index")
end
function data() response(function()
    local write=can_write()
    local settings=write and can_write("firewall")
    for _,name in ipairs(require("ocserv.proxy_registry").names(true)) do settings=settings and can_write(name) end
    local guard=settings and can_write("dhcp")
    return require("luci.model.ocserv_easy.state_reader").data(require("luci.http").getenv("REMOTE_ADDR"),
        {write=write,settings=settings,guard=guard})
end) end
function client_status() response(function() return require("luci.model.ocserv_easy.state_reader").client_status() end) end
function guard_status() response(function() return require("luci.model.ocserv_easy.guard").status(require("luci.http").getenv("REMOTE_ADDR")) end) end
function guard_log() response(function() return require("luci.model.ocserv_easy.guard_log").read() end) end
function proxy_status() response(function() return require("luci.model.ocserv_easy.backend").proxy_status() end) end
function online() response(function() return require("luci.model.ocserv_easy.state_reader").status() end) end
function status() response(function()
    local result=require("luci.model.ocserv_easy.state_reader").summary()
    result.guard=require("luci.model.ocserv_easy.guard").status(require("luci.http").getenv("REMOTE_ADDR"),false)
    return result
end) end
function action()
    response(function()
        local logic=require "ocserv.logic"
        logic.require(can_write(),"forbidden")
        local raw=require("luci.http").formvalue("payload")
        logic.require(type(raw)=="string" and #raw<=65536,"bad_request")
        logic.require(not logic.json_has_null(raw),"bad_request")
        local request=require("luci.jsonc").parse(raw)
        logic.require(type(request)=="table" and request.api_version==9,"interface_mismatch")
        local settings=request.action=="settings" or request.action=="settings_plan"
        local packages=request.action=="guard" and {"firewall","dhcp"} or settings and {"firewall"} or {}
        if request.action=="guard" or settings then
            for _,name in ipairs(require("ocserv.proxy_registry").names(true)) do packages[#packages+1]=name end
        end
        for _,package in ipairs(packages) do
            logic.require(can_write(package),"forbidden")
        end
        local admin=require("luci.http").getenv("REMOTE_ADDR")
        if request.background==true then
            return require("luci.model.ocserv_easy.operation").submit(request,admin,require("luci.dispatcher").context.authsession)
        end
        return require("luci.model.ocserv_easy.backend").action(request,admin)
    end)
end
function operation() response(function()
    require("ocserv.logic").require(can_write(),"forbidden")
    return require("luci.model.ocserv_easy.operation").status(require("luci.http").formvalue("id"),require("luci.dispatcher").context.authsession)
end) end
function download()
    local http=require "luci.http"
    local ok,content,filename=pcall(function()
        return require("luci.model.ocserv_easy.backend").export(http.formvalue("kind"),http.formvalue("server"),http.formvalue("platform"))
    end)
    http.header("Cache-Control","no-store")
    http.header("X-Content-Type-Options","nosniff")
    if not ok then
        http.status(400,"Invalid export")
        http.prepare_content("application/json")
        http.write_json({ok=false,error=type(content)=="table" and type(content.code)=="string" and content.code or "internal_error"})
        return
    end
    http.header("Content-Disposition",'attachment; filename="'..filename..'"')
    http.prepare_content("application/octet-stream")
    http.write(content)
end

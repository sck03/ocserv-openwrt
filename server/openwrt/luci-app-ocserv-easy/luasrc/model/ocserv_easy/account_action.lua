-- SPDX-License-Identifier: GPL-3.0-or-later
-- Account writes share one transaction across UCI, passwords and derived profiles.
local nixio=require "nixio"
local fs=require "nixio.fs"
local logic=require "ocserv.logic"
local access=require "ocserv.access"
local storage=require "ocserv.storage"
local configuration=require "luci.model.ocserv_easy.configuration"
local sessions=require "luci.model.ocserv_easy.occtl"
local run=require("ocserv.process").run
local read,directory,random_bytes=storage.read,storage.directory,storage.random
local runtime_path="/var/etc/ocserv.conf"
local occtl="/usr/bin/occtl"
local M={}
function M.new(context)
    local running,capabilities,transaction,commit=context.running,context.capabilities,context.transaction,context.commit
local function hash_password(password)
    local alphabet="./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
    local bytes=random_bytes(16); local salt={}
    for i=1,16 do local p=bytes:byte(i)%64+1; salt[i]=alphabet:sub(p,p) end
    local hashed=nixio.crypt(password,"$6$"..table.concat(salt).."$")
    logic.require(type(hashed)=="string" and hashed:match("^%$6%$[^$]+%$[./A-Za-z0-9]+$"),"hash_failed")
    return hashed
end
local function write_users(s,users)
    local keep,previous={},{}
    for _,user in ipairs(s.users) do previous[user.id]=user end
    for _,user in ipairs(users) do
        local id=user.id
        if not id then id=s.cursor:add("ocserv","ocservusers"); logic.require(id,"write_failed") end
        keep[id]=true
        -- Preserve untouched malformed records so one account can be repaired
        -- or deleted independently. Changed records always use strict validation.
        if user.name and not logic.equal(user,previous[id]) then
            logic.require(s.cursor:set("ocserv",id,"name",user.name),"write_failed")
            logic.require(s.cursor:set("ocserv",id,"group",user.group or "*"),"write_failed")
            logic.require(s.cursor:set("ocserv",id,"password",user.password),"write_failed")
            logic.require(s.cursor:set("ocserv",id,"access",access.mode(user.access)),"write_failed")
        end
    end
    for _,user in ipairs(s.users) do if not keep[user.id] then logic.require(s.cursor:delete("ocserv",user.id),"write_failed") end end
end
local function change_user(s,request)
    logic.require((s.config.auth or "plain")=="plain","plain_auth_required")
    local was_running=running()
    if was_running then logic.require(logic.standard_auth(read(runtime_path) or ""),"custom_auth_file") end
    local users,revoke=logic.change_user(s.users,request,hash_password)
    if logic.equal(users,s.users) then return {effect="unchanged"} end
    if was_running and revoke then logic.require(capabilities().terminate,"upgrade_required") end
    return transaction(s,was_running,function(mark)
        write_users(s,users); commit(s)
        local retained={}
        for _,user in ipairs(users) do if logic.user_status(user).enabled then retained[user.name]=true end end
        if s.config.account_policy=="1" then
            directory(access.directory)
            local settings=logic.settings(s.config,s.dns,s.routes)
            for _,user in ipairs(users) do
                if retained[user.name] and user.name==request.name then
                    local value=access.profile(settings,user,s.dns)
                    local path=access.directory.."/"..user.name
                    local before=read(path)
                    if before~=value then configuration.replace(s.journal,"user_"..user.name,before,value) end
                end
            end
            if revoke then
                -- Revoke is irreversible. A failed transaction must restart the
                -- restored daemon rather than leave old sessions silently gated.
                mark()
                require("ocserv.access_runtime").revoke(revoke)
            end
        end
        for _,user in ipairs(s.users) do
            if logic.username(user.name) and not retained[user.name] then
                local before=read(access.directory.."/"..user.name)
                if before then configuration.replace(s.journal,"user_"..user.name,before,false) end
            end
        end
        if not fs.stat("/var/etc") then logic.require(fs.mkdir("/var/etc","755"),"write_failed") end
        configuration.replace(s.journal,"passwd",s.old_passwd,logic.passwd(users))
        local effect=was_running and "updated_live" or "saved"
        if was_running and revoke then
            mark()
            local code=run({occtl,"terminate","user",revoke},5)
            if code~=0 then
                -- occtl also returns 1 when an offline user has no remaining cookies.
                -- Verify the complete session list before treating that case as success.
                logic.require(sessions.absent(revoke),"terminate_failed")
            end
            effect="terminated"
        end
        return {effect=effect}
    end)
end
    return change_user
end
return M

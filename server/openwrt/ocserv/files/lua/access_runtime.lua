-- SPDX-License-Identifier: GPL-3.0-or-later
-- Event-driven enforcement. Session hooks use their own lock: terminating a
-- session while holding the management lease must never deadlock its hook.
local fs=require "nixio.fs"
local nixio=require "nixio"
local json=require "luci.jsonc"
local logic=require "ocserv.logic"
local access=require "ocserv.access"
local storage=require "ocserv.storage"
local run=require("ocserv.process").run
local M={root="/var/run/ocserv-access"}
local nft="/usr/sbin/nft"
local routing=require "ocserv.access_routes"
local function execute(args) logic.require(run(args,8)==0,"access_apply_failed") end
local function locked(action)
    storage.directory(M.root)
    local file=nixio.open(M.root.."/lock",nixio.open_flags("wronly","creat"),"600")
    logic.require(file,"write_failed")
    local acquired=false
    for _=1,50 do if file:lock("tlock") then acquired=true; break end nixio.poll({},100) end
    if not acquired then file:close(); logic.fail("busy") end
    local ok,result=pcall(action)
    file:lock("ulock"); file:close()
    if not ok then error(result,0) end
    return result
end
function M.settings()
    local c=require("uci").cursor()
    logic.require(c:load("ocserv"),"unknown_schema")
    local dns,routes,users={},{},{}
    c:foreach("ocserv","dns",function(row) dns[#dns+1]=row end)
    c:foreach("ocserv","routes",function(row) routes[#routes+1]=row end)
    c:foreach("ocserv","ocservusers",function(row) users[#users+1]=row end)
    local s=logic.settings(c:get_all("ocserv","config") or {},dns,routes)
    local normalized=logic.validate_settings(s)
    for key,value in pairs(normalized) do s[key]=value end
    return s,users,dns
end
function M.topology(s)
    local pools=access.validate(s,"all")
    local code,out=run({"/bin/ubus","call","network.interface.lan","status"},4)
    local lan=code==0 and json.parse(out)
    logic.require(type(lan)=="table" and lan.up and type(lan["ipv4-address"])=="table","access_topology_changed")
    local device=lan.l3_device or lan.device
    logic.require(type(device)=="string" and #device<=15 and device:match("^[A-Za-z0-9_.-]+$"),"access_topology_changed")
    local address
    for _,row in ipairs(lan["ipv4-address"]) do
        if tonumber(row.mask)==pools.home.prefix and access.contains(pools.home,row.address) then address=row.address; break end
    end
    logic.require(address and address~=s.direct_gateway and address~=s.direct_dns,"access_topology_changed")
    if s.proxy_mode=="gateway" then logic.require(address~=s.proxy_gateway and address~=s.proxy_dns,"access_invalid_proxy_gateway") end
    -- Only the tested side-router topology is managed; never guess a WAN path.
    local rc,wan=run({"/bin/ubus","call","network.interface.wan","status"},3)
    wan=rc==0 and json.parse(wan)
    logic.require(not (type(wan)=="table" and wan.up),"guard_side_router_only")
    for _,name in ipairs({"shortcut_fe","shortcut_fe_ipv6","fast_classifier","sfe"}) do
        logic.require(not fs.stat("/sys/module/"..name),"guard_extra_offload")
    end
    return device,address
end
local function batch(text)
    local path=M.root.."/change.nft"
    storage.atomic(path,text,2*1024*1024)
    local code=run({nft,"-f",path},5)
    fs.remove(path)
    logic.require(code==0,"access_apply_failed")
end
local function records()
    local result={}
    for file in fs.dir(M.root) do
        local id=file:match("^(%d+)%.session$")
        if id then
            local raw=storage.read(M.root.."/"..file,512) or ""
            local name,index,address,mode=raw:match("^([%w_.@-]+) (%d+) ([%d.]+) (direct)\n$")
            if not name then name,index,address,mode=raw:match("^([%w_.@-]+) (%d+) ([%d.]+) (proxy)\n$") end
            logic.require(name and logic.username(name) and logic.ipv4(address) and tonumber(index)>0,"access_state_invalid")
            result[#result+1]={id=id,name=name,index=index,address=address,mode=mode}
            logic.require(#result<=8192,"access_state_invalid")
        end
    end
    return result
end
local function element(record) return record.index.." . "..record.address end
local function remove_records(all,selected)
    local keep,removed,changes={},{},{}
    for _,record in ipairs(all) do
        local key=record.mode.." "..element(record)
        if not selected(record) then keep[key]=true end
    end
    for _,record in ipairs(all) do
        if selected(record) then
            local key=record.mode.." "..element(record)
            if not keep[key] and not removed[key] then
                changes[#changes+1]="destroy element inet "..access.table.." "..record.mode.." { "..element(record).." }\n"
                removed[key]=true
            end
        end
    end
    -- One atomic nft batch precedes any ownership deletion. Failure retains
    -- every record for retry; shared bindings belonging to survivors stay live.
    if #changes>0 then batch(table.concat(changes)) end
    for _,record in ipairs(all) do
        if selected(record) then storage.remove(M.root.."/"..record.id..".session") end
    end
end
function M.revoke(username)
    return locked(function()
        remove_records(records(),function(record)return record.name==username end)
    end)
end
function M.event(env)
    return locked(function()
        local id=env.ID
        logic.require(type(id)=="string" and #id<=20 and id:match("^%d+$"),"access_state_invalid")
        local path=M.root.."/"..id..".session"
        if env.REASON=="disconnect" then
            if storage.read(path,512) then
                remove_records(records(),function(record)return record.id==id end)
            end
            return
        end
        logic.require(env.REASON=="connect","bad_action")
        local s,users=M.settings()
        if s.account_policy~="1" then return end
        local user
        for _,row in ipairs(users) do if row.name==env.USERNAME then logic.require(not user,"duplicate_user"); user=row end end
        logic.require(user and logic.password_hash(user.password),"access_denied")
        local mode=access.mode(user.access)
        logic.require(access.contains(access.validate(s,"all")[mode],env.IP_REMOTE),"access_denied")
        logic.require(not env.IPV6_REMOTE or env.IPV6_REMOTE=="","access_denied")
        logic.require(type(env.DEVICE)=="string" and #env.DEVICE<=15 and env.DEVICE:match("^vpns[%w_.-]+$"),"access_denied")
        local index=(storage.read("/sys/class/net/"..env.DEVICE.."/ifindex",32) or ""):match("^(%d+)%s*$")
        logic.require(index and tonumber(index)>0,"access_denied")
        logic.require(not storage.read(path,512),"access_state_invalid")
        local count=0
        for file in fs.dir(M.root) do
            if file:match("^%d+%.session$") then count=count+1 end
            logic.require(count<8192,"access_state_invalid")
        end
        -- Persist ownership first. If nft fails, the connection is refused and
        -- the following disconnect/revoke can clean any partially applied state.
        storage.atomic(path,user.name.." "..index.." "..env.IP_REMOTE.." "..mode.."\n")
        batch("add element inet "..access.table.." "..mode.." { "..index.." . "..env.IP_REMOTE.." }\n")
    end)
end
function M.prepare()
    return locked(function()
        local s,users,dns=M.settings()
        if s.account_policy~="1" then
            routing.clear()
            if run({nft,"list","table","inet",access.table},3)==0 then execute({nft,"delete","table","inet",access.table}) end
            fs.remove(access.rules)
            return
        end
        local device,address=M.topology(s)
        local c=require("uci").cursor()
        local adapter=require "ocserv.access_proxy"
        logic.require(adapter.matches(c,adapter.plan(c,s)),"access_proxy_acl_conflict")
        storage.directory(access.directory)
        local keep={}
        for _,user in ipairs(users) do
            logic.require(logic.username(user.name) and not keep[user.name],"invalid_existing_user")
            keep[user.name]=true
            storage.keep(access.directory.."/"..user.name,access.profile(s,user,dns))
        end
        for file in fs.dir(access.directory) do if logic.username(file) and not keep[file] then storage.remove(access.directory.."/"..file) end end
        storage.keep(access.rules,access.nft(s,device))
        execute({nft,"-c","-f",access.rules})
        execute({nft,"-f",access.rules})
        local function gate() batch("flush set inet "..access.table.." direct\nflush set inet "..access.table.." proxy\n") end
        local ok,err=pcall(routing.apply,s,device,address,gate)
        if not ok then gate();error(err,0) end
    end)
end
function M.stop()
    return locked(function()
        if run({nft,"list","table","inet",access.table},3)==0 then
            batch("flush set inet "..access.table.." direct\nflush set inet "..access.table.." proxy\n")
        end
        for _,record in ipairs(records()) do storage.remove(M.root.."/"..record.id..".session") end
    end)
end
function M.cleanup()
    return locked(function()
        routing.clear()
        if run({nft,"list","table","inet",access.table},3)==0 then execute({nft,"delete","table","inet",access.table}) end
    end)
end
function M.restore_proxy(directory,delta)
    logic.require(type(directory)=="string" and directory:sub(1,1)=="/" and type(delta)=="string", "bad_request")
    local c=require("uci").cursor(directory,delta)
    logic.require(c:get_confdir()==directory and c:get_savedir()==delta,"write_failed")
    local adapter=require "ocserv.access_proxy"
    -- Uninstaller stages templates beside the UCI files before publishing them.
    local plan=adapter.plan(c,{account_policy="0"},function(path)
        local name=path:match("^/etc/(%w+)/ucode/hijack%.ut$")
        return storage.read(directory.."/"..name.."-template")
    end)
    adapter.apply(c,plan)
    if plan then
        logic.require(c:commit(plan.name),"write_failed")
        if plan.file then storage.atomic(directory.."/"..plan.name.."-template",plan.file.after) end
    end
end
return M

-- SPDX-License-Identifier: GPL-3.0-or-later
-- Session ownership and its binding index. Callers hold the access hook lock.
-- The session files are authoritative; a durable dirty marker makes interrupted
-- multi-file updates recoverable without scanning sessions on every disconnect.
local fs=require "nixio.fs"
local storage=require "ocserv.storage"
local logic=require "ocserv.logic"
local M={limit=8192}
local function valid_id(id) return type(id)=="string" and #id<=20 and id:match("^%d+$") end
local function binding(record) return "binding-"..record.mode.."-"..record.index.."-"..record.address..".owners" end
local function index_file(file) return file:match("^binding%-[%w.%-]+%.owners$") end
local function encode(owners)
    local ids={}
    for id in pairs(owners) do ids[#ids+1]=id end
    table.sort(ids)
    return #ids>0 and table.concat(ids,"\n").."\n" or nil
end
function M.open(root)
    local store={}
    local dirty=root.."/owners-dirty"
    local count_path=root.."/session-count"
    local raw_count=storage.read(count_path,16)
    local count=raw_count and tonumber(raw_count:match("^(%d+)\n$"))
    if count and count>M.limit then count=nil end
    function store.get(id)
        logic.require(valid_id(id),"access_state_invalid")
        local raw=storage.read(root.."/"..id..".session",512)
        if not raw then return end
        local name,index,address,mode=raw:match("^([%w_.@-]+) (%d+) ([%d.]+) (%a+)\n$")
        logic.require(name and logic.username(name) and logic.ipv4(address) and tonumber(index)>0 and
            (mode=="direct" or mode=="proxy"),"access_state_invalid")
        return {id=id,name=name,index=index,address=address,mode=mode}
    end
    function store.all()
        local records={}
        for file in fs.dir(root) do
            local id=file:match("^(%d+)%.session$")
            if id then
                logic.require(#records<M.limit,"access_state_invalid")
                records[#records+1]=store.get(id)
            end
        end
        return records
    end
    local function owners(file)
        local raw=storage.read(root.."/"..file,M.limit*21)
        if not raw then return {} end
        local result,count={},0
        logic.require(raw~="" and raw:sub(-1)=="\n","access_state_invalid")
        for id in raw:gmatch("([^\n]*)\n") do
            count=count+1
            logic.require(valid_id(id) and not result[id] and count<=M.limit,"access_state_invalid")
            result[id]=true
        end
        return result
    end
    local function save(file,ids)
        local raw=encode(ids)
        if raw then storage.atomic(root.."/"..file,raw)
        else storage.remove(root.."/"..file) end
    end
    if not count or storage.read(dirty,16) then
        storage.atomic(dirty,"1\n")
        local groups={}
        count=0
        for _,record in ipairs(store.all()) do
            count=count+1
            local key=binding(record)
            groups[key]=groups[key] or {}
            groups[key][record.id]=true
        end
        -- Rebuilding changes metadata only; it must never grant network access.
        for file in fs.dir(root) do
            if index_file(file) and not groups[file] then storage.remove(root.."/"..file) end
        end
        for file,ids in pairs(groups) do save(file,ids) end
        storage.atomic(count_path,tostring(count).."\n")
        storage.remove(dirty)
    end
    function store.add(record)
        logic.require(not store.get(record.id),"access_state_invalid")
        logic.require(count<M.limit,"access_state_invalid")
        local file=binding(record)
        local ids=owners(file)
        logic.require(not ids[record.id],"access_state_invalid")
        ids[record.id]=true
        storage.atomic(dirty,"1\n")
        storage.atomic(root.."/"..record.id..".session",record.name.." "..record.index.." "..record.address.." "..record.mode.."\n")
        save(file,ids)
        count=count+1
        storage.atomic(count_path,tostring(count).."\n")
        storage.remove(dirty)
    end
    function store.remove(records,apply)
        if #records==0 then return end
        logic.require(count>=#records,"access_state_invalid")
        local groups,bindings={},{}
        for _,record in ipairs(records) do
            local file=binding(record)
            if not groups[file] then groups[file]=owners(file); bindings[file]=record end
            logic.require(groups[file][record.id],"access_state_invalid")
            groups[file][record.id]=nil
        end
        local removed={}
        for file,ids in pairs(groups) do
            if not next(ids) then removed[#removed+1]=bindings[file] end
        end
        -- Revoke in one nft transaction first. On failure all ownership survives
        -- for retry. Surviving sessions keep their shared binding authorized.
        apply(removed)
        storage.atomic(dirty,"1\n")
        for _,record in ipairs(records) do storage.remove(root.."/"..record.id..".session") end
        for file,ids in pairs(groups) do save(file,ids) end
        count=count-#records
        storage.atomic(count_path,tostring(count).."\n")
        storage.remove(dirty)
    end
    function store.clear()
        storage.atomic(dirty,"1\n")
        for file in fs.dir(root) do
            if file:match("^%d+%.session$") or index_file(file) then storage.remove(root.."/"..file) end
        end
        count=0
        storage.atomic(count_path,"0\n")
        storage.remove(dirty)
    end
    return store
end
return M

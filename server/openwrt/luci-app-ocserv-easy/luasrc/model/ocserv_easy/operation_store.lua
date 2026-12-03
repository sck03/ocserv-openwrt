-- SPDX-License-Identifier: GPL-3.0-or-later
-- Receipt persistence is independent of execution. Callers serialize writes
-- with the operation lease; reads only inspect an atomic, bounded snapshot.
local json=require "luci.jsonc"
local storage=require "ocserv.storage"
local logic=require "ocserv.logic"
local path="/var/run/ocserv-easy/operation.json"
local M={limit=32,ttl=1800}
local function receipt(value,completed)
    return type(value)=="table" and type(value.id)=="string" and #value.id==32 and
        value.id:match("^[a-f0-9]+$") and type(value.owner)=="string" and
        (value.phase=="succeeded" or value.phase=="failed" or
            not completed and (value.phase=="queued" or value.phase=="running")) and
        (not completed and value.finished==nil or type(value.finished)=="number") and
        (completed or type(value.created)=="number")
end
function M.read()
    local raw=storage.read(path)
    if not raw then return {completed={}} end
    local state=json.parse(raw)
    logic.require(type(state)=="table" and logic.array(state.completed,M.limit) and
        (state.active==nil or receipt(state.active,false)),"operation_state_invalid")
    local seen={}
    if state.active then seen[state.active.id]=true end
    for _,value in ipairs(state.completed) do
        logic.require(receipt(value,true) and not seen[value.id],"operation_state_invalid")
        seen[value.id]=true
    end
    return state
end
function M.find(state,id,now)
    local active=state.active
    if active and active.id==id and (not active.finished or now-active.finished<=M.ttl) then return active end
    for _,receipt in ipairs(state.completed) do
        if receipt.id==id and now-receipt.finished<=M.ttl then return receipt end
    end
end
function M.archive(state,view,now)
    local active=state.active
    if not active then return end
    state.completed[#state.completed+1]={id=active.id,owner=active.owner,
        phase=view.phase,result=view.result,error=view.error,finished=active.finished or now}
    state.active=nil
end
function M.save(state,now)
    local retained={}
    for _,receipt in ipairs(state.completed) do
        if now-receipt.finished<=M.ttl then retained[#retained+1]=receipt end
    end
    while #retained>M.limit do table.remove(retained,1) end
    state.completed=retained
    storage.atomic(path,json.stringify(state))
end
return M

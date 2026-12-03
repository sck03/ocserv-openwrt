-- SPDX-License-Identifier: GPL-3.0-or-later
-- One bounded, volatile receipt; procd owns execution independently of HTTP.
-- Settings/service jobs never carry account passwords. No automatic replay.
local nixio=require "nixio"
local json=require "luci.jsonc"
local logic=require "ocserv.logic"
local storage=require "ocserv.storage"
local lease=require "luci.model.ocserv_easy.lease"
local run=require("ocserv.process").run
local root="/var/run/ocserv-easy"
local path=root.."/operation.json"
local M={}
local function now() return nixio.sysinfo().uptime end
local function valid(id) return type(id)=="string" and #id==32 and id:match("^[a-f0-9]+$") end
local function read()
    local raw=storage.read(path)
    return raw and json.parse(raw)
end
local function save(state) storage.atomic(path,json.stringify(state)) end
local function identity(pid)
    local raw=storage.read("/proc/"..pid.."/stat",4096)
    local fields=raw and raw:match("^%d+ %(.+%) (.+)$")
    local n=0
    for value in (fields or ""):gmatch("%S+") do
        n=n+1; if n==20 then return value end -- Linux stat field 22: starttime.
    end
end
local function view(state)
    if not state then return nil end
    local phase,error=state.phase,state.error
    if phase=="queued" and now()-state.created>30 or
        phase=="running" and identity(state.pid)~=state.identity then
        phase,error="failed","operation_interrupted"
    end
    return {id=state.id,phase=phase,result=state.result,error=error}
end
local function locked(fn,attempts)
    local lock,code=lease.acquire(attempts or 1,100,root.."/operation.lock")
    logic.require(lock,code)
    local ok,result=pcall(fn)
    lease.release(lock)
    if not ok then error(result,0) end
    return result
end
function M.supports(request)
    return request.action=="settings" or request.action=="initcerts" or request.action=="service"
end
function M.status(id,owner)
    logic.require(valid(id),"bad_request")
    local state=read()
    logic.require(state and state.id==id and state.owner==owner,"operation_unknown")
    return view(state)
end
function M.submit(request,admin,owner)
    logic.require(M.supports(request) and valid(request.operation_id),"bad_request")
    local launch
    local receipt=locked(function()
        local previous=read()
        if previous and previous.id==request.operation_id then
            logic.require(previous.owner==owner,"forbidden")
            return view(previous)
        end
        local current=view(previous)
        logic.require(not current or current.phase=="succeeded" or current.phase=="failed","busy")
        -- Only the declared use-case inputs enter the receipt, never extra fields.
        local clean={action=request.action,revision=request.revision,settings=request.settings,
            command=request.command,allow_restart=request.allow_restart,impact_token=request.impact_token}
        local state={id=request.operation_id,owner=owner,admin=admin,request=clean,phase="queued",created=now()}
        save(state)
        launch=state.id
        return view(state)
    end)
    -- Release the receipt lock before procd can launch a fast worker.
    -- A startup timeout is uncertain: preserve the receipt and query it.
    if launch then run({"/etc/init.d/ocserv-easy-operation","start",launch},5) end
    return receipt
end
function M.work(id)
    local state=locked(function()
        local state=read()
        if not state or state.id~=id or state.phase~="queued" or now()-state.created>30 then return end
        state.phase="running";state.pid=nixio.getpid();state.identity=identity(state.pid)
        logic.require(state.identity,"operation_interrupted")
        save(state)
        return state
    end,100)
    if not state then return end
    local request=state.request
    state.request=nil;save(state)
    local backend=require "luci.model.ocserv_easy.backend"
    local ok,result
    -- Only lease contention may be retried: no mutation has begun in that case.
    for attempt=1,50 do
        ok,result=pcall(backend.action,request,state.admin)
        if ok or type(result)~="table" or result.code~="busy" then break end
        nixio.poll({},100)
    end
    state.phase=ok and "succeeded" or "failed"
    if ok then state.result=result
    else state.error=type(result)=="table" and result.code or "internal_error" end
    save(state)
end
return M

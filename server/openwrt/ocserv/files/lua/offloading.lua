-- SPDX-License-Identifier: GPL-3.0-or-later
-- Ownership is stored with ocserv UCI, committed with the firewall transaction.
-- Also copied into the package-independent uninstaller.
local function require_ok(value, code)
    if not value then error({code=code}, 0) end
end
local M = {}
local kind = "ocserv_offloading"
local keys = {flow_offloading="software", flow_offloading_hw="hardware"}
local function saved(value) return value == nil and "absent" or value end
local function valid(value) return value=="0" or value=="1" or value=="absent" end

function M.plan(cursor, enabled)
    local records, defaults = {}, {}
    cursor:foreach("ocserv",kind,function(row)
        require_ok(row.version=="1" and type(row.source)=="string" and row.source:match("^[%w_]+$") and
            valid(row.software) and valid(row.hardware) and not records[row.source],"offloading_state_invalid")
        records[row.source]=row
    end)
    cursor:foreach("firewall","defaults",function(row) defaults[row[".name"]]=row end)
    local plan={writes={},add={},remove={},preserved=0,impact="none",owned=0}
    for _ in pairs(records) do plan.owned=plan.owned+1 end
    local function write(id,key,value)
        plan.writes[#plan.writes+1]={id=id,key=key,value=value}
    end
    if enabled then
        for id,row in pairs(defaults) do
            if not records[id] then
                require_ok(valid(saved(row.flow_offloading)) and valid(saved(row.flow_offloading_hw)),"offloading_state_invalid")
                plan.add[#plan.add+1]={source=id,version="1",software=saved(row.flow_offloading),hardware=saved(row.flow_offloading_hw)}
            end
            for key in pairs(keys) do if row[key]~="0" then write(id,key,"0") end end
        end
        if #plan.writes>0 then plan.impact="disable" end
    else
        for id,record in pairs(records) do
            local row=defaults[id]
            if row then
                for key,field in pairs(keys) do
                    local before=record[field]
                    if saved(row[key])~=before then
                        -- Release only values we still own; keep later external edits.
                        if row[key]=="0" then write(id,key,before)
                        else plan.preserved=plan.preserved+1 end
                    end
                end
            end
            plan.remove[#plan.remove+1]=record[".name"]
        end
        if #plan.writes>0 then plan.impact="restore" end
    end
    plan.changed=#plan.writes>0 or #plan.add>0 or #plan.remove>0
    return plan
end

function M.status(cursor, enabled)
    local ok,plan=pcall(M.plan,cursor,false)
    if not ok then return {valid=false,enabled=enabled} end
    return {valid=true,enabled=enabled,owned=plan.owned,external_changes=plan.preserved}
end

function M.apply(cursor, plan)
    for _,row in ipairs(plan.add) do
        local id=cursor:add("ocserv",kind)
        require_ok(id,"write_failed")
        for key,value in pairs(row) do require_ok(cursor:set("ocserv",id,key,value),"write_failed") end
    end
    for _,change in ipairs(plan.writes) do
        if change.value=="absent" then require_ok(cursor:delete("firewall",change.id,change.key),"write_failed")
        else require_ok(cursor:set("firewall",change.id,change.key,change.value),"write_failed") end
    end
    for _,id in ipairs(plan.remove) do require_ok(cursor:delete("ocserv",id),"write_failed") end
end
return M

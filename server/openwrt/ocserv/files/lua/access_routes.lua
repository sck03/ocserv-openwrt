-- SPDX-License-Identifier: GPL-3.0-or-later
-- Own only the reserved source rules and table; never flush another editor's routes.
local access=require "ocserv.access"
local logic=require "ocserv.logic"
local storage=require "ocserv.storage"
local json=require "luci.jsonc"
local run=require("ocserv.process").run
local M={path="/var/run/ocserv-access/routes.json"}
local ip="/sbin/ip"
local function execute(args) logic.require(run(args,8)==0,"access_apply_failed") end
local function key(row,fields)
    local values={}
    for _,field in ipairs(fields) do values[#values+1]=tostring(row[field] or "") end
    return table.concat(values,"|")
end
local function rule_key(row)
    local function prefix(address,bits)
        if not address then return "all" end
        return bits and address.."/"..bits or address
    end
    return key({priority=row.priority,src=prefix(row.src,row.srclen),dst=prefix(row.dst,row.dstlen),table=row.table},
        {"priority","src","dst","table"})
end
local function route_key(row)
    return key({type=row.type or "unicast",dst=row.dst,gateway=row.gateway,dev=row.dev,
        prefsrc=row.prefsrc,metric=row.metric or 0,table=row.table or tonumber(access.route_table)},{"type","dst","gateway","dev","prefsrc","metric","table"})
end
local function entries(s)
    logic.require(type(s)=="table" and s.version==2,"access_state_invalid")
    for _,name in ipairs({"direct","proxy","home"}) do
        logic.require(type(s[name])=="string","access_state_invalid")
        local address,mask=s[name]:match("^([^/]+)/(%d+)$")
        logic.require(address and access.pool(address,mask).cidr==s[name],"access_state_invalid")
    end
    logic.require(logic.ipv4(s.gateway) and logic.ipv4(s.address) and type(s.device)=="string" and
        #s.device<=15 and s.device:match("^[A-Za-z0-9_.-]+$"),"access_state_invalid")
    local rules={
        {priority=tonumber(access.priorities.home),src=s.direct,dst=s.home,table=tonumber(access.route_table)},
        {priority=tonumber(access.priorities.home),src=s.proxy,dst=s.home,table=tonumber(access.route_table)},
        {priority=tonumber(access.priorities.direct),src=s.direct,table=tonumber(access.route_table)}}
    local routes={
        {dst=s.home,dev=s.device,prefsrc=s.address},
        {type="unreachable",dst="default",metric=42760},
        {dst="default",gateway=s.gateway,dev=s.device,metric=10}}
    if s.proxy_gateway then
        logic.require(logic.ipv4(s.proxy_gateway),"access_state_invalid")
        rules[#rules+1]={priority=tonumber(access.priorities.proxy),src=s.proxy,table=tonumber(access.proxy_route_table)}
        routes[#routes+1]={dst=s.home,dev=s.device,prefsrc=s.address,table=tonumber(access.proxy_route_table)}
        routes[#routes+1]={type="unreachable",dst="default",metric=42760,table=tonumber(access.proxy_route_table)}
        routes[#routes+1]={dst="default",gateway=s.proxy_gateway,dev=s.device,metric=10,table=tonumber(access.proxy_route_table)}
    end
    return rules,routes
end
local function read_table(kind,table_id)
    local args={ip,"-j","-4",kind,"show"}
    if kind=="route" then args[#args+1]="table";args[#args+1]=table_id end
    local code,out=run(args,3)
    if kind=="route" and code~=0 then
        -- iproute2 6.18 on OpenWrt omits the extended error and prints only
        -- "Dump terminated" for an absent table. Verify absence numerically;
        -- never mistake an arbitrary command failure for an empty table.
        local all_code,all_out=run({ip,"-N","-j","-4","route","show","table","all"},3)
        local all=all_code==0 and json.parse(all_out)
        logic.require(type(all)=="table","access_route_conflict")
        for _,row in ipairs(all) do logic.require(tonumber(row.table)~=tonumber(table_id),"access_route_conflict") end
        return {}
    end
    local rows=code==0 and json.parse(out)
    logic.require(type(rows)=="table","access_route_conflict")
    return rows
end
local function read(kind)
    if kind=="rule" then return read_table(kind) end
    local rows={}
    for _,table_id in ipairs({access.route_table,access.proxy_route_table}) do
        for _,row in ipairs(read_table(kind,table_id)) do
            logic.require(not row.table or tonumber(row.table)==tonumber(table_id),"access_route_conflict")
            row.table=tonumber(table_id);rows[#rows+1]=row
        end
    end
    return rows
end
local function preemptions()
    for _,row in ipairs(read("rule")) do
        local priority=tonumber(row.priority)
        if priority and priority<tonumber(access.priorities.home) then
            local local_rule=priority==0 and (row.table=="local" or tonumber(row.table)==255) and row.src=="all" and not row.dst
            local mark,mask=tonumber(row.fwmark),tonumber(row.fwmask) or 4294967295
            local nonzero=false
            if mark and mark>0 and mark<=4294967295 then
                for _=1,32 do
                    if mark%2==1 and mask%2==1 then nonzero=true;break end
                    mark=math.floor(mark/2);mask=math.floor(mask/2)
                end
            end
            -- Direct and home-LAN packets have mark 0 before routing. Keep
            -- proxy mark rules, but reject any earlier rule that can capture 0.
            logic.require(local_rule or nonzero,"access_route_conflict")
            local allowed={priority=true,src=true,srclen=true,dst=true,dstlen=true,table=true,protocol=true,fwmark=true,fwmask=true}
            for field in pairs(row) do logic.require(allowed[field],"access_route_conflict") end
            logic.require(not local_rule or not row.fwmark,"access_route_conflict")
        end
    end
end
local function owned()
    local raw=storage.read(M.path,4096)
    local spec=raw and json.parse(raw)
    logic.require(not raw or spec,"access_state_invalid")
    local rules,routes={},{}
    if spec then rules,routes=entries(spec) end
    local expected,found={rule={},route={}},{rule={},route={}}
    for _,row in ipairs(rules) do expected.rule[rule_key(row)]=true end
    for _,row in ipairs(routes) do expected.route[route_key(row)]=true end
    for _,kind in ipairs({"rule","route"}) do
        for _,row in ipairs(read(kind)) do
            if kind=="route" or tonumber(row.priority)==1100 or tonumber(row.priority)==1101 or tonumber(row.priority)==1102 or tonumber(row.table)==177 or tonumber(row.table)==187 then
                local k=kind=="rule" and rule_key(row) or route_key(row)
                logic.require(expected[kind][k] and not found[kind][k],"access_route_conflict")
                local allowed=kind=="rule" and {priority=true,src=true,srclen=true,dst=true,dstlen=true,table=true,protocol=true} or
                    {type=true,dst=true,gateway=true,dev=true,prefsrc=true,metric=true,protocol=true,scope=true,flags=true,table=true}
                logic.require(not row.table or tonumber(row.table)==tonumber(access.route_table) or tonumber(row.table)==tonumber(access.proxy_route_table),"access_route_conflict")
                for field in pairs(row) do logic.require(allowed[field],"access_route_conflict") end
                logic.require(not row.flags or #row.flags==0,"access_route_conflict")
                found[kind][k]=true
            end
        end
    end
    return spec,rules,routes,found
end
local function command(kind,operation,row)
    local args={ip,"-4",kind,operation}
    local function add(a,b) args[#args+1]=a;if b then args[#args+1]=tostring(b) end end
    if kind=="rule" then
        add("priority",row.priority);add("from",row.src)
        if row.dst then add("to",row.dst) end
    else
        if row.type then add(row.type) end
        add(row.dst)
        if row.gateway then add("via",row.gateway) end
        if row.dev then add("dev",row.dev) end
        if row.prefsrc then add("src",row.prefsrc) end
        if row.metric then add("metric",row.metric) end
    end
    add("table",row.table or access.route_table)
    execute(args)
end
function M.clear()
    if not storage.read(M.path,4096) then return end
    local spec,rules,routes,found=owned()
    if not spec then return end
    for _,row in ipairs(rules) do if found.rule[rule_key(row)] then command("rule","del",row) end end
    for _,row in ipairs(routes) do if found.route[route_key(row)] then command("route","del",row) end end
    storage.remove(M.path)
end
function M.apply(s,device,address,gate)
    preemptions()
    local pools=access.validate(s,"all")
    local spec={version=2,direct=pools.direct.cidr,proxy=pools.proxy.cidr,home=pools.home.cidr,
        gateway=s.direct_gateway,device=device,address=address,proxy_gateway=s.proxy_mode=="gateway" and s.proxy_gateway or nil}
    local previous,_,_,found=owned()
    local rules,routes=entries(spec)
    local complete=logic.equal(previous,spec)
    for _,row in ipairs(rules) do complete=complete and found.rule[rule_key(row)] end
    for _,row in ipairs(routes) do complete=complete and found.route[route_key(row)] end
    if complete then return end
    -- No live binding may reach a transparent proxy while a source rule is absent.
    gate()
    if previous and not logic.equal(previous,spec) then M.clear();found={rule={},route={}} end
    storage.atomic(M.path,json.stringify(spec))
    for _,row in ipairs(routes) do if not found.route[route_key(row)] then command("route","add",row) end end
    for _,row in ipairs(rules) do if not found.rule[rule_key(row)] then command("rule","add",row) end end
end
return M

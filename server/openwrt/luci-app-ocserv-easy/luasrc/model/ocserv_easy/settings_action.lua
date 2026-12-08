-- SPDX-License-Identifier: GPL-3.0-or-later
-- Settings planning and application use the same proxy/configuration snapshot.
local logic=require "ocserv.logic"
local access_proxy=require "ocserv.access_proxy"
local storage=require "ocserv.storage"
local configuration=require "luci.model.ocserv_easy.configuration"
local firewall=require "luci.model.ocserv_easy.firewall"
local proxy=require "luci.model.ocserv_easy.proxy"
local runtime=require "ocserv.runtime"
local registry=require "ocserv.proxy_registry"
local run=require("ocserv.process").run
local read=storage.read
local M={}
function M.new(context)
    local running,transaction,commit=context.running,context.transaction,context.commit
    local commit_firewall,reload_firewall=context.commit_firewall,context.reload_firewall
    local initcerts,restart,wait_running,wait_proxy=context.initcerts,context.restart,context.wait_running,context.wait_proxy
local managed={}
for _,key in ipairs({"tcp-port","udp-port","max-clients","max-same-clients","dpd","ipv4-network","ipv4-netmask","ipv6-network","dns","route","auth","compression","predictable-ips","cisco-client-compat","default-domain"}) do managed[key]=true end
for _,key in ipairs({"server-cert","server-key","split-dns","tunnel-all-dns","ping-leases","listen-mptcp","rx-data-per-sec","tx-data-per-sec"}) do managed[key]=true end
local function apply_settings(s,request)
    local values,dns,routes=logic.validate_settings(request.settings)
    for line in (s.extra.."\n"):gmatch("([^\n]*)\n") do
        logic.require(not managed[line:match("^%s*([%w-]+)%s*=")],"custom_override")
    end
    local previous=logic.settings(s.config,s.dns,s.routes)
    local proposed=logic.settings(values,dns,routes)
    -- Plan from the same bytes that the durable transaction will compare.
    -- Proxy editors do not share the VPN management lease. Include selection in
    -- the snapshot so switching engines cannot race an account-policy write.
    local proxy_files={}
    for _,name in ipairs(require("ocserv.proxy_registry").names(true)) do
        proxy_files[name]=read("/etc/config/"..name) or false
        s.cursor:unload(name)
        if proxy_files[name] then logic.require(s.cursor:load(name),"access_requires_proxy") end
    end
    local proxy_plan=access_proxy.plan(s.cursor,values,read)
    for name,raw in pairs(proxy_files) do logic.require(raw==(read("/etc/config/"..name) or false),"stale_revision") end
    local proxy_name=proxy_plan and proxy_plan.name
    s.proxy_raw=proxy_name and proxy_files[proxy_name] or nil
    local proxy_changed=not access_proxy.matches(s.cursor,proxy_plan)
    if values.account_policy=="1" then
        if values.proxy_mode~="gateway" then logic.require(proxy.select(s.cursor)==proxy_name,"access_requires_proxy") end
        require("ocserv.access_runtime").topology(proposed)
    end
    if proxy_plan then logic.require(s.proxy_raw,"access_requires_proxy") end
    local proxy_enabled=proxy_name and s.cursor:get(proxy_name,"config",require("ocserv.proxy_registry").get(proxy_name).option)=="1"
    proposed.easy_public_url=previous.easy_public_url
    local was_running=running()
    local firewall_aligned=s.firewall_loaded and s.firewall_raw~=nil and firewall.matches(s.cursor,proposed)
    local offloading=require("ocserv.offloading").plan(s.cursor,values.account_policy=="1")
    local impact,network_changed=require("luci.model.ocserv_easy.settings_impact").plan(
        previous,proposed,was_running,proxy_changed,firewall_aligned,offloading)
    impact.proxy_restart=proxy_changed and proxy_name or false
    local identity={s.revision,tostring(was_running),tostring(network_changed),tostring(firewall_aligned)}
    -- Bind confirmation to normalized values, not only to restart booleans.
    -- Length prefixes avoid collisions between adjacent scalar/array fields.
    local keys={};for key in pairs(values) do keys[#keys+1]=key end;table.sort(keys)
    local function add(value) identity[#identity+1]=#value..":"..value end
    for _,key in ipairs(keys) do add(key);add(values[key]) end
    add("dns");add(tostring(#dns))
    for _,row in ipairs(dns) do add(row.ip) end
    add("routes");add(tostring(#routes))
    for _,row in ipairs(routes) do add(row.ip);add(row.netmask) end
    for _,name in ipairs(registry.names(true)) do identity[#identity+1]=proxy_files[name] or "" end
    if proxy_plan and proxy_plan.file then identity[#identity+1]=proxy_plan.file.before or "" end
    local token=logic.revision(unpack(identity))
    if request.action=="settings_plan" then return {effect="settings_plan",impact=impact,impact_token=token,capacity=require("ocserv.capacity").describe(values),bandwidth=require("ocserv.bandwidth").plan(values)} end
    if request.impact_token then logic.require(request.impact_token==token,"stale_revision") end
    -- The published address is export metadata, independent of the live listener.
    if logic.equal(previous,proposed) and firewall_aligned and not proxy_changed then
        if values.easy_public_url==previous.easy_public_url then return {effect="unchanged"} end
        return transaction(s,running(),function()
            logic.require(s.cursor:set("ocserv","config","easy_public_url",values.easy_public_url),"write_failed")
            commit(s)
            return {effect="address_saved"}
        end)
    end
    if logic.equal(previous,proposed) and not proxy_changed then
        logic.require(s.firewall_loaded and s.firewall_raw~=nil,"firewall_unavailable")
        return transaction(s,running(),function(_,mark_firewall)
            if values.easy_public_url~=previous.easy_public_url then
                logic.require(s.cursor:set("ocserv","config","easy_public_url",values.easy_public_url),"write_failed")
            end
            local ok,code=firewall.apply(s.cursor,previous); logic.require(ok,code)
            commit(s)
            commit_firewall(s)
            reload_firewall(mark_firewall)
            return {effect="firewall_repaired"}
        end,true)
    end
    local config={}; for key,value in pairs(s.config) do config[key]=value end
    for key,value in pairs(values) do config[key]=value end
    local domain=s.cursor:get_first("dhcp","dnsmasq","domain","")
    local candidate=logic.render(s.template,s.extra,config,dns,routes,{domain=domain})
    logic.require(logic.standard_auth(candidate),"custom_auth_file")
    if was_running then logic.require(request.allow_restart==true,"restart_confirmation_required") end
    initcerts()
    runtime.check(candidate,logic.passwd(s.users),"/var/run/ocserv-easy/check")
    logic.require(s.firewall_loaded and s.firewall_raw~=nil,"firewall_unavailable")
    return transaction(s,was_running,function(mark,mark_firewall)
        local account_change=impact.account_rules
        if account_change and was_running then
            mark()
            logic.require(run({"/etc/init.d/ocserv","stop"},15)==0,"service_failed")
            wait_running(false,"service_failed")
        end
        for key,value in pairs(values) do logic.require(s.cursor:set("ocserv","config",key,value),"write_failed") end
        for _,row in ipairs(s.dns) do logic.require(s.cursor:delete("ocserv",row.id),"write_failed") end
        for _,row in ipairs(s.routes) do logic.require(s.cursor:delete("ocserv",row.id),"write_failed") end
        for _,row in ipairs(dns) do
            local id=s.cursor:add("ocserv","dns"); logic.require(id and s.cursor:set("ocserv",id,"ip",row.ip),"write_failed")
        end
        for _,row in ipairs(routes) do
            local id=s.cursor:add("ocserv","routes")
            logic.require(id and s.cursor:set("ocserv",id,"ip",row.ip) and s.cursor:set("ocserv",id,"netmask",row.netmask),"write_failed")
        end
        if impact.firewall_reload then
            local ok,code=firewall.apply(s.cursor,values); logic.require(ok,code)
        end
        commit(s)
        if proxy_changed then
            configuration.mark_proxy(s.journal,proxy_name)
            access_proxy.apply(s.cursor,proxy_plan)
            logic.require(s.cursor:commit(proxy_name),"write_failed")
            configuration.replace(s.journal,proxy_name,s.proxy_raw,read(s.stage.."/"..proxy_name))
            if proxy_plan.file then
                configuration.replace(s.journal,proxy_name.."_template",proxy_plan.file.before,proxy_plan.file.after)
            end
        end
        if account_change then
            configuration.mark(s.journal,"access")
            require("ocserv.access_runtime").prepare()
        end
        if impact.firewall_reload then
            commit_firewall(s)
            reload_firewall(mark_firewall)
        end
        if proxy_changed then
            logic.require(run({"/etc/init.d/"..proxy_name,"restart"},90)==0,"guard_proxy_failed")
            if proxy_enabled then wait_proxy(proxy_name,values.account_policy=="1","guard_proxy_failed") end
        end
        if was_running then restart(mark) end
        return {effect=was_running and "restarted" or "saved",impact=impact}
    end,impact.firewall_reload,proxy_name)
end
    return apply_settings
end
return M

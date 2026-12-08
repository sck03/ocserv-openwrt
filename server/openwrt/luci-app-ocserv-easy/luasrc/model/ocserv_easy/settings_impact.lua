-- SPDX-License-Identifier: GPL-3.0-or-later
-- Pure change classification. Planning and application consume the same result.
local logic=require "ocserv.logic"
local M={}
function M.plan(previous,proposed,running,proxy_changed,firewall_aligned,offloading)
    local changed=not logic.equal(previous,proposed) or proxy_changed
    local account_changed=false
    if previous.account_policy=="1" or proposed.account_policy=="1" then
        for key in pairs(require("ocserv.access").defaults) do
            if not logic.equal(previous[key],proposed[key]) then account_changed=true end
        end
        for _,key in ipairs({"ipaddr","netmask","dns","route_mode","routes"}) do
            if not logic.equal(previous[key],proposed[key]) then account_changed=true end
        end
        account_changed=account_changed or proxy_changed or not firewall_aligned
    end
    return {vpn_restart=running and changed,firewall_reload=not firewall_aligned,
        account_rules=account_changed,proxy_restart=false,next_start=changed and not running,
        flow_offloading=offloading.impact,offloading_preserved=offloading.preserved},changed
end
return M

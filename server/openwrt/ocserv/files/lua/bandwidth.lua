-- SPDX-License-Identifier: GPL-3.0-or-later
-- Conservative aggregate budgets use fixed shares, without a resident sampler.
local M={}
function M.plan(settings)
    local limit=tonumber(settings.max_clients)
    local result={}
    for _,direction in ipairs({"upload","download"}) do
        local rate=tonumber(settings[direction.."_kbps"] or "0")
        local budget=tonumber(settings["budget_"..direction.."_kbps"] or "0")
        local bytes=rate*125
        if budget>0 then
            local share=math.floor(budget*125/limit)
            require("ocserv.logic").require(share>=125,"bandwidth_budget_too_small")
            bytes=bytes>0 and math.min(bytes,share) or share
        end
        result[direction]={bytes_per_second=bytes,kbps=bytes/125,
            aggregate_kbps=bytes*limit/125,budget_kbps=budget}
    end
    return result
end
return M

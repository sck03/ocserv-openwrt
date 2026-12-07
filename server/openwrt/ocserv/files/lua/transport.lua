-- SPDX-License-Identifier: GPL-3.0-or-later
-- Kernel policy is a capability hint, never proof of negotiated subflows.
local M={}
function M.mptcp_kernel(value)
    value=type(value)=="string" and value:match("^%s*([01])%s*$") or nil
    return value=="1" and "enabled" or value=="0" and "disabled" or "unavailable"
end
return M

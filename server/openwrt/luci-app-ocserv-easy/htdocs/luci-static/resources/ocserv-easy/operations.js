/* SPDX-License-Identifier: GPL-3.0-or-later */
window.OcservEasyOperations = function (request, options) {
  "use strict";
  var key = "ocserv-easy-operation:" + options.base;
  // Hydrate once. Failed storage writes cannot erase the current receipt or
  // resurrect a completed one after removeItem fails.
  var memory = null;
  try { memory = sessionStorage.getItem(key); } catch (_) {}
  function pending() {
    return /^[a-f0-9]{32}$/.test(memory || "") ? memory : null;
  }
  function remember(id) {
    memory = id;
    try { if (id) sessionStorage.setItem(key, id); else sessionStorage.removeItem(key); } catch (_) {}
  }
  function pause(ms) { return new Promise(function (resolve) { setTimeout(resolve, ms); }); }
  async function follow(id, initial) {
    var receipt = initial, deadline = Date.now() + 1200000, failures = 0;
    while (Date.now() < deadline) {
      if (receipt) {
        if (receipt.id !== id || !["queued", "running", "succeeded", "failed"].includes(receipt.phase))
          throw { code: "interface_mismatch" };
        if (receipt.phase === "succeeded" || receipt.phase === "failed") {
          remember(null);
          if (receipt.phase === "failed") throw { code: receipt.error || "internal_error" };
          return receipt.result;
        }
      }
      await pause(Math.min(1500 * (2 ** failures), 10000));
      try {
        receipt = await request("operation?id=" + id);
        failures = 0;
      }
      catch (error) {
        if (!error.uncertain && ["operation_unknown", "forbidden", "operation_state_invalid", "bad_request"].includes(error.code)) {
          remember(null);
          throw error;
        }
        // Keep ambiguous receipts for an explicit refresh, never replay a write.
        if (!error.uncertain && !["network_error", "request_timeout", "invalid_response", "busy"].includes(error.code)) throw error;
        if (++failures >= 4) throw error;
        receipt = null;
      }
    }
    throw { code: "action_timeout" };
  }
  async function mutate(payload) {
    if (pending()) throw { code: "operation_pending" };
    if (!["settings", "initcerts", "service"].includes(payload.action))
      return request("action", payload);
    var bytes = new Uint8Array(16);
    crypto.getRandomValues(bytes);
    var id = Array.from(bytes, function (b) { return b.toString(16).padStart(2, "0"); }).join("");
    remember(id); // Persist only an opaque receipt ID, never form values.
    var receipt;
    try { receipt = await request("action", Object.assign({}, payload, { background: true, operation_id: id })); }
    catch (error) {
      // Only a definitive rejection proves the worker did not accept the write.
      if (!error.uncertain && ["forbidden", "bad_request", "busy", "stale_revision",
        "maintenance_pending", "invalid_settings", "operation_state_invalid"].includes(error.code)) remember(null);
      throw error;
    }
    return follow(id, receipt);
  }
  return { mutate: mutate, pending: pending, resume: function () { return follow(pending()); } };
};

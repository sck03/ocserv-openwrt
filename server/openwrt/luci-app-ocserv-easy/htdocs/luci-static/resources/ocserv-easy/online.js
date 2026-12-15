/* SPDX-License-Identifier: GPL-3.0-or-later */
window.OcservEasyOnline = function (slot, visibleState, render) {
  "use strict";
  var loaded = null, empty = [];
  function reset(state) {
    loaded = null;
    summary(state, state);
  }
  function summary(state, next) {
    state.online_count = next.online_count;
    state.online_version = next.online_version;
    state.online_error = next.online_error;
    if (!state.running || next.online_error || next.online_count === 0) {
      slot.cancel();
      loaded = next.online_error ? null : next.online_version;
      state.online = empty;
    }
    state.online_pending = !next.online_error && loaded !== next.online_version;
  }
  async function refresh(retry) {
    var owner = visibleState();
    if (!owner || !owner.online_pending || slot.pending) return;
    var expected = owner.online_version;
    try {
      var consumed = await slot.run(function (data) {
        if (visibleState() !== owner) return false;
        if (owner.online_version !== expected && data.online_version !== owner.online_version) return false;
        loaded = data.online_version;
        owner.online = data.online;
        summary(owner, data);
        render();
        return true;
      });
      if (consumed === false && !retry && visibleState() === owner && owner.online_version !== expected)
        await refresh(true);
    } catch (_) {
      if (visibleState() === owner) {
        fail(owner);
        render();
      }
    }
  }
  function fail(state) {
    state.online_error = true;
    summary(state, state);
  }
  return {reset: reset, summary: summary, refresh: refresh, cancel: slot.cancel, fail: fail};
};

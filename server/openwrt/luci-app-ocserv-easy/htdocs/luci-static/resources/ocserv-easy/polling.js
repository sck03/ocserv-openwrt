/* SPDX-License-Identifier: GPL-3.0-or-later */
window.OcservEasyPolling = function (poll, snapshot, tab) {
  "use strict";
  var timer;
  function delay(state) {
    var phase = state.guard && state.guard.phase;
    if (tab() === "guard" || ["queued", "applying", "pending", "restoring"].includes(phase)) return 3000;
    if (!state.running) return 20000;
    return tab() === "users" ? 5000 : 12000;
  }
  function schedule(immediate) {
    clearTimeout(timer);
    var state = snapshot();
    if (!state || document.hidden) return;
    timer = setTimeout(function () {
      schedule();
      poll();
    }, immediate ? 0 : delay(state));
  }
  return schedule;
};

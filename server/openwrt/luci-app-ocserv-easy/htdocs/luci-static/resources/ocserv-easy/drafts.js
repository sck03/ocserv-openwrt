/* SPDX-License-Identifier: GPL-3.0-or-later */
(function () {
  "use strict";
  // Page-local values only: no retained DOM, passwords or persistent storage.
  window.OcservEasyDrafts = function (element, t) {
    var drafts = new Map();
    function bind(key, inputs, form) {
      var names = Object.keys(inputs);
      function values() {
        var result = {};
        names.forEach(function (name) {
          var input = inputs[name];
          result[name] = input.type === "checkbox" ? input.checked : input.value;
        });
        return result;
      }
      function write(name, value) {
        var input = inputs[name];
        input[input.type === "checkbox" ? "checked" : "value"] = value;
      }
      var previous = drafts.get(key), baseline = values(), conflicts = new Set();
      // Rebase only locally edited fields. Unresolved conflicts survive tab switches.
      if (previous) names.forEach(function (name) {
        var local = previous.values[name], original = previous.baseline[name];
        if (local === original || local === baseline[name]) return;
        if (original !== baseline[name] || previous.conflicts.has(name)) conflicts.add(name);
        write(name, local);
      });
      function capture() {
        var current = values();
        if (names.some(function (name) { return current[name] !== baseline[name]; }))
          drafts.set(key, { baseline: baseline, values: current, conflicts: conflicts });
        else drafts.delete(key);
      }
      if (previous) capture();
      form.addEventListener("input", capture);
      form.addEventListener("change", capture);
      function resolve(name, useSaved) {
        if (useSaved) write(name, baseline[name]);
        conflicts.delete(name);
        capture();
      }
      if (element) conflicts.forEach(function (name) {
        var input = inputs[name], label = input.labels && input.labels[0];
        function choice(text, useSaved) {
          return element("button", {type: "button", className: "cbi-button", text: text, onClick: function () {
            resolve(name, useSaved);
            warning.remove();
            input.dispatchEvent(new Event("change", {bubbles: true}));
            input.focus();
          }});
        }
        var warning = element("div", {className: "easy-notice error", role: "alert"}, [
          element("p", {text: (label ? label.textContent : name) + t(" 已变更，已保存的值：", " changed. Saved value: ") + baseline[name]}),
          element("div", {className: "easy-buttons"}, [choice(t("保留我的修改", "Keep my edit"), false),
            choice(t("使用已保存的值", "Use saved value"), true)])
        ]);
        form.prepend(warning);
      });
      return { conflicts: conflicts, resolve: resolve };
    }
    return { bind: bind, hasChanges: function () { return drafts.size > 0; },
      clear: function (key) { if (key) drafts.delete(key); else drafts.clear(); } };
  };
})();

/* SPDX-License-Identifier: GPL-3.0-or-later */
(function () {
  "use strict";
  // Page-local values only: no retained DOM, passwords or persistent storage.
  window.OcservEasyDrafts = function () {
    var drafts = new Map();
    function bind(key, inputs, form, revision) {
      function values() {
        var result = {};
        Object.keys(inputs).forEach(function (name) {
          var input = inputs[name];
          result[name] = input.type === "checkbox" ? input.checked : input.value;
        });
        return result;
      }
      var draft = drafts.get(key) || { revision: revision, baseline: values() };
      if (draft.values) Object.keys(inputs).forEach(function (name) {
        if (Object.prototype.hasOwnProperty.call(draft.values, name)) {
          var input = inputs[name];
          input[input.type === "checkbox" ? "checked" : "value"] = draft.values[name];
        }
      });
      function capture() {
        draft.values = values();
        if (JSON.stringify(draft.values) === JSON.stringify(draft.baseline)) drafts.delete(key);
        else drafts.set(key, draft);
      }
      form.addEventListener("input", capture);
      form.addEventListener("change", capture);
      return draft.revision;
    }
    return { bind: bind, hasChanges: function () { return drafts.size > 0; },
      clear: function (key) { if (key) drafts.delete(key); else drafts.clear(); } };
  };
})();

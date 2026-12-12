/* SPDX-License-Identifier: GPL-3.0-or-later */
(function () {
  "use strict";
  window.OcservEasyAPI = function (options) {
    var version = options.apiVersion;
    async function transport(path, settings, timeout, timeoutCode, consume, controller) {
      controller = controller || new AbortController();
      var timer = setTimeout(function () { controller.abort(); }, timeout);
      try {
        var response = await fetch(options.base + "/" + path, Object.assign(settings, {
          credentials: "same-origin", cache: "no-store", signal: controller.signal,
        }));
        if (response.status === 401 || response.headers.get("X-LuCI-Login-Required") === "yes")
          throw { code: "session_expired" };
        return await consume(response);
      } catch (error) {
        if (controller.signal.aborted) throw { code: timeoutCode };
        throw error && error.code ? error : { code: "network_error" };
      } finally {
        clearTimeout(timer);
      }
    }
    async function envelope(response) {
      var data;
      try { data = await response.json(); } catch (_) {}
      if (data && data.ok === false && typeof data.error === "string" && data.error)
        throw { code: data.error, uncertain: response.status >= 500 };
      if (response.ok && data && data.ok === true && Object.hasOwn(data, "data")) return data.data;
      throw { code: response.status >= 500 ? "network_error" : "invalid_response" };
    }
    function request(path, payload, controller) {
      var timeout = payload ? (payload.action === "settings_plan" ? 30000 : 120000) :
        ({data: 30000, "client-status": 40000, "guard-status": 90000, "proxy-status": 90000}[path] || 15000);
      var settings = payload ? { method: "POST", body: new URLSearchParams({
        token: options.token, payload: JSON.stringify(Object.assign({}, payload, { api_version: version })),
      }) } : {};
      return transport(path, settings, timeout, payload ? "action_timeout" : "request_timeout", envelope, controller);
    }
    function download(kind, server, platform, controller) {
      return transport("download", { method: "POST", body: new URLSearchParams({ token: options.token, kind: kind, server: server, platform: platform }) },
        30000, "request_timeout", async function (response) {
          var type = response.headers.get("Content-Type") || "";
          if (response.ok && type.includes("application/octet-stream")) return response.blob();
          await envelope(response);
          throw { code: "invalid_response" };
        }, controller);
    }
    // A read owns its fetch and completion. Cancellation frees the slot at once;
    // an old completion cannot clear a replacement or publish stale data/errors.
    function readSlot(path) {
      var controller = null,
        slot = { pending: null };
      slot.cancel = function () {
        var previous = controller;
        controller = null;
        slot.pending = null;
        if (previous) previous.abort();
      };
      // Optional payload is for read-only POST queries, never mutations.
      slot.run = function (consume, payload) {
        if (!slot.pending) {
          var active = new AbortController();
          controller = active;
          slot.pending = request(path, payload, active)
            .then(function (data) {
              return controller === active
                ? consume
                  ? consume(data)
                  : data
                : false;
            })
            .catch(function (error) {
              if (controller !== active) return false;
              throw error;
            })
            .finally(function () {
              if (controller === active) {
                controller = null;
                slot.pending = null;
              }
            });
        }
        return slot.pending;
      };
      return slot;
    }
    return { request: request, readSlot: readSlot, download: download, version: version };
  };
})();

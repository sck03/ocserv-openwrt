/* SPDX-License-Identifier: GPL-3.0-or-later */
(function () {
  "use strict";
  var options = JSON.parse(
    document.getElementById("ocserv-easy-options").textContent,
  );
  var root = document.getElementById("ocserv-easy");
  var chinese = /^zh/i.test(options.language || "");
  var state,
    activeTab = "users",
    busy = false,
    modal = null,
    readerOpen = false,
    messageBox,
    content,
    statusBox,
    serviceButton,
    maintenanceNotice;
  var onlineLoadedVersion = null;
  var statusKey = null;
  var syncTabControls = null;
  var element = window.OcservEasyDOM.element;
  var api = window.OcservEasyAPI(options),
    request = api.request,
    readSlot = api.readSlot;
  var operations = window.OcservEasyOperations(request, options);
  var drafts = window.OcservEasyDrafts();
  var messages = window.OcservEasyMessages(t),
    errors = messages.errors,
    effects = messages.effects;
  var resources = window.OcservEasyResources(api, element, t, errorText, reload);
  function t(zh, en) {
    return chinese ? zh : en;
  }
  function array(value) {
    return Array.isArray(value) ? value : [];
  }
  function button(label, handler, kind) {
    return element("button", {
      type: "button",
      className: "cbi-button " + (kind || "cbi-button-neutral"),
      text: label,
      onClick: handler,
    });
  }
  function writable() {
    return !!state && state.permissions.write && state.supported &&
      !state.installation_pending && !state.maintenance_pending;
  }
  function mutationButton(label, handler, kind) {
    var b = button(label, handler, kind);
    b.dataset.write = "general";
    b.disabled = !writable();
    return b;
  }
  function accountButton(label, handler, kind) {
    var b = mutationButton(label, handler, kind);
    b.dataset.write = "account";
    syncWrite(b);
    return b;
  }
  function syncWrite(b) {
    var unavailable = b.dataset.write === "account" && state.running && !state.capabilities.terminate;
    b.disabled = !writable() || unavailable;
    if (b.dataset.write === "account") b.title = unavailable
      ? t("暂无法确认会话撤销能力，请刷新重试。", "Session revocation is unavailable. Refresh and retry.") : "";
  }
  function syncControls() {
    root.querySelectorAll("[data-write]").forEach(syncWrite);
    if (syncTabControls) syncTabControls();
    maintenanceNotice.hidden = !state.maintenance_pending && !state.installation_pending;
    maintenanceNotice.className = maintenanceNotice.hidden ? "" : "easy-notice error";
    maintenanceNotice.textContent = state.installation_pending ? t(
      "安装尚未完成。请在完整服务端套装目录重新运行 sh install.sh，完成证书和 VPN 网络初始化。",
      "Installation is incomplete. Run sh install.sh again from the complete server bundle to finish certificate and VPN network initialization.",
    ) : errors.maintenance_pending;
  }
  function drawResource(snapshot, container) {
    var renderView = activeTab === "guard" ? renderGuard : renderExport;
    syncTabControls = renderView(snapshot, container);
  }
  function resumeResource() {
    if (!busy && !loadRead.pending) resources.resume(activeTab, state, content, drawResource);
  }
  function errorText(error) {
    return (
      errors[error.code] ||
      t(
        "操作失败，请检查输入或刷新后重试。",
        "Operation failed. Check the input or refresh and retry.",
      ) +
        " (" +
        String(error.code || "network_error") +
        ")"
    );
  }
  function notice(text, isError) {
    messageBox.textContent = text;
    messageBox.className = "easy-notice" + (isError ? " error" : "");
    messageBox.hidden = !text;
  }
  async function complete(payload, preserveDialog) {
    if (busy) throw { code: "busy" };
    if (payload.action !== "resume_operation" && !writable())
      throw { code: state.maintenance_pending || state.installation_pending ? "maintenance_pending" : "forbidden" };
    renderSettings.cancel();
    renderExport.cancel();
    busy = true;
    root.setAttribute("aria-busy", "true");
    notice(t("正在应用，请稍候…", "Applying changes…"));
    // One operation owns both the submission and its refreshed revision.
    ++loadGeneration;
    loadRead.cancel();
    resources.suspend();
    statusRead.cancel();
    onlineRead.cancel();
    var controls = Array.from(
      root.querySelectorAll("button,input,select,textarea"),
    ).map(function (node) {
      var old = node.disabled;
      node.disabled = true;
      return [node, old];
    });
    try {
      if (!payload.revision) payload.revision = state.revision;
      var result = payload.action === "resume_operation" ? await operations.resume() : await operations.mutate(payload);
      if (payload.action === "settings") drafts.clear("settings");
      if (payload.action === "client_profile") drafts.clear("export");
      updateEditState();
      try {
        if (!(await load(preserveDialog))) return;
      } catch (_) {
        // The write succeeded. Do not present a retryable save failure.
        notice(
          t(
            "操作已成功，但状态刷新失败。请刷新页面确认最新状态。",
            "The operation succeeded, but refreshing its status failed. Refresh to see the latest state.",
          ),
          true,
        );
        return;
      }
      if (
        payload.action === "guard" &&
        state.guard &&
        state.guard.phase === "disabled" &&
        payload.command === "disable"
      )
        result.effect = "guard_disabled";
      notice(effects[result.effect] || t("操作完成。", "Done."));
    } catch (error) {
      notice(errorText(error), true);
      throw error;
    } finally {
      busy = false;
      root.setAttribute("aria-busy", "false");
      controls.forEach(function (pair) {
        pair[0].disabled = pair[1];
      });
      syncControls();
      resumeResource();
      refreshOnline();
    }
  }
  var dialogs = window.OcservEasyDialogs({ root, element, button, t, errorText, isBusy: function () { return busy; }, close: closeModal });
  function removeModal() {
    dialogs.remove();
    modal = null;
    readerOpen = false;
  }
  function closeModal() {
    if (modal && !busy) {
      var refresh = readerOpen;
      removeModal();
      if (refresh) renderTab();
    }
  }
  function showModal(title, children, submit, label, cleanup) {
    if (busy) return;
    renderSettings.cancel();
    renderExport.cancel();
    closeModal();
    loadRead.cancel(); statusRead.cancel(); onlineRead.cancel();
    modal = dialogs.show(title, children, submit, label, cleanup);
  }
  function showReader(title, children, refreshLabel, path, format) {
    var output = element("pre", { className: "easy-guard-log", tabindex: "0" }),
      reader = readSlot(path),
      closed = false;
    async function refresh() {
      if (reader.pending || closed) return;
      output.textContent = t("正在读取…", "Loading…");
      try {
        await reader.run(function (data) {
          output.textContent = format(data);
          output.scrollTop = output.scrollHeight;
        });
      } catch (error) {
        if (!closed) output.textContent = errorText(error);
      }
    }
    showModal(
      title,
      children.concat([button(refreshLabel, refresh), output]),
      async function () {},
      t("关闭", "Close"),
      function () {
        closed = true;
        reader.cancel();
      },
    );
    readerOpen = true;
    refresh();
  }
  function confirm(title, description, payload, validate) {
    showModal(
      title,
      [element("p", { text: description })],
      function () {
        if (validate) validate();
        return complete(payload);
      },
      t("确认", "Confirm"),
    );
  }
  function field(label, input, help, wide) {
    if (!input.id)
      input.id = "easy-field-" + Math.random().toString(36).slice(2);
    return element(
      "div",
      { className: "easy-field" + (wide ? " wide" : "") },
      [element("label", { for: input.id, text: label }), input].concat(
        help ? [element("small", { className: "easy-muted", text: help })] : [],
      ),
    );
  }
  var editUser = window.OcservEasyAccounts({ t, element, field, showModal, complete, getSettings: function () { return state.settings; } });
  var accountViews = window.OcservEasyAccountViews({ t, element, array, accountButton, mutationButton, confirm, editUser, openSettings: function () { selectTab("settings"); } });
  var renderSettings = window.OcservEasySettings({ t, element, field, array, writable, isBusy: function () { return busy; }, errors, confirm, readSlot, notice, errorText, drafts });
  var renderGuard = window.OcservEasyGuard({ t, element, array, errors, showReader, button, complete, notice, errorText, confirm, writable, drafts });
  var renderExport = window.OcservEasyExport({ t, element, field, fetchDownload: api.download, isBusy: function () { return busy; }, writable, mutationButton, button, complete, notice, errorText, drafts });
  function renderStatus() {
    var label = state.running
      ? t("停止服务", "Stop service")
      : t("启动服务", "Start service");
    if (serviceButton.textContent !== label) serviceButton.textContent = label;
    accountViews.update(state);
    var key = JSON.stringify([
      state.running,
      state.online_count,
      state.online_error,
      array(state.users).length,
    ]);
    if (key === statusKey) return;
    statusKey = key;
    statusBox.replaceChildren();
    [
      [
        t("VPN 服务", "VPN service"),
        state.running ? t("运行中", "Running") : t("已停止", "Stopped"),
        state.running ? "easy-good" : "easy-muted",
      ],
      [
        t("在线连接", "Online connections"),
        state.online_error ? "—" : String(state.online_count),
        "",
      ],
      [t("登录账号", "Accounts"), String(array(state.users).length), ""],
    ].forEach(function (item) {
      statusBox.appendChild(
        element("div", { className: "easy-card" }, [
          element("span", { className: "easy-muted", text: item[0] }),
          element("strong", { className: item[2], text: item[1] }),
        ]),
      );
    });
  }
  function renderTab() {
    syncTabControls = null;
    updateEditState();
    accountViews.clear();
    content.replaceChildren();
    if (activeTab === "users") accountViews.render(state, content);
    else if (activeTab === "settings") syncTabControls = renderSettings(state, content);
    else if (activeTab === "maintenance") {
      var restart = mutationButton(t("重启 VPN 服务", "Restart VPN service"), function () {
        confirm(t("重启 VPN 服务", "Restart VPN service"),
          t("重启将断开所有活动连接。继续重启？", "Restarting disconnects all active sessions. Continue?"),
          {action: "service", command: "restart", allow_restart: true});
      });
      content.appendChild(element("section", {className: "easy-card"}, [restart]));
      content.appendChild(window.LansyraMaintenance(element, button, t));
    } else resources.render(activeTab, state, content, drawResource);
    root.querySelectorAll('[role="tab"]').forEach(function (b) {
      var selected = b.dataset.tab === activeTab;
      b.setAttribute("aria-selected", String(selected));
      b.tabIndex = selected ? 0 : -1;
    });
    content.setAttribute("aria-labelledby", "easy-tab-" + activeTab);
  }
  function selectTab(tab) {
    // Reselecting a tab must not discard its unsaved form or list nodes.
    if (activeTab === tab) return;
    renderSettings.cancel();
    renderExport.cancel();
    activeTab = tab;
    schedulePoll();
    resources.cancel();
    onlineRead.cancel();
    renderTab();
    if (tab === "users") refreshOnline();
  }
  function render() {
    removeModal();
    syncTabControls = null;
    root.replaceChildren();
    accountViews.clear();
    serviceButton = mutationButton("", function () {
      confirm(
        state.running ? t("停止 VPN", "Stop VPN") : t("启动 VPN", "Start VPN"),
        state.running
          ? t("所有 VPN 连接将断开。", "All VPN connections will close.")
          : t(
              "使用已保存的配置启动服务。",
              "Start the service with saved settings.",
            ),
        {
          action: "service",
          command: state.running ? "stop" : "start",
          allow_restart: true,
        },
      );
    });
    var actions = element("div", { className: "easy-buttons" }, [
      button(t("刷新", "Refresh"), reload),
      serviceButton,
      mutationButton(
        state.autostart
          ? t("关闭开机启动", "Disable autostart")
          : t("开机自动启动", "Enable autostart"),
        function () {
          complete({
            action: "service",
            command: state.autostart ? "disable" : "enable",
          }).catch(function (e) {
            notice(errorText(e), true);
          });
        },
      ),
    ]);
    root.appendChild(
      element("div", { className: "easy-heading" }, [
        element("div", {}, [
          element("h2", { text: "岚序 Lansyra" }),
          element("span", {
            className: "easy-muted",
            text:
              t("管理页 ", "UI ") +
              state.ui_version +
              " · ocserv " +
              state.version,
          }),
        ]),
        actions,
      ]),
    );
    messageBox = element("div", {
      className: "easy-notice",
      role: "status",
      hidden: true,
    });
    root.appendChild(messageBox);
    root.appendChild(element("p", {className:"easy-edit-state easy-muted", hidden:true, role:"status",
      text:t("有未保存的更改", "Unsaved changes")}));
    statusBox = element("div", { className: "easy-summary" });
    statusKey = null;
    root.appendChild(statusBox);
    renderStatus();
    maintenanceNotice = element("p", { role: "status" });
    root.appendChild(maintenanceNotice);
    syncControls();
    if (state.recovery_pending) notice(errors.recovery_pending, true);
    if (!state.supported)
      notice(
        state.version === "unknown"
          ? errors.version_unavailable
          : errors.upgrade_required,
        true,
      );
    else if (!state.permissions.write) notice(errors.forbidden);
    var tabs = element("div", {
      className: "easy-tabs",
      role: "tablist",
      "aria-label": t("管理功能", "Administration"),
    });
    [
      ["users", t("账号与在线用户", "Accounts and connections")],
      ["settings", t("服务设置", "Service settings")],
      ["guard", t("VPN 专用上网", "VPN-only access")],
      ["export", t("客户端配置", "Client profiles")],
      ["maintenance", t("系统维护", "Maintenance")],
    ].forEach(function (item) {
      var b = button(item[1], function () {
        selectTab(item[0]);
      });
      b.dataset.tab = item[0];
      b.id = "easy-tab-" + item[0];
      b.setAttribute("role", "tab");
      b.setAttribute("aria-controls", "easy-panel");
      tabs.appendChild(b);
    });
    tabs.addEventListener("keydown", function (event) {
      if (busy || event.altKey || event.ctrlKey || event.metaKey) return;
      var buttons = Array.from(tabs.children),
        index = buttons.indexOf(event.target);
      if (index < 0) return;
      if (event.key === "ArrowRight") index = (index + 1) % buttons.length;
      else if (event.key === "ArrowLeft")
        index = (index + buttons.length - 1) % buttons.length;
      else if (event.key === "Home") index = 0;
      else if (event.key === "End") index = buttons.length - 1;
      else return;
      event.preventDefault();
      buttons[index].focus();
      selectTab(buttons[index].dataset.tab);
    });
    root.appendChild(tabs);
    content = element("div", {
      id: "easy-panel",
      role: "tabpanel",
      tabindex: "0",
    });
    root.appendChild(content);
    renderTab();
  }
  var loadRead = readSlot("data"),
    statusRead = readSlot("status"),
    onlineRead = readSlot("online"),
    loadGeneration = 0,
    formEdited = false,
    backgroundRefresh = false;
  function updateEditState() {
    formEdited = drafts.hasChanges();
    var indicator = root.querySelector(".easy-edit-state");
    if (indicator) indicator.hidden = !formEdited;
  }
  function edited() {
    loadRead.cancel();
    updateEditState();
  }
  root.addEventListener("input", edited);
  root.addEventListener("change", edited);
  window.addEventListener("beforeunload", function (event) {
    if (!drafts.hasChanges()) return;
    event.preventDefault();
    event.returnValue = "";
  });
  document.addEventListener("visibilitychange", function () {
    schedulePoll(true);
    if (document.hidden) {
      statusRead.cancel();
      onlineRead.cancel();
    }
  });
  function load(preserveDialog) {
    renderSettings.cancel();
    renderExport.cancel();
    resources.suspend();
    statusRead.cancel();
    onlineRead.cancel();
    return loadRead.run(function (data) {
      if (data.api_version !== api.version || !data.permissions) throw { code: "interface_mismatch" };
      backgroundRefresh = false;
      resources.cancel();
      state = data;
      schedulePoll();
      onlineLoadedVersion = null;
      if (preserveDialog && readerOpen) {
        renderStatus();
        renderTab();
        syncControls();
      } else render();
      refreshOnline();
      return true;
    }).finally(resumeResource);
  }
  // Initial load and explicit recovery share one coordinator. Mutation completion
  // uses load() directly so a refresh never resubmits or recursively resumes work.
  async function refresh() {
    if (busy) return;
    if (!(await load()) || busy) return;
    if (operations.pending()) {
      try { await complete({ action: "resume_operation" }); }
      catch (error) { notice(errorText(error), true); }
    }
  }
  function reload() {
    if (drafts.hasChanges()) {
      showModal(t("放弃未保存的更改？", "Discard unsaved changes?"),
        [element("p", {text: t("刷新将放弃服务设置和客户端配置中的未保存更改。", "Refreshing discards unsaved service settings and client profile changes.")})],
        function () {
          drafts.clear(); updateEditState(); closeModal();
          refresh().catch(function (error) { notice(errorText(error), true); });
        }, t("放弃并刷新", "Discard and refresh"));
      return;
    }
    return refresh().catch(function (error) { notice(errorText(error), true); });
  }
  async function refreshOnline(retry) {
    if (activeTab !== "users" || busy || document.hidden || !state || state.online_error ||
        (modal && !readerOpen) || onlineLoadedVersion === state.online_version) return;
    var owner = state, generation = loadGeneration, expected = state.online_version;
    function current() {
      return state === owner && generation === loadGeneration && !busy && !document.hidden &&
        activeTab === "users" && !(modal && !readerOpen);
    }
    try {
      var consumed = await onlineRead.run(function (data) {
        if (!current()) return false;
        if (state.online_version !== expected && data.online_version !== state.online_version) return false;
        state.online = data.online;
        state.online_count = data.online_count;
        state.online_version = data.online_version;
        state.online_error = data.online_error;
        onlineLoadedVersion = data.online_error ? null : data.online_version;
        renderStatus();
        return true;
      });
      if (consumed === false && !retry && current() && state.online_version !== expected)
        await refreshOnline(true);
    } catch (_) {
      if (current()) {
        state.online_error = true;
        onlineLoadedVersion = null;
        renderStatus();
      }
    }
  }
  var statusPending = false;
  var schedulePoll = window.OcservEasyPolling(poll, function () { return state; }, function () { return activeTab; });
  async function poll() {
    if (
      !state ||
      busy ||
      loadRead.pending ||
      (modal && !readerOpen) ||
      document.hidden ||
      statusPending
    )
      return;
    statusPending = true;
    try {
      var snapshot = state,
        generation = loadGeneration,
        statusFailed = false;
      var current = await statusRead.run().catch(function () {
        statusFailed = true;
      });
      if (
        busy ||
        loadRead.pending ||
        state !== snapshot ||
        generation !== loadGeneration ||
        document.hidden ||
        (modal && !readerOpen)
      )
        return;
      if (statusFailed) {
        state.online_error = true;
        renderStatus();
        return;
      }
      if (!current) return;
      var accessChanged = state.running !== current.running ||
        state.maintenance_pending !== current.maintenance_pending || state.installation_pending !== current.installation_pending;
      state.maintenance_pending = current.maintenance_pending;
      state.installation_pending = current.installation_pending;
      state.running = current.running;
      state.online_count = current.online_count;
      state.online_version = current.online_version;
      state.online_error = current.online_error;
      if (!current.running) {
        state.online = [];
        onlineLoadedVersion = current.online_version;
      }
      if (state.recovery_pending !== current.recovery_pending) {
        state.recovery_pending = current.recovery_pending;
        if (state.recovery_pending) notice(errors.recovery_pending, true);
        else if (messageBox.textContent === errors.recovery_pending) notice("");
      }
      var previous = state.guard && state.guard.phase;
      // Lightweight disabled status omits topology. Retain the last full
      // probe until refresh; enabling always validates it again on the router.
      state.guard =
        previous === "disabled" &&
        current.guard &&
        current.guard.phase === "disabled"
          ? state.guard
          : current.guard;
      if (previous !== (state.guard && state.guard.phase))
        backgroundRefresh = true;
      if (accessChanged || previous !== (state.guard && state.guard.phase)) {
        syncControls();
        schedulePoll();
      } else if (activeTab === "guard" && syncTabControls) syncTabControls();
      renderStatus();
      // A slow details request must not hold the summary polling slot. Newer
      // summaries invalidate its result while the per-resource slot deduplicates.
      refreshOnline();
      if (
        !formEdited &&
        state.guard &&
        array(state.guard.allowed_actions).includes("confirm") &&
        state.guard.token &&
        writable() && state.permissions.guard
      ) {
        // A successful authenticated request from the retained management IP
        // confirms connectivity. No confirmation is sent after a failed request.
        if (!(await load(readerOpen))) return;
        if (
          writable() && state.permissions.guard && !drafts.hasChanges() &&
          state.guard &&
          array(state.guard.allowed_actions).includes("confirm") &&
          state.guard.token
        ) {
          var confirmation = {
            action: "guard",
            command: "confirm",
            token: state.guard.token,
          };
          await complete(confirmation, readerOpen);
        }
      } else if (previous !== (state.guard && state.guard.phase) && !modal) {
        if (activeTab === "guard") renderTab();
      }
      // Preserve both unsaved fields and their revision. Refresh once the
      // drafts are explicitly discarded or successfully submitted.
      if (backgroundRefresh && !formEdited && !modal) await load();
    } catch (_) {
      /* Explicit refresh shows errors; background polling never interrupts typing. */
    } finally {
      statusPending = false;
    }
  }
  root.textContent = t("正在读取服务配置…", "Loading service settings…");
  refresh().catch(function (error) {
    root.replaceChildren(
      element("div", {
        className: "easy-notice error",
        text: errorText(error),
      }),
    );
  });
})();

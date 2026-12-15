/* SPDX-License-Identifier: GPL-3.0-or-later */
window.OcservEasyAccountViews = function ({ t, element, array, accountButton, mutationButton, confirm, editUser, openSettings }) {
  var state, content, accountList = null, onlineList = null, onlineError = null, updating = null;
  var listViews = { users: { query: "", page: 0 }, online: { query: "", page: 0 } };
  var onlineCounts = Object.create(null);
  function createList(view, headers, searchLabel, searchText, renderRow) {
    return window.LansyraTable({
      view: view,
      headers: headers,
      key: function (item) {
        return item.id;
      },
      searchText: searchText,
      renderRow: renderRow,
      labels: {
        search: searchLabel,
        previous: t("上一页", "Previous"),
        next: t("下一页", "Next"),
        empty: t("暂无记录", "No records"),
        noMatches: t(
          "没有匹配的记录，请调整搜索条件。",
          "No matching records. Try another search.",
        ),
        count: function (first, last, count, total) {
          return (
            t(
              first + "–" + last + " / " + count + " 条",
              first + "–" + last + " of " + count,
            ) +
            (count === total
              ? ""
              : t("（全部 " + total + " 条）", " (" + total + " total)"))
          );
        },
        page: function (page, total) {
          return t(
            "第 " + page + " / " + total + " 页",
            "Page " + page + " of " + total,
          );
        },
      },
    });
  }
  var presenceRows = null, presenceUnknown = null;
  function updateOnlinePresence() {
    var unknown = state.online_error || state.online_pending || state.online === undefined;
    if (presenceRows === state.online && presenceUnknown === unknown) return;
    presenceUnknown = unknown;
    if (presenceRows !== state.online) {
      presenceRows = state.online;
      onlineCounts = Object.create(null);
      array(state.online).forEach(function (row) {
        if (typeof row.name !== "string" || !row.name) return;
        onlineCounts[row.name] = (onlineCounts[row.name] || 0) + 1;
      });
    }
    // Update only visible badges; account actions keep their DOM and focus.
    if (accountList)
      accountList.element
        .querySelectorAll(".easy-presence")
        .forEach(renderPresence);
  }
  function renderPresence(badge) {
    var count = onlineCounts[badge.dataset.account] || 0;
    var text = presenceUnknown
      ? t("未知", "Unknown")
      : count
        ? t("在线", "Online") + (count > 1 ? " (" + count + ")" : "")
        : t("离线", "Offline");
    var className =
      "easy-presence " +
      (!presenceUnknown && count ? "easy-good" : "easy-muted");
    if (badge.textContent !== text) badge.textContent = text;
    if (badge.className !== className) badge.className = className;
  }
  function renderUsers() {
    updateOnlinePresence();
    if (state.settings.account_policy !== "1")
      content.appendChild(element("section", { className: "easy-card", role: "status" }, [
        element("p", { text: t("按账号控制尚未启用。下方上网方式仅为已保存的选择，当前连接使用统一网络和 DNS。",
          "Account policy is off. Access modes below are saved choices; connections currently use shared network and DNS settings.") }),
        element("button", { type: "button", className: "cbi-button", text: t("配置账号上网策略", "Configure account access"), onClick: openSettings }),
      ]));
    accountList = createList(
      listViews.users,
      [
        t("登录账号", "Username"),
        t("用户组", "Group"),
        t("上网方式", "Internet access"),
        t("账号状态", "Account status"),
        t("在线状态", "Online"),
        t("操作", "Actions"),
      ],
      t("搜索账号", "Search accounts"),
      function (user) {
        return user.name + " " + user.id;
      },
      function (user) {
        var toggle = accountButton(
          user.enabled ? t("停用", "Disable") : t("恢复", "Enable"),
          function () {
            confirm(
              user.enabled
                ? t("停用账号", "Disable account")
                : t("恢复账号", "Enable account"),
              user.name +
                " — " +
                (user.enabled
                  ? t(
                      "此账号将无法登录，现有登录也会失效。",
                      "This account will be blocked and existing sessions revoked.",
                    )
                  : t(
                      "恢复后可使用原密码登录。",
                      "The existing password will work again.",
                    )),
              {
                action: "save_user",
                id: user.id,
                name: user.name,
                group: user.group,
                access: user.access,
                password: "",
                enabled: !user.enabled,
              },
            );
          },
        );
        if (user.needs_password || user.invalid_access || user.invalid_name || user.invalid_group) {
          delete toggle.dataset.write;
          toggle.disabled = true;
        }
        var presence = element("span", { "data-account": user.name });
        renderPresence(presence);
        return element("tr", {}, [
          element("td", { text: user.name || user.id }),
          element("td", { text: user.group }),
          element("td", { text: user.invalid_access ? t("权限无效，请修改", "Invalid policy; edit account") :
            (user.access === "proxy" ? t("允许代理", "Allow proxy") : t("主路由直连", "Direct via main router")) +
            (state.settings.account_policy === "1" ? "" : t("（未生效）", " (inactive)")) }),
          element("td", {
            className: user.needs_password || user.invalid_access || user.invalid_name || user.invalid_group
              ? "easy-bad"
              : user.enabled
                ? "easy-good"
                : "easy-muted",
            text: user.invalid_name
              ? t("需修复账号名称", "Repair username")
              : user.invalid_group
              ? t("需修复用户组", "Repair group")
              : user.invalid_access
              ? t("需修复权限", "Repair policy")
              : user.needs_password
              ? t("需重设密码", "Reset password")
              : user.enabled
                ? t("已启用", "Enabled")
                : t("已停用", "Disabled"),
          }),
          element("td", {}, [presence]),
          element("td", {}, [
            element("div", { className: "easy-buttons" }, [
              accountButton(
                user.needs_password
                  ? t("重设密码", "Reset password")
                  : t("修改", "Edit"),
                function () {
                  editUser(user);
                },
              ),
              toggle,
              accountButton(
                t("删除", "Delete"),
                function () {
                  confirm(
                    t("删除账号", "Delete account"),
                    t("删除账号“", 'Delete account "') +
                      user.name +
                      t(
                        "”？该账号的旧登录将失效。",
                        '"? Previous sessions will be revoked.',
                      ),
                    { action: "delete_user", id: user.id },
                  );
                },
                "cbi-button-remove",
              ),
            ]),
          ]),
        ]);
      },
    );
    accountList.update(array(state.users));
    if (
      array(state.users).some(function (user) {
        return user.needs_password || user.invalid_access || user.invalid_name || user.invalid_group;
      })
    )
      content.appendChild(
        element("div", { className: "easy-notice error" }, [
          element("p", {
            text: t(
              "部分账号的密码或权限记录无效，请修改或删除这些账号。修复权限时必须明确选择上网方式。",
              "Some accounts have invalid passwords or access policies. Edit or delete them; choose an explicit policy when repairing access.",
            ),
          }),
        ]),
      );
    content.appendChild(
      element("section", { className: "easy-card", id: "easy-accounts" }, [
        element("div", { className: "easy-heading" }, [
          element("h3", { text: t("登录账号", "Accounts") }),
          mutationButton(
            t("＋ 添加账号", "＋ Add account"),
            function () {
              editUser(null);
            },
            "cbi-button-add",
          ),
        ]),
        accountList.element,
      ]),
    );
    onlineList = createList(
      listViews.online,
      [
        t("账号", "Username"),
        t("来源 IP", "Remote IP"),
        t("VPN IP", "VPN IP"),
        t("连接时间", "Connected"),
        t("操作", "Actions"),
      ],
      t("搜索在线账号或 IP", "Search connections by account or IP"),
      function (row) {
        return row.name + " " + row.ip + " " + row.vpn_ip;
      },
      function (row) {
        return element("tr", {}, [
          element("td", { text: row.name }),
          element("td", { text: row.ip }),
          element("td", { text: row.vpn_ip }),
          element("td", { text: [row.since, row.state].filter(Boolean).join(" · ") }),
          element("td", {}, [
            mutationButton(t("断开", "Disconnect"), function () {
              if (state.online_pending || state.online_error) return;
              confirm(
                t("断开连接", "Disconnect"),
                row.name +
                  " — " +
                  t(
                    "仅断开此连接；如需禁止登录，请停用账号。",
                    "Disconnect this connection. Disable the account to prevent sign-in.",
                  ),
                { action: "disconnect", id: row.id },
              );
            }),
          ]),
        ]);
      },
    );
    updating = element("p", {className: "easy-muted", role: "status", hidden: true,
      text: t("正在更新在线连接…", "Updating connections…")});
    onlineError = element("p", {
      className: "easy-online-error easy-bad",
      role: "status",
      hidden: true,
      text: t(
        "在线状态暂不可用，账号显示为“未知”。请检查网络连接或 occtl，页面会自动重试。",
        "Online status is unavailable; accounts show Unknown. Check the connection or occtl. The page will retry automatically.",
      ),
    });
    content.appendChild(
      element("section", { className: "easy-card", id: "easy-online" }, [
        element("h3", { text: t("在线连接", "Online connections") }),
        onlineError,
        updating,
        onlineList.element,
      ]),
    );
    renderOnline();
  }
  function renderOnline() {
    if (!onlineList) return;
    onlineList.update(array(state.online));
    if (onlineError.hidden !== !state.online_error) onlineError.hidden = !state.online_error;
    if (updating.hidden === !state.online_pending) return;
    updating.hidden = !state.online_pending;
    onlineList.element.setAttribute("aria-busy", String(state.online_pending));
    // Cover filtered and paged rows without blurring a focused action.
    onlineList.element.querySelector("tbody").setAttribute("aria-disabled", String(state.online_pending));
  }
  function clear() {
    state = content = accountList = onlineList = onlineError = updating = null;
    presenceRows = presenceUnknown = null;
    onlineCounts = Object.create(null);
  }
  return {
    clear: clear,
    render: function (snapshot, target) { state = snapshot; content = target; renderUsers(); },
    update: function (snapshot) {
      if (!accountList) return;
      state = snapshot;
      updateOnlinePresence();
      renderOnline();
    },
  };
};

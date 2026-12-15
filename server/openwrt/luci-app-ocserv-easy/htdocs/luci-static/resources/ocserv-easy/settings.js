/* SPDX-License-Identifier: GPL-3.0-or-later */
window.OcservEasySettings = function ({ t, element, field, array, writable, isBusy, errors, confirm, readSlot, notice, errorText, drafts }) {
  var preview = readSlot("action"), finishPlanning = null;
  function cancel() {
    preview.cancel();
    if (finishPlanning) finishPlanning();
  }
  function renderSettings(state, content) {
    var s = state.settings,
      inputs = {};
    function textInput(key, label, help, attributes) {
      var input = element(
        "input",
        Object.assign({ value: s[key] || "", maxLength: 512 }, attributes || {}),
      );
      inputs[key] = input;
      return field(label, input, help);
    }
    function flag(key, label, help) {
      var input = element("input", {
        type: "checkbox",
        checked: s[key] === "1",
      });
      inputs[key] = input;
      return element("div", { className: "easy-field" }, [
        element("label", { className: "easy-check" }, [input, label]),
        element("small", { className: "easy-muted", text: help || "" }),
      ]);
    }
    var general = element("div", { className: "easy-fields" }, [
      textInput(
        "port",
        t("服务端口（TCP）", "Service port (TCP)"),
        t(
          "使用 10443 可避开路由器 HTTPS 管理端口。",
          "10443 avoids the router HTTPS administration port.",
        ),
        { type: "number", min: 1, max: 65535, required: true },
      ),
      textInput(
        "max_clients",
        t("最大在线设备数", "Maximum online devices"),
        t("允许 1–4096；这是接入上限，实际容量取决于地址池、带宽及设备负载。", "Allows 1–4096; actual capacity depends on address pools, bandwidth and device load."),
        { type: "number", min: 1, max: 4096, required: true },
      ),
      textInput(
        "max_same",
        t("每个账号最多在线设备数", "Devices per account"),
        t(
          "设为 1 可限制一个账号同时一台设备。",
          "Set to 1 to allow one device per account.",
        ),
        { type: "number", min: 1, max: 64, required: true },
      ),
      textInput(
        "dpd",
        t("断线检测间隔（秒）", "Dead-peer detection (seconds)"),
        t("通常使用 60–120 秒。", "60–120 seconds is typical."),
        { type: "number", min: 10, max: 3600, required: true },
      ),
      textInput(
        "ipaddr",
        t("VPN IPv4 网段", "VPN IPv4 network"),
        t(
          "例如 10.77.0.0，避免与现有局域网重叠。",
          "For example 10.77.0.0. Avoid overlap with existing LANs.",
        ),
        { required: true },
      ),
      textInput(
        "netmask",
        t("子网掩码", "Subnet mask"),
        t("例如 255.255.255.0 或 24。", "For example 255.255.255.0 or 24."),
        { required: true },
      ),
    ]);
    var resourceFields = element("div", { className: "easy-fields" }, [
      textInput("upload_kbps", t("每台设备上传上限（kbit/s）", "Upload per device (kbit/s)"),
        t("客户端上传方向；0 表示不限速。1000 kbit/s = 1 Mbit/s。", "Client upload; 0 means unlimited. 1000 kbit/s = 1 Mbit/s."),
        { type: "number", min: 0, max: 1000000, step: 1, required: true }),
      textInput("download_kbps", t("每台设备下载上限（kbit/s）", "Download per device (kbit/s)"),
        t("每条连接分别限速，不是账号合计或 VPN 总带宽；多设备会累加。", "Applies to each connection, not an account or the VPN total; devices add up."),
        { type: "number", min: 0, max: 1000000, step: 1, required: true }),
      textInput("budget_upload_kbps", t("VPN 上传数据预算（kbit/s）", "VPN upload data budget (kbit/s)"),
        t("0 表示不设预算。按最大在线设备数均分，至少每台 1 kbit/s。", "0 disables the budget. Fixed shares use the maximum online-device count, at least 1 kbit/s each."),
        { type: "number", min: 0, max: 1000000, step: 1, required: true }),
      textInput("budget_download_kbps", t("VPN 下载数据预算（kbit/s）", "VPN download data budget (kbit/s)"),
        t("连接较少时不借用空闲份额；加密协议开销另计。", "Unused shares are not borrowed; encryption and protocol overhead are additional."),
        { type: "number", min: 0, max: 1000000, step: 1, required: true }),
    ]);
    var resourcePolicy = element("section", {}, [
      element("h4", { text: t("带宽与资源预算", "Bandwidth and resource budget") }), resourceFields,
      element("p", { className: "easy-muted", text: t("每台设备实际限速取单设备上限与预算份额中的较小值。请给旁路由其他业务预留带宽；此处不限制 CPU 或内存。", "Each device uses the lower of its limit and budget share. Reserve bandwidth for other router services; CPU and memory are not capped here.") }),
    ]);
    if (state.capacity) {
      var pools = state.capacity;
      general.appendChild(element("p", { className: "easy-muted",
        text: t("当前地址池可分配设备数：", "Current pool device capacity: ") + pools.total +
          t("；直连 ", "; direct ") + pools.direct.cidr + " (" + pools.direct.clients + ")" +
          (pools.proxy ? t("；代理 ", "; proxy ") + pools.proxy.cidr + " (" + pools.proxy.clients + ")" : "") }));
    }
    var dns = element("textarea", {
      value: array(s.dns).join("\n"),
      required: true,
    });
    inputs.dns = dns;
    var routeMode = element("select", {}, [
      element("option", {
        value: "all",
        text: t("全部流量通过 VPN", "All traffic through VPN"),
      }),
      element("option", {
        value: "split",
        text: t("仅指定网段通过 VPN", "Only selected networks"),
      }),
    ]);
    routeMode.value = s.route_mode;
    inputs.route_mode = routeMode;
    var routes = element("textarea", {
      value: array(s.routes).join("\n"),
      placeholder: "192.168.19.0/24",
    });
    inputs.routes = routes;
    var routesField = field(
      t("VPN 路由", "VPN routes"),
      routes,
      t(
        "每行一个网段，例如 192.168.19.0/24。",
        "One network per line, such as 192.168.19.0/24.",
      ),
      true,
    );
    function routeVisibility() {
      routesField.hidden = routeMode.value !== "split";
      routes.required = routeMode.value === "split";
    }
    routeMode.addEventListener("change", routeVisibility);
    routeVisibility();
    general.append(
      field(
        t("DNS 服务器", "DNS servers"),
        dns,
        t(
          "每行一个 IP。仅启用 IPv4 时至少填写一个 IPv4 DNS。使用本机 DNS 时填写隧道地址，例如 10.77.0.1。",
          "One IP per line. An IPv4-only pool needs at least one IPv4 DNS server. For DNS on this router, use its tunnel address, such as 10.77.0.1.",
        ),
      ),
      field(t("流量路由方式", "Traffic routing"), routeMode),
      routesField,
    );
    var advanced = element("details", {}, [
      element("summary", { text: t("更多设置", "More settings") }),
      element("div", { className: "easy-fields" }, [
        flag("listen_mptcp", t("启用 MPTCP 监听", "Enable MPTCP listener"),
          t("默认关闭，仅作用于 TCP/TLS；UDP/DTLS 不受影响。客户端、内核与路径配置均需支持，普通客户端仍使用 TCP。", "Off by default. Applies to TCP/TLS only; UDP/DTLS is unchanged. Requires client, kernel and path support; ordinary clients continue over TCP.") + " " +
          ((state.transport || {}).mptcp_kernel === "enabled"
            ? t("内核已允许 MPTCP；这不代表当前连接已协商多路径。", "The kernel permits MPTCP; this does not prove multipath negotiation.")
            : (state.transport || {}).mptcp_kernel === "disabled"
              ? t("内核已禁用 MPTCP，当前会回退普通 TCP。", "MPTCP is disabled in the kernel; ordinary TCP will be used.")
              : t("无法读取内核 MPTCP 能力；不支持时回退普通 TCP。", "Kernel MPTCP capability is unavailable; unsupported systems fall back to TCP."))),
        flag(
          "udp",
          t("启用 UDP 加速（推荐）", "Enable UDP acceleration (recommended)"),
          t(
            "UDP 不通时客户端可回退 TCP。",
            "Clients can fall back to TCP when UDP is unavailable.",
          ),
        ),
        textInput(
          "udp_port",
          t("UDP 端口", "UDP port"),
          t("留空表示与 TCP 端口相同。", "Leave blank to use the TCP port."),
          { type: "number", min: 1, max: 65535 },
        ),
        flag(
          "predictable_ips",
          t("同账号优先分配相同 IP", "Prefer the same IP for each account"),
        ),
        flag(
          "cisco_compat",
          t("兼容 Cisco AnyConnect", "Cisco AnyConnect compatibility"),
        ),
        flag(
          "compression",
          t("启用压缩", "Enable compression"),
          t(
            "通常关闭，减少 CPU 开销。",
            "Usually disabled to reduce CPU work.",
          ),
        ),
        textInput(
          "default_domain",
          t("默认域名", "Default domain"),
          t("可留空。", "Optional."),
        ),
        flag("ping_leases", t("分配地址前检查占用", "Check addresses before assignment"),
          t("通常保持关闭；启用后会增加地址分配检查。", "Usually disabled; enabling adds an address availability check.")),
        textInput("server_cert", t("服务端证书路径", "Server certificate path"),
          t("路由器上的 PEM 证书绝对路径。", "Absolute path to the PEM certificate on the router."), {required:true}),
        textInput("server_key", t("服务端私钥路径", "Server private key path"),
          t("填写路径，不在页面上传或显示私钥内容。", "Enter the path; private key contents are never displayed."), {required:true}),
        textInput(
          "ip6addr",
          t("VPN IPv6 地址池", "VPN IPv6 pool"),
          t("可留空，例如 fd77::/64。", "Optional, for example fd77::/64."),
        ),
        textInput(
          "easy_public_url",
          t("员工连接地址", "Employee connection address"),
          t(
            "与客户端配置共用。可填写域名或 IP 和端口，默认使用 HTTPS。",
            "Shared with client profiles. Enter a host and optional port; HTTPS is implied.",
          ),
          { placeholder: "https://vpn.example.com:10443" },
        ),
      ]),
    ]);
    inputs.proxy_mode = element("select", {}, [
      element("option", { value: "auto", text: t("本机代理自动联动", "Automatic local proxy integration") }),
      element("option", { value: "gateway", text: t("通用网关（不限代理软件）", "Generic gateway (any proxy software)") }),
    ]);
    inputs.proxy_mode.value = s.proxy_mode;
    var gatewayFields = element("div", { className: "easy-fields wide" }, [
      textInput("proxy_gateway", t("代理网关 IPv4 地址", "Proxy gateway IPv4 address"),
        t("填写家庭网段内另一台能转发流量的网关。不能填写本机，也不能填写 HTTP/SOCKS 端口。", "Use another routing-capable gateway on the home LAN. Do not use this router or an HTTP/SOCKS port.")),
      textInput("proxy_dns", t("代理网关 DNS", "Proxy gateway DNS"),
        t("家庭网段内供代理账号使用的 DNS。代理节点和分流由网关自行管理。", "A DNS server on the home LAN for proxy accounts. The gateway manages proxy nodes and routing policy.")),
    ]);
    var accountFields = element("div", { className: "easy-fields" }, [
      field(t("代理接入方式", "Proxy integration"), inputs.proxy_mode,
        t("自动联动已适配 OpenClash、Nikki、Momo；其他软件可使用独立网关。切换方式前先关闭账号策略。", "Automatic integration supports OpenClash, Nikki and Momo. Other software can use an independent gateway. Disable account policy before changing integration."), true),
      gatewayFields,
      textInput("home_network", t("家庭局域网网段", "Home LAN network"),
        t("填写整个家庭网段，例如掩码 255.255.254.0 对应 192.168.18.0/23，包含 192.168.18.x 和 192.168.19.x。", "Use the whole home subnet: 192.168.18.0/23 (255.255.254.0) includes both 192.168.18.x and 192.168.19.x.")),
      textInput("direct_gateway", t("主路由 IPv4 地址", "Main router IPv4 address"),
        t("填写家庭主路由，不能填写本旁路由。", "Use the home main router, not this side router.")),
      textInput("direct_dns", t("直连账号 DNS", "DNS for direct accounts"),
        t("填写主路由或家庭网段内可直连的 DNS，确认上游不回指旁路由代理。直连账号只下发此 DNS，不使用上方的公共 DNS（例如 1.1.1.1）。", "Use a directly reachable main-router or home-LAN DNS resolver whose upstream does not return to the side router proxy. Direct accounts receive only this DNS, not the public DNS above (for example 1.1.1.1).")),
      textInput("proxy_ipaddr", t("代理账号 IPv4 网段", "Proxy account IPv4 network"),
        t("例如 10.78.0.0，不能与家庭网段或上方直连地址池重叠。", "For example 10.78.0.0. Must not overlap the home LAN or direct pool above.")),
      textInput("proxy_netmask", t("代理地址池掩码", "Proxy pool mask"),
        t("例如 255.255.255.0。", "For example 255.255.255.0.")),
    ]);
    var accountPolicy = element("section", {}, [
      element("h4", { text: t("按账号控制上网", "Account internet access") }),
      flag("account_policy", t("启用按账号控制代理权限", "Control proxy access per account"),
        t("两种接入方式共用账号权限、家庭网络访问和独立地址池。要求全量 IPv4 隧道且关闭 VPN IPv6。通用网关模式不修改代理软件配置，请让本机其他透明代理排除 VPN 流量。物理 LAN 隔离需要已适配的本机代理。",
          "Both integrations share account permissions, home LAN access and separate address pools. Requires a full IPv4 tunnel without VPN IPv6. Gateway mode leaves proxy configuration to its administrator; exclude VPN traffic from other local transparent proxies. Physical LAN isolation requires a supported local adapter.")),
      element("p", { className: "easy-muted", text: t("启用时会关闭整机软件和硬件流量加速，可能影响其他转发业务。关闭时恢复本功能保存的原值，保留外部修改。", "Enabling disables router-wide software and hardware flow offloading and may affect other forwarding. Disabling restores saved values while preserving external changes.") }),
      accountFields,
    ]);
    if (state.offloading) accountPolicy.appendChild(element("p", { className: state.offloading.valid ? "easy-muted" : "easy-notice error",
      text: !state.offloading.valid ? errors.offloading_state_invalid :
        t("流量加速恢复记录：", "Offloading recovery records: ") + state.offloading.owned +
        (state.offloading.owned ? t("；关闭策略时恢复仍由本功能持有的选项。", "; disabling restores options still owned by this policy.") : t("；尚未保存原值。", "; no original values recorded.")) +
        (state.offloading.external_changes ? t(" 检测到外部修改，恢复时将保留。", " External changes detected and will be preserved.") : "") }));
    function accessVisibility() {
      accountFields.hidden = !inputs.account_policy.checked;
      gatewayFields.hidden = inputs.proxy_mode.value !== "gateway";
      ["proxy_gateway", "proxy_dns"].forEach(function (key) {
        inputs[key].required = inputs.account_policy.checked && !gatewayFields.hidden;
      });
      ["home_network", "direct_gateway", "direct_dns", "proxy_ipaddr", "proxy_netmask"].forEach(function (key) {
        inputs[key].required = inputs.account_policy.checked;
      });
    }
    inputs.account_policy.addEventListener("change", accessVisibility);
    inputs.proxy_mode.addEventListener("change", accessVisibility);
    accessVisibility();
    function canSave() {
      return !draft.conflicts.size && !isBusy() && writable() && state.permissions.settings && state.settings_supported &&
        state.firewall_sync !== false && !(state.guard && state.guard.enabled);
    }
    var save = element("button", {
      type: "submit",
      className: "cbi-button cbi-button-apply",
      text: t("保存并应用", "Save and apply"),
      disabled: true,
    });
    var form = element("form", {}, [
      general,
      resourcePolicy,
      accountPolicy,
      advanced,
      element("div", { className: "easy-save-bar" }, [
        element("span", {
          className: "easy-muted",
          text: t(
            "应用前检查配置；运行中的 VPN 会短暂重启。",
            "Checks configuration before applying; a running VPN briefly restarts.",
          ),
        }),
        save,
      ]),
    ]);
    var draft = drafts.bind("settings", inputs, form), revision = state.revision;
    routeVisibility();
    accessVisibility();
    var draftVersion = 0, planning = false;
    function edited() { ++draftVersion; save.disabled = planning || !canSave(); }
    form.addEventListener("input", edited);
    form.addEventListener("change", edited);
    form.addEventListener("submit", async function (event) {
      event.preventDefault();
      if (planning || !canSave()) return;
      var plannedVersion = draftVersion;
      var values = {};
      Object.keys(inputs).forEach(function (key) {
        var input = inputs[key];
        values[key] =
          input.type === "checkbox" ? (input.checked ? "1" : "0") :
            input.type === "number" && input.value !== "" ? String(input.valueAsNumber) : input.value;
      });
      function lines(value) { return value.split(/\r?\n/).map(function (x) { return x.trim(); }).filter(Boolean); }
      values.easy_public_url = values.easy_public_url.trim();
      values.dns = lines(dns.value);
      values.routes = values.route_mode === "split" ? lines(routes.value) : [];
      planning = true;
      save.disabled = true;
      var finish = function () {
        if (finishPlanning !== finish) return;
        finishPlanning = null;
        planning = false;
        save.disabled = !canSave();
      };
      finishPlanning = finish;
      try {
        await preview.run(function (plan) {
          if (!form.isConnected) return;
          if (plannedVersion !== draftVersion) {
            notice(errorText({ code: "settings_draft_changed" }), true);
            return;
          }
          var impact = plan.impact, changes = [];
          if (impact.vpn_restart) changes.push(t("重启 VPN，中断当前连接", "restart VPN and interrupt current connections"));
          if (impact.firewall_reload) changes.push(t("立即重新加载防火墙", "reload the firewall immediately"));
          if (impact.account_rules) changes.push(t("立即更新账号网络规则", "update account network rules immediately"));
          if (impact.proxy_restart) changes.push(t("重启代理服务 ", "restart proxy service ") + impact.proxy_restart);
          if (impact.flow_offloading === "disable") changes.push(t("关闭整机流量加速，其他转发业务可能受影响", "disable router-wide flow offloading; other forwarding may be affected"));
          if (impact.flow_offloading === "restore") changes.push(t("恢复原有整机流量加速设置", "restore the previous router-wide flow offloading settings"));
          if (impact.offloading_preserved) changes.push(t("保留外部修改的流量加速选项", "preserve externally modified offloading options"));
          if (plan.capacity && plan.capacity.proxy && Number(values.max_clients) > Math.min(plan.capacity.direct.clients, plan.capacity.proxy.clients))
            changes.push(t("连接总上限高于单类地址池容量；直连/代理各自最多：", "The total exceeds an individual pool; direct/proxy capacities: ") + plan.capacity.direct.clients + "/" + plan.capacity.proxy.clients);
          var rates = plan.bandwidth;
          if (rates && (rates.upload.kbps || rates.download.kbps)) {
            function pair(key) { return rates.upload[key] + "/" + rates.download[key]; }
            changes.push(t("每台设备有效上传/下载上限（kbit/s，0 为不限）：", "Effective upload/download per device (kbit/s, 0 unlimited): ") +
              pair("kbps") + t("，满额合计：", ", at capacity: ") + pair("aggregate_kbps") + t("，预算：", ", budget: ") + pair("budget_kbps"));
          }
          var description = changes.length ? t("本次操作将：", "This operation will: ") + changes.join(t("；", "; ")) + "。" : t("保存配置，无需重启服务。", "Save configuration without restarting services.");
          if (impact.next_start) description += t("VPN 参数将在下次启动时使用。", "VPN parameters will be used on its next start.");
          confirm(t("应用服务设置", "Apply service settings"), description,
            { action: "settings", settings: values, revision: revision, allow_restart: true, impact_token: plan.impact_token },
            function () {
              if (!form.isConnected || plannedVersion !== draftVersion) throw { code: "settings_draft_changed" };
            });
        }, { action: "settings_plan", settings: values, revision: revision });
      } catch (error) { if (form.isConnected) notice(errorText(error), true); }
      finally { finish(); }
    });
    content.appendChild(
      element("section", { className: "easy-card" }, [
        element("h3", { text: t("常用服务设置", "Common service settings") }),
        form,
      ]),
    );
    if (!state.settings_supported)
      content.appendChild(
        element("p", {
          className: "easy-notice error",
          text: t(
            "当前使用自定义认证或代理 ARP。请先恢复普通账号认证和独立 VPN 地址池，再使用本页管理网络。",
            "Custom authentication or proxy ARP is configured. Restore password authentication and a separate VPN pool before managing networking here.",
          ),
        }),
      );
    if (state.firewall_sync === false)
      content.appendChild(
        element("p", {
          className: "easy-notice error",
          text: errors.firewall_unavailable,
        }),
      );
    var guardNotice = element("p", {className: "easy-muted", text: errors.guard_settings_locked});
    content.appendChild(guardNotice);
    function syncControls() {
      guardNotice.hidden = !(state.guard && state.guard.enabled);
      save.disabled = planning || !canSave();
    }
    syncControls();
    return syncControls;
  }
  renderSettings.cancel = cancel;
  return renderSettings;
};

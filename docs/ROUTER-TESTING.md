# OpenWrt 实机验收

适用于 OpenWrt 25.12 / APK 的 C 后端。使用独占维护窗口、已核对 SSH 主机密钥和 LAN 下的管理电脑。测试会添加临时账号、重启 VPN 和修改设置；不得在有正式 VPN 会话时执行。密码通过 `LANSYRA_ROUTER_PASSWORD` 传入，不写入源码或报告。

## 安装与回退验收

1. 核对 Actions 构件 SHA-256、内层 ZIP、全部包内校验值和 `BUILDINFO.json` 的提交、SDK、架构及 API。必须是含三个 APK 的生产套装，且最终 APK 解包审计已通过。
2. 备份并独立核验 UCI、账号、证书、代理选项、APK 状态与启停状态。确认 TUN、依赖 ABI、无未提交 UCI、无待恢复事务、零在线连接；预演新 APK 与匹配原版本的离线回退。遇到计划更换内核模块时停止。
3. 用 `sh install.sh --stage-upgrade /path/to/previous` 安装，检查 APK 版本、已安装文件清单中没有项目 Lua、`lansyra-backend --version`、真实 procd 实例、`occtl` 和只读 LuCI API。首次安装则使用 `sh install.sh`。暂存期间不要修改设置。
4. 在升级验收中执行 `sh install.sh --recover`，验证确实安装回旧 APK、配置和证书未变、原服务运行与启用状态恢复。再安装候选并用 `--commit-upgrade` 提交，运行后续业务验收。卸载/首次安装验收应用专用设备或可独立恢复的环境，不删除要保留的账号或证书。

## 测试入口

按账号代理权限使用 `tests/router_account_tests.py`。先安装当前服务端代码，停止 VPN、关闭账号策略与物理 LAN 隔离，仅运行待测的 OpenClash/Nikki/Momo 中一款。测试需要路由器上的 `openconnect`、`ip-full`、`nftables-json`、`curl`、`nslookup` 与网络命名空间支持。

```sh
python tests/router_account_tests.py --host 192.168.19.253 --known-hosts /path/to/known_hosts --proxy nikki \
  --home-network 192.168.18.0/23 --gateway 192.168.18.18 --dns 192.168.18.18 \
  --exercise --output test-results/nikki-accounts.json
```

将 `--proxy` 替换为 `openclash` 或 `momo`，分别测试；可加 `--guard` 验证与物理 LAN 隔离共存。密码仍从环境变量读取，或用 `--password-stdin` 经标准输入传入。两个 OpenConnect 客户端分别在独立命名空间建立真实隧道，检查地址池、家庭 LAN、DNS、HTTPS、内核代理计数、在线撤权、重连、fw4 重载以及代理关闭后直连可用。OpenClash 重载返回后可能尚未恢复规则，测试等待实际规则和监听就绪。测试恢复 VPN 设置并清除临时账号和网络资源；所选代理恢复为运行状态。原有启停状态和测试部署覆盖的文件应由测试前备份恢复。

测试传输网段使用 `192.0.2.240/29`，避免与 OpenClash 默认 Fake-IP 范围冲突。报告不含 SSH/VPN 密码、订阅、节点或私钥。测试证明路由器上的实际加密与代理转发，不代表外网端口映射、手机 Wi-Fi 同网段、长期性能或跨运营商连接已通过。

1. `tests/router_api_tests.py`：真实 LuCI 登录、匿名访问拒绝、API 10、CSRF、修订冲突、账号与服务、设置预检和五个平台配置导出。另用浏览器确认标签、按钮、窄屏布局和脚本错误。
2. `tests/router_vpn_tests.py`：通过 SSH 建立独立客户端网络命名空间，用 OpenConnect 验证 TLS、DTLS、账号地址池、网关 ICMP、DNS、HTTPS、在线撤权和按连接断开。等待实际 DTLS 建立后再传输。若站点明确禁止 VPN 账号 ping 管理网关，可显式用 `--gateway-probe dns`（Guard 流量子测试也支持）；仍验证隧道 DNS 和 HTTPS，将 ICMP 单独记为受本地策略阻止，不调整防火墙。查询失败不算撤权成功。需要路由器已有 `openconnect`、完整 iproute2、nftables、curl 和 nslookup；管理电脑需要 `paramiko`。已使用 OpenClash 且开启账号策略时可另加 `--openclash` 串行复测：使用临时代理账号和仅计数的 nft 规则，证明 VPN 流量到达实际 OpenClash 监听端口，不重启服务或更改代理选项。
3. `tests/router_guard_tests.py`：使用已配置且运行的代理，验证确认、普通 LAN 代理与 DNS 拦截、管理访问、设置锁定、真实 VPN 流量和关闭恢复。`--unconfirmed-recovery` 额外等待真实时限，其间不要从其他页面确认。

接口和流量测试必须显式添加 `--exercise`。API 测试的 `--server` 可指定证书覆盖的导出地址；默认使用已保存的公开入口，未配置时才使用管理地址。管理 IP 同时作为 VPN DNS 时不能作为隧道入口，CA 导出还要求证书匹配该名称。导出检查不会连接这个地址；不要为了测试更换现有证书或放松校验。MPTCP 开关会临时切换并恢复，分流检查临时关闭账号策略后恢复：

```sh
python tests/router_api_tests.py --url http://192.168.1.1 --exercise
python tests/router_vpn_tests.py --host 192.168.1.1 --known-hosts /path/to/known_hosts --exercise
python tests/router_guard_tests.py --url http://192.168.1.1 --known-hosts /path/to/known_hosts --exercise --unconfirmed-recovery
```

单客户端流量测试使用 `192.0.2.240/30`，不能与双账号或其他使用同一测试地址段的作业并行。测试仅对指定 veth 上这对地址与 OpenConnect 端口的外层 TCP/UDP 临时绕过 `fw4` 中的透明代理入口；VPN 隧道内流量仍经过实际账号策略和代理。结束时核对客户端、账号、veth、命名空间、临时规则和 DNS 文件已清理；有清理失败不算通过。若管理连接中断，恢复连接后按报告的 `run_id` 核对清理和原配置，不要直接重跑。

## 结果与边界

通用网关验证使用 `--proxy gateway --proxy-gateway <家庭网关地址> --proxy-dns <家庭DNS地址>`，其他参数不变，不传 `--guard`。先停用本机透明代理或确保其排除 VPN 流量。测试验证授权池的策略路由、DNS、HTTPS 与双账号权限；网关上具体软件的节点选择仍需单独验收。

后台操作验收应检查提交回执、操作最终状态、同 ID 去重和页面刷新后的继续查询。收到网络超时不能自动重发；测试脚本只对确定发生在写入前的配置锁 `busy` 响应有界重试。

Python 报告默认写入 `test-results/router-api.json` 和 `test-results/router-vpn.json`，不保存登录密码、Cookie 或 VPN 凭据。正式记录前保存精简报告，再清理临时输出。安装/卸载还应单独确认 APK 状态、恢复目录消失、账号证书清理及重复运行结果；APK 的 `--simulate` 输出不能代替实际卸载。

C 主机回归由 `scripts/test-native-server.sh` 运行；`server_native_install_tests.py` 在隔离目录用 APK 和 procd 夹具验证首次安装、升级提交、回退和外部编辑门禁。原生策略、LuCI v10 适配和三种代理的浏览器回归入口见[构建说明](BUILD.md#验证)。上述均不能代替实机。

网络命名空间测试验证真实的加密、认证、隧道和转发路径，但客户端仍在同一台路由器中，不能替代 Windows/手机、外网接入、长期重连或吞吐压力验收。未配置 OpenClash/Nikki/Momo 时，实机只验证隔离预检拒绝和无副作用；需要现有可用节点才能执行真实代理流量和隔离验收。`router_vpn_tests.py --guard-enabled` 可以单独检查已确认开启的隔离状态。

`router_vpn_tests.py --openconnect /绝对路径` 可指定已核验的临时客户端。测试使用独立连接脚本，客户端仍需匹配设备架构和现有共享库；测试完成后清理临时二进制。

## 原生候选的只读检查

原生 API 10 诊断包不安装、不切换管理入口。在管理电脑核对 Actions 构件的 ZIP 摘要，再使用包内 `SHA256SUMS` 核对 APK 和 `BUILDINFO.json`。选对架构且确认固件共享库兼容后，仅把 APK 上传到测试设备的临时目录。不要运行 `apk add`、生产 `install.sh` 或重启服务。

```sh
# apk 为已核对的 APK 的绝对路径。
scratch=$(mktemp -d /tmp/lansyra-check.XXXXXXXX) || exit 1
trap 'rm -rf -- "$scratch"' EXIT
apk extract --allow-untrusted --destination "$scratch" "$apk" || exit 1
bin="$scratch/usr/libexec/lansyra-native-check"
wc -c < "$bin"
sha256sum "$bin"
# ELF 大小和摘要必须分别等于 BUILDINFO.json 的 binary_bytes、binary_sha256。
"$bin" --version && "$bin" --check
```

以 root 执行，比较检查前后的 UCI、ocserv 模板和 APK 数据库摘要，以及 ocserv PID 和进程启动时间；只保留核对结果，不输出配置正文或凭据。`--check` 验证二进制和系统库能加载，并可读取现有状态与证书能力；它**不验证**生产安装、Guard 规则应用、账号撤权、真实 VPN 转发或升级回退。

## 连接数与资源验收

新增 tests/router_resource_tests.py，要求真实服务运行、隔离关闭且没有既有 VPN 会话。使用已核对的 SSH known_hosts；指定一枚未占用的家庭 LAN 地址给临时 HTTP 目标，先做 ARP 重复地址检测，再创建独立命名空间。需安装 openconnect、uhttpd、arping、完整 iproute2、nftables 与 curl。


```sh
python tests/router_resource_tests.py --host 192.168.19.254 --known-hosts /path/to/known_hosts --traffic-address 192.168.19.252 --clients 64 --exercise
```

密码仍经 LANSYRA_ROUTER_PASSWORD 环境变量传入。最多 128 个独立账号，按 1/4/8/16/32/64/指定数量逐级建立不同账号的 TLS 连接，采样 PSS、句柄、整机 CPU、可用内存、管理 API 与 DNS 耗时；可用内存低于 256 MiB 停止。默认设置每台上传/下载各 500 kbit/s 固定份额，上传和下载可用 --upload-kbps / --download-kbps 调整，传输超时随预算调整，检查实际 ocserv 配置和 4 MiB 下载，再做并行下载。测试传输使用 198.19.252.0/23，并为本次 veth/目标添加透明代理绕过规则；真实 VPN 数据仍经过账号策略。所有命名空间、账号、临时规则、HTTP 目标及设置在 finally 中清理或恢复；报告保留清理失败。

64 个连接确认有资源余量后，再以 `--clients 128 --upload-kbps 250 --download-kbps 250` 验证 128 个连接；这保持与默认 64 个连接相同的总上传/下载预算（各 32000 kbit/s），便于比较连接数自身的开销。2026-12-08 的 N1 同机测试在 64 路、128000 kbit/s 下载预算下曾达到整机 100% CPU，因此默认测试份额降为 500 kbit/s；不能只因内存充足就继续增加并发负载。

客户端、服务端和流量目标共用一台路由器，数据不能直接当成独立公网吞吐或长时间容量保证。不要同时执行会修改路由器设置的其他验收。

## CPU 归因与优化边界

2026-12-08 的 128 客户端记录中，下载阶段整机 CPU 为 63.36–79.16%，其中 ocserv 服务端占整机 31.15–43.00%，测试客户端占 21.63–27.48%；128 路空闲时服务端占整机仅 0.23%。同机 CPU 数值不能直接用作独立外部客户端的服务端容量结论。必须同时报告吞吐、连接数、协议、包长、CPU 核数、服务端/客户端/内核占用和是否启用代理。

数据面与管理面分开测量。迁移管理层到 C 不直接降低加解密、内核转发或代理开销。用同一设备和配置多次测量 `status`、`online`、`data` 往返中位数、响应大小和设备 `/proc` 采样；往返耗时包含 CGI 与网络，不等于 C 进程 CPU。最终吞吐与长期容量应使用独立客户端主机验证，不为跑分绕开授权或防火墙。

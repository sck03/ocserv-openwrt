# OpenWrt 实机验收

适用于本项目 OpenWrt 25.12 / APK 服务端。使用尚未部署的测试路由器和局域网 SSH，先备份配置。测试会添加临时账号、重启 VPN 和修改服务设置；不能在有正式用户连接时执行。密码通过 `LANSYRA_ROUTER_PASSWORD` 环境变量传入，不写入测试源码或报告。

## 测试入口

按账号代理权限使用 `tests/router_account_tests.py`。先安装当前服务端代码，停止 VPN、关闭账号策略与物理 LAN 隔离，仅运行待测的 OpenClash/Nikki/Momo 中一款。测试需要路由器上的 `openconnect`、`ip-full`、`nftables-json`、`curl`、`nslookup` 与网络命名空间支持。

```sh
python tests/router_account_tests.py --host 192.168.19.253 --proxy nikki \
  --home-network 192.168.18.0/23 --gateway 192.168.18.18 --dns 192.168.18.18 \
  --exercise --output test-results/nikki-accounts.json
```

将 `--proxy` 替换为 `openclash` 或 `momo`，分别测试；可加 `--guard` 验证与物理 LAN 隔离共存。密码仍从环境变量读取，或用 `--password-stdin` 经标准输入传入。两个 OpenConnect 客户端分别在独立命名空间建立真实隧道，检查地址池、家庭 LAN、DNS、HTTPS、内核代理计数、在线撤权、重连、fw4 重载以及代理关闭后直连可用。OpenClash 重载返回后可能尚未恢复规则，测试等待实际规则和监听就绪。测试恢复 VPN 设置并清除临时账号和网络资源；所选代理恢复为运行状态。原有启停状态和测试部署覆盖的文件应由测试前备份恢复。

测试传输网段使用 `192.0.2.240/29`，避免与 OpenClash 默认 Fake-IP 范围冲突。报告不含 SSH/VPN 密码、订阅、节点或私钥。测试证明路由器上的实际加密与代理转发，不代表外网端口映射、手机 Wi-Fi 同网段、长期性能或跨运营商连接已通过。

1. `tests/router_runtime_tests.lua` 在路由器本机运行：真实 UCI 渲染、ocserv 配置校验、nixio 进程退出/超时、原子文件与目录同步。只读现有配置，临时文件在执行后移除。
2. `tests/router_api_tests.py` 在管理电脑运行：真实 LuCI 登录、接口版本、CSRF、修订冲突、账号操作、服务控制、设置预检/回滚、五个平台配置导出和状态耗时。使用随机测试账号，结束时删除自己的账号并恢复原设置、导出选项及启停状态。
3. `tests/router_vpn_tests.py` 在管理电脑运行：通过 SSH 在路由器建立独立客户端网络命名空间，使用真正的 OpenConnect 客户端验证 TLS、DTLS、网关 ICMP、DNS、HTTPS、账号撤销与按连接断开。需要路由器已有 `openconnect`、完整 iproute2、nftables、curl 和 nslookup；管理电脑需要 `paramiko`。只给临时 veth 增加一条入站规则，不改管理电脑的路由。
4. `tests/router_guard_tests.py` 使用已配置且运行的代理，验证开启/确认、普通 LAN 代理与 DNS 拦截、管理访问、网络设置锁定、隔离中的真实 VPN 流量及关闭恢复。`--unconfirmed-recovery` 额外等待实际确认期限，验证无人确认后的自动恢复；测试期间不要在另一个管理页确认该操作。

接口和流量测试必须显式添加 `--exercise`。API 测试的 `--server` 可指定证书覆盖的导出地址；默认使用已保存的公开入口，未配置时才使用管理地址。管理 IP 同时作为 VPN DNS 时不能作为隧道入口，CA 导出还要求证书匹配该名称。导出检查不会连接这个地址；不要为了测试更换现有证书或放松校验。MPTCP 开关会临时切换并恢复，分流检查临时关闭账号策略后恢复：

```sh
python tests/router_api_tests.py --url http://192.168.1.1 --exercise
python tests/router_vpn_tests.py --host 192.168.1.1 --exercise
python tests/router_guard_tests.py --url http://192.168.1.1 --exercise --unconfirmed-recovery
```

将 `router_runtime_tests.lua` 上传到路由器临时目录，再执行 `lua /tmp/router_runtime_tests.lua`。确认后删除上传的脚本。流量测试使用 `198.18.253.0/30` 作为隔离的传输网段，发现该路由已存在时拒绝运行；使用当前 VPN 地址池和 DNS，不假定公共 DNS 一定可达。测试结束清理客户端、账号、veth、命名空间、临时防火墙规则及 DNS 文件。若连接或清理失败，报告保留错误；检查现场后重试，不把失败当作通过。

## 结果与边界

通用网关验证使用 `--proxy gateway --proxy-gateway <家庭网关地址> --proxy-dns <家庭DNS地址>`，其他参数不变，不传 `--guard`。先停用本机透明代理或确保其排除 VPN 流量。测试验证授权池的策略路由、DNS、HTTPS 与双账号权限；网关上具体软件的节点选择仍需单独验收。

后台操作验收应检查提交回执、操作最终状态、同 ID 去重和页面刷新后的继续查询。收到网络超时不能自动重发；测试脚本只对确定发生在写入前的配置锁 `busy` 响应有界重试。

Python 报告默认写入 `test-results/router-api.json` 和 `test-results/router-vpn.json`，不保存登录密码、Cookie 或 VPN 凭据。正式记录前保存精简报告，再清理临时输出。安装/卸载还应单独确认 APK 状态、恢复目录消失、账号证书清理及重复运行结果；APK 的 `--simulate` 输出不能代替实际卸载。

原生实机检查不能被提供额外方法的 UCI 替身或自动搜索 PATH 的执行器替身代替。Linux 安装/卸载回归分别在 `server_install_tests.py`、`server_uninstall_tests.py`；其执行器替身遵守 execv 路径约束。配置渲染回归的原生游标不提供 LuCI 的 `get_first`。

网络命名空间测试验证真实的加密、认证、隧道和转发路径，但客户端仍在同一台路由器中，不能替代 Windows/手机、外网接入、长期重连或吞吐压力验收。未配置 OpenClash/Nikki/Momo 时，实机只验证隔离预检拒绝和无副作用；需要现有可用节点才能执行真实代理流量和隔离验收。`router_vpn_tests.py --guard-enabled` 可以单独检查已确认开启的隔离状态。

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

ocserv 数据面与加密库已是原生实现，Lua 管理层不负责逐包加解密。C 或 Rust 重写管理代码不能直接降低加密、内核转发和代理软件的开销。当前优先保留 UDP/DTLS 能力、默认关闭压缩，并减少管理读取的模块初始化、外部命令与重复序列化。账号权限依赖的防火墙与流量加速限制不能为跑分而绕开。

管理读取比较应在同一设备、相同配置和无既有会话时进行：每次启动独立 Lua 进程，用 `os.clock()` 测量 `require` 的 CPU 时间，以 `collectgarbage("collect")` 后的 `collectgarbage("count")` 统计 Lua 堆，枚举 `package.loaded` 统计加载模块；多次采样取中位数。另用同一 LuCI 会话测量 `status/online/data` 往返耗时；它包含网络与 CGI 开销，不能等同于 CPU 时间。安装前后结果与设备版本一起保存，不能用单次冷请求声称提升比例。

后续若采样证明管理轮询或批量会话操作占主要 CPU，才考虑以独立 C/Rust 组件集中采样，通过有界 IPC 返回投影；需要保留授权、缓存失效和事务一致性。若热点在 ocserv/GnuTLS、TLS 回退、softirq 或代理链，应分别优化原生热点、传输配置和转发路径，不先重写整套服务端。最终吞吐与长期容量仍应使用独立客户端主机验证。

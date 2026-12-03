# 验证记录

## 2026-12-03：按账号控制三款代理、N1 实机验收与读取优化

管理页 `0.12.0-r1`、ocserv 配方 `1.6.0-r8`、API v6、设置契约 4、隔离记录 schema 5。按账号授权共用会话绑定、防火墙和源路由，适配 OpenClash、Nikki、Momo；默认直连主路由，需要代理的账号显式授权。两类账号均下发家庭 LAN 路由。命令行与管理页共用账号事务；Android 默认保留家庭 LAN 的隧道路径并优先使用服务端 DNS；在线列表按需读取，慢列表请求不再阻塞摘要轮询。

功能提交 `54591c1` 的[自动回归 47029516362](https://github.com/sck03/ocserv-openwrt/actions/runs/47029516362) 四个任务全部通过：portable、linux、account-network、apple-storage。服务端逻辑 142、隔离事务 111、账号策略/会话 10、账号后台/回滚 9、控制器 20、代理运行 22 项通过。三款代理浏览器检查各 28 项，公共表格 20、轮询 35、按需在线 8 项，共 147 项，浏览器无脚本异常。Linux 网络命名空间验证实际 nftables、源路由、DNS、接口/来源绑定、撤权、路由冲突与清理；N1 暴露的 iproute2 空表错误格式已改为通过全表查询确认空表，避免将任意命令失败当成空表。

| N1 实机项目 | 结果 |
| --- | --- |
| OpenClash `0.48.002` | 10 项通过：双地址池、家庭网关、DNS/HTTPS、代理入口计数、显式代理阻断、fw4 重载、在线撤权重连、停代理后直连可用及恢复。 |
| Nikki `2026.10.10` / LuCI `1.26.2` | 首轮 9 项通过；账号授权与物理 LAN 隔离联测 12 项通过，包含两项开关共存和恢复、在线撤权、重连。 |
| Momo `2026.10.14` / LuCI `1.2.2` | 10 项通过，覆盖与 OpenClash 相同的账号流量与恢复行为。 |
| 设备还原 | 293 个原始配置和程序文件 SHA-256 一致；移除测试账号、命名空间、审计规则、策略路由、临时 OpenConnect 及其新依赖。恢复原 API v5、VPN/三个代理关闭、物理 LAN 隔离关闭，无待恢复事务。 |

设备为 Phicomm N1，OPL_FW4 v0.0.8 / OpenWrt 25.12-SNAPSHOT，内核 `6.12.66-flippy-94+`。N1 地址 `192.168.19.253/23`，家庭网段 `192.168.18.0/23`，主路由与直连 DNS `192.168.18.18`。测试沿用原代理订阅和分流，三款均为 TCP REDIRECT / UDP TUN 配置。账号测试使用两个路由器内的独立网络命名空间和真实 OpenConnect 加密隧道；内核计数证明授权 TCP 进入透明代理，直连流量经 LAN 与指定 DNS。OpenClash 的 fw4 重载异步重建规则，测试等待规则和监听实际就绪。

实机采用当前源码覆盖已安装的 ocserv 1.6.0 集成层，未重新编译六架构 APK。此次没有外网端口映射、手机同网段 NAS、长时间漫游、吞吐、任意 UDP 负载或完整移动端构建验收；代理入口计数也不等同于每个目标最终使用远端代理节点。完整但精简的无凭据结果保存在 [实机报告](validation/2026-12-03-account-access.json)。原始设备备份保留在测试机仓库外 `E:\OpenVPN-Backups\n1-20261203-account-access`，不提交到 Git。

使用项目保护脚本清理约 7.3 MiB 的参考源码、测试日志/截图与 Python 缓存。旧 `dist` 和历史 `artifacts` 共 30,606,478 字节（约 29.2 MiB），递归删除被自动审批拦截，因此移至仓库外 `E:\OpenVPN-Backups\obsolete-builds-20261203` 保留可恢复副本；该部分尚未释放磁盘空间。工作区不再混有旧发行包，没有发现需要迁移或删除的项目数据库。源码、上述精简结果和设备恢复备份保留。

## 2026-11-20：API v5、功能读取隔离与证书生命周期

本次修复临时证书探测失败缓存、未支持的服务配置导致整页不可读、公共 CA 格式不一致及活动 Windows 会话 CA 被其他进程清理的风险。增加独立功能读取模块、隔离状态投影、公共 CA 校验、macOS 扩展激活适配与 Android 表单控件模块；配置编辑提示统一中文/英文/波斯文。

本机已执行：Windows 原生配置/DPAPI 回归 131 项（包含真实子进程 CA 文件保护和公共 CA corpus 往返）；服务端逻辑 142 项、隔离事务 108 项；完整浏览器 140 项，随后新增异步能力回归后轮询套件为 35 项；其余便携回归和清理检查见后续最终构建记录。浏览器无脚本错误。OpenWrt 业务逻辑使用模拟 UCI/nixio/服务边界，不能替代真实路由器验收。

平台构建与验证均以本轮源码执行，功能实现为 `5c71a00`；`5bd7340` 补齐 Linux GIO TLS 依赖，`2d27629` 将管理页/服务包更新为 `0.11.0-r1` / `1.6.0-r7` 并加强包依赖审计。后续提交只整理验证记录、构建和安装说明。

| 验证 | 结果与证据 |
| --- | --- |
| Windows x86/x64 | 两种架构编译、源码打包和原生运行通过：[CI 44568292352](https://github.com/sck03/ocserv-openwrt/actions/runs/44568292352)。每架构包括连接 61、配置/DPAPI 131、界面 51、WSH 7、资源 9、回环认证 35 项，以及存储、DPI、系统代理检查。x64 另通过 WFP 4 项和隔离 Wintun/CSTP 隧道 8 项。 |
| Windows 资源 | 两架构各处理 600,000 个事件、1,000 次排空；x64 私有内存前后均 2,088,960 字节、句柄均 118。x86 私有内存 2,056,192 → 2,138,112 字节、句柄均 135。这是有界队列压力回归，不代表真实 VPN 的完整性能测量。 |
| Android | arm64-v8a / armeabi-v7a / x86_64 原生核心、Debug APK、单元测试、16 KiB 对齐和签名校验通过：[CI 44568297863](https://github.com/sck03/ocserv-openwrt/actions/runs/44568297863)。 |
| macOS | arm64/x86_64 Universal 未签名归档和系统扩展编译通过：[CI 44568312103](https://github.com/sck03/ocserv-openwrt/actions/runs/44568312103)。Apple 公共配置、存储和诊断回归通过。 |
| Linux | amd64/arm64 编译、CTest、界面冒烟、DEB 审计及 Debian 13 / Ubuntu 26.04 安装验证通过。补齐 `glib-networking` 后再次通过：[CI 44570528747](https://github.com/sck03/ocserv-openwrt/actions/runs/44570528747)；最新源码的独立 Debug CTest 亦通过。 |
| 服务端 | [CI 44568318371](https://github.com/sck03/ocserv-openwrt/actions/runs/44568318371) 通过真实证书工具、安装/卸载、事务、命名空间隔离及浏览器回归；逻辑 142、隔离事务 108、证书 14、安装 52、卸载 19 项。浏览器三种代理共 143 项（每款 UI 27，表格 20，轮询 35，在线详情 7），无脚本错误。本轮选择 `validate_only`，未重新编译六架构 ocserv APK。 |
| 源码包 | Windows、Android、Linux/macOS 源码包均由对应任务生成；新增公共 CA 头文件、Android 校验模块、表单控件、macOS 激活模块及测试样例均纳入对应源代码包。 |

首次独立 Linux Debug 任务暴露了未显式安装 GIO TLS 后端的问题；已修正 CI、DEB 依赖和构建说明，后续验证通过。没有将初次失败计为通过，也没有用旧发行包替代新源码构建。

工作区使用 `scripts/clean-workspace.ps1 -DeepClean -Apply` 删除约 **0.906 GiB** 的生成文件与依赖缓存，没有需要移至手动删除目录的文件。源码、发行包、备份和私有配置保留。本地证据归档为 `artifacts/verification/refactor-20261120.zip`，SHA-256 为 `e71389fe38fe5a9690b503692ae25f152f679ea357d4b609e84a2c6e43118804`；归档 CRC 与 SHA-256 已检查。再次本地构建需要按构建说明恢复依赖。

本轮未重新构建未改动的 iOS 应用，未对真实路由器、移动设备进行公网/长期漫游验收，也未进行 Apple 签名安装。Windows 隧道与防火墙测试运行在隔离 CI 主机中；上述检查不能替代部署环境的设备验收。

本页记录岚序（Lansyra）全新安装版本的验证证据与实机边界。以前的打包和系统升级记录见[历史版本](https://github.com/sck03/ocserv-openwrt/blob/ba903fe/docs/VALIDATION.md)。

## 2026-11-19 接口 v4、输入校验和生命周期完善

管理页 0.10.0-r1 使用接口 v4。在线内容版本与写入失效代次分离，同内容跨 TTL 保持版本；新增独立的在线查询与客户端分发模块。Pin/CA/地址模式各自提供能力，CA 验证包含 serverAuth 用途；下载错误在页面内显示。旧管理接口和字段不保留适配层。

Windows 完整网络计划先校验再执行，新增恶意 DNS、地址、掩码、接口、MTU 和路由数量用例；断开不依赖新 DNS/路由。Linux 新增实际连接控制器的取消、空激活结果与过时代次测试。Android 共用存储观察恢复策略，IO 错误最多重试三次，支持手动重载；图标缓存采用 4 MiB 字节限额。iOS 补齐诊断 JSON 导出，与 macOS 共用字段过滤及 1 秒等待上限，新增超时、重复回调与敏感字段过滤测试。

本地服务逻辑 140、隔离事务 107、控制器权限/版本/导出错误 17、真实证书用途校验 7 项通过。Windows 随包脚本 42、C++ 路由覆盖 43、清理工具 13 项通过。Chrome 完整回归通过 140 项，新增不可用 Pin、导出错误恢复与同内容标签往返检查，无浏览器脚本错误。连同构建规则、会话查询、维护和打包等本地分项，共 641 项通过；新增的源码包回归逐项核对 Linux CMake 输入均存在于实际 ZIP 中。

Android 锁定源码生成成功，Gradle 9.9.1 启动成功，本机因缺少 Android SDK 未执行完整 Android 编译。Linux 安装/卸载与 Apple 检查需对应平台运行器。本轮没有真实 VPN 服务器、手机切网/耗电、路由器吞吐或已签名 Apple 扩展的设备验收，不把合成回归等同于这些指标。

本地日志和摘要已归档到 `artifacts/verification/2026-11-19-audit-refactor`。清理工具实际删除约 64.5 MiB 的生成工程、测试产物和 Python 字节码，确认四个目标目录均已移除，无需手动删除的残留；保留发行包、备份、私有配置及锁定源码归档。

实现提交为 `e1ab06d`，Android 编译修正为 `830df98`，对应源码打包完善为 `cb68589`。以下验证均通过，之后的提交仅整理说明和证据；各平台运行代码与对应验证提交一致：

- [自动回归](https://github.com/sck03/ocserv-openwrt/actions/runs/44543392280)：便携回归、Linux 5 个 CTest 目标、Apple 存储及新增诊断过滤/超时/重复回调测试。
- [Windows x86/x64](https://github.com/sck03/ocserv-openwrt/actions/runs/44539768053)：完整编译、原生运行及隔离网络回归。
- [Android](https://github.com/sck03/ocserv-openwrt/actions/runs/44542027332)：三架构原生库、Kotlin 编译、JUnit（含存储观察恢复）、APK 签名及 16 KiB 对齐检查。首轮发现 IP 分流页面缺少中文判断声明，修正后完整重跑通过。
- [macOS / Linux](https://github.com/sck03/ocserv-openwrt/actions/runs/44543442731)：macOS Universal 应用与扩展、Linux amd64/arm64，以及 Debian 13 / Ubuntu 26.04 四组安装启动检查；对应源码包已包含新增测试。
- [iOS](https://github.com/sck03/ocserv-openwrt/actions/runs/44539754035)：应用及隧道扩展未签名归档编译通过，包含新增诊断导出入口。
- [OpenWrt](https://github.com/sck03/ocserv-openwrt/actions/runs/44539774743)：六架构套装、完整服务端回归及对应源码包。

本次只推送源码和生成工作流附件，没有发布 Releases 或部署设备。源码打包检查发现并补齐了 Linux 新测试清单，后续以实际 ZIP 的 CMake 输入完整性回归防止遗漏。

## 2026-11-19 接口 v3、连接控制与按需查询重构

管理页 0.9.0-r1 / ocserv 1.6.0-r6 使用接口 v3、设置契约 3 和隔离记录 schema 4，移除客户端 DNS 分流设置，按新套装全新安装。Windows 0.9.0、Android 0.4.0 修正服务器变化时的新输入处理，Windows HOTP 改为发码前持久预留。Windows / Linux 的连接控制从界面分离，Linux 版本为 0.3.0。现有私有文件结构未变化，不引入旧数据迁移层。

本地 Lua 服务端及公共导出回归通过 138 项，隔离事务 107 项、控制器权限/版本 14 项、代理运行检查 22 项。真实 OpenSSL 证书与 certtool 验证通过 6 项，覆盖匹配链和域名、错误 CA、错误域名、证书轮换、私钥混入及验证中材料变化。这里的证书检查执行真实密码学验证，UCI/procd/nixio 仍使用隔离接口。

Chrome 三种代理各通过 25 项页面检查，4096 会话表格通过 20 项、请求生命周期 32 项、新的摘要/列表按需读取 6 项，总计 133 项且无脚本异常。新夹具独立于测试用例，浏览器入口无需预先运行整套回归。旧列表不能覆盖新摘要，非账号页不拉取列表，取消后的旧请求不能释放新请求。

合成的 4096 会话样例中，完整在线响应 JSON 为 354,318 字节，含禁用隔离状态的摘要为 218 字节。连续 50 次摘要缓存命中没有完整在线文件读取、occtl 调用或文件写入。该结果只覆盖模拟数据的 JSON 体和调用计数，未测量真实 HTTP/TLS 开销、路由器 CPU、峰值 RSS 或 VPN 吞吐。

本地 Windows 配置/DPAPI 回归通过 112 项，新增显式凭据保留、HOTP 计数复用拒绝、持久写入失败及 URI 边界检查。修改的 Windows 控制器、会话、认证和界面源码通过编译器语法检查。完整原生包及其他平台以对应工作流验证为准：[自动回归](https://github.com/sck03/ocserv-openwrt/actions/workflows/regression.yml)、[Windows](https://github.com/sck03/ocserv-openwrt/actions/workflows/build-client.yml)、[Android](https://github.com/sck03/ocserv-openwrt/actions/workflows/build-android.yml)、[Linux/macOS](https://github.com/sck03/ocserv-openwrt/actions/workflows/build-desktop.yml)、[服务端](https://github.com/sck03/ocserv-openwrt/actions/workflows/build-server.yml)。

清理工具的 Windows 回归通过 13 项，包括预览、受保护路径、已跟踪源码、目录占用，以及删除失败后归集到同一目录。当前版本不包含本轮真实路由器部署、手机切网/耗电或 Apple 签名扩展连接的验收。

实现提交 [`108fe4e`](https://github.com/sck03/ocserv-openwrt/commit/108fe4e9c3ff05925858bd7007a40fd1d8fda1d4) 的五组工作流均通过：[自动回归](https://github.com/sck03/ocserv-openwrt/actions/runs/44504067563)、[Windows x86/x64 构建及原生运行](https://github.com/sck03/ocserv-openwrt/actions/runs/44504637515)、[Android 三架构 APK 与单元测试](https://github.com/sck03/ocserv-openwrt/actions/runs/44504637206)、[macOS Universal 与 Linux 两架构及四组安装检查](https://github.com/sck03/ocserv-openwrt/actions/runs/44504637030)、[OpenWrt 六架构套装](https://github.com/sck03/ocserv-openwrt/actions/runs/44504637485)。发布 Releases 任务按本次参数跳过，产物保留在工作流附件；未部署真实设备。

本地分项检查合计 685 项通过，跳过的 Linux 专属检查由上述 CI 补充。精简证据归档至 `artifacts/verification/2026-11-19-refactor`；随后删除约 28.93 MiB 的构建与测试临时文件，确认两个目标目录已移除，无需手动删除的残留。发行包、备份、私有配置和锁定源码归档保留。

## 2026-11-19 接续复核、跨请求缓存与分支整理

原会话的修复已完整包含在 [`fb70ebd`](https://github.com/sck03/ocserv-openwrt/commit/fb70ebd)：DNS 与平台能力统一校验、LuCI 服务重启入口、Windows 网关信任更新、Linux CA 模式切换，以及 Android 准备取消与会话释放通知。该提交的[自动回归](https://github.com/sck03/ocserv-openwrt/actions/runs/44300684226) 三个任务全部通过。继续采用当前管理接口 v2、设置契约 2 和各平台独立存储 schema，不增加旧数据或旧接口迁移。

本轮新增跨请求缓存回归：8 个独立 Lua 模块入口读取 4096 条会话，按 3 秒间隔交错执行 30 轮，共 240 次读取。5 秒缓存有效期内复用已完成快照，总共执行 15 次底层查询、命中 225 次；每次命中均无运行文件写入。缓存采用实际 JSON 文本编码/解码，样例快照为 551,963 字节。这是模拟 UCI/nixio/occtl 和虚拟时钟的行为检查，不是实际并发进程、路由器 CPU、HTTP 序列化耗时或带宽测量；运行模块和接口保持本轮起点的实现。

服务端逻辑与导出共 135 项、隔离事务 107 项、控制器 13 项、服务端打包 13 项通过。Chrome 对 OpenClash、Nikki、Momo 三个独立后端各通过 25 项页面检查，4096 会话表格 20 项、轮询 32 项通过，均无脚本异常。客户端源码未变，复用原会话已编译的测试程序，针对当前公共配置样例复核 Windows 配置 99 项、Android 会话所有权 4 项通过；没有部署或连接真实设备。

核对 `codex/runtime-contracts` 的本地与远端提交均为 `main` 的祖先后删除分支，本地及 GitHub 仅保留 `main`。归档精简报告后，清理脚本删除 71 个生成文件、11,352,916 字节（约 10.83 MiB）；145 个发行包、备份和私有配置文件的 SHA-256 清理前后一致。当前锁定依赖、开发工具和有效验证证据保留。

自动执行审查拒绝删除原会话的临时编译目录，仅返回 `blocked by policy`。已将其 39 个文件、25,086,803 字节（约 23.92 MiB）统一移到 `artifacts/待手动删除-20261119/previous-session-compiler/`，移动前后逐个 SHA-256 一致，可手动删除整个 `artifacts/待手动删除-20261119/`。本轮精简证据保存在 `artifacts/verification/2026-11-19-continuation/`。

## 2026-11-18 管理接口 v2 与客户端配置回归

管理页 0.8.2-r1 与 ocserv 1.6.0-r5 使用设置契约 2。Lua 5.1 服务端回归通过 134 项，隔离事务通过 107 项。固定指纹与首次确认两种实际导出逐字节匹配共享样例。缺少 CA、无法读取 Pin、入口与 DNS 冲突以及 Android 与 DNS 分流不兼容的保存请求都保留原修订号。

Chrome 在 OpenClash、Nikki、Momo 三个独立模拟后端各通过 25 项页面检查，4096 会话列表通过 20 项，轮询通过 32 项。Windows 原生配置测试通过 99 项，Android 会话所有权 JUnit 通过 4 项。此版本的真机连接、吞吐、内存和耗电仍待设备验证。下一节的 N1 记录对应上一套包。

## 2026-11-18 N1 原生启动、卸载与 Nikki 实机验收

管理页为 **0.8.1-r1**，ocserv 为 **1.6.0-r4**。核心修复提交 [`14d60ca`](https://github.com/sck03/ocserv-openwrt/commit/14d60ca)，补齐套装文档及实机隔离检查的提交为 [`f03b0d0`](https://github.com/sck03/ocserv-openwrt/commit/f03b0d0)。测试设备为 Phicomm N1，OPL/Flippy OpenWrt 25.12-SNAPSHOT、aarch64_generic、Linux 6.12.66；使用局域网 SSH 和已登录的 LuCI HTTP 接口。

实机确认了两个代码问题：卸载恢复以裸命令 `fw4` 调用 `nixio.exec`，返回 127；改成完整路径后检查通过。启动渲染调用原生 UCI 不存在的 `get_first`，使安装后的 ocserv 没有运行实例。修复分别使用确定的可执行路径和原生 `foreach`；安装完成前实际运行配置生成/校验，失败明确中止。启动异常只记录错误码和代码位置，不记录异常正文或凭据。对应回归替身不再额外提供 LuCI 方法或隐式搜索 PATH。

| 验证 | 结果与证据 |
| --- | --- |
| GitHub 自动回归 | [`f03b0d0` 三个任务通过](https://github.com/sck03/ocserv-openwrt/actions/runs/44247889390)：portable、Linux、Apple storage |
| 首轮六架构服务端 | [`14d60ca` 全部通过](https://github.com/sck03/ocserv-openwrt/actions/runs/44245729036)，未发布 Release |
| 最终套装 | [`f03b0d0` 六架构全部通过](https://github.com/sck03/ocserv-openwrt/actions/runs/44248083766)，打包文档已增加公共配置契约和实机测试说明 |
| Linux 与浏览器回归 | 安装恢复 52、卸载恢复 19、服务逻辑 128、隔离事务 107、证书 14；三款代理页面各 22，表格 20、轮询 32 |
| N1 原生运行库 | 4 组通过：实际 UCI 渲染/ocserv 校验、execv 退出码、进程截止时间、原子文件/权限/目录同步 |
| N1 管理接口 | 正式安装包上 15 组通过，涵盖账号增删改、启停与开机设置、端口/UDP/DNS/分流、失败候选保留现场、五平台配置导出、CSRF 和修订冲突 |
| N1 真实 VPN | 独立网络命名空间中的 OpenConnect 9.12 通过 TLS、DTLS、网关 ICMP、DNS、公共 HTTPS、账号停用撤销和按连接断开 |
| N1 Nikki | 现有配置的普通 VPN 接入和隔离中的真实流量通过；普通 LAN 代理端口/DNS被拦截，管理访问保留；关闭恢复和不确认后的实际超时恢复均通过 |
| Nikki 停止故障 | 停止代理后拒绝开启隔离，VPN 配置及运行状态保持；重启原配置后入口恢复 |

正式 APK 完成一次完整卸载、重复卸载和全新安装；恢复记录、旧账号和证书被清理，重复卸载返回成功。配置、证书和原始故障现场备份保留在设备的 `/root/lansyra-before-*`。实机原先无法直连公共 DNS `1.1.1.1`，路由器自身也失败；改用其已有且可达的 LAN DNS 后，真实 VPN DNS/HTTPS 检查通过。这是现场上游条件，不作为程序缺陷或代理成功的替代证据。

正式包连续 20 轮 TLS 连接/断开完成，主进程在开始及每 5 轮采样时均为 **13 个文件描述符、3700 KiB RSS**。连续 20 次状态请求中位数 **164.1 ms**、最大 **167.4 ms**。这是短期功能及资源回收检查，不是长期泄漏、耗电或吞吐测试，也不用于宣称性能提升百分比。

已安装的 41 个运行文件与仓库源文件逐个 SHA-256 一致，包括启动脚本、公共 Lua 模块、控制器、页面资源和卸载入口。

实机测试入口及清理约束见[路由器验收](ROUTER-TESTING.md)。测试后 Nikki 配置、Nikki 模板、DHCP 和网络配置与测试前备份逐字节一致；测试账号、客户端、网络命名空间和防火墙规则均移除。精简日志、报告、CI 摘要和文件核验记录保存在 `artifacts/verification/2026-11-18-n1-acceptance/`。

最终六架构套装位于 `dist/2026-11-18-n1-acceptance/`，本地 `dist/lansyra` 和设备 `/tmp/lansyra` 已同步完整的 N1 套装。13 份服务端 CI 附件及自动回归附件通过 GitHub SHA-256 和 ZIP CRC 核验，六份套装另逐个检查包内清单。最终套装在实机再次全新安装成功，启用服务和开机启动，账号保持为空，隔离开关关闭。

清理脚本删除了约 **261 MiB** 的临时测试、重复下载和 Python 缓存。直接删除三个旧安装文件被自动审批以 `blocked by policy` 拒绝，已统一移至 `artifacts/待手动删除-20261118-n1/`，移动前后逐个 SHA-256 一致，可手动删除该目录。16 个既有安装包/配置文件均核对原摘要，其中三项移入上述目录，其余保持原位置；新套装、源码和设备备份保留。

本机浏览器自动化因无法可靠识别当前网址而被工具停止；真实 LuCI 功能通过 HTTP 接口验证，页面交互和截图来自隔离 CI，不能描述为本机实机浏览器操作。手机/Windows 客户端、外网接入、长期运行和断电恢复不在本次实机验证范围；这些边界与已通过的真实隧道、Nikki 及自动恢复检查分别记录。

## 2026-11-18 公共配置契约、平台能力与资源优化

应用提交为 [`d6d060f`](https://github.com/sck03/ocserv-openwrt/commit/d6d060f)。Windows 更新为 0.8.0，macOS / Linux 为 0.2.0，Android / iOS 为 0.3.0，管理页为 0.8.0-r1，ocserv 为 1.6.0-r3。五个平台统一导入有版本号的公共 `.vpn`，Windows / Linux 共用 C++ 编解码，Apple 共用 Swift 编解码；管理接口与配置渲染均使用显式版本契约。不提供旧数据或旧接口迁移；Android 私有配置为 schema 4。字段、大小预算和平台能力见[公共连接配置](CONNECTION-PROFILE.md)。

管理页按目标客户端筛选证书方式，后端再次验证能力；补齐 DNS 分流、租约探测及证书路径设置，页面版本与资源缓存键读取已安装包元数据。Android 不支持的 DNS 分流会明确拒绝；Apple 只接受 AnyConnect + Pin，Linux 使用系统认证助手并支持 CA / 首次确认。指定 CA 的验证失败不能退化成手动放行。

Android 修复私网路由被便利性绕过覆盖、配置删除与当前选择不同步、HOTP 计数器持久化顺序、自动 MTU 和 DTLS 重试间隔；应用流量按可见性每 5 秒采样，历史曲线采用有界原生数组与会话快照，删除 GeoIP、无效延迟采样及不支持的 STOKEN 入口。界面拆分页面职责，补齐中文、导入导出、自定义 DNS 和指纹编辑。Windows 提取系统代理策略并处理绕过列表，按 DPI 重排控件和回收字体；Linux 编辑复用 NetworkManager 配置并保留未展示的 DNS、路由和代理设置。Apple 网络设置处理双栈包含/排除路由、VPN DNS 和 DNS 分流，macOS 保留配置顺序并提供删除确认。

| 验证 | 结果与证据 |
| --- | --- |
| Windows x64 / x86 | [完整构建及原生回归通过](https://github.com/sck03/ocserv-openwrt/actions/runs/44230940827)，覆盖配置、UI、DPAPI、系统代理、DPI、回环认证与资源回收；x64 另执行隔离网络与隧道检查 |
| Android | [三架构完整构建通过](https://github.com/sck03/ocserv-openwrt/actions/runs/44230962524)，包含 Gradle 单元测试、APK 签名与 16 KiB 对齐检查；本地纯 Kotlin/JVM 策略 73 项通过 |
| macOS | [Universal 构建任务通过](https://github.com/sck03/ocserv-openwrt/actions/runs/44230953291)，产物包含未签名应用与系统扩展；该工作流的首次 Linux 包审计失败见下文 |
| iOS | [未签名完整构建通过](https://github.com/sck03/ocserv-openwrt/actions/runs/44230966702)，包含共享地址、网络设置与数据包检查 |
| Linux amd64 / arm64 | [修正审计后的完整构建通过](https://github.com/sck03/ocserv-openwrt/actions/runs/44232679299)，每个架构四组 CTest 通过，Debian 13 / Ubuntu 26.04 四组安装启动验证通过 |
| OpenWrt 服务端 | [25.12.6 六架构完整构建通过](https://github.com/sck03/ocserv-openwrt/actions/runs/44230945819)，包含包审计、安装恢复 51、卸载 18、证书及隔离网络检查 |
| 自动回归 | [通过](https://github.com/sck03/ocserv-openwrt/actions/runs/44232676869)，覆盖源码、服务端、真实浏览器、Linux 与 Apple 存储 |

首次 Linux 构建与四组 CTest 已通过，包审计因白名单遗漏新安装的 `CONNECTION-PROFILE.md` 而失败。[`dfba9dc`](https://github.com/sck03/ocserv-openwrt/commit/dfba9dc) 仅补齐该测试白名单；随后双架构构建、包审计及四组安装验证全部通过，运行代码与 `d6d060f` 相同。本节之后的收尾提交仅更新验证文档。

本地服务端逻辑 128、隔离事务 107、控制器/API 13 项通过，进程、会话、代理、维护及构建打包检查通过。浏览器共 118 项通过：OpenClash / Nikki / Momo 各 22，列表 20，轮询生命周期 32，无浏览器脚本错误。测试入口为每组建立独立后端，修复模拟状态和请求观察的竞态，保存桌面与窄屏截图。Windows 本地与 CI 确认配置 94、代理 7 项及连续 20 次 DPI 切换；CI 资源夹具处理 600,000 个事件、1,000 轮清空，x64 句柄保持 118、x86 保持 135。

客户端及六架构服务端套装保存在 `dist/2026-11-18-refactor/`，精简报告、截图、CI 任务状态和摘要凭据保存在 `artifacts/verification/2026-11-18-runtime-contracts/`。31 份 CI 附件均通过 GitHub SHA-256 与 ZIP CRC 核验，运行包另核对包内摘要及嵌套 ZIP CRC；清理后再次验证全部 106 个保留的 CI 文件。

清理生成目录、测试输出、重复附件及一次性工具，共删除 294 个文件、236,209,919 字节（约 225.3 MiB）。42 个既有发行包及其资料在清理前后逐个 SHA-256 一致；锁定依赖源码、开发工具、许可证与精简证据保留。

临时 Kotlin 编译缓存的直接删除被自动审批策略拒绝（`blocked by policy`），已按用户要求统一移动到 `artifacts/待手动删除-20261118-runtime-contracts/kotlin-tests/`：15 个文件、69,241,897 字节（约 66.0 MiB），移动前后逐个 SHA-256 一致，可手动删除整个 `待手动删除-20261118-runtime-contracts` 目录。

本轮没有连接真实路由器或手机，也未测量真实设备吞吐、耗电或长期 VPN 稳定性；上述策略和资源回收检查不能替代实机验收。macOS / iOS 产物未签名，Android 为 debug APK。仅推送源码并生成 Actions 测试产物，没有发布 Release 或部署生产设备。

## 2026-11-18 卸载恢复、证书文件与客户端采样

应用提交为 [`18af54b`](https://github.com/sck03/ocserv-openwrt/commit/18af54b)。管理页更新为 0.7.1-r1、Android 0.2.7、macOS 0.1.6，ocserv 为 1.6.0-r2。卸载复用项目的有时限进程执行器，消除对系统 `timeout` 的依赖；独立备份带齐执行模块，APK 删除期间保留 Lua/nixio，网络事务及文件清理完成后才释放临时依赖。安装、管理和卸载共用防火墙规则定义。

Android 忘记证书显式绑定编辑对象 ID 和服务器来源；选择器内容有界导入私有文件，保存、删除与活动连接共享文件归属。持久化失败保留表单，空白名单或全部失效时拒绝建立隧道。移除未生效的高级选项，DPD 覆盖关闭时使用网关默认值。应用流量采样随页面可见性、前台状态与手动暂停启停，复用应用查询的 UID，缓存到期重新加载，查询和排序在后台完成。Android 配置使用 schema 3，不增加旧数据迁移层。macOS 相同密码复用钥匙串引用，相同配置跳过文件写入，保留原子提交和失败回滚。

| 验证 | 结果与证据 |
| --- | --- |
| 自动回归 | [通过](https://github.com/sck03/ocserv-openwrt/actions/runs/44182685047)：源码、服务端、Linux 安装/卸载、真实浏览器、Linux 三组 CTest 和 Apple 存储 |
| Android | [三架构完整构建通过](https://github.com/sck03/ocserv-openwrt/actions/runs/44182778932)：Gradle 单元测试、APK 签名与 16 KiB 对齐检查；本地重新核对 APK 架构及摘要 |
| macOS | [Universal 完整构建通过](https://github.com/sck03/ocserv-openwrt/actions/runs/44182788156)：未签名应用与系统扩展；本地核对两个可执行文件均含 Intel 和 Apple Silicon |
| 服务端 | [OpenWrt 25.12.6 六架构完整构建通过](https://github.com/sck03/ocserv-openwrt/actions/runs/44182770328)：安装恢复 51、卸载 18、证书 14 和隔离网络检查通过；APK 审计、套装及源码内辅助文件核验通过 |

本地 406 项逻辑、构建、打包和清理脚本检查通过，另有 64 个 Android JVM 用例、6 个 Shell 脚本和 10 个 JavaScript 文件的语法检查通过。Linux 卸载用例实际执行 shell 和文件操作，模拟 APK/UCI/服务，覆盖缺少 `timeout`、软件包删除及运行库释放后的备份重试、停止失败、状态查询超时、维护锁和管理员后续修改。服务端 CI 还对 OpenClash、Nikki、Momo 各执行 21 项页面检查，以及列表 20、轮询 32 项检查。Apple 存储检查确认连续 100 次相同保存只发生首次文件和钥匙串写入；改名仅写配置，密码/来源变化和提交失败继续验证凭据事务。

本地六架构服务端套装及 Android、macOS 测试包保存在 `dist/2026-11-18-maintenance/`，精简证据保存在 `artifacts/verification/2026-11-18-maintenance/`。16 份 GitHub 附件均核对服务端 SHA-256 和 ZIP CRC，另核验包内摘要及客户端架构。每份服务端套装中的安装、卸载和六个 Lua 辅助文件与应用提交逐字节一致，源码归档也包含新增的 `run.lua`、`network.lua`。

清理脚本删除测试输出、重复下载的 CI 附件及一次性工具，共 265 个文件、153,777,253 字节（约 146.7 MiB）；84 个既有安装包和私有配置清理前后逐个 SHA-256 一致。当前锁定的依赖源码、本轮构建产物与精简证据保留。

临时 JVM 编译缓存的删除被自动审批策略拒绝（`blocked by policy`），已按用户要求完整移到 `artifacts/待手动删除-20261118/kotlin-tests-20261118/`：16 个文件、69,812,145 字节（约 66.6 MiB），移动前后逐个 SHA-256 一致，可手动删除整个 `待手动删除-20261118` 目录。

本轮没有连接真实路由器或手机，不将采样启停和重复写入回归当作实测耗电、内存或吞吐收益。macOS 包未经正式签名；真实设备断电恢复、长时间重连和签名扩展仍需实机验收。Windows、iOS 运行源码本轮没有变化，其完整构建证据沿用上一节记录。本轮构建使用 `publish_release=false`，产物未发布到 Releases。

## 2026-11-17 模块解耦、凭据事务与资源优化

本轮应用提交为 [`f11ecfc`](https://github.com/sck03/ocserv-openwrt/commit/f11ecfc)。Windows 将配置和偏好分成独立存储，认证交互移至 `session_auth`，路由策略以区间归并识别完整 IPv4 覆盖，并正确处理 OpenConnect 的双栈路由列表、无效输入和数量预算。Android 业务源码迁入 `mobile/android/owned/`，移除大段字符串补丁脚本；列表不再解密全部凭据，连接只解密所选配置，重排在事务内按 ID 更新最新记录。Android 同时检查固定指纹证书的有效期，严格读取连接设置，移除无效周期探测，只在图表有订阅时生成历史快照。Linux 偏好及登录启动写入移至后台串行模块；macOS 使用不可变版本钥匙串项与原子文件引用，避免保存中断破坏旧凭据。管理页拆分账号、设置、隔离和导出模块，以显式依赖注入连接界面与状态。

按未部署项目处理：Windows 配置使用 schema 3、独立偏好 schema 1，Android 与 macOS 配置使用 schema 2；不提供旧数据迁移层。iOS 最低版本为 16，删除旧平台回退。模块职责和新存储约束见[架构](ARCHITECTURE.md)，各平台说明已同步。

| 验证 | 结果与证据 |
| --- | --- |
| Windows x64 / x86 | [完整构建与原生回归通过](https://github.com/sck03/ocserv-openwrt/actions/runs/44029620705)，涵盖实际窗口、DPAPI、回环认证、资源回收；x64 含隔离网络检查 |
| macOS Universal / Linux | [完整构建通过](https://github.com/sck03/ocserv-openwrt/actions/runs/44029748950)；macOS 为未签名包，Linux amd64/arm64 在 Debian 13、Ubuntu 26.04 四组安装启动验证通过 |
| 服务端 | [回归通过](https://github.com/sck03/ocserv-openwrt/actions/runs/44029756115)，使用 `validate_only=true`、`publish_release=false`；含真实浏览器与 Linux 网络隔离测试 |
| 自动回归 | [通过](https://github.com/sck03/ocserv-openwrt/actions/runs/44029580599)，新增 push / PR 检查覆盖源码、策略、服务端、浏览器、Linux CTest 与 Apple 存储 |
| Android | [三架构完整构建通过](https://github.com/sck03/ocserv-openwrt/actions/runs/44027438169)，含 Gradle 测试、APK 签名与 16 KiB 对齐检查 |
| iOS | [未签名构建通过](https://github.com/sck03/ocserv-openwrt/actions/runs/44027453159)，含共享地址、网络设置和数据包检查 |

前四组基于 `f11ecfc`；Android / iOS 基于 `2b02c5d`，两者及共享 Apple 运行代码在后续提交中未变。验证中发现并修复了管理模块尾部残片及渲染参数遗漏、macOS 凭据接口漏改的调用点，以及 Windows 原生界面测试仍依赖旧存储文件的问题；修复后对应完整工作流重新通过。

本地 Windows 存储 94 项、路由覆盖 43 项、Android JVM 策略 42 项通过；新增独占锁定配置文件时仍可保存偏好的检查，以及混合地址族、非法路由、任意等价分区和覆盖缺口测试。服务端逻辑 126、隔离事务 107、进程 20、occtl 18、代理运行 20、配置渲染 4，浏览器页面 21、列表 20、轮询 32 项通过；浏览器无脚本错误。清理脚本 10 项、构建参数与源包检查通过。

Windows 桌面 Chrome 157 对 4096 条模拟连接测得响应 511,353 字节，JSON 解析中位数 1.5 ms、p95 约 1.8 ms，页面仅保留当前页 50 行。该数据用于约束管理页优化范围，不能推算真实 N1 的 CPU、移动端耗电或 VPN 吞吐。本轮未增加服务端分页协议，也未发布 Release 或部署设备。实际路由器、移动端长期连接与耗电，以及签名后的 Apple 扩展仍需实机验收。

精简本地报告、CI 运行与附件摘要、性能数据保存在 `artifacts/verification/2026-11-17-refactor/`。9 份 CI 附件通过 GitHub SHA-256 与 ZIP CRC 核验，保留 45 份汇总报告。Windows 资源夹具处理 600,000 个事件及 1,000 轮清空，x64 句柄数保持 118、x86 保持 135；Linux 两架构分别通过 102 次异步偏好完成、合并、登录启动与失败检查。

清理脚本删除本轮构建和测试生成物共 343 个文件、37,396,904 字节（约 35.7 MiB）；82 个既有发行包、私有配置和备份文件清理前后 SHA-256 一致。锁定依赖、工具和验证证据保留。自动审批拒绝删除重复解压的 CI 夹具后，按用户要求将其统一移至 `artifacts/待手动删除-20261117/refactor-ci-fixtures/`，共 319 个文件、1,788,804 字节（约 1.7 MiB），可手动删除整个 `待手动删除-20261117` 目录。

## 2026-11-17 恢复、存储与模块边界维护

修复普通账号事务重启后无法恢复、启动渲染失败覆盖账号文件、隔离预检临时密码文件残留，以及大在线列表缓存容量不足。启动和管理统一使用 ocserv 包的 Lua 渲染、存储和预检；删除重复 shell 实现。Windows 配置操作后台执行并保持消息循环，Linux 偏好失败反馈与选项回退，macOS 文件/钥匙串由串行 actor 处理，Apple 回调使用局部释放池。管理页拆分 API、文案、DOM 模块；Android 存储和日志业务迁入正式 Kotlin 文件。

本地已通过服务端逻辑 126、隔离事务 107、进程 20、occtl 18、代理运行 20、配置渲染 4、包审计 13、浏览器列表 20 和轮询 32 项；浏览器无脚本错误。故障注入涵盖 `/var` 在重启后消失、预检/运行文件写入失败及 4096 条包含 JSON 转义的在线记录缓存命中。另有控制器、构建、发布、移动构建及清理脚本回归通过。[服务端完整构建](https://github.com/sck03/ocserv-openwrt/actions/runs/43982251225) 六架构全部成功，额外确认 Linux 安装恢复 51、卸载 15、证书 14 及真实 nftables 报文检查；三款代理各 21 项页面流程通过。[更新 Actions / Playwright 1.65.2 后的服务端回归](https://github.com/sck03/ocserv-openwrt/actions/runs/43988396828) 再次通过。

按免费最新稳定版要求更新 OpenSSL 4.1.0、Nettle 4.0、stoken 0.93、LZ4 1.11.1，以及 Android 正式库、构建插件、SDK 与 NDK；版本依据和许可见[上游更新](UPSTREAM-UPDATES.md)。Android Gradle 文件与版本目录直接维护，移除旧内部 variant API。stoken 的 Nettle 4 补丁直接采用新摘要与解码容量接口，新增三组上游已知答案向量。修复验证发现的 Windows 启动重复读取、保存后刷新期间窗口短暂恢复交互、macOS 注销登录项缺少 await，以及 OpenSSL 4 的库构建输出目录问题。

最终应用提交 [`3e61e5f`](https://github.com/sck03/ocserv-openwrt/commit/3e61e5f) 的 [Windows 双架构](https://github.com/sck03/ocserv-openwrt/actions/runs/43988901656)、[Android 三架构](https://github.com/sck03/ocserv-openwrt/actions/runs/43988897672)、[iOS 未签名](https://github.com/sck03/ocserv-openwrt/actions/runs/43988907017) 与 [macOS Universal 未签名 / Linux 双架构](https://github.com/sck03/ocserv-openwrt/actions/runs/43988911360) 构建和配套回归均通过，覆盖更新后的 Actions 与显式锁定的 Coroutines 运行库。Windows x64/x86 包含原生窗口、DPAPI、回环 TLS、令牌向量和资源回收；x64 CI 另执行隔离 Wintun/路由检查。Android 包含 JUnit、16 KiB 对齐及 APK 签名校验；Apple 包含共享地址、网络设置、数据包及存储检查。Linux amd64/arm64 和 Debian 13 / Ubuntu 26.04 四组安装启动验证通过。

经 GitHub SHA-256 与 ZIP CRC 校验的 Windows x64 产物在本机再通过中英文启动退出、令牌 3、连接策略 61、配置 92、界面 51、脚本 7、资源 9、回环认证 35 项，以及后台存储的线程、心跳和异常收尾检查。资源压力用例处理 600,000 个事件和 1,000 轮清空，句柄计数保持 134；这是隔离夹具的回收检查，不是长期 VPN 性能数据。精简报告保存在 `artifacts/verification/2026-11-17-maintenance/`。

最终 CI 的 Windows、Linux 验证报告和 Apple 构建信息已核验归档。清理脚本删除构建输出、解压依赖、测试输出及 Python 缓存，共 4 个目录、27,916 个文件、689,223,163 字节（约 657 MiB）。82 个既有发行包、私有配置及备份文件清理前后 SHA-256 一致；当前锁定的依赖归档、开发工具及验证证据保留。直接删除旧缓存被执行环境策略拒绝后，按用户要求将 4 个旧依赖归档及 271 个多余测试文件统一移至 `artifacts/待手动删除-20261117/`，共 57,948,308 字节（约 55.3 MiB）；逐个核对移动前后 SHA-256 一致，可手动删除整个目录。

这些测试使用实际 Lua/浏览器/本机窗口运行时与隔离平台接口，不代替真实路由器断电、移动端耗电、Apple 签名扩展或长期吞吐验收。没有增加旧数据迁移层，也没有为了精简而删除事务、凭据绑定或协议安全检查。

## 2026-11-16 管理页行复用与编辑状态修复

管理页更新为 0.6.22-r1。修改前复现：在服务设置把端口改为 5555，再次点击当前标签会恢复成 4443；在线当前页单条连接变化会重建整页并丢失操作焦点。现在标签选择有统一入口，重复激活保留原表单、编辑标记和修订号；列表模块按唯一记录 ID 复用当前页行节点，变化行重建操作闭包，离页数据和旧节点及时释放。后端拒绝归一化后重复的在线连接 ID，不发布部分结果。

Chrome 使用 4096 条合成连接与 128 个账号验证：单条可见连接变化从新建 50 行降到 1 行；当前页重排新建 0 行，相邻更新保留同一个操作按钮；连接消失后焦点回到滚动容器，30 次无变化轮询新建 0 行。每个列表仅保留当前页最多 50 个节点及比较数据。此处测量的是浏览器 DOM 创建量，没有测量真实 N1 RSS、CPU、VPN 吞吐或长期运行表现。

标签支持左右方向键、Home/End、单个 Tab 停靠点与具名内容区域，搜索重置结果滚动位置。调整摘要卡片、表格边框、焦点行和窄屏双列表签；桌面及 390px 截图已核对。未增加前端依赖、后台任务或旧格式兼容层，沿用每 3 秒一次的状态轮询。

本地 408 项检查通过：服务端逻辑 122、控制器 11、隔离事务 106、会话边界 18、打包 13、构建参数 13、清理 10；OpenClash/Nikki/Momo 各 21 项浏览器流程、列表 20、轮询生命周期 32。JavaScript 语法与 Git 差异检查通过。Lua、浏览器与 DOM 使用实际运行时，OpenWrt/UCI/命令管道为隔离模拟。本轮未部署真实设备，未构建六架构 APK 或发布 Release。

应用提交 [`dfedac9`](https://github.com/sck03/ocserv-openwrt/commit/dfedac9) 的 [GitHub 服务端回归 43797466353](https://github.com/sck03/ocserv-openwrt/actions/runs/43797466353) 全部通过，额外确认 Linux 安装恢复与锁竞争 51、卸载 15、证书 14、密码文件 9 项及真实 nftables 报文检查；三款代理页面、列表和轮询检查也在 CI 通过。工作流使用 `validate_only=true`、`publish_release=false`。验证附件经过 GitHub SHA-256 与 ZIP CRC 核验，保留 14 份精简 CI 报告，以及本地摘要、前后对照测量和截图于 `artifacts/verification/2026-11-16-row-reuse/`。

清理预览确认后删除测试输出和两处 Python 缓存，共 3 个目录、2,975,272 字节（约 2.84 MiB），包含本轮一次性测量及 CI 工具。发行包、备份、私有配置、锁定依赖与验证证据保留。

## 2026-11-16 服务端卸载与维护入口

管理页更新为 0.6.21-r1，新增独立的 `maintenance.js`，提供中英文卸载步骤和命令复制。HTTP 或剪贴板权限不可用时选中命令供手动复制；桌面和 390px 窄屏截图已核对。账号在线汇总只在账号列表可见时计算，切换标签释放汇总对象，无新增请求或常驻定时器。本轮没有测量真实设备 RSS 或 VPN 吞吐。

安装后的 `lansyra-uninstall` 与套装 `uninstall.sh` 使用同一份源码；公共 `with-lock.lua` 移入安装包，移除原工具目录中的重复位置。卸载先恢复已安装版本的事务，再持有维护锁进行备份、停服、规则清理和 APK 删除；独立执行副本及备份中的重试入口可跨软件包删除继续工作。网络失败恢复前先核对全部文件，后续修改保留现场；未完成卸载阻止新安装。仅清理受管防火墙、Nikki/Momo ACL 和精确模板标记，保留订阅与其他管理员设置。更新安装文档中“已开启隔离可直接升级”的过期说明，不增加旧数据迁移。

应用提交 [`efb0574`](https://github.com/sck03/ocserv-openwrt/commit/efb0574) 的 [GitHub 服务端回归 43792316817](https://github.com/sck03/ocserv-openwrt/actions/runs/43792316817) 全部通过：卸载 15 组、安装恢复与锁竞争 51 项，原有服务端逻辑、隔离事务、进程/会话、证书及真实 nftables 报文检查通过；OpenClash、Nikki、Momo 各 21 项页面流程，轮询生命周期 31 项和列表 16 项通过。卸载使用实际 shell 与 Linux 文件系统，APK、UCI、服务和锁启动器为隔离模拟；原有安装测试另行执行真实 Lua 租约。没有操作真实 N1。

本地包审计 13 项与构建参数 13 项通过，检查新增卸载运行文件、公共锁工具和前端资源缺失或过期时拒绝打包。CI 使用 `validate_only=true`、`publish_release=false`，本轮未重建六架构 APK、发布 Release 或部署设备。验证附件核对 GitHub SHA-256 与 ZIP CRC，保留 11 份精简报告及截图于 `artifacts/verification/2026-11-16-uninstall/`。

清理脚本 10 项通过；预览后删除测试输出和两处 Python 缓存，共 3 个目录、约 1.7 MiB。发行包、备份、私有配置、锁定依赖和精简验证证据保留。

## 2026-11-11 管理页列表渲染与键盘操作

管理页更新为 0.6.20-r1。列表搜索、分页和显示计数集中到独立 `table.js`，先取当前页再创建最多 50 行，账号与在线列表共用实现。页面持有搜索/页码和权限，模块无请求或定时器。刷新、保存和切换标签保留列表视图；其他页连接变化不重建当前页。修正弹窗可见控件的键盘循环与关闭后返回焦点，窄屏表格局部滚动、固定表头和紧凑摘要。新增资源进入预览、CI 和打包摘要核验；过期或缺失资源拒绝打包。

Chrome 加载 4096 条合成在线记录，对照修改前 `377020f`：在线 DOM 行数从 4096 降至 50；修改末尾一条连接，原实现创建 4097 个新行节点并丢失首行按钮焦点，新实现创建 0 个且保留原行及焦点。此项是浏览器 DOM 行分配和行为测量，不是浏览器堆内存、真实 N1 RSS 或 VPN 吞吐测试。精简证据位于 `artifacts/verification/2026-11-11-table-rendering/`。

账号表新增独立的在线状态标记和多连接数量，汇总名称严格区分大小写；成功空列表显示离线，occtl 或 HTTP 查询失败显示未知并清除旧连接操作。状态只修改可见标记，账号按钮保持原节点及焦点。修复接续开发时遗留的旧列表变量引用，以及空列表更改搜索条件后提示未更新的问题。

本轮通过 16 项浏览器列表回归（含 4096 条连接、128 个账号、在线计数、账号状态独立显示、断网恢复、精确名称匹配、搜索分页、权限和键盘操作），Chrome 无页面脚本异常；OpenClash、Nikki、Momo 三组管理页预览及轮询生命周期回归通过。打包 12 项、控制器 11 项、服务端 122 项、隔离事务 106 项和构建配置 13 项检查通过，JavaScript 语法及 Git 差异格式检查通过。桌面与 390px 窄屏截图已人工核对。本轮未重新构建六架构 APK，也未执行真实 N1 部署或 VPN 吞吐测试。

验证摘要与截图归档后执行清理脚本，移除测试输出和两处 Python 字节码缓存，共约 2.98 MiB；发行包、工具、私有配置及验证证据保留。

## 2026-11-10 命令完成边界与在线文本修复

管理页更新为 0.6.19-r1。修改前用实际 Lua 5.1 执行器复现：主进程已退出、后代仍持有输出管道时，EAGAIN 被当成读取结束，迟到输出丢失，静默及迟到洪流都错误返回成功。现在分别跟踪主进程回收与管道 EOF，两者完成后才返回退出状态；后代输出继续使用原时限和字节预算，失败只终止剩余进程组，不再等待已回收的 PID。复用原执行器，没有新增后台任务或兼容层。

在线字段原来的字节截断可切断 UTF-8 字符，新增用例在原实现上触发 JSON 桥的 UnicodeDecodeError；空 IPv4 也复现遮住有效 IPv6。显示裁剪现在只检查截断边界，保留完整字符和原 64/128 字节预算，短字段直接返回；IPv4 归一化为空时显示 IPv6。分帧、JSON 解码与显示裁剪继续各自独立。

新增 7 项回归，覆盖迟到输出、后代静默与输出超限、失败退出码保留、跨退出状态的流式尾部，以及六个显示字段的 2/3/4 字节 UTF-8 边界和 IPv6 选择。本地服务端逻辑 122、隔离事务 106、会话流式边界 17、命令执行 20、控制器 11、代理运行 20、代理生命周期 6、服务端打包 11、配置生成 4、构建参数 13、发行元数据 6、发布脚本 13、清理脚本 10 项全部通过，共 359 项。配置及发布检查使用 MSYS2 shell，没有跳过；49 份 Python、5 份工作流 YAML、管理页 JavaScript 语法及 Git 差异检查通过。精简本地证据位于 `artifacts/verification/2026-11-10-process-completion/`。

本地使用实际 Lua 5.1 与模拟 nixio/OpenWrt 边界；尚未测量真实 N1 的内存、吞吐或长期运行表现。本轮未修改客户端运行代码，源码推送不会更新设备或现有安装包。

应用提交 [`ef255fa`](https://github.com/sck03/ocserv-openwrt/commit/ef255fa) 的 [GitHub 验证 42817441525](https://github.com/sck03/ocserv-openwrt/actions/runs/42817441525) 已通过，额外确认 Linux 安装恢复与锁竞争 50、证书 14、密码文件 9、真实 nftables 报文 22 项。OpenClash、Nikki、Momo 各通过 19 项浏览器流程，31 项请求生命周期回归通过；新的进程及会话边界检查也在 CI 通过。附件经过 GitHub SHA-256 与 ZIP CRC 核验，仅保留 12 份 JSON/日志。此次使用 `validate_only=true`、`publish_release=false`，未执行六架构 APK 编译或发布 Release。

清理 11 个测试输出、Python 缓存、一次性验证工具及重复报告，共 70,974 字节；保留精简证据。85 个既有发行包、备份和私有配置文件清理前后 SHA-256 一致。仍被构建或运行使用的模块、锁定源码归档和许可证保留。

## 2026-11-10 Linux 认证助手异步收尾

Linux 更新为 0.1.5。原认证成功路径在主循环同步写入 `QUIT`，没有等待助手实际退出；管道写满可阻塞界面，忽略退出命令的助手可继续占用资源。收尾现由独立 `helper_process` 模块管理：异步写入及关闭管道，等待子进程退出，1 秒后终止未退出助手。所有异步操作完成后才交还请求归属，收尾期间取消连接仍拒绝返回凭据。交互认证本身不受此超时限制，没有新增常驻轮询或旧版本兼容层。

原有 IPC 回归新增管道写满、忽略退出命令、返回结果后立即退出、收尾期间取消等情形；成功连接复用增加到 25 次。检查主循环定时回调持续运行、请求只完成一次及助手 PID 已回收。桌面工作流增加 `platform` 选择，Linux 维护可单独执行双架构构建和四组发行版安装检查。

本地移动构建/打包 22、构建参数 13、Windows 构建/打包 13、Windows 网络脚本 25 项通过，共 73 项；工作流 YAML 与 Git 差异检查通过。应用提交 [`e1edb4f`](https://github.com/sck03/ocserv-openwrt/commit/e1edb4f) 的 [GitHub 验证 42774882749](https://github.com/sck03/ocserv-openwrt/actions/runs/42774882749) 六个 Linux 任务全部通过：amd64/arm64 原生编译、认证 IPC 与协议回归、包审计，以及 Debian 13 / Ubuntu 26.04 四组干净容器的安装与启动。每个架构的认证回归约 2.22 秒，包含两次 1 秒收尾超时；主循环心跳和 PID 回收断言通过。该时间是测试夹具总耗时，不是实际 VPN 连接速度。

七份源码/验证附件的 GitHub SHA-256 与 ZIP CRC 核对通过，源码包中的新模块、认证实现、测试和工作流与应用提交一致。仅保留精简 JSON 与测试日志，位于 `artifacts/verification/2026-11-10-linux-helper/`。本轮使用 `platform=linux`，macOS 按选择跳过；未连接真实 VPN、发布 Release 或测量真实设备吞吐、内存及长期重连表现。

清理 15 个生成文件，包括一次性 CI 工具、完整下载日志及 Python 缓存，共 736,614 字节。85 个既有发行包、备份与私有配置文件清理前后 SHA-256 一致，源码和许可资料保留。

## 2026-11-10 会话流式查询与输出容量修复

管理页更新为 0.6.18-r1。对照已校验 SHA-256 的 ocserv 1.6.0 源码，JSON 在线查询会为每个用户重复输出路由等详细字段。修改前使用实际 Lua 5.1 的 `process` 和 `occtl` 模块复现：96 个用户、每人 128 条路由的 204,837 字节响应超过通用命令的 128 KiB 上限，在线列表失败；512 条缓存会话也无法确认目标账号已不存在。

现在命令执行器支持有总量和时限约束的流式消费者，普通命令继续使用 128 KiB 捕获上限。独立 `json_array` 模块逐条分帧，jsonc 解码单条对象，`occtl` 只保留显示字段或执行账号匹配。在线最多 4096 条、缓存会话最多 65536 条，每条 64 KiB、嵌套 32 层，总响应 64 MiB，分别限时 4 秒和 5 秒。发现仍有目标会话立即结束核实；不完整数组、无效字段、消费者异常或命令失败均不能发布部分成功结果，失败仍回收进程。没有新增旧格式兼容路径。

新增 14 项回归覆盖大响应、单字节分块、UTF-8/转义/嵌套、空数组、异常尾部与 null、记录/条目/深度/输出预算、非零退出、超时、消费者拒绝/抛错和连续查询回收。204,837 字节用例每次最多向解码器传入 2,132 字节，完整得到 96 行；100 次连续查询核对管道全部关闭、子进程回收，完整 GC 后 Lua 存活堆增量低于 32 KiB。这是模拟 nixio 管道与 Python JSON 桥的行为回归，不代表真实 N1 RSS、CPU 或 VPN 吞吐测量。

本地服务端逻辑 122、隔离事务 106、会话流式边界 14、命令执行 16、控制器 11、代理运行 20、代理生命周期 6、服务端打包 11、配置生成 4、构建参数 13、发行元数据 6、发布脚本 13、清理脚本 10 项通过，共 352 项。配置与发布检查使用 MSYS2 shell，没有跳过；49 份 Python 语法、管理页 JavaScript 语法与 Git 差异检查通过。打包按源码清单自动审计全部 Lua 模块，新分帧模块的源码包含与过期实包拒绝回归通过。精简证据位于 `artifacts/verification/2026-11-10-session-streaming/`。

应用提交 [`4d36a80`](https://github.com/sck03/ocserv-openwrt/commit/4d36a80) 的 [GitHub 验证 42747537879](https://github.com/sck03/ocserv-openwrt/actions/runs/42747537879) 全部通过，额外确认 Linux 安装恢复与锁竞争 50、证书 14、密码文件 9、真实 nftables 报文 22 项。OpenClash、Nikki、Momo 各通过 19 项浏览器流程，31 项请求生命周期回归通过；新的 14 项会话流式边界也在 CI 通过。附件核对 GitHub SHA-256 与 ZIP CRC，仅保留 15 份 JSON/日志。本次使用 `validate_only=true`、`publish_release=false`，未编译六架构 APK 或发布 Release，未连接真实 N1、手机或修改客户端运行代码。

清理 23 个测试输出、参考源码、Python 缓存和一次性 CI 工具，共 186,369 字节；保留精简验证证据。83 个既有发行包及私有配置文件清理前后 SHA-256 一致，源码、备份和许可证保留。

## 2026-11-10 原生依赖修复与统一构建来源

Windows 更新为 0.7.5，macOS 0.1.5，Android / iOS 0.2.5；Linux 0.1.4、管理页 0.6.17-r1 和 ocserv 1.6.0-r1 保持原版本。本轮纳入 libxml2 2.15.4、Windows zlib 1.4、移动/Apple OpenSSL 3.5.9 LTS。实际下载的三份归档均与官方发布摘要匹配，版本选择、修复范围和 OpenSSL 4.1.0 的评估见[上游更新](UPSTREAM-UPDATES.md)。

Android 与 Apple 的编译参数原来独立写死版本，可能与已校验下载清单脱节；现在共用 `source-directory.py` 从清单解析版本、目录并核对归档名，对应源码包同步包含解析入口。新增回归检查清单更新后的实际 CLI 输出、拒绝不一致/越界来源，以及 Windows 与移动端共享归档的 SHA-256 一致性；打包回归核对解析工具随源码分发。

本地移动构建/打包 22、Windows 构建/打包 13、构建参数 13、发行元数据 6、发布脚本 13、Windows 网络脚本 25、服务端打包 10、清理脚本 10 项通过，共 112 项。发布脚本使用 MSYS2 Bash，没有跳过。Python 编译、shell 语法及 Git 差异检查通过；实际运行 Android 源码准备和适配成功。精简证据位于 `artifacts/verification/2026-11-10-dependencies/`。尚未在真实设备测量内存、吞吐、电量或长期重连，本轮不将上游修复数量当作性能收益。

首次 Windows CI 编译及 x86 原生回归成功，x64 在清理测试中因两项环境假设失败，未执行后续应用测试。部分 Windows/文件系统允许持有共享删除句柄时立即移除目录名，测试现仅在路径仍可见时要求等待删除提示；仍检查其他目标继续清理、句柄释放后目录消失及私有文件保护。修正后本地 10 项完整回归通过；首次本地运行另有一项 30 秒超时，单独重跑及修正后的完整运行均通过。

提交 [`e01121f`](https://github.com/sck03/ocserv-openwrt/commit/e01121f) 的 [Android 三架构构建](https://github.com/sck03/ocserv-openwrt/actions/runs/42727961872)、[iOS 未签名构建](https://github.com/sck03/ocserv-openwrt/actions/runs/42727967426)、[macOS Universal 与 Linux 双架构构建](https://github.com/sck03/ocserv-openwrt/actions/runs/42727971872) 均成功，包含 Android 单元测试/16 KiB ELF 对齐与签名检查、Apple 地址/网络设置/数据包检查、Linux 认证与桌面回归及 Debian 13 / Ubuntu 26.04 四组安装启动检查。Android 对应源码包、iOS/macOS 构建附件通过 GitHub SHA-256 与 ZIP CRC 校验；源码包中的解析工具、构建脚本及清单与本地源码一致（换行归一化后），Apple BUILDINFO 确认新依赖版本。Apple 产物未签名，不代表真机系统扩展已授权。

清理测试修正提交 [`424d9b7`](https://github.com/sck03/ocserv-openwrt/commit/424d9b7) 的 [Windows 双架构构建与原生回归](https://github.com/sck03/ocserv-openwrt/actions/runs/42730186000) 全部通过，包括清理边界、UI、配置、资源和回环认证检查。Windows 使用 `publish_release=false`，本轮仅推送源码并生成 Actions 验证产物，没有发布 Release 或修改真实设备。

清理脚本移除 181 个本地生成文件及 Python 缓存，共 61,595,128 字节（约 58.7 MiB），随后移除本轮一次性 CI 工具与其字节码缓存；85 个既有发行包、私有配置及备份文件清理前后 SHA-256 一致。保留锁定源码归档、许可证和精简验证证据。

## 2026-11-09 大连接表检测与代理扫描资源优化

管理页更新为 0.6.17-r1。修改前使用实际 `storage.read` 与 Lua 5.1 复现：内核连接表超过 256 KiB 时，OpenClash、Nikki、Momo 均把已监听的 DNS 端口判为未就绪。原实现整份读取连接表，错误地套用了配置文件大小上限。现在由共享的 `storage.scan_lines` 管理分块读取与句柄关闭，代理模块只负责目标端口及协议判断。每块及每行最多 4 KiB，每张表最多扫描 4 MiB；先收集规则目标，找到全部目标后提前结束，没有目标不读连接表。读取失败或预算耗尽时，已观测端口保留为真，未确认端口保持未知。

新增 7 项回归覆盖三款代理的大表监听、IPv6 与短读跨行、无换行末行、完整字节/行预算、读取及回调错误、部分观测、提前结束和 100 次连续检测的句柄回收。代理测试直接加载真实存储模块，文件、命令和 OpenWrt 状态仍由夹具模拟。服务端逻辑 122、隔离及代理事务 106、控制器 11、服务端打包 10、代理生命周期 6、代理运行边界 20、配置生成 4、命令执行 16、构建参数 13、发行元数据 6、发布脚本 13、清理脚本 10 项全部通过，共 337 项；配置与发布测试使用 MSYS2 shell，没有跳过。Python 编译、JavaScript 语法与 Git 差异检查通过。

对照提交 `985e75b`，实际 Lua 5.1 读取本地合成连接表，nft/procd 仍为模拟。两张各含 2,000 条背景连接的表重复测量 5 次：目标位于表头时，读取量从 324,176 字节降至 8,192 字节，暂停 GC 的单次堆增长由约 1116 KiB 降至 22 KiB，耗时从 31.5–36.8 ms 降至 0.26–0.30 ms；目标在表尾时，读取量基本不变，堆增长由约 966 KiB 降至 376 KiB，耗时分别为 31.8–35.5 ms 与 33.4–38.6 ms。两张各含 5,000 条背景连接的表，原实现误判，新实现确认就绪。此测量不代表真实设备 RSS、VPN 吞吐或长期稳定性。

精简证据位于 `artifacts/verification/2026-11-09-socket-scanning/`。本轮未连接真实 N1、未重新构建客户端，源码推送不更新设备或已有安装包。

应用提交 [`9ff206d`](https://github.com/sck03/ocserv-openwrt/commit/9ff206d) 的 [GitHub 验证 42611248838](https://github.com/sck03/ocserv-openwrt/actions/runs/42611248838) 全部通过，额外确认 Linux 安装恢复与锁竞争 50、证书 14、密码文件 9、真实 nftables 报文 22 项。OpenClash、Nikki、Momo 各通过 19 项页面流程，31 项请求生命周期检查通过。附件通过 GitHub SHA-256 与 ZIP CRC 校验，保留 14 份精简 JSON/日志。本次使用 `validate_only=true`、`publish_release=false`，未构建六架构 APK 或发布 Release。

清理 50 个测试输出、Python 缓存及临时验证脚本，共 575,667 字节；保留精简验证证据。核对的发行包和私有配置共 83 个文件清理前后 SHA-256 一致，备份与许可证保留。

## 2026-11-09 JSON 恢复与会话边界、扫描性能

管理页更新为 0.6.16-r1。修改前回归复现 `[null]` 被误判为空会话列表、普通恢复清单尾部 `null` 被丢弃后继续恢复，以及隔离恢复操作尾部被丢弃后仍显示有效的问题。请求入口、普通/隔离恢复记录和会话响应现在复用解码前扫描；损坏恢复记录在写入和服务操作前失败并保留现场，无法核实账号撤销时回滚配置及密码文件。当前格式不接受 nullable 字段，原值不存在仍用 `false` 表达，没有新增旧格式兼容路径。

新增 6 项回归覆盖实际 JSON 文本中的数组空值、可选字段空值、UCI 列表空值、字符串转义、正常空会话列表和含“null”快照的完整恢复。JSON 测试适配器使用 Python JSON 编解码并模拟 LuCI jsonc 的 null→nil 行为；运行模块使用实际 Lua 5.1，文件、UCI 和进程仍是隔离夹具。服务端逻辑 122、隔离及代理事务 106、控制器 11、服务端打包 10、代理生命周期 6、代理运行边界 13、配置生成 4、命令执行 16、构建参数 13、发行元数据 6、发布脚本 13、清理脚本 10 项全部通过，共 330 项；配置与发布测试使用 MSYS2 shell，没有跳过。Python 编译、JavaScript 语法与 Git 差异检查通过。

共享扫描改用字符串查找跳过正文，减少 Lua 逐字节调用。5,000 份固定随机种子的有效 JSON 与原实现、原始对象的 null 分布一致。约 2 MiB（2,097,106 字节）单字符串快照重复 5 次，原实现 151–223 ms，新实现 34–38 ms。此测量只覆盖合成扫描，未计入解码、文件 I/O，不代表真实设备请求耗时、内存或 VPN 吞吐收益。

精简证据位于 `artifacts/verification/2026-11-09-json-boundaries/`。本轮未连接真实 N1、未重新构建客户端，源码推送不更新设备或已有安装包。

应用提交 [`d583c25`](https://github.com/sck03/ocserv-openwrt/commit/d583c25) 的 [GitHub 验证 42539159466](https://github.com/sck03/ocserv-openwrt/actions/runs/42539159466) 全部通过，额外确认 Linux 安装恢复与锁竞争 50、证书 14、密码文件 9、真实 nftables 报文 22 项。OpenClash、Nikki、Momo 各通过 19 项页面流程，31 项请求生命周期检查通过。附件通过 GitHub SHA-256 与 ZIP CRC 校验，保留 14 份精简 JSON/日志。本次使用 `validate_only=true`、`publish_release=false`，未构建六架构 APK 或发布 Release。

清理 53 个临时检查工具、上游检查副本、测试输出和 Python 缓存文件，共 617,133 字节；保留精简验证证据。发行包、私有配置及备份共 85 个文件清理前后 SHA-256 一致。

## 2026-11-09 配置快照一致性与修订计算内存优化

管理页更新为 0.6.15-r1。修改前回归复现 UCI 已加载旧字段、文件随后被其他提交更新时，页面仍返回旧字段与新修订号的问题；后续保存可能因此漏掉冲突。现在读取 UCI 前后按完整内容核对 ocserv 与防火墙文件，包含最后一次字段读取；有变化返回 `stale_revision`，核验读取失败保留 `read_failed`。失败发生在后续查询、写入或服务操作之前，不新增自动重试、锁或临时文件。刷新可获得最新配置。

修订计算按文件与分隔符依次处理，不再拼接整个配置快照。四段各 256 KiB、暂停 GC 的 Lua 5.1 合成测试重复 5 次，旧实现单次堆增长约 1792–1984 KiB，新实现不足 1 KiB，结果一致；耗时分别约 70–74 ms 与 71–79 ms。这只测量修订计算，不能代表整个请求、真实 N1 内存或 VPN 吞吐。完整配置读取额外核对两个各最多 256 KiB 的文件，普通在线轮询不受此开销影响。

新增 3 项 Lua 回归覆盖两个配置文件在加载后、最后字段读取时发生的 4 种并发变更、两个文件的核验读取错误、二进制分隔符和分段大小边界。服务端逻辑 118、隔离及代理事务 104、控制器 11、服务端打包 10、代理生命周期 6、代理运行边界 13、配置生成 4、命令执行 16、构建参数 13、发行元数据 6、发布脚本 13、清理脚本 10 项全部通过，共 324 项。配置与发布测试使用 MSYS2 shell，没有跳过；Python 编译、JavaScript 语法及 Git 差异检查通过。

本地精简证据位于 `artifacts/verification/2026-11-09-snapshot-consistency/`。使用实际 Lua 5.1 与模拟 OpenWrt 边界；未连接真实设备，也未重新构建客户端。推送源码不更新已有设备或安装包。

最终应用提交 [`3ad2d40`](https://github.com/sck03/ocserv-openwrt/commit/3ad2d40) 的 [GitHub 验证 42520524426](https://github.com/sck03/ocserv-openwrt/actions/runs/42520524426) 全部通过，额外确认 Linux 安装恢复与锁竞争 50、证书 14、密码文件 9 项及真实 nftables 报文回归；OpenClash、Nikki、Momo 各通过 19 项页面流程，31 项请求生命周期检查通过。页面版本直接使用后台字段，删除旧版本回退和安装完成提示中的重复版本常量，并同步 N1 安装文档。附件通过 GitHub SHA-256 与 ZIP CRC 校验，保留 14 份精简 JSON/日志。本次使用 `validate_only=true`、`publish_release=false`，未构建六架构 APK 或发布 Release。

清理 51 个测试输出、临时验证工具及 Python 缓存文件，共 563,424 字节；保留精简验证报告。发行包、私有配置和备份共 85 个文件清理前后 SHA-256 一致。

## 2026-11-08 临时候选文件生命周期与事务精简

管理页更新为 0.6.14-r1。修改前回归复现候选写入失败后遗留 `config-stage/ocserv`。现在 `configuration.with_stage` 统一管理原生 UCI 的创建、加载、执行与清理，覆盖恢复记录创建和事务收尾失败。普通保存与 Nikki/Momo 接入共用此作用域，删除后台重复的阶段管理、提前准备参数及恢复时对临时游标的无效回滚。配置预检写入失败同样移除临时密码文件。持久恢复记录与临时文件保持独立，收尾失败仍可继续恢复。

新增 9 项 Lua 回归覆盖候选写入/加载、恢复记录写入/同步、事务收尾、预检文件写入及两款代理的准备失败；原有游标隔离和预检失败检查也核对清理。模拟连续 100 次失败后无候选文件残留，后续保存成功。服务端逻辑 115、隔离及代理事务 104、控制器 11、服务端打包 10、代理生命周期 6、代理运行边界 13、配置生成 4、命令执行 16、构建参数 13、发行元数据 6、发布脚本 13、清理脚本 10 项全部通过，共 321 项。配置与发布测试使用 MSYS2 shell，没有跳过；Python 编译、JavaScript 语法和 Git 差异检查通过。

精简证据位于 `artifacts/verification/2026-11-08-candidate-lifecycle/`。Lua 测试使用实际 Lua 5.1 与模拟 OpenWrt 边界；未测量真实设备内存或转发吞吐。本次改进缩短失败路径中临时配置和密码哈希文件的存留时间，不改变 VPN 数据面。强制终止进程仍可能留下固定临时路径，后续操作可覆盖，设备重启清空 `/var/run`；持久恢复记录不能按临时文件清理。

应用提交 [`ce5edba`](https://github.com/sck03/ocserv-openwrt/commit/ce5edba) 的 [GitHub 验证 42482575342](https://github.com/sck03/ocserv-openwrt/actions/runs/42482575342) 全部通过，另确认 Linux 安装恢复与锁竞争 50、证书 14、密码文件 9 及真实 nftables 报文 22 项；OpenClash、Nikki、Momo 各通过 19 项页面流程，31 项请求生命周期检查通过，无浏览器脚本错误。附件通过 GitHub SHA-256 和 ZIP CRC 校验，保留 14 份精简 JSON/日志。本次使用 `validate_only=true`、`publish_release=false`，未生成六架构 APK 或发布 Release。

清理 49 个测试输出、临时验证脚本及 Python 缓存文件，共 551,483 字节；保留精简验证报告。发行包、私有配置和备份共 85 个文件清理前后 SHA-256 一致。

## 2026-11-08 网络列表校验与重复路由精简

管理页更新为 0.6.13-r1。修改前回归复现 DNS 稀疏列表未被拒绝的问题；DNS 与分流路由现在复用完整数组校验，拒绝空洞、对象键及超限输入，校验失败不写配置或执行服务命令。请求入口同时在 jsonc 解码前拒绝 `null` 值，防止解码器直接丢弃字段与数组末尾；字符串中的“null”、引号及反斜线转义不受影响。路由按数字地址与前缀合并等价项，保留首次出现顺序与不同前缀；输入预算先于去重，后续非法条目仍拒绝整次提交。DNS 的服务器地址比较键每次校验只计算一次。

新增 7 项 Lua 回归与 3 项控制器检查覆盖异常结构、JSON null 与字符串转义、输入上限、IPv4/IPv6 等价写法、生成配置以及后台事务行为。只增加重复路由的提交返回 `unchanged`，没有持久配置写入或服务重启。本地 Lua 逻辑 108、隔离事务 102、配置生成 4、控制器 11、服务端打包 10、命令执行 16、代理生命周期 6、代理运行边界 13、构建参数 13、发行元数据 6、发布脚本 13、清理脚本 10 项全部通过，共 312 项；配置与发布测试使用 MSYS2 shell，没有跳过。Python 编译、JavaScript 与服务端 Shell 语法、Git 差异检查通过。

精简证据位于 `artifacts/verification/2026-11-08-network-lists/`。本地使用实际 Lua 5.1 与模拟 OpenWrt 边界，未测量真实设备内存、吞吐或长期稳定性。本轮优化减少重复路由配置及无效重启，不更改 VPN 数据面；源码推送不会更新设备或已有安装包。

最终应用提交 [`f79d0c6`](https://github.com/sck03/ocserv-openwrt/commit/f79d0c6) 的 [GitHub 验证 42412810353](https://github.com/sck03/ocserv-openwrt/actions/runs/42412810353) 全部通过，额外确认 Linux 安装/恢复与锁竞争 50、证书 14、密码文件 9 项及真实 nftables 报文回归。OpenClash、Nikki、Momo 各通过 19 项页面流程，31 项请求生命周期检查通过，无浏览器脚本错误。附件经过 GitHub SHA-256 与 ZIP CRC 校验，保留 14 份精简 JSON/日志。本次使用 `validate_only=true`、`publish_release=false`，未构建六架构 APK 或发布 Release。

清理 47 个测试输出及 Python 缓存文件，共 545,032 字节；保留精简验证报告。发行包、私有配置与备份共 85 个文件清理前后 SHA-256 一致。

## 2026-11-08 只读请求取消与生命周期合并

管理页更新为 0.6.12-r1。修改前的浏览器回归复现完整刷新后旧状态查询仍然存活。`readSlot` 现在统一管理完整刷新、状态轮询和只读弹窗的去重、取消及完成归属，移除重复的刷新 Promise 与编辑代次管理。编辑、打开弹窗或提交时主动取消旧读取；完整刷新取消旧轮询，隐藏页面取消正在进行的状态查询。取消后立即释放查询槽，旧成功、错误和收尾均不能覆盖或清空新请求。

Chrome 请求生命周期回归共 31 项通过，新增 5 项包含 50 次刷新/编辑后无活动旧请求、隐藏后取消与恢复、旧错误到达时新查询仍保持去重；原有表单修订保护、50 次弹窗关闭、超时及迟到回复回归均通过。OpenClash、Nikki、Momo 各通过 19 项完整页面流程，无浏览器脚本错误。

本地 Lua 逻辑 101、隔离事务 102、代理运行边界 13、生命周期 6、控制器 8、命令执行 16、服务端打包 10、配置生成 4、构建参数 13、发行元数据 6、发布脚本 13、清理脚本 10 项通过。配置生成与发布脚本使用 MSYS2 shell，没有跳过。Python 编译、JavaScript、服务端 Shell 语法和 Git 差异检查通过。

精简证据位于 `artifacts/verification/2026-11-08-read-lifecycle/`。浏览器使用模拟 OpenWrt 后端；本次验证浏览器请求归属和回收，没有测量 N1 的峰值内存或 VPN 吞吐。取消 fetch 不保证终止路由器已经执行的命令，服务端仍由既有时限和输出预算约束。源码推送不会更新设备或现有 `dist/` 安装包。

应用提交 [`6453a09`](https://github.com/sck03/ocserv-openwrt/commit/6453a09) 的 [GitHub 验证 42407338470](https://github.com/sck03/ocserv-openwrt/actions/runs/42407338470) 全部通过，额外确认 Linux 安装/恢复与锁竞争 50、证书 14、密码文件 9 项，以及真实 nftables 报文回归；31 项请求生命周期检查也在 CI 通过。附件经 GitHub SHA-256 与 ZIP CRC 校验，保留 14 份 JSON/日志到 `ci/`。此次使用 `validate_only=true`、`publish_release=false`，没有生成六架构 APK 或发布 Release。

临时预览进程已退出，清理 107 个生成文件、约 2.47 MiB，包括测试输出、临时验证工具和 Python 缓存；安装包、私有配置与备份共 85 个文件清理前后 SHA-256 一致。保留精简验证证据与源码、许可证。

## 2026-11-08 会话响应校验与未保存表单保护

管理页更新为 0.6.11-r1。修改前回归复现异常在线列表被当作正常空列表，以及后台隔离恢复把已输入的设备数 3 覆盖为旧值 1。新的 `occtl` 模块统一执行有界查询、完整数组校验和显示字段裁剪；非法 ID、缺项与失败命令不再生成部分成功结果。撤销命令失败后的会话核实拒绝不可识别的条目，验证了账号配置和密码文件共同回滚。

对照锁定的 ocserv 1.6.0 源码，连接时间改读 `Last connected at`，VPN 地址显示 IPv4 或仅 IPv6 地址，移除旧字段名回退。页面保留未保存表单和原配置修订号，后台完整刷新与自动确认等待编辑结束，随后合并为一次刷新。新增回归同时验证保存时仍携带旧修订号、冲突不清空输入，防止刷新后的新修订号掩盖旧字段冲突。

本地 Lua 逻辑 101、隔离事务 102、代理运行边界 13、生命周期 6、控制器 8、命令执行 16、服务端打包 10、配置生成 4、构建参数 13、发行元数据 6、发布脚本 13、清理脚本 10 项通过；配置生成和发布脚本使用 MSYS2 shell 执行，没有计入跳过项。Chrome 对 OpenClash、Nikki、Momo 各通过 19 项页面流程，26 项请求生命周期检查通过，无浏览器脚本错误。Python 编译、JavaScript 语法和 Git 差异检查通过；新模块受源码包包含检查与安装包摘要审计约束。

精简证据位于 `artifacts/verification/2026-11-08-session-ui/`。本地使用 Lua 5.1 和模拟 OpenWrt 边界；未连接真实路由器，没有测量峰值内存或 VPN 吞吐。此次修改减少编辑期间的无效完整刷新，不改变数据面。源码推送不会更新现有设备或 `dist/` 中的安装包。

应用提交 [`623da93`](https://github.com/sck03/ocserv-openwrt/commit/623da93) 的 [GitHub 验证 42391754675](https://github.com/sck03/ocserv-openwrt/actions/runs/42391754675) 全部通过，额外确认 Linux 安装/恢复与锁竞争 50、证书 14、密码文件 9、真实 nftables 报文 22 项。附件通过 GitHub SHA-256 与 ZIP CRC 校验，保留 14 份 JSON/日志到 `ci/`。本次使用 `validate_only=true`、`publish_release=false`，没有生成六架构 APK 或发布 Release。

临时预览进程已退出，清理约 2.35 MiB 的测试输出和 Python 缓存，移除本轮临时验证脚本及重复日志；保留精简验证证据。安装包、私有配置及备份共 85 个文件的清理前后 SHA-256 一致。

## 2026-11-07 恢复记录完整性与恢复内存优化

管理页更新为 0.6.10-r1。修改前回归已复现普通恢复清单变成对象时被跳过、隔离事务接受异常清单的问题。普通事务现在拒绝稀疏或带额外键的清单；独立的纯逻辑模块 `guard_state` 统一检查隔离记录的清单、重复目标、UCI 值、固定文件路径及状态字段。缺失字段不再导致状态查询异常或被当作未开始应用；失败时保留记录与配置。新隔离记录为 schema 3，显式保存 `started`，不迁移旧格式；已有测试设备须在原版本关闭隔离并完成恢复后更新。

普通恢复仍先检查全部文件，计划仅保留待恢复的原始内容，减少候选内容的保留时间；重复恢复不增加文件写入。没有测量真实设备峰值内存或 VPN 吞吐，不能据此推断长期性能收益。

安装器移除仅允许 schema 1 已启用记录继续升级的旧例外与测试桩。任何现存隔离恢复记录均在安装包更新和服务操作前阻止安装，必须先在原版本完成关闭与恢复；空文件和目录也保留现场。Linux 安装回归由下述 GitHub 验证单独确认。

本地 Lua 逻辑 95、隔离事务 102、代理运行边界 13、生命周期 6、控制器 8、配置生成 4、命令执行 16、服务端打包 9、构建参数 13、发行元数据 6、发布脚本 13、清理脚本 10 项通过。Chrome 针对 OpenClash、Nikki、Momo 各通过 19 项页面流程，22 项请求生命周期检查通过，无浏览器脚本错误；Python、管理页 JavaScript 和 Git 差异检查通过。新模块进入源码包且受安装包摘要审计约束。

精简证据位于 `artifacts/verification/2026-11-07-recovery-schema/`。本地使用实际 Lua 5.1 和模拟 OpenWrt 边界，浏览器连接模拟后端；本轮未连接真实 N1 或手机，客户端运行代码未修改。源码推送不会更新设备或现有 `dist/` 安装包。

最终应用提交 [`f3f5e36`](https://github.com/sck03/ocserv-openwrt/commit/f3f5e36) 的 [GitHub 验证 42384719201](https://github.com/sck03/ocserv-openwrt/actions/runs/42384719201) 全部通过，额外确认 Linux 安装/恢复与锁竞争 50、证书 14、密码文件 9、真实 nftables 报文 22 项。附件已核对 GitHub SHA-256 与 ZIP CRC，仅保留 14 份 JSON/日志到 `ci/` 子目录。本次 `validate_only=true`、`publish_release=false`，未生成六架构 APK 或发布 Release。

临时预览进程已退出，清理约 1.9 MiB 的测试输出、临时验证工具和 Python 缓存；安装包、私有配置与备份共 85 个文件的清理前后 SHA-256 一致。保留源码、许可证和精简验证证据。

## 2026-11-07 并发查询缓存失效修复

管理页更新为 0.6.9-r1。修改前已复现旧查询在显式失效后完成、把旧在线快照重新写回的问题。缓存模块现在用独立的 32 字节随机代次隔离跨请求写入：查询发布自己的代次，读取快照后核对当前标记；写入前也检查代次以减少无效覆盖。即使失效发生在检查与原子重命名之间，后续读取仍会拒绝旧数据。失效、刷新和失败回退共用同一模块，不依赖页面状态或配置事务锁，不新增旧缓存迁移。

新增 8 项回归覆盖独立模块实例间失效、刷新乱序、失败刷新、发布与读取时交错失效、标记读写错误及文件数量边界。连续 100 次缓存命中未增加 occtl 调用或文件写入；100 轮刷新和失效后仅保留一个固定代次文件，无临时文件累积。并发未命中仍可能分别查询，这些检查不代表真实吞吐或长期内存测量。

本地 Lua 逻辑 93、守护事务 97、代理运行边界 13、生命周期 6、控制器 8、配置生成 4、进程边界 16、服务端打包 8、构建参数 13、发行元数据 6、发布脚本 13、清理脚本 10 项通过。Chrome 对 OpenClash、Nikki、Momo 各通过 19 项完整页面流程，22 项请求生命周期检查通过，无浏览器脚本错误；47 份 Python、7 份 YAML、13 份 Shell、管理页 JavaScript 和 Git 差异检查通过。

本地精简证据位于 `artifacts/verification/2026-11-07-cache-generation/`。Lua 回归使用实际 Lua 5.1 与模拟 OpenWrt 边界；浏览器使用模拟后端。本轮未修改客户端运行代码、未连接真实 N1 或手机，源码推送不会更新现有 `dist/` 安装包或设备。

应用提交 [`c56baef`](https://github.com/sck03/ocserv-openwrt/commit/c56baef) 的 [GitHub 验证 42364933148](https://github.com/sck03/ocserv-openwrt/actions/runs/42364933148) 全部通过，另确认 Linux 安装/恢复与锁竞争 49、证书 14、密码文件 9、真实 nftables 报文 22 项。附件核对 GitHub SHA-256 与 ZIP CRC 后，仅保留 JSON 和小型日志至证据目录的 `ci/` 子目录。本次 `validate_only=true`、`publish_release=false`，未生成六架构 APK 或发布 Release。

临时预览进程均已退出，清理约 1.9 MiB 的测试生成物、临时验证脚本和 Python 缓存；安装包、私有配置与备份共 85 个文件的清理前后 SHA-256 一致。缓存保持固定文件数量，工作区保留仍被引用的模块、源码和许可证。

## 2026-11-07 命令执行器与日志写入边界优化

服务端管理页更新为 0.6.8-r1。命令执行器现在在 fork 前确认管道进入非阻塞模式，区分 EAGAIN、EINTR 与真实 I/O 错误；管道读取、等待、轮询或标准输入输出重定向失败返回非零状态，不再把失败读取当作成功。失败路径共用进程组终止和子进程回收，已经失去归属的 PID 不再按正 PID 发送信号。输出仍限制为 128 KiB，截止时间使用设备 uptime，EOF 后不会忙等，轮询对象在一次调用内复用。

结构化守护日志改用共享的有界存储模块，读取错误会阻止覆盖已有记录，原子替换复用完整缓冲区并同步父目录，替换失败删除临时文件并保留旧日志。日志错误仍不阻止配置恢复。新增 7 项命令执行器错误路径回归和 2 项日志读取/替换失败回归；修改前已复现读取错误误报成功、轮询错误空转及日志读取错误被忽略。

本地进程边界 16、Lua 逻辑 85、守护事务 97、代理运行边界 13、生命周期 6、控制器 8、配置生成 4、服务端打包 8、构建参数 13、发行元数据 6、发布脚本 13、清理脚本 10 项通过。真实 Chrome 对 OpenClash、Nikki、Momo 各通过 19 项页面流程，22 项请求生命周期检查通过，无浏览器脚本错误；47 份 Python、7 份 YAML、13 份 Shell、管理页 JavaScript 与 Git 差异检查通过。

应用提交 [`06d498c`](https://github.com/sck03/ocserv-openwrt/commit/06d498c) 的 [GitHub 验证 42354030530](https://github.com/sck03/ocserv-openwrt/actions/runs/42354030530) 全部通过，额外确认 Linux 安装/恢复与锁竞争 49、证书 14、密码文件 9、真实 nftables 报文 22 项。CI 附件核对 GitHub SHA-256 与 ZIP CRC 后，只保留 JSON 和小型日志到验证目录的 `ci/` 子目录。本次使用 `validate_only=true`、`publish_release=false`，未构建六架构 APK 或发布 Release；现有 `dist/` 安装包不会因源码推送而更新。

本地证据位于 `artifacts/verification/2026-11-07-process-logging/`。进程边界用实际 Lua 5.1 模块与 nixio 返回值模拟器验证；浏览器使用模拟 UCI 后端。客户端运行代码未修改，未重新编译；本轮没有连接真实 N1 或手机，未测量实际转发吞吐和长期资源占用。

停止临时预览后，清理约 2.17 MiB 的测试生成物和 Python 缓存；安装包、私有配置及备份共 85 个文件的清理前后 SHA-256 一致。保留精简验证证据与仍在使用的模块、源码和许可证。

## 2026-11-07 文件读取边界与事务写入优化

管理页更新为 0.6.7-r1。共享存储只将 ENOENT 视为文件不存在，空文件返回空字符串，权限与 I/O 错误抛出 `read_failed`；失败时先关闭读取句柄，避免把错误内容写成备份或误认为恢复记录已消失。隔离事务删除重复读取实现并复用同一模块，空白或不可读状态显示恢复异常、阻止新的隔离操作。查询缓存读取失败仍回退实时查询。原子写入使用 nixio 的零起始缓冲区偏移，部分写入重试复用原字符串，保留大小上限、同步、原子替换和失败清理。

新增故障回归在修复前复现配置打开失败被忽略、不可读隔离状态被误报关闭。最终本地 Lua 逻辑 85、事务 95 项通过，覆盖打开/读取错误、恢复记录保留与重试、空状态、精确大小边界、短写和零进度写入；实际 Lua 5.1 文件 IO 另验证空文件、不存在、精确上限、超限、目录读取错误 5 项。短写回归核对 64 KiB 数据分多次写入后的字节一致性及每次复用完整缓冲区，不将该检查解释为真实 VPN 吞吐提升。

真实 Chrome 针对 OpenClash、Nikki、Momo 各通过 19 项页面流程，22 项请求生命周期检查通过，无浏览器脚本错误。代理运行边界 13、生命周期 6、控制器 8、配置生成 4、进程边界 9、服务端打包 8、构建参数 13、发行元数据 6、发布脚本 13、清理脚本 10 项通过；47 份 Python、5 份工作流 YAML、13 份 Shell、管理页 JavaScript 及 Git 差异检查通过。

应用提交 [`be85c7c`](https://github.com/sck03/ocserv-openwrt/commit/be85c7c) 的 [GitHub 验证 42344766845](https://github.com/sck03/ocserv-openwrt/actions/runs/42344766845) 全部通过，额外确认 Linux 安装/恢复与锁竞争 49、证书 14、密码文件 9、真实 nftables 报文 22 项；上述服务端逻辑、事务和浏览器回归也由 CI 再次通过。本次使用 `validate_only=true`、`publish_release=false`，未生成六架构 APK 或发布 Release。

本地及 CI 的精简证据归档在 `artifacts/verification/2026-11-07-storage/`；CI 附件已验证 GitHub SHA-256 和 ZIP CRC，只保留 JSON 与小型日志。停止临时预览后清理约 1.9 MiB 的测试生成物、Python 缓存及临时验证工具；安装包、私有配置和备份共 85 个文件的清理前后 SHA-256 一致。已合并重复的运行逻辑，其余运行模块和许可证仍有用途，予以保留。

客户端运行代码未修改，本轮未重编译客户端，未连接真实 N1 或手机；未测量实际转发吞吐和长期内存。源码推送不会更新设备或现有 `dist/` 安装包。

## 2026-11-07 提交周期与只读弹窗资源回收

管理页更新为 0.6.6-r1。提交和后续状态刷新共用完整的忙碌周期，同时禁用按钮、输入框、选择框和文本框，避免提交期间输入被成功回复覆盖，以及旧修订尚未更新时再次提交。服务端已确认成功但刷新失败时关闭已提交的表单，明确提示成功与刷新失败，不重新发送修改；服务端拒绝提交则恢复控件并保留输入。新增浏览器回归在修改前已复现提交期间账号输入仍可编辑。

日志和代理诊断合并为统一只读弹窗流程，去除两份重复的加载/异常/去重逻辑；关闭或整页替换时取消尚未完成的浏览器请求，迟到回复不再更新已移除的内容。22 项请求回归通过，包括真实模拟后端保存后刷新失败、提交期间锁定、保存被拒绝后恢复、50 次交替打开/关闭弹窗后无活动读取，以及原有超时、重复刷新、隐藏标签页与旧回复隔离。

真实 Chrome 针对 OpenClash、Nikki、Momo 各通过 19 项完整页面流程，无浏览器脚本错误；流程主要使用中文，最后单独检查英文切换。Lua 逻辑 78、事务 93、代理运行边界 13、生命周期 6、控制器 8、配置生成 4、进程边界 9、服务端打包 8、构建参数 13、发行元数据 6、发布脚本 13、清理脚本 10 项通过；Python、管理页 JavaScript、安装 Shell 语法及 Git 差异检查通过。

应用提交 [`2044ec5`](https://github.com/sck03/ocserv-openwrt/commit/2044ec5) 的 [GitHub 验证 42342434689](https://github.com/sck03/ocserv-openwrt/actions/runs/42342434689) 全部通过：Linux 安装/恢复与锁竞争 49、证书 14、密码文件 9、真实 nftables 报文 22 项；上述逻辑、事务、三款代理页面流程及 22 项请求回归也由 CI 再次确认。附件已核对 GitHub SHA-256 与 ZIP CRC，仅保存 JSON 和小型日志到验证目录的 `ci/` 子目录。使用 `validate_only=true`、`publish_release=false`，没有生成六架构 APK 或发布 Release。

验证摘要与一张中文界面截图归档在 `artifacts/verification/2026-11-07-operation-lifecycle/`。已停止临时预览服务，清理约 2.34 MiB 的 Python 缓存、测试截图及可重新生成的测试结果，保留精简证据、安装包、私有配置、备份和许可证。客户端运行代码未修改，未重编译客户端；本轮未连接 N1 或手机，也未测量真实 VPN 吞吐、耗电或长期内存。源码版本与现有 `dist/` 安装包分别管理，推送不会更新已部署设备。

## 2026-11-07 管理页异步状态与缓存修复

管理页更新为 0.6.5-r1，ocserv 与客户端版本不变。修复后台服务状态变化后顶部启动/停止按钮文字过时、配置操作前发出的轮询迟到覆盖状态，以及刷新返回时覆盖新输入或关闭新弹窗的问题。隐藏标签页也丢弃迟到的轮询回复。摘要与在线列表分别比较内容，连接详情变化不再重建人数摘要，服务状态变化不再重建未变化的在线控件；重复状态不重写服务按钮文字。

运行期查询缓存从查询完成时开始计算有效期，避免慢查询过早失效；绕过旧缓存时先清除旧值，查询或缓存写入失败后不会再次读出先前的成功快照。缓存仍为可丢弃的有界运行期数据，不承担配置事务或持久恢复职责。新回归已在修复前复现慢查询提前过期、刷新覆盖输入和重复重绘。

本地通过 Lua 逻辑 78、事务 93、代理运行边界 13、生命周期 6、控制器 8、配置生成 4、进程边界 9、服务端打包 8 项；真实 Chrome 针对 OpenClash、Nikki、Momo 各通过 19 项页面流程，另通过 14 项请求/轮询检查，无浏览器脚本错误。构建参数 13、客户端构建 13、移动构建 19、发行元数据 6、发布脚本 13 项及 Python、工作流 YAML、安装 Shell、管理页 JS 语法检查通过。未修改客户端运行代码，本轮未重新编译 Windows、Android、Apple 或 Linux 客户端。

应用提交 [`36eb22d`](https://github.com/sck03/ocserv-openwrt/commit/36eb22d) 的 [GitHub 验证 42336799715](https://github.com/sck03/ocserv-openwrt/actions/runs/42336799715) 全部通过：Linux 安装/恢复与锁竞争 49、证书 14、密码文件 9、真实 nftables 报文 22 项；上述逻辑、事务、三款代理页面流程和 14 项轮询回归也再次通过。验证附件已核对 GitHub SHA-256 和 ZIP CRC，只保留 JSON 与小型日志，连同本地摘要归档到 `artifacts/verification/2026-11-07-maintenance/`。

已停止临时预览服务并删除约 2.33 MiB 的 Python 缓存、测试截图及临时验证工具，保留源码、许可证、安装包、私有配置、备份及精简验证证据。没有发现经确认可删除的运行模块；本轮清理针对可重新生成的文件。

本地验证使用模拟 UCI/代理和真实浏览器，GitHub 使用隔离 Linux 网络命名空间；均不包含真实 N1、手机、VPN 登录、转发吞吐或长时间资源测量。未发布 Release 或生成新版六架构 APK，现有 `dist/` 安装包不会因源码推送而更新。

## 2026-10-29 OpenClash 冷启动核实与私有配置优化

此前重复 TLS 提前关闭已通过同配置对照定位到核心初始化时序：N1 的 API 就绪后 1.5 秒、15.1 秒仍失败，不重载、不改变配置，32.6 秒时自动恢复 HTTP 200。失败期间大型规则提供器的更新时间为零或尚未全部完成；设备 Mihomo alpha-gbc76c13 的 `ApplyConfig()` 在加载节点与规则提供器、执行 GC 后才进入 Running，此前只接受内部测速流量。因此核心内部测速成功、端口监听及日志 `Initial configuration complete` 都不足以确认外部转发就绪。关闭嗅探仍可复现冷启动失败，完成规则加载后开启嗅探也通过；证据未证实独立的 OpenClash TLS 实现 BUG。

新版私有配置迁移核心已移除的全局指纹字段到节点提供器的 `override.client-fingerprint`，启用按需健康检查、优先自动选择并使用 info 日志，显式对齐设备端口；保留嗅探、原订阅地址、2 个节点提供器、17 个规则提供器、31 条分流规则及选择组成员集合。原生核心配置校验通过，新文件保存在 `private-configs/openclash/cc-ccs-los-optimized-20261029.yaml`，并上传选定；订阅、凭据与原始备份不进入 Git。配置优化没有消除核心初始化等待，本轮未修改应用就绪判断，也未生成新版 APK。

每阶段等待规则提供器初始化后，实际 N1 核心通过 31 项：HTTP/SOCKS HTTPS 各重复 3 次；VPN 专用隔离关闭、开启、再关闭三阶段 21 项；ocserv 当前下发的两个 DNS 地址各完成解析及对应 HTTPS 请求，共 4 项。国外 HTTPS 返回 200/302，国内 HTTP 返回 404 表示服务器可达；隔离开启时模拟 LAN 的 DNS 与透明 HTTPS 被拦截，关闭后恢复。证据保存在 `artifacts/verification/2026-10-29-openclash-config/` 的 `cold-start-wait.json`、`reload-control.json`、`optimized-final-matrix.json` 和 `advertised-dns-results.json`。该测试使用 veth/网络命名空间模拟 VPN 与 LAN，不包含真实 ocserv 登录、手机/Windows 连接、所有节点逐个验证、非 DNS UDP、IPv6 或长期运行。

测试后只读确认 Nikki 启用且运行，Momo/OpenClash 停用，隔离关闭；新版配置保持选中，原配置和备份保留，本地与设备新版 YAML 摘要一致。临时网络对象、四份诊断 YAML 和本次设备临时目录已移除；最终状态记录在 `device-final-state.json`。

## 2026-10-29 代理归属、DNS 就绪与工作区清理

管理页更新为 0.6.4-r1，ocserv 和客户端版本不变。修复 OpenClash 将 Nikki 的 Mihomo 误认为自己的进程、停止的 Momo 显示 Nikki 共用 TUN，以及仅有进程或接口集合就过早完成接入的问题。启用隔离时三款代理均等待有效 DNS 重定向目标和实际 TCP/UDP 监听，Nikki/Momo 另检查动态 VPN 接口集合；Nikki/Momo 普通接入沿用相同规则和监听检查。就绪判断与按需诊断共用端口解析和监听读取，删除过时的全局 pidof 检测及对应测试桩。

新增 `proxy_registry.lua` 统一维护服务身份和适配能力，复用配置事务、恢复校验和控制器权限检查。PassWall、PassWall 2、HomeProxy、SSR Plus+ 提供运行检测、冲突检查及未适配提示；当前不能自动接入或隔离这些软件，不套用另一款代理的配置。

应用提交 [`25fc4f6`](https://github.com/sck03/ocserv-openwrt/commit/25fc4f6) 的 [GitHub 验证 40776400248](https://github.com/sck03/ocserv-openwrt/actions/runs/40776400248) 全部通过：逻辑 75、事务 93、端口/归属/就绪 13、生命周期 6、控制器 8、进程边界 9、打包 8；Linux 安装与锁竞争 49、证书 14、密码文件 9、真实 nftables 报文 22。三款代理的 Chrome 模拟后端流程各 19 项、请求与轮询边界 8 项通过，无浏览器脚本错误。验证附件核对 GitHub SHA-256 和 ZIP CRC 后只保留 JSON 与小型日志，摘要位于 `artifacts/verification/2026-10-29-maintenance/ci/`。本次仅验证，未编译六架构 APK 或发布 Release。

本地另通过构建参数 13、客户端构建 13、移动构建 19、发行元数据 6，以及 Python、Shell、管理页 JS 和 Git 差异检查。清理过程中发现 Windows 目录监听让已清空的目录停留在待删除状态，原脚本因此中断；现读取原生 `STATUS_DELETE_PENDING` 并明确报告，继续处理其他目标，普通权限/占用错误仍然失败。最终清理回归 10 项通过，包括新产生及已有的待删除目录、普通文件锁和受跟踪文件保护。客户端源码未改变，保留前轮 Windows 0.7.4 原生回归摘要：连接 61、配置/DPAPI 92、UI 51、WSH 7、资源 9、回环 TLS 认证 35 项通过；600,000 个事件、1,000 轮清空前后私有内存均为 2,297,856 字节，句柄均为 134。这是短时合成测试，不代表真实客户端长期转发验收。

在用户 N1 上备份并更新管理页源码，通过虚拟 `vpns*` 接口和独立 LAN 网络命名空间验证代理流量；这不是新版 APK 安装，设备软件包元数据仍可能显示旧版。最新重跑在每次服务操作后重新创建测试接口，Nikki、Momo 的关闭、开启、再关闭共六阶段、24 项检查通过：VPN DNS、Google HTTPS 和国内 HTTP 可用，隔离开启时 LAN 的 DNS 与透明 HTTPS 被拦截。结果保存在 `artifacts/verification/2026-10-29-maintenance/nikki-momo-device-matrix.json`，最终设备状态见同目录 `device-final-state.json`。该方法不包含真实 ocserv 账号认证、Windows/手机客户端连接或长期流量测试。

当轮 OpenClash 重复探测和隔离模式出现 TLS 提前关闭，未通过验收；后续同配置冷启动对照已定位到规则初始化时序，并在等待初始化后通过上述重复 HTTPS 与隔离切换检查。原 TCP 跟踪确认 Redirect 7892、DNS 7874 和 fw4 接受，核心内部 Google HTTPS 探测成功；这些检查均不足以确认外部转发完整就绪。原失败证据保存在 `artifacts/verification/2026-10-29-maintenance/openclash-device-findings.json`，结论以本页最新核实记录为准。真实客户端登录、IPv6 和长期运行仍需验收。

深度清理移除约 **1.810 GiB** 可重新生成的工具链、依赖源码、虚拟环境、构建目录、Python 缓存，以及旧测试数据、截图和验证附件；保留安装包、备份、两份 Momo 私有配置、Git 历史、许可证与新的精简验证摘要。安装包、备份和私有配置共 27 个文件的清理前后 SHA-256 一致。旧记录中待手动删除的参考目录也纳入本轮清理；`.reference` 内容已删除，其空目录被 Codex 目录监听句柄保持在 Windows 待删除状态，句柄关闭后目录项消失。下次本地构建或运行浏览器回归需要重新准备依赖；使用方法见[构建与清理说明](BUILD.md)。本地和 GitHub 分支均核对为仅 main，没有遗漏待合并的分支。

## 2026-10-28 普通代理启动时序与运行端口诊断

管理页更新为 0.6.2-r1。确认并修复普通模式接入先等待 nft 规则、随后才启用代理入口的前置依赖：核心运行但 `proxy.enabled=0` 时没有规则可等。现在先应用 VPN 接入配置再等待生成；配置已一致的重复启动事件只等待就绪，不再重启代理或写闪存。

对照 Nikki 提交 `78e1a751d55ed0762811f054ee699049473da7b8`、Momo 提交 `f177d79d88ced747c74779e2fddc1e5b50663010` 的官方模板及启动脚本，确认接入沿用生成的 Redirect/TPROXY/DNS 端口，不能使用 `mixed-port` 代替。新增只读诊断读取 nft JSON、内核 TCP/UDP 表、UCI 路由表及实际 IPv4 TUN 路由；端口修改后按当前运行规则报告。缺失规则标为不可用，无法读取的监听状态保留未知，忽略非字面量目标，不输出订阅或规则内容。代理进程状态共用一次查询，诊断仅按需执行。

本地通过代理/隔离事务 80、运行诊断 9、服务端逻辑 75、生命周期 4、配置生成 4、控制器 8、进程边界 9、服务端打包 8 项。三款代理各 18 项真实 Chrome 页面流程及 8 项请求/轮询边界通过，无浏览器脚本错误。构建参数、发布、客户端/移动端打包、清理回归及 Python、工作流 YAML、Shell 和 JS 语法检查通过。证据保存在 `test-results/proxy-audit-final/` 与服务端 JSON 报告。

复核 Windows 事件队列与偏好保存、Android 会话归属与路由、Apple 网络设置屏障、Linux 认证助手以及服务端子进程/缓存边界，未确认需要进一步改动的缺陷。保留仍在使用的功能和许可资料；本轮重点删除错误的接入前置条件，复用就绪查询并清理生成缓存。没有把本地 Windows 上跳过的 Linux 安装、证书或报文测试计为通过；没有连接用户 N1 或真实代理核心。源码推送后需安装 0.6.2 套装才会改变设备行为，实际外网故障仍需运行诊断与设备流量验收。

应用提交 [`8e7e0f7`](https://github.com/sck03/ocserv-openwrt/commit/8e7e0f7) 的 [GitHub 验证 40650663668](https://github.com/sck03/ocserv-openwrt/actions/runs/40650663668) 全部通过：Linux 安装/锁竞争 49、证书 14、密码文件 9、真实 nftables 报文 22 项；逻辑 75、事务 80、新增端口诊断 9、三款代理各 18 项页面流程及轮询 8 项再次确认通过。本次仅验证，未编译六架构 APK 或发布 Release。验证附件已核对 GitHub SHA-256 和 ZIP CRC，保存在 `artifacts/validation/2026-10-28-proxy-startup/`，摘要记录对应的完整应用提交。

本地已清理 Python 和 Ruff 生成缓存。删除临时审计目录被自动审批拒绝，返回原因仅为 `blocked by policy`；154.95 MiB 的参考源码、测试依赖及临时脚本已集中移动到 `.reference/待手动删除-20261028/proxy-audit-8e7e0f7/`，需手动删除才会释放这部分磁盘空间。它们不进入 Git 或发行包；验证附件、现有安装包、锁定上游归档和工具链保留。

## 2026-10-28 保存冲突与普通 VPN 代理接入修复

管理页更新为 0.6.1-r1，ocserv 和客户端版本不变。检查确认 OpenWrt 25.12 的 `luci.model.uci.cursor()` 忽略自定义目录并通过 rpcd 提交真实配置；原来的候选提交随后被本程序的文件冲突检查拒绝。现改用显式依赖的 `libuci-lua` 原生绑定，验证配置目录和暂存目录，并保留真正的并发修订、UCI 待提交、锁及回滚检查。模拟器同步采用实际 LuCI 桥的目录语义，新增错误绑定在写入前被拒绝的回归。

普通 VPN 模式自动接入 Nikki/Momo：由 ocserv/代理的 procd 启动事件触发一次性任务，种入动态 `vpns*` 入口并优先添加 VPN 网段的代理/DNS 允许项；保留 LAN 接口与已有访问控制项。开启隔离时自动任务不修改配置，关闭隔离后恢复普通接入。首次接入或模板升级可重启代理一次，重复事件不写闪存、不反复重启；没有新增常驻代理轮询进程。异常重启、模板不匹配、待提交修改、租约竞争、IPv6 地址池、隔离切换及清理均有回归覆盖。

已核对 Windows 事件队列和后台保存、Apple 网络设置等待、Android 会话归属及 Linux 认证助手的资源边界与构建入口；本轮没有据此删除仍在使用的模块、上游源码或许可证。事务完成后移除废弃恢复副本和 RAM 中的临时 UCI 文件，本地清理约 117.2 MiB 的构建与缓存，保留发行包、验证结果及工具链。

本地通过服务端逻辑 75、代理/隔离事务 76、生命周期 4、控制器 8、配置生成 4、进程边界 9、服务端打包 8 项；三款代理各 18 项真实 Chrome 页面流程与 8 项轮询检查无浏览器脚本错误。Windows x64 完整编译及 CTest 5/5，通过连接 61、配置/DPAPI 92、UI 51、真实 WSH 7、资源 9、回环 TLS 认证 35 项。资源检查处理 600,000 个事件、清空 1,000 轮，私有内存均为 2,293,760 字节，句柄均为 134。

Python 46 文件、5 份工作流 YAML、14 份 Shell 及管理页 JS 语法检查通过；构建参数、客户端/移动端构建、发布和清理回归通过。服务端真实 Linux 安装、证书及 nftables 检查由 GitHub 验证确认；本地 Windows 平台跳过不计为通过。尚未连接用户的 N1、真实 Nikki/Momo 核心或进行长期转发验收。安装更新的 0.6.1 APK 套装后才生效，仅推送源码不会更新路由器。

应用提交 [`c81659a`](https://github.com/sck03/ocserv-openwrt/commit/c81659a) 的 [GitHub 验证 40635028793](https://github.com/sck03/ocserv-openwrt/actions/runs/40635028793) 全部通过：Linux 安装/锁竞争 49、证书 14、密码文件 9、真实 nftables 报文 22 项。新增报文回归确认 Nikki/Momo 的普通模式允许 LAN/VPN 代理和 DNS，开启隔离后 VPN 可用、普通 LAN 被拦截。逻辑 75、事务 76、三款代理各 18 项页面流程与轮询 8 项也由 CI 再次确认。下载的验证附件已核对 GitHub SHA-256 与 ZIP CRC，保存在 `artifacts/validation/2026-10-28-save-proxy/`。本次运行仅验证，未编译六架构 APK 或发布 Release；最后的记录补充不改变应用源码。

## 2026-10-28 ocserv 1.6.0 与三款代理联动

服务端从 ocserv 1.6.0-r1 开始，管理页为 0.6.0-r1，客户端版本不变。新增统一的 OpenClash/Nikki/Momo 配置模块；Nikki/Momo 使用原生 nft 接口集合覆盖动态 VPN 设备，不新增常驻轮询。事务应用前新增附加文件变化检查，并清除专用模式下冲突的手工排除路由。删除旧 guard 状态、地址池和版本输出兼容分支，以及上游已提供正式选项的测试关闭补丁。专用上网说明合并为 `VPN-ONLY-PROXY.md`。

源码切换只需版本号。实际下载的 ocserv 1.6.0 归档匹配官网 SHA-256；OpenConnect 9.21 分离签名通过固定官方密钥验证，计算摘要与仓库锁定值一致。Windows/MSYS GnuPG 路径调用已实际验证。官方 1.6.0 的 IPv6 服务端地址变更为网络地址；客户端使用下发参数，未增加旧地址适配代码。

本地通过 Lua 逻辑 74、guard 事务 61、控制器权限 8、配置生成 4、构建参数 13、服务端打包 8 项。真实 Chrome 针对三款代理分别通过 18 项页面流程，另通过 8 项轮询检查，浏览器无脚本错误。Python 45 个文件、工作流 YAML、Shell 和管理页 JS 语法检查通过。客户端构建、移动构建、发布及网络脚本检查通过。

Windows x64 原生连接 61、配置/DPAPI 92、UI 51、真实 WSH 7、资源 9、回环 TLS 认证 35 项通过；600,000 个事件、1,000 轮清空前后私有内存均为 2,293,760 字节，句柄均为 134。该短时检查不代表实际设备的长期占用。本地证据保存在 `test-results/windows-continuation/`、`test-results/server-ui-OpenClash/`、`test-results/server-ui-Nikki/`、`test-results/server-ui-Momo/` 和对应 JSON/日志。

Windows [运行 40622651476](https://github.com/sck03/ocserv-openwrt/actions/runs/40622651476) 对提交 `a2dbc17` 完成 x86/x64 编译、PE/源码包审计、两架构原生回归；x64 另通过 4 项动态 WFP 和 8 项真实 Wintun 隧道检查。之后的 `a64f61e` 只修复服务端日志窗口开启时未更新完成提示，客户端代码和工作流未变。

服务端最终提交 `a64f61e` 的 [运行 40623432797](https://github.com/sck03/ocserv-openwrt/actions/runs/40623432797) 已通过 Linux 安装/锁竞争 49、证书 14、密码文件 9、nftables 报文 21 项，以及三款代理各 18 项浏览器流程和 8 项轮询检查。新增报文检查使用真实 ifname interval 集合验证重命名接口后的 TCP、UDP、DNS；模拟代理监听器不等同于真实代理核心。此前的服务端构建由本轮主动取消，避免生成缺少提示修复的产物。

已下载的 Windows 双架构及服务端验证附件均通过 GitHub artifact SHA-256 和 ZIP CRC 校验，保存在 `artifacts/validation/2026-10-28-proxies/`。本地清理约 101.7 MiB 构建/缓存；删除临时参考目录被自动审查阻止后，按用户要求将三个目录（约 5.77 MiB）集中移动到 `.reference/待手动删除-20261028/`，由用户手动删除。保留发行包、验证记录、锁定源码和工具链。

服务端运行已成功完成六个目标的 APK 编译、ELF 审计和源码/安装套装打包：armsr/armv8、ramips/mt7621、x86/64、mediatek/filogic、ipq806x/generic、ath79/generic。实际 SDK 为 25.12.6，六份已校验审计附件中的压缩后管理页 JS/CSS 摘要一致。SDK 会压缩 JS，因此发布 JS 的摘要与未压缩源码不同；N1 APK 解压内容已确认包含最终日志窗口提示修复与代理适配。

N1 最终套装保存在 `dist/Lansyra-server-ocserv-1.6.0-r1-openwrt-25.12.6-aarch64_generic-ui-0.6.0-r1-20261028-105320.zip`。已核对外层 artifact digest、ZIP CRC、套装外部校验及内部全部 19 项 SHA-256；对应源码归档中的 app.js、proxy.lua、guard.lua 与当前源码逐字节一致。套装 SHA-256 为 `8e6534cd3ccb637e1af1df4856208bf3ea5bd219d1dfa065ed4b4967eaead42e`，BUILDINFO 记录提交 `a64f61e`。

没有将 Windows 上的平台跳过计为通过；实际 N1/OPL、真实代理核心、手机和长期转发仍需设备验收。本轮 `publish_release=false`，没有创建 Release。

## 2026-10-25 并发维护与响应性优化

本轮版本为 Windows 0.7.4、Linux/macOS 0.1.4、Android/iOS 0.2.4、管理页 0.5.5-r1，ocserv 保持 1.5.0-r7。新增独立偏好写入、Apple 系统网络设置屏障、服务端共享租约和可丢弃查询缓存；保留原数据格式、凭据来源绑定和 IPv6 防绕行策略。Android 路由补集改为区间归并与扫描，安装器和账号工具参与已有 POSIX 锁，关键原子替换补充父目录同步。版本升级说明、模块边界、构建依赖和完整测试入口已同步。

本地 Windows x64 全量编译无警告，CTest 5/5；连接 61、配置/后台保存/DPAPI 92、UI 51、真实 WSH 7、资源 9、回环认证 35 项通过。最终 UI 回归包含已完成的旧快照、删除自动连接目标后的失败恢复、存储恢复后的关键保存重试，以及注销通知返回前的写入。资源测试发送 60 万事件、清空 1,000 轮，句柄保持 134，私有内存保持 2,297,856 字节；这只是短时测试进程，不能推导整个 VPN 的长期内存占用。便携包的中英文启动、版本和 PE 系统导入审计另有独立检查。

服务端实际 Lua 模块逻辑 74、守护事务 38、进程边界 9、控制器权限 6、配置渲染 4 项及真实 Chrome 页面 18、轮询 8 项通过，浏览器无脚本错误；新增回归确认临时 occtl 帮助查询失败不会被缓存为不支持能力。打包 8 项验证新增锁和缓存模块进入实包/对应源码。构建参数 11、Windows 打包 13、发布元数据 6、客户端构建 13、移动构建 19 项通过，Python 45 个文件及全部工作流/Shell/管理页脚本语法检查通过。Android RoutePolicy/NetworkRoutes 的 14 项纯 JVM 回归含 4096 条输入、随机地址集对照及输出上限检查。

本地最终证据在 `test-results/windows-maintenance-final/`、`test-results/server-regressions.json`、`test-results/guard-transactions.json`、`test-results/server-ui/` 和 `test-results/server-polling.json`。Linux 安装/POSIX 锁竞争、Windows x86/WFP/Wintun 和 Apple 实际编译由本次 GitHub 工作流单独确认；未把本地 Windows 的平台跳过当作测试通过。真实 N1、手机、Apple 签名授权和 24–72 小时运行仍需设备验收。

运行代码分为 [`da88316`](https://github.com/sck03/ocserv-openwrt/commit/da88316) 和补充边界修复 [`acd4dae`](https://github.com/sck03/ocserv-openwrt/commit/acd4dae)。补充提交仅改变 Windows 偏好、服务端能力缓存及对应回归/说明；已核对 Apple、Android、Linux 和 macOS 应用源码在两次提交间没有变化。

| 平台 | 本轮 GitHub 验证 |
|---|---|
| Windows x86/x64，acd4dae | [运行 40164066006](https://github.com/sck03/ocserv-openwrt/actions/runs/40164066006)：双架构编译、PE/源码包审计、UI 51 项与全部原生认证/配置/资源回归通过；x64 另通过 WFP 4、真实 Wintun 8 项 |
| Linux/macOS，da88316 | [运行 40162926261](https://github.com/sck03/ocserv-openwrt/actions/runs/40162926261)：Linux 双架构构建、四组 Debian 13/Ubuntu 26.04 安装与启动，以及 macOS Universal unsigned 全部通过 |
| Android，da88316 | [运行 40162928395](https://github.com/sck03/ocserv-openwrt/actions/runs/40162928395)：三种 ABI、完整策略 JUnit、debug APK、16 KB 对齐与签名验证通过 |
| iOS，da88316 | [运行 40162931026](https://github.com/sck03/ocserv-openwrt/actions/runs/40162931026)：地址/凭据/数据包及迟到网络设置完成回归、应用与扩展 unsigned archive 通过 |
| 服务端，acd4dae | [运行 40164069173](https://github.com/sck03/ocserv-openwrt/actions/runs/40164069173)：逻辑 74、守护 38、安装/POSIX 竞争 49、密码文件 9、真实证书和隔离网络、页面 18 与轮询 8 项通过；armsr/armv8、ramips/mt7621、x86/64、mediatek/filogic、ipq806x/generic、ath79/generic 的六架构 APK/ELF 审计、源码和安装套装打包全部通过 |

最终 Windows CI 的资源回归中，x64 私有内存保持 2,093,056 字节、句柄保持 118；x86 私有内存增加 81,920 字节、句柄保持 135。两者均处理 60 万事件并清空 1,000 轮。这些短时计数没有显示无界增长，但不替代实际流量和长期设备观测。

下载的测试附件按 GitHub artifact digest 和 ZIP CRC 校验，首轮与最终结果分别保存在 `artifacts/validation/2026-10-25-maintenance/` 和其 `final/` 子目录。两轮本地清理累计移除约 250 MiB 构建及 Python 生成物，并移除被忽略的旧 GitHub 本机助手，保留工具链、锁定上游归档、许可证、发行包和验证记录。新模块和历史导入/导出功能均核对实际引用；仍被 CMake 导出元数据引用的 zlib 库文件不作为无效文件删除。

N1 的最终 `aarch64_generic` 套装已下载至 `dist/`，核对外层 artifact digest、ZIP CRC 和内部 19 项 SHA-256；实际 BUILDINFO 为 OpenWrt SDK 25.12.6、ocserv 1.5.0-r7、管理页 0.5.5-r1、提交 acd4dae。六架构包审计附件也分别校验后保存。Windows 本地最终便携包及对应源码分别为 `dist/Lansyra-0.7.4-windows-x64.zip` 和 `dist/Lansyra-0.7.4-source.zip`；已验证新模块在源码包中与工作区逐字节一致，包不携带本机辅助工具或虚拟环境。本轮全部构建关闭 Release 发布；Android 为 debug、Apple 为 unsigned，不等同于设备安装或长时间转发验收。

## 2026-10-25 事务恢复、取消与分流边界修复

本次源码版本为 Windows 0.7.3、Linux/macOS 0.1.3、Android 0.2.3、iOS 0.2.3、管理页 0.5.4-r1，ocserv 仍为 1.5.0-r7。最终应用提交为 [`9e867c1`](https://github.com/sck03/ocserv-openwrt/commit/9e867c1)，服务端和管理页回归对应 [`d08a7cb`](https://github.com/sck03/ocserv-openwrt/commit/d08a7cb)，Windows 原生回归对应 [`5a38f8a`](https://github.com/sck03/ocserv-openwrt/commit/5a38f8a)。修复服务端配置超限和中断恢复、Windows CA 并发导入和路由清理错误、IPv4 全隧道的 IPv6 防绕行、管理页旧刷新覆盖、Android 取消及错误丢失、数字网络分流，以及桌面端保存失败的一致性。新增独立的持久化、网络和会话策略模块，数据格式与用户凭据上下文保持不变。

本地已通过 Windows x64 指定 MSVCRT 工具链编译，连接 61、配置/DPAPI 70、界面 29、真实 WSH 7、资源 9、回环 TLS 认证 35 项。资源测试处理 60 万事件和 1,000 次清空，句柄保持 134，私有内存保持不变；这是短时队列测试的计数。真实 Chrome 界面 18、轮询 8 项通过，无脚本错误，包含延迟刷新、失败旧响应和保存竞态。服务端 Lua 逻辑 67、守护事务 37、命令边界 9、权限 6 项通过，新增超限拒绝、中断多文件恢复、后续编辑保护和恢复失败重试。Android 的 28 项本地 JVM 策略测试通过，数字地址辅助使用 Android 8 分支的测试桩；它不替代 Android 工程构建和真机。

GitHub Windows 运行 [`40139987024`](https://github.com/sck03/ocserv-openwrt/actions/runs/40139987024) 通过 x86/x64 编译、PE 审计、两架构原生回归；x64 另通过 4 项动态 WFP 策略和 8 项真实 Wintun 隧道检查。Linux/macOS 运行 [`40133609941`](https://github.com/sck03/ocserv-openwrt/actions/runs/40133609941) 通过 Linux 双架构安装/启动和 macOS Universal unsigned；iOS 运行 [`40133614926`](https://github.com/sck03/ocserv-openwrt/actions/runs/40133614926) 通过 unsigned archive；Android 运行 [`40134242522`](https://github.com/sck03/ocserv-openwrt/actions/runs/40134242522) 通过 debug APK、策略 JUnit、16 KB 对齐和签名检查；服务端六架构运行 [`40137068399`](https://github.com/sck03/ocserv-openwrt/actions/runs/40137068399) 通过逻辑 67、守护 37、浏览器 18、轮询 8 和六架构 APK/ELF/源码打包。所有本地下载的报告和附件均按 GitHub artifact digest、ZIP CRC 或 SHA256SUMS 校验后保存到 `artifacts/validation/2026-10-25/`。当前记录不声称真实 N1、手机、Apple 签名扩展或 24–72 小时运行已经验收。

## 2026-10-24 维护修复与模块化

本次版本为 Windows 0.7.2、Linux/macOS 0.1.2、Android 0.2.2、iOS 0.2.3、管理页 0.5.3-r1。修复配置总量上限、日志级别切换、脚本取消、Apple 重试与错误展示、Linux 断开失败、Android 会话归属与配置保护，以及服务端防火墙事务和首次安装中断恢复。模块和数据契约见 [ARCHITECTURE.md](ARCHITECTURE.md)。

本地已执行服务端逻辑 62 项、控制器权限 6 项、守护事务 37 项、配置生成 4 项、命令边界 9 项，以及真实 Chrome 管理页 18 项、轮询 6 项；浏览器无脚本错误。Windows x64 使用文档中的 MSVCRT 工具链完整编译，连接模型 60 项、配置/DPAPI 64 项、界面 29 项、真实 WSH 7 项、资源 9 项及回环 TLS 认证 35 项通过。脚本取消回归确认子进程被结束；资源回归的句柄保持 134，内存约增加 96 KiB。该计数只代表本次测试进程，不能推断整机长期占用。构建参数、发布元数据、客户端/移动端/服务端打包回归亦通过。当前未连接真实 N1 或手机。

主要应用代码提交为 [`6112121`](https://github.com/sck03/ocserv-openwrt/commit/6112121)。服务端安装测试首次运行发现模拟器没有识别新的独立 UCI 暂存目录，修正提交为 [`6fdf0a6`](https://github.com/sck03/ocserv-openwrt/commit/6fdf0a6)，应用运行代码未变。Windows 后续提交 [`a95dbf2`](https://github.com/sck03/ocserv-openwrt/commit/a95dbf2) 统一长中文路径及网关的 UTF-16 校验与 UTF-8 读取预算，并拒绝规范化后超限的网关，新增两项配置回归。

| 平台 | 本次成功验证 |
|---|---|
| Windows x86 / x64 | [运行 40103114903](https://github.com/sck03/ocserv-openwrt/actions/runs/40103114903)：提交 a95dbf2 的两架构编译、PE 审计、便携包中英文启动、配置/DPAPI 64 项及界面/脚本/资源/回环认证全部通过；x64 额外通过 8 项真实 Wintun 隧道检查，包括活动连接中提高日志级别 |
| macOS / Linux | [运行 40099858504](https://github.com/sck03/ocserv-openwrt/actions/runs/40099858504)：macOS Universal unsigned、Linux 双架构构建与认证 IPC、四组 Debian/Ubuntu 安装和启动检查全部通过 |
| Android | [运行 40099860914](https://github.com/sck03/ocserv-openwrt/actions/runs/40099860914)：上游及新增会话/存储/脱敏策略 JUnit、三个 ABI 核心、debug APK、16 KB 对齐和签名检查通过 |
| iOS | [运行 40099863090](https://github.com/sck03/ocserv-openwrt/actions/runs/40099863090)：地址、凭据、数据包校验及应用/扩展 unsigned 编译归档通过，保留 iOS 15 部署目标并为最后断开错误 API 设置系统版本边界 |
| 服务端回归 | [运行 40100077842](https://github.com/sck03/ocserv-openwrt/actions/runs/40100077842)：逻辑 62、权限 6、事务 37、真实证书 14、安装恢复 35、密码文件 9、浏览器 18、轮询 6 项及 Linux 网络命名空间防火墙 20 项检查通过 |
| OpenWrt 六架构实包 | [运行 40101264796](https://github.com/sck03/ocserv-openwrt/actions/runs/40101264796)：armsr/armv8、ramips/mt7621、x86/64、mediatek/filogic、ipq806x/generic、ath79/generic 的 ocserv 1.5.0-r7、管理页 0.5.3-r1 APK 编译、ELF 审计、对应源码及安装套装打包全部通过，包含 N1 使用的 aarch64_generic |

最终 CI 中 Windows x64 的资源回归私有内存未增长、句柄保持 118；x86 私有内存增加 80 KiB、句柄保持 135。两者均处理 60 万事件并完成 1,000 次清空。已校验 SHA-256 和 ZIP CRC 的原始 JSON/日志摘要保存在本地 `artifacts/validation/2026-10-24-maintenance/`，Windows 最终结果位于其中的 `windows-a95dbf2/`，服务端六架构审计位于 `server-six-architecture/`。本地 0.7.2 x64 便携包已按 Unicode 修复重新生成，通过实际中英文启动与导入审计。两轮项目清理脚本累计移除约 425 MiB 生成物，保留发行包、备份、锁定源码、工具链和验证记录。本轮额外安装的临时 Python 测试工具目录因自动执行审查返回 `blocked by policy` 暂时保留，未进入 Git 或发行包。

本轮关闭自动发布，Android 使用 debug、Apple 使用 unsigned。上述验证不代替实际 N1/Flippy/OpenClash、手机后台耗电、Apple 签名扩展授权或数日转发验收。

## 2026-10-24 配置联动与资源边界修复

本次维护将管理页的 VPN 服务设置与项目维护的基础防火墙规则放入同一事务：地址池同步更新源 NAT，TCP/UDP 端口同步更新入口规则；fw4 检查或重载失败会恢复 ocserv 与防火墙配置。新增 Lua 防火墙模块并纳入服务端打包审计，补充地址池、双端口和防火墙漂移回归。

VPN 专用上网事务的截止时间改用设备单调运行时间，避免 NTP 校时改变自动恢复时机。macOS 连接启动后立即清除会话密码，Windows OpenConnect 核心日志级别跟随用户设置。管理页版本发布递增为 `0.5.2-r2`。

## 2026-10-23 证书初始化、固件架构和客户端导出设置

应用与服务端修复提交为 [`428f538`](https://github.com/sck03/ocserv-openwrt/commit/428f538)。服务端更新为 ocserv 1.5.0-r7、管理页 0.5.2-r1，本次自动选择官方 OpenWrt 25.12.6 SDK。N1 使用 `aarch64_generic` 套装；安装检查优先读取固件的 `/etc/apk/arch`，不会根据 Cortex-A53 CPU 名称推断软件包架构。

| 平台 | GitHub 验证 |
|---|---|
| OpenWrt | [运行 39916569037](https://github.com/sck03/ocserv-openwrt/actions/runs/39916569037)：六架构 APK 编译、ELF 审计、源码和安装套装打包全部通过 |
| Windows | [运行 39916573461](https://github.com/sck03/ocserv-openwrt/actions/runs/39916573461)：x86/x64 编译、精简便携包检查、原生运行回归全部通过 |
| Android | [运行 39916577363](https://github.com/sck03/ocserv-openwrt/actions/runs/39916577363)：指纹长度预检查、JUnit、三个架构核心、debug APK 和 16 KB 对齐检查通过 |
| iOS | [运行 39916584974](https://github.com/sck03/ocserv-openwrt/actions/runs/39916584974)：校验测试及应用/扩展 unsigned 编译通过 |
| macOS / Linux | [运行 39916581308](https://github.com/sck03/ocserv-openwrt/actions/runs/39916581308)：macOS 首次下载遭遇 DNS 解析失败，重跑后 Universal 编译通过；Linux 两架构及四组 Debian/Ubuntu 安装检查通过 |

服务端 Lua 逻辑 55、事务与日志 37、真实证书 14、安装事务 28、密码文件 9、浏览器 18、轮询 5 组检查通过。证书回归覆盖 OpenWrt 库读取未设置变量、局域网 IP/主机名验证、重复初始化、生成失败后的临时文件清理与重试；安装回归覆盖 APK 通用别名与 `/etc/apk/arch` 覆盖值不一致的情况。页面回归确认客户端地址和证书验证方式可保存，缺少证书时不会自动退回无固定指纹的配置。

本地实际 GnuTLS/OpenSSL、Lua、浏览器和便携包打包检查通过；POSIX 私钥权限及完整安装事务由 Linux CI 验证。已下载 N1 的 `aarch64_generic` 修复包，核对 GitHub artifact SHA-256、套装外部校验、ZIP CRC 和全部 17 个内部文件 SHA-256。摘要与原始回归附件保存在 `artifacts/validation/2026-10-23/`，N1 套装位于 `dist/`。

Windows 包移除重复的完整 WAN 文档，保留短说明、构建元数据和发行许可证；服务端移除未使用的 `enable` 默认项和空白账号占位。工作流后续提交 [`c0c0a81`](https://github.com/sck03/ocserv-openwrt/commit/c0c0a81) 优先复用运行器已有 Chrome，避免重复下载浏览器与字体依赖，缺少 Chrome 时保留 Chromium 安装回退。[验证运行 39935782663](https://github.com/sck03/ocserv-openwrt/actions/runs/39935782663) 中网页环境准备和测试步骤从首次运行的 364 秒减少至 18 秒；下载网络与运行器性能仍会波动。

安装器后续修复 [`cd28d26`](https://github.com/sck03/ocserv-openwrt/commit/cd28d26) 已在上述 Linux 验证运行中通过 **32 项安装事务检查**。同名服务端原地升级保留配置、证书、运行和开机启动状态；APK 更新前先停服务，更新后确认实际状态，失败时尝试恢复当前已安装服务的运行状态，不声称回滚 APK。预演与实际安装使用一致的 `--upgrade`，预检失败不会重启已有服务。新增 `validate_only` 模式仅验证脚本、服务事务、证书及页面，跳过编译和发布。

本地 `Lansyra-N1-aarch64_generic-ocserv-1.5.0-r7-ui-0.5.2-upgrade-cd28d26.zip` 在原始 CI 套装基础上更新安装工具及说明，两个 APK 与成功构建的原件逐字节一致。`BUILDINFO.json` 分别记录应用提交和安装器提交；已重新生成并验证完整清单及 ZIP CRC，SHA-256 为 `8af5284542fcae03427388686be7028afb6db83a03e60592e02054319565f435`。这份本地套装保留原来的官方 SDK/依赖信息，不代替 OPL 真机验收。

## 2026-10-14 名称统一、全新安装与代码优化

Windows、桌面与服务端代码提交为 [`9837c6c`](https://github.com/sck03/ocserv-openwrt/commit/9837c6c)。Android / iOS 在 [`7ec83b8`](https://github.com/sck03/ocserv-openwrt/commit/7ec83b8) 验证；已核对其应用、共享 Apple 核心、构建脚本和工作流在后续提交中没有变化。

| 平台 | GitHub 验证 |
|---|---|
| Windows | [运行 38514906562](https://github.com/sck03/ocserv-openwrt/actions/runs/38514906562)：x86/x64 编译、PE 审计、便携包启动与原生回归通过；x64 七项真实 Wintun 隧道回归通过 |
| macOS / Linux | [运行 38514908870](https://github.com/sck03/ocserv-openwrt/actions/runs/38514908870)：macOS Universal 编译通过；Linux 两种架构的编译、IPC/协议、DEB 审计及 Debian 13 / Ubuntu 26.04 四组安装与启动检查全部通过 |
| iOS | [运行 38513614174](https://github.com/sck03/ocserv-openwrt/actions/runs/38513614174)：地址、指纹、凭据、数据包校验及应用/扩展 unsigned 归档通过 |
| Android | [运行 38513611697](https://github.com/sck03/ocserv-openwrt/actions/runs/38513611697)：三个架构核心、JUnit、debug APK、签名与 16 KB 对齐检查通过 |
| OpenWrt | [运行 38514911188](https://github.com/sck03/ocserv-openwrt/actions/runs/38514911188)：功能回归与六架构 APK 编译、ELF 审计和打包全部通过 |

界面和系统应用名称统一为“岚序 Lansyra”，程序、安装包及应用标识使用 Lansyra。Windows 便携包的中英文启动窗口、EXE 产品信息，Android APK 的全部本地化启动器名称，以及 Apple 应用和扩展的 Info.plist 均已检查。macOS 实际版本为 `0.1.1 (2)`，iOS 为 `0.2.2 (5)`，修复了包内版本停留在默认 `1.0` 的问题。

全新安装使用新的密码加密上下文、NetworkManager 配置标记和防火墙标识；移除旧包替换声明、旧安装推断和相关兼容测试。服务端统一使用 `preflight.sh`，文档不再指导复用旧客户端数据、凭据或防火墙事务。

Android 对包含和排除路由排序、去重并消除被覆盖的子网，减少重复计算；服务端日志从尾部筛选最多 256 条有效记录，避免反复移动整个数组。macOS 限制配置读取大小并复用日期格式器；iOS 等待系统配置加载，避免重复创建或改写活跃连接。Linux 减少界面刷新时的重复配置查询，并启用支持的链接时优化。

实际应用包大小：Windows x64 / x86 ZIP 为 3,010,509 / 3,097,541 字节；Linux amd64 / arm64 DEB 为 37,448 / 35,936 字节；macOS ZIP 为 5,093,690 字节，Android debug APK 为 36,727,976 字节，iOS unsigned 归档为 3,410,398 字节。Linux 的 GTK、NetworkManager 和 OpenConnect 依赖由 APT 提供，DEB 大小不等于首次安装总量。源码与测试结果继续独立打包。

已核对七个客户端和六个服务端实际附件的 GitHub SHA-256、ZIP CRC 和配套校验清单。每个服务端 ZIP 的 17 个内部文件全部通过 SHA-256 校验，包含两个 APK 及当前 `install.sh`、`preflight.sh`，不包含验证目录。Windows 每种架构通过连接 60、配置/DPAPI 47、界面 29、WSH 6、资源 8 组及回环认证 35 项；x64 另通过真实隧道 7 项。服务端逻辑 51、事务与日志 37、证书 11、安装 24、密码文件 9、浏览器 15 组和轮询 5 组通过。

本地打包回归通过 Windows 13、移动端 19、服务端 7 项，清理脚本 4 项；Python / Shell / YAML 语法和 JScript 24 项检查通过。已删除约 188 MiB 旧安装包和中间验证文件、58 MiB 生成缓存、16 MiB 回归临时文件，并卸载本轮临时测试依赖。当前验证摘要保存在 `artifacts/validation/lansyra/`，已校验的当前安装包位于 `dist/`；历史数据不进入安装包。

## 验证方法与范围

- Windows 原生回归运行实际 OpenConnect/GnuTLS、临时回环 HTTPS 服务、DPAPI、Win32 控件和 Windows Script Host。普通本地测试不创建网卡；仅隔离的管理员运行器使用真实 Wintun、`198.18.0.0/24` 分流路由和 UDP 往返测试。
- 服务端 Lua 测试模拟 UCI/nixio 与服务边界；证书测试使用真实 certtool/OpenSSL，防火墙测试使用独立 Linux 网络命名空间。`openwrt_runtime_tests.lua` 和 `ocserv_auth_tests.py` 仅在带 `/tmp/ocserv-easy-test-root` 标记的独立 OpenWrt 测试根目录运行。
- Linux 使用私有 D-Bus 与合成认证助手验证 IPC、取消、输入限制和回调；干净容器验证 DEB 依赖、真实系统助手位置及图形启动，未连接真实 VPN。Android 的 JUnit 与 APK 检查、Apple 的单元校验及 unsigned 编译均以对应工作流为准。
- 本轮使用 `publish_release=false`、Android debug 和 Apple unsigned。源码及有效回归保留，测试数据不进入 Git 或安装包；构建附件不等于正式发布。

## 仍需实机验收

- Windows 实际设备上的管理员授权、Wintun、DNS/路由与异常退出回收。
- macOS 签名、系统扩展授权、睡眠恢复与真实 VPN 流量；Linux 的系统 NetworkManager、交互认证与真实隧道。
- Android/iOS 真机的公网入口、网络切换、后台运行、MTU 和双栈流量。
- OPL v0.0.8 / 6.12.66-flippy-94+ 的 APK 依赖与安装、CSTP/DTLS 转发、同账号连接限制；OpenClash 的 DNS/IPv6 隔离、重启持久化与长期性能。

自动回归不能替代这些设备和网络检查。

# 岚序（Lansyra）

当前维护版本使用管理 API v8，配置读取与证书/隔离探测分开；不兼容旧管理接口。公共 `.vpn` 仍为 Version 1，CA 严格使用 PEM。模块边界见 [架构说明](docs/ARCHITECTURE.md)，平台支持与格式见 [公共配置契约](docs/CONNECTION-PROFILE.md)，验证范围见 [验证记录](docs/VALIDATION.md)。

岚序（Lansyra）提供 Windows 10/11 原生客户端 0.9.3、macOS 13+ Universal 客户端 0.2.2 和 Linux amd64/arm64 桌面客户端 0.3.1，以及 Android 0.4.4 / iOS 0.3.1 移动客户端。配套 ocserv 1.6.1-r3 服务端和中文管理页 0.16.0-r1。Windows 提供 x86/x64 便携包；Linux 支持 Debian 13 / Ubuntu 26.04，macOS 实际连接需要有效的 Apple 系统扩展签名。桌面安装方式见[桌面客户端说明](docs/DESKTOP.md)。服务端支持 **OpenWrt 25.12 / APK** 的六个目标，具体架构见 [OpenWrt 多架构说明](docs/OPENWRT.md)。

客户端界面名称统一为 **岚序 Lansyra**，Windows 程序为 `Lansyra.exe`，Linux 包和命令为 `lansyra`，Android / iOS 默认安装 ID 为 `io.github.sck03.lansyra`，macOS 为 `io.github.sck03.lansyra.macos`。本轮按未部署项目重构，不迁移旧客户端数据：Windows 使用 schema 3 与独立偏好文件，Android 使用 schema 4，macOS 使用 schema 2。请创建新配置或导入公共连接信息后重新填写凭据；Apple 签名描述文件须匹配应用标识。模块和存储契约见[架构说明](docs/ARCHITECTURE.md)。

重新部署服务端可先运行 `lansyra-uninstall --yes`，自动备份并清理软件包、账号、证书和本项目网络规则，再执行新套装的 `sh install.sh`。安装后的命令尚未更新时，可直接运行完整新套装中的 `sh uninstall.sh --yes`，无需先覆盖安装。两个入口共用源码，不依赖系统 `timeout`；卸载期间保留恢复所需的 Lua/nixio，完成后释放。不迁移旧数据；范围和故障重试见[卸载与重装](docs/UNINSTALL.md)。同名包仍可原地更新，但必须先关闭 VPN 专用上网并完成恢复。

0.8.1 / ocserv r4 修复 N1 实机的启动渲染和卸载恢复；安装结束前实际验证运行配置，卸载预演与完成提示明确区分。原生运行库、管理接口及真实 TLS/DTLS 隧道的重复验收方法见[路由器测试](docs/ROUTER-TESTING.md)。

Windows 客户端提供服务器配置列表、VPN 信息、独立日志、服务器认证弹窗和托盘，默认中文，可切换英文。静态合并 OpenConnect 9.21、GnuTLS、软件令牌和 XML/压缩库，无需安装 Qt、.NET 或 VC 运行库。完整保留随包的 `wintun.dll` 和 `vpnc-script-win.js`。会话编号与状态代次隔离旧回调，支持网络变化、睡眠恢复、可选登录后连接、有限重试及脱敏诊断导出。

## 客户端连接

当前公共配置统一为带 `Version=1` 的 `.vpn`，Windows、Android、macOS、iOS、Linux 均有导入入口。管理页按目标平台筛选证书方式；Apple 使用固定 Pin，Linux 使用 CA/首次确认。服务端统一下发隧道 DNS，DNS 和代理规则由 OpenClash、Nikki、Momo 或所配置的解析器处理，不再提供客户端 DNS 分流开关。私有连接选项和凭据留在本机，旧公共文件需重新导出。详见[格式与能力矩阵](docs/CONNECTION-PROFILE.md)。

1. 将对应架构的 ZIP 完整解压到空目录，运行 `Lansyra.exe`。
2. 从 **配置 → 新建配置** 保存服务器，也可直接输入 `192.168.19.253:10443`、`vpn.example.com:10443` 或 `[IPv6地址]:10443`（自动补上 `https://`）。高级配置可设置证书、HOTP/TOTP/STOKEN、系统代理、UDP 和重连。
3. 点击 **连接**，按需完成 Windows 管理员授权。首次遇到未知证书时，核对地址及完整 `pin-sha256`，点击 **信息准确，记住并连接**。
4. 按服务器返回的弹窗填写用户名、密码、分组或验证码。**VPN 信息** 显示地址、加密方式和流量，**查看日志** 可检查连接过程。

证书确认在 TLS 握手中完成，**早于账号密码提交**；取消确认不提交密码。已记住的公钥变化时必须重新确认，指定的固定指纹或 CA 不匹配则拒绝连接。高级配置的 **记住密码** 使用当前 Windows 用户的 DPAPI 加密，验证码不作为密码保存。

`.vpn` 配置、公共 CA 和管理员预先核实的完整指纹仍可选用。无需先把自签证书导入 Windows 根证书库。过期或尚未生效的证书仍需修正证书或系统时间。

客户端的 **配置 → 导出配置** 可将所选名称、地址、协议及指纹或公共 CA 保存为 `.vpn`。服务端管理页的 **客户端配置** 默认导出固定服务器公钥指纹，支持自签证书通过域名或 IPv6 接入。导出不包含账号、密码、令牌、脚本或私钥。配置位于程序旁的 `data/`，加密凭据绑定当前 Windows 用户及服务器。

2026-12-04 修复源码包回归、页内操作恢复及能力页修订重载，按账号断开改用共享绑定索引；Android 策略依赖统一并新增生产源码编译检查。当前变更的验证范围与清理记录见[验证记录](docs/VALIDATION.md)。

0.16.0 管理页使用接口 v8 与设置契约 7，隔离恢复记录为 schema 5，普通事务及路由记录为版本 2，按成套全新安装使用。CA 分发会校验实际服务端证书链、TLS 服务端用途和连接地址；更换外部证书后不会继续分发不匹配的初始 CA。Windows / Android / macOS / iOS 编辑器保留本次新输入，清除来自旧服务器的凭据；Windows HOTP 在生成验证码前持久预留计数，失败停止认证。

状态轮询返回小摘要，仅在账号页且在线内容版本变化时获取列表；摘要缓存命中无需解码完整会话列表；TTL 刷新但内容未变时不重新传输在线列表。Pin、CA 与地址模式分别报告能力和不可用原因。Windows / Linux 的连接控制独立于界面，Android 共用配置解析结果，并按界面、通知和小组件的实际需求请求统计。验证证据和实机边界见[验证记录](docs/VALIDATION.md)。

外网连接需要可达的公网入口。运营商 CGNAT 环境不能仅靠域名/DDNS 穿透，需要公网 IPv6、公网 IPv4 或公网中转。N1 旁路由的端口转发、证书选择和升级步骤见[域名与公网连接](docs/WAN.md)。

## N1 全新安装

当前设备：Phicomm N1，ARMv8，OPL_FW4 For N1 v0.0.8，LuCI openwrt-25.12，内核 `6.12.66-flippy-94+`。套装基于工作流选择的官方 25.12.x SDK 构建（本次为 25.12.6），依赖必须来自与实际 OPL 固件匹配的软件源；不携带或替换内核模块。

将服务端 ZIP 完整解压并上传到 N1，例如 `/tmp/lansyra`，通过 SSH 以 root 执行：

```sh
cd /tmp/lansyra
sh install.sh
```

请解压到新目录，避免混入旧 APK。安装脚本校验文件、检查 25.12/APK/TUN、预演依赖安装并备份配置，然后安装 **ocserv、luci-app-ocserv-easy 两个 APK**，移除重复的原版界面和翻译包。全新安装生成证书并配置旁路由的基本 VPN 转发。重新登录 LuCI，进入 **VPN → 岚序 Lansyra**，添加账号、核对服务设置并启动服务。

默认端口 `10443`、VPN 网段 `10.77.0.0/24`、每个账号同时一台设备。没有预设账号或密码。初始 DNS 为 `1.1.1.1`，需按实际部署检查连通性。

## 账号代理权限与 VPN 专用代理开关

管理页 **0.16.0 / API v8** 支持按账号选择 **主路由直连** 或 **允许代理**，适配 **OpenClash、Nikki、Momo**。两类账号都能通过 VPN 访问家庭局域网；直连账号通过指定主路由和 DNS 上网，授权账号按当前代理规则分流。默认关闭，使用两个独立 IPv4 地址池，连接时验证账号、来源地址与真实隧道接口。部署和切换代理步骤见[账号授权说明](docs/ACCOUNT-ACCESS.md)。 另提供“通用网关”模式：将授权账号送到另一台家庭网关及其 DNS，网关可运行其他代理软件。此模式不修改代理配置，HTTP/SOCKS 端口不能直接作为网关；未知本机透明代理需扩展适配器。

管理页提供 **VPN 专用上网**，支持 **OpenClash、Nikki、Momo**，自动识别唯一启用的代理。默认关闭；代理由管理员先安装并配置。开启后自动处理 VPN 入口、DNS、访问控制、防火墙和标准流量卸载。普通 LAN 设备不能借 N1 的网关、DNS 或代理端口上网；通过主路由的普通上网保持原有行为。升级 Nikki/Momo 或切换代理前先关闭本开关。

不开启隔离开关时，VPN 同样可以使用代理。管理页 0.6.3 修复 OpenWrt 25.12 启动事件未触发接入的问题：服务启动、重启或升级后自动接入 VPN 的动态接口和 DNS，保留普通 LAN 的代理设置。点击 **检查代理** 可查看 VPN 入口、实际 DNS/透明代理监听端口和 TUN 路由；识别到代理进程不等于 VPN 已接入。端口按运行规则读取，无需改成固定端口。

开关适用于已确认的 **N1 单网口旁路由**。关闭后恢复本功能改动的设置；后来添加的账号、修改的订阅等保留。服务操作失败或应用后管理页面无法重新确认访问，会尝试自动恢复。订阅、节点及分流规则不由本开关修改。详见 [开关说明](docs/VPN-ONLY-PROXY.md)。

管理页按 procd 服务归属识别代理，等待 DNS 规则和实际监听就绪。代理能力由统一登记表维护；PassWall、PassWall 2、HomeProxy、SSR Plus+ 目前仅提供检测与未适配提示。0.6.13 完整校验 DNS 与分流路由列表，合并等价路由，避免异常输入被截断接收及重复路由引起无效写入和重启。只读查询统一去重与取消，未保存表单保留原修订号；异常会话列表明确报错，无法确认账号撤销时回滚配置。恢复事务完整校验并保留异常现场。具体行为见[管理页说明](docs/SERVER-UI.md)，模块职责见[架构说明](docs/ARCHITECTURE.md)。

管理页将账号和在线列表统一为每页 50 条，支持搜索并保留页码。0.6.22 按记录复用当前页的行节点，单条变化仅重建该行，重排保留焦点；重复点击当前标签不再清空未保存输入。标签支持方向键和 Home/End，窄屏提供双列表签和局部滚动表格。系统维护可复制卸载命令。会话响应逐条解析，代理监听按块扫描，只保留必要结果。验证与资源测量边界见[验证记录](docs/VALIDATION.md)。

## 构建与发行

- [Windows 客户端工作流](https://github.com/sck03/ocserv-openwrt/actions/workflows/build-client.yml)：Linux 并行构建 x86/x64，Windows 运行界面、配置、认证及便携 EXE 启动回归，再生成发行版。`build_jobs=auto` 使用可用 CPU，`publish_release=false` 可只验证构建。
- [OpenWrt 服务端工作流](https://github.com/sck03/ocserv-openwrt/actions/workflows/build-server.yml)：并行构建全部六个目标。`sdk_version` 默认 `auto`，每次运行选择 25.12 系列最新稳定补丁版，也可指定具体 `25.12.x`。`build_jobs` 默认 `auto`，使用运行器全部可用 CPU 并行编译，也可手动填写任务数。
- [Android 客户端工作流](https://github.com/sck03/ocserv-openwrt/actions/workflows/build-android.yml)：基于固定版本 OpenTunnel，编译三个架构的 OpenConnect 核心和 APK；默认 debug，配置签名 Secrets 后可构建 release。
- [iOS 客户端工作流](https://github.com/sck03/ocserv-openwrt/actions/workflows/build-ios.yml)：原生应用与 Packet Tunnel 扩展，默认未签名编译归档，配置 Apple 证书和两个 Ad Hoc 描述文件后导出 IPA。使用及签名见[移动客户端说明](docs/MOBILE.md)。
- [macOS / Linux 桌面工作流](https://github.com/sck03/ocserv-openwrt/actions/workflows/build-desktop.yml)：macOS Universal 系统扩展编译，Linux 两种架构的原生构建、图形启动测试和 DEB 打包；使用方法见[桌面客户端说明](docs/DESKTOP.md)。
- Windows 交叉编译、服务端和 Android 使用 `ubuntu-26.04`，iOS 使用 `macos-15`。Actions/管理页脚本检查使用 Node.js 26。运行器系统版本与 N1 固件版本是不同概念。
- Windows 和服务端工作流均可填写 `release_version` 设置发行套装版本，留空使用北京时间日期和时分秒；标题始终显示真实构建时间。`publish_release=false` 可只构建，两端仅允许 main 发布。
- Windows 和服务端切换官方源码时只需填写版本号，自动获取/验证官方校验值；服务端最低 1.6.1，按全新安装配置。IPv6 变更及客户端影响见 [上游说明](docs/UPSTREAM-UPDATES.md)。
- Windows 和服务端手动工作流全部检查成功后发布独立 Pre-release；[Releases](https://github.com/sck03/ocserv-openwrt/releases) 附件长期保留，Actions artifacts 保留 7 天。移动端工作流目前仅上传 artifacts。
- 客户端下载附件包含应用、必要运行文件、许可资料和少量版本/校验信息。Windows 包不再附带完整 `WAN.md`，使用说明提供在线文档链接；`BUILDINFO.json` 不参与运行，但保留用于核对组件和构建来源。`licenses/` 和第三方声明属于发行许可资料，不能当作无用代码删除。对应源码单独放在 `corresponding-source`（Windows）或 `linux-source`、`macos-source`、`android-source`、`ios-source` 附件中；测试程序和报告单独上传，安装时无需下载。再分发时仍须提供匹配的对应源码和许可证。
- Linux DEB 使用系统 GTK、NetworkManager 和 OpenConnect 插件，包本身只有几十 KB 是正常的；首次安装所需依赖由 `apt` 下载。工作流检查真实 ELF、动态库依赖和安装内容，并在干净 Debian 13 / Ubuntu 26.04 环境验证两种架构的安装与启动。
- 服务端 artifact 为 `openwrt-25.12-<架构>`，各架构分别包含两个 APK、安装工具、源码、BUILDINFO 和 SHA256SUMS；ZIP 名称带架构和管理页版本。

## 资料

- [OpenWrt 多架构支持与安装](docs/OPENWRT.md)
- [N1 安装与首次配置](docs/OPENWRT-N1.md)
- [中文管理页](docs/SERVER-UI.md)
- [服务端一键卸载与重装](docs/UNINSTALL.md)
- [客户端证书与密码保存](docs/CLIENT.md)
- [macOS 与 Linux 桌面客户端](docs/DESKTOP.md)
- [域名、IPv6、DDNS 与公网部署](docs/WAN.md)
- [Android / iOS 构建、连接和签名](docs/MOBILE.md)
- [构建说明](docs/BUILD.md)
- [上游版本更新](docs/UPSTREAM-UPDATES.md)
- [验证记录与实机边界](docs/VALIDATION.md)
- [长期运行与资源稳定性](docs/LONG-RUNNING.md)
- [模块边界与维护约定](docs/ARCHITECTURE.md)
- [客户端增强建议与 GlobalProtect 参考](docs/CLIENT-ENHANCEMENTS.md)
- [第三方组件与许可证](THIRD-PARTY-NOTICES.md)

项目采用 GPL-3.0-or-later；第三方组件遵守各自许可证。编译、模拟事务和回环 TLS 测试不替代真实设备与网络验收。

本轮重构补齐 Windows 网络脚本输入校验、Linux 取消后的空激活回调收尾、Android 存储观察自动重试/手动重载及字节限额图标缓存。iOS 与 macOS 共用有界诊断读取，iOS 可导出不含连接凭据的 JSON。详情见平台说明和验证记录。

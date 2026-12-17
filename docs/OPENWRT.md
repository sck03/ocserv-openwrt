# OpenWrt 多架构服务端

服务端支持 OpenWrt 25.12.x、APK、firewall4 和 LuCI。生产套装包含 `ocserv`、C 后端 `lansyra-backend` 和 `luci-app-ocserv-easy` 三个 APK，管理 API 为 10。GitHub Actions 支持以下目标：

| OpenWrt target/subtarget | ZIP / APK 架构 | 常见设备类型 |
|---|---|---|
| armsr/armv8 | aarch64_generic | N1、通用 ARM64 |
| x86/64 | x86_64 | x86 软路由 |
| mediatek/filogic | aarch64_cortex-a53 | MediaTek Filogic 路由器 |
| ipq806x/generic | arm_cortex-a15_neon-vfpv4 | Qualcomm IPQ806x |
| ramips/mt7621 | mipsel_24kc | MediaTek MT7621 |
| ath79/generic | mips_24kc | Qualcomm Atheros ATH79 |

这是 SDK 编译目标支持，不代表所有型号均已实机验收。其他 target、OpenWrt 24.10/IPK 和其他 ABI 不在当前发行范围内。同为 ARM64 也应选择对应的软件包架构，不能只看 CPU 位数。

在设备运行 `ubus call system board`、`cat /etc/apk/arch` 和 `apk --print-arch`，核对固件版本、target 和软件包架构。安装器优先使用 `/etc/apk/arch`，不存在时才回退到 `apk --print-arch`；后者在部分 OPL 固件上只报告较笼统的 `aarch64` 别名。依赖必须来自当前固件的软件源，设备必须已有 `/dev/net/tun`；套装不携带内核模块。

N1 使用 Cortex-A53 CPU，但用户这套 OPL/Flippy 固件的软件包架构是 **`aarch64_generic`**，应下载 `openwrt-25.12-aarch64_generic`。这里的 `aarch64_cortex-a53` 套装由 **mediatek/filogic SDK** 构建，不是所有 A53 设备的通用安装包。通用 ARM64 编译的程序可以在 N1 的 A53 CPU 上运行；不要修改 `/etc/apk/arch` 或强制安装来绕过固件的包架构选择。

使用已核对 SHA-256 的对应架构生产 ZIP，完整解压到新目录并上传路由器。生产候选可来自 Actions；只读诊断构件不是安装套装。通过 LAN SSH 以 root 执行：

```sh
cd /tmp/lansyra
sh install.sh
```

脚本校验 `SHA256SUMS` 和 `APK-ARCHITECTURES`，再预演依赖安装并备份配置。依赖已满足时，使用 `--no-network` 预演并安装本地三包；缺少依赖才刷新软件源并预演联网安装。错架构或计划变更内核模块时停止。计划中的普通依赖应来自当前固件的可信软件源。备份位于 `/root/lansyra-before-install-*`，含私有材料，请限制访问并另存到管理电脑。

安装、账号 CLI、管理页、Guard 和卸载共用 `/var/run/ocserv-easy/lock` 的 POSIX 文件锁。套装的静态 `lansyra-maintenance` 在安装 C 后端之前就能使用，不需要安装 Lua、nixio 或系统 `timeout`。已有维护操作时稍后重试；不要删除锁文件。

### 原地升级、提交与回退

先用原版本关闭 VPN 专用上网并完成恢复，同时处理未提交的 UCI 和所有安装、普通配置或卸载事务。旧 Lua 恢复记录必须用原版本处理，不能直接删除或由 C 后端接管。安排无在线 VPN 用户的维护窗口。原地升级保留受支持的 UCI、账号、证书和设置，不等于迁移旧事务格式。

仅支持从完整的原生三包安装原地升级。将 `ocserv`、`lansyra-backend`、`luci-app-ocserv-easy` 与已装版本**完全匹配**的三个 APK 和 `SHA256SUMS` 放在独立目录。旧 Lua 两包版不支持直接升级，须先备份并按[原版本卸载](UNINSTALL.md)，再全新安装。

普通升级使用 `sh install.sh --rollback-dir /path/to/previous`。如需在提交前检查，用 `sh install.sh --stage-upgrade /path/to/previous`，从同一套装运行 `sh install.sh --commit-upgrade` 提交，或运行 `sh install.sh --recover` 离线回退。暂存期间不要修改配置或重启设备，管理写入会被拒绝。

停服前将回退资料写入 `/etc/ocserv/easy-upgrade-pending`（升级记录格式 2）。旧格式必须用创建记录的安装器恢复；首次网络初始化使用独立记录。升级失败会尝试离线恢复原 APK、运行和开机启用状态。回退失败或发现外部修改时保留现场，不要强制安装、删记录或覆盖备份。提交后原 APK 保存在安装前备份中。

### 首次网络初始化

首次网络初始化使用独立 UCI 候选文件，替换前在 `/etc/ocserv/easy-install-network` 保存前后版本。执行中断后，重跑同一完整套装会恢复未完成的事务，或收尾已验证的安装。若中断后管理员修改过防火墙，则保留现场和恢复记录并停止，避免覆盖后续修改；核对记录和安装前备份后再处理。旧安装器没有这份记录的遗留中断仍需手动核对，不能通过删除配置强行重跑。

首次安装默认允许 LAN 访问 TCP/UDP 10443，VPN 地址池为 10.77.0.0/24，配置 VPN 到 LAN 的转发与源 NAT。公网接入需按实际拓扑设置 WAN 防火墙、上级路由端口转发和 DNS。确认地址池不与现有网络冲突。添加账号、检查设置后再启动服务。

命令行管理账号可在同一完整套装目录执行 `sh add-user.sh employee01`。密码由 `ocpasswd` 交互读取，不进入命令行参数；输入完成后才取得维护锁，检查重复账号、待恢复事务和未应用的 UCI 修改，再用独立 UCI 临时目录提交。该脚本仅保存账号，需按其提示重启 ocserv 才会载入；需要立即更新账号且保留其他在线用户连接时，使用 LuCI 账号页。

VPN 专用上网支持 OpenClash、Nikki、Momo，仍只针对已确认的 N1 单网口旁路由拓扑，其他设备保持关闭；多架构编译不扩大实机验证范围。N1 专项说明见 [OPENWRT-N1.md](OPENWRT-N1.md)。

服务端工作流默认并行构建六个目标，且默认不发布；ARM64 验收模式只构建 `armsr/armv8`。每个生产 ZIP 有三个 APK、维护工具、源码、`BUILDINFO.json`、架构清单和校验值。构建检查最终 APK 的文件内容、ELF 架构和共享库依赖，拒绝随包分发 Lua 后端。发布另需全部任务成功并通过实机发布门禁。

## 初始化和默认值

新安装默认 TCP/UDP 10443、最大在线连接数 32、每账号 1 个连接、DPD 60 秒、地址池 10.77.0.0/24。UDP 端口留空表示跟随 TCP；自定义不同端口时管理页和防火墙同步使用实际值。

初始化会校验证书和私钥的公开公钥是否一致。现有证书缺失私钥、材料损坏或不匹配时停止并保留原文件，不自动旋转信任。若只有服务端证书缺失，且现有私钥和 CA 材料有效，可以用原私钥重新签发。自定义证书和私钥只检查，不生成替代品。

# 服务端卸载与重装

适用于 OpenWrt 25.12 APK 上的 Lansyra **C 后端**。通过**局域网 SSH** 以 root 执行；卸载会断开所有 VPN 连接，并删除 `/etc/ocserv` 下的账号材料与证书，以及 `/etc/config/ocserv` 中的账号和设置。管理页的**系统维护**只提供说明和复制命令，不会从网页发起卸载。

```sh
lansyra-uninstall --dry-run
lansyra-uninstall --yes
```

不带参数时须输入 `UNINSTALL`。`--dry-run` 只预演 APK 计划，不停服或修改配置。若仍在运行旧 Lua 版，请用**对应旧版套装**先处理恢复和卸载；不要用 C 套装接管旧恢复记录。原地迁移并保留账号/证书时，不要卸载，走[原地升级](OPENWRT.md#原地升级提交与回退)。

## 卸载范围

1. 先通过当前版本关闭 VPN 专用上网并完成事务恢复。工具拒绝未提交的 UCI 修改，以及未完成的安装、升级、设置或 Guard 事务。
2. 获取共享管理锁，在 `/root/lansyra-before-uninstall-*` 保存配置、证书和独立重试入口。重试入口包含 `uninstall.sh` 与静态 `lansyra-maintenance`；不依赖已删除的 APK、Lua/nixio 或系统 `timeout`。
3. C 后端先生成防火墙与代理候选。只清理受管防火墙段、账号访问规则、仍属本项目的 flow offloading/代理配置和内核会话状态；保留外部修改。停止并确认 `ocserv` 和后台服务不再运行，原子替换候选并重载受影响的服务。`active with no instances` 不表示进程在运行。
4. 删除 `ocserv`、`lansyra-backend`、`luci-app-ocserv-easy` 及已安装的原版 ocserv 页面和中文翻译包。不联网强制删除依赖；APK 仅按自身依赖关系清理。
5. 确认 APK 已删除后再清除账号、证书、派生配置、缓存和路由授权资料；保留共享锁 inode、安装/卸载备份、代理软件及订阅、外部证书和管理员规则。自建 WAN 入口、上级端口转发或 DDNS 另行处理。

彻底重装：确认卸载成功后解压完整新套装，执行 `sh install.sh`；重新创建账号，核对新的服务端指纹并分发连接配置。

## 中断与重试

- `/etc/lansyra-uninstall` 存放候选前后版本。网络变更未提交时失败会尝试恢复；已提交后重试继续完成 APK 和数据清理，不重新加回网络规则。后续管理员修改与记录不符时停止，不覆盖现场。中止后 VPN 可能保持停止，不能只凭网页可打开判断恢复完成。
- 如果命令已随 APK 删除，用终端打印的实际备份目录执行 `sh /root/lansyra-before-uninstall-实际后缀/uninstall.sh --yes`，也可使用同版完整套装的 `sh uninstall.sh --yes`。不要单独复制脚本，或手动删除事务目录来绕过核对。
- 只有退出码为 0 并显示“卸载完成”或经重复检查确认“已卸载”，才算完成。`Purging … OK` 可能仅是 `--simulate` 的输出。安装器会拒绝有未完成卸载记录的设备。

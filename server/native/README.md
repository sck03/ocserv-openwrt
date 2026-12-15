# OpenWrt C 后端（管理 API 10）

生产配方由 `lansyra-backend`、`ocserv` 与 `luci-app-ocserv-easy` 三个 APK 组成。管理页保留原 JS/CSS 和导航；ucode 只负责认证、ACL、CSRF、HTTP 对端与数据传输。账号、设置、证书、运行时授权、代理联动、Guard 及事务均由 C 负责。仓库已移除旧 Lua 实现；不接管旧版未完成的恢复事务。

| 边界 | C 模块与职责 |
|---|---|
| 纯策略 | `policy.h`、`settings*`、`accounts`、`address`、`render`、`*_policy`：验证及规范化设置，计算带宽和变更影响，渲染候选。纯策略不执行外部命令。 |
| 系统适配 | `storage`、`lease`、`process`、`bus`：有界文件 IO、原子替换、POSIX 记录锁、带输出上限的进程执行和有时限的 libubus 访问。`config` 通过 libuci 导入到独立上下文，`snapshot` 将修订号与文件内容绑定。 |
| 管理访问 | `rpc_dispatch`、`rpc_local` 和 `backend_main`：只接受 root 通过已经解链的本机描述符传来的请求。权限由已认证 LuCI 会话给定；Guard 对端只取实际 `REMOTE_ADDR`，无公开自定义 ubus 方法接受它。`read_model` 分别投影基础配置、状态、在线列表、信任能力和诊断；root CLI `diagnose` 只输出健康元数据。 |
| 长操作 | `operation` 管理 procd 工作者与有界会话回执，重复 ID 不重放。`management`、`account_action`、`account_cli` 和 `settings_action` 共用租约、修订检查及持久日志。未知结果保留并查询，不自动重复提交。 |
| VPN 运行 | `runtime` 验证并发布派生配置；`access_runtime`、`session_store` 和 `route_runtime` 管理 nft 授权和路由所有权。`occtl` 逐条读取会话，`online` 维护独立的摘要与列表缓存；两者共享失效代次及内容版本，常规轮询命中时不读取列表。 |
| 代理联动 | `proxy_config` 处理 ACL、DNS 和模板所有权；`proxy_runtime` 按实际 procd、nft、socket 和路由证据诊断；`proxy_lifecycle` 根据 procd 事件合并同步，不处理订阅。 |
| 证书与导出 | `certificate_material` 提供启动与分发共用的有界证书读取。`certificate`、`profile`、`distribution` 检查配对、SPKI、证书链、用途和主机名；只导出公开信任材料，`.vpn` 保持 Version 1。 |
| Guard | `guard_preflight`、`guard_plan`、`guard_checks` 分别识别拓扑、生成候选和验证。`fw4 check` 在隔离的挂载命名空间检查候选，失败不改生产文件。`guard_state`、`guard_worker`、`guard_files`、`guard_nft` 和 `guard_services` 记录所有权并恢复；`guard_watch` 独立维护确认时限，`guard_log` 只保留 24 小时内最多 256 条事件。旧 Lua 记录不接管。 |
| 安装与卸载 | 静态 `lansyra-maintenance` 复用租约、进程时限、真实 procd 实例判断和原子替换，APK 删除后仍可恢复。`maintenance_network` 生成受管网络候选；外层 shell 仅编排软件包和服务事务。见 [OpenWrt 安装与回退](../../docs/OPENWRT.md)及[卸载](../../docs/UNINSTALL.md)。 |

`read_model` 对配置、状态和诊断使用相同的维护标志。普通事务待恢复不等于安装、升级或卸载中的写入限制。Guard 只在待确认时返回 `remaining_seconds`，持久记录仍保存设备截止时间；日志响应同时提供保留时长和条数上限。字段含义见[管理接口](../../docs/CONNECTION-PROFILE.md#管理接口)。

设置预检复用本次校验得到的容量、带宽及网络变更计划，确认提交时仍按当前快照重新校验。服务设置和客户端导出共用地址规范化入口，DNS 校验直接接收已解析的主机。账号变更可把已校验的密码文件交给调用方写入并释放，不放进响应对象。文件提交显式传入前后快照；这些临时结果不在不同请求间共享。

隔离记录要求 `nft_owner`，受管代理原值要求 `before_format`，均不尝试猜测旧格式。安装器只接受完整原生三包的原地升级，升级记录格式为 2。旧事务须在升级前用原版工具完成，详见[升级流程](../../docs/OPENWRT.md#原地升级提交与回退)。

请求和恢复记录拒绝重复键（含转义后相等的键）、非法 UTF-8、null 和超深嵌套。`occtl` 行适配器只丢弃顶层 `Routes` 显示字段：上游 1.6.1 在默认路由时输出两次此键，在线列表和撤权都不使用它；会话身份及其他字段仍严格校验。`J *` 返回值默认归调用者，`member()` 返回借用引用。配置变动前先持久化，恢复只替换仍匹配本次候选的内容；管理员后续更改不自动覆盖。锁只保护遵守同一约定的进程，不让多个文件替换变成一个原子动作。

## 验证

Linux 安装 C 编译器、CMake、Ninja、pkg-config、json-c/GnuTLS/libcrypt 开发包、OpenSSL CLI 与 Python，运行 `sh scripts/test-native-server.sh`。CI 按 `dependencies.json` 验证 json-c 0.18/0.19、UCI/ubus 依赖和 ASan/UBSan；`tests/server_native_policy_contract.json` 保存迁移时经过新旧实现对照的行为用例，不再运行旧实现。0.18 在 signed-char 平台的非 ASCII 解析边界由独立语法/Unicode 校验兜底，不放宽非法 JSON。其他验证入口见[构建说明](../../docs/BUILD.md#验证)。

生产构建解包审计实际 APK，拒绝 Lua 后端载荷和动态链接的安装前维护工具。构建或夹具通过不代表实机已通过；以[验证记录](../../docs/VALIDATION.md)为准。发布默认关闭，完整设备验收前不设置 `SERVER_NATIVE_MIGRATION_ACCEPTED`。

## OpenWrt 只读诊断包

手动工作流的 `native_check_only=true` 单独生成诊断构件，不生成生产套装或发布 Release。也可在匹配固件的全新 25.12 APK SDK 上运行：

```sh
bash server/tools/build-ocserv.sh /path/to/sdk --native-check-only
python3 scripts/package-server.py /path/to/sdk --native-check
```

结果在 `dist/native-check/<architecture>/`。从最终 APK 提取到临时目录后，核对 ELF 大小和 SHA-256，再运行 `--version` 与 `--check`；只读取配置修订、ocserv 版本和证书能力，不写配置、不安装 APK 或重启服务。完整步骤见[实机验收](../../docs/ROUTER-TESTING.md)。

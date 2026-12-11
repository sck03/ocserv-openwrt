# 服务端原生模块

**迁移状态：进行中。** 当前生产包仍使用原 Lua 入口，C 后端尚未接入生产 JSON-RPC；原生包配方、安装流程和实机验收未完成。不能将这些模块的测试结果视为整套迁移已完成；生产迁移与实机验收完成前不发布 Release。服务端发布工作流默认关闭发布，且只有仓库变量 `SERVER_NATIVE_MIGRATION_ACCEPTED=true` 时才能发布；该变量须在迁移与实机验收通过后才可设置。

- policy.h 与纯策略实现：账号、设置、地址池、容量、带宽、运行配置和网络规则。无系统写入。
- system.h、storage.c、lease.c、process.c：有界 IO、持久原子替换、POSIX 记录锁、单调时钟超时与进程组清理。
- journal.c：写入前记录恢复信息、所有文件预检、外部修改冲突检查、服务恢复完成前保留日志。
- config.c：直接使用 libuci，将读取的配置导入私有内存上下文，导出候选内容。不会调用 uci commit 修改系统配置。
- snapshot.c：将修订号、导入的配置和原始文件绑定到同一快照，拒绝读取过程中的外部修改。
- network_config.c：防火墙 section 所有权与流量卸载原值恢复；保留外部修改。
- proxy_config.c：OpenClash/Nikki/Momo 的 ACL、DNS、模板和 section 顺序。恢复字段采用非空编码，避免 libuci 删除空字符串选项后丢失原值。
- occtl.c：逐条消费在线会话，限制单条记录和整体命令输出，不保留完整原始响应。
- session_store.c：会话所有权、共享绑定索引、脏标记恢复和容量限制；正常连接/断开不扫描全部会话。撤销网络授权成功后才删除所有权。
- route_policy.c、route_runtime.c：保留表/优先级冲突检查、逐条操作自身路由、先关闭会话授权再调整路由。故障注入验证部分添加失败后的恢复，以及检测到外部路由时停止清理。
- bus.c、access_runtime.c：通过 libubus 读取网络拓扑，并以有界子进程隔离可能阻塞的同步调用；账号连接钩子先持久化所有权再添加 nft 授权，撤销失败时保留会话记录。启动/停止路径按 nft table 实际存在状态处理，不能把任意命令失败误判为“表不存在”。
- runtime.c：从一致快照渲染并预检 ocserv 配置，启动前校验源配置未变，再以原子文件替换发布派生密码与运行配置；部分写入失败时只恢复仍等于本次候选值的文件。
- service.c：通过 PID 文件与进程可执行文件确认 ocserv 状态，限定服务名和动作白名单，并为初始化、重启与状态等待设置明确超时。
- proxy_runtime.c：`proxy-status` 按实际 procd 实例、nft 入口与链、TCP/UDP 监听及 TUN 路由表投影诊断，不读取订阅或探测外网。单次诊断对每张 proc 网络表最多流读 4 MiB，只保留目标端口；表无法完整读取时不把未知监听状态显示为未监听。通用网关模式不会探测本地代理进程。
- transaction.c：保留 easy-backup 快照，并以持久 journal 记录原子文件替换；先完整检查所有恢复目标，再按服务、访问授权、防火墙和代理依赖顺序恢复，任一步失败都保留恢复记录。
- online.c：在线会话按 TTL 缓存，使用持久 generation 令牌跨进程失效、独立锁合并并发刷新；缓存 IO 失败退回实时查询，内容版本只在展示数据变化时更新。
- settings_impact.c：纯设置变更分类，统一判断服务重启、防火墙重载、账户授权重建和下次启动影响，避免计划与应用使用不同的重启决策。
- settings_action.c：实现原生 settings/settings_plan 管理流程、兼容 Lua 的影响确认 token、证书与运行配置预检，以及 UCI/防火墙/代理联动事务；尚未接入生产 JSON-RPC，也未实机验收。
- account_action.c：实现账号保存/删除、SHA-512 crypt 密码派生、保留未修改的畸形 UCI 记录、同步派生密码文件与账户策略 profile，并对在线撤销/会话终止使用同一持久事务 journal。使用平台 `crypt_r`（若提供），否则在 `crypt` 调用周围加互斥锁；密码和盐临时缓冲区在派生后清零。生产入口仍为 Lua。
- operation.c：同一时刻只允许一个后台任务，回执按已认证会话隔离，重复提交不重放。只允许设置、初始化证书和服务操作；按字段投影队列内容，拒绝嵌套的任意数据，不写入账号密码。工作进程先持久化领取状态并移除请求再执行；排队超时或 PID/启动时间不符显示为已中断。最多保留 32 条已归档回执，TTL 30 分钟；不读取或覆盖旧 Lua 回执。
- certificate.c、profile.c、distribution.c：直接使用 GnuTLS 校验证书私钥匹配、SPKI pin、CA 链、TLS 服务端用途和主机名；导出 CA 前拒绝非证书数据，导出前复核证书快照。保持 `.vpn` 版本 1、原平台选项和文件名。无 Lua 或子进程依赖的证书校验，不影响客户端程序。
- management.c：管理动作共用租约、恢复日志、修订校验和 UCI 暂存冲突检查。Guard 状态存在时拒绝原生设置变更。服务操作保留停止/重启确认，只有在开始执行前未取得租约的 `busy` 允许后台重试。
- rpc_dispatch.c、rpc_local.c、backend_main.c：新增未部署的管理入口。调度层按经认证的会话与角色区分只读、写入、设置和 Guard 权限，后台回执不采用请求中的会话标识。LuCI 候选适配器复用原菜单路径、认证、POST token 与前端模块；仅通过 root 创建并立即解链的文件描述符传入 JSON，Guard 地址只取实际连接的 REMOTE_ADDR。生产包暂未安装这个入口，也没有公开的自定义 ubus 方法。
- read_model.c：独立投影保存设置与账号、在线概要/明细、证书能力、代理诊断和已保存的 Guard 状态；只把 UI 所需字段放入响应，不返回密码哈希，缺少经认证的权限上下文时默认为只读。APK 版本从本地元数据有界流读。这些接口未替换生产 Lua。
- guard_state.c、guard_ownership.c：验证并投影 Guard v5 状态；损坏日志报告需要恢复，不覆盖原件。确认要求有效期限、原管理员 IPv4 和一次性令牌；读接口只有在已验证相应权限且可信 HTTP 对端与原管理员一致时才返回令牌。恢复比较原始快照、已应用值和当前值，保留其他编辑器的更改。
- guard_preflight.c：按需读取 Guard 可用性。一次 netifd 快照验证 LAN/WAN，区分 WAN 不存在与查询失败；检查管理端地址、代理模式、端口冲突、硬件加速旁路及 VPN 地址池。浏览器请求字段不能补填管理端地址。该模块只读，仍未接生产管理入口。
- guard_plan.c：在内存生成 Guard 防火墙、VPN 与受管代理的候选修改，沿用原 nft 模板；按选项记录并保留未接管的设置，不写 UCI、不运行命令。Linux 回归用实际模板和隔离的 libuci 游标验证计划、应用投影及回退。
- guard_checks.c：在私有临时目录构建候选 ocserv 配置和密码文件，调用 `ocserv --test-config` 及 `nft -c`。`fw4 check` 仅在独立且关闭挂载传播的命名空间内读取候选防火墙配置；若设备不支持隔离则拒绝应用，不退回到写生产文件后检查。工作进程在进入 `applying` 之前完成此类预检，预检失败不执行应用或服务恢复回调。真实固件上的命名空间预检与生产回调接线仍待验收。
- guard_services.c：按防火墙、受影响的 DNS、选中的代理、原先运行的 ocserv 的顺序恢复运行态。设置有界等待，检查服务真正就绪而非只看 init 脚本退出码；开机恢复跳过运行态操作。
- guard_nft.c、guard_runtime.c：原生 Guard 的平台适配在共享管理租约下重新核对计划，先持久化事务再以独占创建占用 nft 表。重载后检查表的事务标记与基础 hook；恢复只删除与标记匹配的内核句柄，不按名称删除外部表。规则文件先于应用时的 UCI include 发布，恢复时顺序相反。旧 Lua 状态可读但原生驱动不接管，升级前须用旧后端完成恢复。
- guard_worker.c、guard_files.c：在管理租约下先持久化状态，再执行受管文件计划。提交前核对快照，每个文件独立原子替换；不把多个文件视为一次原子写入，也不承诺锁外编辑器与替换之间没有竞态。回退时，没有外部更改的 UCI 候选按原始字节恢复，保留注释和匿名段；文件已被外部修改时，不以位置和内容计算出的 `cfg…` 编号认领匿名段，将有歧义的条目计入保留数。部分失败后丢弃旧计划，从日志和当前值重建回退，成功后才移除活动日志。回退失败留待显式重试或开机恢复，不在普通工作进程唤醒时反复重启服务。
- guard_watch.c、guard_log.c：候选 procd 进程通过 inotify 响应事务文件变化，独立于页面维护未确认时限，开机入口先恢复未完成事务。仅在监督进程实际运行时接受新的隔离请求。原生日志仅保留 24 小时内最多 256 条受控事件，不返回命令文本或原始数据。候选 procd 脚本与 LuCI 适配均位于 `native/root/`，**当前生产配方不安装它们**；代理启动联动及安装、升级、卸载仍需接线。Linux 验证另用独立网络命名空间运行 nft 所有权检查，不能替代 OpenWrt 上的 fw4 与代理联动验收。

Linux 验证：安装 C 编译器、CMake、Ninja、pkg-config、json-c/GnuTLS/libcrypt 开发包、OpenSSL 命令行和 Python lupa，运行 `sh scripts/test-native-server.sh`。脚本按 dependencies.json 构建正式版 json-c 和匹配稳定 SDK 的 libubox/libuci/libubus，再运行 AddressSanitizer、UndefinedBehaviorSanitizer、真实 POSIX/libuci 测试（含账号动作故障回滚）及迁移期间的 Lua/C 契约对照。自动回归与手动服务端编译共用同一个验证工作流；六架构打包必须等待它通过。

依赖核查日期为 2026-12-09。按项目要求，json-c 的最低版本为 0.18；CI 同时验证 SDK 配套的正式版 0.18 和上游正式稳定版 0.19，不使用开发分支。0.18 的 STRICT 模式在 signed-char 平台误判非 ASCII 字节，因此项目入口先独立验证完整 JSON 语法、Unicode、重复键，再交给 json-c 解码；不会为了处理中文而放开注释、非法转义或非标准数字。生产包可以继续链接 SDK 的系统 json-c，无需单独替换系统库。libuci/libubox/libubus 使用稳定 SDK 对应的提交和 ABI，不追踪主分支。dependencies.json 是原生验证锁定文件，不能据此声称当前 Lua 生产包已经完成迁移。可以给测试脚本传入 0.18 或 0.19 选择依赖版本。

JSON 入口拒绝重复键（含转义后同名键）、超深嵌套、空字符键、无效 UTF-8；业务与恢复记录还拒绝 null。所有返回的 J 指针默认归调用者所有，member() 返回借用引用。

## OpenWrt 只读诊断包

手动服务端工作流可选择 `native_check_only=true`，输出独立的 `native-check-*` 构件；此模式不生成生产套装，也不能发布 Release。若在 Linux 本机构建，在全新且匹配目标固件的 25.12 APK SDK 上运行：

```sh
bash server/tools/build-ocserv.sh /path/to/sdk --native-check-only
python3 scripts/package-server.py /path/to/sdk --native-check
```

输出在 `dist/native-check/<architecture>/`，含 APK、ELF 依赖核查、源码和 SHA256。打包脚本用 SDK 自带的宿主 `apk extract` 审计最终 APK，只允许诊断 ELF 和 OpenWrt 生成的本包文件索引；`BUILDINFO.json` 的 `binary_bytes` 和 `binary_sha256` 来自解包后的 ELF，而不是裁剪前的暂存目录。先核对校验和、固件架构和共享库 ABI。仅在测试设备上提取该 APK 的 `usr/libexec/lansyra-native-check` 到 `/tmp` 并运行 `--version` 和 `--check`；后者需 root 仅读出当前配置修订、ocserv 版本和证书能力，不写入 UCI、不输出密码/密钥、不注册 RPC、不重启任何服务。此 APK **不进入**生产 `install.sh`，不是升级包。

最终入口仍需静态管理界面、受 rpcd 会话与 ACL 保护的 JSON-RPC，以及独立工作进程，避免长操作阻塞全局 rpcd 事件循环。Guard 地址只能由经过认证的 HTTP 边界从连接对端取得，并通过只有本机受信任进程能调用的接口传递；普通 JSON-RPC 请求参数和转发头不可提供或覆盖该值。若连接对端不可验证，应禁用相应操作。Guard 恢复、生产安装/卸载切换和实机端到端验收完成前保留旧实现，不删除仍在使用的 Lua、UCI 或恢复资料。

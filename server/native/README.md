# 服务端原生模块

此目录承载正在迁移的 C 后端。当前生产包仍使用原 Lua 入口，不能将这些模块的测试结果视为整套迁移已完成。

- policy.h 与纯策略实现：账号、设置、地址池、容量、带宽、运行配置和网络规则。无系统写入。
- system.h、storage.c、lease.c、process.c：有界 IO、持久原子替换、POSIX 记录锁、单调时钟超时与进程组清理。
- journal.c：写入前记录恢复信息、所有文件预检、外部修改冲突检查、服务恢复完成前保留日志。
- config.c：直接使用 libuci，将读取的配置导入私有内存上下文，导出候选内容。不会调用 uci commit 修改系统配置。
- occtl.c：逐条消费在线会话，限制单条记录和整体命令输出，不保留完整原始响应。

Linux 验证：安装 C 编译器、CMake、Ninja、pkg-config、json-c 开发包和 Python lupa，运行 sh scripts/test-native-server.sh。脚本将固定提交的 libubox/libuci 构建到 build/，再运行 AddressSanitizer、UndefinedBehaviorSanitizer、真实 POSIX 系统测试及迁移期间的 Lua/C 契约对照。生产交叉编译必须使用目标 OpenWrt SDK 的库。

JSON 入口拒绝重复键（含转义后同名键）、超深嵌套、空字符键、无效 UTF-8；业务与恢复记录还拒绝 null。所有返回的 J 指针默认归调用者所有，member() 返回借用引用。

最终接入采用静态管理界面、受 rpcd 会话与 ACL 保护的 JSON-RPC，以及常驻原生业务模块。长操作需要独立后台任务和有界回执，不能阻塞全局 rpcd 事件循环。完整替换、包验证和实机验收之前保留旧实现作为行为对照。

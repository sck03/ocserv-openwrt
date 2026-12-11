# 2026-12 重构与维护边界

下文记录 C 迁移前的 12 月重构。现行生产包使用 [C 后端和管理 API 10](../server/native/README.md)，实机范围以[验证记录](VALIDATION.md)为准。

## 版本与传输

服务端升级到 ocserv 1.6.1-r5，管理页 0.17.0-r1；管理 API 为 9，服务设置契约为 7。默认构建和最低支持版本都更新为 1.6.1，不提供旧应用或旧数据库迁移层。归档通过固定官方主密钥的分离签名验证，锁定 SHA-256 为
a4d9952852e6db7b2607af9187d34ce5559a4bf21873826a876a1c71ba6fa2af。

高级设置新增 UCI 字段 `listen_mptcp`，渲染为 `listen-mptcp = true/false`，默认关闭；校验、应用影响计划和前端共用同一字段。启用后仍使用原 TCP 端口，保存会按现有流程重启活动 VPN。Linux 内核能力只在读取完整设置时读取，不增加轮询、子进程或常驻状态。内核 enabled 表示允许使用，不表示任一连接已协商多路径。不支持或内核禁用时 ocserv 回退 TCP。DTLS/UDP 不受该选项影响；客户端和路径管理器须另行支持。当前内嵌 OpenConnect 不自动启用 MPTCP。

## 客户端边界

- OpenConnect 继续使用固定归档与小型补丁集；完整对应源码进入发行源码包，不把上游源码和构建缓存复制进主仓库。共享补丁禁用默认外部浏览器，并初始化命令管道写端为 -1；应用必须显式提供浏览器处理回调才能启用相关流程。
- Android `TunnelAuthentication` 负责表单适配，`AuthenticationPolicy` 独立处理次数、空表单和一次性密码规则。验证码不缓存为主密码；提示与错误表单需要确认；合法成功/隐藏字段中间步骤保留；超过 64 步、256 项或重复无意义空表单拒绝继续。
- Apple `CredentialOriginPolicy` 统一来源与编辑意图；主机或端口改变时清除继承值，路径变化保留；本次明确输入保留。iOS 输入绑定在持久化新地址前执行清除，macOS 在保存事务前执行。
- Linux 使用系统 NetworkManager/OpenConnect；诊断按需报告本机 OpenConnect 库版本并说明补丁归属，不宣称系统组件已经包含本项目共享补丁。

## 保留的架构与验证范围

配置编辑、持久化和连接生命周期分别保持明确的入口：

- LuCI `backend` 编排管理用例；`state_reader` 负责一致快照和查询投影，`service_runtime` 负责服务观察、等待与命令，`service_transaction` 负责备份、提交与运行中恢复。`configuration` 继续拥有持久日志和候选文件，恢复仍在同一管理租约内执行。
- Windows `application` 保留窗口生命周期和事件接线，`application_commands` 集中用户命令，`connection_presentation` 从值快照生成显示文案；已有 `ConnectionController` 和 `PreferencesWriter` 继续独立持有连接与异步写入。
- Linux `profile_editor` 负责配置输入，`profile_repository` 负责 NetworkManager 的异步提交、删除及导入证书保留；主窗口只在完成回调中更新选择与显示。失败提交不会修改缓存的远端配置。
- macOS `ProfileEditingState` 持有草稿和本次输入意图，`ProfileRepository.save` 在串行 actor 内读取当前配置、归一化来源并提交凭据；`DesktopVPN` 编排连接和系统扩展。
- Android `ProfileEditor` 持有草稿、DNS 文本、校验、保存基线和操作状态；页面只保留显示、文件选择和导航。提交捕获不可变输入，拒绝重叠操作，失败保留草稿，迟到的保存或证书遗忘结果不覆盖新输入。

2026-12-08 修复回执存储失败、预览与写操作交错、无名称账号阻断及下载预算不足。设置预览复用查询槽，下载和弹窗各自管理释放，页面仅协调生命周期。Windows 0.9.3 降低后台兜底轮询频率；Android 等待旧 worker 的分支已经调用前台过渡，本次保留并由现有生命周期回归验证。

GitHub 服务端工作流默认 ocserv 1.6.1；留空从包配方读取相同版本和锁定摘要。回归检查工作流、配方、空输入解析一致且拒绝 1.6.0。2026-12-09 修复异常账号隔离、跨标签草稿、Android 传输状态和 Linux 来源凭据清理，精简高频读取依赖；包修订为 r5，管理页 0.17.0-r1，管理 API 9，设置契约仍为 7。

保留事务恢复、代理适配器、独立查询槽、有界会话缓存和分页行复用。这些已有性能边界不需要为了减少行数而拆除。Android WakeLock、PMTU、kTLS 与设备网络切换的改动需要独立复现和真机证据。上游问题按平台、复现和补丁测试逐项维护，不批量宣称所有 issue 已修复。

详细测试、设备部署和清理计量见 `VALIDATION.md`。构建或单元测试通过不代表 iOS/macOS 签名设备、Android 耗电或独立公网多路径验证通过。

## 实机发现的 ocserv 接入恢复问题

ocserv 1.6.1 的连接速率暂停和容量暂停共用 resume_accept_cb，但恢复条件使用 max_clients 的 90%。在本构建关闭 sock-diag、启用默认速率限制时，64 的配置在 57 个在线连接后不再恢复监听；两次 N1 阶梯实测重现，单独连接同一个传输地址成功。020-admission-resume.patch 改为有空位就恢复，继续在满额时暂停 TCP 接入，并让已存在的 UDP/DTLS 转发跳过 TCP 接入节流。

补丁不提高管理员配置的最大值，不取消连接速率限制。回归应用补丁后编译实际上游恢复函数和监听尾部控制代码，遍历 1–4096 上限、满额保持暂停、释放一位恢复、无限模式和满额 DTLS 监听，共 12289 条断言。正式包修订为 r4。

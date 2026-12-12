# 构建与发布

## GitHub Actions

使用 Actions 中的 **手动构建 Windows 客户端** 或 **手动构建 ocserv 服务端与中文管理页**，选择分支后手动运行。客户端在 Ubuntu 26.04 交叉编译，在 Windows Server 2022 原生回归；服务端使用 Ubuntu 26.04。没有 push、pull_request 或定时触发器。

| 客户端参数 | 默认值 | 用途 |
|---|---|---|
| release_version | 空 | 发行套装版本，例如 0.5.1 或 v0.5.1-rc.1；留空使用北京时间日期和时分秒 |
| openconnect_version | 9.21 | 官方协议核心版本，自动验证官方签名并计算 SHA-256 |
| build_jobs | auto | 使用全部可用 CPU，也可指定正整数 |
| publish_release | true | 检查成功后发布 Pre-release，仅 main 生效 |

客户端流程为：参数和脚本检查 → x64/x86 编译及 PE 审计 → Windows 配置、界面、回环认证和便携 EXE 启动回归 → 与对应源码一同发布。源码归档与静态依赖有缓存；源码、配方、编译器或补丁变化时重建。artifact 保留 7 天。

Actions 使用官方 checkout、cache、setup-node、setup-python、upload-artifact 和 download-artifact。JavaScript 检查用 Node.js 26，Windows 测试用 Python 3.14；用户运行客户端无需这些工具。

macOS / Linux 桌面工作流的 `platform` 可选 `all`（默认）、`linux` 或 `macos`。Linux 修改可只执行双架构编译、认证 IPC 回归与四组安装启动验证，减少无关平台的构建资源消耗。

服务端提供 `release_version` 与 `publish_release`。发布默认关闭，仅 main 和实机验收门禁通过后才可启用。`build_jobs=auto` 使用可用 CPU。`sdk_version=auto` 在参数阶段解析 25.12 系列稳定补丁版，全部目标统一使用解析值。生产 SDK 构建 `ocserv`、`lansyra-backend` 和 `luci-app-ocserv-easy`；`arm64_acceptance_only=true` 只构建 ARM64 生产候选。另可用 `native_check_only=true` 构建独立[只读诊断 APK](../server/native/README.md#openwrt-只读诊断包)，不能安装验收或发布。

服务端的 `ocserv_version` 默认 `1.6.1`。Windows 客户端的 `openconnect_version` 默认 `9.21`。切换正式版本时，两者均使用固定官方主密钥验证归档的分离签名，再计算 SHA-256；默认版本复用仓库已验证的锁定值。验证任务只解析一次，编译和对应源码任务使用同一摘要，下载时仍验证摘要。ocserv 使用 `.sig`，OpenConnect 使用 `.asc`，无需依赖不存在的 `.sha256sum`。

服务端按 SDK 版本、目标及解析配方缓存下载归档，每次取用仍校验官方 SHA-256；解压和构建继续使用独立干净目录。Windows 构建在耗时编译前检查 Python 版本及认证测试依赖，缺失时给出安装命令。

`release_version` 是发行套装版本，用于 Release 标题、标签、ZIP 名称和 BUILDINFO；不改写源码中的客户端程序版本、ocserv 上游版本或 APK 版本。版本号允许 2–4 段数字、可选 v 前缀及预发布后缀，最长 64 字符。构建时间由参数检查任务生成一次，以 UTC 保存、北京时间显示，x86/x64、源码包和发布页保持一致。

## 客户端结构

根 CMakeLists.txt 统一维护 Windows 产品名和版本，生成 C++/RC 共用版本头及程序清单，再调用 client/CMakeLists.txt。界面、协议标识、EXE 属性和发行元数据使用同一版本。Release 使用 `-Os`、函数/数据独立节和链接清理，移除未使用代码。

Linux Release 在工具链支持时启用链接时优化；Windows 保留 `-Os` 和链接节清理，Apple 扩展启用未引用代码裁剪。Android 发布构建沿用 R8 与资源裁剪。打包验证直接检查实际 EXE、DEB、APK 和 Apple 应用的名称；macOS ZIP 版本从已编译应用的 Info.plist 读取。

| 文件 | 职责 |
|---|---|
| client/application.*、main.cpp | 主窗口、配置列表、菜单、托盘和生命周期 |
| client/ui.*、dialogs.cpp | Win32 控件、配置/认证弹窗和日志 |
| client/storage_operation.cpp | 配置操作的后台执行、消息循环和单次操作归属 |
| client/profile.*、platform.* | 便携配置、DPAPI、地址与公共证书解析 |
| client/preferences_writer.* | 偏好后台去抖、最新状态合并、退出刷新和有界结果回传 |
| client/session.*、certificates.cpp | 官方核心回调、认证、Windows 证书链与系统证书 |
| client/network_policy.* | IPv4 全隧道识别、WFP 动态 IPv6 防绕行策略 |
| client/vendor/、patches/ | JSON、上游网络脚本、许可证和核心补丁 |
| client/tests/ | 配置、界面、认证和网络脚本回归 |
| scripts/build-dependencies.sh | Linux/MSYS2 共用静态依赖配方 |

跨平台的模块职责、数据上限、上游适配和生命周期约束见[模块边界与维护约定](ARCHITECTURE.md)。Android 的纯策略和配置编解码通过 JUnit 验证，精确源适配与存储运行层分开维护。

版本和 SHA-256 集中在 scripts/sources.json。静态组件：OpenConnect 9.21、GnuTLS 3.8.13、GMP 6.3.0、Nettle 4.0、stoken 0.93、libxml2 2.15.4、zlib 1.4。驱动为未修改的官方 Wintun 0.14.1。支持软件令牌、Windows 系统证书；PKCS#11、TPM、浏览器 SSO 未启用。

上游及补丁说明见 [client/UPSTREAM.md](../client/UPSTREAM.md)。

## Linux 交叉编译

使用 Ubuntu 26.04 或相同的 MSVCRT MinGW 工具链：

~~~sh
sudo apt-get install build-essential cmake ninja-build perl pkg-config autoconf automake \
  libtool gettext gcc-mingw-w64-x86-64-posix g++-mingw-w64-x86-64-posix \
  gcc-mingw-w64-i686-posix g++-mingw-w64-i686-posix mingw-w64-common patch xz-utils python3
BUILD_JOBS=auto bash scripts/build-client-linux.sh x64
BUILD_JOBS=auto bash scripts/build-client-linux.sh x86
python3 scripts/package-source.py
~~~

CMake 需要 3.24+，Python 需要 3.11+。构建目录为 build/client/<arch>，依赖为 .deps/<arch>，输出在 dist/。Linux 不执行 Windows EXE。手动分开打包时可先 `export RELEASE_VERSION=0.5.1 BUILD_TIMESTAMP="$(date -u +%Y-%m-%dT%H:%M:%SZ)"`，让各包使用同一份构建信息。

依赖先校验归档再解压，补丁只应用于构建目录中的源码副本。没有校验标记的旧源码目录会报错，应使用干净工作区，或在确认只是构建缓存后将旧目录移出 .deps/sources/ 再构建。

## Windows 构建

开发机需要 Python 3.11+、PowerShell、7-Zip 和 MSYS2。使用校验过的 w64devkit 2.10.0 MSVCRT 编译器；MSYS2 UCRT64 仅提供 CMake/Ninja 等开发工具。

在 MSYS2 安装：

~~~sh
pacman -S --needed make perl autoconf automake libtool pkgconf gettext-devel patch python \
  mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja
~~~

PowerShell：

~~~powershell
python -m pip install -r client/tests/requirements.txt
.\scripts\fetch-deps.ps1
.\scripts\build.ps1 -Architecture all -MsysRoot D:\msys64
.\scripts\package.ps1 -Architecture all
~~~

-Jobs 0 默认使用可用 CPU。后续构建检查并复用匹配的依赖。Windows 与 Linux 调用同一打包器，统一文件、架构、许可证和校验规则。`package.ps1 -ReleaseVersion 0.5.1` 可设置本地发行套装版本；不填时一次生成日期时间，供全部架构和源码包共用。

## 清理本地旧缓存

在项目根目录运行以下命令，先预览清单，再删除：

~~~powershell
.\scripts\clean-workspace.ps1
.\scripts\clean-workspace.ps1 -Apply
~~~

默认清理 `build/`、`.ruff_cache/`、项目 Python 字节码、生成的 Lansyra Xcode 工程/Info.plist/图标，以及 `dist/validation-x64/`、`dist/validation-x86/` 测试二进制。添加 `-IncludeDependencies` 可清理 `.deps/`；添加 `-IncludeTestResults` 可清理 `test-results/`。

需要大幅释放磁盘空间时，运行 `.\scripts\clean-workspace.ps1 -DeepClean` 预览，再添加 `-Apply` 执行。深度清理还删除 `.deps/`、`test-results/`、`.tools/`（含下载归档与工具链）、`.reference/`（临时审计文件）、`.venv/` 和 `artifacts/validation/`（历次验证下载与截图）。保留 Git 历史、跟踪源码、`dist/` 安装包、`artifacts/backups/` 与 `private-configs/` 私有配置；需要保留的测试摘要先移到 `artifacts/verification/`。下次本地构建前重新安装测试依赖并运行 `fetch-deps.ps1`；文件 SHA-256 锁定值仍在源码清单中。

脚本拒绝删除 Git 跟踪的源码、链接到其他目录的路径及运行中进程引用的文件。Windows 的编辑器目录监听可能在内容删除后保留一个空目录句柄；脚本仅在原生状态明确为 `STATUS_DELETE_PENDING` 时列出待删除目录并继续，其目录项会在监听句柄关闭后消失。普通权限或占用错误仍然报错。默认只显示清单，只有 `-Apply` 才执行删除。

## 验证

三个 APK 的审计核对 C 程序、启动入口、ucode、LuCI 页面资源与依赖，不打包旧 Lua。Windows 的 `native_storage_tests` 验证慢存储期间消息循环、异常回传与收尾；`native_crypto_tests` 使用 stoken 上游三组已知答案向量验证令牌导入、解密与计算。

~~~sh
python tests/build_config_tests.py
python tests/release_tests.py
python tests/release_metadata_tests.py
python tests/client_build_tests.py
python tests/mobile_build_tests.py
python tests/server_package_tests.py
python tests/server_config_tests.py
node tests/server_operations_tests.js
node tests/server_drafts_tests.js
node client/tests/script_tests.js
~~~

Windows 原生回归（下例使用 `-ReleaseVersion 0.5.0` 的包名；请替换为本次实际 ZIP 路径）：

~~~powershell
python tests/cleanup_tests.py
python scripts/test-client.py --build build/client/x64 --package dist/Lansyra-0.5.0-windows-x64.zip --output test-results/client-x64
python scripts/test-client.py --build build/client/x86 --package dist/Lansyra-0.5.0-windows-x86.zip --output test-results/client-x86
~~~

测试子进程的 PATH 仅保留 Windows 系统目录。认证测试运行真实 OpenConnect/GnuTLS 回调和临时回环 HTTPS 服务；界面测试只操作自己的窗口并导出截图。包内实际 EXE 分别以中文、英文启动和退出。基础回归不创建网卡或修改主机路由。

CTest 是原生独立测试的子集；完整 Windows 回归统一通过 `scripts/test-client.py` 运行。会话测试需要回环 HTTPS 夹具，WFP 与 Wintun 检查只由显式 `--network` 开启，避免普通 CTest 意外修改测试主机网络。

GitHub 的独立 Windows 运行器还对 x64 启用 --network：用真实 Wintun 建立通往回环 TLS 测试服务的 198.18.0.0/24 分流隧道，验证 UDP 包往返、连接脚本失败、重连脚本失败及网卡清理。它不修改默认路由、不使用真实 VPN 账号。该选项只用于隔离的管理员测试机，普通本地回归默认关闭。

`--network` 还会验证动态 IPv6 WFP 策略的创建、重复启用、移除和重新创建；测试期间短暂约束其他进程的非回环 IPv6，仅用于上述隔离运行器。普通本地测试只验证策略选择，不应用这些网络规则。macOS 工作流另用 `apple_storage_tests.swift` 检查整体大小预算、0600 原子替换及注入的凭据恢复失败路径。

PE 审计要求正确架构、Windows 10 操作系统标识、系统加载器接受的 6.2 PE 子系统版本及允许的系统 DLL，拒绝非系统运行库及未经审计的延迟导入。Wintun 是显式加载的驱动，另外与官方归档核对哈希。macOS 与 Linux 构建步骤见[桌面客户端说明](DESKTOP.md)。

## 发布

客户端等待 windows-tests 和 source 全部成功后发布；服务端等待其构建校验完成。任务下载同次运行的产物，检查 ZIP 和 SHA256SUMS，先建草稿，全部上传成功后公开为 Pre-release。仅发布任务获得 contents: write，使用自动提供的 GitHub token。

标签为 `client-版本或时间-运行ID-尝试次数` 或 `server-版本或时间-运行ID-尝试次数`，指向实际提交。重跑创建新条目，不覆盖已有附件。Release 标题始终显示北京时间，例如“Lansyra Windows 客户端 v0.5.1（构建 2026-09-29 10:20:59 +08:00）”；留空版本号时标题只显示构建时间。原来的“9.1”是运行次数与尝试次数，不是日期。Release 附件长期保留，地址写入工作流 Summary。

客户端附件包含 x64/x86 便携 ZIP、对应源码 ZIP 和校验文件。打包只 strip 本项目 EXE，Wintun 保持原样；附带许可证、使用说明和 BUILDINFO。Windows 源码包仅包含本平台的客户端、构建配方、补丁、回归、工作流和共享文档，保留构建参数回归所需的 SDK 目标表及全部锁定第三方归档。在 Git 工作区中仅收录跟踪文件，排除无关平台代码、未跟踪备份、本机工具和测试数据。打包回归会在解压的源码包中运行构建参数检查，以确认依赖清单完整。客户端与服务端均在临时目录生成 ZIP，完成后替换目标文件，失败不会覆盖之前的完整包。

移动端和桌面端共用源码清单函数，直接从 Git 收集跟踪文件的当前内容，避免遍历无关缓存；完整生成后替换旧包，上游压缩归档直接存入 ZIP。两端也共用下载校验、网络重试和独立临时文件清理逻辑。

Actions 的 Windows 应用附件只上传便携 ZIP 和校验文件。原生测试程序直接从构建目录传给独立 Windows 测试任务，测试二进制附件保留 1 天，测试结果保留 7 天；打包器不再复制测试程序到 `dist/validation-*`。macOS/Linux/Android/iOS 对应源码输出到 `dist/<平台>-source/` 并作为独立附件上传，各自的 SHA256SUMS 只列出本附件的文件。移动/Apple 源码按构建与回归所需脚本清单收录，不再携带 Windows、OpenWrt 等无关构建脚本。

## OpenWrt 多架构服务端

仅修改安装工具或管理页逻辑并运行回归时，可勾选工作流的 `validate_only`；这会执行完整验证，跳过六架构编译和发布，且不生成新的安装包。生成发行套装时保持默认关闭。

只验证服务端 C 候选时，选择 `native_check_only`，不要选择 `publish_release`。仍执行回归与六架构 SDK 构建，但只上传 `native-check-*` 诊断构件，不生成生产安装套装。`BUILDINFO.json` 记录最终 APK 解包后 ELF 的大小和 SHA-256；包内只允许诊断 ELF 及 OpenWrt 自动生成的本包文件索引。详见 [原生构建说明](../server/native/README.md) 和 [旁路由只读检查](ROUTER-TESTING.md#原生候选的只读检查)。

使用匹配固件的 OpenWrt 25.12.x / APK SDK。目标清单统一维护在 `server/openwrt/targets.json`，GitHub Actions 自动从该清单生成六目标矩阵。以下以 x86/64 为例；省略 `--target` 时仍使用 armsr/armv8：

~~~sh
python3 scripts/fetch-sdk.py --version 25.12.5 --target x86/64 --output /tmp/sdk-25.12
bash server/tools/build-ocserv.sh /tmp/sdk-25.12
python3 scripts/package-server.py /tmp/sdk-25.12
~~~

服务端 ZIP 包含 ocserv 源码、配方、LuCI feed 源码、BUILDINFO、安装工具、架构白名单和逐文件校验。文件名和外部校验文件均包含架构，合并矩阵产物时不会互相覆盖。SDK 下载校验官方 SHA-256，构建和打包核对实际 SDK target 与软件包架构，包审计按目标检查 ELF 位数、字节序与机器类型。管理页保留原始 CSS；ELF 依赖与页面资源哈希保存在 `test-results/package-openwrt-<架构>/` 并单独上传，安装包不携带 `validation/` 或重复页面文件。源码配方只收录当前 Git 跟踪文件；APK 和已压缩上游源码直接存入 ZIP，避免重复压缩。目标列表和安装边界见 [OpenWrt 说明](OPENWRT.md)。

Linux 原生验证入口如下；浏览器需要 Playwright 与相应浏览器，夹具只监听回环地址：

~~~sh
sh scripts/test-native-server.sh 0.18
native=build/server-native-host/json-c-0.18
sh scripts/test-native-luci.sh "$native/tests/lansyra_rpc_tests"
python -B tests/server_browser_tests.py --browser-channel chrome --all-proxies --probe "$native/tests/lansyra_policy_probe"
~~~

原生套件覆盖配置、事务、命令执行边界、证书、在线查询及已冻结的策略向量。需要特权的 `account_network_tests.py`、`vpn_guard_tests.py` 和启动证书检查由 `native-server.yml` 在隔离 Linux 运行器执行。浏览器运行实际 LuCI 资源，设置、账号和导出策略使用 C 探针，路由器 I/O 用夹具。`server_config_tests.py` 核对版本、接口路径和发布清单；`client_build_tests.py` 另验证 Windows 源码包解压后能运行构建回归。SDK/架构检查不替代 OPL 固件实测，不用官方模块替换 Flippy 内核模块。

`python tests/linux_source_tests.py` 检查实际 Linux 源码 ZIP 是否包含全部 CMake 源文件和测试输入，避免源码包遗漏新增模块。

自动回归同时运行 C 后端 API 10、Windows 随包 JScript、Linux 连接控制器和 Apple 诊断回归。Android 构建复制并执行 `StorageObservationTest`，与配置/路由/证书测试共用项目锁定的 Kotlin 和 Coroutines 依赖。缺少 Android SDK 时不能把 Gradle 配置成功计为 APK 编译通过。

## 轻量 Android 策略回归

`gradle -p mobile/android/policy-tests test --no-daemon` 使用 JDK 17 和 Gradle 9.9.1，直接测试仓库中的统计窗口、采样需求、会话归属、核心生命周期和速度历史代码，不下载上游 Android 应用或构建 APK。自动回归工作流运行相同工程；C 数据包检查也纳入便携任务。其 `build/`、`.gradle/`、`.kotlin/` 目录由工作区清理脚本回收。完整原生应用、JNI 和设备行为仍由对应平台构建及设备测试验证。

策略工程通过 `libs.versions.toml` 与应用共用 Kotlin、Coroutines 和 JUnit 版本。自动回归另设 `android-compile`，仅准备校验过 SHA-256 的上游应用，安装 SDK 37.2 / Build Tools 37.0.0，再执行生产源码编译：

```sh
python scripts/mobile-sources.py android --app-only
cd build/mobile/android/app
bash gradlew :app:compileDebugKotlin :app:compileDebugJavaWithJavac --no-daemon --stacktrace
```

此入口不下载或编译原生核心、不生成 APK；完整 APK 的 native 合并仍必须通过三 ABI 库检查。源码准备目录要求为空，重复运行前使用清理脚本。自动回归将源码包、后端、原生策略/语法和浏览器分组显示，即使前一组失败仍能收集后续组结果，不用缺失截图警告掩盖真正失败。

清理已完成部署的本地暂存副本可单独添加 `-IncludeDeployments`：先运行 `powershell -File scripts/clean-workspace.ps1 -DeepClean -IncludeDeployments` 查看清单，再加 `-Apply`。只匹配 `artifacts/deploy-*`；`artifacts/backups`、私有配置和 `dist` 发行包仍保留。该选项不连接或清理路由器。

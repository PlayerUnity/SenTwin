# SenTwin 正式命名迁移（2026-10-21）

正式产品名称为 **SenTwin**。本轮为全仓库源码级迁移，不仅替换界面标题。

## 已迁移范围

- 首轮机械替换涉及 877 个文本文件：C++ namespace/类型/宏、CMake 目标/预设、
  C# namespace/程序集/引用、脚本编译器、原生托管桥、资源清单、脚本模板、测试、脚本、文档。
- 12 个源码/程序集路径已同步更名；C# 解决方案为 `managed/SenTwin.Managed.slnx`。
- 产品使用 `SenTwinEditor`、`SenTwinHub`、`SenTwinPlayer`、`SenTwin.ScriptCore`；
  C++ 使用 `sentwin`，环境变量和构建开关使用 `SENTWIN`。AGENTS.md 已加入后续命名规则。
- 新预设统一生成到 `build/sentwin`，避免与改名前的 CMake、ABI 及托管程序集混用。
- 本地测量工具改为相对仓库定位，不依赖磁盘上的工作区目录名称。
- 原工作区未提交变更在原地保留后机械改名；修改前原文分批备份在
  `build/sentwin-branding-backup-20261021-*`，没有 reset/checkout 覆盖用户修改。

## 保留的兼容与未触碰数据

- 不改写外部用户项目、模型源文件或已有资产 UUID；中性 `.scene/.model/.mat/.prefab/.input/.project`
  格式与版本不因品牌更名改变。
- 材质、Prefab、Input 的历史产品前缀类型标签保留只读识别。代码用明确的历史字节串兼容它们，
  新写入仍用中性类型名，不要求为品牌变更重新生成资产身份。
- Artifact 的既有二进制 Magic 保持不变：它属于文件格式身份，不是界面品牌；直接改写会使旧缓存失效。
  Player 构建预检同样兼容旧 Prefab 类型标签，并继续拒绝未知标签。
- 旧日志、测量原始证据、编译输出、Git 历史不批量改写。两份旧分发 ZIP 内容未重新发布，
  已归档到 `build/branding-legacy-packages/*-pre-rebrand-windows-x64.zip`，不是新版安装包。
- 物理工作区根目录尚未改名。它由当前桌面工作区/Visual Studio 持有，不能在运行期间强行
  改目录并让已生成 CMake 路径失效。所有新命令使用相对目录；如需更名根目录，应先关闭 IDE/
  工作区、在外部改为 `SenTwin`，再重新配置，不复制旧 CMakeCache。
- 新版个人数据目录为 `%LOCALAPPDATA%/SenTwin`（Editor/Hub 各自子目录）。旧个人设置目录不
  删除、不自动覆盖；需要保留旧最近项目/布局时，先退出程序，再将对应设置/Session 复制到新版目录，
  已有新版文件须先备份。不要把旧安装清单中的旧程序当成新版本。
- 外部项目若在 C# 源码中直接引用改名前的 API，需要调整为 `using SenTwin.ScriptCore;` / 新程序集引用后
  重新编译；旧 DLL 不与新 Host 混用。本轮没有擅自改写用户项目源码或保存 Scene。

## 验证状态

新目录 CMake 配置成功，以下结果来自本轮实际执行：

- Debug `SenTwinEditor`、`SenTwinHub`、`SenTwinPlayer` 构建通过；兼容修正后的 Editor 增量构建通过。
- 10 项相关 CTest 全部通过：ManagedTests、NativeManagedBridgeAbiTests、
  EditorUserDataContextTests、HubUserDataContextTests、ProjectDiagnosticsPanelTests、
  BuildWorkflowTests、AssetRegistryTests、InputActionAssetTests、PrefabDataTests、PlayerBuildPreflightTests
  （目标名前缀均为 `SenTwin`）。构建流程测试内部包含 5 项检查。
- `SenTwinManagedDistribution` 构建通过；Editor Debug 独立安装到 `build/sentwin/runtime-debug`，
  安装目录完整性校验通过。直接 install 前必须先生成托管分发目录；日常 install 预设已声明该依赖。
- Editor 与 Player 的 `--help` 执行成功，输出使用正式程序名。
- 活动仓库文件全文与路径检查未发现旧产品名文本残留；不包括生成缓存、忽略文件、
  历史归档及上文明确保留的二进制格式兼容字节。

验证日志位于 `build/sentwin-debug-build.log`、`build/sentwin-final-build.log`、
`build/sentwin-final-ctest.log`、`build/sentwin-managed-distribution.log` 和 `build/sentwin-install.log`。

未执行真实 Hub→项目启动、旧个人配置迁移、用户 C# 项目升级、Release 分发和 GPU/UI 验收，
这些未验证项不能以全仓库文本扫描代替。

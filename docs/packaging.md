# SenTwin Editor 打包边界

## 2026-12-01：Player 多场景发布与单活动场景替换

当前 Windows x64 正式构建服务可把启用的 A/B 和各自完整依赖闭包打入一个 Manifest v2 包；
共享 UUID 去重，StartupSceneUuid 只决定首次启动。运行时按包内启用 UUID 请求单场景替换，
不接受显示名或磁盘路径。ScriptCore/ScriptHost/Player 使用 ABI/API 9，旧 ABI 包需保持自己的匹配运行时，
新发布重新编译项目脚本；不通过清 Library、重导资源或改写作者 Scene 绕过版本/依赖检查。

场景替换的最终隔离工程和健康/故障探针均通过原 PlayerBuildService 发布；作者副本和其 Library 移离原路径后，
从独立临时工作目录启动包内 SenTwinPlayer。故障注入只作用于专用副本/测试工程，健康交付包另做内容/路径/时间戳只读核对。
正常日志、Profiler 导出与验收诊断必须位于包外。正式包完整性检查仍使用 `cmake/VerifyPlayerPackage.cmake`。

当前发布/验收步骤见[运行时场景最终验收](runtime-scene-switch-acceptance.md)和
[隔离示例](../examples/SceneSwitch/README.md)。不将目录发布等同于跨机器/Release 性能验收，
也不将叠加场景、常驻对象、转场动画和 Editor Play 内切换写成已支持。下文旧日期记录保留其当时范围。

正式发布拆成独立的 Hub 与 Editor 组件。Hub 只负责项目与 Editor 版本管理，不包含、
定位或初始化项目脚本运行时。每个 Editor 版本自带固定的 .NET 10 Runtime、Managed
程序集和脚本编译器，因此解压到独立目录后无需系统 `dotnet`、源码树或 NuGet Cache。

## Editor 包内容

本地开发安装（不生成 ZIP）：先 `cmake --preset windows-release`，再
`cmake --build build/sentwin --config Release --target SenTwinHub SenTwinEditorInstall --parallel 6`。
日常菜单已移除安装预设；上述显式目标仍使用工程内的
`build/sentwin/install/windows-release`，构建必要的 Editor/Player/托管发布文件，
不构建全部原生测试。`SenTwinEditorInstall` 仅安装 Editor 组件；这里还显式构建 Hub，
供 VS “安装版”启动随后可能调用的通用 INSTALL 使用。正式 ZIP 仍走原有
`SenTwinEditorDistributionPackage`，不能把本地安装等同于完整发布验收。
开发目标通过本次安装进程内的 `SENTWIN_DEVELOPMENT_INSTALL=ON` 允许 Hub/Editor
同前缀共存；该变量不写入配置缓存。普通 `--install --component` 和 CPack 默认仍
禁止串入另一组件，开发模式也不放宽缺文件、SDK 或项目数据污染检查。

```text
Editors/<version>/
├── SenTwinEditor.exe
├── EditorManifest.json
├── ManagedLicenses.json
├── Runtime/dotnet/
│   ├── dotnet.exe
│   ├── host/fxr/<runtime-version>/hostfxr.dll
│   └── shared/Microsoft.NETCore.App/<runtime-version>/
├── Managed/
│   ├── SenTwin.ScriptCore.dll
│   ├── SenTwin.ScriptHost.dll
│   ├── SenTwin.ScriptHost.deps.json
│   └── SenTwin.ScriptHost.runtimeconfig.json
├── Tools/SenTwin.ScriptCompiler/
│   ├── SenTwin.ScriptCompiler.exe
│   ├── SenTwin.ScriptCompiler.dll
│   ├── SenTwin.ScriptCompiler.deps.json
│   ├── SenTwin.ScriptCompiler.runtimeconfig.json
│   ├── Microsoft.CodeAnalysis.dll
│   └── Microsoft.CodeAnalysis.CSharp.dll
├── Licenses/Managed/
├── assets/editor/
├── shaders/
└── Templates/Empty/Scripts/
```

`Editors/<version>/Player/` 另含干净的 Windows x64 Player 模板：`SenTwinPlayer.exe`、
必需的原生 DLL、编译后的 Vulkan Shader、Inter 字体及许可。模板**不是**可启动的
项目发行包；不包含 Scene、Manifest 或项目 ScriptAssemblies。Build Settings 经
`PlayerBuildService` 只收集被引用的 Scene/Artifact，并把私有 .NET host/runtime、
ScriptCore/ScriptHost、项目脚本程序集及 `PlayerManifest.json` 写入所选新目录。
无脚本项目也携带私有托管运行时，以保持统一离线布局。运行时从 exe 所在安装根及
Manifest 解析，不从当前工作目录、源码树或 vcpkg 目录查找。

可使用 `VerifyPlayerPackage` 校验**已构建**的 Player 目录，然后用
`SenTwinPlayerDistributionPackage` 生成便携 ZIP。两者需分别设置
`SENTWIN_PLAYER_BUILD_OUTPUT`（绝对目录）；ZIP 目标另设置
`SENTWIN_PLAYER_ZIP_OUTPUT`（不存在的绝对文件路径）。验证覆盖必需文件、
Manifest 内文件大小及 SHA-256、路径不越界和禁带项；ZIP 已存在时拒绝覆盖。
不提供安装向导。字体 Inter 采用 OFL，.NET 随原始 LICENSE/ThirdPartyNotices；
GLFW、spdlog、fmt、Vulkan Loader、Jolt 随 vcpkg 包的 copyright 文件。

对已有项目构建输出，可执行：

```powershell
cmake '-DPLAYER_PACKAGE_DIR=C:/path/to/new-player-output' -P cmake/VerifyPlayerPackage.cmake
cmake '-DPLAYER_PACKAGE_DIR=C:/path/to/new-player-output' '-DPLAYER_ZIP_OUTPUT=C:/path/to/SenTwinPlayer.zip' -P cmake/BuildPlayerDistribution.cmake
```

目录必须是 Build Settings 本次成功发布的独立输出；不能把开发目录里的
ClearOnly Player 模板直接当作发行包。`VerifyPlayerPackage` 同时拒绝 Manifest
校验表之外的额外 Data 文件。Debug 样包已在无关工作目录启动并正常关闭，
但样包仅包含测试 Scene；真实用户项目和异机启动需另做验收。

2026-10-08 本机验证：Debug/Release `SenTwinPlayer`、`SenTwinEditor` 均构建通过；
两个配置的干净 Editor 安装模板均通过布局验证。Release 测试 Scene 包
`build/player-package-release-smoke-20261008` 通过 221 个 Manifest 文件的
大小与 SHA-256 检查；便携 ZIP 解压后再次通过同一检查，从
`C:\Windows\Temp` 启动并正常关闭，退出码 0。该测试没有涵盖真实用户的
ScriptAssemblies、FBX 依赖链、另一台电脑或 GPU 驱动组合。

### 2026-10-08 Build Settings + Player MVP 最终回归记录

| 范围 | 本机证据 | 尚未验证的部分 |
| --- | --- | --- |
| 构建和自动测试 | Debug/Release 全量构建、两配置各 159/159 CTest；`SenTwinEditor` 与 `SenTwinPlayer` 目标构建成功。BuildSettings/Preflight、依赖收集、BuildService、数据包、C#/Physics/Input/UI/Prefab/阴影和 Editor Play 均有自动测试。 | 自动契约不证明真实 Editor 按钮和用户资产画面。 |
| 发布包 | Release 样包及 ZIP 解压目录各通过 221 个 Manifest 文件的校验；ZIP 中 242 个目录/文件条目。样包从 `C:\Windows\Temp` 启动并正常退出。 | 样包只有简化 Scene，异机 Windows x64 启动未验证。 |
| 实际图形与关闭 | 当前 Debug Player 从无关工作目录读取开发样包，在真实窗口看到 Camera/Cube 和 Canvas/Button/Text；Validation Layer 已启用。退出码 0；日志记录 7,764 帧、7,764 次模型 Draw、69,876 次 UI Draw，关闭前 GPU 缓存 `Active=0 Retired=0 ExternalReferences=0`。另一次可见窗口 Validation 运行中最大化、最小化恢复，继续绘制并正常退出；过滤 stdout/stderr 未捕获 VUID/Validation Error。 | 该包没有完整 Model/Material/Texture、Prefab、脚本和阴影视觉基准；UI 点击没有可观察的业务回调。拖拽 Resize/失焦、长期 GPU 压力和异机驱动组合未验证。 |
| Hub/Editor 手动链路 | Hub 可以启动并打开“新建项目”窗口；Debug Editor 用 `--project` 打开 `build` 内中文空格路径测试项目，实际点击 Play/Pause/Step/Stop 并正常关闭。首轮发现关闭时对已释放 C# 编译服务的悬空访问，修复后复测退出码 0。 | 本机 Hub 提示“没有可用版本”，无法完成通过 Hub 创建项目、真实 Build/Build & Run/取消/重试、双 Scene、ProjectA/B 或复杂场景 Play/Stop 手测。 |

Hub E2E 自动测试包含中文/空格项目路径和 Editor 启动参数；其他自动测试覆盖
“两个 Scene + 指定 Startup Scene”、UUID 依赖去重、
Prefab/Model→Material→Texture、缺失资产、损坏 Artifact、脚本编译失败、
BuildService 取消/失败重试和项目 Generation 隔离的代码路径；
**这些项目仍标记为真实 UI/发布包未验证**。本轮实际窗口图形样包也不是
上述 Release ZIP 简化 Scene，不能合并成“同一个正式发行包全链路通过”。
Release 初跑暴露部分测试把 fixture 操作写在 `assert(...)` 中，`NDEBUG`
会把操作一同去除。现 CMake 仅对 `tests/` 的 C++ 源在 Release 保留断言；
5 个原异常/挂起测试及两配置全量 CTest 均重新通过，产品二进制不受此测试选项影响。

### 逐项手动验收（在已安装 Editor 的测试项目中）

1. 在 Hub 安装/登记当前 Editor 后，分别创建项目 `中文 测试 A` 与 `中文 测试 B`；确认路径含中文和空格，并记录各自 Project UUID。若 Hub 仍显示“没有可用版本”，先停止并记录环境问题，不绕过 Hub 宣称通过。
2. 在 A 创建并保存两个不同 Scene；在 Build Settings 添加两者，调整顺序，禁用/启用其中一项，明确指定第二个为 Startup Scene。关闭重开窗口确认顺序与 UUID；移动/改名 Scene 后确认路径刷新、身份不变。
3. 在启动 Scene 放置 Camera、Directional Light、Cube、带 Model/Mesh/Material/Texture 的对象、一个 Prefab 实例、Box/Sphere Collider + Rigidbody，以及 Canvas/Image/Text/Button。给 Input Action 和 C# 脚本安排可观察行为；保存 Scene 并重开，确认没有 Missing 状态。
4. 在 Editor 先执行 Play → Pause → Step → Stop：检查 Game/Scene 输入隔离、物理与脚本单步、UI 点击及 Stop 后 Scene/Dirty/Undo 恢复。再从 Build Settings 选**新的空输出目录**执行 Build；观察阶段、Background Tasks 与结果，不允许覆盖已有非空目录。
5. 在构建期间分别试 Cancel、重复点击 Build、切换到 B、关闭 Editor；确认取消不报成功、旧 A 的结果不提交到 B。回到 A 后故意制造 Missing Asset、脚本编译失败、损坏 Artifact，各运行一次失败构建；修复后在新的空目录重试并确认成功。
6. 用 Build & Run 启动**本次**构建：确认窗口标题/Startup Scene 是第二个 Scene；检查模型材质纹理、Prefab、阴影、C# Input、重力/碰撞、UI 文本与按钮。记录 Console/Trace 中的 Missing 或 Reimport 诊断，不能把默认回退误判为资源正确加载。
7. 在 Player 中拖动窗口大小、最小化恢复、Alt-Tab 失焦再聚焦、正常关闭；在开启 Vulkan Validation 的环境中检查完整 stderr/日志是否出现 VUID、Descriptor 生命周期或 GPU Shutdown 错误。
8. 校验实际输出：运行 `VerifyPlayerPackage`，生成/解压 ZIP；从与项目及安装目录无关的工作目录启动解压后的 `SenTwinPlayer.exe`。检查包内不含 Editor/Hub、SDK/编译器、原始未引用 FBX、日志和临时目录。
9. 使用 B 的不同 Scene/资源另建输出，确认 A/B 的 UUID、Manifest、资产和脚本不串包。最后把 ZIP 拷到**另一台** Windows x64 机器离线启动；本机无法替代这一步。

上述早期 MVP 记录当时仅支持单个 Startup Scene；当前 Windows x64 的多场景发布与单活动场景替换见文首更新。
此更新不包含 Linux/麒麟切换、安装向导、增量补丁、加密或在线发布。

`EditorManifest.json` 的 `DotNetRuntimeVersion` 固定私有 Runtime 版本，
`ScriptApiVersion` 固定用户脚本 API 契约版本。`ManagedLicenses.json` 将 .NET Runtime
与 Roslyn 映射到随包许可证和第三方声明。

## 构建和验证

```powershell
cmake --preset windows-release
cmake --build build --config Release --target SenTwinEditorDistributionPackage
```

Managed 发布只由 `SenTwinManagedDistribution`/正式打包目标触发；普通 C++ 源文件修改不会
无条件重编全部 C# 工程。发布校验会拒绝缺少 Runtime、hostfxr/nethost、CoreCLR、
ScriptHost、ScriptCompiler、Roslyn、许可证或 Empty/Scripts 模板的布局，也拒绝 SDK、
NuGet Cache 路径和常见开发机绝对路径泄漏。

Windows x64 是当前可交付目标。RID 选择同时保留 `linux-x64` 与 `linux-arm64`，供麒麟
Linux 后续接入对应的 .NET Runtime 包和平台发布流水线。Native/Managed ABI 使用固定宽度
POD、UTF-8 视图与函数指针，不依赖 C++/CLI 或 Win32 专属 ABI。

Physics MVP 的 Jolt 通过项目 CMake/vcpkg 链接，不从 Infernux 复制二进制。
Release ZIP 验收应解压检查 Editor 可执行文件、`Managed/SenTwin.ScriptCore.dll`、
`Managed/SenTwin.ScriptHost.dll`、私有 .NET Runtime、许可证、Shader 和模板，
并在安装目录外启动验证。构建通过或 ZIP 布局通过不等于已完成真实 GPU Validation
及 Play/Stop 人工回归；这些应分别记录结果。物理组件和脚本状态属于项目 Scene，
不会作为 Editor 安装包默认 Scene 写入。

2026-10-04：`build-codex-vs` 的 Release 分发目标成功生成
`SenTwinEditor-0.1.0-windows-x64.zip`（316 个 ZIP 条目），内置布局校验通过；
独立检查确认上述 Editor、Managed、私有 Runtime、Shader、模板，以及
`Licenses/Physics/Jolt-MIT.txt` 均在包内。尚未从解压后的独立目录做真实 Play/Stop
启动测试，不能把 ZIP 布局通过等同于安装验收完成。

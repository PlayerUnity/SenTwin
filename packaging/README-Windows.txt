SenTwin @PROJECT_VERSION@ - Windows x64
=============================================

发布包
------
- SenTwinHub-@PROJECT_VERSION@-windows-x64.zip：仅包含 Hub、Hub 运行依赖和 Hub Resources。
- SenTwinEditor-@PROJECT_VERSION@-windows-x64.zip：包含独立运行的 Editor 及其私有运行时。

部署
----
1. 将两个 ZIP 解压到同一产品根目录。
2. Hub 位于 Hub/，Editor 位于 Editors/@PROJECT_VERSION@/。
3. 从 Hub/SenTwinHub.exe 创建或打开项目。
4. 不要单独移动 EXE、DLL、Runtime、Managed、Tools、assets、shaders 或 Templates。

Editor 正式布局
---------------
Editors/@PROJECT_VERSION@/
  SenTwinEditor.exe
  EditorManifest.json
  ManagedLicenses.json
  Runtime/dotnet/                         私有 .NET 10 Runtime
  Managed/                                SenTwin.ScriptCore / SenTwin.ScriptHost
  Tools/SenTwin.ScriptCompiler/             编译器及 Roslyn 依赖
  Licenses/Managed/                       .NET / Managed 第三方声明
  assets/editor/
  shaders/
  Templates/Empty/Assets/Scripts/

运行边界
--------
- Editor 使用包内 Runtime/dotnet，不读取系统 dotnet、NuGet Cache 或源码目录。
- Hub 不携带也不初始化项目脚本 Runtime。
- 用户项目的脚本产物仍写入该项目自己的 Library 和 Temp。
- EditorManifest 记录 DotNetRuntimeVersion 与 ScriptApiVersion。
- 当前正式产物为 Windows x64；构建系统保留 linux-x64 与 linux-arm64 RID。
- 托管边界使用 hostfxr/nethost 的 C ABI，不使用 C++/CLI 或 Win32 专属 ABI。

验证
----
发布目标会验证 hostfxr、CoreCLR、ScriptHost、ScriptCore、runtimeconfig/deps、
ScriptCompiler、Roslyn、Managed License 清单和 Empty/Scripts 模板。正式包不得包含
SDK、源码、测试、build、NuGet Cache、Library、Logs、Temp 或开发机器绝对路径。

最低运行要求
------------
- 64 位 Windows 10/11。
- 支持 Vulkan 的显卡和驱动。

C# Script MVP 状态
-------------------
已实现：C# 编译、ScriptComponent 绑定、生命周期、Inspector 属性、Stop 边界保守重载和错误诊断。
尚未实现：运行中无缝热重载、C# 调试器、任意 NuGet、Native AOT Player、Python 后端和脚本沙箱。

自动验收：SenTwinEditor Debug/Release 构建成功，完整 Debug CTest 128/128 通过，正式 ZIP 布局和
包内 .NET 10 Runtime/ScriptCompiler 独立启动通过。Cube、输入、Pause/Step/Stop、Inspector、
Undo/Redo、保存重启、错误定位、Play 中改脚本、项目切换和完整正式包 UI 流程仍必须人工验证。

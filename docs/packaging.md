# Nexus Editor 打包边界

正式发布拆成独立的 Hub 与 Editor 组件。Hub 只负责项目与 Editor 版本管理，不包含、
定位或初始化项目脚本运行时。每个 Editor 版本自带固定的 .NET 10 Runtime、Managed
程序集和脚本编译器，因此解压到独立目录后无需系统 `dotnet`、源码树或 NuGet Cache。

## Editor 包内容

```text
Editors/<version>/
├── NexusEditor.exe
├── EditorManifest.json
├── ManagedLicenses.json
├── Runtime/dotnet/
│   ├── dotnet.exe
│   ├── host/fxr/<runtime-version>/hostfxr.dll
│   └── shared/Microsoft.NETCore.App/<runtime-version>/
├── Managed/
│   ├── Nexus.ScriptCore.dll
│   ├── Nexus.ScriptHost.dll
│   ├── Nexus.ScriptHost.deps.json
│   └── Nexus.ScriptHost.runtimeconfig.json
├── Tools/Nexus.ScriptCompiler/
│   ├── Nexus.ScriptCompiler.exe
│   ├── Nexus.ScriptCompiler.dll
│   ├── Nexus.ScriptCompiler.deps.json
│   ├── Nexus.ScriptCompiler.runtimeconfig.json
│   ├── Microsoft.CodeAnalysis.dll
│   └── Microsoft.CodeAnalysis.CSharp.dll
├── Licenses/Managed/
├── assets/editor/
├── shaders/
└── Templates/Empty/Scripts/
```

`EditorManifest.json` 的 `DotNetRuntimeVersion` 固定私有 Runtime 版本，
`ScriptApiVersion` 固定用户脚本 API 契约版本。`ManagedLicenses.json` 将 .NET Runtime
与 Roslyn 映射到随包许可证和第三方声明。

## 构建和验证

```powershell
cmake --preset windows-release
cmake --build build --config Release --target NexusEditorDistributionPackage
```

Managed 发布只由 `NexusManagedDistribution`/正式打包目标触发；普通 C++ 源文件修改不会
无条件重编全部 C# 工程。发布校验会拒绝缺少 Runtime、hostfxr/nethost、CoreCLR、
ScriptHost、ScriptCompiler、Roslyn、许可证或 Empty/Scripts 模板的布局，也拒绝 SDK、
NuGet Cache 路径和常见开发机绝对路径泄漏。

Windows x64 是当前可交付目标。RID 选择同时保留 `linux-x64` 与 `linux-arm64`，供麒麟
Linux 后续接入对应的 .NET Runtime 包和平台发布流水线。Native/Managed ABI 使用固定宽度
POD、UTF-8 视图与函数指针，不依赖 C++/CLI 或 Win32 专属 ABI。

Physics MVP 的 Jolt 通过项目 CMake/vcpkg 链接，不从 Infernux 复制二进制。
Release ZIP 验收应解压检查 Editor 可执行文件、`Managed/Nexus.ScriptCore.dll`、
`Managed/Nexus.ScriptHost.dll`、私有 .NET Runtime、许可证、Shader 和模板，
并在安装目录外启动验证。构建通过或 ZIP 布局通过不等于已完成真实 GPU Validation
及 Play/Stop 人工回归；这些应分别记录结果。物理组件和脚本状态属于项目 Scene，
不会作为 Editor 安装包默认 Scene 写入。

2026-10-04：`build-codex-vs` 的 Release 分发目标成功生成
`NexusEditor-0.1.0-windows-x64.zip`（316 个 ZIP 条目），内置布局校验通过；
独立检查确认上述 Editor、Managed、私有 Runtime、Shader、模板，以及
`Licenses/Physics/Jolt-MIT.txt` 均在包内。尚未从解压后的独立目录做真实 Play/Stop
启动测试，不能把 ZIP 布局通过等同于安装验收完成。

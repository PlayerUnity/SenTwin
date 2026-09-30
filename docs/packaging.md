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

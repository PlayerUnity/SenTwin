# Nexus 开发、构建与发布指南

## 1. 构建配置如何选择

| 配置 | 用途 | 是否适合日常开发 |
| --- | --- | --- |
| Debug | 启用调试信息和断言，优化较少，便于断点与 Validation 排查 | 是，功能开发和问题定位首选 |
| RelWithDebInfo | 启用优化并保留调试信息，行为更接近 Release | 是，性能问题定位首选 |
| Release | 开启正式优化，适合性能验收与发布包 | 不建议作为日常逐行调试配置 |

功能正确性先在 Debug 验证；模型加载、Draw Call、FPS、CPU/GPU 时间与内存结论必须在固定场景的 Release 构建中复测。

## 2. 环境准备

当前 Windows 开发环境需要：

- Visual Studio 2022 和 MSVC v143。
- CMake 与 Ninja（若选择 Ninja 生成器；当前预设使用 VS 生成器）。
- Vulkan SDK 或正确安装的 Vulkan Runtime/显卡驱动。
- vcpkg。`CMakePresets.json` 当前默认工具链为 `C:/vcpkg/scripts/buildsystems/vcpkg.cmake`。

如果 vcpkg 不在该位置，应通过本机 CMake User Preset 或配置参数覆盖，避免把个人绝对路径提交进公共源码。

## 3. 使用 CMake Presets

在 PowerShell 中进入仓库根目录：

```powershell
Set-Location E:\Dev\NexusEngine
```

首次配置：

```powershell
cmake --preset windows-debug
```

构建 Debug：

```powershell
cmake --build --preset windows-debug --target NexusEditor NexusHub
```

构建 Release 或 RelWithDebInfo：

```powershell
cmake --preset windows-release
cmake --build --preset windows-release --target NexusEditor NexusHub

cmake --preset windows-relwithdebinfo
cmake --build --preset windows-relwithdebinfo --target NexusEditor NexusHub
```

三个预设共享 `build/`，Visual Studio 多配置生成器分别把程序输出到：

```text
build/Debug/
build/Release/
build/RelWithDebInfo/
```

它们是同一构建树中的不同配置，不代表存在三套源码或三个项目。

## 4. Visual Studio 开发

可以直接用 Visual Studio 打开仓库根目录的 `CMakeLists.txt`。默认启动目标在 CMake 中设置为 `NexusEditor`。

- 修改代码和断点调试选择 Debug。
- 性能验证选择 Release 或 RelWithDebInfo。
- 如果 F5 显示 Release，说明当前 VS CMake 配置选择了 Release，需要在顶部配置下拉框切换。
- 不要同时从 Visual Studio 和命令行构建同一配置，否则 MSVC 可能出现 PDB 写锁竞争。

Hub 需要单独选择 `NexusHub.exe` 作为启动目标，或从 PowerShell 运行。

## 5. 运行 Editor 与 Hub

运行 Hub：

```powershell
.\build\Debug\NexusHub.exe
```

使用明确项目运行 Editor：

```powershell
.\build\Debug\NexusEditor.exe --project "D:\NexusProjects\Factory\Factory.project"
```

Release：

```powershell
.\build\Release\NexusEditor.exe --project "D:\NexusProjects\Factory\Factory.project"
```

正式项目启动不依赖进程 Current Working Directory。开发构建仍保留有限兼容入口，但新测试和正式使用应优先传入 `.project`。

## 6. 自动化测试

列出测试：

```powershell
ctest --test-dir build -C Debug -N
```

运行全部 Debug 测试：

```powershell
ctest --test-dir build -C Debug --output-on-failure
```

运行指定测试：

```powershell
ctest --test-dir build -C Debug -R "EditorCommand|Hub|Project" --output-on-failure
```

Release 回归：

```powershell
ctest --test-dir build -C Release --output-on-failure
```

当前配置注册 77 项测试。测试数量会随功能变化，文档中的数量仅反映当前基线；应以 `ctest -N` 的实际输出为准。

### 修改范围与最低验证

| 修改范围 | 最低验证 |
| --- | --- |
| 文档 | Markdown、UTF-8、链接和 `git diff --check` |
| Core/Project/Hub 数据模型 | 对应单元测试 + NexusHub Debug 构建 |
| Editor UI/Scene/Command | 对应测试 + NexusEditor Debug 构建 + 手动操作 |
| Asset/Artifact 格式 | Roundtrip/版本测试 + Reimport 验证 |
| Vulkan/Renderer | NexusEditor Debug + Validation Layer + 对应测试 |
| 性能优化 | Debug 正确性 + 固定场景 Release 对比 |
| Packaging | Release 构建 + 包布局验证 + 独立目录启动 |

## 7. Shader

`NexusEditor` 依赖 `CompileShaders`。正常构建 Editor 时会先编译 Shader。修改 Shader 后应重新构建该目标，不要直接依赖旧 `.spv`。

正式 Editor 从自身安装目录的 `shaders/` 读取编译结果；项目 Shader 和 Editor 内置 Shader 不应混用路径职责。

## 8. 发布包

项目定义两个独立发布组件：

```text
NexusHub-<version>-windows-x64.zip
NexusEditor-<version>-windows-x64.zip
```

构建 Release：

```powershell
cmake --preset windows-release
cmake --build --preset windows-release --target NexusHub NexusEditor
```

生成 CPack ZIP：

```powershell
cpack --config build/CPackConfig.cmake -C Release -G ZIP
```

生成带 Manifest 与文件校验的本地 Editor Distribution Package：

```powershell
cmake --build build --config Release --target NexusEditorDistributionPackage
```

正式目录逻辑为：

```text
NexusEngine/
├── Hub/
│   ├── NexusHub.exe
│   └── Resources/
└── Editors/
    └── <version>/
        ├── NexusEditor.exe
        ├── EditorManifest.json
        ├── ManagedLicenses.json
        ├── Runtime/dotnet/          # 私有 .NET 10 Runtime + hostfxr
        ├── Managed/                 # ScriptCore / ScriptHost + deps/runtimeconfig
        ├── Tools/Nexus.ScriptCompiler/ # ScriptCompiler + Roslyn
        ├── Licenses/Managed/
        ├── assets/editor/
        ├── shaders/
        └── Templates/
```

发布包不得包含源码、测试项目、SDK、NuGet Cache、`build/`、`Library/`、`Logs/`、`Temp/`、`_CPack_Packages/` 或开发资产。Editor 使用包内固定版本的 .NET 10 Runtime；Hub 不包含或初始化脚本 Runtime。完整边界见 [packaging.md](packaging.md)。打包后必须在独立解压目录、非仓库工作目录中启动验证。

## 9. 日志与诊断

- User Project 日志位于对应 `ProjectContext::LogsRoot`。
- Hub 日志位于 `%LOCALAPPDATA%/NexusEngine/Hub/` 下的日志目录。
- Editor 用户级日志与 Session 位于 `%LOCALAPPDATA%/NexusEngine/Editor/`。
- 高频 Residency、LOD、Meshlet、Hi-Z 和性能统计应进入完整 Trace 日志，不持续刷 Editor Console。

排查问题时记录构建配置、项目路径、操作步骤和完整日志文件，不要只截取最后一条错误。

## 10. 提交前检查

```powershell
git status --short
git diff --check
ctest --test-dir build -C Debug --output-on-failure
```

确认没有提交：

- `build/`、`.vs/`、`Library/`、`Logs/`、`Temp/`。
- `_CPack_Packages/`、发布 ZIP、DLL、EXE、PDB。
- `imgui.ini`、个人 `.user` 文件和临时工具目录。
- 只属于本机测试的 FBX、Scene 和导入 Artifact。

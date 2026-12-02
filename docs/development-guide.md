# SenTwin 开发、构建与发布指南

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
Set-Location E:\Dev\SenTwin
```

首次配置：

```powershell
cmake --preset windows-debug
```

构建 Debug：

```powershell
cmake --build --preset windows-debug --target SenTwinEditor SenTwinHub
```

构建 Release 或 RelWithDebInfo：

```powershell
cmake --preset windows-release
cmake --build --preset windows-release --target SenTwinEditor SenTwinHub

cmake --preset windows-relwithdebinfo
cmake --build --preset windows-relwithdebinfo --target SenTwinEditor SenTwinHub
```

三个预设共享 `build/`，Visual Studio 多配置生成器分别把程序输出到：

```text
build/Debug/
build/Release/
build/RelWithDebInfo/
```

它们是同一构建树中的不同配置，不代表存在三套源码或三个项目。

## 4. Visual Studio 开发

可以直接用 Visual Studio 打开仓库根目录的 `CMakeLists.txt`。默认启动目标在 CMake 中设置为 `SenTwinEditor`。

- 修改代码和断点调试选择 Debug。
- 性能验证选择 Release 或 RelWithDebInfo。
- 如果 F5 显示 Release，说明当前 VS CMake 配置选择了 Release，需要在顶部配置下拉框切换。
- 不要同时从 Visual Studio 和命令行构建同一配置，否则 MSVC 可能出现 PDB 写锁竞争。

### 日常 F5 不编译全部原生测试（2026-10-20）

2026-10-23 精简后，日常菜单仅保留 `windows-debug` / `windows-release` 两个 Build Preset，
只选择 `SenTwinEditor`，并使用项目级 jobs=6（不等于单项目内多文件六路并行）。保留 Shader、原生库和托管 ABI 的必要依赖；
不要通过关闭启动前构建来运行旧程序。VS重新加载预设后，选择对应的 `Editor … (daily)`
和 `SenTwinEditor` 启动项。配置下拉框和构建预设下拉框是两项选择，不能只看启动程序名。

原生 `*Tests` 可执行目标仍注册于 CTest、仍可单独构建，但默认从 `ALL_BUILD` 排除。
因此即使 IDE 发出未指定 target 的构建，也不再默认编译全部原生回归程序。
需要恢复旧策略可显式配置 `-DSENTWIN_BUILD_TESTS_BY_DEFAULT=ON`，无需删除源码。
托管项目中已有的测试工程仍可能随原有 `SenTwinManaged` 事务做增量构建，不能说所有
测试依赖都已移除。

日常不要选择 VS 的“安装版”启动项。安装/全测试/RelWithDebInfo 的菜单预设已移除，
但对应构建能力、源码和产物没有删除。仅在需要整理可分发目录时显式执行：

```powershell
cmake --preset windows-release
cmake --build build/sentwin --config Release --target SenTwinHub SenTwinEditorInstall --parallel 6
```

上述显式目标准备 Hub、Editor、Player 模板和托管发布目录，
通过 `SenTwinEditorInstall` 安装 Editor 组件到
`build/sentwin/install/windows-release/Editors/0.1.0/`。Debug 对应 `windows-debug` 和 `--config Debug`。
`SenTwinEditorInstall` 显式启用开发共存校验，允许同一前缀下已有 Hub；必需文件、
SDK 泄漏和项目数据检查仍生效。普通组件安装及 CPack/发行包默认保持严格隔离校验。
本地安装前缀不再默认使用 Program Files，不需要管理员权限。`--install` 本身不会构建
缺失文件，所以首次安装不要直接跳过依赖构建。多个配置仍共享 build 树，命令行安装前
应先配置同名 Configure Preset，确保缓存中的安装前缀匹配；不并行切换配置/构建。

如果需要完整产品及所有原生测试，显式使用
`cmake --build build/sentwin --config Debug --target ALL_BUILD SenTwinAllTestsBuild --parallel 6`，
Release 则替换 `--config Release`。这才是可能较慢的完整回归准备，不是日常 F5。
RelWithDebInfo 仍可通过 `--config RelWithDebInfo --target SenTwinEditor` 显式构建，不占日常菜单。

Release daily 与 Hub 的开发候选入口现在均使用明确的源码资源、Shader 和托管输出路径；
启动路径定义仅作用于 main.cpp，不触发全部 Editor 源文件重编译。安装后的 Editor
优先使用自身资源和托管运行时，仍执行安装 Manifest 校验，不依赖源码目录。
本机 `.vs/launch.vs.json` 可提供明确的 `SenTwin Editor (Release)` / `(Debug)` 启动项，
项目参数属于本机设置；切换项目时修改 `--project`，不写入公共源码配置。

Hub 需要单独选择 `SenTwinHub.exe` 作为启动目标，或从 PowerShell 运行。

## 5. 运行 Editor 与 Hub

运行 Hub：

```powershell
.\build\Debug\SenTwinHub.exe
```

使用明确项目运行 Editor：

```powershell
.\build\Debug\SenTwinEditor.exe --project "D:\SenTwinProjects\Factory\Factory.project"
```

Release：

```powershell
.\build\Release\SenTwinEditor.exe --project "D:\SenTwinProjects\Factory\Factory.project"
```

正式项目启动不依赖进程 Current Working Directory。开发构建仍保留有限兼容入口，但新测试和正式使用应优先传入 `.project`。

## 6. 自动化测试

列出测试：

```powershell
ctest --test-dir build -C Debug -N
```

运行全部 Debug 测试：

```powershell
cmake --build build/sentwin --config Debug --target SenTwinAllTestsBuild --parallel 6
ctest --test-dir build/sentwin -C Debug --output-on-failure
```

运行指定测试：

```powershell
cmake --build build --config Debug --target <对应测试目标> --parallel 6
ctest --test-dir build -C Debug -R "EditorCommand|Hub|Project" --output-on-failure
```

Release 回归：

```powershell
cmake --build build/sentwin --config Release --target SenTwinAllTestsBuild --parallel 6
ctest --test-dir build/sentwin -C Release --output-on-failure
```

测试数量随功能和配置变化，应以 `ctest -N` 的实际输出为准；日常构建成功不代表这些测试已运行。

### 修改范围与最低验证

| 修改范围 | 最低验证 |
| --- | --- |
| 文档 | Markdown、UTF-8、链接和 `git diff --check` |
| Core/Project/Hub 数据模型 | 对应单元测试 + SenTwinHub Debug 构建 |
| Editor UI/Scene/Command | 对应测试 + SenTwinEditor Debug 构建 + 手动操作 |
| Asset/Artifact 格式 | Roundtrip/版本测试 + Reimport 验证 |
| Vulkan/Renderer | SenTwinEditor Debug + Validation Layer + 对应测试 |
| 性能优化 | Debug 正确性 + 固定场景 Release 对比 |
| Packaging | Release 构建 + 包布局验证 + 独立目录启动 |

## 7. Shader

`SenTwinEditor` 依赖 `CompileShaders`。正常构建 Editor 时会先编译 Shader。修改 Shader 后应重新构建该目标，不要直接依赖旧 `.spv`。

正式 Editor 从自身安装目录的 `shaders/` 读取编译结果；项目 Shader 和 Editor 内置 Shader 不应混用路径职责。

## 8. 发布包

项目定义两个独立发布组件：

```text
SenTwinHub-<version>-windows-x64.zip
SenTwinEditor-<version>-windows-x64.zip
```

构建 Release：

```powershell
cmake --preset windows-release
cmake --build --preset windows-release --target SenTwinHub SenTwinEditor
```

生成 CPack ZIP：

```powershell
cpack --config build/CPackConfig.cmake -C Release -G ZIP
```

生成带 Manifest 与文件校验的本地 Editor Distribution Package：

```powershell
cmake --build build --config Release --target SenTwinEditorDistributionPackage
```

正式目录逻辑为：

```text
SenTwin/
├── Hub/
│   ├── SenTwinHub.exe
│   └── Resources/
└── Editors/
    └── <version>/
        ├── SenTwinEditor.exe
        ├── EditorManifest.json
        ├── ManagedLicenses.json
        ├── Runtime/dotnet/          # 私有 .NET 10 Runtime + hostfxr
        ├── Managed/                 # ScriptCore / ScriptHost + deps/runtimeconfig
        ├── Tools/SenTwin.ScriptCompiler/ # ScriptCompiler + Roslyn
        ├── Licenses/Managed/
        ├── assets/editor/
        ├── shaders/
        └── Templates/
```

发布包不得包含源码、测试项目、SDK、NuGet Cache、`build/`、`Library/`、`Logs/`、`Temp/`、`_CPack_Packages/` 或开发资产。Editor 使用包内固定版本的 .NET 10 Runtime；Hub 不包含或初始化脚本 Runtime。完整边界见 [packaging.md](packaging.md)。打包后必须在独立解压目录、非仓库工作目录中启动验证。

## 9. 日志与诊断

- User Project 日志位于对应 `ProjectContext::LogsRoot`。
- Hub 日志位于 `%LOCALAPPDATA%/SenTwin/Hub/` 下的日志目录。
- Editor 用户级日志与 Session 位于 `%LOCALAPPDATA%/SenTwin/Editor/`。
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

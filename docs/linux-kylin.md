# SenTwinHub 与 SenTwinEditor：麒麟 Linux

面向发行包用户的安装步骤见 [麒麟 Linux 用户安装指南](linux-user-installation.md)，
包含运行库、驱动、执行权限及启动命令。本文主要记录源码构建与适配验证。

目标环境为银河麒麟桌面 V10 SP1 2503、x86_64。Windows 开发机可以通过 SSH
传输源码和发行包，但原生程序、依赖和私有 .NET Runtime 必须在 Linux 环境构建。
Hub 使用 OpenGL；Editor 使用 Vulkan。VMware 虚拟显卡并不等同于宿主机的物理显卡。

## 使用已构建的发行包

本次测试包为 `SenTwinHub-0.1.0-linux-x64.zip` 和
`SenTwinEditor-0.1.0-linux-x64.zip`。在麒麟桌面中安装文件选择、剪贴板和窗口激活工具：

```bash
sudo apt install -y unzip kdialog xclip xdotool
```

将两个 ZIP 放在当前目录，再解压为以下布局。目标目录应为空，避免混入旧版本文件：

```bash
mkdir -p "$HOME/SenTwinDistribution/Editors/0.1.0"
unzip SenTwinHub-0.1.0-linux-x64.zip -d "$HOME/SenTwinDistribution"
unzip SenTwinEditor-0.1.0-linux-x64.zip -d "$HOME/SenTwinDistribution/Editors/0.1.0"
"$HOME/SenTwinDistribution/Hub/SenTwinHub"
```

也可以先解压 Hub，通过安装页面选择 Editor ZIP。首次创建项目时，在 Editor
版本列表中选择 `0.1.0 / Linux / x64`。安装包包含运行和编译项目脚本需要的私有
.NET Runtime 与编译器，目标机无需安装 .NET SDK 或 C++ 编译器。
图形驱动及系统运行库仍需由系统提供；KYSEC 执行标记按下文说明处理。

## 构建环境

安装系统开发包和桌面工具：

```bash
sudo bash scripts/linux/install-system-deps.sh
```

文件选择优先使用 Qt 的 `kdialog`，缺少时尝试 `zenity`。本次麒麟 2503 虚拟机的
系统 Zenity 在独立运行文件选择器时也发生段错误，因此使用 KDialog 完成目录选择。

麒麟仓库默认 GCC 9 和 CMake 3.16 不满足当前工程需求。本次测试使用用户目录中的
GCC 14.4、CMake 4.5、Ninja，以及 .NET 10 SDK。编译器和工具可通过独立的
conda-forge 环境准备；无需替换系统编译器。示例目录为：

```text
~/sentwin-tools/compiler/  # gxx_linux-64=14、cmake、ninja
~/sentwin-tools/dotnet/    # Linux x64 .NET 10 SDK
~/sentwin-tools/vcpkg/     # cmake/linux/vcpkg.json 指定的 baseline
```

`scripts/linux/activate-toolchain.sh` 对应此目录结构。使用系统安装的现代编译器时，
也可以自行设置 CC、CXX、PATH 和 VCPKG_ROOT，不必使用该辅助脚本。

KYSEC 可能阻止执行刚下载或编译的文件。可使用 `kysec_get -n exectl <文件>`
检查原因，并仅对已经核对来源的本次工具或构建输出使用
`kysec_set -n exectl -v verified <文件>`。辅助编译器脚本通过
`SENTWIN_KYSEC_LABEL_OUTPUTS=1` 为该次编译产生的输出设置执行标记；不修改全局安全策略。
如果用户没有设置标记的权限，需要系统管理员处理相应文件。

## 编译与安装

在 Linux 源码目录执行：

```bash
source scripts/linux/activate-toolchain.sh
chmod +x scripts/linux/compiler-wrapper.sh
cmake --preset linux-release \
  -DSENTWIN_DOTNET_EXECUTABLE="$SENTWIN_TOOLS_ROOT/dotnet/dotnet" \
  -DCMAKE_BUILD_RPATH="$SENTWIN_COMPILER_PREFIX/lib"
cmake --build --preset linux-release
cmake --build build/sentwin/linux-release --target SenTwinEditorInstall
cmake --install build/sentwin/linux-release --component Hub
```

依赖由 `cmake/linux/vcpkg.json` 固定版本，并启用 ImGui 的 docking、GLFW、
OpenGL3 和 Vulkan 后端。虚拟机内存较少时保持两任务并发，避免编译 Assimp/Jolt
以及 Editor 时耗尽内存。Linux 与 Windows 使用不同构建目录和托管中间文件；
不要把 Windows 的 `bin/obj` 或 CMake 缓存复制到 Linux。

安装目录位于 `build/sentwin/install/linux-release`，包含 `Hub/SenTwinHub`
和 `Editors/<version>/SenTwinEditor`。Editor 自带 Managed、脚本编译器、私有 .NET
Runtime、字体、Shader、模板及许可证。Hub 不携带项目脚本运行时。

Linux 可执行文件使用 `$ORIGIN/lib` 查找随包应用库与编译器运行库；glibc、
桌面显示服务和 OpenGL/Vulkan 驱动由目标系统提供。Linux Editor 包保留 ZIP 格式，
以便 Hub 安装版本；解压器恢复 ZIP 中记录的执行位。

分别生成 Editor 与 Hub 包：

```bash
cmake --build build/sentwin/linux-release --target SenTwinEditorDistributionPackage
(cd build/sentwin/linux-release && \
  cpack -G ZIP -C Release --config CPackConfig.cmake -D CPACK_COMPONENTS_ALL=Hub)
```

Editor 分发目标生成根目录直接包含 `SenTwinEditor` 的 ZIP，供 Hub 安装。
请保持上述组件分开打包；同时打包两个 CPack 组件会生成另一种 Editor 目录布局，
且可能覆盖同名的 Editor 分发 ZIP。

## 验证

平台基础测试可独立于完整引擎构建：

```bash
cmake -S tests/platform -B build/linux-platform -G Ninja
cmake --build build/linux-platform --parallel 2
ctest --test-dir build/linux-platform --output-on-failure
```

`vulkaninfo` 应能枚举实际 Vulkan 设备。VMware 测试机当前提供 Mesa lavapipe
软件实现，报告 Vulkan 1.1.182 且不支持各向异性过滤；其帧率不能代表物理显卡性能。
必须分别记录 Hub 图形启动、Editor 场景显示、项目创建/重开、脚本编译、Play/Stop、
文件选择、正常关闭以及解压包从无关工作目录启动的结果。

### 2026-11-23 本次验证结果

在上述麒麟虚拟机完成以下检查。系统已经安装构建依赖，此结果不代表未经准备的
全新系统验证。解压验收目录位于 `~/SenTwinAcceptance-20261123`，独立于源码目录。

| 检查 | 结果 |
| --- | --- |
| Linux Release 原生构建 | Hub 与 Editor 均通过 |
| 托管构建与测试 | 通过 |
| Linux 平台与脚本测试 | 3 项通过，覆盖哈希、进程取消/回收、中文路径编译与脚本移动身份 |
| 使用安装包内编译器及 Runtime 的独立测试 | 3 项通过，PATH 排除 SDK/C++ 工具链 |
| Editor ZIP 清单 | 356 个文件的大小与 SHA256 匹配；原生程序及 .NET apphost 执行位保留 |
| 解压目录启动 | Hub/Editor 均从 `/tmp` 启动，未设置 LD_LIBRARY_PATH 或 DOTNET_ROOT |
| Hub 创建项目及启动 Editor | 创建 `麒麟 Linux Smoke`，启动解压目录中的 Editor，通过 |
| 文件选择与中文路径 | KDialog 选择目录、保存 `验收场景.scene`，通过 |
| 场景编辑与重开 | 新建 Cube、保存、关闭后经 Hub 重开；恢复 3 个场景对象及脚本组件，通过 |
| 项目 C# 编译 | 包内编译器自动编译 1 个测试脚本，DiagnosticCount=0 |
| Play/Stop | 场景与游戏视图显示；脚本 OnEnable/Update/OnDisable 均执行，911 次 Update，异常数为 0 |
| 正常关闭 | Editor 清理项目与 GPU 资源；Hub 记录 lifecycle completed normally |

脚本源码与 DLL 的后台核对完成前，首次 Play 会提示稍后再次点击；验收按提示再次
点击进入运行。另观察到 Play 中 Inspector 显示 `Script target is no longer available`，
虽然本次测试脚本仍持续执行且异常数为 0，此显示问题需要后续排查。

`MockAccount` 示例可打开和编译，但其 `MockAccountPage.OnEnable` 调用
`RuntimeUI.InputField` 时出现 `InvalidHandle`，尚未确认是否为 Linux 特有问题；
该示例的 Play 不计为验收通过。中文输入法候选窗/预编辑、文件导入的完整格式集合、
实际业务项目和长期稳定性仍需后续测试。

当前适配范围为 Linux Hub、Editor 与 Editor 内的 Play；独立 Player 导出仍为
Windows 专属。Linux Build Settings 会禁用导出按钮并显示原因，不产生伪 Linux 包。
ARM64、其他麒麟版本、物理 GPU 驱动、中文输入法的候选窗/预编辑尚需单独验收。

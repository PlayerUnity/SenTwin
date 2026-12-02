# SenTwinHub 和 SenTwinEditor 麒麟 Linux 安装指南

第一次配置系统，请先阅读 [从零环境搭建教程](linux-environment-from-zero.md)。
教程逐项说明系统库、.NET、C#、图形环境的安装与验证；本文保留完整运行依赖和排障细节。

版本：0.1.0 Linux x64 测试版\
更新日期：2026-11-23\
适用对象：拿到发行包后，需要在新安装的银河麒麟桌面系统上使用 Hub 和 Editor 的用户。

用户安装系统运行库、桌面工具和匹配显卡的驱动后，即可解压启动 SenTwinHub，
再通过 Hub 创建项目并启动 SenTwinEditor。发行包自带项目脚本所需的 .NET Runtime
和 C# 编译器，使用产品不需要从源码编译引擎。

本文命令针对银河麒麟桌面 V10 SP1 2503 的 x86_64 系统及其 apt 软件源。
命令中的 `$HOME` 表示当前登录用户的主目录，不需要替换为固定用户名。

## 1 安装前确认系统

在麒麟桌面中打开终端，执行：

```bash
cat /etc/os-release
uname -m
getconf GNU_LIBC_VERSION
printf '会话类型=%s\n显示连接=%s\n' "$XDG_SESSION_TYPE" "$DISPLAY"
```

| 项目 | 当前发行包的使用条件 |
| --- | --- |
| 系统 | 已验证银河麒麟桌面 V10 SP1 2503 |
| CPU 架构 | `uname -m` 应为 `x86_64`，对应发行包中的 `x64` |
| glibc | 已验证系统为 2.31；其他版本尚未完成验收 |
| 桌面 | 优先使用 X11 会话；纯命令行服务器系统不具备完整运行条件 |
| Hub 图形能力 | OpenGL 3.3 或以上，并安装系统 Vulkan 加载库 |
| Editor 图形能力 | 可枚举并创建图形设备的 Vulkan 驱动，建议支持 Vulkan 1.2 或以上 |
| 权限 | 安装系统依赖需要 sudo；解压和启动使用普通用户 |
| 存储 | 安装目录和项目目录可写，且所在文件系统允许执行程序 |

当前包不能直接用于 ARM64、龙芯 LoongArch 或其他 CPU 架构。其他 Linux 发行版的
包名、系统库和显卡驱动不同，不能把本文的 apt 命令当成通用安装命令。

Editor 当前按 Vulkan 1.2 创建实例。本次 VMware 验证中，Mesa 软件设备报告
Vulkan 1.1.182 且实际启动成功；这一结果不等于所有 Vulkan 1.1 设备都受支持。

## 2 哪些环境需要用户安装

| 环境 | 来源 | 用途 |
| --- | --- | --- |
| glibc 和系统基础库 | 麒麟系统及 apt 软件源 | 加载 Linux 原生程序 |
| OpenGL GLX 和 OpenGL 分发库 | 系统及显卡驱动 | Hub 窗口和界面渲染 |
| Vulkan 加载库及匹配驱动 | 系统及显卡厂商 | Editor 渲染；Hub 也链接加载库 |
| X11 桌面运行库 | 系统及 apt 软件源 | 窗口、输入及桌面交互 |
| ICU OpenSSL 等运行库 | 系统及 apt 软件源 | 私有 .NET 的全球化、加密及网络能力 |
| kdialog | apt 软件源 | 选择项目目录、打开文件及保存场景 |
| xclip | apt 软件源 | X11 剪贴板及复制路径 |
| xdotool | apt 软件源 | Hub 激活已打开的 Editor 窗口 |
| xdg-utils | apt 软件源 | 打开文件夹和交给桌面应用打开文件 |
| unzip | apt 软件源 | 解压发行包 |

发行包已包含：应用所需的 C++ 运行库 `libstdc++.so.6` 和 `libgcc_s.so.1`、
原生哈希使用的 `libcrypto.so.1.1`，以及 Editor 的私有 .NET 10 Runtime、C# 编译器、
SenTwin.ScriptCore、字体、Shader、模板和相关资源。不要拆开这些目录单独复制程序。

普通用户不需要安装 GCC、G++、CMake、Ninja、vcpkg、.NET SDK、Visual Studio、
Vulkan SDK、glslang-tools 或 `*-dev` 开发包。SSH 和 VMware 也不是产品运行依赖；
SSH 仅用于远程传输或协助测试，VMware 仅用于虚拟机测试。

## 3 安装系统运行依赖

确保能访问当前麒麟版本对应的软件源，在桌面终端执行：

```bash
sudo apt update
sudo apt install -y \
  libc6 libstdc++6 libgcc-s1 \
  libgl1 libglx0 libopengl0 libegl1 libgl1-mesa-dri \
  libvulkan1 \
  libx11-6 libxrandr2 libxinerama1 libxcursor1 libxi6 \
  libxext6 libxrender1 libxcb1 libxkbcommon0 \
  libicu66 libssl1.1 zlib1g libgssapi-krb5-2 ca-certificates \
  unzip kdialog xclip xdotool xdg-utils
```

这是面向本版麒麟的建议运行依赖集合，apt 会处理相应的传递依赖。
已经安装且满足要求的包不会重复安装。安装过程中的密码在系统终端输入。
系统 C++ 运行库用于桌面工具和其他系统组件；SenTwin 原生应用优先使用随包的版本。

如果提示找不到 `libicu66`、`libssl1.1` 或其他包，先确认系统版本和软件源是否
与本文一致。不要添加其他发行版的软件源、手工替换 glibc 或把不同 SONAME 的库
强行建立软链接。其他系统版本需要重新确认对应依赖及兼容性。

另安装图形诊断工具，供下一步检查使用：

```bash
sudo apt install -y mesa-utils vulkan-tools
```

本次麒麟测试机的系统 Zenity 文件选择器曾独立发生段错误，所以推荐安装
`kdialog`。仅安装 `zenity` 不作为本版的推荐方案。

## 4 安装和检查图形驱动

### 4.1 物理计算机

根据机器实际显卡，通过麒麟的驱动管理工具或厂商提供的麒麟适配驱动安装图形驱动。
NVIDIA 独立显卡应使用与其型号和内核匹配的驱动；Intel 或 AMD 机器通常使用系统
Mesa 驱动。驱动安装后，按系统提示重启，再登录桌面。

使用 Mesa 驱动的机器可以安装发行版提供的 Vulkan 驱动包：

```bash
sudo apt install -y mesa-vulkan-drivers
```

该命令不能替代 NVIDIA 专有驱动，也不能保证所有国产显卡都支持当前 Editor。
只安装 `libvulkan1` 提供的是加载器，还必须有能够识别实际图形设备的驱动。

### 4.2 VMware 虚拟机

在麒麟虚拟机中执行：

```bash
sudo apt install -y mesa-vulkan-drivers open-vm-tools-desktop
```

VMware 的虚拟显卡与宿主机物理显卡不同，开启 3D 加速也不等于获得宿主机的 Vulkan
能力。本次测试通过 Mesa 的 lavapipe 或 llvmpipe 软件实现运行 Editor，适合检查
功能流程，帧率不能代表真实显卡性能。`open-vm-tools-desktop` 用于桌面集成，
不是 Editor 的渲染驱动。

### 4.3 确认图形能力

在已登录的桌面终端执行：

```bash
glxinfo -B
vulkaninfo > "$HOME/sentwin-vulkaninfo.txt" 2>&1
head -n 60 "$HOME/sentwin-vulkaninfo.txt"
```

`glxinfo -B` 中应能看到 OpenGL renderer 和版本，Hub 需要 OpenGL 3.3 Core 或以上。
`vulkaninfo` 应成功列出物理或软件图形设备。文件中的 Vulkan Instance Version
与设备的 apiVersion 可能不同，需要同时查看。若没有 Vulkan 设备或报告驱动加载
失败，应先修复驱动，再启动 Editor。`llvmpipe` 或 `lavapipe` 表示软件渲染。

不要在普通 SSH 终端中直接判断桌面能否启动；优先在用户已登录的本地桌面运行。
本版优先验收 X11，Wayland 会话及其剪贴板、窗口激活行为需另行验证。

## 5 准备并校验发行包

向用户提供以下文件，并将它们放入同一个目录，例如 `~/SenTwinPackages`：

```text
SenTwinHub-0.1.0-linux-x64.zip
SenTwinEditor-0.1.0-linux-x64.zip
SHA256SUMS.txt
```

Windows 上可以通过共享目录、U 盘或文件传输复制 ZIP。请将文件复制到麒麟用户
目录后解压，不要在 Windows 上解压后再复制，因为执行权限可能丢失。
VMware 共享盘或部分移动盘还可能禁止执行程序。

文件放好后执行：

```bash
cd "$HOME/SenTwinPackages"
sha256sum -c SHA256SUMS.txt
```

两个 ZIP 都应显示 `OK`。若校验失败，停止安装并重新获取对应文件。
`SHA256SUMS.txt` 应与同一批发行包一起取得，不能混用其他构建的校验值。

## 6 解压安装

以下命令假定两个 ZIP 位于 `~/SenTwinPackages`，首次安装使用的目标目录尚不存在。
安装在当前用户主目录，无需 sudo：

```bash
(
set -eu
cd "$HOME/SenTwinPackages"
SENTWIN_INSTALL_DIR="$HOME/SenTwinDistribution-0.1.0"
mkdir "$SENTWIN_INSTALL_DIR"
mkdir -p "$SENTWIN_INSTALL_DIR/Editors/0.1.0"
unzip SenTwinHub-0.1.0-linux-x64.zip \
  -d "$SENTWIN_INSTALL_DIR"
unzip SenTwinEditor-0.1.0-linux-x64.zip \
  -d "$SENTWIN_INSTALL_DIR/Editors/0.1.0"
)
```

整个命令块可以一起复制，任一步失败会停止。如果 `mkdir` 提示目标目录已存在，
改用新的空目录，或由维护人员检查原目录；不要将新旧版本混合覆盖。

解压后应为以下布局：

```text
~/SenTwinDistribution-0.1.0/
  Hub/
    SenTwinHub
    Resources/
    lib/
  Editors/
    0.1.0/
      SenTwinEditor
      EditorManifest.json
      PackageManifest.json
      Runtime/dotnet/
      Tools/SenTwin.ScriptCompiler/
      Managed/
      Templates/
      assets/
      shaders/
      lib/
```

Hub ZIP 已包含外层 `Hub/`；Editor ZIP 的根目录直接包含 `SenTwinEditor`。
Editor 必须解压到 `Editors/0.1.0/`，与 `Hub/` 同级的 `Editors/` 不能放进 `Hub/`。
也可以只先解压 Hub，在 Hub 安装页面选择同版本的 Linux Editor ZIP；本文采用
手工解压两个组件的方式，方便逐项检查目录。

## 7 检查执行权限和麒麟安全标记

确认四个可执行文件保留执行权限：

```bash
SENTWIN_INSTALL_DIR="$HOME/SenTwinDistribution-0.1.0"
chmod +x \
  "$SENTWIN_INSTALL_DIR/Hub/SenTwinHub" \
  "$SENTWIN_INSTALL_DIR/Editors/0.1.0/SenTwinEditor" \
  "$SENTWIN_INSTALL_DIR/Editors/0.1.0/Runtime/dotnet/dotnet" \
  "$SENTWIN_INSTALL_DIR/Editors/0.1.0/Tools/SenTwin.ScriptCompiler/SenTwin.ScriptCompiler"
```

若系统启用 KYSEC 执行控制，ZIP 不会携带目标机的可信执行标记。
先确认第 5 步的校验成功，再检查：

```bash
command -v kysec_get
command -v kysec_set
kysec_get -n exectl "$SENTWIN_INSTALL_DIR/Hub/SenTwinHub"
kysec_get -n exectl "$SENTWIN_INSTALL_DIR/Editors/0.1.0/SenTwinEditor"
```

仅当系统存在上述工具、启用了对应策略且可信程序被拦截时，对本次已校验的安装
目录设置标记：

```bash
kysec_set -r -n exectl -v verified "$SENTWIN_INSTALL_DIR"
```

本次测试机允许普通用户为其拥有的文件设置该标记。若目标机返回权限不足或策略
不允许，由管理员按本机策略处理此安装目录。不要关闭 KYSEC 全局策略，也不要
对整个主目录或系统目录递归设置可信标记。没有 KYSEC 工具的系统跳过相应命令。

如果 `chmod` 后仍提示 Permission denied，检查安装目录所在文件系统：

```bash
findmnt -T "$SENTWIN_INSTALL_DIR" -o TARGET,FSTYPE,OPTIONS
```

若挂载选项含 `noexec`，请改用允许执行的本地用户目录安装，再按本机策略设置标记。

## 8 启动前检查和启动 Hub

检查原生应用及私有 Runtime 的直接共享库依赖：

```bash
SENTWIN_INSTALL_DIR="$HOME/SenTwinDistribution-0.1.0"
ldd "$SENTWIN_INSTALL_DIR/Hub/SenTwinHub"
ldd "$SENTWIN_INSTALL_DIR/Editors/0.1.0/SenTwinEditor"
ldd "$SENTWIN_INSTALL_DIR/Editors/0.1.0/Runtime/dotnet/dotnet"
```

输出中不应出现 `not found`。ICU、桌面扩展库和部分 .NET 库由运行时动态加载，
所以 ldd 检查通过后，仍需完成下一节的实际启动和脚本验证。

确认私有 Runtime 可执行：

```bash
"$SENTWIN_INSTALL_DIR/Editors/0.1.0/Runtime/dotnet/dotnet" --list-runtimes
```

应看到位于安装目录内的 `Microsoft.NETCore.App 10.0.x`。当前包携带 10.0.15。
无需运行系统的 `dotnet` 命令，也无需设置全局 `DOTNET_ROOT` 或 `LD_LIBRARY_PATH`。

使用普通用户，在麒麟桌面终端启动：

```bash
"$HOME/SenTwinDistribution-0.1.0/Hub/SenTwinHub"
```

不要使用 `sudo` 启动 Hub 或 Editor。Hub 需要能写入同级的 `Editors` 目录，
项目目录和用户配置目录也应归当前用户所有。

## 9 创建项目并启动 Editor

1. 在文件管理器创建用于保存项目的目录，例如 `~/SenTwinProjects`。
2. 在 Hub 点击“创建项目”，输入项目名称。
3. 点击“浏览”，选择项目父目录。新项目会放在父目录下自己的文件夹中。
4. 展开 Editor 版本列表，选择 `0.1.0 / Linux / x64`。若尚未选择，必须手动选中。
5. 选择空项目模板，勾选创建后在 Editor 中打开，然后点击“创建”。
6. 等待 Editor 显示场景、层级、项目及检查器面板。
7. 创建 Cube，保存为 `Assets/scenes/验收场景.scene`。
8. 点击 Play，再点击同一运行按钮停止。若提示正在后台核对脚本，等核对完成后再点 Play。
9. 关闭 Editor，再从 Hub 打开该项目，确认场景可恢复。

创建项目父目录也可使用：

```bash
mkdir -p "$HOME/SenTwinProjects"
```

已有项目可以由 Hub 的“打开项目”选择 `.project` 文件。不要直接选择 Windows
的 `.exe`，也不要将 Windows 的构建缓存当作 Linux 安装内容。

## 10 首次安装验收

| 检查项 | 通过标准 |
| --- | --- |
| 安装包 | 两个 ZIP 的 SHA256 校验通过 |
| 共享库 | ldd 输出没有 not found |
| 图形环境 | Hub 正常显示；Editor 能创建 Vulkan 设备并显示场景 |
| 桌面工具 | Hub 浏览目录和 Editor 保存场景的选择窗口可用 |
| 中文路径 | 中文项目名和 `.scene` 文件可保存并重开 |
| C# 脚本 | 项目内创建或修改脚本后自动编译成功 |
| Play 和 Stop | 能进入运行并停止；日志没有脚本异常 |
| 重启程序 | 正常关闭后，经 Hub 能再次打开已保存项目 |

本次已在安装过构建依赖的麒麟虚拟机上验证上述基本流程，并使用排除 SDK 和 C++
工具链的 PATH 启动解压版程序。本文运行依赖清单还需要在全新麒麟镜像上完成一次
完整复核，不能将现有虚拟机结果等同于全新系统认证。

## 11 常见问题处理

### 11.1 找不到共享库

按 ldd 缺失项检查系统包：`libOpenGL.so.0` 对应 `libopengl0`，`libGLX.so.0`
对应 `libglx0`，`libvulkan.so.1` 对应 `libvulkan1`。
如果缺少 `libcrypto.so.1.1` 或出现 `GLIBCXX_* not found`，先检查随包 `lib/`
目录是否完整，是否只复制了单个可执行文件，或是否启动了错误版本。

若提示 `GLIBC_* not found`，先核对系统与本包的兼容性；不要手工覆盖系统 libc。

### 11.2 Hub 可以打开但 Editor 无法启动

Hub 使用 OpenGL，Editor 使用 Vulkan，前者可用不代表后者的驱动可用。
重新检查 `vulkaninfo` 的输出、显卡型号与驱动，并确认安装的是 Linux x64 Editor。

### 11.3 点击浏览或保存没有文件选择窗口

确认已安装 KDialog：

```bash
command -v kdialog
kdialog --getexistingdirectory "$HOME"
```

第二条命令会打开目录选择窗口，可以点击取消退出。本机若只有 Zenity，优先按第 3
节安装 KDialog。本次旧系统 Zenity 的崩溃属于已发现的桌面兼容问题。

### 11.4 脚本编译提示 Permission denied 或找不到 ICU

同时检查私有 `dotnet` 和 `Tools/SenTwin.ScriptCompiler/SenTwin.ScriptCompiler`
的执行权限、KYSEC 标记以及 `libicu66` 是否安装。不要仅为 Hub 主程序设置执行权限。
不建议用 `DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1` 绕过 ICU 安装。

### 11.5 程序启动后一闪而过

从桌面终端启动并保留输出：

```bash
"$HOME/SenTwinDistribution-0.1.0/Hub/SenTwinHub" \
  > "$HOME/sentwin-hub-startup.log" 2>&1
```

默认 Hub 日志位于 `~/.config/SenTwin/Hub/Logs/`，Editor 项目日志位于
`<项目目录>/Logs/`。若设置了 `XDG_CONFIG_HOME`，Hub 配置和日志基于该目录定位。
排查时提供启动日志、系统版本、CPU 架构、`glxinfo -B` 和 `sentwin-vulkaninfo.txt`。

### 11.6 内网或离线安装

两个 ZIP 包含应用及私有 .NET，核心编辑和脚本编译可在依赖齐全后离线运行。
系统依赖仍需通过管理员准备的麒麟本地软件源或离线安装介质提供，并包含 Qt 等
传递依赖。仅复制第 3 节列出的少量顶层 `.deb` 文件可能不完整；配置好同版本本地
源后，仍使用相同的 apt 安装命令。

## 12 当前测试版范围

当前交付范围为 SenTwinHub、SenTwinEditor 和 Editor 内的 Play。Linux 独立
SenTwinPlayer 导出尚未实现。物理 GPU、其他 CPU 架构、其他麒麟版本、Wayland、
输入法候选窗及完整业务项目需单独验收。

已知问题包括 Play 中脚本 Inspector 可能显示 `Script target is no longer available`，
以及 MockAccount 示例在 `RuntimeUI.InputField` 调用处出现 `InvalidHandle`。
这些问题不能通过重复安装 .NET SDK 解决；请结合项目日志反馈给开发人员。

维护人员如需从源码构建，请另参阅 [麒麟 Linux 构建与验证记录](linux-kylin.md)。
本文的用户运行依赖安装命令与 `scripts/linux/install-system-deps.sh` 的源码构建
依赖用途不同。

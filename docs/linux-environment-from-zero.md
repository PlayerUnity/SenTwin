# SenTwin 麒麟 Linux 从零环境搭建教程

适用系统：银河麒麟桌面 V10 SP1 2503，x86_64。\
适用产品：SenTwinHub 和 SenTwinEditor 0.1.0 Linux x64 测试版。\
更新日期：2026-11-23。

本文从刚装好麒麟、尚未准备开发环境开始，逐项说明要装什么、安装命令和成功标准。
第 1 至 8 节准备产品运行环境；第 9 至 11 节另外安装完整的 .NET 和 C# 开发环境，
并实际编译运行一个 C# 程序。

## 先弄清楚需要哪些环境

| 环境 | 用途 | 安装方式 |
| --- | --- | --- |
| 麒麟图形桌面与 X11 | 显示 Hub 和 Editor 窗口 | 安装麒麟桌面版并登录桌面 |
| Linux 基础运行库 | 加载原生程序 | 第 2 节 apt 安装 |
| ICU OpenSSL 等系统库 | 支持 .NET 的语言区域、加密等功能 | 第 3 节 apt 安装 |
| OpenGL Vulkan 和显卡驱动 | Hub 界面和 Editor 场景渲染 | 第 4 节安装 |
| KDialog 等桌面工具 | 选择文件、保存场景、复制路径 | 第 5 节 apt 安装 |
| .NET 10 Runtime | 运行 Editor 的 C# 代码 | 当前 Editor 包已包含，第 7 节检查 |
| C# 编译器 | 将项目的 .cs 文件编译成 DLL | 当前 Editor 包已包含，第 7 节检查 |
| .NET 10 SDK | 在终端创建、编译和运行独立 C# 项目 | 需要独立开发时按第 9 节安装 |
| 文本或代码编辑器 | 编写 .cs 文件 | 第 1 节安装 nano，第 11 节介绍 VS Code |

**C#、Runtime 和 SDK 的关系：** C# 是编程语言；Runtime 负责运行程序；SDK 包含
开发工具、C# 编译器和相应 Runtime。安装 .NET SDK 后就能在终端编译和运行 C#，
不需要再找一个单独的“C# 安装包”。代码编辑器负责编辑文本，与编译器是不同工具。

**当前产品的特别之处：** Editor 自带私有 Runtime 和 C# 编译器，所以只在 Editor
内编写、编译、运行项目脚本时，不要求另外安装系统 SDK。下面仍给出完整 SDK 安装
步骤，供需要终端开发或外部开发工具的人使用。

使用发行包不需要 GCC、G++、CMake、Ninja、vcpkg 或 Vulkan SDK；这些属于编译
引擎源码所需的工具。SSH、VMware 也不是产品运行的必装组件。

## 1 打开终端 联网并安装基础工具

使用安装麒麟时创建的普通用户登录图形桌面，在应用菜单打开“终端”。本文命令均
在该终端执行，代码块可以复制，不需要输入额外的命令提示符。

sudo 用于安装系统组件，需要输入当前用户的密码；输入时一般不显示字符，输入
完成按回车即可。启动 Hub 和 Editor 本身不要使用 sudo。

先确认系统：

```bash
cat /etc/os-release
uname -m
getconf GNU_LIBC_VERSION
printf '会话类型=%s\n显示连接=%s\n' "$XDG_SESSION_TYPE" "$DISPLAY"
```

成功标准：麒麟桌面版本符合要求，架构为 `x86_64`；本次验证系统 glibc 为 2.31。
优先使用 X11 会话。ARM64、LoongArch 不能直接运行本次 x64 包；只有命令行的
服务器系统也不能只装 .NET 就获得编辑器图形界面。

确保浏览器可以联网，然后执行：

```bash
sudo apt update
sudo apt install -y ca-certificates curl tar gzip unzip nano
```

curl 用于下载，tar、gzip、unzip 用于解压，nano 用于编辑代码。检查：

```bash
curl --version
tar --version
unzip -v
nano --version
```

成功标准：各命令输出版本。若 apt update 出现持续的域名解析或仓库错误，先解决
网络和麒麟软件源问题。内网机器应使用管理员准备的同版本本地源；不要添加其他
发行版的软件源代替。

## 2 安装 Linux 基础运行库

```bash
sudo apt install -y libc6 libstdc++6 libgcc-s1
```

它们用于加载原生应用和桌面工具。SenTwin 应用还会优先使用发行包内的 C++ 运行库，
因此用户不需要安装 C++ 编译器。检查：

```bash
dpkg-query -W -f='${Package}: ${Status}\n' libc6 libstdc++6 libgcc-s1
```

成功标准：每一项显示 `install ok installed`。已安装且符合要求的包无需重复处理。

## 3 安装 .NET 依赖的系统库

这一步安装 .NET 底层系统依赖，Runtime 和 SDK 的准备在后面的专节说明。

```bash
sudo apt install -y \
  libicu66 libssl1.1 zlib1g libgssapi-krb5-2 ca-certificates tzdata
```

ICU 支持语言和区域处理，OpenSSL 支持加密和安全连接，其余包提供压缩、认证、证书
和时区数据。即使 Editor 自带 .NET Runtime，底层系统库仍需由系统提供。

检查：

```bash
dpkg-query -W -f='${Package}: ${Status}\n' \
  libicu66 libssl1.1 zlib1g libgssapi-krb5-2 ca-certificates tzdata
```

成功标准：每一项显示 `install ok installed`。这里的包名针对麒麟 V10 SP1 2503。
如果找不到 libicu66 或 libssl1.1，先核对系统与软件源；不要手工替换 glibc，也不要
把不同版本的库强行建立同名软链接。

## 4 安装 OpenGL Vulkan 和显卡驱动

### 4.1 安装图形运行库

```bash
sudo apt install -y \
  libgl1 libglx0 libopengl0 libegl1 libgl1-mesa-dri libvulkan1 \
  libx11-6 libxrandr2 libxinerama1 libxcursor1 libxi6 \
  libxext6 libxrender1 libxcb1 libxkbcommon0
```

Hub 使用 OpenGL 3.3 Core 或以上。当前 Hub 还链接了 Vulkan 加载库，所以也需要
libvulkan1。Editor 使用 Vulkan；只装加载库，还不等于安装好了驱动。

### 4.2 按机器类型安装驱动

你目前的 VMware 麒麟虚拟机执行：

```bash
sudo apt install -y mesa-vulkan-drivers open-vm-tools-desktop
```

Mesa 提供图形实现；open-vm-tools-desktop 提供虚拟机桌面集成，不是渲染驱动。
VMware 客体看到的是虚拟显卡。不要因为 Windows 宿主机有 NVIDIA 显卡，就在普通
虚拟机里安装宿主机的 NVIDIA 驱动。

物理机使用 Intel 或 AMD 的 Mesa 驱动时，可安装：

```bash
sudo apt install -y mesa-vulkan-drivers
```

物理机使用 NVIDIA 或其他厂商显卡时，通过麒麟驱动管理工具或厂商的麒麟驱动安装
与型号、内核匹配的版本。没有适用于所有显卡的统一驱动安装命令。驱动安装后如
系统提示重启，保存工作并重启，再登录桌面。

### 4.3 检查图形环境

```bash
sudo apt install -y mesa-utils vulkan-tools
glxinfo -B
vulkaninfo > "$HOME/sentwin-vulkaninfo.txt" 2>&1
head -n 60 "$HOME/sentwin-vulkaninfo.txt"
```

成功标准：OpenGL 版本满足要求，Vulkan 成功列出图形设备，没有驱动加载失败。
实例版本和设备 apiVersion 可能不同，需要同时查看。Editor 当前按 Vulkan 1.2
创建实例，建议使用支持 Vulkan 1.2 或以上的驱动。

本次 VMware 中 Mesa 软件设备报告 Vulkan 1.1.182 且实际启动成功；这一结果不能
推广到所有 Vulkan 1.1 设备。lavapipe 或 llvmpipe 表示软件渲染，适合功能检查，
性能不能代表真实显卡。

## 5 安装文件选择窗口 剪贴板和桌面工具

```bash
sudo apt install -y kdialog xclip xdotool xdg-utils
```

KDialog 用于选择项目目录、打开文件及保存场景，xclip 用于 X11 剪贴板，xdotool
用于激活已打开的 Editor，xdg-utils 用于打开目录和调用桌面应用。
apt 会自动安装 Qt 等传递依赖，无需另外安装 Qt 开发包。

检查：

```bash
command -v kdialog
command -v xclip
command -v xdotool
command -v xdg-open
kdialog --getexistingdirectory "$HOME"
```

成功标准：前四项输出路径，最后一项打开目录选择窗口。检查后点击取消即可。
本次系统 Zenity 曾独立崩溃，因此推荐使用 KDialog。

## 6 解压安装 Hub 和 Editor

### 6.1 放入并校验安装文件

```bash
mkdir -p "$HOME/SenTwinPackages"
```

将以下三个文件复制到主目录的 SenTwinPackages 文件夹：

```text
SenTwinHub-0.1.0-linux-x64.zip
SenTwinEditor-0.1.0-linux-x64.zip
SHA256SUMS.txt
```

通过 U 盘、共享目录等传输 ZIP 后，先复制到麒麟本地用户目录。不要先在 Windows
解压再复制程序，也不要直接在可能禁止执行的共享盘上运行。

```bash
cd "$HOME/SenTwinPackages"
sha256sum -c SHA256SUMS.txt
```

成功标准：两个 ZIP 都显示 OK。失败时重新获取文件，不继续安装。

### 6.2 解压到新目录

下面整段可以一起复制，任一步失败会停止：

```bash
(
set -eu
cd "$HOME/SenTwinPackages"
SENTWIN_INSTALL_DIR="$HOME/SenTwinDistribution-0.1.0"
mkdir "$SENTWIN_INSTALL_DIR"
mkdir -p "$SENTWIN_INSTALL_DIR/Editors/0.1.0"
unzip SenTwinHub-0.1.0-linux-x64.zip -d "$SENTWIN_INSTALL_DIR"
unzip SenTwinEditor-0.1.0-linux-x64.zip \
  -d "$SENTWIN_INSTALL_DIR/Editors/0.1.0"
)
```

目录已存在时，换一个新的空目录或请维护人员检查，不混合覆盖。布局应为：

```text
~/SenTwinDistribution-0.1.0/
  Hub/SenTwinHub
  Hub/Resources/
  Hub/lib/
  Editors/0.1.0/SenTwinEditor
  Editors/0.1.0/Runtime/dotnet/
  Editors/0.1.0/Tools/SenTwin.ScriptCompiler/
  Editors/0.1.0/Managed/
  Editors/0.1.0/Templates/
  Editors/0.1.0/assets/
  Editors/0.1.0/shaders/
  Editors/0.1.0/lib/
```

### 6.3 设置执行权限和麒麟执行标记

```bash
SENTWIN_INSTALL_DIR="$HOME/SenTwinDistribution-0.1.0"
chmod +x \
  "$SENTWIN_INSTALL_DIR/Hub/SenTwinHub" \
  "$SENTWIN_INSTALL_DIR/Editors/0.1.0/SenTwinEditor" \
  "$SENTWIN_INSTALL_DIR/Editors/0.1.0/Runtime/dotnet/dotnet" \
  "$SENTWIN_INSTALL_DIR/Editors/0.1.0/Tools/SenTwin.ScriptCompiler/SenTwin.ScriptCompiler"
```

若系统启用 KYSEC，chmod 后仍可能拒绝执行。先检查：

```bash
command -v kysec_get
command -v kysec_set
kysec_get -n exectl "$HOME/SenTwinDistribution-0.1.0/Hub/SenTwinHub"
```

仅当工具存在、程序被执行控制拦截且包已校验时，对本次安装目录设置可信标记：

```bash
kysec_set -r -n exectl -v verified "$HOME/SenTwinDistribution-0.1.0"
```

测试机允许用户对其拥有的文件设置标记；目标机如权限不足，由管理员按本机策略
处理。没有 KYSEC 工具的机器跳过相关命令。不修改全局安全策略。

## 7 安装并检查产品内置的 .NET 和 C# 环境

### 7.1 产品所需的 .NET Runtime 怎么装

**解压完整 Editor 包，就是安装其私有 Runtime 的过程。** 第 6 节完成后，执行：

```bash
"$HOME/SenTwinDistribution-0.1.0/Editors/0.1.0/Runtime/dotnet/dotnet" \
  --list-runtimes
```

成功标准：看到安装目录内的 Microsoft.NETCore.App 10.0.x，本次包携带 10.0.15。
只安装产品时，直接输入 dotnet 可能找不到命令，或者提示没有 SDK；这与上述私有
Runtime 能否工作不同。产品使用完整路径定位它，不要求全局 DOTNET_ROOT 或 PATH。

### 7.2 产品所需的 C# 编译器怎么装

同样由 Editor 包提供，执行以下检查：

```bash
test -x "$HOME/SenTwinDistribution-0.1.0/Editors/0.1.0/Tools/SenTwin.ScriptCompiler/SenTwin.ScriptCompiler" \
  && echo "C# compiler executable is ready"
test -f "$HOME/SenTwinDistribution-0.1.0/Editors/0.1.0/Tools/SenTwin.ScriptCompiler/Microsoft.CodeAnalysis.CSharp.dll" \
  && echo "Roslyn C# compiler library is ready"
test -f "$HOME/SenTwinDistribution-0.1.0/Editors/0.1.0/Managed/SenTwin.ScriptCore.dll" \
  && echo "SenTwin.ScriptCore is ready"
```

成功标准：输出三条 ready 信息。Editor 用这些文件编译项目脚本，不要求用户另装
Mono、mono-devel、csc 或 .NET SDK。文件检查后仍需按下一节实际编译脚本。

如果这些文件缺失，重新校验并解压相同发行版本的完整 Editor 包；安装系统 SDK
不能代替缺失的产品文件。不要随意复制其他 Runtime 覆盖私有目录。

## 8 启动产品并测试一个 C# 脚本

先检查共享库：

```bash
ldd "$HOME/SenTwinDistribution-0.1.0/Hub/SenTwinHub"
ldd "$HOME/SenTwinDistribution-0.1.0/Editors/0.1.0/SenTwinEditor"
ldd "$HOME/SenTwinDistribution-0.1.0/Editors/0.1.0/Runtime/dotnet/dotnet"
```

应没有 not found。ICU 等库通过运行时加载，所以仍需检查实际启动。

```bash
mkdir -p "$HOME/SenTwinProjects"
"$HOME/SenTwinDistribution-0.1.0/Hub/SenTwinHub"
```

在 Hub 创建空项目，浏览选择 SenTwinProjects 为父目录，手动选择
0.1.0 / Linux / x64 版本，勾选创建后打开。Editor 显示后创建 Cube，保存场景。

在该项目 Assets/Scripts 下创建 EnvironmentCheck.cs，内容如下：

```csharp
using SenTwin.ScriptCore;

[ScriptTypeId("environment.check.v1")]
public sealed class EnvironmentCheck : SenTwinBehaviour
{
    public override void OnEnable()
    {
        Debug.Log("SenTwin C# script is running.");
    }
}
```

保存并等待自动编译完成。选中 Cube，通过“添加组件”找到 EnvironmentCheck 并添加，
保存场景后点击 Play；如果提示后台核对中，等完成后再次点击。

成功标准：编译没有错误，控制台或项目 Logs 中出现
`SenTwin C# script is running.`。停止运行，关闭后从 Hub 重开场景。
完成这里即可使用产品内的 C# 功能。

## 9 另外安装完整的 .NET 10 SDK

本节适用于还需要在终端执行 dotnet new、dotnet build、dotnet run，或者开发独立
C# 程序的人。SDK 包含相应 Runtime，安装后不用再重复装一份独立 Runtime。

### 9.1 判断是否已经安装

```bash
command -v dotnet
```

有命令时，再执行：

```bash
dotnet --list-sdks
dotnet --list-runtimes
```

SDK 列表已有可用的 10.0.x 时，可直接去第 10 节验证。没有命令或 SDK 列表为空时，
继续安装。先完成第 1 至 3 节中的下载工具和系统库准备。

### 9.2 下载微软官方安装脚本

```bash
mkdir -p "$HOME/SenTwinTools"
curl -fL https://dot.net/v1/dotnet-install.sh \
  -o "$HOME/SenTwinTools/dotnet-install.sh"
```

成功标准：下载成功，没有网络和证书错误。本节采用微软提供的用户目录安装方法，
不添加其他发行版的软件源。

### 9.3 安装 .NET 10 SDK

```bash
bash "$HOME/SenTwinTools/dotnet-install.sh" \
  --channel 10.0 \
  --architecture x64 \
  --install-dir "$HOME/SenTwinTools/dotnet-sdk" \
  --no-path
```

普通用户执行，不用 sudo。该命令安装 10.0 通道稳定 SDK，具体补丁版本会随通道
更新变化；固定交付应另行固定已验证的版本。安装需联网，脚本不会自动补齐系统
依赖，也不会自动管理以后更新。

这里使用独立目录，避免改变 Editor 的私有 Runtime。若安装完成后确认被 KYSEC
拦截，对来源核实的 SDK 目录按本机策略处理：

```bash
kysec_set -r -n exectl -v verified "$HOME/SenTwinTools/dotnet-sdk"
```

没有 KYSEC 时跳过，权限不足时由管理员处理。

### 9.4 设置当前终端环境变量并验证

```bash
export DOTNET_ROOT="$HOME/SenTwinTools/dotnet-sdk"
export PATH="$DOTNET_ROOT:$DOTNET_ROOT/tools:$PATH"
dotnet --version
dotnet --list-sdks
dotnet --list-runtimes
```

成功标准：版本为 10.0.x，SDK 列表非空，并可看到 .NET 10 Runtime。
这几条 export 只影响当前终端及其子进程。

### 9.5 让新打开的 Bash 终端也能使用

执行下面命令，生成用户环境配置，并在 .bashrc 尚无相应加载行时追加：

```bash
mkdir -p "$HOME/.config/SenTwin"
cat > "$HOME/.config/SenTwin/dotnet-sdk-env.sh" <<'EOF'
export DOTNET_ROOT="$HOME/SenTwinTools/dotnet-sdk"
export PATH="$DOTNET_ROOT:$DOTNET_ROOT/tools:$PATH"
EOF
if ! grep -Fqx 'source "$HOME/.config/SenTwin/dotnet-sdk-env.sh"' "$HOME/.bashrc" 2>/dev/null; then
  printf '\n%s\n' 'source "$HOME/.config/SenTwin/dotnet-sdk-env.sh"' >> "$HOME/.bashrc"
fi
```

关闭并重开终端，再执行 dotnet --version。如果使用其他 shell，需要设置它对应的
启动配置；也可直接运行 `$HOME/SenTwinTools/dotnet-sdk/dotnet`。

通用安装方法参见
[微软 Linux 安装说明](https://learn.microsoft.com/zh-cn/dotnet/core/install/linux-scripted-manual)
和 [dotnet-install 参数说明](https://learn.microsoft.com/zh-cn/dotnet/core/tools/dotnet-install-script)。
使用官方脚本不代表麒麟自动获得微软官方发行版支持，兼容性仍以目标系统实测为准。

## 10 验证 C# 可以编译和运行

SDK 安装好后，不需要再执行“安装 C#”命令。创建一个独立控制台项目进行检查。

### 10.1 创建项目

```bash
mkdir -p "$HOME/SenTwinCSharpExamples"
cd "$HOME/SenTwinCSharpExamples"
dotnet new console --framework net10.0 --name EnvironmentCheck
```

成功标准：生成 EnvironmentCheck 文件夹，包含 EnvironmentCheck.csproj 和 Program.cs。
模板还原可能需要访问 NuGet 网络。目录已有自己的内容时换一个项目名，不使用
--force 覆盖。

### 10.2 编译并运行

```bash
cd "$HOME/SenTwinCSharpExamples/EnvironmentCheck"
dotnet build
dotnet run
```

成功标准：build 成功，run 输出 `Hello, World!`。这证明 SDK、C# 编译器和 Runtime
已经能协同工作。无需另外安装 Mono、Roslyn 包或 Visual Studio。

### 10.3 修改代码并再次运行

```bash
nano "$HOME/SenTwinCSharpExamples/EnvironmentCheck/Program.cs"
```

把内容改为：

```csharp
Console.WriteLine("SenTwin C# environment is ready.");
```

在 nano 中按 Ctrl+O、回车保存，按 Ctrl+X 退出，再执行：

```bash
dotnet run --project "$HOME/SenTwinCSharpExamples/EnvironmentCheck/EnvironmentCheck.csproj"
```

成功标准：输出 `SenTwin C# environment is ready.`。这是独立控制台项目，不是
SenTwin 的 .project 文件，也不代替 Editor 内置脚本编译流程。

## 11 准备编写 C# 的代码编辑器

第 1 节已安装 nano，可以直接编辑 .cs 文件。系统图形文本编辑器同样可以使用。
如果希望获得代码补全等功能，可另外安装 VS Code：

1. 打开 [VS Code 官方下载页](https://code.visualstudio.com/Download)。
2. 选择 Linux x64 的 .deb 包，保存到一个自己能找到的目录。
3. 在文件管理器打开该目录，再在此处打开终端。
4. 执行下面命令，把文件名换成实际下载文件名。

```bash
sudo apt install ./code_实际文件名_amd64.deb
```

5. 启动 VS Code，在扩展面板安装微软的 C# 扩展；C# Dev Kit 按功能和许可需求选择。
6. 打开第 10 节的 EnvironmentCheck 文件夹，检查代码编辑与终端运行。

安装步骤也可对照 [VS Code Linux 安装说明](https://code.visualstudio.com/docs/setup/linux)
和 [VS Code C# 支持说明](https://code.visualstudio.com/docs/languages/csharp)。

本次麒麟尚未单独验收最新版 VS Code 和扩展；若系统版本不满足要求，可以先使用
nano 或系统编辑器。Editor 运行不依赖 VS Code，独立控制台项目的成功也不代表
SenTwin 项目的外部补全工程已经自动配置。

## 12 常见问题和最后检查

| 现象 | 应检查什么 |
| --- | --- |
| apt 找不到包 | 同版本麒麟软件源、网络，先完成 apt update |
| dotnet 找不到命令 | 仅用产品时按第 7 节完整路径检查；命令行 SDK 按第 9 节安装 |
| 提示没有 SDK | Runtime 不等于 SDK，检查 dotnet --list-sdks |
| 找不到 ICU | 第 3 节 libicu66；不使用 invariant 模式代替正常安装 |
| Permission denied | 执行位、KYSEC、安装目录是否位于 noexec 文件系统 |
| libOpenGL.so.0 缺失 | libopengl0 是否安装 |
| libGLX.so.0 缺失 | libglx0 是否安装 |
| libvulkan.so.1 缺失 | libvulkan1 是否安装，并检查实际驱动 |
| GLIBCXX 或 libcrypto 报错 | 包内 lib 目录是否完整，是否只复制了单个程序 |
| Hub 可用但 Editor 不可用 | OpenGL 和 Vulkan 环境不同，重新检查 vulkaninfo |
| 文件选择窗口打不开 | 第 5 节 KDialog 独立检查 |
| dotnet restore 失败 | NuGet 网络与源配置；不等同于 Editor 的编译器缺失 |

Hub 能打开、能创建项目并启动 Editor、场景可保存重开、项目脚本可编译并 Play/Stop，
即完成产品环境准备。再完成第 10 节，则另外具备终端 C# 开发能力。

Hub 默认日志在 ~/.config/SenTwin/Hub/Logs；Editor 项目日志在项目 Logs 目录。
更详细的权限、日志和离线安装处理见 [用户安装与排障指南](linux-user-installation.md)。

现有虚拟机已验证产品及包内 .NET 和编译器，也使用过独立用户目录中的 .NET SDK。
本文完整顺序、最新 10.0 通道及 VS Code 安装尚未在全新镜像逐条重做；交付前应在
目标镜像复核。通用 .NET 安装参数已核对微软文档。

当前为 Linux x64 测试版，独立 SenTwinPlayer Linux 导出尚未实现。其他架构、
麒麟版本、物理 GPU 和 Wayland 需另行验收。源码构建环境参阅
[麒麟 Linux 构建说明](linux-kylin.md)。

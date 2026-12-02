# SenTwin 麒麟系统安装环境说明

适用：银河麒麟桌面 V10 SP1 2503，x86_64；SenTwinHub / SenTwinEditor 0.1.0 Linux x64。以下命令在已登录的麒麟桌面终端执行。

## 一 安装基础工具和运行库

```bash
sudo apt update
sudo apt install -y curl ca-certificates tar gzip unzip nano
sudo apt install -y libc6 libstdc++6 libgcc-s1
sudo apt install -y libicu66 libssl1.1 zlib1g \
  libgssapi-krb5-2 tzdata
```

以上是应用和 .NET 所需的系统依赖；使用发行包无需安装 Clang、GCC、CMake 或其他源码编译工具。包名针对上述麒麟版本。

## 二 安装 OpenGL Vulkan 和桌面库

```bash
sudo apt install -y libgl1 libglx0 libopengl0 libegl1 \
  libgl1-mesa-dri libvulkan1
sudo apt install -y libx11-6 libxrandr2 libxinerama1 \
  libxcursor1 libxi6 libxext6 libxrender1 libxcb1 libxkbcommon0
sudo apt install -y mesa-utils vulkan-tools
```

当前 VMware 麒麟测试机另外安装：

```bash
sudo apt install -y mesa-vulkan-drivers open-vm-tools-desktop
```

物理机按实际显卡安装麒麟适配驱动；NVIDIA 等厂商驱动不能仅由上述 Mesa 包替代。安装后检查：

```bash
glxinfo -B
vulkaninfo > "$HOME/sentwin-vulkaninfo.txt" 2>&1
```

Hub 需要 OpenGL 3.3 Core 或以上；Editor 需要可用的 Vulkan 设备，建议 Vulkan 1.2 或以上。VMware 可能使用软件渲染。

## 三 安装文件选择和剪贴板工具

```bash
sudo apt install -y kdialog xclip xdotool xdg-utils
```

用于目录选择、保存场景、复制路径和激活窗口。本次麒麟 Zenity 曾崩溃，推荐使用 KDialog。安装系统组件用 sudo，启动产品不用 sudo。

## 四 安装 .NET 10 SDK 和 C# 开发环境

仅运行产品时，Editor 包内已带 .NET 10 Runtime 和 C# 编译器，可直接跳到第五节。若需要终端编译 C# 或外部开发工具，执行以下 SDK 安装。SDK 已包含相应 Runtime，C# 不用单独安装。

```bash
mkdir -p "$HOME/SenTwinTools"
curl -fL https://dot.net/v1/dotnet-install.sh \
  -o "$HOME/SenTwinTools/dotnet-install.sh"
bash "$HOME/SenTwinTools/dotnet-install.sh" \
  --channel 10.0 --architecture x64 \
  --install-dir "$HOME/SenTwinTools/dotnet-sdk" --no-path
```

该命令需联网，安装 10.0 稳定通道 SDK 到用户目录；不用添加 Ubuntu 软件源。不要安装到 Editor 的私有 Runtime 目录。

如果麒麟 KYSEC 拦截已核实来源的 SDK，且本机允许设置可信标记：

```bash
kysec_set -r -n exectl -v verified "$HOME/SenTwinTools/dotnet-sdk"
```

没有 KYSEC 工具则跳过；权限不足时由管理员按本机策略处理。

## 配置 .NET 环境变量

```bash
nano ~/.bashrc
```

在文件末尾加入以下两行。$HOME 自动表示当前用户主目录，无需改成用户名。

```bash
export DOTNET_ROOT="$HOME/SenTwinTools/dotnet-sdk"
export PATH="$DOTNET_ROOT:$DOTNET_ROOT/tools:$PATH"
```

按 Ctrl+O、回车保存，Ctrl+X 退出，再执行：

```bash
source ~/.bashrc
dotnet --version
dotnet --list-sdks
dotnet --list-runtimes
```

应能看到 10.0.x SDK 和 Microsoft.NETCore.App 10.0.x。SDK 同时提供 C# 编译器，不需要再安装 Mono、csc 或 ASP.NET Core。

## 验证 C# 编译运行

```bash
dotnet new console -f net10.0 -o "$HOME/SenTwinCSharpCheck"
dotnet build "$HOME/SenTwinCSharpCheck"
dotnet run --project "$HOME/SenTwinCSharpCheck"
```

首次执行使用新的测试目录；已有内容时更换目录名。输出 Hello, World! 即验证成功。还原失败时检查 NuGet 网络。编写 .cs 可用 nano，VS Code 按需要另装。

## 五 解压安装 SenTwinHub 和 SenTwinEditor

把两个 ZIP 和同批 SHA256SUMS.txt 放入 ~/SenTwinPackages。使用本地用户目录，先校验，再解压到一个不存在的新目录：

```bash
cd "$HOME/SenTwinPackages"
sha256sum -c SHA256SUMS.txt
```

两个文件均显示 OK 后，执行下面整段；任一步失败即停止：

```bash
(
set -e
SENTWIN_INSTALL_DIR="$HOME/SenTwinDistribution-0.1.0"
mkdir "$SENTWIN_INSTALL_DIR"
mkdir -p "$SENTWIN_INSTALL_DIR/Editors/0.1.0"
unzip SenTwinHub-0.1.0-linux-x64.zip -d "$SENTWIN_INSTALL_DIR"
unzip SenTwinEditor-0.1.0-linux-x64.zip \
  -d "$SENTWIN_INSTALL_DIR/Editors/0.1.0"
)
```

## 六 设置程序执行权限

```bash
SENTWIN_INSTALL_DIR="$HOME/SenTwinDistribution-0.1.0"
SENTWIN_EDITOR_DIR="$SENTWIN_INSTALL_DIR/Editors/0.1.0"
SENTWIN_COMPILER_DIR="$SENTWIN_EDITOR_DIR/Tools/SenTwin.ScriptCompiler"
chmod +x "$SENTWIN_INSTALL_DIR/Hub/SenTwinHub" \
  "$SENTWIN_EDITOR_DIR/SenTwinEditor" \
  "$SENTWIN_EDITOR_DIR/Runtime/dotnet/dotnet"
chmod +x "$SENTWIN_COMPILER_DIR/SenTwin.ScriptCompiler"
```

若系统 KYSEC 拦截，且包已校验、本机允许设置可信标记，执行：

```bash
kysec_set -r -n exectl -v verified "$SENTWIN_INSTALL_DIR"
```

没有 KYSEC 工具则跳过；权限不足请管理员处理该目录。不要关闭全局安全策略。检查包内 .NET Runtime：

```bash
"$SENTWIN_EDITOR_DIR/Runtime/dotnet/dotnet" --list-runtimes
```

## 七 启动 Hub 和 Editor

```bash
mkdir -p "$HOME/SenTwinProjects"
"$SENTWIN_INSTALL_DIR/Hub/SenTwinHub"
```

在 Hub 创建项目，父目录选择 SenTwinProjects，版本选择 0.1.0 / Linux / x64，然后创建并打开 Editor。保存场景、编译项目脚本，再检查 Play / Stop。

Hub 和 Editor 无需全局 LD_LIBRARY_PATH；保留随包 lib、Runtime、Tools 等全部目录。当前为测试版，全新系统仍需部署验收。

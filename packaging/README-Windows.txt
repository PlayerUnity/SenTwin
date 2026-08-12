Nexus Engine 0.1.0 - Windows x64
================================

使用方法
--------
1. 将 ZIP 完整解压到具有写权限的普通目录。
2. 双击 NexusHub.exe，通过 Hub 创建或打开 .nproject 项目。
3. Hub 会使用同一安装目录中的 NexusEditor.exe 打开项目。
4. 请勿只复制 EXE；DLL、assets/editor、shaders 和 Templates 必须与程序一起保留。

正式安装结构
------------
NexusHub.exe
NexusEditor.exe
*.dll
assets/editor/
shaders/
Templates/

目录边界
--------
- 安装目录：只保存 Hub、Editor、DLL、编辑器资源、Shader 和项目模板。
- 用户项目：由 Hub 创建在用户选择的位置，包含 .nproject、Assets、Library、Logs、Temp 和 ProjectSettings。
- Editor User Data：位于 %LOCALAPPDATA%\NexusEngine\Editor，保存最近项目、Hub 设置和 Hub 日志。
- Hub 和 Editor 不会把正式安装目录当作用户项目，也不依赖源码目录或 E:\Dev\NexusEngine。

Hub MVP 能力边界
---------------
- 当前支持本地项目创建、添加、校验、打开、重新定位和最近项目管理。
- Hub 使用绝对 --project 参数启动同一安装目录中的 NexusEditor。
- 当前仅支持一个随安装提供的 Editor 版本及基础版本兼容检查。
- Editor Version Manager、账号、云服务、云同步、插件市场和插件安装管理尚未实现。

运行要求
--------
- 64 位 Windows 10 或 Windows 11。
- 支持 Vulkan 的显卡和厂商驱动。
- 建议使用独立显卡。

故障排查
--------
- Hub 底部的 Hub Log 可以打开当前 Hub 日志。
- 如果提示安装资源缺失，请重新完整解压安装包，不要单独移动 EXE 或 DLL。
- 用户项目的 Library 和 Temp 可以重建；Assets 和 .nproject 不属于缓存，不能随意删除。

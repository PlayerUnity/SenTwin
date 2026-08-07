Nexus Editor 0.1.0 - Windows x64
================================

使用方法
--------
1. 将 ZIP 完整解压到具有写权限的普通目录。
2. 双击 NexusEditor.exe。
3. 不要只复制 exe；DLL、assets 和 shaders 目录必须与 exe 保持在一起。

运行要求
--------
- 64 位 Windows 10 或 Windows 11。
- 支持 Vulkan 的显卡及厂商显卡驱动。
- 建议使用独立显卡。

目录说明
--------
- assets：场景、模型和编辑器资源。
- shaders：运行时 Vulkan Shader。
- Library：首次运行和导入资源后自动创建的缓存及 Artifact。
- logs：首次运行后自动创建的完整日志。

Library 和 logs 可以删除并重新生成；assets 中的项目资源不能当作缓存删除。

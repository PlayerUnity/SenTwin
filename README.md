# SenTwin

三维数字孪生引擎与编辑器。

正式程序名为 `SenTwinEditor`、`SenTwinHub`、`SenTwinPlayer`；C++ 命名空间为
`sentwin`，C# API 为 `SenTwin` / `SenTwin.ScriptCore`，构建及环境变量前缀为 `SENTWIN`。

Windows Debug 日常构建（在仓库目录执行）：

```powershell
cmake --preset windows-debug
cmake --build --preset windows-debug
```

需要部署完整 Editor/Hub 运行目录时使用 `windows-debug-install` 构建预设。
新生成目录为 `build/sentwin`，不复用改名前的构建缓存或程序集。
命名迁移与兼容边界见 [正式命名迁移](docs/sentwin-branding-migration.md)。

麒麟 Linux 上的 Hub/Editor 构建、系统依赖与验证边界见
[Linux / 麒麟构建说明](docs/linux-kylin.md)。
发行包用户请参阅 [麒麟 Linux 安装指南](docs/linux-user-installation.md)。
首次准备系统环境请参阅 [麒麟 Linux 从零环境搭建教程](docs/linux-environment-from-zero.md)。

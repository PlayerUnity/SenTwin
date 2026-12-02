# SenTwinPlayer Windows x64 bootstrap

后续更新：现已增加 `Scene` Manifest、只读 AssetIndex 和运行时服务生命周期，
详见 [Player Scene lifecycle](player-scene-lifecycle.md)。以下是上一阶段 ClearOnly
bootstrap 的历史说明；开发 post-build 仍只生成 ClearOnly fixture，尚无自动游戏打包器。

本阶段只实现独立入口、启动校验、GLFW 窗口与 Vulkan Render Pass 清屏。不加载 Scene，不启动 C#、Behavior、Physics 或 Runtime UI，也不初始化 EditorLayer、ImGui/Dock、Undo/Redo、Project/Inspector/Hierarchy、Hub 或 Import UI。

## 构建与输出

`cmake --build build --config Debug --target SenTwinPlayer SenTwinEditor SenTwinPlayerStartupTests`

开发输出位于 `build/Player/Debug/`，与 Editor 分开。Post-build 从已解析的依赖目标复制 GLFW/spdlog/fmt/Vulkan Loader DLL 和两个已编译 mesh SPIR-V，不依赖 Editor 构建后的 DLL 目录。

```text
SenTwinPlayer.exe
PlayerManifest.json
glfw3.dll / vulkan-1.dll / spdlog[d].dll / fmt[d].dll
Data/Shaders/mesh.vert.spv
Data/Shaders/mesh.frag.spv
```

UTF-8 JSON Manifest v1 包含 `FormatVersion`、`EngineVersion`、`LaunchMode`、`ProductName`、`WindowWidth`、`WindowHeight`。开发构建生成明确标注 `ClearOnly` 的示例，本阶段仅接受该模式且版本必须与 exe 匹配。这不是完整游戏数据；Scene Manifest 和正式 Player ZIP 尚未实现。

## 路径与参数

- 默认用 `GetModuleFileNameW` 定位 exe，从其父目录解析 Manifest、Data/Shaders 和 DLL。
- 不查询 CWD、Editor InstallationRoot、源码 assets、Hub 用户数据或最近项目，不创建/修复缺失包。
- 开发时可传 `--build-output <绝对目录>`，只覆盖内容根，不覆盖 exe/DLL 根。拒绝相对路径、重复或未知参数。
- `--help`、`--version` 单独使用，不要求包资源或第三方 DLL 存在。
- 资源链接不得越过包根；Windows 路径使用 Unicode，JSON/诊断使用 UTF-8。

完整校验候选 context 后才提交。缺 Manifest、无效 JSON/版本、缺 Data、缺 Shader 和缺 DLL 返回分类错误/路径并非零退出，不回退到开发项目。Shader 本步只检查 SPIR-V header、长度与对齐，未创建 ShaderModule。

第三方 DLL 使用 delay import，先校验文件，再从 exe 绝对目录安全加载，排除 CWD/PATH 搜索。Windows 系统 DLL、显卡驱动和 MSVC CRT 由系统提供；Debug CRT 缺失可能在 wmain 前由 Windows 报错，程序无法自行捕获。Debug bootstrap 不作为正式可分发包；正式包的 Release CRT 策略留待打包阶段。

## 窗口与生命周期

参数 → 包/DLL 校验 → 安全加载 DLL → 仅 Console Log（无 Editor sink）→ GlfwWindow/InputBackend → VulkanContext → VulkanSwapchain → 单帧命令/同步资源 → clear/present。

复用底层 Vulkan 组件，不复用 VulkanApp/VulkanRenderer Editor 宿主。Player 使用自己的 Vulkan application identity，Editor 默认值不变。没有 ImGui、Scene RenderData 或模型绘制。

清屏宿主使用一个 In-Flight frame fence 与按 Swapchain image 分配的 present semaphore。零尺寸不提交帧；Resize 安全点等待 GPU 后重建。退出/部分初始化失败先等待 GPU，再释放同步/命令/Swapchain/device，最后窗口和 DLL。Resize/Shutdown wait-idle 不用于资产上传热路径。

## 验证

SenTwinPlayer / SenTwinEditor Debug 构建成功。Player 相关 CTest 6/6 通过：5 个本步新增测试及已有 BuildPreflight。覆盖任意 CWD、中文路径、显式内容目录、非法参数、版本/损坏 Manifest、Data/Shader/DLL 缺失与候选 context 不部分提交。进程测试将 exe 单独复制，验证无 DLL 时仍能打印 Help 和 ManifestMissing/DependencyMissing 错误。

未执行真实窗口/GPU 画面验收，等待用户手动测试：

1. 任意目录使用绝对路径运行 `SenTwinPlayer.exe --help` / `--version`。
2. 不带参数运行，确认纯色清屏窗口且没有 Editor 面板。
3. Resize、最小化/恢复、关闭，确认安全退出。
4. 将完整 Debug 输出复制到中文目录，再运行。
5. 在复制的测试包中临时移开 Manifest、Data、Shader 或 DLL，从 PowerShell 运行并确认对应错误；随后恢复文件。

自动测试不能替代真实 GPU/Validation 与窗口视觉验证。本阶段到此停止，不继续加载 Scene。

# Player 单 Scene 生命周期（Windows x64）

> 本文保留早期单Scene阶段记录，其中“窗口仍清屏/尚无GPU加载和UI派发”不是当前状态。
> 当前宿主与共享Runtime边界见 [2026-10-29生命周期复核](runtime-host-lifecycle-audit.md)。
> 当前多场景发布、异步准备和帧边界单场景替换见 [运行时场景切换](runtime-scene-switch-plan.md)。

## 已接通与边界

`PlayerManifest` v1 的 `LaunchMode: Scene` 支持按 UUID 加载一个 Startup Scene。
`PlayerSceneSession` 独立持有 Scene、资产索引、Input Action Runtime、Physics Session、
Behavior World、可选 C# Host 和 UI Session/Layout。它不初始化 EditorLayer、ImGui、
Hierarchy、Inspector、Project 面板、Undo/Redo、项目导入器或编译服务。

**仍未接通**：独立 Player 的模型/纹理 GPU 加载泵、Scene 主绘制和 Runtime UI 最终
绘制/指针键盘派发。窗口仍清屏；加载 Scene 和执行 Behavior/Physics 不代表游戏画面
已完成。没有实现完整 Scene 切换、打包生成器或完整 Player 产品。

## 包内格式

```json
{
  "FormatVersion": 1,
  "EngineVersion": "0.1.0",
  "LaunchMode": "Scene",
  "ProjectUuid": "published-project-uuid",
  "ProductName": "Game",
  "WindowWidth": 1280,
  "WindowHeight": 720,
  "StartupSceneUuid": "startup-scene-uuid",
  "Scenes": [
    {"AssetUuid": "startup-scene-uuid", "RelativePath": "Scenes/Main.scene", "Enabled": true}
  ],
  "InputActionAssetUuid": "optional-input-uuid"
}
```

`Scenes` 保留顺序；重复 UUID、缺失/禁用 Startup Scene 和不兼容版本拒绝启动。
`RelativePath` 只是诊断字段。实际路径由 `Data/AssetIndex.json` 的 UUID 索引解析：

```json
{
  "FormatVersion": 1,
  "ProjectUuid": "published-project-uuid",
  "Assets": [
    {"AssetUuid": "startup-scene-uuid", "RelativePath": "Scenes/Main.scene"}
  ],
  "Artifacts": []
}
```

Assets 路径相对 Data；Artifacts 路径相对 Data/Artifacts。类型按真实扩展名验证，
禁止重复 UUID/路径、绝对路径、越界路径和越界链接。不进行磁盘扫描或生成 `.meta`。
可选 `Data/ArtifactRegistry.registry` 直接只读加载（兼容旧扩展名）；格式/路径不合法拒绝启动，
不 repair/save。Scene 首版接受现有组件格式 v4/v5，先检查对象 ID、组件类型和层级，
再加载独立候选 Scene 并验证完整持久快照；失败不提交半场景。

含 ScriptComponent 的包必须提供 `ScriptRuntime`：

```json
"ScriptRuntime": {
  "DotNetRuntimeVersion": "10.0.0",
  "Assembly": "Managed/Game.dll",
  "Manifest": "Managed/Game.manifest.json",
  "Generation": 1
}
```

以上版本示例必须替换为包内实际 .NET 版本。需要包内 `Data/DotNet`、
`Data/Managed/SenTwin.ScriptHost.dll`、runtimeconfig/Core、已发布游戏程序集/清单，
以及 exe 同目录 `nethost.dll`。沿用 Host ABI 检查，不使用机器开发 SDK、Editor 的
程序集或脚本编译器来补齐缺失文件。没有脚本的包不启动 VM。

## 初始化、运行和关闭

Manifest/路径/版本校验 → 建立只读包数据上下文 → 用户目录日志及资源初始化 → 包索引/Scene 候选加载和校验
→ GLFW 窗口及底层 Vulkan Renderer → Input Actions → Physics → 可选 C# Host
→ UI Session → Behavior Awake/Enable → Runtime Tick。

Awake 前发布合法输入快照，避免输入尚未建立导致脚本被禁用。每宿主帧求值一次输入；
固定步使用现有 1/60 秒和最多 8 步策略，复用既有 Behavior 输入快照语义。
FixedUpdate → Transform/Physics 同步及模拟 → Dynamic 写回/Contact 派发
→ Update → Scene 更新 → LateUpdate → Mutation 提交 → UI Layout。
Runtime Mutation 使用公共 Scene Runtime API，没有 Editor Command 或 Authoring Revision。

关闭/失败：停止 Tick 和 Scene Runtime 请求 → 停止 Behavior/订阅 → UI/Layout 失效
→ C# 实例/程序集/Host → Physics → Input/快照 → Scene/Asset → Vulkan → 窗口 → 日志/DLL。
图形宿主释放资源前等待自己的 GPU 完成；部分初始化失败与重复关闭也走同一路径。

## 只读与可写路径

ProjectContext 的显式 `runtime_read_only` 模式将 AssetsRoot 映射为 Data、ArtifactRoot
映射为 Data/Artifacts，**不创建** `.project`、Assets、Library、ProjectSettings。
`ensure_writable_directories`、Scene Save、Input Asset Save 拒绝只读模式。
AssetManager 安装已发布 Registry 快照，不运行扫描、导入、修复或 Registry 保存。

日志位于 Windows Known Folder `%LOCALAPPDATA%/SenTwinPlayer/<ProjectUuid>/Logs`，
不是安装目录、CWD 或 Hub 用户目录。临时路径预留在同级 Temp；没有自动创建业务存档。
ProjectUuid 必须适合安全目录名；用户目录不能落到包内。开发 `ClearOnly` fixture
仍保留，显式 Scene 失败不会回退 ClearOnly。

## 验证方式

`SenTwinPlayerSceneSessionTests` 执行真实无窗口 Scene 加载、服务启动、固定步与关闭，
逐字节比较包内容，覆盖中文路径、UUID 优先、缺失/损坏/未来版本 Scene、循环层级、
重复资产 UUID、跨项目索引与非法可写目录。Startup 测试覆盖 Manifest/依赖及 CWD。
自动测试不代替真实 GPU、完整打包脚本程序集或窗口手动验收。

2026-10-07：`SenTwinPlayer`、`SenTwinEditor` 和 Player 测试目标 Debug 构建成功。
Player 相关 CTest 7/7 通过，包含真实无窗口 Scene 生命周期、缺失运行时 Input/VM
回滚、版本与包路径验证。首次运行发现 UI Session 基线未建立和旧帮助文案断言两处
问题，修正后复测通过。真实窗口/GPU画面、包内 C# 游戏程序集启动仍未手动验证。
公共运行时边界与 Physics Foundation/Session 回归另有 3/3 通过。

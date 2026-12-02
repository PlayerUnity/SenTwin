# Player / Editor 运行时边界（公共接口阶段）

> 历史阶段记录：下文“独立Player帧宿主未接通”等状态已过时。当前SceneWindow已接共享Renderer、
> Scene运行和Runtime UI；2026-10-29真实生命周期、所有权与保留差异见 [宿主复核](runtime-host-lifecycle-audit.md)。

后续阶段已新增独立 `SenTwinPlayer` ClearOnly 窗口，见 [Player bootstrap](player-bootstrap.md)。
以下“尚未创建 Player”描述记录的是本报告公共接口阶段；Scene/Behavior/Physics/UI 的独立 Player 帧宿主仍未接通。

## 范围与现状

已扫描 `main → VulkanApp → VulkanRhiRenderer → VulkanRenderer`，以及 Scene / AssetManager、Editor Play、BehaviorWorld、.NET Host、InputRouter、Physics、Runtime UI。此阶段提取最小公共边界、真实 Scene Mutation 实现和初始化/回滚规则，保留 Editor 原有启动、窗口、场景恢复与渲染顺序。

**尚未创建 SenTwinPlayer、Player 窗口或 Player Vulkan 帧宿主。当前 VulkanApp / VulkanRenderer 仍是 Editor 宿主，不能作为独立 Player 直接初始化。** 没有用隐藏窗口、空 ImGui 实现或禁用 Dock 的方式假装已完成 Player。初始化顺序测试的 Probe 仅存在于测试代码；没有生产占位 adapter。

## 已拆除的直接依赖

| 原调用链 | 本步改动 |
| --- | --- |
| RuntimeBehavior / World、PhysicsTypes、RuntimeUiTypes → editor/PlayModeIdentity.h | 值身份移入 `runtime/RuntimeIdentity.h`，公共模块直接使用 runtime 类型。Editor 留兼容别名；原 PlayIdentityModel 仍为 Editor 所有。类型/Generation 语义和 Managed ABI 不变。 |
| DotNetHost → EditorRuntimeContext（图标/主题/编译器等） | Host 只接收 `RuntimeResourcePaths`。Editor 在 `EditorProjectScriptServices` 显式投影路径，原 ABI 检查和 CoreCLR 初始化保持不变。 |
| RuntimeFont → EditorRuntimeContext / 隐式 Windows 字体回退 | Font 只接受公共路径，按宿主给定路径解析。Editor adapter 明确提供原开发期 Windows CJK 回退；Player 不自动依赖系统字体或源码目录。 |
| CSharpScriptRuntime → editor/ScriptCompilationQuery.h | 查询契约移入 `runtime/ScriptAssemblyCatalog.h`；Editor 留别名。Player 可用值拥有的 `PublishedScriptAssemblyCatalog` 提供已发布程序集，不启动编译器、文件监听或 EditorProjectScriptServices。既有 `compile()` 名称仍是检查已发布结果，不会编译源码。 |
| AssetManager 初始化 → RegistryScanner / repair_from_disk / Registry save | 新增 `install_runtime_registry_snapshot()` 冷启动入口：校验项目和相对路径，安装宿主提供的源/Artifact/依赖索引，只读已登记材质，复用既有 CPU Artifact reader。无扫描、.meta 创建、Import、Registry 修复/保存。Editor 原初始化路径不变。 |
| InputRouter 只能由 Editor GameView 的 Hover/Focus 状态驱动 | 新增 `route_player_frame()`：明确窗口/Viewport 状态、像素鼠标位置、暂停/Step/Session；无需 ImGui。Player 的 Ctrl/Super 组合不被当作 Editor 快捷键屏蔽。Editor 路由仍按原规则隔离快捷键。 |
| EditorLayer::apply(RuntimeMutation) 内实现实际 Scene/UI 修改 | 真实实现提取为 `apply_scene_runtime_mutation(Scene&, request, callbacks_allowed)`；Editor 委托调用。只在 MutationQueue 安全边界应用，通过 Scene Runtime API / 现有属性 API；校验 RuntimeEpoch、Session 和停止接收状态，不访问命令栈/SceneRevision。 |

`RuntimeResourcePaths` 不包含 Editor User Data、Templates、Icon、Theme、ScriptCompiler 或 Hub。绝对路径由宿主解析，资源 UUID 和请求 Generation 仍沿用现有体系，不新增第二套 Scene 树或资源缓存。

运行时快照安装后启用只读 Registry 模式。`Scene::load_from_file → reload_material_assets` 以及 Missing Material 查找的兼容刷新不会回落到 Registry 扫描/修复/保存；Editor 的 `begin_init` 仍使用原编辑器模式。包内容变化由宿主替换会话，而非运行时扫描项目。

## 可共享服务与 Editor 专属服务

| 服务 | Player 可复用范围 | Editor 专属/当前阻塞点 |
| --- | --- | --- |
| GLFW Window / Input backend | IWindow、GlfwWindow、GLFWPlatformInputBackend、InputSystem/Actions/Snapshot、Player route | VulkanApp 当前固定 Editor 标题/最大化与 EditorProjectLifecycle；不能直接用作 Player App。 |
| Scene | GameObject / Component、load_from_file、Runtime 更新、资源 UUID、子树、RenderData | create_default_scene 是编辑器/开发入口；Player 不生成默认 Cube/Camera，不按 Editor Session 选择 Scene。Scene 仍有历史 Vulkan 形参和兼容 command 命名 API，未进行大规模清理。 |
| Assets | 已注册 Artifact / CPU Cache、Runtime References、AsyncRequestIdentity、只读快照安装 | Editor init/init_registry 会扫描并维护磁盘身份；Import UI、ProjectAssetEvent、资源操作只能由 Editor 使用。Player 包 Manifest/索引加载器尚未实现。 |
| Vulkan | VulkanContext、Swapchain、GpuUploadQueue、PagePool、TextureSystem、Visibility/ModelDrawPass、Shadow、RuntimeUIRenderPass | VulkanRenderer 类持有 EditorCamera / ImGuiLayer / Preview，仍需后续帧宿主拆分；本步不改变 LOD/Chunk/Meshlet/Hi-Z。 |
| C# | DotNetHost、NativeManagedBridge、CSharpScriptRuntime、已发布程序集目录、稳定 handle / ABI | ScriptCompilationService、ProjectPanel 编译进度、Script Loader UI、源码创建/Reload 工作流仅 Editor。 |
| Behavior | RuntimeBehaviorRegistry / World、生命周期、MutationQueue、共用不可变 Input Snapshot、Scene Mutation 实现 | 输入资产选择、Error Pause UI、Enter/Stop Snapshot 恢复策略目前由 EditorLayer 组织。 |
| Physics | 每 Session 的 PhysicsRuntimeSession / World、SceneBuilder/Bridge、ScriptAccess、FixedStepClock、Jolt 后端 | Physics Debug Draw 和 Diagnostics 为 Editor Overlay；帧级调度目前由 EditorLayer update_play_runtime 组织。 |
| Runtime UI | Canvas/Rect 收集与布局缓存、Image/Text/Button 数据、HitTest/Pointer/Keyboard、GlyphAtlas、RuntimeUIRenderPass | Game View 尺寸/焦点、UI Event 送入 Behavior、提交 UI Draw 的宿主桥还在 EditorLayer/VulkanRenderer；不是用 ImGui 画 Runtime UI。 |
| 编辑事务与界面 | 不使用 | EditorLayer、Hierarchy、Inspector、ProjectPanel、ImGui Dock、Undo/Redo、Revision/Saved 状态、Asset Preview/Import UI、Hub、Recent Projects。 |

## 公共初始化与释放契约

`SenTwinRuntimeHostServices` 是小型独立静态目标；只包含身份、路径、程序集目录接口及 `IRuntimeService / RuntimeServiceLifecycle`，不链接 Editor、ImGui、Hub、Vulkan 或 Jolt。不是完整 Engine Runtime 库。

CMake 中 Behavior/C# Runtime 与 Physics Scene Bridge 的文件已从 Editor 文件组分离为 `SENTWIN_SHARED_RUNTIME_SOURCES`。Build Settings UI 与构建预检工具只属于 Editor 文件组，不再进入 Scene 测试的 Core 文件组。历史 `SENTWIN_CORE_SOURCES` 仍混有 Editor/Hub 启动工具，未来 Player 不得整组复用它。

宿主先解析项目/包、启动 Scene UUID、Runtime Resource 路径、独立 Session / Epoch，再提供真实且拥有资源的 adapters。公共顺序为：

1. PlatformInput：建立窗口/事件回调与输入采集；不得建立第二个消息循环。
2. Graphics：建立设备/Swapchain/上传与纹理服务基础；不创建 Editor Dock 或 Asset Preview。
3. Assets：安装只读资源索引与默认 CPU 资源；不 Import/Repair。
4. Scene：按启动 UUID 读取场景文档；无 Editor Session/Untitled/默认场景兜底。模型按原异步路径请求。
5. ScriptHost：使用明确 CoreCLR 路径与预发布程序集，完成 ABI/Manifest 校验；输入 provider 在 Awake 前具备有效空或真实 Snapshot。
6. Physics：按当前 Runtime Scope 建立 PhysicsWorld、Scene Bridge 和 Body。
7. RuntimeUI：建立 Viewport 布局、输入事件与字体/绘制服务，不进入模型可见性列表。
8. Behaviors：建立完整候选实例表，绑定 Runtime Mutation/Input/Physics，派发 Awake/Enable 后才允许 Runtime Tick。

Editor 的进程级 .NET Host 可以提前初始化；上述 ScriptHost 阶段表示 Runtime Scene 脚本模块/绑定就绪，并非强制把现有 Editor 的 CoreCLR 启动移动到窗口之后。已有 Editor 初始化没有改用通用 coordinator，以免误改变 Play/Stop 的 authoring Snapshot 语义。

`RuntimeServiceLifecycle` 要求 adapters 全部存在且顺序合法才开始；不自动补空实现。启动失败时先停止部分初始化的当前 adapter，再逆序回滚已启动服务；异常转换为结构化结果。重复 start 拒绝，重复 stop 不再次释放。

退出顺序：停止新帧/新请求 → Behavior Disable/Destroy 与订阅释放 → Runtime UI 的 GPU 资源转入退休 → Physics Event/Body/World 清理 → Script 模块/handle/host → Scene 与 Asset CPU/需求引用 → Graphics 等待 Fence/Timeline 并处理 Retired 后销毁 Device → Platform 解锁 Cursor/清理回调，最后关闭窗口。stop 错误汇总在 `shutdown_errors()`，不会跳过其余服务。GPU 等待/退休由 Graphics adapter 负责，公共 coordinator 不保存 Vulkan 对象。

## 帧时序

BeginInputFrame → 原 GLFW 事件处理 → Device State → 宿主路由 → Action 求值一次 → Runtime UI Layout/Hit Test/Event（消费被 UI 命中的输入）→ 发布不可变 Snapshot → Behavior BeginFrame/上一阶段 Mutation → FixedUpdate / Physics commands / Transform→Physics / fixed step / Dynamic 写回 / Contact 派发 → Update → Scene Transform 更新 → LateUpdate → Bounds/RenderData / 本帧 Mutation → Render / GPU 异步收尾 → EndInputFrame。

Pause 只停止 Runtime Tick，不停止 UI 宿主、事件采集、资源上传/退休。Step 由已有 FixedStepClock 的 consume_step 推进一次。Player 不捕获 Authoring Scene Snapshot，也不创建命令栈；Scene 切换需使 Session/Epoch/InputGeneration 失效并释放旧 world。

## 仍待拆分的具体调用链（不得直接供 Player 使用）

- `main → EditorRuntimeContext::discover / EditorStartupProjectSelector / EditorUserDataContext / RecentProjectsStore / EditorProjectLifecycle → VulkanApp`：未来 Player 使用包 Manifest 与自己的 App 入口，不能复用 Editor 项目选择器。
- `VulkanApp::init_vulkan → VulkanRhiRenderer::init → VulkanRenderer::init → imgui_layer_.init / restore_editor_session / Preview GPU bridges`：当前整条外壳必须留在 Editor。后续抽帧提交 adapter，复用现有底层 Pass，不重写绘制算法。
- `VulkanRenderer::update_uniform_buffer → imgui_layer_.update_play_runtime → EditorLayer::update_play_runtime`：FixedStep/Physics/Behavior orchestration 尚未迁到独立 Runtime Scene 宿主。底层 World 接口已独立，不能以让隐藏 EditorLayer 继续 tick 来替代。
- `EditorLayer::process_enter_play → ProjectPanel script_compilation_snapshot / EditorProjectLifecycle script_runtime → BehaviorWorld.initialize(*this mutation/input)`：未来 Player 使用 Published catalog、Input provider 与 Scene Mutation adapter，不创建 ProjectPanel。实际 Mutation 应用已从 EditorLayer 拆出，provider 的会话所有权仍由未来宿主实现。
- `VulkanRenderer::record_game_view_pass → record_runtime_ui_pass`：UI pass 本身独立，但尺寸、字体需求、Texture resolve、UI event 和 Presentation 当前还需 Editor 宿主协调；必须抽显式 Viewport/Draw 数据输入后才能作为 Player 帧提交器。
- `AssetManager::initialize_artifact_registry → refresh_artifact_registry → scan / repair / save`：Player 必须走本步新增的快照安装入口；未来包索引生成/读取尚未实现，不允许直接调用 Editor 初始化来补齐数据。
- `Scene.cpp → editor/ComponentDescriptorRegistry`：此 Registry 是纯组件约束，没有 ImGui 或窗口初始化，但当前文件位置/命名空间仍属 Editor。完整 Player 源目标建立前需迁入 Scene 公共文件组并保留 Editor 兼容入口；不能把整个 Editor 文件组链接进 Player。
- `SceneRestoreTransaction → editor/PlayIdentityModel`：这是 Editor 的 Authoring Snapshot 恢复策略，不是 Player Scene 加载所必需的接口；未来 Player 源目标应排除此事务，保留公共 Candidate/Scene 数据能力。

这些宿主调用链明确保留为后续工作，不宣称已建立完整 Player 渲染路径，也没有新增完整窗口。本步结束在边界与公共契约阶段。

## 验证

- `SenTwinRuntimeServiceBoundaryTests`：公共头文件递归依赖检查（禁止 editor/Hub/EditorRuntimeContext/ImGui），合法/非法初始化顺序、缺失 Scope、启动异常、部分回滚、逆序释放、重复 start/stop、错误清理隔离；Player Ctrl 输入、Pause/Step/Stop 与值拥有的 Script catalog。
- `SenTwinSceneComponentMutationTests`：真实只读 AssetManager 初始化不生成目录、拒绝跨项目/覆盖活跃 manager；真实 Scene Runtime Transform 修改及旧 Epoch/Stop 拒绝。
- .NET Host、CSharp Runtime、Runtime Font/Text 与 Editor Debug 构建作相关回归。自动测试不证明完整 Player 窗口、GPU 帧路径或系统文件打包已完成。

2026-10-06 验证结果：`SenTwinEditor` Debug 构建成功；依赖边界、初始化/回滚、Scene Mutation、Input、Play 身份、Behavior、C# Host/ABI、Font/Text、Runtime UI 与 Physics 相关 CTest 共 18/18 通过（含 Managed 构建 fixture），耗时约 4.90 秒。未执行真实 Editor UI 手动回归或独立 Player/GPU 启动验证；本步没有创建 Player。中途一次混用新旧对象布局的 BehaviorWorld 测试被终止，完整重编译后复测通过，不将该中间失败记录隐去。

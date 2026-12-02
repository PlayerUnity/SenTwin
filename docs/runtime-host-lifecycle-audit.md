# Editor / Player 运行时生命周期复核（2026-10-29）

## 结论与范围

当前不是两套独立 Runtime。共享能力已覆盖脚本、物理、输入、UI 与 Scene Runtime Mutation；
宿主仍分别组织 Play 帧。此次只提取有实际重复证据的物理子步协议到既有 `PhysicsSceneBridge`，
修复 Player 忽略姿态写回失败，以及 Editor 失败返回值误触发普通 Scene 更新的问题。
不建立 Engine、服务定位器或新的会话权威，不改变 ABI。

审计依据为当前源码，而非早期 Player ClearOnly 阶段文档。当前 Player 的
`PlayerSceneWindow` 已连接共享 `VulkanRenderer` 的独立渲染路径，以及 Runtime UI 输入/绘制；
不能继续将“Player 尚无场景绘制”作为当前结论。此轮未修改这些渲染路径。

## 1. 已共享职责

| 模块 | 当前权威职责 |
| --- | --- |
| `RuntimeBehaviorWorld` / Registry / Lifecycle | 实例排序、Awake/Enable/Start/FixedUpdate/Update/LateUpdate/Disable/Destroy、失败实例隔离、Mutation 队列、事件与输入快照 |
| `SceneRuntimeMutation` / Scene Runtime API | 同一 Scope 校验、运行时对象及组件变更；不进入 Editor CommandStack |
| `RuntimeFixedStepClock` | 1/60 固定步长、每帧最多 8 次、积压丢弃统计 |
| `PhysicsRuntimeSession` / World / SceneBridge / ScriptAccess | Scope/Generation、命令刷新、Jolt 模拟、Scene/Body 同步、接触事件与运行时查询 |
| InputSystem / InputRouter / ActionRuntime | 单平台输入采集、宿主路由、Action 求值、不可变快照；不是第二条输入链 |
| Runtime UI 系列 / SceneUIInteractionCache | 布局和世界面板坐标、Pointer/Keyboard/InputField、唯一文本焦点与事件规则 |
| DotNetHost / CSharpScriptRuntime / NativeManagedBridge | 同一程序集 ABI、句柄校验与托管回调；宿主不同不另建脚本系统 |

`SenTwinRuntimeHostServices` 是 CMake 目标，不是拥有以上实例的服务对象。
其中 `RuntimeServiceLifecycle` 提供 adapter 有序启动/逆序回滚的可测契约，
**生产 Editor 和 Player 当前没有使用它来组织整套服务**。没有为追求统一而强制接入。

## 2. 确实重复的代码与顺序

`EditorLayer::update_play_runtime` 与 `PlayerSceneSession::tick` 都执行：

1. 借用本帧 PhysicsScriptAccess、SceneCameraQuery，退出时清空 provider。
2. 恢复物理权威姿态，Behavior BeginFrame，派发待处理 UI 事件。
3. 每个固定子步：Behavior FixedUpdate → **SceneBridge reconcile → PhysicsSession fixed_step → SceneBridge write_back_dynamic** → contacts → Behavior 物理事件。
4. Behavior Update → Scene 更新 → LateUpdate → EndFrame → render interpolation。

粗体三段在两端手写，而且 Player 原先只检查前两段，直接丢弃 `write_back_dynamic` 返回值。
后者并非一定成功：Scene 拒绝 Runtime Transform 时明确返回 `PhysicsError::InvalidScope`，
原 Player 仍会继续事件、Update 和渲染，造成一次不完整帧被当成成功帧。

本轮将三段合为 `PhysicsSceneBridge::advance_fixed_step`，返回原 `PhysicsResult`、失败阶段与可选模拟耗时。
同步失败不模拟；模拟失败不写回；任一失败不继续宿主后续阶段。它不拥有 Scene/Session，
不调 Behavior/UI、不操作时钟、不提取事件，也不含 Editor、Vulkan 或托管依赖。
Editor 仍记录仅模拟阶段的 PhysicsStepMs；Player 不额外采样时钟。

另一个已确认的失败路径问题：`VulkanRenderer::update_uniform_buffer` 用
`if (!imgui_layer_.update_play_runtime(delta)) scene_.update(delta)` 区分普通更新，
但 Editor 原先的 BeginFrame/Physics 失败也返回 false。此次只修正 Editor 返回约定：
false 仅表示 Edit Mode；被 Runtime 接管、暂停、切换屏障或拒绝的帧返回 true，
不代表 Tick 成功，也不再触发该 fallback。渲染循环和成功帧顺序没有修改。

## 3. 必须保留的宿主差异

- `VulkanApp` 是 Editor 窗口、事件循环及图形关闭外壳；不直接承担 Behavior 帧生命周期，不能因名字就认定它重复 Runtime。
- Editor Enter：脚本编译就绪检查、唯一 EditSession 收尾、作者数据/Selection/Revision/Undo 快照、禁止持久编辑；失败恢复命令可编辑状态与 Play Identity。
- Editor Stop：先失效 Epoch/输入并关闭 Physics，阻止新 Tick/请求，再在安全点销毁 Behavior、恢复作者 Scene 和编辑状态；失败进入 RestoreFailed，不假装恢复成功。
- Player：只读发布索引/启动 Scene、私有发布脚本目录、独立窗口/输入路由；无作者快照/Undo。启动异常调用 shutdown，销毁候选 Scene；重新加载后才能启动。
- Editor 借用 Project 生命周期持有的 C# Runtime；Player 持有自己的发布脚本 catalog/host。不可把一次 Stop 的脚本所有权强行统一。
- Editor 保留错误暂停、物理诊断和接触调试；Player 通过异常交给 SceneWindow 栈退出清理，不借用 Console 或 Editor 状态机。

## 4. 已确认但未统一的顺序与策略

| 边界 | Editor | Player | 本轮处理 |
| --- | --- | --- | --- |
| FixedUpdate Mutation | 上一帧/帧安全点提交；此处不另加 commit | 每子步后 commit_pending_mutations | 保留，合并会改变创建/Transform/物理属性的生效时点 |
| 多子步输入 | 本函数不额外剥离 Action 边沿 | 后续子步剥离边沿；Update 前刷新输入快照 | 保留现有输入语义，不用统一 Tick 偷改 |
| Frame delta | normal clamp 到 0…0.25；Step 固定值 | 非有限/负数变 0；Step 固定值 | 保留；固定时钟仍有相同子步上限 |
| Pause / Step | Scene 与 EditorPlayModeController 状态配合；step_runtime；不插值 | 会话 paused/step_pending；Scene update；Step 插值 alpha=1 | 保留现有宿主控制语义 |
| Stop 物理与回调 | 同步屏障关 Physics，随后延迟 Behavior.stop | Scene 屏障后 Behavior.stop，最后关闭 Physics | 明确记录差异，不宣称停止回调的物理可用性等价 |
| 回调失败 | 统一 World 隔离，宿主可记录及 Error Pause | 统一 World 隔离，不加 Editor 暂停 | 不把 failed_instances 一律视为整套 Runtime 崩溃 |

Stop 的差异确实存在；Editor 的同步物理屏障在既有物理集成文档中已有明确约定，
不能只为顺序相同而延长旧 Physics 的可用期，或把 Player 的销毁回调提前到依赖销毁之后。
Scene/Project 替换的 Editor 直接清理路径则先停 Behavior 再关 Physics；均在丢弃旧 Scene 前完成，
并清除旧 Play 快照/身份。两端都不允许旧 Mutation 修改新会话。
`RuntimeBehaviorWorld::stop` 在销毁回调前清空 camera_query，不让旧视图能力跨 Stop。
物理销毁回调可用性、输入边沿与 Mutation 时点尚非跨宿主完全统一契约，本轮不扩大至这些行为变更。

## 失败与清理

- 新物理协议不是事务回滚：若模拟成功而写回失败，Physics 已前进一步；必须停止本帧，不能伪称回滚成功。
- Editor 失败停止本次 Runtime 调用，但返回“帧已接管”，防止普通 Scene 更新兜底；
  不额外自动 Stop 或改变其错误暂停策略。Player 现在带阶段/原诊断抛出，按已有致命 Tick 错误策略退出。
- `PlayerSceneWindow` 析构先停止 Runtime，再清理 Renderer，最后释放 Scene/Swapchain/Context；窗口最后销毁。
- 初始化、失败回滚、Scene/Project 替换和 Shutdown 的原所有权未提取；没有确凿的同构协议就不增加协调层。
- provider 的局部 RAII 重复暂留：Editor Enter 的 guard 特别处理 fail_enter 销毁 unique_ptr，不能换成可能悬空的普通 World 引用 guard。

## 修改文件与验证

源代码仅 `PhysicsSceneBridge.h/.cpp`、`EditorLayer.h/.cpp`、`PlayerSceneSession.cpp`；
测试扩展 `PhysicsSceneBridgeTests.cpp`、`PlayerSceneSessionTests.cpp`，
以及 `EditorPlayModeControllerTests.cpp` 的 Edit/过渡/暂停/失败状态归属断言。
文档为本记录、architecture/editor-progress 的入口，以及旧 Player 文档的时点说明。
无 Native/Managed ABI、公开脚本 API、资产格式、渲染循环或成功帧调度变更。

新增回归验证三阶段成功路径、排队命令先刷新、可选模拟计时、同步/模拟/写回失败短路、
失败后幂等 shutdown、真实 Player tick 拒绝写回错误、重新加载/启动及旧会话请求拒绝。
原有无窗口物理、Behavior、Play 控制器、SceneRestore、Project/Scene 管理、UI 和 Player 托管生命周期回归继续使用。

### 执行结果（Windows x64 / Debug）

- `SenTwinEditor`、`SenTwinPlayer` 及受影响测试目标构建成功；最终 Editor 构建包含返回约定修复。
- `SenTwinManaged` 增量构建成功，0 warning / 0 error；未修改托管源或 ABI。
- 最终 **25/25 CTest 通过，21.44 秒，0 失败、0 跳过/NotRun**。
  覆盖 Managed、PlayerSceneSession、PlayerManagedLifecycle、PlayerStartup、RuntimeServiceBoundary、
  EditorProjectLifecycle、EditorSceneManagement、EditorPlayModeController、PlayModeIdentity、PlayEnterPreflight、
  SceneRestoreTransaction、RuntimeBehavior/Registry/World、PhysicsFoundation/RuntimeSession/Contact/SceneBridge、
  RuntimeUIInputField/DrawCommand/PointerEvent/KeyboardEvent/RotationValidation、InputFoundation/Action。
  上述名称均带 `SenTwin` 前缀及 `Tests` 后缀。
- 首次扩大回归的两个 Behavior 测试因二进制尚未构建而 NotRun；已补建并重跑整个 25 项集合，未将 NotRun 当成通过。
- Player 的写回失败使用真实会话 Tick 注入 Scene 拒绝状态，验证原错误传播、一次模拟后终止、
  清理、重开及同一稳定目标 ID 的旧会话请求拒绝；不是生产支持在未 Stop 时外部替换 Scene。
- Editor fallback 修复经过调用链审查、Play 状态归属断言和实际 Editor 编译；
  **未在真实 Editor 窗口中注入 Physics/BeginFrame 故障**，不把纯状态测试称为完整 GUI 故障验收。
- 修改范围的 `git diff --check` 通过（仅工作区既有 LF/CRLF 提示）；未暂存、未提交。

本轮未进行窗口 GUI 手动验收或 Vulkan Validation，不以无窗口生命周期测试代替它们。
若下一步要求跨宿主完全一致的输入边沿、Mutation 时点或销毁回调物理能力，
需先明确行为契约并分别增加宿主集成测试；不能据此次小提取宣称整个生命周期已合并。

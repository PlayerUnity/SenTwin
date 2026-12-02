# SenTwin 运行时场景切换：发布、准备与单场景提交

2026-12-01。当前已完成多场景发布、异步候选准备、正式 Player 帧边界的单场景替换及 ScriptCore 请求 API。
以下保留各阶段的能力和提交边界；帧提交策略见第三步，跨语言接口和隔离示例以第四步为准。
以当前源码为准。`player-scene-lifecycle.md` 保留早期记录，当前 Player 已有场景渲染、
Runtime UI、物理和脚本；生命周期边界参见 `runtime-host-lifecycle-audit.md`。

## 现有能力核对

| 位置 | 当前能力与本步决策 |
| --- | --- |
| Build Settings / BuildSettingsService / 窗口模型 | v1 已有有序 `scenes`、每项 `enabled`、`startup_scene_uuid`。UUID 通过当前项目 Registry 解析；路径仅用于诊断。保留现有格式与唯一名单。 |
| PlayerManifest | 正式发布 v2 已有 `Scenes[{AssetUuid, RelativePath, Enabled}]` 与 `StartupSceneUuid`，以及 Resources/Dependencies/Files。正式包只写启用项且验证其资源类型、路径、重复 UUID 和启动项；无需升版或扩展字段。 |
| PlayerRuntimeContext | 读取 v1/v2，验证启动 UUID、重复场景、版本及路径；v2 保存已验证 Manifest，`scenes` 是已有元数据投影，不是新增配置源。 |
| PlayerDependencyCollector | 遍历每个已启用 Scene，递归收集 Prefab、Model、外部 Mesh、材质与纹理、对象材质覆盖、环境及其烘焙纹理、Input、脚本编译证据与程序集。容器内 Mesh 不误作外部文件；节点按原 UUID 去重，依赖边排序去重。直接复用。 |
| PlayerBuildPreflight | 检查 Build Settings、全部启用 Scene、启动 UUID、Scene 元数据、组件格式、版本、脚本状态和输出路径。部分资源缺失在预检中是既有 warning；正式发布随后必须通过依赖收集的严格完整性检查，不把 warning 当成可发布缺资源包的许可。 |
| PlayerDataBuilder | 重新收集并比对快照，复制完整依赖闭包、校验输入未变及包内 SHA-256。Scene 内容逐字节复制，仅包内文件扩展名使用规范拼写，原 UUID 不变。 |
| PlayerBuildService | 工作线程准备独占 staging，验证完整包；主线程核对项目/构建 Generation 后原子发布。失败、取消、过期不提交输出，已有输出不覆盖。复用现有发布事务。 |
| PlayerSceneSession | 首次加载使用 `StartupSceneUuid`；第三步新增独立活动 UUID，复用原加载器、单 Scene 的 Behavior/Physics/Input/UI/可选 C# 生命周期进行帧边界替换。 |

## 实际补齐项

1. 在 Player 场景服务中增加 `resolve_player_scene_path(context, scene_uuid, output)`。
   它是只读解析 API，不创建 Scene、不切换活动 Scene、不启动 Runtime。
   只接受现有场景表中已启用的稳定资源 UUID；不存在、禁用、未列入名单、类型错误或文件缺失均拒绝。
   失败保留调用者原 output，返回结构化诊断；不可用场景使用 `SceneUnavailable`。
2. 提取并复用原包索引读取逻辑。v2 使用 Manifest 场景表和 Resources；v1 使用既有
   Manifest 场景投影与 `AssetIndex.json`。实际文件位置由 UUID 资源索引给出，
   场景显示名、诊断路径、相对路径或作者绝对路径均不作为别名或后备入口。
   启动加载复用相同名单检查，修补直接构造旧上下文时绕过 enabled/名单的漏洞；
   启动场景不可用仍沿用 `StartupSceneMissing`。
3. 发布服务依赖失败消息选择第一条 **Error**，携带失败 UUID 和引用链；
   不再可能把前置 Warning 当作失败主因。失败状态和原子发布规则保持原样。
4. 加强已有自动测试，不增加另一套清单、依赖收集器、脚本入口、Scene 文件格式或作者数据迁移。

解析当前采用同步完整包校验及索引读取，适合准备阶段与低频调用；不能放在逐帧路径。
后续如需缓存，应复用包生命周期内的已验证索引，并保留包身份、名单与安全路径校验。

## 自动回归范围

| 测试 | 覆盖 |
| --- | --- |
| SenTwinPlayerDependencyCollectorTests | A/B 共用 Model→Mesh/Material→Texture 和递归 Prefab，只出现一份原 UUID；B 独有 Prefab→作者材质→Texture；缺失 B 纹理有 Scene 引用链；禁用 B 后不收集其闭包。 |
| SenTwinPlayerDataBuilderTests | A/B 共用纹理与 B 独有纹理、禁用 Scene 的缺失依赖不入包、缺失 B 依赖不发布；实际项目程序集只由非启动 B 的 Script 引用仍入包；源 Scene 字节不变。移动发布目录、隐藏含 Library 的整个作者目录后解析 A/B 并加载启动 A；名称/路径/禁用及未打包 UUID 拒绝。 |
| SenTwinPlayerBuildServiceTests | 保留旧单场景正式发布；通过完整服务发布 A/B，指定 B 启动，移动包并隐藏作者目录后从 Manifest 重建上下文、解析两份 Scene、加载 B；缺失 B 依赖、禁用启动场景和重复 UUID 均不发布；原有取消、过期、损坏与重试用例继续回归。 |
| SenTwinPlayerSceneSessionTests | 旧 v1 单场景真实无窗口加载、启动、tick、关闭；诊断路径错误仍按 UUID；即使索引有文件，禁用或未列入场景表也不能启动/解析；重复 UUID 和名称/路径拒绝。 |
| SenTwinEnvironmentTests | 启动 A 无环境、非启动 B 独有真实烘焙环境及四份纹理仍全部发布；禁用 B 后环境闭包不入包；脱离原 Assets/Library 后烘焙数据独立可读。 |
| BuildSettings / Preflight / Startup / BuildSettingsBuildController 相关测试 | 保留现有列表、顺序、启动项、重复 UUID、版本、输出与身份隔离规则。 |

上述测试不需要清 Library、重新导入项目或改写用户源 Scene。测试改动限于各自临时 fixture。
不执行手动验收；原生 DLL/Shader 占位 fixture 只证明发布编排和无窗口加载，不能证明异机 GPU 行为。

## 切换状态与后续风险

第一步完成时：包可包含 A/B，启动场景仍由唯一 `StartupSceneUuid` 决定；
能按 UUID 查找已启用且已打包的 Scene。运行中的 Player 仍只有一个 SceneSession。
本文件的第一步只有发布基础；第二步记录请求/异步准备，第三步完成活动 Scene 替换。
当前仍不支持 Additive Scene、跨场景对象持久化；第四步接入 C# 切换 ABI。

第一步列出的后续事项（生命周期与交接已在第三步处理）：

- 在安全帧边界停止旧请求，失效 Epoch/Generation、输入快照、UI 焦点与异步回调，拒绝旧 Mutation。
- 候选 Scene/依赖失败时保留或恢复旧会话；明确 Awake/Enable/Start 与 Disable/Destroy 的顺序。
- 脚本 catalog/Host、物理世界、输入配置、环境和 GPU 资源各自的所有权与等待完成屏障。
  当前 Editor/Player Stop 回调时物理可用性仍有已记录差异，不能假设完全同构。
- 本步只保证现有 Player 支持的依赖类型完整发布；不引入动画等尚不受支持格式的转换或静默降级。
- 包校验是完整性检查，不提供签名或恶意篡改后的授权保证。v1 继续沿用历史只读索引兼容，不补写校验表。

## 提交边界

建议作为一个“多场景发布基础”提交审阅：Player 包索引/解析及启动复用、
依赖失败诊断、相关已有测试扩展和本文。工作区原有品牌迁移与其他功能改动不属于本步。
没有执行 git commit。异步准备和帧边界替换分别在后续步骤实现，应各自形成可独立审阅的提交；新增脚本切换 API 不在本轮范围。

## 本轮验证

2026-12-01 本机 Windows x64 验证完成：

- `build/sentwin` 的 `SenTwinPlayer` Debug 构建成功；本文表中相关测试目标及
  `SenTwinPlayerStartupTests`、Build Settings 的 Service/Window/BuildController/Preflight
  Debug 目标全部构建成功。
- 执行 `ctest --test-dir build/sentwin -C Debug --output-on-failure -R 'SenTwin(Player|BuildSettings|EnvironmentTests)'`，
  **15/15 通过**，总耗时 23.93 秒。含旧单场景托管生命周期、Player CLI/版本/缺包进程测试。
- 构建记录：`build/sentwin/runtime-scene-foundation-build.log`；
  CTest 记录：`build/sentwin/runtime-scene-foundation-ctest.log`。
- 本步相关已跟踪文件 `git diff --check` 通过。未执行手动测试、未改写用户 Scene、未清 Library、未重新导入资源。


## 第二步：请求与异步准备（2026-12-01）

本步只准备候选，不替换当前 Scene。`PlayerSceneSession::request_scene_switch` 接受现有包内 Scene UUID，
返回稳定 `SceneSwitchRequestId` 和 `SceneSwitchResult`。Request/Status/Cancel/Pump 都由 Player 所属主线程调用。

- 当前场景返回 `NoChange`，不分配任务；无任务时 RequestId 为 0。
- 已有同目标请求返回 `Reused`，使用同一个 RequestId；不同目标返回 `Busy`，返回当前活动请求信息，不建立队列。
- 新请求获得进程内单调 RequestId；失败也保留对应 ID。取消尚在退出的 Worker 时，
  在其完成清理前继续 Busy，避免快速取消重试产生无界后台任务。
- 状态按 `Queued → Reading → Validating → AwaitingCommit` 展示，没有百分比。
  可终止为 `Failed` 或 `Cancelled`，错误码/消息区分非法目标、缺失资源、损坏数据和准入拒绝。
  第二步只为真正提交保留 `Committed`；第三步接通其正式发布路径，准备阶段的 `committed()` 仍为 false。

### 复用边界

启动加载时冻结已有 `RuntimeAssetRegistrySnapshot`、Manifest 和只读 ProjectContext。
Worker 借用同一份不可变包快照，不重新扫描作者 Assets/Library，也不复制建立另一份权威名单或数据库。
请求主线程只检查现有名单、取得准入并启动任务，不读文件、不哈希全包。

提取 `Scene::load_from_file` 原有组件解码到同一 CPU 函数，供原加载器和
`parse_component_scene_snapshot` 共用；后者产生纯 `SceneAuthoringSnapshot`，调用既有完整快照校验，
不构造 Scene、GameObject 或 Runtime 实例。Prefab 关联/基线也只做持久数据校验。
持久 UUID 遍历与发布依赖收集器共用 `visit_asset_document_references`；Input/Prefab/材质/脚本清单
继续使用原序列化器和脚本身份校验，不启动编译器、VM 或生命周期回调。

每次最多一个 Worker，使用现有 `ResourceWorkAdmission` 的 ModelRead CPU/IO 通道和保守 unknown 工作内存额度，
不是新的 Job System。现有 `TaskTrace` 的 `SceneValidate` 记录排队、执行、等待提交及失败/取消；准备完成不会记 Completed。
候选保留期间继续持有原准入内存租约，失败或取消后释放；不通过提前释放预算来掩盖待提交内存。

Renderer 的既有 `CommitFrameBinding` 内调用 Player 的非阻塞准备结果 pump，
使用同一 `ResourceCommitBudget` / ModelHandoff 接收纯数据指针。没有预算时继续等待，
不会另开一份帧预算。取消/关闭的必要释放按已有 Cleanup 例外计时；没有 future::wait/get、join 或新增 GPU 等待。
最小化而没有绘制帧时允许准备结果留在等待提交；取消/关闭仍可执行。

### 必需数据与后续流式资源

切换必需数据包括完整场景文档、组件/层级/稳定 ID 校验、Prefab 持久定义、作者材质绑定、
输入定义及脚本清单身份等 CPU 数据。v2 持久文档沿用包内校验记录；依赖闭包来自原 Manifest，
v1 继续使用只读索引/Artifact 依赖元数据和实际持久引用。
所有目标引用都必须能按 UUID 找到且文件存在；类型和发布大小不匹配也失败。
候选 Scene 文档（以及 Worker 递归验证的 Prefab JSON）在 v2 上校验即将解析的同一份缓冲字节；
不能读入候选后再通过第二次打开文件的哈希来确认这份内容。保留首次文件大小/修改时间的提交前复核。

Model/Mesh/Texture/Environment 的有效包内身份与文件可用性要检查，但不读完所有容器几何、
不申请最高 LOD、纹理驻留或 GPU 资源，也不把 GPU/高精度资源准备作为候选 CPU 数据的完成条件。
存在这些待流式内容时 `streaming_resources_pending=true`；`required_data_ready` 仅在预算允许主线程接收后为 true，
这两者都不等于场景已切换或全部资源已加载。

### 取消、代际与关闭

取消先发停止信号并取消现有准入票据；读取和 JSON 解析在后台检查取消。
任务只持有自己的不可变输入与共享邮箱，不捕获 Player/Scene/AssetManager/Renderer 指针。
关闭失效本次准备代际并立即脱离任务；迟到 CPU 结果由 Worker 自行丢弃和释放，
不能进入重开的 Player。邮箱接收还核对 RequestId 和代际。
Worker 采用任务专属线程并安全持有自身状态，主线程不等待退出；并发数与保留内存仍受同一资源准入约束。
不可中断的底层文件调用结束前，其真实工作额度继续保留，不能伪称内存已经释放。

`SenTwinPlayerScenePreparationTests` 使用条件变量屏障控制读取前、校验后、发布前和完成时点，
覆盖 A 连续 Tick、快速重复请求、Busy/NoChange、预算耗尽、损坏 Scene、缺失资源、
准入排队时取消、等待提交取消、关闭重开后的迟到结果，以及关闭清理。
候选含相机、UI 和会生成对象的 Behavior；等待期间 A 的对象表/相机/物理步数验证其未提前接管。
本轮 Windows x64 Debug 验证完成：

- `SenTwinPlayer` 与上述测试目标 Debug 构建成功，最终重新链接使用同一版 Player 场景服务。
- 执行 `ctest --test-dir build/sentwin -C Debug --output-on-failure -R 'SenTwin(Player|BuildSettings|EnvironmentTests|CandidateSceneState|SceneAuthoringSnapshot|SceneRestoreTransaction|ComponentSnapshot|CSharpScriptRuntime|ResourceWorkAdmission|ResourceCommitBudget)'`：
  **23/23 通过**，总耗时 **29.09 秒**。
- 包含新增受控准备测试、旧单场景/托管生命周期、发布/环境/依赖回归、
  快照/候选/恢复事务、C# 运行时和既有资源准入/提交预算测试。
- 构建日志：`build/sentwin/scene-prepare-build.log`、`build/sentwin/scene-prepare-final-build.log`；
  测试日志：`build/sentwin/scene-prepare-ctest.log`。
- 本步相关文件 `git diff --check` 通过；未执行手动测试或 git commit。


第二步的“等待提交”只表示必需 CPU 数据就绪，不包含候选对象发布、生命周期或 Renderer/GPU 交接。
这些由下述第三步完成，包内 `StartupSceneUuid` 保持不变。

## 第三步：正式帧循环的单场景替换（2026-12-01）

### 活动身份与所有权

`StartupSceneUuid` 仅用于首次加载与包身份验证。Session 的 `active_scene_uuid()` 和
Scene 的 `runtime_scene_uuid()` 保存真实活动 UUID；Behavior、Physics、UI、相机查询及
Renderer 模型异步身份均使用活动 UUID。每次重新进入 A 或 B 都获得新的 PlaySessionGeneration、
RuntimeEpoch、Physics generation、Scene render scope/lifetime 和 UI 组件实例身份。
对象 ID 相同不代表同一运行对象，旧 Mutation、UI token、相机查询及模型结果必须通过现有 Scope 校验。

Renderer 借用的 Scene 地址保持稳定：候选先通过原 `load_from_document` 构造未发布的 CPU Scene，
之后由 `replace_runtime_publication` 把其对象、层级、Prefab 关联、模型待加载状态、相机、灯光和环境设置
移入原 Scene。原 AssetManager、项目只读 Registry、CPU/GPU 缓存及 Vulkan Device/窗口保留；
原始 Scene 文件和启动配置不写回。候选不运行 Awake/Start、物理、UI 或相机接管。

### 提交点与可取消边界

正式宿主只在 `VulkanRenderer::draw_frame` 成功 present 后、当帧所有 CPU 记账结束时调用
`advance_scene_switch_at_frame_boundary`。此处仍位于原 `CommitFrameBinding` 内，下一次 Tick 才运行 B。
所属线程、Tick 重入、提交重入与帧预算检查共同阻止脚本、碰撞或 UI 回调直接提交。
请求与取消仍可从所属主线程发起。最小化或帧预算不足时不提前替换。

1. Pump 以原 ModelHandoff 预算接收 Worker 的不可变结果。
2. 一次获准的帧边界构造完整 CPU 候选，复用 Scene 加载器和快照检查，并复核已检查文件的大小/mtime。
   此帧结束后仍运行 A，保留一个可取消的候选阶段。
3. 后续获准的帧边界再次复核必需输入；`BeforeExit` 是最后可取消点。
   在此之前的读取、构造、检查异常或取消均释放候选与准入租约，保留 A 的运行身份。
4. 发布 `Committing` / `irreversible=true`，之后拒绝取消。停止 A 更新与事件入口，
   执行原 Stop 顺序：失效 Scene epoch → Behavior Disable/Destroy → UI/脚本实例 → Physics → 输入/捕获清理。
5. Renderer 丢弃旧 CPU 借用，接纳 B 的持久数据；更新活动 UUID，启动新运行代际，
   初始化 B 的物理和 Behavior 一次，成功后才发布 `Committed`。Start 沿原规则在下一次 Tick 执行一次。

切换期间保留同一项目的私有 DotNetHost，只结束 A 的脚本实例、程序集会话和 catalog，再初始化 B。
这是 hostfxr/CoreCLR 的进程生命周期约束：不能将一次场景退出等同于重新卸载并启动整个 CLR Host。
完整关闭与不可逆失败仍释放 Host。原有单个 Behavior 回调异常隔离策略保持不变。

### 不可逆失败策略

A 开始退出后不再尝试还原 A。B 数据接纳、Runtime 初始化或后续必要提交步骤发生异常，
包括非 `std::exception` 异常，都停止并清理不完整 B，清空活动 UUID/对象表，释放候选和预算，
发布 `FailedAfterCommit` / `InitializationFailed`。该 Session 拒绝直接再次 Start；
正式 SceneWindow 抛出错误并沿既有关闭路径退出。必须显式关闭/重新 Load 才能建立新会话。
不会重复 A 的退出回调，不留下两个半活场景，也不会把失败报告为成功回滚。

### 输入、事件与资源退休

沿原 RuntimeUiSession/事件系统失效规则清空焦点、指针/键盘待派发事件、文本编辑/IME 会话、UI 缓存，
并释放鼠标捕获。原 InputRouter 增加场景边界的按住手势隔离：当前按住的键/鼠标及其物理释放采样都不进入 B；
边沿、文本、滚动和鼠标 delta 清空。平台窗口和输入采集器不重建。

Renderer 取消旧模型任务与上传计划，但保留运行中任务的原 owner 到非阻塞排空点；
清空 CPU model binding 和待首帧引用，失效旧 UI 布局及深度历史。
已提交的其他帧槽仍保留 RendererInFlight 引用，按其原 Fence 完成后退休。
不添加按 UUID 全局禁用标记，不清理共享项目缓存；共享 Model/Primitive 可复用，
未共享资源继续由引用、缓存预算与延迟退休规则决定释放，不保证退出场景的当帧立即回收。
切换没有新增 `vkDeviceWaitIdle` / QueueWaitIdle；完整关闭仍使用原 GPU 排空规则。

### 就绪与时间指标

- `required_data_ready`：已接受必需 CPU 数据，尚未发布场景。
- `Committed`：B 是唯一活动 Runtime；不表示所有 Model/Texture/LOD 达到最高质量。
  `streaming_resources_pending` 保留该请求仍有正常流式资源的事实，不伪造全部加载完成。
- `candidate_build_milliseconds`：候选 CPU Scene 构造与校验，发生在 A 退出之前。
- `commit_milliseconds`：不可逆点起到 B 初始化及准备结果释放结束；单独记录 `SCENE_SWITCH_COMMIT`。
  不包含后台排队/读取/解析和候选构造耗时。
- `first_valid_frame_milliseconds`：提交结束到同一活动 render scope 具有有效相机输出并成功 present 的 CPU 观测时间。
  初始为 -1；旧 A 的 present 不计入 B，也不是显示器扫描完成或最高画质保证。
  独立、有界的 `last_scene_commit()` 保留该记录，即使 B 首次 Update 已经发起下一次请求。
- Player 从录制结果记录 Scene scope、相机修订、Display 代际和 Swapchain 代际，只在成功 Present 后发布相机呈现就绪。
  无相机时的清屏和 Screen Overlay 仍可呈现，但不发布相机就绪；切场景、相机替换和 Swapchain 重建后不能复用旧记录。
  首次 Startup 初始化仍可读取新建目标尺寸；运行后的脚本相机视口和 World UI 依赖当前相机的实际呈现。
- 提交前失败保留 A；两类终止失败和取消均清空已释放候选的就绪、流式待处理和对象数提示，不宣称还有半个候选可见。

### 自动回归与提交边界

`SenTwinPlayerSceneSwitchTests` 覆盖 A→B→A、同 ID 的旧句柄/相机/UI token 拒绝、
真实活动身份与代际、共享 CPU 资源、输入按住隔离、焦点/捕获及物理清理；
覆盖候选构造前、退出前、退出后、数据发布后、Runtime 启动后的故障，
退出前输入消失、最后可取消点、不可逆后取消拒绝与未知异常清理；
初始化回调内同目标请求复用原 RequestId、不同目标 Busy，仍不建立队列。
原受控准备测试继续覆盖 Busy/NoChange、取消、迟到结果和关闭重开。

`SenTwinPlayerManagedLifecycleTests` 执行真实项目 C# 的 A→B→A：
每代 Awake/Start 一次，A.Disable/Destroy 在 B.Awake/Start 前，反向同理；
在 Update/碰撞日志回调中尝试提交也必须被 Tick guard 拒绝。

`SenTwinPlayerSceneSwitchValidationTests` 使用隐藏 GLFW 窗口和正式 Player Renderer，
真实 Vulkan Validation 下执行 A→B→A→B→A，验证不同相机与烘焙环境、同一窗口/Device、
共享 Model GPU 上传次数不增加、Primitive GPU 身份不变、纹理退休记账、首个有效 present，
以及受控 CPU 任务未完成时关闭、再释放迟到结果。
同一 Renderer 静态库由 Player 与此测试共同链接，不维护另一套渲染实现。

建议第三步独立提交：Scene CPU publication、Session 活动身份/提交状态机、InputRouter 边界隔离、
正式 Renderer/Window 交接、验证诊断、回归与本文。第一、二步及工作区其他既有改动应分开审阅。
没有执行 git commit，不包含 Editor 切换、Additive Scene、持久对象或 C# 新切换 API。

后续风险：候选对象构造和不可逆提交仍是原主线程加载器的原子步骤；
复用帧预算准入与超时记账可推迟开始，但不能抢占长生命周期回调或大场景构造，仍可能产生长帧。
文件大小/mtime 复核防止常见发布输入变化，不是恶意并发修改的事务/签名保证。
首帧指标观察有效相机输出，不衡量最高 LOD、全部纹理驻留或所有异步模型可见。
本机 GPU 自动验收不替代其他驱动/平台验证。

### 第三步最终验证结果

2026-12-01，Windows x64 Debug：

- `SenTwinPlayer`、新增切换/Validation 测试及全部选定回归目标构建成功，最终统一链接到当前代码。
  相机回归复用已有 `SenTwinPrefabDataTests --runtime-camera-query`，没有另建 Scene 测试运行时。
- 相关 CTest **39/39 通过，总耗时 43.70 秒**。包含前两步的发布/依赖/准备回归、
  新增切换与真实 Vulkan 验收，以及输入、UI、相机、Behavior、C#、Physics、候选/快照/恢复和资源预算回归。
- `SenTwinPlayerSceneSwitchValidationTests` 在 **NVIDIA GeForce RTX 3060 Laptop GPU** 上实际运行，
  启用 `VK_LAYER_KHRONOS_validation`，包含设备销毁检查的 **Validation error count = 0**。
  日志另有两条本机已有的 Vulkan Loader 通用错误：Steam 的 Overlay/Fossilize 隐式层 JSON 不存在。
  它们保留为 `Vulkan Loader` 诊断，不计入 Validation 类型错误；未修改系统注册表。
- 此小型 GPU fixture 四次替换的 commit 为 **8.33–9.58 ms**，提交结束至首个有效 present 为
  **4.81–7.53 ms**；候选构造单列为 **7.88–9.79 ms**。这些是本机功能回归的样本，不是大场景性能保证。
  真实 C# fixture 的 commit 为 **26.28–30.17 ms**，也说明原子生命周期步骤仍可能超过帧预算；
  没有用等待 GPU 或把后台准备时间混入 commit 来掩盖这一限制。
- 最终构建日志：`build/sentwin/scene-switch-final-build.log`、
  `build/sentwin/scene-switch-final-linked-build.log`。
  测试摘要：`build/sentwin/scene-switch-final-ctest.log`；完整输出：
  `build/sentwin/scene-switch-final-ctest-details.log`；身份/时间/Validation 摘录：
  `build/sentwin/scene-switch-final-diagnostics.log`。
- 本步相关已跟踪文件 `git diff --check` 通过，新增文件也检查了尾随空白。
  未执行手动测试、git commit、用户 Scene 改写、Library 清理或资源重导。

## 第四步：ScriptCore API 与隔离示例（2026-12-01）

公开 `SceneManager.RequestSwitch`、`GetStatus`、`Cancel`、`Status` 和 `ActiveSceneUuid`，
返回值类型 `SceneSwitchResult` / `SceneSwitchRequestId`。完整接口契约见 [C# 场景 API](csharp-scene-api.md)。
只接受原包场景名单中的 UUID，读取同一个 PlayerSceneSession 状态机，不新增资产名单、数据库、Job System 或帧预算。

沿现有回调作用域桥接：ScriptCore → NativeManagedBridge → 当前 RuntimeBehaviorContext 的
IRuntimeMutation/RuntimeBehaviorWorld 网关 → PlayerSceneSession。默认宿主能力返回 NotSupported，
因此 Editor Play 不会加载 Player Scene 或更改作者 Scene。Native 回调仍检查真实调用者 Handle/Generation
和 TLS 回调作用域；RequestId 只是状态记录标识，不能转换成对象操作权限。

Request 仅接入已有后台准入与邮箱；实际 Scene 替换仍在第三步的主线程 present 后边界执行。
取消只能发生在不可逆点之前。没有托管完成回调、Task continuation 或旧对象保留。
Session 只保留当前/最近请求和最近一次成功提交的值记录；未知/过期 ID 返回 RequestUnavailable，
取消未知或已提交请求返回 CancellationRejected，不能取消另一个请求。重新 Load 清空旧请求状态。
A 可在退出前轮询失败/取消；B 的 Awake/Enable 查询活动 UUID 已是 B，Start 可观察最终 Committed。

Native bridge、ScriptHost、ScriptApi 数字版本同步为 **9**，正式包和项目脚本 Manifest 沿原规则验证版本。
回调表从 120 扩展为 128 字节；新增请求/响应分别为 48/832 字节，响应只包含固定容量 UUID/消息和标量。
ABI 8/9 显式拒绝混用，不做静默降级。原有旧包携带自己的匹配运行时，新发布需使用新编译的项目程序集。

### 示例与自动验收边界

`examples/SceneSwitch/SceneSwitch.project` 是独立作者项目：A 青色、B 琥珀色，各有不同相机和 UI 标题；
共用 Shared 材质和 Cube Mesh，各自使用 Cyan/Amber 独立材质。
所有页面、按钮、UUID 和交互都在项目 Script/Scene 中，未写进引擎核心。
现有 Runtime UI 按钮支持切换、无效目标、提交前取消和 NoChange；显示真实阶段，正常加载没有展示用延时。

`tools/PrepareSceneSwitchDemo.ps1` 构建后运行正式发布回归，复用原 ScriptCompiler、
PlayerBuildService 的 staging/依赖完整性/原子发布。测试复制示例到独立短路径，隐藏作者副本并移动发布包，
再在新进程中加载私有 CLR，通过真实 C# Runtime UI 执行 A→B→A。
成功包位置写入 `build/sentwin/scene-switch-demo-latest.txt`，可直接用于后续最终验收。
发布 helper 从既有 MockAccount 测试提取共用，旧示例继续回归。

`SenTwinSceneSwitchPlayerPublicationTests` 自动验证跨语言 NoChange、未发布 UUID、Reused/Busy、
受控准备时 A 继续 Tick、取消及其状态、损坏/缺失 Scene 的失败查询、
退出/进入顺序、同 ID 的脚本重新进入、新 B 的活动身份与 Committed，以及加载中关闭后迟到结果释放。
必要同步屏障只存在于测试 Native observer 中，项目没有 sleep 或虚假进度。
Host 只记录至多 256 条诊断字符串，不持有托管对象；A.Destroy 与下一代 A.Awake 之间不得出现旧 A 的状态回调。
正式包注入损坏后恢复原字节，末尾再次验证 Manifest SHA-256，不交付损坏包。

托管回归另验证回调外调用拒绝及默认 NotSupported；真实 DotNetHost 回归执行同一默认宿主分支，
Native/Managed 布局测试核对新结构大小和字段偏移，ABI mismatch 回归拒绝旧版本。
真实 Player 托管生命周期回归还在每代 Awake 查询未知 RequestId、尝试取消未知 ID，
确认当前请求不受影响；Committing 中请求自己的活动 UUID 必须 Reused 原 ID，首次启动则为 NoChange。

建议第四步独立提交：Runtime 值契约/宿主网关、ScriptCore/ScriptHost/Native ABI 9、
跨语言回归、隔离示例、正式发布测试与共用 fixture、工具和文档。未执行 git commit。
原子初始化长帧风险与第三步相同；小场景的取消窗口可能很短，不为展示人为延迟。
Editor Play 仍明确不支持场景替换；本步无需单独手测，发布包留待最终验收。

### 第四步最终验证结果

2026-12-01，Windows x64 Debug：

- Native/Managed 相关目标与 `SenTwinPlayer` 构建成功。运行选定 CTest **34/34 通过，80.23 秒**，
  包含正式 SceneSwitch 发布、旧 MockAccount 发布、真实 C# 生命周期、DotNetHost/ABI mismatch、
  托管单元、脚本编译/源状态/运行时、Player 发布依赖及原切换/准备回归。
- 补充上述未知 ID 与初始化回调请求检查后，重新构建 Session 测试，
  SceneSession/ManagedLifecycle **2/2 通过，12.53 秒**。产品实现及示例包未因该测试补充而变化。
- 原正式 Player Renderer 的 Vulkan 回归在本轮同样通过，`Validation errors=0`；
  本步没有单独手测或启动示例窗口验收。
- 示例正式包：`build/scene-c3189054/Relocated/Player/SenTwinPlayer.exe`。
  Manifest v2 / ScriptApiVersion 9，A/B 均启用，Startup UUID 仍为 A；
  发布后的原作者副本已隐藏，运行验证在移动包的新位置和新进程执行。
  `cmake/VerifyPlayerPackage.cmake` 最终验证 **243 项 Manifest 文件**通过，
  包内 Player SHA-256 与最终 Debug 构建一致。示例源目录未生成 Library。
- 构建日志：`build/sentwin/scene-script-build.log`、`scene-script-regression-build.log`、
  `scene-script-final-build.log`、`scene-script-final-lifecycle-build.log`；
  测试摘要/完整输出：`build/sentwin/scene-script-final-ctest.log`、
  `scene-script-final-ctest-details.log`、`scene-script-final-lifecycle-ctest.log`；
  独立包验证：`build/sentwin/scene-script-package-verification.log`。
- 本步已跟踪文件 `git diff --check` 及新增源码/示例/文档尾随空白检查通过。
  未执行 git commit；示例的按钮与交互留在项目中，最终人工验收使用上述正式包。

## 2026-12-02 复核：候选字节完整性

复核当前 Build Settings、Manifest、依赖闭包、后台准入、候选/提交阶段、取消和关闭后，
保留同一份名单、原 ResourceWorkAdmission、帧预算及 PlayerSceneSession 状态机；Editor Play/Stop、ABI 和包格式不变。
修复前，Worker 可以读入同大小但不同内容的 B，在验证前如果文件恢复，第二次打开对发布文件做哈希仍通过。
受控测试让 B 在 Worker 读取之后恢复，旧实现误报可提交。修复后验证实际读取的内容，拒绝该候选，
A 继续步进且不换代，准备租约释放，恢复的原发布 B 可重新发起。这不是签名机制，也不承诺运行时对流式资源重新全量哈希。

正式发布回归增加一条隔离故障：移动包并隐藏作者目录后，在 A 活动中临时移走 B 独有的材质。
B 必须返回 MissingResource 并指明 UUID；A 的场景与 Play 代际不变且物理继续，准备额度回收。
故障副本恢复后仍走 A→B→A；健康包另核对前后文件指纹。无需手验。

本轮 SenTwinPlayer Debug 构建成功；场景、正式发布、Build Settings、准入/提交预算 CTest **16/16** 通过，
另四项真实 Player 命令行/缺包进程测试通过。实际 Vulkan 回归完成 20 次切换及加载中关闭，Validation 错误为 0。
构建和 CTest 日志为 `build/sentwin/scene-recheck-{build,ctest}.log`，诊断复现及 CLI 记录为
`scene-recheck-before.log` 和 `scene-recheck-targeted.log`。本轮正式包在 `build/scene-d4b65269/Relocated/Player`，
其 SenTwinPlayer.exe 与本次 Debug 构建 SHA-256 一致；包的只读回归与真实 Renderer 窗口测试分别计。

## 2026-12-02 复核：正式帧边界与相机呈现

保留已接通的 Present 后提交、旧 Runtime 退出／新 Runtime 启动、共享 AssetManager 和 Fence 退休。
本轮不增加 Device/Swapchain 重建或同步等待，也不改变 Editor Play/Stop。旧实现的相机就绪会沿用
上一 Scene 或上一交换链的记录，清屏/Overlay 也会设置该 Scene scope；失效的候选还会留有流式与对象数提示。
新增测试先在旧实现上复现两项问题（`scene-frame-boundary-before.log`）。现由本次录制且成功 Present 的相机帧
提供 Scene/相机/Display/Swapchain 四项身份，零表示没有当前相机呈现。失败或取消后不再显示已释放候选的提示；
后台耗时、候选构造、提交与首个有效相机帧仍分开，资源继续按原路径流式加载。

SenTwinEditor、SenTwinPlayer Debug 构建成功。相关 CTest **15/15** 通过，包括正式包、真实 C# 生命周期/请求、
同 ID 和输入/UI/物理隔离、预算与故障注入。
RTX 3060 Laptop GPU 在同步 Validation 下执行 20 次替换、清屏/Overlay、相机修订、两次不同尺寸和一次同尺寸
交换链重建、最小化/恢复和加载中关闭；Validation 错误为 0。此外三条代表画面的像素/hash、Draw 与阴影面计数
与上一轮日志完全一致。这不是 FPS 采样或用户视觉验收，无需单独手验。
该 Debug 小场景的 Worker 读取/校验记录为 11.01–17.55 ms（24 次准备成功，含故障注入前的准备），
22 次实际提交为 4.59–7.70 ms，提交结束到首个有效相机 Present 为 5.10–15.25 ms；不表示资源全部驻留，也不外推大场景。
证据：`build/sentwin/scene-frame-boundary-{build,editor-build,ctest}.log`。

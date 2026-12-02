# SenTwin Profiler 与有界资源调度实施方案

2026-11-22阴影CPU后续：[候选共享与收集前复用](shadow-correctness-cpu-audit.md)在原FrameDiagnostics追加实际源枚举/面筛选/提前依赖检查与命中计数，
保留旧索引和计时权威。静态Point不再先收六面，但仍有当前值检查；与原历史逐面成本、诊断开销和工业FPS限制分别报告。

2026-11-19接续：[最终回归与无变化帧维护](profiler-final-regression.md)处理确认仍存在的CPU Cache全扫及Preview摘要/预算整表循环，
保留已经增量化的Mesh/Texture/Registry分片与取消机制，补实际访问计数和诊断off/light/detail/panel隔离测量。
本文原审计缺口按批次链接阅读，不将历史“未实现”当成当前状态；工业FPS残余与人工B仍未关闭。
本轮相关CTest41/41、Editor/Player/托管Debug与Release测量目标通过；四组Release Editor各9阶段、独立Release Player两组正常退出。
真实Vulkan四项Validation错误0，Loader环境消息另计。部分大型预览预算拒绝、原子提交尖峰和Inspector主要CPU成本仍保留，
不把Profiler数据或局部准入描述为全引擎Job System/FPS问题完成。实际预算/线程/未迁移表、样本与待手验项以最终记录为准。

2026-11-18接续：[资源主线程提交预算](resource-commit-budget.md)复用原 Owner/FrameWorkBudget，选定路径共享实际 CPU 余额，
新增等待提交观测与完成队列反压；范围外 Registry/环境等仍保留原策略，不宣称全引擎 18ms 硬上限或 FPS 问题已解决。

2026-11-17调度接续：[有界资源准入](resource-work-admission.md)采用现有服务前 permit，先 Texture 后 Model/Preview，
不建立 Executor。当前实施范围、估算而非 RAM 硬限、未迁移 async/上游 Model 意图及测试状态以该记录为准。
用户已明确要求继续调度；Profiler 人工 A 仍待反馈，不以此自动标为通过。以下“未进入/未实施”是原审计/面板批次历史状态。

2026-11-17接续：[CPU与任务采集实施](cpu-diagnostics-capture.md)已完成CPU子集、只读快照和按需导出，相关14/14回归及Debug构建通过。
GPU后续实施见[GPU Timestamp采集](gpu-timestamp-capture.md)：复用原池/Fence、实例与提交身份、真实Pass和schema v2。
面板后续实施见[Profiler面板与集中验收A](profiler-panel.md)：发布快照消费、schema v3、Task与Owner预算；人工A待反馈，未进入调度修改。
以下保留实施前设计基线；缓存轻量化、调度准入及最新Release当前实测以2026-11-19最终记录为准，不能将本节历史缺口直接视为当前状态。

2026-11-16。状态：**当前源码审计与设计完成，本文提出的新增能力尚未实施**。
本轮只新增本文，不替换任务系统、不改渲染算法、不操作用户 Scene/资产，不暂存、不提交。
审计对象是 `codex/integration-acceptance` 当前含既有未提交修改的工作区，不是仅以 HEAD 代表当前程序。
没有启动 Editor/Player、重新导入资源或运行新的性能实验；历史测试记录不是本轮测试通过声明。

## 1. 依据、结论与实施边界

已读取根 `AGENTS.md`；相关规则与基线：

- [资产命名](asset-naming.md)、[完整帧诊断](model-frame-diagnostics.md)、[维护基线](model-resource-maintenance-baseline.md)。
- [模型提交/上传预算](model-commit-upload-budget-20261020.md)、[模型导入性能计划](model-import-performance-plan.md)。
- [预览预算](model-preview-budget.md)、[失败策略](asset-preview-failure-policy.md)、[消费者生命周期](asset-preview-demand-lifecycle.md)、[最终实测](model-preview-final-acceptance.md)。
- [Mesh 维护](mesh-cache-maintenance.md)、[纹理维护](texture-runtime-maintenance.md)、[Registry 启动](registry-startup-maintenance.md)。
- [局部阴影方案](local-shadow-plan.md)、[阴影最终回归](local-shadow-final-acceptance.md)、[运行时宿主生命周期](runtime-host-lifecycle-audit.md)。
- [Player 生命周期](player-scene-lifecycle.md)、[提交前 Inspector 接续](integration-acceptance-inspector-20261114.md)。

实际核对入口包括 `FrameDiagnostics.h`、`GpuPassDiagnostics.h`、`VulkanApp.cpp`、`PlayerSceneWindow.cpp`、
`VulkanRenderer.{h,cpp}`、`AssetManager.cpp`、`RegistryVerificationJob.h`、`AssetLoadJob.cpp`、
`CpuAssetCache.cpp`、`AssetPreviewService.{h,cpp}`、`TextureResidencyManager.cpp`、`GpuUploadQueue.cpp`、
`VulkanVisibilitySystem.cpp`、`GpuMesh.cpp`、各 Import/Build/Script Job 与 Editor 面板。以下“当前”均以这些实现为准。

结论：已有阶段计时、真实 GPU Timestamp、若干完善的局部预算和取消机制；缺的不是再建一套资源服务，
而是**完整宿主采样、统一指标身份、任务生命周期观测、轻量统计，以及少数确实缺失的跨任务准入/结果持有上限**。
先把观测做准确，再按实测补缺口。Profiler 不拥有资源、不决定 LOD，也不以改名或搬线程消除原成本。

本轮不引入大型 Job System、完整 RenderGraph、统一万能 Renderer/Task 类，不修改材质、光照、阴影过滤或主绘制效果。

## 2. 当前诊断能力与真实缺口

| 项目 | 当前真实实现 | 尚缺/容易误读之处 |
| --- | --- | --- |
| Editor 宿主帧 | `VulkanApp::main_loop` 的 `fd::Frame` 包住输入 begin、poll、draw、输入 end | 窗口 refresh callback 可在循环外触发 draw；须独立标识，不能冒充普通宿主帧 |
| Player 宿主帧 | `SceneWindow::run` 执行输入、`session.tick`、draw、输入 end；最小化 sleep 10ms | 此循环没有 `fd::Frame`，即使 Renderer 有 scope/query 代码也不能宣称 Player 已有完整 CPU/GPU 帧采样 |
| CPU 阶段 | thread-local `fd::Scope`，最多 64 层；子耗时从父阶段扣除，存储的是 exclusive 墙钟时间 | 没有 worker 时间线；不等于线程实际 CPU 执行时间；细粒度开关不同，导出须记录 |
| 等待 | `GpuWaitCPU` 包含帧 Fence、Acquire、image Fence；`SubmitPresentCPU` 合并 Submit/Present | 不能区分限于 GPU、swapchain 可用性、Present 调用和主动 sleep，更不能由 Present CPU 推导 GPU 时间 |
| 样本窗口 | 16 种 context、每种固定 1024 样本；5s 或缓冲满即汇总，固定数组计算分位数 | 早期文档的 256 是旧值；不是永久历史。汇总排序/字符串/Trace 仍同步占主线程 |
| 诊断输出 | `Frame` 析构后报告，`report_ms` 计入下一帧 DiagnosticsOutput 与 total | 与真实帧起止不完全同一口径；最后一次报告可能无下一帧可归属，不可当作无开销 |
| GPU | 支持有效位 wrap、timestamp period；Fence 后读 availability，无 WAIT_BIT；frame slot 关联原 frame id/context/flags/pass mask | 没有 Project/Scene/视图 revision、明确 submit serial；tag 在 record 时填写而非成功 submit 时确认；异常/无提交须明确区分 |
| GPU pass | Frame、Preview、Shadow、Scene/Game 的背景/模型/HiZ/几何/网格、选择、RuntimeUI、Presentation | Model 是 inclusive，不能加子项；Shadow 未分 Directional/Spot/Point，显示变换未单独计时，上传队列执行不在 graphics Frame 内完整覆盖 |
| 缺失数据 | GPU 内部用 -1，日志省略未测 pass；无 CPU summary 样本时返回零结构 | 新 UI 需要显式 N/A 原因及 sample count，不能把缺失/隐藏/不支持画成 0ms |
| 状态栏 | Renderer 每帧发布 metrics；FPS 来自 Renderer 两次时间采样之间的 delta，Draw 为上一帧 | 不是统一 HostFrame；GPU 字节是 Mesh recorded ranges 加 Texture payload，不是整卡显存/总 Vk 分配 |
| Background Tasks | `EditorTaskViewModel`、history、面板/状态栏；历史默认最多 100 个已完成条目 | 只有 elapsed/progress，缺排队、执行、结果等待、commit；部分 id 仅 UUID，多个实例可能合并；history 将消失任务推断为 Completed，不适合当严格 Profiler 终态 |
| Console | 4096 条待消费、每次最多消费 128；面板默认 2000 条、可见行 clipper；高频日志不进 Console | Trace sink 是同步文件 sink，不等于无成本；筛选/严重度计数仍遍历当前有界日志，须在 UI 细分中度量 |

### 2.1 不能被新 Profiler 带回热路径的扫描

已消除的历史扫描继续保持：GpuMeshCache `statistics/active_entries`、TextureResidencyManager `begin_frame/statistics` 为轻量入口；
例行回收有 cursor 和检查上限。`detailed_statistics/debug_validate/diagnostic_snapshot` 是显式明细，不能接到每帧图表。

仍存在的具体路径（不是推测已测出的毫秒根因）：

1. **CPU cache 统计**：`CpuAssetCache::statistics` 持锁遍历全部 models/meshes，重算分类字节和 `shared_ptr::use_count`。
   `publish_editor_background_tasks` 每帧为状态栏调用；`process_runtime_resource_cleanup` 还在回收前后各调用一次。
   `collect_unused` 即使预算内也先全扫 Mesh 求总量，超预算再全量候选排序；释放数量限制不等于检查量限制。
2. **Preview 摘要**：`AssetPreviewService::stats` 扫 cache、队列、active preparations 和 GPU work；cache 默认最多 512 条，
   是有界但非 O(1)。`task_view_model -> stats -> EditorLayer::background_tasks` 每帧调用，另有 120 帧 Trace。
   `request_diagnostics` 必须保留按需；不能因已有消费者 deadline 索引就声称 stats 已完全增量化。
3. **上传保活字节**：`GpuUploadQueue::retained_payload_bytes` 遍历真实 pending/slot slices 并用临时 set 去重；
   它不是历史 Mesh 扫描，但不能为了图表在一帧反复调用。统计应跟 request 生命周期去重记账，不扫描推导。
4. **局部阴影**：最多 4 Spot+1 Point、10 面；Point 静态可不重绘深度，但仍收集六面并比较依赖。
   当前逐面重复准备驻留候选/查找表；不称其已消除，也不在本阶段重写 Collector。

以上在后续批次分轻量 gauge 和按需明细：可可靠维护的字节/条目/状态增量化；外部引用精确值仍显式重算。
Profiler 不能额外创造每帧所有资源的引用枚举。

## 3. 实际帧顺序与线程边界

当前 Editor 的主线程同时执行 UI 与 Vulkan 提交，**没有可直接把工作随意移入的独立通用渲染线程**。
下文“GPU 安全点”表示当前 Renderer 所在线程、已经满足对应 Fence/slot/所有权约束的入口。

Editor 顺序：

1. 输入 begin → poll events（可能发生 refresh 回调）→ Renderer。
2. 帧槽 Fence → 上次该槽 Timestamp 回收/在途引用解除 → 资源清理。
3. Texture begin/update、Registry pump、Environment update → AssetLoad 结果接收 → Model 准备/上传维护。
4. resize/Acquire/image Fence → Scene/Play update、camera/UBO。
5. EditorUi：后台任务发布、ImGui begin、预览完成泵送/查询/各面板、待模型实例请求、ImGui end。
6. 最终灯光发布、References → CommandRecord：Preview、共享阴影、Scene/Game、显示/UI/Presentation。
7. 在途引用保活 → QueueSubmit → Present → Renderer tail → 输入 end → fd 报告（如到期）。

Player 顺序：输入与设备快照 → `PlayerSceneSession::tick`（Behavior/Physics/Scene/UI）→ Renderer 的共享维护/正式 Game 绘制 → 输入 end。
最小化时仍有宿主策略，随后主动 sleep；Runtime 不应被 Renderer 再 tick 一次。
初始化/resize/关闭已有的 idle/drain 单列为 lifecycle stall；启动显示窗口前的一次 queue idle 不是逐帧等待，也不能算作免费。

线程准则：

- 后台：只读路径/范围 I/O、Artifact 验证与解码、导入/预计算、目录/脚本清单，捕获自有值与取消 control。
- 主线程：Scene/Registry/ModelInstance 发布、Editor commands/Undo、ImGui、Project 生命周期判断；沿原操作令牌与 Generation 验证。
- GPU 安全点：Vulkan 分配/Descriptor 更新、命令记录、queue submit、Ticket 完成处理、帧槽退休；不授权 worker 直接操作 live VulkanMesh/Descriptor/Scene。
- 既有**磁盘事务提交**不等于**主线程内存发布**。ModelImportTransaction 已在 worker 写/验证并原子发布磁盘产物；不要为统一术语搬回主线程。
  Environment 当前 publish 则在主线程做重校验、写出/验证/原子替换，是真实待测提交成本，不能仅把 prepare 称为后台化完成。

## 4. 任务路径表：当前实现

表中“单任务”表示该 coordinator 的 gate，不代表整个进程总并发上限；“未设”表示审计入口未见对应硬上限，不能由驻留预算替代。
内存为应用持有 payload/容量；第三方库峰值、allocator 与驱动额外开销另计。

| 任务 | 提交者 → 排队/执行线程 | 当前并发限制 | 持有内存 | 取消检查点 | 主线程提交点 | 生命周期 Owner |
| --- | --- | --- | --- | --- | --- | --- |
| Model Import/Reimport | ProjectPanel → `ModelImportJob/std::async` → ImportService/Assimp/Transaction | 每 panel 一个 job；file operation/导入/删除有 busy 互斥；外部待导入列表另有 owner | 源解析/转换模型、Mesh、材质、纹理和事务结果；未见统一工作集字节 gate | Job 开始、导入返回/进入 Committing 前；当前 ImportService/Assimp 请求未传该 cancel control，长解析不能立即停止；事务中不强杀 | `poll_model_import_job/finish_model_import` → AssetManager 应用来源/变化；磁盘提交已在 worker 完成 | ProjectPanel 与 job；关闭取消并等待，不能弃置 future |
| Model Artifact load | Renderer 实例请求 → 轻量 deferred request → `AssetLoadJob/std::async` | heavy load+ready/publication 合计 2；128MiB/2048 upload 水位还限制新 admission | 不可变 CPU Model/Mesh/Material/Texture 结果、cache aliases；2 个槽不是字节上限；deferred 请求本身可含路径/材质表 | 读/解包阶段之间、Mesh/材质依赖循环、完成前；不能中断单次系统 I/O/解码 | `process_asset_load_jobs` 验身份 → `commit_artifact_model` handoff，随后分帧 GPU 准备 | Renderer + Project/Scene/Object/Runtime/Artifact identity |
| Model GPU preparation/instance publish | `process_model_uploads`，当前主线程 | 128 ops /16MiB/16ms 软准入；每帧至多一个 instance finalize | loaded_result、转换 payload、GpuMesh/texture owner；upload 保活水位 128MiB/2048 requests，单原子操作可超 | 每次 continuation 复验身份；删除失效后停止新增，已提交 Ticket 保活 | 全部必要几何就绪后 `Scene::create_model_instance`；单 Mesh 转换/实例构造仍原子 | 原 PendingModelUpload、GpuMeshCache、Scene；不新增模型缓存 |
| Chunk 当前恢复/细节 | Visibility 的需求/预算 → `GpuMesh::set_chunk_resident/allocate_and_upload_chunk`，主线程 | 恢复分配最多 256 chunks/32MiB/2ms 软准入；实际传输另限 | GpuMesh 原保留 CPU streams/payload、pages、原 upload owners | 当前需求/资源代际、引用与 Ticket 完成状态；不能销毁在途 ranges | 原 residency/promotion，完整实例发布规则不变 | Visibility/GpuMesh/Renderer；没有独立 Chunk Demand 权威 |
| Chunk 范围读 Job（能力存在） | `MeshChunkLoadJob/std::async`、`ChunkGpuUploadScheduler::enqueue` API | 每 job 一个 future；scheduler 有 frame byte 限制 | 解码 chunk、校验结果、上传 payload | 分阶段范围读取/解码前后、checksum 与 identity 校验 | 原 scheduler/residency | **此次未找到生产 submitter 调用 start/enqueue**；不可按 API 存在宣称正式路径已运行按 Chunk 后台读 |
| Texture Artifact load/decode | TextureSystem request → `TextureResidencyManager::request/std::async` | 每 key 一份当前加载；未见全局并发/解码字节 admission；每轮只 poll 64 不代表只启动 64 | 每 future 解码 TextureAsset、ready 结果、取消 drain；1GiB 是默认 GPU residency payload 预算，不限这些 CPU 峰值 | 读前/读后检查；失效 detach 至原取消结果集合，不能中断已开始读取 | `update/take_ready_uploads` → TextureSystem/GpuUploadQueue，最多取 16 ready/轮 | Project 共享 TextureSystem/ResidencyManager；Scene 只停止自己的 touch |
| Preview CPU | 可见 Project/Inspector query → 原 service 有界优先队列 → worker threads | 默认 1 worker；可配置。256 描述符/2MiB；所有 worker 共享 64MiB 准备 reservation | 单请求≤64MiB；retained output 共 32MiB，cache/结果/桥别名同 lease 计一次 | deadline/最后消费者、索引/LOD/Mesh/节点安全阶段；完整验证分块检查；Key+Generation | `pump_cpu_completions` 默认 8/次 → ReadyForGpu；不发布 GPU Ready | Project UUID+operation token/service session；Scene 切换不关闭有效 Project 需求 |
| Preview GPU | 原 GPU Bridge/Renderer 延期队列 → record/submit/Fence | 8MiB/帧、4 offscreen/帧；完整几何请求≤8MiB/16384 draw items；延期≤120记录帧；GPU 图128MiB、几何64MiB含退休 | 原 output lease、geometry/targets、在途/退休；不是另存一份预算外 CPU 结果 | submit 前复验；submit 后仅撤发布权限，完成再退休 | Fence 后同 session/Key/Generation 才 Ready，完整 Chunk 覆盖 | 原 Preview Renderer/Bridge 与服务；Inspector 优先、每8次给低优先级公平轮次 |
| Registry verify/repair/save | AssetManager 首交互后 pump → 基线分片 → `RegistryVerificationJob/std::async` → 保存/旧容器退休 async | 一个维护链，save 未完成不发新 verify；周期30s，worker 32项/约4ms yield2ms；不是并行每资产一个job | 私有 indexed sources/artifacts、persistent registry、diff/publication；结果内可有多份表，未设总字节限 | 枚举/解析批次；提交前 Project token、两份 registry generations、磁盘版本；save guard/原子替换 | copy 32行/约2ms；metadata 4个/约2ms；通知32个/约2ms；容器交换，旧表后台释放 | AssetManager/Project；Player readonly 不启动此链 |
| Environment 预计算 | 显式导入/重试 → `EnvironmentImportCoordinator` → Job async | 每 coordinator 一个请求；HDR≤64MiB、4096×2048；cube≤256/diffuse≤32/LUT≤128，samples≤1024、总work≤2亿 | 浮点 panorama、derived textures、LUT、结果；尺寸/采样有界，但没有跨类别 reservation | 扫描行/预计算安全阶段、源 hash、publish前 token/generation；不是每帧卷积 | `pump` → `publish`：当前含源 hash 重读、纹理写/验证、manifest/registry 原子发布；需拆分测量 | Project coordinator/job；共享 LUT 沿原依赖 |
| Environment 运行时加载 | Scene 配置 → `VulkanEnvironmentSystem::update/std::async` | 每 system 一个 future；四依赖路径，每纹理文件≤8MiB | manifest+4份CPU纹理，旧完整GPU资源及帧槽 pins | 依赖之间检查；Scope/lifetime/registry/config 变化推进 generation | 主线程注册纹理 → 原上传；完整4资源才切 active；descriptor 在安全 slot 写 | Renderer + Scene 发布身份，GPU texture cache 仍 Project 共享 |
| Project move/delete/模型删除 | panel 请求 → file-operation async 或 `ModelDeleteJob` | 原 panel gate 单操作；批量列表逐个推进 | 文件列表、身份、可回滚磁盘操作结果，无 decoded geometry | file operation 有 cancel；ModelDeleteJob 没有通用中途取消，磁盘事务须结束/回滚 | `poll_file_operation/finish_model_delete` 应用原 Registry/事件，runtime detach 在原安全流程 | ProjectPanel/job；不能把关 Project 当强制终止删除 |
| 目录清单/模型设置元数据 | DirectoryCache dirty/full request 或菜单 → async | DirectoryCache 单 future，dirty 合并；settings 单 future | 目录树快照/entries、ModelSourceMeta；无显式整体字节 gate | DirectoryCache 按 root generation 拒旧，但扫描无中途取消 control；settings 无主动中断 | `update` 合并事件/发布目录；菜单结果回填当前状态 | ProjectPanel/DirectoryCache；full scan 不等于资产身份 repair |
| Scene 文件验证 | EditorLayer open_scene → 自有 pending → detached thread | 当前 pending 指针只有一份，旧线程仍可运行；未见进程级并发 gate | 自有路径/control、验证时文件/JSON；旧结果安全拒绝不等于旧 CPU 停止 | 主要是 ready 后 Generation/Project token 拒旧；验证未接中途 cancel | `pump_scene_load_request` → 原 Scene load/restore | EditorSceneSession/请求 control；不借旧 Scene 裸指针 |
| C#编译/监测、Input/字体辅助 | compile job async+外部编译器；source monitor async；Input pending futures；字体 async | Compile/Monitor/Fonts 各单当前 job；Monitor旧future可retire；Input列表/旧验证任务未见统一gate | 源清单/diagnostics/程序集、Input结果、FontFace/atlas；不能声称同属于64MiB Preview预算 | Compile token可终止compiler process；monitor扫描control；Input请求身份publish；字体主要stamp拒旧 | 编译service manifest/state、Input loader.publish、Fonts主线程atlas；托管生命周期仍宿主安全点 | Project script services/EditorLayer/预览字体 owner，不交给资产GPU池 |
| Shader/PSO | CMake `glslangValidator` 生成SPIR-V；运行时Renderer读SPIR-V/建pipeline | 构建并行由CMake；运行时初始化/重建/首次使用同步，无通用Shader后台队列 | SPIR-V、driver编译/PSO；不能由文件字节推算driver峰值 | 构建/宿主生命周期；Vulkan创建调用不可被任务取消强杀 | 当前 GPU 安全点安装 pipeline | 构建系统/Renderer；发布 Player 不执行Editor Shader源编译/环境预计算 |
| Player发布/预检 | BuildController → BuildPreflight/BuildService detached worker | 每 service 一个 control；不能据此称全进程一个线程 | 发布依赖快照、manifest、分块copy/hash与staging；保留结果至消费 | stop token、逐文件/hash/copy边界；旧Project/build generation拒绝 | `try_take_result`校验后最终目录原子rename；preflight只发布报告 | BuildController/service control；detached自有control可存活至清理，析构cancel不等于已经join完成 |
| Hub与Physics边界 | HubTaskQueue/ProjectValidation等async；Physics Jolt线程池 | Hub submit 本身未见全局并发gate；Physics有自己的线程池 | Hub任务/工程信息；Physics专属内存 | 原各自ticket/session | Hub窗口结果/启动协议；PhysicsSession宿主帧安全点 | 不把Hub变成AssetManager，不把Jolt jobs纳入资产worker或重复限额 |

### 4.1 需要保持的预算与状态语义

- Preview 六类预算不同；当前选择仍为完整请求支持或稳定明确拒绝，不新增分帧预览几何上传。
  同代际 Failed 不因 query 重排队；容量等待、正常 GPU 延期、用户取消与确定性失败分开。
  128份失败/暂停记录、30s驱逐抑制、750ms消费者宽限、2000ms一次性短保留、1536租约、128到期处理/帧继续有效。
- GpuUploadQueue 默认32MiB/帧，可选16/32/64MiB，256 copies、4ms软准入；buffer切片≤1MiB，image沿原region/barrier边界。
  copy次数/时间不覆盖一次任意driver调用硬超时；不得把16ms准备预算、4ms拷贝预算说成全帧4ms。
- Mesh/Texture例行检查各有64项上限（若干阶段分别计），不代表整帧总共64项；Texture ready最多16。
  纹理4096是Warm元数据软限、300帧冷却，活动/在途受保护；不能当成解码并发硬限。
- 阴影仍4 Spot+1 Point、10面；当前/候选map64MiB，含退休128MiB/32图，按实际image requirements准入。
  Scene/Game共享当前Scene灯光资源；超限只无阴影，不关闭照明。Profiler仅记录真实收集/绘制/复用，不改仲裁。

### 4.2 启动索引的复用与测量边界

当前持久权威仍为 `Library/ArtifactRegistry.registry`：v2的可选 `startup_index` schema 1包含Project UUID、根路径/平台标记、完整标记，
源身份表、Artifact身份表及各自文件/sidecar指纹；原依赖行继续独立保存。三种索引不能相互冒充。
`initialize_asset_registry`先load并验证索引，合法时不先遍历Artifact、不预读全部材质、不无变化重写。
缺失、损坏、旧格式、不完整或根身份不符才同步恢复，沿原启动进度报告；显式Rebuild则请求完整维护任务。

首交互后才复制基线/启动核对；逐文件stat加轮转身份审计，不依赖目录mtime推断全树未变。
正常资源请求仍验证实际文件、UUID/格式与payload；索引核对中不存在“缓存命中=文件一定有效”的捷径。
11-14接续已让worker带自有known sources保留近期已验证的Material身份，并拒绝用旧磁盘记录复活明确删除项；不再将其列为未修复问题。
核对结果、save和旧容器退休均受原Project token/generation约束；主线程内存发布与磁盘原子保存分别计时。
Hub仍只负责工程验证/启动协议，Player只用发布只读索引，不启用Editor修复或meta写入。

新增启动timeline须分 `process/host bootstrap → RegistryLoad → Recovery(若触发) → RendererInit → first interactive`，
首帧后的snapshot copy、file verify、dependency repair、publish notifications、save各自另列。
现有 `REGISTRY_INTERACTIVE`起点是AssetManager begin_init，不是进程创建；不能用它代替完整启动时间。
累计logical file opens、stat/目录项、meta/Artifact identity解析、dependency payload解码和save次数分别记录，
未实际测量的物理磁盘I/O或OS冷缓存为Unknown；不把worker总wall（含yield）标成主线程负载。

## 5. Profiler 指标与采样契约（拟实施）

### 5.1 帧时间与层级

| 指标 | 定义/使用规则 |
| --- | --- |
| HostInterval | 连续宿主 begin-to-begin 墙钟间隔；包含上帧tail/report/主动限帧，首帧无前值为N/A；FPS用样本数/总interval，不平均瞬时FPS |
| HostSpan | 本轮输入begin到输入end/宿主tail的实际scope；与Interval分开，离开scope的间隙另列，不平移上一帧诊断成本 |
| MainThreadWorkWall | 主线程已计CPU工作墙钟（含调度抢占），不含已明确列出的等待/sleep；不是OS线程CPU占用；如以后加线程cycle计数另命名 |
| Wait | FrameFenceWait、ImageFenceWait、Acquire、QueueSubmitCall、PresentCall、IntentionalThrottle/MinimizedSleep、Resize/ShutdownWait各独立 |
| Present/VSync | Present调用时长、actual present mode分别记录；CPU不可观测的display/vblank等待为N/A，不把PresentCall直接命名VSync耗时 |
| CPU inclusive/exclusive | 存储同一scope树的inclusive和exclusive；flat总计仅用exclusive；父inclusive可展开子项，不相加重复。跨线程时间线不加入主线程总和 |
| GPU Frame/Pass | 对应命令提交的设备时间间隔，不是整卡利用率/Present延迟。graphics与upload queue分别显示，重叠不求和当总帧时间 |
| residual | 同帧HostSpan减可分区exclusive与已知等待；保留未归属/丢事件标记，不用负数clamp掩盖层级错误；各列P95不能相加 |

最初先复用Stage/Counter，不改历史字段含义；新增schema版本并保留旧日志reader。
禁用时热scope不取时钟、不分配、不格式化；动态启停在host frame边界应用，不在scope中途换state。

### 5.2 GPU 身份、可用性与资源安全

拟增加记录键：`capture_session + host_frame_id + render_submission_id + queue_id + frame_slot + swapchain_generation`。
视图增加 `view_kind(Scene/Game/Player/Shared/Preview) + view_revision + extent`；共享阴影为Shared，不在两view各加一次。
携带Project诊断session、Scene scope/lifetime（Preview使用Project/service session）、配置/内容revision。
标识是值，不持有Scene或资源强引用，不只凭指针匹配。

1. Record生成候选tag；**成功QueueSubmit后**才标submitted并分配serial；无提交、异常、resize/隐藏帧保留原因。
2. 沿现有Fence槽回收query，availability未就绪不等待；不可将回收帧号当成执行帧号。
3. CPU join表有界，迟到GPU样本能关联原提交；原帧已驱逐时记late/orphan计数，不贴到当前帧。
4. `Valid / NotReady / Unsupported / NotRecorded / NotSubmitted / Dropped / DeviceError`分别携带valid sample数；UI的非Valid均为N/A。
   确认执行但空Pass的接近0值可以为Valid，须有draw/dispatch数，不能将其冒充大模型执行成本。
5. 计时仍支持timestampValidBits、wrap、period，GPU同queue差值；无校准能力不假定CPU/GPU绝对时间轴对齐。
6. 第一批GPU细分Directional/Spot/Point与Scene/Game显示Pass；Point另列实际更新面数、收集面数、深度复用。
   不逐物体建query。upload队列若暂未实现timestamp则执行GPU显示N/A，Ticket wall latency不得替代。
7. 不新加WAIT_BIT、同步读回、DeviceWaitIdle或等待Profiler结果。查询池只在初始化/容量配置安全重建；旧池按原Fence退休。

### 5.3 任务、内存与统计

任务观测id为单调TaskId+attempt generation，关联原request identity/父task，不以UUID摘要id代替一次尝试。
记录 `enqueue / admitted / run_begin / cpu_ready / commit_begin/end / submit / completion / retired / cancel_requested / terminal`。
拆分排队等待、执行wall、结果等待、主线程commit、GPU completion latency；每段可多slice且保留总work与跨度。
running slot直到真实worker退出才归还；CancelRequested不是Cancelled，更不是Completed。
无法中断的Assimp/磁盘事务明确显示“取消待安全阶段”，不假进度；后台任务消失不作为Profiler成功证据。

内存采用原owner计费，按准备reservation、实际准备payload、完成队列、upload CPU payload、staging、GPU驻留、退休分别列。
reservation是容量承诺，不与actual相加冒充物理内存；同一lease跨cache/结果/Renderer别名只算一次。
阶段分布如共享不可拆须显示overlap/共享标签，不能把`retained_cpu + waiting + completion + GPU work`再求和。
GPU Mesh准入估算、recorded ranges、页池capacity、Texture payload、VkMemoryRequirements及OS/driver遥测分列。
未知库内峰值显示Unknown/N/A；应用payload有界不等于进程RSS硬限。

采集接口分为：

- `lightweight_metrics()`：原owner变更入口维护的状态/字节、真实active队列size、已完成serial；每帧O(1)或固定槽工作。
- `detail_snapshot()`：按用户选择/捕获请求，带Scope/Generation、sample time和扫描成本；大表分页，有扫描预算。
- `debug_validate()`：测试/显式诊断全量重算并对比；不默认在生产帧/Profiler开窗时运行。

消费者“有效”按deadline而不是上次touch布尔值；预算到期积压另列，不能为了精确显示每帧全扫所有租约。
重复准备/校验、失败恢复原因沿原Key/attempt计数，合法重试也可能增加；不保留无限逐资源历史。

## 6. 最新空 Scene 证据与下一次测量

本次重新检查了本地 `build` 下summary/measurement与相关最终记录。
最新找到的性能原始记录是11-13 `local-shadow-release-measurement{-repeat}.log`，仅离屏24Cube阴影样本：
空夹具无局部阴影收集/旧资源需求；不能据此回答完整Editor的Project/Inspector UI残余。

找到的最新**完整Editor六组可比记录**仍是11-02
`build/sentwin/resource-acceptance-preview-final-20261102/summary-Release-final4.json`及其指向日志。
重新读取该JSON确认A/D_A Host p50为8.7303/9.6315ms，EditorUi为7.4805/8.3410ms，GPU为.516928/.590880ms。
这些仅是**历史证据定位**：其后已有PBR/阴影/Inspector等修改，不能作为11-16当前构建的实测结论。
未找到更新的完整Editor同条件A/B；本轮没有重跑。因此原空Scene问题当前状态为**未关闭、当前差异待重新测量**，不是“仍准确慢0.90ms”。

后续自动测量使用安全隔离工程、保留UUID与Artifact，不改用户Scene/清Library/全量Reimport：

1. 记录binary hash/dirty状态、配置、GPU/driver、DPI/布局/extent、相机、actual present mode、焦点/最小化、后台编译/核对状态。
2. A空目录无Inspector资产；B模型目录；C Inspector大模型；多种模型实际可绘制后删掉并清理，再重复A/B/C。
3. 清理资格按真实Model/Chunk demand、Pending读/上传、取消worker、Ticket/退休serial收敛判定，不用固定120帧证明稳态。
   Project可见预览单独计，不因空Scene取消其合法消费者；预算失败也明确标为失败而非Ready预热完成。
4. 连续稳定预热至少3s、采样至少10s；后台/resize/focus改变则标记/重采，保留discard计数与原因。
   至少3次独立进程、交替顺序重复；当前进程热度/OS缓存未清必须记录，不能称OS冷启动。
5. 若新结果差异仍主要位于EditorUi，再看同帧细分：Project目录构建/可见单元格/PreviewQuery、
   Inspector校验/组件drawer/预览、HierarchyPrepare/Draw、Console筛选、TaskHistory/状态栏、ImGui layout/render与UI未归属。
   先增加低频scope/工作计数，不每个控件/顶点打点；没有新数据不先重写某面板，更不顺带改LOD。

## 7. 模块职责与依赖方向

| 层 | 职责 | 禁止持有/操作 |
| --- | --- | --- |
| core diagnostics（扩展原FrameDiagnostics，必要时拆小文件） | 固定schema、时钟、frame/task id、ring与不可变snapshot；取消/丢样本计数 | Editor/Scene/Vulkan/资产所有权、第二套任务队列 |
| 原Job/Service adapter | 在已有状态转移发事件；拥有自身request、取消和内存lease；准入失败保留原队列/状态 | 直接更新Profiler UI、借用新Scene指针 |
| 轻量资源准入（拟按需新增值类型policy/permit） | 同宿主可注入的并发/预留额度，允许/拒绝/原因；无任务payload列表 | 资源加载/重试/缓存权威、全局静态service locator |
| Renderer/GPU adapter | submit身份、query写/回收、已完成serial、实际分配/退休统计 | Worker任意写Descriptor、为统计等待GPU |
| Editor ProfilerPanel（新诊断面板） | 显示最新不可变snapshot、暂停捕获/选择帧/导出、主题与本地化 | 每帧遍历AssetManager/Scene全表；驱动资源调度 |
| Background Tasks/status/Console | 复用同一轻量snapshot和原任务取消入口；用户错误/状态变化摘要 | 解析Trace反推任务状态、每帧报同一失败 |
| Player adapter | 复用core/Renderer采样，可显式命令开关与只写允许日志目录 | Editor面板/导入/修复/meta写入 |

依赖方向：原资源owner → 值型diagnostics；UI → diagnostics snapshot。
生命周期和调度决定仍从宿主/原服务向下，Profiler仅观察；独立禁用不会改变任务优先级、结果或资源释放。

## 8. 有界调度增量方案（新增部分为候选默认，非当前事实）

### 8.1 先观测、再接准入；不一次替换 async

先给现有jobs加事件/账目，不换executor。优先补Texture与Scene验证这两处“不断发起新async”缺口，
Preview/Model已有队列与预算保留，通过可选permit接入，不复制任务到第二条全局重试队列。
以后若需要复用少量workers也按这一窄协议逐类迁移，不把Jolt、Hub或外部编译器塞进资产池。

建议第一组可测默认如下；上线前用相关夹具校验吞吐/延迟，且配置输出到capture。所有数值是设计目标，不是本轮性能实测。

| 准入/队列 | 候选默认与规则 | 与既有机制关系 |
| --- | --- | --- |
| 资源CPU并发 | 进程资源permit≤4（逻辑CPU≤2时为1），重CPU≤2；最多1个低优先维护占用，交互需求保留机会 | 不是再启动4条任务；原model≤2、preview默认1仍取更小值；低优先需分片让出，不能假装可抢占第三方解析 |
| 外部进程 | 同一Editor显式编译/发布启动的重外部工作≤1；等待状态与本进程worker分别计数 | CMake构建自身不由运行时permit控制；不把外部compiler占用当成本进程CPU线程执行时间 |
| Texture读/解码 | ≤4运行任务；待启动描述符≤256/2MiB；总已预留工作+保留输出≤256MiB，单请求≤64MiB（候选） | 加到原ResidencyManager的工作索引，不新TextureManager；按Artifact尺寸/格式/mip预估展开，完成核算；超硬限结构化失败，不能反复request重新解码 |
| Scene验证 | 同一宿主≤1运行+1最新待处理请求，待描述符≤64KiB | 合并过时选择；running取消后到安全边界退出，旧线程退出前不再启动另一份；保留原token/generation提交 |
| Registry/目录/脚本监测 | 每类当前gate不变；维护permit合计≤1，周期/dirty事件合并；ready保留≤1份/owner | Registry已有32项yield不移除；旧future、取消drain也占实际running/内存，不能在close后虚报空闲 |
| Model deferred descriptors | 候选≤256/2MiB，按真实路径/材质快照capacity计费；相同identity合并、对象删除及时移除 | 不能只按vector对象大小算2MiB；共享不可变解析表可复用原owner，不改UUID/主加载完整性 |
| Model/Import字节总量 | 当前没有可证明的总工作集硬限。先接prepared/ready账目和索引展开预估，**可靠估计建立前只执行原2槽与新描述符准入** | 不凭Artifact文件大小或CPU Cache 512MiB驻留预算冒称内存峰值已封顶；后续硬限数值必须由真实样本/支持规模单独确认，是本方案的明确实施gate |
| Preview | 维持原64MiB准备/32MiB输出/256与2MiB描述符、8MiB上传及原GPU预算 | 不扩大例外、不重做失败/取消/消费者系统；Inspector优先与每8次低优先公平轮次保持 |
| 显式Import/Environment/Build | 原每owner单任务；重CPU/外部进程各用相应permit；没有自动复制重试 | 环境尺寸上限已能推导panorama≤96MiB（packed vec3时）及输出上界，加入reservation前按sizeof/实际容器重核；第三方import峰值仍Unknown |

Texture候选64/256MiB需在实施前核对当前正式支持的贴图尺寸与既有内容；不能静默把合法旧资源降为Missing。
若兼容样本不满足，显式配置更高但有限的上限并记录，或保留该类为“仅并发受控、字节未硬限”的阶段状态；
不能用无限超预算特例宣布完成“总内存有界”。同样，不把Model/Import的缺失硬限隐藏在一个看似完整的全局预算数字中。

permit的队列位置仍由原service管理：queue-full是CapacityWaiting，不是Failed→Queued；申请失败不启动昂贵准备。
先取得运行/内存额度再开始工作；退出后释放运行permit，结果存活期间保留output lease，别名最后释放才归还。
提交前再验身份，不让排队等待的旧Scene获得新授权；worker不得持permit同步等待另一个需要同permit的子任务，避免死锁。

公平策略：交互Inspector/显式用户操作优先，Project可见其次，预取/周期维护最低；沿原Preview内部公平，不重排其Key队列。
跨owner候选使用有界轮转与等待年龄，建议每8次交互admission给一个仍有效的后台候选机会；无容量可满足时跳过而非堵住全部队列。
周期核对分片归还permit、从cursor续行；老任务的取消/drain不抢占新的提交权限但仍占真实资源账目。
不能承诺不可取消的单次Assimp调用中途被抢占；长任务结束/到安全点后的公平机会需自动测试。

### 8.2 主线程提交与GPU安全点预算

第一批**不更改**既有Model16ms/128ops/16MiB、Chunk恢复2ms/256/32MiB、GPU copy4ms/256及Registry分片默认值。
先在同一host frame导出各预算消耗、admission stop原因和overshoot，不能把它们互不知情地相加后称为2ms全局预算。

对新增轻量完成泵候选采用共享 **2ms/32个commit steps/帧**；到期保存cursor，必须保留真实结果内存与生命周期身份。
既有Preview默认8 completions/次额外受此调度时间目标约束，但不能改其GPU完整发布规则。
Model/GPU准备作为明确独立legacy loading lane显示，直到后续专项证明新的总预算不造成10-20历史实验中出现的吞吐退化，才考虑合并。

不可分操作（实例构造、文件验证、PSO创建、驱动分配）允许当前一次完成但记录overrun及最大单次；
不能用“2ms”承诺硬实时，也不能无界允许新超大请求。可分的CPU预处理先后台并生成不可变计划，Scene指针与GPU调用仍留安全点。
Environment publish下一批先拆“源重验/文件写验/registry准备/原子commit”，再将纯磁盘阶段按原事务协议后台化；
主线程仅校验/提交权限，不允许worker直接并发改live registry或取消后在新Project发布。

队列满时必须对外暴露Backpressure与恢复条件，保留原owner的有界意图；明确硬失败、显式重试、内容变化重试。
不得开启每帧自动retry，不能用降低校验质量、部分模型Ready、同步GPU读回或强制清缓存获取预算。

## 9. 诊断数据自身开销预算（待验证目标）

| 项目 | 目标上限/行为 |
| --- | --- |
| 默认关闭 | 不新增热路径时钟/字符串/分配；不创建后台捕获线程或每帧query。对已有总是运行的统计成本另行测量 |
| 常规启用 | 主线程采样/聚合目标p95≤0.10ms/帧；可见Profiler绘制另列目标p95≤0.20ms；超预算降刷新率，不丢宿主原始时间 |
| 详细捕获 | 显式开始/结束、默认10s、最长60s；昂贵细节opt-in，标记其开销，不以开启前后不同配置做收益对照 |
| 帧缓存 | 1024个全局frame记录、16context摘要引用同一存储；CPU/GPU join与迟到表合计≤2048记录，不无限增加每Scene窗口 |
| 任务事件 | 全部worker共享固定容量≤32768 events、最多32注册producer；满时丢诊断事件并计数，不阻塞任务/主线程；累计丢失使对应区间“不完整” |
| 整体内存 | 常规诊断预分配硬限32MiB（含frame/counter/event/join/string字典）；按sizeof做编译期/启动验证。旧16窗口若并存也计入，不声称凭行数满足 |
| 字符串/身份 | 有界intern表、长原因截断并记truncated，路径/UUID不逐帧复制；不能截断后作为真实资源identity或权限判断 |
| 读取/绘制 | 状态栏10Hz、Profiler表/分位数5Hz、背景任务在变化或≤10Hz发布；曲线使用已有ring，无每帧sort/全资源snapshot |
| 导出 | 用户指定日志目录；有界export buffer≤4MiB、单capture≤64MiB，满则停止/记drop；格式化写出放独立有界consumer，不阻塞渲染 |

热路径只写固定事件和增量gauge；没有可用producer槽时记录全局drop，不临时无限建TLS ring。
导出worker只消费自有不可变数值，不能为了补名称回查Scene/Registry；关闭时停止新事件并在原宿主安全顺序结束writer。
输出线程/缓冲同样计入采样开销与内存；不能将成本搬走后不计，也不改变普通Console日志的原安全顺序。
硬数量/容量限制用测试断言；微秒目标必须Release同设备A/B实测，当前未验证，达不到时明确报告。

## 10. 分批文件范围与验收条件

| 批次 | 实际拟触及文件（原文件优先，新增是计划） | 完成条件 |
| --- | --- | --- |
| P0 指标/宿主 | `src/core/FrameDiagnostics.h`、`GpuPassDiagnostics.h`（必要时拆 `ProfilerSnapshot.h`）；`src/VulkanApp.cpp`、`src/player/PlayerSceneWindow.cpp`；`tests/core/FrameDiagnosticsTests.cpp` | HostInterval/Span/等待/睡眠分开；嵌套exclusive/inclusive可对账；禁用无分配；空/缺失为N/A；callback/异常/最小化/关闭报告不串帧 |
| P1 GPU关联 | `src/VulkanRenderer.{h,cpp}`、`src/rhi/vulkan/GpuUploadQueue.{h,cpp}`及现有GPU诊断测试 | record/submit分离；Fence后延迟回收原帧/view/scene；resize/无提交/掉样本测试；能力不支持N/A；真实Validation无新增等待；Spot/Point/显示Pass计时可用 |
| P2 轻量统计/UI切分 | `src/assets/CpuAssetCache.{h,cpp}`、`src/editor/preview/AssetPreviewService.{h,cpp}`、`src/rhi/vulkan/GpuUploadQueue.{h,cpp}`；`EditorLayer.cpp`、`EditorTaskViewModel.*`、`EditorBackgroundTasksPanel.*`；Project/Inspector/Hierarchy/Console入口 | CPU cache字节/条目增量维护及有界回收；引用明细按需。Preview摘要不扫512cache；续期/取消/失败语义不变。上传unique owner计数正确。上千历史资源下每帧统计访问为零或固定上限 |
| P3 面板/捕获 | 计划 `src/editor/ProfilerPanel.{h,cpp}`、core有界capture/export小模块，原Theme/I18n/菜单/Layout接入；CMake与面板测试 | 只读snapshot，关闭面板不触发明细扫描；暂停/选帧/过滤/导出；history终态不再靠“消失=成功”；32MiB/事件/导出上限与drop可验证 |
| P4 任务观测 | `AssetLoadJob.*`、`RegistryVerificationJob.h`、`AssetManager.cpp`、`ModelImportJob.*`、`EnvironmentImportJob.*`、`EnvironmentImportCoordinator.*`、Preview、Texture、Script/Build与Scene请求原入口 | queue/run/ready/commit/submit/finish各段有身份；取消后不提前归还reservation，旧结果不发布；不修改executor/资产权威；原关闭顺序保持 |
| P5 缺口准入 | `TextureResidencyManager.*`、`EditorLayer` Scene验证入口、`ProjectDirectoryCache.*`；按需新增 `src/core/ResourceWorkAdmission.h` 值型policy/permit及对应tests | Texture工作/排队/结果额度可验证，Scene连续切换不产生无界detached任务；旧task/取消drain计费；fairness/queue-full/retry稳定；任何配置支持范围变化明确记录 |
| P6 提交专项/真实对照 | 原Environment publish、Model提交泵、测量脚本/fixture（复用 `ResourceMaintenanceAcceptance` 与现有分析工具）、文档入口 | 先实测再分可后台CPU与必须主线程部分；不能回归完整资源发布/UUID/预算/取消。输出当前Release A/B和开关开销，不承诺任意FPS |

不要求一个批次同时完成所有类别；P4可按Preview→Model→Texture→Registry/环境→辅助任务逐个接入。
P5的Model/Import总内存硬限是另一个需要可靠估算/支持规模确认的后续gate，不在“Texture有界”后宣称全部异步工作已硬封顶。
Hub仅观测启动边界、Physics仅接时间/计数，不在此计划借机合并线程池或初始化权威。

回归至少包括：

- 指标：零样本、隐藏/不支持、nesting溢出、异常/early return、frame id wrap保护、GPU位宽wrap、跨槽乱序/迟到/掉样本、Scene切换。
- 资源：相同lease多owner不双计，重复取消/失败回滚/clear不下溢，外部alias仍存活不虚报释放；显式全量重算对照增量。
- 公平：多个大小不同请求、队头放不下、持续Inspector需求下后台可推进、取消积压、budget配置变化；原稳定Failed与主动重试新代际不回退。
- 生命周期：共享实例/消费者、快速滚动、无需求准备退出、GPU submit后取消、Reimport、Project/Scene切换、上传中Shutdown/drain；Player不链接Editor preview/import。
- 不变量：Model完整Chunk/材质语义、Shadow预算/复用/退休、Registry有效索引无扫描快启与无变化不重写；外部新增/移动/删除/同stamp损坏审计仍发现。
- 性能：大量历史项无需求下轻量统计/维护检查计数有上限；CPU/GPU时间分别报告；诊断关/普通/详细模式三组Release开销与内存峰值；真实Vulkan不支持设备/未执行项单列。

后续实现阶段构建相关CTest、Editor/Player Debug及必要Managed回归；Release测量与Debug正确性分开。
本轮只有审计文档，不为设计改动执行全量编译或要求用户手测；没有新的自动/手动验收通过声明。

## 11. 交付状态与剩余风险

已完成：基于当前源码确认帧顺序、计时口径、任务Owner/线程/提交点与现有限制，列出可复用机制、实缺口和分批gate。
未完成：Profiler实现、跨类别准入、CPU cache轻量化、最新Editor空Scene重测，均不是本轮已交付代码。

特别保留：Model/Import总工作集未知、单次实例构造/驱动调用不可抢占、Environment主线程磁盘发布、
旧Scene验证/辅助future的运行积压、按面阴影收集成本、同步Trace输出开销及当前空Scene残余。
后续必须以实测/计数证据逐项收敛，不能把资源缓存仍保留解释成泄漏，也不能以Profiler出现曲线宣称FPS已解决。

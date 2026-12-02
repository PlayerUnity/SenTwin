# SenTwin 资源后台工作有界准入

2026-11-18后续批次：[资源主线程提交预算](resource-commit-budget.md)在保留本 gate/原 Owner 的基础上收敛完成队列消费和反压。
本文“未修改主线程提交”是本批2026-11-17历史范围，不表示后续仍未实施；新预算/测试与未迁移项以接续记录为准。

2026-11-17。接续 [Profiler 基线](profiler-resource-scheduling-plan.md)；用户已明确要求继续调度实施，
不将此前 Profiler 人工 A 改记为通过。本阶段无需人工验收，不暂存、不提交、不操作用户 Scene/源资产。

## 选择与实际范围

选择**在现有服务前增加共享有界准入**，不建立 Executor、不把所有 `std::async` 换成线程池。
`ResourceWorkAdmission` 只持值型身份、弱记录、额度和唤醒条件；不持 callable、Scene、AssetManager、GPU 对象或任务结果。
原服务持有 request lease，原任务执行栈持 move-only permit。只在阶段移交或最后 owner 释放时归还暂存估算。

实施顺序：先迁移 Texture，准入/纹理 CTest 和 Editor Debug 通过后，再接 Model 读取及 Preview 原 Worker。
没有变更导入算法、LOD、Chunk Demand、Mesh 缓存、材质、阴影、GPU 上传或主线程提交预算。

确认的源码缺口：Texture 原为每 Key 一份 `std::async`，没有跨 Key 并发限制；每轮最多 poll 64 不是启动限额。
Model 原两槽和 Preview 原一个 Worker/准备及输出预算确实存在，不能重新把它们描述为完全无界。
这里解决 Texture 启动失控与这三个选定工作类别之间的执行争抢，不宣称所有进程/第三方库的 CPU 或 RAM 已封顶。

## 额度与统计契约

`H=hardware_concurrency`。共享总执行槽 `T=min(4,max(1,H-2))`；未知/双核设备退为 1。
CPU 与 I/O 槽分别 `min(2,T)`；类别并发再受总槽和 CPU/I/O 槽限制。
当前选定任务包含读文件和解码/几何准备，保守地同时占 CPU、I/O 槽，不在不可中断 I/O 中途释放再虚报空闲。
因此当前混合任务实际最多同时运行 2 份（低核设备 1 份），不是“4 个 CPU 任务 + 2 个 I/O 任务”。
策略也支持纯 CPU/纯 I/O 的独立计费，测试覆盖；外部编译进程、环境卷积和 Jolt 不借用这些额度。

| 类别 | 执行并发上限 | 未释放 token 上限 | 描述符估算总上限 | 工作集估算预留上限 | 大小未知时的预留 |
| --- | --- | --- | --- | --- | --- |
| Model Read | min(2,T)；正式 Renderer 仍保留加载+发布合计两槽 | 16 | 32 MiB | 1 GiB | 256 MiB/份 |
| Texture Decode | min(2,T) | 256 | 8 MiB | 2 GiB | 64 MiB/份 |
| Preview Prepare | 1（可注入配置受 CPU/总槽约束） | 16 | 2 MiB | 128 MiB | 64 MiB/份 |
| 三类共享 | T，另受 CPU/I/O 额度 | 类别上限之和 | 48 MiB | 4 GiB | 未知描述符按 64 KiB/份 |

这些是 **token/估算准入上限，不是整机内存、实测峰值或每个资源的最终驻留上限**。
类别上限也约束总量，所以默认描述符/工作预留的实际可能总和还受类别总和限制。
配置不可为零并发/零容量；超单请求硬限直接返回错误，不能永久排队。

- 描述符按原服务实际持有的字符串 capacity、路径字符宽度、容器节点/绑定等估算，不只算 `sizeof(vector)`。
  Texture 额外计入 Key/路径的多份异步/索引副本；未知不收费为零。估算不等于 allocator 精确分配值。
- Texture 用 `2×Artifact 文件字节+1 MiB` 估算当前二进制 section copy/结果；取不到大小则使用未知档。
  这不是旧 JSON 解码树/文件缓存/allocator 峰值的可证明上界，也没有声称保留整个引擎 RAM 硬限。
  默认估算超过 2 GiB 的单请求稳定失败，错误为 `WorkEstimateTooLarge`；不是 Missing，也不每帧重新解码。
  本阶段没有大型旧贴图兼容实测，后续扩大支持范围需明确有限配置，不能无限放行。
- Model 展开、CPU cache 别名和第三方库峰值仍未知，保守收取 256 MiB token；不能把容器文件大小说成峰值硬限。
  **Renderer 上游 Scene 意图/`deferred_request` 列表仍属原 Owner，尚未改成 256/2 MiB 的完整有界意图调度。**
  准入只约束进入 AssetLoadJob 的描述符/执行与结果阶段；不把这项缺口隐藏成“全部 Model 排队内存已封顶”。
- Preview 继续执行原 256 请求/2 MiB 队列、64 MiB 准备、32 MiB 输出、8 MiB/帧上传及 GPU/退休预算。
  共享 token 是执行协调，不额外增加一份物理 payload，不应将两个 Owner 的同阶段预留相加当作实际 RAM。

`Queued`、`Granted`、`Running` 分开：Granted 已占槽但尚未领取执行；Running 是已经领取的执行许可。
Texture 在主线程领取后交给原 async 的短暂启动交接也占 Running；真实任务执行时间仍从 Worker 内 TaskExecution 开始，不把交接当 CPU 工作时间。
`outstanding` 含排队、获准、运行及尚未移交的结果。工作预留在 Granted 时收取，执行结束只归还执行槽，结果仍收费。
Profiler 新增进程级及分类准入行，名称明确为 estimates；描述符与估算预留使用独立指标，不冒充 Queued payload 或 Residency。
Model 上游队列上限仍 N/A；Preview 原队列显示原配置，不用 token 上限 16 替换原队列 256。
快照只在原 Profiler 按需/低频宿主发布点读取小型计数，不扫描历史资源，也不产生逐帧 Console 告警。

## 排队、优先级、取消与提交

1. Foreground/Inspector 优先，其次 ProjectVisible，最后 RecentlyVisible/WarmCache；同级按稳定序号。
   被其他 admission 绕过 8 次后，优先推进最老候选。暂时放不下的大请求保留相关额度余量，待已有 Owner drain，
   防止小请求持续补位令其永久不满足；仍可推进不争抢其余量的类别。一般情况跳过类别/字节不满足的队头。
   老化保留可能短暂降低吞吐，不是抢占式调度。
   不抢占已开始的长解码，不承诺任意 I/O 的毫秒级抢占。
2. Texture 在原 Entry/`loading_` 中 Queued，不创建等待线程。update 的原 64 检查轮转取得 permit 后才启动 async。
   同 Key 合并；同 Key Failed 查询保持稳定；invalidate/Reimport 后新 generation 可重试。
   QueueCapacity 不建重任务，不把合法纹理变 Missing；TextureSystem 原 Loading 需求可再次尝试轻量准入。
3. Model 保留 Renderer 原两槽。进入原 Job 后 native worker 可等待 token，但正式调用者最多两份，gate 额外限制未释放 token。
   `start_model_when_admitted` 的 QueueCapacity 不移动原 deferred descriptor、不创建 Failed Task 或第二条重试队列。
   硬拒绝与容量等待分别报告；`start_model` 兼容原按值调用接口。
4. Preview 保留原队列及 Worker；等待全局容量时仍为 Queued，不调用 provider，不重做几何校验。
   消费者优先级提升同步到 token；已经 Granted 的任务优先领取，防止新 Inspector 阻住已持唯一类别槽的后台任务。
   Worker 数也按实际类别/CPU/总槽收紧。原失败抑制、宽限期、最后消费者取消、完整上传发布和 GPU 退休不变。
5. Queued/Granted 取消立即撤队/归还槽；Running 只设置协作取消，执行真正退出才释放槽。
   Texture 的 `unused` 和 Preview 的原最后消费者逻辑决定取消，单个可见单元格消失不能直接取消共享工作。
6. 原 Project/Scene/runtime/artifact identity、operation、generation 仍是发布权限权威；permit 不赋予 Scene 写入权限。
   Texture Entry/future 按世代绑定，invalidate 后旧结果只 drain；Preview 重验 session/Key/generation；Model 仍沿原 commit 验证。
7. CPU worker 只执行原只读/准备路径；Registry/Scene/ModelInstance 提交及 Vulkan API 仍在原主线程/GPU 安全点。
   用执行栈 TLS guard 拒绝资源工作中的嵌套 request/同 gate wait，不能持槽等待同 gate 子任务。同步只读依赖解析不另起子任务。
8. Texture Ready/Uploading 保留 lease 至 mark_resident、失败或原 Owner 放弃；随后由原 residency/upload/cache 机制计费。
   Model ReadyToCommit 保留至原 handoff，失败/取消结果丢弃重 payload 后才释放；Preview 将结果移交原 output lease 后释放执行预留。
   不因“CPU 已完成”就将等待提交结果从账目移除。
9. 关闭顺序沿原 Owner：停止新需求、取消 queued/running、显式 future wait/join/drain，再释放领域资源。
   Gate close 不再 dispatch 新任务，不强杀线程；只做准入不持 future。Texture `cancel_all` 是可复用 drain，期间停准入，完成后恢复原状态，
   不能误将它变成永久 Shutdown。Project 关闭由原生命周期阻断新调用。文件系统单次读/库调用仍可能使最终 drain 等待。

## std::async / 线程逐项审计

以下为当前工作区实际入口；“保留”不表示无风险或进程级已经硬封顶。

| 入口 | 本阶段处理与理由 |
| --- | --- |
| `assets/AssetLoadJob.cpp::start_model` | 接共享准入，保留原 async、Renderer 两槽、身份和提交；上游 Scene 意图列表未迁移，见上文明确缺口 |
| 同文件 `MeshChunkLoadJob::start` | 保留。能力 API 存在，未找到正式 submitter；不凭 API 存在另造生产加载系统 |
| `rhi/vulkan/TextureResidencyManager.cpp::start_admitted` | 已迁移；排队不启动线程，获准才 async，原 poll/drain/上传所有权不变 |
| `editor/preview/AssetPreviewService.cpp::worker_loop` | 复用原 Worker；准备前接共享准入，原 queue/output/consumer/generation/GPU 协议不替换 |
| `assets/AssetManager.cpp` Registry save | 保留；原 verify/save 链互斥、带原子磁盘提交与取消 guard，不与纹理解码盲共额度 |
| `assets/RegistryVerificationJob.h::start/prepare` | 两个异步阶段保留；单维护链/32 项 yield、私有索引与主线程分片发布，不能机械当作每资产一个 async |
| `assets/environment/EnvironmentImportJob.cpp` | 保留单 coordinator 预计算，尺寸/采样/work 已有硬限；重计算质量与显式导入 owner 单独约束 |
| `rhi/vulkan/VulkanEnvironmentSystem.cpp` | 保留单 system future、四依赖及每文件 8 MiB 检查；完整资源切换/退休不重写 |
| `editor/ModelImportJob.cpp` | 保留单 panel/busy gate；Assimp 内部工作集/单次不可取消解析不是已证明的内存硬限，需独立后续实测 |
| `editor/ModelDeleteJob.cpp` | 保留原单事务；删除/回滚不能因 CPU token 被强杀 |
| `editor/EditorProjectPanel.cpp` file operation / model settings | 两处保留原互斥或单 future；文件操作权限/主线程 Registry 发布不迁到 Worker |
| `editor/ProjectDirectoryCache.cpp` | 保留单 future/dirty 合并；root generation 拒旧不等于扫描已能随时中断 |
| `editor/ScriptCompileJob.cpp` | 保留 async 包外部编译进程；原单编译/进程终止协议，不把进程数当 CPU decode thread 数 |
| `editor/ScriptSourceMonitor.h` | 保留单扫描及旧任务退休；扫描工作集/旧 future 积压仍须单独审计，不声称共用本 gate |
| `editor/UIEditorPreviewFonts.h` | 保留单 atlas 工作，结果主线程发布；字体对象与纹理资源不能混在此 gate 内创建 GPU |
| `editor/EditorLayer.cpp` Input future / Scene detached validation | 未迁移。Scene 旧验证仍可并行，Input 队列也未加入此 gate；既有 generation 拒旧保持，不宣称取消 CPU 已完成。需独立有界意图/coalescing，而非把 EditorLayer 变任务服务 |
| `core/FrameDiagnosticsExport.h` | 保留单 writer/冻结有界快照；不让导出占资源池并反过来堵 UI/任务进度 |
| `build/PlayerBuildService.cpp` / `PlayerBuildPreflight.cpp` detached worker | 保留原构建/预检 coordinator 与独立打包/进程生命周期；本轮没有增加 detached thread |
| `hub/HubTaskQueue.cpp` | 保留。Hub 独立进程任务 owner，不属于 Editor 纹理/模型/预览执行范围；没有声称其总并发已受此 gate 限制 |
| `hub/OpenExistingProjectJob.cpp` / `ProjectCreationJob.cpp` / `ProjectValidationJob.cpp` | 保留各原打开/创建/验证协调；Hub 阶段不强行引入 Editor Scene/AssetManager 依赖 |
| `hub/HubApplication.cpp` 两处 startup status read | 保留原 startup_read future；不是资源解码任务，不扩大新系统范围 |
| Shader / PSO | Shader 编译由 CMake/glslang 构建进程约束；运行时 PSO/Vulkan 操作在原安全线程，不搬后台共享池 |
| Physics / Jolt | 保留原专用线程系统；不借此次资源调度修改物理线程权威 |

## 测试、构建与剩余范围

新增确定性测试用 permit、latch 和受控 reader；等待完成的 deadline 只用于报告失效，不用 sleep 随机制造排序。
原测试内既有 sleep 不机械重写。

- Admission：真实并发峰值、类别与 CPU/I/O 独立额度、任务数/描述符/工作预留、未知保守收费、优先级/低优先推进、
  队头跳过、结果别名、运行取消、Scope 取消、异常 RAII、close 禁止 grant、嵌套等待拒绝及快照语义。
- Texture：连续 2000 查询排队不启动/不重复、latch 控制读中取消、旧/新世代隔离、Ready 保留计费、上传移交、排队最后消费者消失、
  Project clear、reader 异常、2000 Failed 查询无重试，以及原 2048 历史轻量维护。
- Model：受控占槽时保持 Queued，容量拒绝保留描述符、排队取消唤醒、旧 ticket 不能取消新请求、Ready 及 handoff 计费。
- Preview：全局等待不执行 provider、2000 查询不重调度、Inspector 优先且后台最终推进、Project 切换撤队、Shutdown 不等待无关资源任务；
  原消费者/失败/取消/完整 GPU 发布回归继续执行。

首轮发现 `cancel_all` 被错误改为永久停止准入，导致旧复用测试进入无效状态并超时；已修复可复用 drain 契约并增加断言，
没有跳过/放宽功能断言；Texture CTest 显式 30 秒超时，防止默认 1500 秒长等。

最终版本 **22/22 相关 Debug CTest 通过，23.90 秒，0 跳过/NotRun**；覆盖上述准入/Owner、Profiler/采集、颜色空间、
预览 Registry/Provider/Bridge/ApplicationSession、模型引用/删除、Scene 恢复、Project 生命周期及上传 Shutdown。
SenTwinEditor、SenTwinPlayer Debug 构建成功；依赖 Managed Debug 增量构建成功（0 warning/0 error），没有 ABI 修改。
使用 VS bundled CMake/CTest `3.31.6-msvc6`，`--parallel 6`；先构建对应测试目标再运行，不以旧二进制冒充最终验证。

实际执行三项 Vulkan fixture，不是仅 Shader 编译：

```text
TextureMaintenanceValidation: Cache=256 Checks<=64 RapidReplace/Scene/Shutdown ValidationErrors=0 LoaderEnvironmentErrors=2
TexturePreviewValidation: submitted delete/close rejected publication; resources retained through drain; validation errors=0
ModelPreviewValidation: submitted demand expiry rejected publication; target retained through Fence;
  indexed draws=2 triangles=2 red pixels=506 green pixels=506; GPU output=Ready; Validation errors=0
```

各 Vulkan 进程均报告相同的两条 Steam Loader 缺失 Layer JSON 环境消息，与 Khronos Validation 错误分列，
未修改注册表/删除 Layer 来隐藏问题：`SteamOverlayVulkanLayer64.json`、`SteamFossilizeVulkanLayer64.json`。
完整输出在 `build/sentwin/resource-admission-final-ctest.log`；核心重复结果在 `resource-admission-final-repeat.log`。
最终源码版本 Admission、TextureResidencyManager、AssetLoadJob、AssetPreviewService **各连续 10 次通过，合计 40 次、50.57 秒**。
这是正确性/并发测试时间，不是 Editor/Player 的帧时间或性能收益。

本轮修改文件范围的 whitespace 检查通过（按现有 CRLF 语义）；全工作区另有未触及的
`src/VulkanApp.cpp:124`、`tests/hub/HubMultiEditorIsolationTests.cpp:34` 尾随空格，未顺手修改用户内容。
本轮没有 Release 性能/FPS、工业模型全工作集或所有异步服务的峰值 RAM 测量；没有宣称原空 Scene 残余、
CPU cache 统计扫描、按面阴影收集、Environment 主线程磁盘发布或旧 Scene 验证积压已经解决。
未改变 Native/Managed ABI，不给 Player 引入 Editor 预览服务。仍沿用工作区既有 `src/math -> src/input/math` 兼容 junction，未删除/绕过旧策略拒绝。

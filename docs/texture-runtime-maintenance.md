# SenTwin 纹理与运行时资源有界维护

2026-11-18后续：[主线程提交预算](resource-commit-budget.md)将原完成接收、GPU注册和Resident发布接共享实际CPU账本，
保留原轮询/退休/准入；ready FIFO、完成水位反压和等待结果字节/年龄不通过扫描历史条目推导。

2026-11-17后续：[资源后台工作准入](resource-work-admission.md)保留原 async/read/update/upload/drain Owner，
增加跨 Key 启动额度和有界排队，排队不再创建线程。下文是此前维护批次，不代表现在仍无并发准入。

后续四模型真实Editor删除/共享/切Scene、可见Preview对照及Release工作计数见[最终验收](resource-maintenance-final-acceptance.md)；下文保留纹理批次证据。

2026-10-31；接续[维护基线](model-resource-maintenance-baseline.md)和[Mesh Cache 修复](mesh-cache-maintenance.md)。
不清 Library、不删除源资产、不重建 Renderer 来切 Scene，不改材质求值、纹理颜色空间或 Chunk/LOD/Meshlet/Hi-Z 策略。

## 已确认路径与本轮处理

- `TextureResidencyManager` 原 begin_frame、update、take_ready_uploads、collect_evictions、statistics 每帧扫描历史 entries，
  UUID 查询也是线性搜索。现沿原 entries 权威增加 Loading/Ready 工作索引，使用 UUID 有序前缀查询；
  帧引用使用惰性代际，驻留 payload 字节和各状态/引用计数在原状态转移入口增量维护。轻量统计无历史访问，
  `debug_validate()` 才显式重算所有条目对照；生产帧不调用。
- 原失效会 wait async future，切 Scene 更调用全局 cancel_all；这既可能阻塞，也可能取消仍被其他视图/Preview 使用的共享资源。
  现失效把旧 future/control 移到待收尾集合，不在普通帧 join；完成结果只能被丢弃，不能回填新 admission。
  取消并不能中断正在进行的文件读取，Project close 仍须完整取消/join。
- `VulkanTextureSystem` 本来已有实际 pending 上传集合，不把它误判成全历史 cache 扫描；本轮给它、retired 和 Descriptor
  加检查上限及轮转。GPU 在途对象仍由 Pending strong ownership、原 Ticket/Fence 与退休帧保护；不新增同步读回或 DeviceWaitIdle。
- Cached descriptor 原来只更新自身 last-used，未续上 texture demand。现保存其请求 UUID 并在 visible batch touch 时续上需求。
  Loading/Missing 的不同请求不能仅因共享默认贴图而共用同一需求身份；Descriptor key 同时包含请求 UUID、实际 fallback/资源 UUID、
  admission/GPU替换 generation 和原 UV hash，去除 GPU 对象地址复用风险。Mip 替换推进该代际，旧 Image Descriptor 不会复活。
  不建立第二套纹理加载器，不更改六种语义默认纹理。
- Descriptor 回收只推进原 binding generation，不再使 Warm Texture 引用集合重新全量构造；只有实际 GPU cache 发布/退休改变其代际。
- 原运行时 Chunk 清理队列遇到 epoch/在途保护可全扫，vector erase 还搬移余项。现原队列改为 list 有界轮转，
  每轮重验 Instance/Pending/InFlight 引用，最多64项；资源/Range/字节预算保持原值，首个超大 Chunk 可推进，避免永久阻塞。
  defer 细节降至 Trace；原按需5秒诊断入口增加 InspectedChunksLastFrame，不逐帧输出 Console。

## 生命周期与需求所有权

- **Scene级**：对象/Proxy/选择/当前需求和异步提交权限。Renderer 原 Model 请求仍校验 Project、Scene lifetime、
  稳定对象身份、Runtime/Registry generation；本轮不绕过这些验证。删除撤销对应模型 owner，另一个实例仍可使用相同纹理。
  Undo 保存作者身份/数据，不产生 draw touch。显式 Mesh preload 带 extraction scope，旧 Scene 不能继承到空 Scene；
  新 Scene 首次 update 前注册的正确 scoped preload 保留。没有扩大为 Chunk 调度算法变更。
- **Project级**：共享 CPU/GPU 纹理和有界 Warm cache。Scene 切换不全局取消 Project 共享上传。
  帧需求取 Scene/Game/UI/材质预览的实际使用并集；某个消费者停止 touch 不会清掉另一个消费者的需求。
  无消费者的 Artifact 工作在超过2个未使用帧后，经有界检查请求取消；Ready CPU 结果同样不再无需求上传。
  已经进入 GPU 队列的共享上传允许真实完成后成为 Warm cache，但不创建/重新注册任何 Scene 对象。
  相同 Key 的重新请求有新的 admission token，旧 GPU 成功/失败不能覆盖或压住新请求。
- **GPU级**：原帧槽、Fence/Timeline、上传 Ticket、Descriptor 与延迟退休。旧 pending 即使失效也保留 Image 直至完成，
  retired 仍等原 kMaxFramesInFlight。Project close 保持禁入、取消、drain、GPU收尾、释放顺序。
  只有 Shutdown 的原等待屏障，未增加每帧全局等待。

Project Texture/Model Preview 的 worker、opaque handle 和项目会话仍归原 Preview Service/Bridge；Scene 切换不关闭它。
正式材质预览借用共享 TextureSystem 时，其实际请求/touch 独立于 Scene 对象；原 Preview Failed 锁存、取消、项目 token 和预算规则不改。

## 工作上限、计数与 Warm 策略

- begin_frame/statistics：**0 历史条目访问**；find/touch：单个 UUID 的 O(log N)查询，不再线性扫描。
  TextureLookupVisit现在每次索引查询计1，不代表std::map内部树节点比较数；历史循环访问计数仍记录实际循环项。
- update：每轮最多64个 Loading slot + 64个取消待收尾 slot，游标/轮转公平推进。
- take_ready_uploads：每轮最多16项；collect_evictions：最多64项检查、16个 GPU 回收请求，无全量排序。
  预算内且条目未超上限时检查量0。仍优先沿原逐级 Mip 缩减；超元数据上限时允许整纹理退休。
- Vulkan pending/retired/Descriptor：各最多64项检查；retired/Descriptor 各最多释放16项，保留退休字节预算。
  这些是各阶段上限，不宣称整个帧总计只有64项或固定毫秒成本。
- 默认条目软上限 **4096**，与当前 Descriptor pool 的4096 set规模对齐，防止大量小纹理只靠1GB payload预算无限保留元数据；
  不是承诺4096个可同时渲染的材质，也不提高 Descriptor pool容量。`TextureResidencyManager` 构造参数可降低夹具上限。
  只处理未引用且经过原300帧冷却的条目，内置默认纹理受保护。当前活动、Pending和退休过程可暂时超软上限，
  随预算逐帧收敛；不强杀活动资源、不每次切Scene清缓存、不让静止可见纹理持续重载。
- ResidentBytes 仍是上传 payload 字节，不是 VkMemoryRequirements 的物理分配/驱动显存总量。
  PendingCount 是 Loading future槽、Ready和Uploading之和；ArtifactJobs 可已完成等待预算pump，不能冒充 GPU 队列长度。
  Unloaded/Failed不计Pending；取消待收尾槽另计 CancellationRequestedJobs，实际回收结果另计 CancelledLoadResults。
  统计、后台任务及状态栏共用这些轻量值，不能用帧诊断开启来偷偷恢复全扫。

## 自动验证与明确边界

新增/扩展夹具：2048历史纹理、100轮无需求维护零遍历；共享消费者与惰性引用、预算公平轮转、8条软上限及冷却；
真实文件加载/失效、同Key旧成功/失败拒绝、Scene A→空B→A需求恢复、取消/join/clear；
原4/32模型创建/共享/删除/快照Undo/Redo/空Scene夹具改为纹理历史访问0，并真正初始化 Visibility 测试宿主。
Chunk Working Set 覆盖旧 preload 失效与新 scoped preload 保留；原异步加载/引用/删除/恢复/Preview生命周期回归继续运行。

新增 `SenTwinTextureMaintenanceValidationTests`：真实 Vulkan 上传256张纹理、创建Descriptor、420帧缓存Descriptor消费与空Scene通知、
检查每阶段访问上限、快速同Key替换、不同Loading fallback需求、退休及上传中Shutdown，开启Khronos同步验证。
环境无设备/验证层可返回77，必须记跳过而非通过。它验证资源/维护，不提交真实模型绘制或证明最终像素；
原 TexturePreviewValidation 另覆盖真实采样Descriptor/Preview上传删除与关闭。没有把无窗口逻辑测试当作完整Editor鼠标验收。

尚未测：工业模型/真实编辑器窗口长时反复操作、Release FPS与工程打开时间、完整大场景CPU/显存峰值。
Runtime Renderer 的完整 Chunk 清理宿主循环主要靠代码上限及原生命周期测试，不冒充已做真实窗口压力测试。
CPU Cache的历史统计/清理、Registry启动扫描与Preview自身的有界缓存统计未在本轮重写；不宣称空Scene所有工作已变O(1)。
删除事件排队去重仍访问实际待清理集合，本轮限制的是每帧维护，不承诺工业模型删除排队的固定耗时。
现有每纹理std::async读文件机制不改为通用线程池；关闭仍可能等待实际文件IO完成。

## 交付证据

Windows x64 / Debug 最终 **19/19 CTest通过，12.28秒，0跳过/NotRun**；
SenTwinEditor、SenTwinPlayer Debug构建成功，未改变托管/脚本ABI，本步未重跑托管构建。
覆盖TextureResidencyManager、ResourceMaintenanceBaseline、TextureMaintenanceValidation、ChunkDemandWorkingSet、ModelBindings、
ModelDeleteLifecycle、ModelRuntimeResourceReference、AssetLoadJob、SceneRestoreTransaction、EditorProjectLifecycle、
AssetPreviewService/ApplicationSession、TexturePreviewGpuBridge/Provider、GpuUploadQueueShutdown、GpuMeshResidency、FrameDiagnostics、
ChunkResidencyManager和原TexturePreviewValidation。

ResourceMaintenanceBaseline、TextureResidencyManager、ChunkDemandWorkingSet **各重复10次通过（合计6.85秒）**；
新增真实Vulkan维护夹具 **连续5次通过（3.98秒）**。这些时间是测试运行时间，不是FPS/逐阶段CPU或GPU基准。
详细夹具再次运行3/3通过，输出：

```text
MeshEntries=4/32 LiveModels=0 ChunkCandidate=0 ActualQueue=0 PoolUsed=0 MeshStatisticsVisit=0 MeshBudgetVisit=0 TextureHistoryVisits=0
TEXTURE_MAINTENANCE History=2048 IdleVisits=0 LookupVisits=1 BudgetChecks<=64 Ready<=16 MetadataCap=8 passed=1
TEXTURE_VULKAN_MAINTENANCE Cache=256 Checks<=64 CachedDemand=1 RapidReplace/Scene/Shutdown ValidationErrors=0 LoaderEnvironmentErrors=2
```

2条加载器环境错误分别为系统已注册、实际缺失的
`D:\Program Files (x86)\Steam\SteamOverlayVulkanLayer64.json` 和 `SteamFossilizeVulkanLayer64.json`；
按原Vulkan测试口径与Validation错误分列，完整消息保留在证据日志，没有通过修改本机注册表/删除Layer来隐藏问题。
首轮夹具曾将这两项计为Validation错误而失败，后分项记录；最终Khronos Validation错误为0，非“整个系统环境无错误”。
原TexturePreviewValidation同样实际执行通过，并非SKIP。未做工业模型真实窗口长时验收，不需要本步骤单独手动验收。

日志：`build/sentwin/texture-maintenance-final-build.log`、`texture-maintenance-final-ctest.log`、
`texture-maintenance-evidence.log`、`texture-maintenance-repeat.log`、`texture-maintenance-gpu-repeat.log`。
使用VS2022 bundled CMake/CTest；测试以`ctest --test-dir build/sentwin -C Debug -R '^(SenTwin(TextureResidencyManager|ResourceMaintenanceBaseline|TextureMaintenanceValidation|ChunkDemandWorkingSet|ModelBindings|ModelDeleteLifecycle|ModelRuntimeResourceReference|AssetLoadJob|SceneRestoreTransaction|EditorProjectLifecycle|AssetPreviewService|AssetPreviewApplicationSession|TexturePreviewGpuBridge|TexturePreviewProvider|GpuUploadQueueShutdown|GpuMeshResidency|FrameDiagnostics|ChunkResidencyManager|TexturePreviewValidation)Tests)$' --output-on-failure`执行。
最终构建/测试日志未见编译错误、CRT栈检查或VUID；`git diff --check`通过（Git原有CRLF提示不算失败）。
保留开始时1149项已有工作区改动；未暂存、未提交、未清理用户Library或删除源资产。

实际范围：TextureResidencyManager、VulkanTextureSystem、VulkanVisibilitySystem、VulkanRenderer 的头与实现；
TextureResidencyManagerTests、ResourceMaintenanceBaselineTests、ChunkDemandWorkingSetTests；新增 TextureMaintenanceValidationTests 与CMake接线；
本记录及架构/进度/历史基线链接。没有修改资产格式、UUID、序列化、脚本ABI、材质Shader或模型绘制算法。

# SenTwin 模型删除后维护与工程启动基线

后续增量Mesh/Texture及Registry修复的真实Editor集成、Release测量与剩余风险，见
[最终验收记录（2026-11-01）](resource-maintenance-final-acceptance.md)。本文保留修改前诊断口径，不用最终结果改写历史基线。

2026-10-31。本轮是诊断/回归基线，**不是 FPS 或工程打开速度修复交付**。
后续 Mesh 轻量统计、真实 Pending 通知与有界回收已接续实现，见[Mesh Cache 维护](mesh-cache-maintenance.md)；
纹理与运行时资源维护也已接续治理，见[交付记录](texture-runtime-maintenance.md)。
下文全扫计数是修复前历史，当前夹具已改断言零历史 Mesh/Texture 稳态访问。
Registry 启动优化已接续，见 [索引启动与后台核对](registry-startup-maintenance.md)；旧 scan/repair 两遍仍作为显式 before 夹具，不代表当前启动顺序。
不清理现有 Library、不删除源资产，不改变 Chunk/LOD/Meshlet/Hi-Z、淘汰预算或渲染算法。

## 已确认事实

历史证据：`build/mg-1732/Project/logs/SenTwinEditor-20261029-223624.log`，22:54:21–29。
同一空场景区间确有 LiveModels=0、SceneSources/PendingSources/PreloadSources=0、ChunkCandidate=0、DrawCalls=0，
但 WarmCachedMesh=17935。22:54:25/28 的旧日志报 GpuMesh=567316168 bytes、pending=17934，
而 BufferPages.used=510 bytes，Texture entries=1642、pending=0。不能据旧 pending 值宣称 17934 个真实上传任务。

| 当前主路径 | 复核结论 |
| --- | --- |
| `update_chunk_streaming` | 每帧仅为 active_entries 调完整 `GpuMeshCache::statistics`；后者遍历 active/retired 并对 active 调 upload_complete。 |
| 状态栏/后台任务 | Editor 每帧另取一次 Mesh/CPU/Texture 统计；空 Scene 不自动跳过。另有每 300 帧 Trace 与删除事件统计，不能全部算成逐帧。 |
| Mesh 例行回收 | `collect_unused` 每帧先遍历 active 汇总准入估算字节，即使未超预算；超预算还全扫、排序候选，仅限制释放量、不限制检查量。 |
| 冷缓存淘汰 | 候选要求 upload_complete；释放 Chunk 后为 Unloaded，返回 false，因此无引用冷 Mesh 即使超预算也可能进不了淘汰候选。 |
| 纹理维护 | begin_frame 清引用、update 找 future、take_ready_uploads、collect_evictions 求和、statistics 都扫历史 entries；find_uuid/touch 也是线性搜索。 |
| Vulkan 纹理外层 | Pending、Descriptor 与 retired 遍历仍存在；释放数量限制不等于检查数量限制。应以各容器实际访问量定位，不笼统归给纹理上传。 |
| 工程启动 | 单次同步刷新为 Artifact scan → diff/失效 → persistent Registry load → 扫源 `.meta`/repair 再读 Artifact identity → reconcile/save。缓存依赖可避免解码，却不消除两遍 identity；repair 成功仍保存 Registry。identity 还读取完整 metadata，并非只读定长 Header。完整启动调用次数需按事件另计。 |
| Project Preview | 相同 key 的 Failed 不自动每帧重试；原测试有 200 次查询只准备一次。Preview 状态统计仍遍历自身 cache，可见请求/依赖变化仍可启动任务。历史 UI PreviewRequested=7 是可见查询量，不是每帧 7 个 worker/文件读取；不能推断空 Scene 时 Preview 必须没有工作。 |

结论：**历史缓存规模驱动的重复统计、预算扫描与纹理维护，及启动重复发现/metadata 读取是已确认路径**；
其在用户场景中的毫秒占比、FPS 下降全部归因和磁盘/驱动影响仍待新计数实测，不能称为全部根因。

## 生命周期与所有权

Scene 的 ModelComponent/CPU ModelInstance/Proxy、选择和需求属于当前 Scene；删除/恢复推进对象请求 Generation，
切 Scene 的 extraction scope/lifetime 变化使旧提交失效。Undo 快照持有身份和 CPU 作者数据，不等于绘制需求。
Renderer 的 PendingAssetLoad/ModelUpload 持有原请求身份；删除取消对应 owner，提交重验 Project/Scene/对象/Registry 代际。
共享实例仍有消费者时不能释放其 Chunk；删除后的清理等待 Instance、PendingUpload、InFlight 引用退出。
InFlight 身份 lease 与 GPU shared ownership/Fence 保护不同，不能互相冒充；CacheWarm 身份不算 runtime 引用。

Project 共享 CPU/GPU 缓存可跨空 Scene 保留。GpuMesh 还可保留用于重新上传的 CPU payload，
所以 CPU cache=0、PagePool.used≈0 也不代表进程内已无模型内存。GPU Cache 的历史 resident_bytes 是准入估算，非当前分配。
原页池、上传票据、帧槽和延迟退休仍是 GPU 生命周期权威。Project close 按原禁入、取消、drain、释放顺序收尾。
Preview 是独立消费者，沿原服务/请求与 Project session 取消，不把其模型纳入 Scene demand；切空 Scene 不应永久关闭 Project Preview。

## 新诊断与口径

- `SENTWIN_FRAME_DIAGNOSTICS=1`：沿原固定窗口/Trace 报告，增加 Mesh statistics/budget/retirement、Texture history/statistics/upload polling、Preview statistics 等独占耗时。
  `MeshStatisticsCalls/Visit`、`MeshBudgetVisit`、`MeshUploadCompleteCalls/ChunkVisit`、`Texture*Visit`、`Cpu*Visit`、`PreviewStatistics*`
  是实际路径访问量；多次调用重复计数，不伪装成去重资源数。Job/plan/queue/cleanup/Live/Warm gauges 的 PerFrame 是采样平均值。
- `RESOURCE_BASELINE`/`TEXTURE_BASELINE` 仅在帧诊断开启、原每 300 帧入口且距上次至少 5 秒时做详细扫描；
  单列 ResourceDiagnosticSnapshot 耗时及 DiagnosticMeshVisit，不把诊断全扫藏进正常统计。
  区分 Unloaded/Uploading/Resident/Failed Chunk、未完成/失败/取消票据、实际 plan/job 队列、退休数、owner 类别。
  cancelled 是票据原因，保留原 failed/complete 终结语义；失败不被伪装成功。owner 数不是 shared_ptr 引用数。
  ModelPlans 是尚在容器中的计划槽，可含请求取消但未收尾的计划；QueueWaitingRequests 不含已提交批次。
  因此分别结合未完成票据与 InFlight owner 判断，不能把这些值相加当作唯一上传请求总数，或把 LiveModels 当作 Active demand。
- 旧 `GpuMesh … pending` 改为 `GpuMeshEstimated … notFullyResident`；字段 `not_fully_resident_count` 明确不是 Pending Upload。
  真实等待请求看 queue/job/ticket；PagePool.used 是 allocator 已使用字节，allocated 是保留页容量，
  RecordedAllocationBytes 是 Mesh 保存的 allocation 记录合计，不替代页池代际验证。
- `SENTWIN_REGISTRY_DIAGNOSTICS=1`（或上述帧开关）每次同步刷新输出 REGISTRY_STARTUP/REGISTRY_STAGE：
  Scan/Diff/Load/Repair/Save/Summary 耗时、访问目录项/文件、identity 请求、read/write open 尝试、metadata/依赖解码、Artifact read 次数与实际 gcount 字节。
  只覆盖已插桩的应用调用，不是全部 OS stat/磁盘交易/物理读盘量；Snapshot 命中也另计，后台 worker 不混入同步阶段。

默认关闭，不新增逐帧 Console；关闭时不读诊断时钟、不生成诊断字符串、不额外全扫。
详细纹理 gauges 只在开启的诊断帧填充。Trace 格式化成本沿原 DiagnosticsOutput 归因，不宣称测量零开销。

## 自动夹具及后续修复边界

新 `SenTwinResourceMaintenanceBaselineTests` 使用原 Scene、GpuMeshCache、VulkanVisibilitySystem、引用跟踪、
测试上传/页池后端；空 Scene → 不同模型/共享实例 → 删除 → 完成模拟在途和真实分配清理 → 另一空 Scene。
不是完整 Editor GPU 宿主，也不以模拟 Fence 声称驱动已验收。另用真实 OBJ 导入事务/临时 Registry 验证启动两次遍历；
加载中删除、快照 Undo/Redo 与旧对象 Generation 拒绝，配合原生命周期/异步测试覆盖。

4/32 个冷 Mesh 均在 LiveModels=0、ChunkCandidate=0、queue=0、Pool.used=0 后，
两次统计分别访问 8/64 条目，预算内回收仍访问 4/32，纹理维护组合访问 24/192 条目；
显式预算降到 0 后仍回收 0 个冷 Mesh。**这些断言刻画待修复行为，不代表希望永久保留该复杂度。**
后续增量化交付应同步改变断言与记录，不能保留旧全扫以“通过基线”。

推荐修复分界：先使 Mesh 轻量统计/准入字节增量化，Pending 单独跟踪，有界且公平推进回收；
再处理真实纹理 Pending/惰性引用与历史预算扫描，保留 Preview/Scene 消费者隔离；
最后独立减少启动重复发现/metadata 读取，继续保留损坏与代际校验。不强清缓存、不重建 Renderer、不改变材质或 LOD 算法。

## 最终验证与交付范围

Windows x64 / Debug：相关 CTest **17/17 通过，9.31 秒，0 跳过/NotRun**；
SenTwinEditor、SenTwinPlayer Debug 构建成功。覆盖新基线、FrameDiagnostics、Mesh/Texture Residency、Upload Shutdown、
ModelInstance/Bindings、资源引用、删除生命周期、AssetLoadJob/Registry、Chunk 工作集/驻留、Preview Service/Session、
Scene Restore 和 Editor Project Lifecycle。无窗口夹具不替代真实 Editor 鼠标 Delete/Undo/切 Project 或 GPU 驱动验证。

开启 Registry 诊断另跑新夹具 **1/1 通过**，实际 AssetManager Trace 确认：两个 Artifact 的 Scan/Repair 各 2 次 identity、
各 4 次 Artifact read、各 2815 个读取字节；persistent load 1 次 open、源 `.meta` 1 次读取、依赖重建 0、save 1 次 write open。
该微型夹具单次总计 14.30ms，仅作插桩接通证据，不是大型工程打开基准或物理冷磁盘测量。

中间测试曾遇到 CRT 栈检查错误；完整一致性重编译后，同一实现及最终相关回归均通过、没有该错误。
测试新增 CRT 错误直接非零退出，避免模态错误窗口或“日志报错但退出 0”被算作通过；中间结果不列为最终验证。

实际变更：原 FrameDiagnostics、GpuMeshCache/GpuMesh/UploadQueue、TextureResidencyManager/VulkanTextureSystem、
Renderer 的诊断字段/计数/采样；原 CPU Cache、AssetManager、Artifact scanner/header/persistent Registry/ModelSourceMeta 的插桩；
Preview stats 的耗时/访问计数。新增 `src/assets/RegistryDiagnostics.h` 和 `tests/editor/ResourceMaintenanceBaselineTests.cpp`，
原 FrameDiagnostics/Shutdown 测试与 CMake 接线，及本记录/架构/进度链接。
未实现增量缓存统计、Pending 索引、有界公平回收或 Registry 启动优化；没有删除原校验或改变淘汰/渲染规则。

证据位于 `build/sentwin/resource-maintenance-final-build.log`、`resource-maintenance-coherent-rebuild.log`、
`resource-maintenance-final-ctest.log`、`resource-maintenance-enabled-ctest.log`；详细 Trace 路径由夹具输出首行给出。
自动夹具只创建新的专用临时项目；用户现有 Library、源资产和工作区修改保留，未暂存、未提交。
本轮未执行真实窗口重现、Release 性能、工业工程完整启动/分项耗时采样或新的 Vulkan GPU 验证，不宣称 FPS/打开速度已改善。

# SenTwin Mesh Cache 有界维护

后续真实Editor/Release集成、上传取消计划收尾修复及最终验收边界见[最终记录](resource-maintenance-final-acceptance.md)；下文保留Mesh独立批次口径。

2026-10-31；接续[模型资源维护基线](model-resource-maintenance-baseline.md)。仅治理 Mesh Cache，
不清理用户 Library，不修改纹理维护、Registry 启动、Chunk/LOD/Meshlet/Hi-Z 算法或预算。
后续纹理历史访问、需求和有界清理已另批处理，见[纹理运行时维护](texture-runtime-maintenance.md)；下文为Mesh批次的验证边界。

## 数据与所有权

- 原 `GpuMeshCache` 仍是共享 Mesh 与版本退休的唯一缓存；Scene/Undo 仍只保存稳定身份与作者数据。
  active/retired 容器的常数时间 size、准入/退休字节计数在发布、退休、GC、clear 时维护。
- `statistics()` 和 `active_entries()` 不遍历 Mesh、不读取 shared_ptr 引用数、不调用 `upload_complete()`。
  状态栏使用同一轻量快照；流送入口直接取 active_entries。
- `resident_bytes` 为保留兼容的**准入 payload 估算**；`active_estimated_bytes`、`retired_estimated_bytes`
  用于解释预算，不代表实际显存。`recorded_allocation_bytes` 由原 Buffer/Chunk 分配、成功释放及 destroy 事件增量更新，
  包含当前/升级/延迟退休的 Mesh-owned ranges 和 legacy buffers，不含页池预留容量。
  状态栏 GPU 字节改用该记录值加原纹理驻留字节。实际有效分配及页容量仍以 PagePool 为权威，
  过期 Handle 不能因计数存在就通过代际校验。
- `pending_ticket_count` 是真实未终结上传票据数，`pending_upload_count` 是具有这些票据的缓存 Mesh 条目数。
  使用原队列 pending/in-flight 工作及其终结通知维护，不扫描历史 Mesh 找 pending，也不增加另一套上传/驻留状态机。
  空闲、Unloaded、Failed 与 cancelled 不冒充正在上传；失败/取消票据仍保留原 failed/error/cancelled 语义。
- `reference_count` 和 `not_fully_resident_count` 仅在显式 `detailed_statistics()` 中采样；
  `references_sampled`/`residency_sampled` 为 false 时其零值不是“没有外部引用/全部驻留”的结论。
  不把此详细接口放回每帧 UI。删除事件和 Shutdown 需要引用明细时显式采样。
- `debug_validate()` 在测试/显式诊断中全量重算条目估算、分配记录、上传计数并对比增量值；生产帧不调用。
  `diagnostic_snapshot()` 继续是按需的 Chunk/失败/取消明细全扫。原诊断 Trace 频率不变，不新增逐帧 Console。

## 上传、失败与并发边界

票据的 `finish()` 幂等发布一次终结通知，错误原因先写入再通知。订阅仅持有 weak accounting/listener，
不保存裸 cache/Mesh 指针；clear 安装新的 accounting，旧票据不能污染新缓存。
共享 Mesh 的上传活动在真实未完成票据期间持有强类型 parent lease，防止 clear、失败 factory 或缓存销毁
提前销毁上传目标。最后一次通知在活动锁外释放 lease；它不是 Scene 绘制需求，不能使 Warm cache 参与可见性。
部分 Chunk 成功入队、后续入队失败时保留分配记录，直到原完成/drain；失败 Chunk 的释放也结算原页级 Pending 计数。
升级 promotion 明确清空已转移的源 Slot（optional move 本身不会清空源），消除重复分配记录；
不改变轮廓/细节选择、升级数量、实际 draw 顺序或退休策略。

Factory 在 cache mutex 外运行，同 key 的 CPU admission gate 合并并发构造；失败/异常清除门锁元数据，
invalidate/clear 代际拒绝跨失效发布。UUID/内容版本及单调 admission token 识别条目，不用地址作身份。
GPU 变更和 Ticket 完成仍遵循现有 Renderer/上传线程约定，此 cache 锁不授权任意线程并发修改 Vulkan Mesh。

## 回收预算与公平性

- 预算内 `collect_unused()` 直接比较增量 active 字节，检查量 **0**，不再汇总历史条目。
- 超预算及 retired GC 各维护一个稳定 key 游标，轮转最多 **64 项/次**；第四参数可以进一步降低上限，不能提高硬上限。
  保留原资源数量/字节限制及首个超大资源可推进规则；不是按全量 last-used 排序的严格 LRU。
- 跳过仍被引用、未过冷却/安全 epoch、或有真实 Pending 票据的项；游标仍前进，受保护队头不饿死其余候选。
  每次实际转移/释放前重验引用和票据，不缓存上一轮的安全结论。
- 冷 Chunk 未驻留不再阻止淘汰。active→retired 转移同型 map node，无锁内 Mesh 析构；
  GC 把有界节点批次移出锁后销毁。clear/析构同样在锁外释放容器，不做锁内文件 IO、GPU wait 或无界资源销毁。
  帧槽/Fence、外部 render leases 和原退休 epoch 继续保护已提交绘制。
- 估算字节入队前校验溢出；重复 invalidation/finish 不重复计数，计数不下溢/回绕。
  观察到 accounting 错误时标记无效并保守阻止例行回收，不伪造完成状态或强清缓存。

## 自动验证与限制

回归覆盖：创建/命中/版本替换/失败/溢出/重复失效/退休/GC/clear；1024 历史项轻量统计零访问；
64 项检查硬上限、被引用前缀公平推进、退休后重新绑定；上传完成/取消/部分失败、clear/析构期间晚到通知；
原共享实例、删除/快照 Undo/Redo、空 Scene/重复切换 scope 与异步旧结果拒绝。
原 4/32 模型夹具将统计与预算内 Mesh 访问断言从历史的 8/64、4/32 改为 **0/0、0/0**。
纹理历史扫表断言仍保留，明确属于下一阶段，不能据此宣称整个空 Scene 已恒定成本。

本轮最终构建/CTest 结果见下方交付记录。无 FPS 阈值或收益推断；未做 Release 工业模型 A/B、真实窗口操作或新 Vulkan Validation，
无窗口测试后端不冒充驱动验收。CPU Cache、Texture、Registry 仍可能有历史规模相关成本；不声称工程打开变慢已修复。

### 交付记录

Windows x64 / Debug 最终验证：

- **15/15 CTest 通过，5.40 秒，0 跳过/NotRun**。覆盖 ResourceMaintenanceBaseline、ModelInstance、ModelBindings、
  GpuMeshResidency、GpuUploadQueueShutdown、ModelRuntimeResourceReference、ModelDeleteLifecycle、AssetLoadJob、
  ChunkDemandWorkingSet、ChunkResidencyManager、FrameDiagnostics、SceneRestoreTransaction、ChunkGpuUploadScheduler、
  VulkanBufferPagePool、GpuPageAllocator。
- 主夹具 `SenTwinResourceMaintenanceBaselineTests` 最终版本连续 **20 次通过，6.36 秒**；包含8线程同 key构造合并、
  1024历史条目、12次空Scene重建、33 Chunk轮廓/细节升级和部分入队失败/取消/drain。
- **SenTwinEditor Debug、SenTwinPlayer Debug 构建成功**。没有托管/公开ABI变更，本步未重跑托管构建。
- 工作量证据：4/32冷Mesh、无Scene demand、Queue=0、PagePool.used=0时，两次轻量统计及预算内维护均访问 **0 Mesh/Chunk**。
  1024项缓存的100轮轻量查询/预算内清理仍为0；超预算和退休每轮检查不超过64，前100个受持有条目不阻塞其余924项退休。
  独立详细采样仍识别冷Chunk为未完全驻留，真实pending为0；全量增量对照通过。
- `git diff --check` 通过（仅现有 Git CRLF 提示）；最终构建/CTest日志没有 CRT stack check、编译错误或断言失败。
  这不是新 Vulkan 驱动 Validation 已通过的证据：本轮未运行真实GPU/窗口、Release FPS或工业工程启动测量。

证据：`build/sentwin/mesh-cache-final-build.log`（全相关目标及Editor/Player）、
`mesh-cache-final-accounting-build.log`（最终严格校验版本重编译及Editor/Player）、`mesh-cache-safety-build.log`（上传调度/页池）、
`mesh-cache-final-ctest.log`、`mesh-cache-repeat-ctest.log`；`mesh-cache-upgrade-ctest.log`有夹具具体访问计数输出。
CTest命令采用 `ctest --test-dir build/sentwin -C Debug -R '^(SenTwin(ResourceMaintenanceBaseline|ModelInstance|ModelBindings|GpuMeshResidency|GpuUploadQueueShutdown|ModelRuntimeResourceReference|ModelDeleteLifecycle|AssetLoadJob|ChunkDemandWorkingSet|ChunkResidencyManager|FrameDiagnostics|SceneRestoreTransaction|ChunkGpuUploadScheduler|VulkanBufferPagePool|GpuPageAllocator)Tests)$' --output-on-failure`；
重复命令为 `ctest --test-dir build/sentwin -C Debug -R '^SenTwinResourceMaintenanceBaselineTests$' --repeat until-fail:20 --output-on-failure`。
本机使用 VS 2022 bundled CMake/CTest，避免与现有 VS生成器混用PATH中的另一版CMake。

中间回归确实检出版本退休计数口径和升级源Slot重复记录，修正后才计入上述最终结果；
中间并行构建曾遇共享object写冲突，待构建退出后顺序重建通过，不把失败日志当作成功交付。

实际文件范围（在已有工作区修改上继续，不以整个 Git diff 冒充本轮变更）：

- `src/rhi/vulkan/GpuMeshCache.h/.cpp`：轻量/详细统计、增量计数、发布门锁及有界轮转。
- `src/rhi/vulkan/GpuMeshUploadActivity.h`（新增）、`GpuMesh.h/.cpp`：弱订阅、typed parent lease、分配事件与失败/转移清理。
- `src/rhi/vulkan/GpuUploadQueue.h/.cpp`：票据一次性终结通知，保留原完成/失败/取消条件。
- `src/VulkanRenderer.cpp`：active_entries、状态栏实际分配记录、Pending 日志和显式删除/Shutdown 诊断。
- `tests/editor/ResourceMaintenanceBaselineTests.cpp`、`tests/scene/ModelInstanceTests.cpp`：修复后工作量/生命周期及显式采样断言。
- 本文、`model-resource-maintenance-baseline.md`、`architecture.md`、`editor-progress.md`：口径、历史和交付边界。

没有新资产系统/缓存权威，没有修改纹理 Residency、Registry 启动、Scene 序列化、脚本 API 或构建配置。

# SenTwin 资源并发与提交审计（2026-12-01）

只审计当前工作区。读取 `AGENTS.md` 和[准入](resource-work-admission.md)、[提交预算](resource-commit-budget.md)、[旧回归](profiler-final-regression.md)；历史数值不纳入本轮比较。未改变调度、额度、发布权限或用户项目；新增观测在原隔离验收驱动内，默认不启用。

## 当前覆盖表

| 路径 | 入口 → 排队 → 额度 → 执行 | 等待提交 → 发布 → 释放 | 未覆盖 / 保留边界 |
| --- | --- | --- | --- |
| Model Import / Reimport | `EditorProjectPanel::import_model_asset_from_path` → Panel busy/file-operation gate → 单个 `ModelImportJob`（未取结果也不能启动下一个）→ saved settings/hash 分流 Unchanged、DependenciesOnly、Full；Worker 做 Assimp、转换与 `ModelImportTransaction` 磁盘提交 | Future 保存一份结果 → Panel 取出并发 `ImportCompleted` → `ProjectAssetEventQueue` → `AssetManager::apply_model_import_completed` → Registry/可见资产更新；Worker 的 payload 在消费后释放。磁盘事务与编辑器内存发布是两个提交点 | 不进共享准入、无源/导入输出总字节硬限。入口先遍历源/产物 Registry 收集材质重映射路径；单任务不是 RAM 保证。事件队列按 Key 合并并限制 drain，不限制不同 Key 的总量。Task `Commit` 只包 `take_result`，不是随后事件和 Registry 更新时间。 |
| 运行时 Model Artifact Read | Scene restore/创建/切换或 Project drop → `take_pending_model_instances` 一次移出当前列表 → `VulkanRenderer::instantiate_artifact_model` 为每对象复制完整 Artifact 路径与自定义材质路径 → deferred 列表 → 加载+发布计划两槽、上传 128 MiB/2048 请求水位 → `AssetLoadJob::start_model_when_admitted` 共用 token 和执行 permit → Worker 读/解码 Model、Mesh、材质、依赖纹理 | ReadyToCommit 持工作估算及 CPU payload；handoff 前复验 scope、对象、registry generation、Artifact 身份 → 移交计划后归还读取 lease → 原分片 Mesh/纹理准备/上传 → 完整 `create_model_instance`，单帧至多一次；Fence 持有已提交 GPU 目的资源 | deferred 入队先分配 O(模型意图数 × Registry 条目数) 路径表，无数量/字节硬限。`process_asset_load_jobs` 对每个 deferred 都全表 `count_if` 计算两槽占用，积压时这部分最坏 O(N²)；尚无大批量实测，四模型不是该最坏负载。Model 内部顺序解码纹理占的是 Model permit，不是额外 Texture permit/线程；同一 request 不按每张贴图收费。`MeshChunkLoadJob::start` 能力存在，未找到正式调用者；不把它当生产绕行，实际 LOD/Chunk 恢复沿现有 GPU 需求/上传预算。 |
| Texture Artifact Decode | Material/UI/环境查询 → Residency Key 去重，`TextureResidencyManager::request` 先申请 token；容量不足不保留重请求 → 原有界轮询 `start_admitted` 得 permit 才启动 Worker → Artifact 读/解码 | 执行退出返执行槽，完成 future 和 Ready/Uploading 仍持 lease → 轻量预算接收/注册 → 票据完成并通过世代复验才 Resident → 释放临时 lease，驻留及退休由原 Owner 管 | ready+uploading 16 项或 ready 64 MiB 水位防止新增解码；不是物理内存硬限。`register_decoded` 由 Model/Environment 等已解码调用，不走磁盘 decode gate；随后使用现有 upload/owner 约束。正在读的旧世代移入取消 drain，不会因此再多放执行槽。 |
| Project / Inspector Preview | Project 可见单元格和 Inspector 选中请求 → 相同 Key 合并、消费者租约/优先级 → 原预览队列、准备、保留输出上限 → Worker 领取 `PreviewPrepare` permit（默认 1）→ Provider 读/准备 | 等待原完成队列 64 项/16 MiB 水位；Worker 将 payload 移交原 32 MiB output lease 后返 permit → 轻量预算接收为 ReadyForGpu → 原 8 MiB/帧与 4 次离屏工作 → 票据/请求 generation/consumer 复验后 Ready；引用及 GPU 退休收尾 | 排队 256 请求/2 MiB 元数据是预览 Owner 上限，不用 gate 的 16 token 代替。Inspector 优先于 Project，同类遵循现有公平推进；GPU 实际录制不等于 CPU provider 或轻量接收。 |
| Registry 核对 / 保存 | `AssetManager::pump_registry_maintenance`，首交互后、周期/显式触发 → 一条维护链，快照按帧分片 → `RegistryVerificationJob::start/prepare` 私有 Registry、核对/diff → 可选异步原子保存 | 按 Project/operation/source/artifact generation 拒旧；缺失元数据恢复至多 4 项，通知至多 32 项，软 2 ms；主线程 swap 索引 → 保存/退休 Worker 持旧快照至释放 | 不进三类 gate 或共享 18 ms。快照复制/变化数量随 Registry 规模增长，不是固定字节；没有多结果队列。保持单链和原保存防覆盖 guard，不把生命周期跨度当作主线程耗时。 |
| Environment 预计算 / 加载 | `EnvironmentImportCoordinator` 显式单请求 → `EnvironmentImportJob` 验源/缓存 → Worker 解码 HDR、预计算、带源哈希与工作量上限。运行时 `VulkanEnvironmentSystem` 另单 future，四依赖逐份读（每文件 8 MiB 上限） | 导入保留一份结果，等待 Registry save 安全点 → `publish`/`apply_environment_import_completed` 主线程磁盘+Registry 事务后释放；运行时整组上传，四项完整后切换，旧帧 pins 安全退休 | 两条均不进共享 admission；导入事务/运行时整组注册也不扣该 18 ms。卷积工作有上限（≤200M sample work），不是整个 RAM；取消后再请求/reset 可能销毁旧 future 并 join，不等同立刻撤销计算。默认保持原独立 Owner；本轮未量到环境主线程尖峰。 |
| C# Compile | 源变更/显式编译 → `ScriptCompilationService::request_compile` 一个 dirty 意图/debounce，替换旧代际 → 收集当前源路径 → 一个 `ScriptCompileJob` Worker 包一个 `SenTwin.ScriptCompiler` 进程 | 校验来源/Project/编译世代 → 主线程取结果；Play 期间只保留一份待 Stop 结果 → Artifact publisher/manifest generation → 发布快照，归还该 local slot；旧结果拒绝，原进程退出/代际清理继续 | 不进三类 gate 或共享 18 ms；单进程、单待发布对象，但本路径没有源数/输入字节/程序集与诊断总字节的统一硬限。保留外部进程和已有停止协议，不因 async 迁入读/decode gate。 |

三类共享默认执行最多 2 份混合 CPU+I/O 工作（低核可能 1），不是总进程线程数。`ResourceCommitBudget` 共同软 18 ms/512 步，轻量接收共同 2 ms/32 步；原 Model 16 ms/128 ops/16 MiB、Upload 4 ms/256 copy 与各 owner 水位保留。一个首项大步骤允许超限推进，不能抢占；GPU 时间、CPU wall time、估算和别名字节不可直接相加。

## 取消分类（源码契约）

1. **已撤队**：未进入 gate 的 Model 意图在对象/Scene/资源身份过期后从原列表撤掉，不生成假 TaskId；gate 内尚未执行的 Queued/Granted 立即归还许可。Preview 只在最后消费者丢失后撤队；活动 lease 不能被单个调用者撤销。
2. **仍执行**：Model/Texture 的普通文件读取与依赖解析不是抢占式；running permit 要到执行真正结束才释放，Texture Future 转入有界轮询 drain。Model Import 的 Assimp/转换调用返回后才能响应取消，进入磁盘事务后不抢停；C# 走子进程取消/回收，Registry/Environment 走原检查点。
3. **等待提交**：CPU 已完成仍不等于可发布；Model/Texture 失效结果排空并回收临时预留，Preview 删除完成/ReadyForGpu 权限但可能仍有外部 payload alias，计费随最后 owner 走。Registry 环境/C# 重新校验身份或清一份待发布结果，不走 GPU 队列。
4. **已提交 GPU、不可发布**：Model 上传计划、Texture/Preview 已录制票据取消的是发布权，不当作 GPU 已停止。Fence/serial 持有目标/上传数据直到退休；禁止补发旧 generation，保留合法 Project warm cache。

## 复测口径

现有 `RunProfilerAcceptance.ps1` 增加 opt-in `-AdmissionAudit`，沿现有四模型、安全目录、原 AssetLoadJob/Preview、原 TaskId 与 schema3 CaptureExporter。没有加入逐帧全量资产或任务扫描；分类高水位只采原标量，取消快照只在测试边界枚举当时的 Model 队列一次。Release 新编译后串行运行，不与构建/CTest 并发。每次新 Editor 进程；空仓稳定后同样放入 Triangle、woman、AK117、pk。mixed 额外启动一次真实 Model 导入、六份已注册的磁盘 `.texture` 请求和原 Project/Inspector 预览；cancel 在 Mesh 有待票且本窗口出现真实 GPU 批提交之后切空 Scene。不以 Scene 归静延迟冒充单 Worker 精确取消延迟。

```powershell
$fixture = 'build/sentwin/resource-acceptance-profiler-release-detail-20261119-r2'
./tests/editor/RunProfilerAcceptance.ps1 -Fixture $fixture -Configuration Release -Mode detail -AdmissionAudit baseline -RunLabel audit-a
./tests/editor/RunProfilerAcceptance.ps1 -Fixture $fixture -Configuration Release -Mode detail -AdmissionAudit mixed -RunLabel audit-b
./tests/editor/RunProfilerAcceptance.ps1 -Fixture $fixture -Configuration Release -Mode detail -AdmissionAudit cancel -ReuseAdmissionBaseline -RunLabel audit-a
```

使用系统临时目录下带标记的独立副本以免填满构建盘。取消复用对照副本以节省磁盘，但新启进程并独立导出；不清缓存、也不宣称 I/O 冷缓存完全相同。输出为 `logs/SenTwinEditor-*.log`、`profiler-audit-<mode>.json`、`profiler-summary-<mode>.json`；`audit_*` 标记用单调时钟，可按 TaskId 关联。执行窗口重叠不等于操作系统线程 CPU 活跃率；gate 的分类采样峰值是帧边界下界，受控测试验证硬上限。

## 当前 Release 证据

Windows 11（10.0.28000），Ryzen 7 5800H，RTX 3060 Laptop，Vulkan 驱动值 `2559737856`；本次 Release Editor SHA256 `FF4AE56FBBE34EF6187998EDE595FBB2A87F88EEDFBB01FBEC5CE1D304CF5A18`。detail、面板隐藏、DPI 100%、相机 `[0,2,8,0,-0.15]`。A/B 都在先建立私有 Registry 索引后等空 Scene 稳定，日志各 9296 个已索引 Artifact；不计进程启动、Registry 首轮修复、最后等 import 后的核对时间为 ModelLoad 时长。两组各完成 4 Model、115 Draw；三份捕获的 dropped、overflow、覆盖和 faults 均为 0。单组一次，不锁频，不外推通用 FPS 或百分比。运行使用的两份夹具、输出和日志如下；C 是 A 的新进程取消，不是第三份相同状态的冷启动对照。

| 组 | 目录（在 `C:/Temp/sentwin-resource-audit/` 下） | 编辑器日志（`logs/`） |
| --- | --- | --- |
| A 只开四模型 | `resource-acceptance-profiler-admission-20261201-a` | `SenTwinEditor-20261201-170801.log` |
| B 混跑 | `resource-acceptance-profiler-admission-20261201-b` | `SenTwinEditor-20261201-170930.log` |
| C 上传中切 Scene | 同 A | `SenTwinEditor-20261201-171122.log` |

可离线重放指定组（新命名输出，不覆盖原证据）：`python -B tests/editor/analyze_profiler_acceptance.py <run-root> <new-summary.json> <baseline|mixed|cancel>`。`audit-derived-*.json` 由此生成；精确执行重叠只用拥有完整单段起止的 TaskId，另报告原 gate 帧边界。

### 并发和等待

| 指标（ms，除计数） | A | B |
| --- | ---: | ---: |
| 四个 ModelLoad TaskId 的队列等待（按请求顺序） | 31.43 / 19.28 / 70.73 / 130.96 | 1550.56 / 1547.41 / 1752.66 / 2130.63 |
| 四个 ModelLoad 实际执行墙钟（同序） | 2.84 / 62.99 / 1920.82 / 2628.82 | 2.56 / 75.15 / 1952.29 / 2918.15 |
| gate 同时执行峰值（帧边界） | 2 | 2 |
| gate 同时排队峰值（帧边界） | 0 | 7（类别各自最高 Model 2、Texture 4、Preview 1） |
| 四类捕获任务的实际执行区间并行峰值（含独立导入） | 2 | 3 |
| 等提交最老 Model 计划（帧边界） | 568.55 | 626.23 |

B 中实有 **6** 次磁盘 TextureDecode，最老起跑等待 1473.22 ms；PreviewCpu 记录 10 次：6 完成、3 预算拒绝、1 未启动即撤队，已启动任务中等待最长 3826.00 ms，CPU 完成等待（帧边界）最高 25.44 ms。日志有 Project 模型单元的排队/准备/GPU 路径；驱动还发起 Inspector 选择，未把所有 `PreviewCpu` 硬标为 Inspector 实际成功渲染。`audit-derived-mixed.json` 的 overlap 按完整区间计：Import+两 Texture 合计 1625.29 ms；Import+Model+Texture 77.72 ms；Import+Preview+Texture 135.94 ms；Import+Model+Preview 599.80 ms。没有三类 gate Worker 同时运行的假结论。Registry 也有独立区间，未计进该表的四类峰值；环境卷积及 C# 不在此混跑。

主因定位至排队而非只看线程数量：同一单调时钟上，B Model TaskId 14/15 约在 134/144 ms 入列，初始两个槽由更早到达的 Texture 占据。第 5 个 Texture 完成于 1685.00 ms，首个 Model 起跑于 1685.05 ms；第 6 个 Texture 于 1911.15 ms 完成，后续 Model 16 于 1911.21 ms 启动。两类此处都按 Foreground 入 gate，同级维持先到顺序；已开始读不可抢占。B 的 Texture 完成后等接收为 3.83–13.48 ms，Model 完成后等 handoff 为 8.68–43.14 ms，均不同于 1.55 s 的 Worker 起跑等待。本组可证明**这个负载的前台模型被较早纹理读挤占**；不能分离独立导入对磁盘/CPU 的单独因果贡献，也不能推断需要加大总并发。独立导入的 TaskExecution 54.39 s；应用日志中 `AssimpParse=6653.08 ms`、`CpuConvert=37134.47 ms`、磁盘事务 9496.91 ms。它没有抢走 admission token，但在 gate 之外消耗执行资源。导入 `TaskCommit` 只记录 0.0068 ms 的结果接收，**不代表整个磁盘事务或之后的 Registry 发布仅耗时 0.0068 ms**。

### 尖峰是谁造成的

`pk.fbx`（同一 Model UUID `e93616e6-e41a-58d2-986b-d0272730dc84`）实际准备字节 **133,773,066**，每组均为一 Mesh、一次 slice：

| 时间（ms） | A | B |
| --- | ---: | ---: |
| CPU Ready 后等待 handoff (`ReadyToCommitWaitMs`) | 11.93 | 18.01 |
| handoff (`MainCommitMs`) | 0.93 | 5.87 |
| Mesh 准备 slice (`MODEL_COMMIT_SLICE`) | 449.80 | 486.92 |
| 最终完整实例发布 (`InstanceMs`) | 0.60 | 5.27 |
| 共享账本：最大原子步 / 最高单帧实际消费 | 449.798 / 451.076 | 486.919 / 493.274 |

两组都复现旧问题但用的是本次新计时。单 Mesh slice 自身就达到 450/487 ms，排除了这次主要由许多小结果同帧提交造成的解释；对照中最大等待发布的 Model 只有 1 份。账本的最高单步和最高单帧是各自高水位，不把不同帧的分项相加。这里的 ModelLoad `Completed` 在 handoff，不是 GPU resident 或第一次 draw；worker 解码、帧上 Mesh 准备和最终实例构造分别记录。尚未把单 Mesh 内部的打包/copy/驱动分配拆成统计结论。

### 取消后还在做什么

- **已撤队**：C 切 Scene 前有 2 条未进 gate 的 Model 意图，随后归静；不为其伪造 TaskId。B 另有 Preview TaskId 9 因 NoConsumers 在 `Queued` 撤队、没有 `Started`；从 CancelRequested 到终态约 0.0012 ms，是记录间隔，不是帧延迟。
- **仍执行**：C 当时 1 条 `Loading`。当次 ModelLoad TaskId 3 收到 CancelRequested 后 **26.14 ms**才到 Cancelled；gate 确认 1 次 running cancel。已开始文件/转换工作不会无条件瞬停。
- **等待提交**：C 切换点未碰到新的 CPU `ReadyToCommit`；上传计划中的 1 份已越过 handoff。当前重新构建的受控 AssetLoadJob、TextureResidencyManager、AssetPreviewService 测试覆盖已完成未发布/ReadyForGpu 失效、占用释放和最后 alias；不把受控样本冒充 C 的实测次数。
- **GPU 已提交、不可发布**：C 切换标记相对窗口起点记录 1 次实际批提交、5 个未完成 Mesh 票据、1 份发布计划、待录制请求为 0；日志随后显示该 Model 上传发布计划被 RuntimeDetached 取消、票据仍持目的资源。观察到 **41.59 ms** 到 Scene 首次归静；不是从 GPU 的精确硬件完成戳到释放，也不是要求清 Project warm cache。Texture/Model Preview 真实 Vulkan 回归也通过了提交后拒绝旧发布和 Fence 退休。

## 推荐的两条后续路径

1. **先拆 `VulkanRenderer::prepare_model_mesh` 的长原子段。** 先沿 `GpuMesh` 已有打包、复制、分配和 enqueue 边界分项取样，确认最大子段；把可分割 CPU 准备在既有 Owner/permit 下分片，保留 Vulkan 线程亲和、完整实例发布与已提交 ticket 退休。不提高共享帧预算去遮住 450 ms 尖峰。
2. **收敛 Model 前台在准入前的请求。** 先让 deferred 保留轻量的对象/作用域 ID，而不是每对象先复制全索引；用共享不可变代际快照或在接收槽位时按依赖提取，消除重复全表计数、补意图容量和最老年龄。用上述同机混跑再验证 Model 与普通预热纹理的优先级（保留已开始任务不可抢占、可见纹理/Inspector 及后台公平性）。不凭一次样本给所有导入改优先级，更不扩大总线程池。

暂保持 Texture/Preview 的现有 gate、完成回压和 GPU 退休，Registry 的单链/分片与发布，Environment 的明示触发/工作限制，C# 独立进程/代际，以及 Model Import 的编辑事务。Model Import 是本次唯一实跑的 gate 外资源负载；未测独立 Import-on/off、巨量模型队列、场景内真实 C# 编译和环境卷积压力。它们不是本轮新增 Executor 的依据，也不能宣称没有风险。

验证：本轮最新 Release `SenTwinEditor` 构建通过；重新构建并运行定向 Debug **10/10**（准入、提交账本、Model、Texture、Preview、Registry、Environment、C#，含两项真实 Vulkan Preview 夹具）；Vulkan Validation 0，另有既有两条 Steam Loader 环境消息。隔离 mixed 保护 23 个文件不变；baseline/cancel 与源夹具的 16 个保护文件 SHA256 相同。首次基线启动在写任何测量前被用户目录隔离规则拒绝，修正为同级隔离目录后重跑；该次失败不纳入证据。未要求人工验收、未暂存、未提交。

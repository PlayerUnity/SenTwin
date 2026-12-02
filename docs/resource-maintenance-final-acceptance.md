# SenTwin 删除/切 Scene/启动最终验收

最新[Preview最终验收](model-preview-final-acceptance.md)已完成预算/失败/取消及六组Release对照；虽然稳态无预览重准备，空目录删除后仍有约0.90ms宿主CPU变化，主要落在已测EditorUi，具体原因待定位。原工业空Scene/FPS问题不关闭；下文为较早31 Mesh夹具的历史结果。

后续用户工业模型反馈暴露31 Mesh夹具未覆盖的大模型Preview准入缺口；其复核、修复、明确拒绝策略及最终回归见[预览预算交付](model-preview-budget.md)。本文保留原轮次的实测范围，不据此宣称所有工业工程空Scene性能问题已解决。

2026-11-01。此轮以验证、隔离夹具和记录为主，不更改材质、光照、Chunk/LOD/Meshlet/Hi-Z 策略或主渲染效果。
保留全部用户工作区修改，不暂存、不提交；不在用户原 Scene 删除或保存测试操作。

## 已确认根因与修复边界

历史 17935 Warm Mesh/空 Scene 的证据与修复前工作计数见 [原基线](model-resource-maintenance-baseline.md)。
Mesh 统计/upload_complete、预算内字节汇总及 Texture 清引用/Pending/统计的历史全遍历已分别处理；
当前增量计数、64 项轮转、16 项退休/Ready、300 帧冷却与 4096 Texture 元数据软上限详见 [Mesh](mesh-cache-maintenance.md)、[Texture](texture-runtime-maintenance.md)。
这些是分阶段检查上限，不是整个帧只有64次访问；UUID 索引查询仍有树查询成本，显式诊断仍可全扫。
原 Registry v1 只缓存依赖，启动仍两遍 Artifact 身份读取并保存；现在同一 v2 Registry 缓存三种索引，先加载，首帧后分片核对，变化才保存。
旧/缺失/损坏/根路径或平台不匹配索引才完整恢复；外部变化逐文件指纹及32项轮转审计发现，实际读取器仍验证文件。见 [启动交付](registry-startup-maintenance.md)。

本轮真实驱动额外发现：上传途中切空 Scene 后，AssetJobs=0、QueueWaiting=0、IncompleteTickets=0、ModelPlans=1，持续约120秒不能退出 Loading。
取消计划仍使用 `GpuMesh::upload_complete()` 等待全部 Chunk Resident；冷缓存 Chunk 非驻留导致永远不满足，虽然已经没有真实上传。
最小修正仅在 `process_model_uploads` 收尾中：已取消/过期计划不再等待驻留，失败计划也不被“未完全驻留”永久阻挡；释放计划/owner，仍由原 Ticket/typed parent lease 保留上传目标至真实完成。
过期请求报告 Cancelled，真实上传错误仍 Failed；没有伪造完成、增加等待、清缓存或改变正常模型的上传/LOD 决策。

Scene 只拥有对象/Proxy/需求与提交权限；Undo 快照只持作者数据和身份。Project 缓存可留在空 Scene，包括 Warm GPU 字节，不能据此判定泄漏。
GPU 在途由原帧槽、Fence、Ticket、shared lease 与延迟退休保护。页池 used/allocated、Mesh 估算/真实 allocation 记录、Texture payload 字节不能混作驱动显存。

## 隔离夹具与可重复运行

`SenTwinResourceAcceptanceFixture` 只接受 workspace build 下**全新** `resource-acceptance-*` 目录，四个已有来源必须有 `.meta`。
复制源身份并断言 source UUID 不变，使用原 importer/transaction 发布隔离 Artifact，创建 EmptyA/EmptyB `.scene` 与 v2 Registry。
本次 `build/sentwin/resource-acceptance-final-v2/Acceptance.project`，A=Triangle.obj（1 Mesh）、B=woman.fbx（3）、C=AK117.fbx（26）、D=pk.fbx（1），共31 Mesh，含真实导入几何与纹理。
来源为已有测试资产/临时基线资产，不操作用户场景；原来源路径仅作为构建 provenance，运行从隔离 Assets/Library 解析。

首次尝试在复制路径直接 Reimport 检出已有 Material/SubMesh/Chunk UUID 重映射不一致。未改导入器/材质来绕过验证；后续从原来源**只读**生成以保留其确定性 Artifact UUID，再向隔离目录提交。
这不是“迁移路径 Reimport 已通过”的证据，该问题单列为已有边界。原源及 `.meta` 的SHA256与空 Scene 哈希用于检查无意改写。

Editor 中的 `ResourceMaintenanceAcceptance` 是显式测试驱动，不是运行时资源服务：

- 只有 `SENTWIN_RESOURCE_ACCEPTANCE=<本工程/ResourceAcceptance.json>`、正确 Project UUID、允许测试变更标记、canonical build 路径及 PERF_BASELINE 同时满足才启用；拒绝用户原工程/越界路径。
- 放入/删除/复制通过原 HierarchyController、命令栈与 Scene runtime queue；Undo/Redo 调原 Editor 历史；切 Scene 沿原 Scene load/bind，Renderer 不重建。
- `full`：初始空 Scene → A/B/C/D 各加载到实际 Model draw 后删除/退休 → 空 B → Delete/Undo/Redo → 共享 Duplicate/先删一个/再删剩余 → 实际 GPU 票据未终结时切空 A → 收敛关闭。`upload-close` 在另一个新进程中制造真实未终结票据后关闭，不强制淘汰Warm资源制造测试前提。
- 关闭选择在内存丢弃本次测试脏状态，等价 Don't Save，不调用 Scene 保存；正常宿主 close/drain/Shutdown 继续执行。未自动点击脏场景弹窗，UI确认属于下方一次手动验收。
- `SENTWIN_RESOURCE_ACCEPTANCE_MODE=reopen` 重开同一工程测空 Scene；`SENTWIN_RESOURCE_ACCEPTANCE_PREVIEWS` 环境变量**存在**即启用 Project models 可见对照，否则仅导航 empty 目录，不永久关闭 Preview 服务。可见预览可保持模型热驻留，该对照测到共享实例结束；上传断点由前两种非预览流程独立覆盖。

空 Scene 的原背景/网格可能仍有总 DrawCalls=1。断言归零的是 **ModelDrawCalls、Model/绑定Proxy和Scene/Pending/Preload Chunk Demand**，不删除原效果来得到假零。
对每个合格空 Scene 帧断言 Mesh 历史统计/上传轮询为0、维护各项不超原上限，要求真实 jobs/tickets/cleanup 收敛；边界时显式重算 Mesh accounting 并比对 PagePool used。
CPU Asset Cache 的旧统计/预算仍有扫描代码，本轮不扩展算法；现代 container 绘制夹具观察值与 legacy/大量历史 CPU 项的未测边界必须分别报告。

## 计时口径

使用原 FrameDiagnostics/GPU timestamp，按驱动记录的 frame_ids 与完整 CPU Frame/GPU query 关联。
初始与删除后保持同一进程/窗口/布局/固定相机、Scene/Game成像区域；Resize/Loading及Registry核对帧不作为合格测量帧，排除数公开记录。
项目可见 Preview 与 Scene 分列服务状态和 GPU Preview pass，不把缩略图请求当成 Scene demand；Preview失败/排队不能藏成稳定零工作。
GPU Model 为 inclusive，不能再与其 Cull/Geometry 子阶段相加。GPU query 不可用记未测，不用 CPU wait 冒充 GPU 时间。
`analyze_resource_acceptance.py <trace.log>` 只做离线关联/分位数和错误归类，不在采样期间反复扫描日志。
Debug 用于正确性/Validation；Release 优化构建用于性能，两者不混用 FPS。冷进程不等于 OS 冷缓存，驱动/进程预热、编译负载及测试读取污染均单列。

## 本轮结果

### 自动流程、构建与 Validation

- Debug完整流程：`resource-acceptance-final-v2/logs/SenTwinEditor-20261101-110045.log`，9组空Scene测量，CPU/GPU均无缺失。上传切换发生在105个Mesh票据、18个排队上传尚未终结时，随后归零并正常关闭。
- Debug新进程上传关闭：`SenTwinEditor-20261101-165121.log`，168个Mesh票据、167个排队上传；再推进一次真实队列处理后请求关闭，退出码0，原Shutdown barrier成功、ModelTickets/QueuedRequests/PreviewOwners均0。
- Release最终完整流程：`SenTwinEditor-20261101-165617.log`，上传切换时210个Mesh票据、8个排队上传；9组数据完整，全部断言通过、退出码0。
- Release重开：`SenTwinEditor-20261101-165152.log`；预览可见最终对照：`SenTwinEditor-20261101-165516.log`，8组完整数据、退出码0。所有成功轮次无本轮Error/VUID。
- 上述Debug真实Editor日志明确启用`VK_LAYER_KHRONOS_validation`，无VUID/Validation错误；不是只通过编译。相关真实Vulkan Texture维护夹具也通过：ValidationErrors=0，缺失Steam Layer JSON的2条Loader环境错误单列，不计作验证层错误，也不隐藏。
- 28/28相关Debug CTest通过，43.81秒、0跳过；最终驱动调整后重跑27项28.38秒及TextureResidency单项均通过。包含Scene/Project生命周期、共享引用/删除/恢复、异步加载、Registry外部变化/恢复、Mesh/Chunk/Texture/页池/上传关闭、Preview及Native/Managed ABI。
- Release `SenTwinResourceMaintenanceBaselineTests`通过，0.29秒（工作计数正确性，不冒充GPU性能）。Editor/Player Debug、`SenTwinManagedDistribution`、Release Editor/基线目标构建完成；托管构建0警告/0错误。此轮不改变ABI或脚本接口。
- 构建/测试证据在`build/sentwin/resource-acceptance-{final-delivery-debug,final-delivery-release,final-ctest,delivery-ctest,delivery-texture-ctest,release-ctest}.log`；离线逐阶段摘要在`resource-acceptance-runs/{debug5,upload-close,reopen,release-final,preview-final}.summary.json`。路径均相对workspace build/sentwin。

### Release同进程初始/删除后对比

NVIDIA GeForce RTX 3060 Laptop GPU，framebuffer 2560×1494，DPI=1.5，Scene=1280×720、Game=2545×1339；固定相机(0,2,8)/yaw0/pitch-0.15。
每组layout数据相同，Registry/加载/退休队列已安静，无Resize/Loading样本，以下各组跳过0帧，CPU/GPU样本缺失均0。
独立进程、OS缓存已热；没有刷磁盘缓存，编译/CTest/importer工作均完成后才采样。MSBuild仍保留node-reuse进程，不宣称系统后台完全清空。窗口、日志插桩及正常后台应用仍带来噪声。
HostFrame包含宿主CPU帧/提交呈现/等待等，不是纯Scene CPU成本；GPU由原timestamp测量，不用FPS反推。单位ms，`p50 / p95`：

| 阶段 | 合格帧 | Host CPU | GPU总计 | Texture维护 | Upload维护 | Resource清理 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 初始空A | 300 | 1.2711 / 1.6798 | 0.2748 / 0.2807 | 0.0011 / 0.0018 | 0.0016 / 0.0024 | 0.0006 / 0.0011 |
| A/B/C/D删除后 | 180 | 1.1779 / 1.5207 | 0.2465 / 0.2477 | 0.0013 / 0.0019 | 0.0014 / 0.0022 | 0.0006 / 0.0008 |
| 切空B | 300 | 1.1654 / 1.5850 | 0.2468 / 0.2481 | 0.0010 / 0.0014 | 0.0014 / 0.0020 | 0.0006 / 0.0008 |
| Undo/Redo/共享实例再删 | 300 | 1.1921 / 1.5965 | 0.2465 / 0.2476 | 0.0010 / 0.0014 | 0.0014 / 0.0020 | 0.0006 / 0.0008 |
| 上传中切空A后 | 180 | 1.1701 / 1.5938 | 0.2366 / 0.2383 | 0.0010 / 0.0014 | 0.0014 / 0.0020 | 0.0006 / 0.0008 |

初始/四轮删除后的Mesh统计p50均0.0002ms；预算维护0.0000→0.0001ms、退休0.0004→0.0003ms，Texture历史0.0002→0.0002ms、统计0.0001→0.0001ms。
这是同一修复后版本的稳态对比，不是修改前后工业工程性能A/B；微秒级分项受计时精度/插桩影响，不宣称变快百分比或所有场景无退化。

所有空Scene测量：Scene models/bound models/Instance owner/ModelDrawCalls/Scene、Pending、Preload Chunk Demand均0；实际jobs/plans/tickets/queue/cleanup收敛。
Mesh缓存0→1→4→30→31，Texture GPU entries6→75；MeshStatistics每帧最多3次，但历史访问、upload_complete与Chunk轮询均0。
CPU Cache统计/预算访问0；Mesh预算访问0；Texture reset/statistics/update/ready/budget/upload/retirement访问0，Descriptor访问最多4（上限64）。
各有限维护上限在原基线压力测试1024 Mesh/2048 Texture及本轮真实驱动断言，不单凭31 Mesh推论任意规模。
显式边界`debug_validate`全部通过、PagePool used等于Mesh实际allocation记录；这些全扫不在合格frame_ids中。
删除后Mesh记录分配0；Texture payload保留212533260bytes，页池保留容量234881024bytes。上传中切换后仍可Warm保留98428050bytes Mesh分配（无Scene demand、无Pending），这不是要求强制归零的泄漏证据。
Texture payload/页池容量/实际驱动显存不同，不能相加冒充显存统计。

### Project可见预览对照

独立Release进程、相同layout/相机、先等缩略图准备结束再测：4个Preview cache entries/4个Preview owners、failed/queued/preparing/inflight均0；Scene需求仍0。
初始/四轮删除/切空B/共享再删的Host p50分别1.2785/1.2718/1.2387/1.2894ms，GPU p50分别0.2812/0.2581/0.2581/0.2586ms。
稳态Preview GPU pass p50约0.000096ms、PreviewStatistics CPU p50=0.0002ms（空pass计时噪声，非缩略图生成性能）。
共享再删阶段Host最大8.8876ms，但p95=1.7531ms，未隐藏该离群帧；未做后台应用/系统调度归因。
这里只验证可见预览准备后能安静、不持续失败重试，**未测滚动新目录时的Preview生成峰值或工业模型预览性能**。

### 启动与外部变化

同一Fixture v2索引日志Sources=2、Artifacts=105；这里Sources指源资产索引行，不等于4个Model来源/77个Texture文件总数，模型sidecar所有权/Artifact身份与依赖指纹仍分开。
最终Release full新进程：Registry Load=3.1222ms、恢复身份/依赖=0、Save=0；AssetManager→首次可交互呈现188.2091ms，外部进程启动→Hub Ready903.754ms。
首帧后Checked=127（含目录/忽略文件，非127个资产）、Source/Meta/IdentityParsed=0、DependenciesRebuilt=0；快照CPU累计0.3443ms、worker索引加载3.136ms、文件核对2.3274ms、修复阶段34.6072ms（含主动让出，不是34ms主线程阻塞），SaveRequested=false。
关闭重开：Load=2.9036ms，AssetManager→Interactive194.8063ms，外部Ready823.3959ms；首帧后FileCheck2.4873ms、Repair34.5584ms，解析/重建/保存均0。
此前512小Artifact旧/新Debug对照、逐文件访问数见[启动交付记录](registry-startup-maintenance.md)，不将其与本轮Release不同夹具混算收益。
本轮`RegistryStartupTests`再次覆盖新增、删除、移动、损坏、v1/缺失、同mtime审计、异常sidecar、请求中核对、取消/Project token与Player只读；资源读取仍验证文件，不把索引当存在性保证。

### 保留失败与未测边界

中途总DrawCalls误断言、取消计划卡住、Warm资源无法制造上传断点、预览可见时等待上传断点超时均保留日志，不计通过；最终按实际前提分离用例后通过。
一轮测试窗口最小化卡在既有零extent等待，使用computer-use技能只恢复隔离窗口后正常退出，该轮不作性能样本。
未执行：17935 Mesh真实工业工程重放、OS冷缓存、长时间/多Project压力、不同显卡与磁盘、Player真实窗口重复模型删除性能、NTFS ACL/磁盘写满/断电专项。
Player本轮是构建和相关逻辑/发布回归，不冒充真实Player帧测量。legacy CPU Asset Cache有历史扫描代码，此夹具container路径访问0，不能覆盖大量legacy CPU条目。
移位源Reimport的Material/SubMesh/Chunk UUID问题未修；不为本轮验收改材质/导入算法。
8个原source/meta SHA256和两个空Scene SHA256在最终运行后均与运行前相同，模型source UUID未变；未批量删除或保存用户原Scene，未删除源资产或清Library。
自动流程不代替脏状态弹窗和用户集中手动验收；当前状态是**自动验证完成，等待下方一次手动反馈**。

## 一次集中手动验收（完成自动验证后再执行）

使用上述隔离工程，先取消 RESOURCE_ACCEPTANCE/PERF/FRAME_SAMPLES 测试环境变量；不要打开原用户工程测试。

1. 打开 EmptyA，保持窗口、Scene/Game布局、相机不变，等后台任务安静；记一次基线并确认 Project 当前目录/可见预览。
2. models 目录依次将 Triangle、woman、AK117、pk 放入，等画面可用后删除；每次只看模型/加载任务是否消失，不以显存立即下降为条件。
3. 切 EmptyB；放一个模型、Delete→Undo→Redo，再放两个共享实例，先删一个，确认另一个仍正常，再删除剩余。
4. 正在加载/上传大一点模型时切空 Scene；再做一次上传中关闭工程，脏状态选择**不保存**。重开确认仍是空 Scene、源资源/UUID未变。
5. 同一固定空 Scene 下，让 Project models 预览可见一次，再切回 empty 目录，观察后台任务能安静、不无休止重试；不要把可见预览成本记作 Scene 退化。
6. 集中反馈：完成的步骤、首个异常阶段、日志路径、卡住的任务/计数、必要时截图。未亲自执行的项标未执行，一次反馈即可。

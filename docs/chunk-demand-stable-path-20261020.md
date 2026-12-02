# Chunk Demand 稳定命中路径优化

日期：2026-10-20。范围为 `VulkanVisibilitySystem::update` 的需求源/工作集准备，不改变导入、可见性判定、LOD 选择、预算规则或 GPU 退休。

## 已确认的原始重复工作

第一阶段 Release 单 View sx1 静止样本中，DemandSourceVisit=7161/frame、候选复制=0、GeometryEvaluate（原计数名 DemandPriorityEvaluate）=0、WorkingSetReuse=1。说明之前已有几何命中，但命中之前仍扫描模型节点、所有 Mesh 绑定、Chunk bounds 和 LOD 描述构造全局 Key。命中后再次走节点/绑定循环，重复查找 Mesh offset、准备几何输入，再从几何缓存取值。

每帧还重置 7193 个 Candidate 的动态合并字段，重做优先级历史、排序、Residency、安全 Range 检查与预算。后几项不能因成员稳定而全部跳过：加载年龄和历史随帧变化，上传/失败状态也会改变。

## 修改与依赖

- 继续扩展现有 DemandCacheEntry 和 ChunkPriorityGeometryCache，不建另一套 Residency 系统。以 GameObjectId 保存每实例的绑定索引、几何结果和 Candidate 索引；不保存 Scene/ModelInstance 裸指针，也不额外持有 GPU shared_ptr。
- 每帧只按实例数量检查稳定版本；RenderProxy 已提取的 resource_binding_version 与 source mesh signature 用于成员身份，已提取的 source_update_generation 用于该实例几何，不使用整个 Scene generation。不把尚未提取的新 live 版本贴到旧 proxy 数据上。
- 相机/viewport key 覆盖启用状态、两个 View 的矩阵/位置/速度/尺寸和优先级视图参数。相机移动只重新求值几何，不发现模型拓扑或重新创建资源身份。
- 每个已知绑定保留 Candidate offset、LOD 误差输入和带版本的世界 Bounds；相机变化不再逐 Mesh 构造 offset 查询字符串或重新分配 LOD 误差数组。父对象/实例 pose 版本变化才刷新该实例的 Bounds 输入。
- 普通单实例 Transform/Bounds 改变，仅更新该实例的几何贡献；未改变实例继续命中。历史、Selection 和初始完整轮廓要求仍按原 source 顺序逐帧合并，避免冻结或改变共享 Mesh 优先级语义。
- 活动成员变化仍需重新核对成员并合并共享 Chunk，但保留未变化 Mesh 的 Candidate 槽位；删除释放对应弱引用/值数据，空闲范围合并并回收尾部。不同 GPU resource_identity 不再因 UUID 相同而别名，多个实例引用同一 GPU Mesh 仍共享需求/预算。
- 只有几何失效或槽位实际重新映射，才重写该实例的贡献向量。成员增删时仍有一次全局共享成员核对/历史保留扫描，不声称所有成员变化都已实现纯 O(delta)；普通 Transform、相机变化不走这条核对路径。
- GPU Mesh 的 Chunk/LOD 描述通过 upload/destroy 以及 staged outline → full-detail promotion 建立/替换，公开 chunks() 为 const。复用 resource_identity，并补 topology_epoch 通知描述的初始化/销毁/原地 LOD 升级；包括原来为空、后来上传的绑定。普通上传完成、单纯驻留或 Range 变化不推进这个拓扑事件。promotion 不替换资源身份、不改退休流程；通知触发的稀有核验才哈希 LOD level/error 描述。只清除实际改变实例的几何，不能声称所有通知都已做到 O(受影响实例)。
- Residency 轮询可能恰好发布完整 LOD，随后读取当前 Chunk 字节数参与预算，不能继续使用最初 outline 的字节估计。
- RenderProxy 增加源绑定版本核对，防止 Scene 正常重新提取时保留旧绑定。调用方修改成员仍须使用既有绑定通知和 Scene 生命周期，不支持绕过通知直接修改并期待缓存自行推断。
- Residency、预算、恢复任务继续每帧执行；GPU budget 或资源上传/失效不会被稳定几何缓存屏蔽。不修改 InFlight/Fence/Timeline/延迟退休路径。
- Scene extraction_scope 只作生命周期身份，切换后清理 source/cache/history。无可靠 Scene scope 的临时调用不启用几何稳定捷径。

## 计数口径

低频 Trace 沿用 FrameDiagnostics，不向 Console 逐帧输出：

- DemandSourceVisit：实际扫描的源 Mesh 绑定；稳定命中不扫描。
- DemandSourceRebuild/Reuse：每实例绑定描述重建/复用。
- DemandWorkingSetRebuild/Reuse：成员工作集核对/复用；重建核对不代表所有 Mesh Candidate 都重建。
- DemandPriorityEvaluate：既有几何求值计数，即本需求的 Geometry Evaluate，保留原名方便与基线对照。
- DemandCandidateReset：动态 distance/priority/visible/selected/initial-coverage 等合并字段重置，不是成员或几何重建。仍逐帧执行，不伪报为零。
- 原有 Residency/Restore/Sort/GeometryHit/Miss 等继续保留。

## 验证记录

### 构建与自动测试

- [最终 Debug 构建](/E:/Dev/SenTwin/build/demand-stable-final-build.log)：SenTwinEditor、集成测试及受 GpuMesh 变更影响的测试目标成功。最终 Editor SHA256：`3528356D8F41764F4D5920A9FDF95C6EF078A8000E071C0AF1BE35A56BFE28EA`。
- [相关 CTest](/E:/Dev/SenTwin/build/demand-stable-final-ctest.log)：11/11 通过。包含 WorkingSet、DemandSet、PriorityCalculator、ModelInstance/RenderProxy、InitialCoverage、Residency、引用、FrameDiagnostics、GpuMesh 和 Meshlet。
- [新增集成测试输出](/E:/Dev/SenTwin/build/demand-working-set-final-test.log)。它使用现有 GpuUploadQueue/VulkanBufferPagePool 测试后端，调用真正的 VulkanVisibilitySystem::update，不是 GPU 显示证明。
- 覆盖静止、一般 Scene generation 不失效、相机/速度/Viewport、单实例 Transform、Active 切换、多实例共享、双 View、同 UUID 不同资源、绑定替换、删除/恢复、Scene scope 切换、原地元数据替换、上传完成，以及 outline → full LOD 发布后重新求值并恢复命中。还验证 live 版本先变、proxy 延后提取的边界。
- 二实例各含一个 Chunk 且共享一个 GPU Mesh：静止 SourceVisit=0、GeometryEvaluate=0、ResidencyChecks=1；只改一个实例 Transform 时 GeometryEvaluate=1；相机变化时 GeometryEvaluate=2，成员集不重建。
- 分阶段测试使用 33 个连续合法 Chunk 触发真实 staged upload 代码，完成后资源身份不变、metadata 通知变化、GeometryEvaluate=33，然后下一稳定帧回到 SourceVisit=0 / GeometryEvaluate=0。最初测试夹具的 Chunk 范围不连续导致 setup 失败，修正为合法连续范围后通过；没有绕开资源校验。

### 真实 sx1 工作量对比

沿用第一阶段独立项目、1280×720 单 Scene View、同一资产/初始相机；本轮是 Debug+Validation 短测，不是 Release A/B。保持不改原 Demo、不保存测试 Scene。实际观察到 sx1 全景；移动为既有确定路线，不是手动鼠标操作验收。

| 每宿主帧计数 | 第一阶段静止 | 本轮静止 | 第一阶段移动 | 本轮移动 |
| --- | ---: | ---: | ---: | ---: |
| DemandSourceVisit | 7161 | **0** | 7161 | **0** |
| Geometry Evaluate / DemandPriorityEvaluate | 0 | 0 | 7193 | 7193 |
| Working Set Rebuild | 未单列（DemandMiss=0） | 0 | 未单列（DemandMiss=0） | 0 |
| Working Set Reuse | 1 | 1 | 1 | 1 |
| Candidate 动态 Reset | 未单列 | 7193 | 未单列 | 7193 |
| Residency Checks / Range Checks | 7193 / 35965 | 7193 / 35965 | 7193 / 35965 | 7193 / 35965 |
| 引用重建 | 0 | 0 | 0 | 0 |
| 模型 Draw API 调用 | 1990 | 1990 | 1990 | 1990 |

减少的是全绑定发现/Key 准备及静态输入反复构造，不是把必要几何求值、动态优先级、GPU 安全检查或 Draw 隐去。旧 Reset 没有计数，不能伪造它的实测值；源码原来同样逐帧遍历全部候选重置动态字段。

证据与样本边界：

- [静止原始日志](/E:/Dev/SenTwin/build/model-measurement-20261019/Measurements/Debug-sx1-20261020-090211/trace.log)，[短测摘要](/E:/Dev/SenTwin/build/demand-static-short-summary.json)：排除 Loading/Resize，预热 5 秒后取三个约 10 秒窗口，CPU N=37/36/37；完整计数块各覆盖 19 帧，SourceVisit 均 0。
- [移动原始日志](/E:/Dev/SenTwin/build/model-measurement-20261019/Measurements/Debug-sx1-moving-20261020-090600/trace.log)，[短测摘要](/E:/Dev/SenTwin/build/demand-moving-short-summary.json)：预热 3 秒后两个约 10 秒窗口，CPU N=18/18，完整计数块覆盖 10/9 帧；SourceVisit=0、GeometryEvaluate=7193。
- 缓存 LOD 输入及快照版本修正后的 [再次移动日志](/E:/Dev/SenTwin/build/model-measurement-20261019/Measurements/Debug-sx1-moving-20261020-091456/trace.log)：09:16:40/45/48 三个 Context=13 计数块分别 9/9/6 帧，SourceVisit=0、GeometryEvaluate=7193、WorkingSetRebuild=0、Draw=1990。最早的短窗口混入开始移动前一帧，不能把混合均值当作持续移动的求值数。
- 以上测试启用 KHRONOS Validation，无 error/VUID，正常 GPU barrier Result=0 和关闭。最后补入的 staged promotion 通知/预算字节读取由最终集成测试验证，**没有再次执行最终二进制的真实 GPU staged-upgrade 验收**；不把 CPU 测试后端说成 GPU 验收。

### 限制与剩余工作

本轮不提供 Release FPS 提升比例：Debug/Validation、短窗口及后台游戏/其他程序与第一阶段条件不同；未运行新的 Release 构建/长测。最终 CTest 和 Debug 构建已完成，测试 Editor 全部正常关闭，原项目未改。

仍存在逐 Chunk 的动态合并、历史、排序、Residency/Range 校验与预算准备。成员增删仍有全局共享核对；原地描述事件仍有保守绑定/LOD 描述验证。没有删除安全检查，也没有声称整个 Demand 阶段已是 O(变化量)。Active/Transform/多实例的操作正确性主要由集成测试覆盖，未另外进行完整真实鼠标 UI 验收。

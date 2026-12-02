# SenTwin 阴影 Caster 与静态复用复核

2026-12-01。以当前工作区源码和本轮运行数据为准。[CPU 优化历史](shadow-correctness-cpu-audit.md)、[方向光 Alpha Mask 交付](directional-shadow-alpha-mask.md)和[三灯交付](local-shadow-final-acceptance.md)仅用于定位与区分历史状态。不改阴影算法、资源策略、资产或用户场景。

## 源码复核

| 项目 | 当前实际行为 |
| --- | --- |
| 三灯候选共享 | `VulkanRenderer::record_command_buffer` 从最终 `render_scene_data()` 借用同一份 `ShadowGeometrySnapshot`，顺序交给 Directional、Spot、Point，再向 Scene/Game 写各自的接收映射。有效阴影首次取候选才准备；快照销毁在该轮录制内。一次 Collector 源枚举不等于只有一次读源：还各有准备驻留状态、建立查找表的访问。 |
| 当前几何 | `SpotShadowGeometry.cpp` 观察当前已发布的 GPU 绑定和合法驻留 Chunk，选择当前可用的保守低细节表示。Collector 用世界 Bounds，普通 Mesh、Model 当前范围及 Chunk 都不依赖主相机可见列表。拒绝未就绪输入；不触发同步加载，也不强制驻留全部 LOD0。 |
| Point 命中 | `VulkanPointShadowSystem::record` 先核对灯及 scope/lifetime/owner/slot/资源代际、六面投影和目标，再遍历当前候选一次。用保守影响盒排除无关项；对盒内项核对成员、Bounds、Transform、几何 identity/content、LOD、buffer/range、双面及 Mask 的 Alpha/Cutoff/UV/贴图代际与就绪性。候选依赖相等时在六面筛选**之前**返回，复用整组六面。 |
| Point 未命中 | 仍先建立当前影响范围依赖；随后六面独立筛选，生成各面精确依赖。若仅保守集合变化而各面依赖相同仍可复用；否则完整六面才发布，不沿用旧投影面。相机本身不入深度键；相机造成实际几何/驻留变化则不能按纯相机移动理解。 |
| Spot 余项 | 每个入选 Spot 独立用同一份候选 Bounds 做一次视锥筛选，再录制自己的深度面。相同候选的当前几何绑定、材质解析、Alpha Descriptor/就绪查询按 Caster key 缓存在该录制内，不按 Spot/Point 面重复。筛选、查缓存、复制各面 draw 输入及录制仍按面发生。 |
| 方向光 Mask | 方向光走同一几何解析。普通 Mesh 取当前 `MaterialRef`，导入 Model/Chunk 用 `ModelInstance::material(node, mesh, submesh, fallback)`，对象槽覆盖优先。Mask 与正式材质共用 `material_alpha.glsl`：BaseColor alpha × 贴图 alpha，严格小于 Cutoff 丢弃，使用相同 UV0/UV1 与 UV Transform。Opaque 保留顶点专用快速路径，Blend 不投影；所需 Alpha 缺失/未就绪时安全清图，不采旧纹理。方向光仍依赖实际视图（Editor 合并可用 Scene/Game 相机，Player 用 Game 相机）。 |

## 测量协议与计数

- 使用现有真实 Vulkan `SenTwinEnvironmentSessionValidationTests`，调用生产 Collector、三个阴影系统、纹理系统及 Timestamp Query。使用独立临时工程，不打开、保存或修改作者场景。夹具不是完整 Editor/Player 帧：无接收 pass、UI、Present；每次提交等待仅属于测试，排除在 CPU 录制计时外。
- 两个样本采用同一 Release 配置：512×512 离屏目标，方向图 1024、Spot/Point 每面 512，局部预算保持 4 Spot + 1 Point / 10 面。混合组为 1 Directional + 4 Spot + 1 Point。各组 40 次预热、200 个样本，详细诊断开启，Validation 仅用于单独的 Debug 正确性运行。
- 相机基准位置 (0,0,8)，FOV 60°；纯相机组沿 X 交替 ±0.05；动灯组局部灯沿 X 交替 ±0.05、方向光绕 Y 交替 ±0.05 rad；Caster 组沿 Y 交替 ±0.05。其余条件固定。所有组在几何就绪后采样，不在采样中推进流式 LOD；没有把相机组当作流式相机遍历测试。
- CPU“收集”是逐帧合计互不重叠的 `ShadowCasterCollect`、`ShadowGeometryPrepare`、`ShadowDrawResolve`、`PointShadowCompare` 独占耗时，再计算 P50/P95；“录制总量”另含投影、协调、实际录制，不含资源仲裁、帧末快照析构、测试 Fence 和输出。分项及 Max 见原始日志，不相加分位数。
- GPU 记录同队列提交包络和各类型/灯/面的实际 Query。类型包络为首尾时间戳，非每面耗时之和。方向关闭时仍有实际 clear-only（不是 Caster 重绘）；未执行的 Spot/Point 为 N/A。
- 使用原 FrameDiagnostics 固定计数；本轮只增加详细模式下的当前材质解析、材质绑定、几何就绪和实际 Alpha 贴图就绪四项，不另建诊断权威。驻留准备遍历使用原 `ShadowPreparationChunkVisit`，后续 `ShadowResidencyVisit` 是消费观察结果，不假称再次查询 GPU。一个几何就绪查询指一项候选解析分支，不是内部 page probe 数；材质绑定和 Alpha 查询不加总为独立对象。Point 候选访问数与生成的精确依赖项数分别计数，后者不代表逐字段比较次数。

复现命令（仓库根目录，先完成构建再开始计时）：

```powershell
cmake --build build/sentwin --config Release --target SenTwinEnvironmentSessionValidationTests --parallel 6
& ./build/sentwin/Release/SenTwinEnvironmentSessionValidationTests.exe --shadow-audit
$fixture = 'build/sentwin/resource-acceptance-profiler-release-detail-20261119-r2/assets/dixing1029.fbx'
& ./build/sentwin/Release/SenTwinEnvironmentSessionValidationTests.exe --shadow-audit-industrial $fixture
cmake --build build/sentwin --config Debug --target SenTwinEnvironmentSessionValidationTests SenTwinShadowCasterCollectorTests --parallel 4
ctest --test-dir build/sentwin -C Debug -V -R '^(SenTwinShadowCasterCollectorTests|SenTwinShadowCandidateReuseValidationTests|SenTwinDirectionalShadowMask(Fallback)?ValidationTests|SenTwinPointShadow(Generation|Lighting|Fallback)ValidationTests|SenTwinLocalShadowAcceptanceTests)$'
```

## 本轮结果

设备 AMD Ryzen 7 5800H / NVIDIA GeForce RTX 3060 Laptop GPU，驱动 raw `2559737856`，graphics queue family 0，64 有效位、1 ns/tick。Release 测量二进制 SHA256 `A7A7BB6DCE87263EE383C7004C5A5A25796AD43817325BB213CE92F8BB8DEC6F`。未锁频，不承诺跨设备耗时；不拿旧版本日志计算百分比。

工业样本为隔离工程已有 `dixing1029.fbx`（68,480,992 B，SHA256 `AE99309203BA6500964B3C69DB2A7BE8C81EC1863B4DB7578CFD8DB14F20E50D`）。夹具只读源 FBX，用正式 Assimp importer、ModelInstance、RenderProxy 提取、GPU 上传及分页 Buffer，导入 7,729 节点、3,158 mesh/range、1,127,458 源三角形，观测到 3,179 个已就绪 Chunk（没有 staged outline mesh）。归一到最长边 4 世界单位、以 (0,0,-3) 为中心，尽量覆盖该模型的投影路径；保留原几何、材质槽和 Chunk，关闭纹理/骨骼/动画导入。该夹具有真实工业几何与碎片化特征，但不是生产场景、工业纹理负载，也不包括完整 LOD 调度或 Renderer 的视图发布/接收成本。

### 访问计数

下表为每帧（采样内最大值），四个光配置的有效组均只有 **1 次** `ShadowSnapshotBuilds` 与 **1 次** `ShadowCollectCalls`，无影对照为 0。Cube 每有效组的源访问为 24 Mesh + 24 查找表项；工业每有效组为 1 Model + 3,158 准备 Range + 3,179 驻留 Chunk 观察，Collector 另访问 6,316 Range（原两遍）/3,179 Bounds/3,179 驻留记录，建立 3,159 查找表项。不把上述各阶段访问相加称为唯一对象数。

`筛选` 列是「按面调用数 / 候选 Bounds 访问」，即实际 `ShadowGeometryCollectCalls / ShadowCandidateFilterVisit`；本夹具后者等于 `ShadowFrustumTests`。`Point 依赖` 是「影响范围访问 / 构造的依赖项」，动态组依赖项含后续六面精确依赖。`解析/绑定/就绪` 分别为当前材质解析、材质绑定请求、几何就绪查询；所有计时组的实际纹理 Alpha 就绪查询均为 0（性能输入无 Mask 贴图，真实含图 Alpha 对照独立跑）。

| 样本 | 灯光 / 动作 | 筛选 | Point 依赖 | 解析 / 绑定 / 就绪 |
| --- | --- | ---: | ---: | ---: |
| Cube | Directional，全部 | 1 / 24 | 0 / 0 | 24 / 0 / 24 |
| Cube | Spot，全部 | 1 / 24 | 0 / 0 | 4 / 4 / 4 |
| Cube | Point，静止/相机 | 0 / 0 | 24 / 24 | 24 / 24 / 24 |
| Cube | Point，动灯/Caster | 6 / 144 | 24 / 48 | 24 / 24 / 24 |
| Cube | 混合，静止/相机 | 5 / 120 | 24 / 24 | 24 / 24 / 24 |
| Cube | 混合，动灯/Caster | 11 / 264 | 24 / 48 | 24 / 24 / 24 |
| 工业 | Directional，全部 | 1 / 3,179 | 0 / 0 | 3,179 / 0 / 3,179 |
| 工业 | Spot，全部 | 1 / 3,179 | 0 / 0 | 3,179 / 3,179 / 3,179 |
| 工业 | Point，静止/相机 | 0 / 0 | 3,179 / 3,179 | 3,179 / 3,179 / 3,179 |
| 工业 | Point，动灯/Caster | 6 / 19,074 | 3,179 / 6,363 或 6,361 | 3,179 / 3,179 / 3,179 |
| 工业 | 混合，静止/相机 | 5 / 15,895 | 3,179 / 3,179 | 3,179 / 3,179 / 3,179 |
| 工业 | 混合，动灯/Caster | 11 / 34,969 | 3,179 / 6,363 或 6,361 | 3,179 / 3,179 / 3,179 |

仅 Point / 混合的静止和纯相机组，每帧 `PointShadowEarlyReuse=1`，逐面筛选只可能来自 Directional/Spot；动灯或 Caster 时为 0，Point 每帧都录制完整六面。各组采样内阴影图新增分配为 0。动态 Point 的实际 Draw 可多于唯一 Chunk 数：保守筛选允许跨面 Chunk 在多个面重叠，不将其算成重复源枚举。

### 24 个自有 Cube：Release 首测

时间单位 ms，均是 P50 / P95（每行 n=200）。Draw 为采样内总数峰值；重绘面按 Directional / Spot / Point 列出，不把关闭时方向 clear-only 算作 Caster 重绘。

| 灯光 | 动作 | CPU 收集 | CPU 录制总量 | 重绘面 D/S/P | Draw | GPU 阴影包络 | GPU Point 六面包络 |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 无影对照 | 静止 | N/A | 0.011 / 0.016 | 0/0/0 | 0 | 0.006 / 0.007 | N/A |
| Directional | 静止 | 0.045 / 0.061 | 0.078 / 0.105 | 1/0/0 | 1 | 0.011 / 0.012 | N/A |
| Directional | 仅动相机 | 0.045 / 0.059 | 0.077 / 0.102 | 1/0/0 | 1 | 0.012 / 0.012 | N/A |
| Directional | 动灯 | 0.045 / 0.060 | 0.077 / 0.106 | 1/0/0 | 1 | 0.012 / 0.013 | N/A |
| Directional | 动 Caster | 0.046 / 0.060 | 0.081 / 0.105 | 1/0/0 | 1 | 0.011 / 0.012 | N/A |
| Spot | 静止 | 0.026 / 0.036 | 0.064 / 0.086 | 0/1/0 | 1 | 0.013 / 0.014 | N/A |
| Spot | 仅动相机 | 0.027 / 0.034 | 0.064 / 0.083 | 0/1/0 | 1 | 0.013 / 0.014 | N/A |
| Spot | 动灯 | 0.025 / 0.034 | 0.058 / 0.082 | 0/1/0 | 1 | 0.013 / 0.014 | N/A |
| Spot | 动 Caster | 0.026 / 0.036 | 0.060 / 0.084 | 0/1/0 | 1 | 0.013 / 0.014 | N/A |
| Point | 静止 | 0.039 / 0.049 | 0.141 / 0.180 | 0/0/0 | 0 | 0.006 / 0.007 | N/A |
| Point | 仅动相机 | 0.038 / 0.051 | 0.139 / 0.188 | 0/0/0 | 0 | 0.006 / 0.007 | N/A |
| Point | 动灯 | 0.059 / 0.076 | 0.191 / 0.245 | 0/0/6 | 6 | 0.050 / 0.051 | 0.043 / 0.044 |
| Point | 动 Caster | 0.061 / 0.078 | 0.193 / 0.249 | 0/0/6 | 6 | 0.050 / 0.051 | 0.043 / 0.044 |
| 混合上限 | 静止 | 0.071 / 0.093 | 0.212 / 0.276 | 1/4/0 | 5 | 0.035 / 0.036 | N/A |
| 混合上限 | 仅动相机 | 0.077 / 0.096 | 0.227 / 0.283 | 1/4/0 | 5 | 0.035 / 0.036 | N/A |
| 混合上限 | 动灯 | 0.094 / 0.113 | 0.264 / 0.322 | 1/4/6 | 11 | 0.080 / 0.081 | 0.044 / 0.044 |
| 混合上限 | 动 Caster | 0.093 / 0.116 | 0.260 / 0.342 | 1/4/6 | 11 | 0.080 / 0.081 | 0.044 / 0.045 |

### 真实工业 FBX：Release 首测

时间单位 ms，均是 P50 / P95（每行 n=200）。Draw 为采样内总数峰值；重绘面按 Directional / Spot / Point 列出，不把关闭时方向 clear-only 算作 Caster 重绘。

| 灯光 | 动作 | CPU 收集 | CPU 录制总量 | 重绘面 D/S/P | Draw | GPU 阴影包络 | GPU Point 六面包络 |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 无影对照 | 静止 | N/A | 0.010 / 0.015 | 0/0/0 | 0 | 0.015 / 0.016 | N/A |
| Directional | 静止 | 24.130 / 27.146 | 31.385 / 34.989 | 1/0/0 | 3179 | 7.820 / 17.723 | N/A |
| Directional | 仅动相机 | 24.124 / 28.198 | 31.458 / 35.885 | 1/0/0 | 3179 | 7.774 / 16.611 | N/A |
| Directional | 动灯 | 23.963 / 26.502 | 31.110 / 34.056 | 1/0/0 | 3179 | 7.755 / 16.933 | N/A |
| Directional | 动 Caster | 23.935 / 26.446 | 30.971 / 33.742 | 1/0/0 | 3179 | 9.201 / 17.338 | N/A |
| Spot | 静止 | 25.325 / 28.194 | 39.433 / 42.642 | 0/1/0 | 3179 | 11.093 / 20.287 | N/A |
| Spot | 仅动相机 | 26.516 / 29.458 | 40.855 / 44.448 | 0/1/0 | 3179 | 11.157 / 19.107 | N/A |
| Spot | 动灯 | 24.996 / 27.670 | 38.854 / 41.709 | 0/1/0 | 3179 | 9.923 / 19.037 | N/A |
| Spot | 动 Caster | 24.700 / 27.874 | 38.704 / 42.547 | 0/1/0 | 3179 | 11.237 / 19.301 | N/A |
| Point | 静止 | 22.852 / 25.289 | 34.812 / 37.297 | 0/0/0 | 0 | 0.031 / 0.038 | N/A |
| Point | 仅动相机 | 23.033 / 25.206 | 34.947 / 37.261 | 0/0/0 | 0 | 0.031 / 0.038 | N/A |
| Point | 动灯 | 28.000 / 30.213 | 43.539 / 46.046 | 0/0/6 | 3184 | 16.937 / 20.687 | 16.908 / 20.656 |
| Point | 动 Caster | 28.694 / 30.379 | 44.428 / 46.558 | 0/0/6 | 3182 | 16.624 / 20.328 | 16.593 / 20.282 |
| 混合上限 | 静止 | 50.032 / 54.074 | 78.069 / 83.025 | 1/4/0 | 15895 | 24.047 / 28.395 | N/A |
| 混合上限 | 仅动相机 | 50.521 / 59.707 | 78.596 / 91.685 | 1/4/0 | 15895 | 24.137 / 28.309 | N/A |
| 混合上限 | 动灯 | 61.157 / 80.347 | 95.608 / 131.165 | 1/4/6 | 19079 | 2.978 / 4.297 | 0.548 / 1.050 |
| 混合上限 | 动 Caster | 62.036 / 77.527 | 97.716 / 128.691 | 1/4/6 | 19077 | 2.978 / 4.176 | 0.542 / 1.002 |

### 同二进制复测

两种样本各另启一次进程，完整重跑各 20 组（四灯配置加无影对照，各四种动作）；首测和复测的全部每组计数最大值一致。部分结果如下，完整记录见原始日志：

| 组 | CPU 收集首测 → 复测（P50 / P95 ms） | GPU 阴影包络首测 → 复测（P50 / P95 ms） |
| --- | ---: | ---: |
| Cube 混合静止 | 0.071 / 0.093 → 0.075 / 0.095 | 0.035 / 0.036 → 0.035 / 0.036 |
| 工业 Directional 静止 | 24.130 / 27.146 → 25.451 / 28.310 | 7.820 / 17.723 → 0.384 / 0.404 |
| 工业 Spot 静止 | 25.325 / 28.194 → 26.620 / 28.854 | 11.093 / 20.287 → 0.517 / 1.028 |
| 工业 Point 静止 | 22.852 / 25.289 → 24.916 / 27.663 | 0.031 / 0.038 → 0.007 / 0.008（方向 clear-only；Point N/A） |
| 工业 Point 动灯 | 28.000 / 30.213 → 30.119 / 32.284 | 16.937 / 20.687 → 0.555 / 1.176 |
| 工业混合静止 | 50.032 / 54.074 → 52.926 / 57.114 | 24.047 / 28.395 → 2.416 / 3.589 |
| 工业混合动灯 | 61.157 / 80.347 → 58.972 / 66.302 | 2.978 / 4.297 → 2.966 / 4.912 |

工业 GPU 部分组波动很大，尽管 Draw 和面数一致。时间戳来自同一真实 graphics queue，样本有效且 Query 无丢弃；本轮未锁定或记录持续 GPU 频率及系统图形负载，不能确定波动原因，也不以这组数据比较不同动作的 GPU 提升或建立稳定 GPU 预算。可重复的证据是访问计数、静态 Point 没有 GPU 深度 Pass，以及该工业样本仍存在可观的 CPU 准备/解析开销。

## 下一步只建议检查两处

1. **优先核对已发布 Model/Chunk 的阴影输入准备能否再利用。** 工业样本仅 Point 静止时，0 面、0 Draw、0 次面筛选，收集仍为 **22.852 / 25.289 ms**。它逐帧遍历 3,179 个影响范围候选，且再次做 3,179 项几何就绪查询和材质解析。首测分项 P50 为 Collector **5.632 ms**、准备余项 **6.068 ms**、解析 **9.824 ms**、Point 比较 **1.343 ms**，不宜把成本归给「比较六个矩阵」。优先确认能否直接复用 Renderer 已发布的稳定 range 索引与有版本的就绪/材质输入，先证明 scope、姿态、驻留、材质槽、Mask/纹理代际的失效链，再谈跨帧复用；未知时仍做当前值验证。不要重新做一套 GPU Cache 或取消现有待就绪检查。
2. **之后再测按面生成输出的复制/索引成本。** 工业混合静止仍有 5 次面筛选、15,895 次 Bounds 访问和对应各面输入；实际材质解析没有增加到五倍，仍为 3,179 项。首测 Collector / 准备余项 / 解析 P50 分别为 **11.290 / 20.363 / 16.570 ms**；动灯时筛选访问为 34,969 次。可先分量测 `filter` 的 Bounds、容器和复制成本，评估录制内用共享候选索引替代重拷贝；仍保留不同面自己的保守筛选和完整 Point 发布。不要凭此次压力样本直接引入全场景空间索引或复杂 Spot 静态缓存。

24 Cube 的静态混合收集首测仅 0.071 / 0.093 ms，不为这个量级扩展复杂缓存。工业样本则明确有 CPU 余项，尤其静态 Point 无 GPU 深度工作时，值得优先核对第 1 项。GPU 深度绘制并非可忽略：该工业混合静止录制 15,895 Draw。CPU/GPU 分开看；不由离屏样本推断全部生产工程 FPS。

## 自动回归与边界

Release 和 Debug 测量目标、Debug Collector 目标构建成功，含既有 `CompileShaders` 依赖。Debug 相关 CTest **8/8 通过，0 跳过，6.00 秒**（Collector、候选复用、方向 Mask 与模拟低能力、Point 生成/照明/降级、局部光混合）。七个 Vulkan 用例均为 **Validation errors=0**，每进程另有两条既有 Steam layer JSON Loader 消息，不计为应用 Validation 错误。

同一带孔导入材质的真实像素：Directional 深度孔/实心 **1 / 0.463521**，Spot **1 / 0.988235**，Point **1 / 0.988235**；正式材料对照红通道 **0 / 0.10368**。验证走真实深度图与完整材质 Shader；还覆盖普通 Mesh、分页 Chunk、整体 indexed 回退、对象覆盖、UV/Cutoff 换代、镜像/Missing 及槽位/Scene 生命周期。工业性能样本未开 Validation，正确性证据不混到帧时间。

原始日志在 `build/sentwin/`：

- Release 完整矩阵：[Cube](../build/sentwin/shadow-caster-audit-20261201-release-cubes.log)、[Cube 复测](../build/sentwin/shadow-caster-audit-20261201-release-cubes-r2.log)、[工业](../build/sentwin/shadow-caster-audit-20261201-release-industrial.log)、[工业复测](../build/sentwin/shadow-caster-audit-20261201-release-industrial-r2.log)。
- [Debug CTest](../build/sentwin/shadow-caster-audit-20261201-ctest.log)、[额外 Debug 审计](../build/sentwin/shadow-caster-audit-20261201-validation.log)（`--shadow-audit-validation`，退出 0、Validation errors=0）。
- 构建：[Release](../build/sentwin/shadow-caster-audit-20261201-release-build.log)、[Debug](../build/sentwin/shadow-caster-audit-20261201-debug-build.log)。

本轮未打开用户生产场景、未重新打包或启动桌面 Editor/Player、未测真实最低规格 GPU，也不将夹具固定驻留相机移动冒称工业动态 LOD 已测。不要求用户手动验收。不暂存、不提交。

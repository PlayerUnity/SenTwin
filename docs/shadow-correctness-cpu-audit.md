# SenTwin 阴影正确性与 CPU 收集基线

最终交付接续（2026-11-22）：[联合验收与唯一一次手验](local-shadow-final-acceptance.md)补齐同一Mask三灯实际像素、33项CTest、
正式Player包Shader/Manifest和作者资源离线的独立Player运行；该页另列最新Collector独占CPU P50/P95、重绘/Draw及GPU包络前后表。
以下A/B记录是实现阶段原始证据，其中“未实跑Player”不再代表最终交付状态；用户视觉验收仍待反馈。

## 2026-11-22 CPU 优化接续（与下文修复前审计分开）

本轮分两步构建、测量，不更改阴影/PBR算法、分辨率、选灯/面数预算、LOD需求或GPU退休。

- **A：帧内候选共享。** `ShadowCasterCollector::prepare/filter`分离全Scene候选枚举与光视锥筛选。
  Renderer在最后一次Scene发布/编辑之后创建懒准备`ShadowGeometrySnapshot`，供方向、Spot和Point共用；
  驻留观察、对象/节点/绑定/submesh查找和当前材质解析不再按灯/面重复。不同光和面仍分别筛选，绝不使用主相机可见列表代替全集。
  快照只借用本次命令录制内的Scene/代理；其中的Component/Model指针不跨帧保留。没有新增模型缓存、空间树或异步调度权威。
- **B：Point在六面收集之前核对当前依赖。** 对包围六个保守视锥的轴对齐影响盒（Range×1.001）进行一次当前值检查。
  分离成员集合与每项Transform、Bounds、稳定几何identity/content、buffer/offset/range、当前驻留LOD、双面和Mask的alpha/cutoff/UUID/UV/贴图generation及就绪状态。
  再核对六面投影和资源owner/scope/lifetime/slot generation。精确值相等才提前复用完整六面，不以hash、地址或粗Scene generation作为证明。
  已证明影响盒外的新增/删除/移动不使该Point失效；成员进入/离开或无法证明无影响时保守失效。
  若保守检查未命中，仍按六面独立筛选，原精确面依赖比较保留；实际变化时只在完整六面成功后发布。
- 当前一次候选准备和Point的一次依赖访问仍为O(当前Scene候选)，不是零维护或完整静态缓存。
  Mask实际采样需求继续由原Texture系统验证/触达，缺失/换代未就绪安全无影，不采样旧图；没有同步加载/读回/新GPU等待。
- 相机变化本身不使Point失效，但实际Chunk驻留/LOD改变会失效；方向光仍依赖视图并沿原更新规则，Spot仍每帧更新选中面。
  Point的颜色/光强/Strength/接收Depth及Normal Bias不进入深度键；方向Raster Bias不改，不推广为所有Bias都可忽略。
- 保留22/16 sampler能力降级、4 Spot+1 Point/10面、完整图替代和原Fence/serial退休。无Shader/材质格式/Scene/C# ABI迁移。

新增计数（沿原FrameDiagnostics，不逐帧输出Console）：

| 指标 | 口径 |
| --- | --- |
| ShadowSnapshotBuilds / ShadowCollectCalls | 实际帧内快照准备/源候选枚举次数，不再等于灯/面数 |
| ShadowMesh/Model/Range/ChunkVisit | 真实Scene源数据/驻留准备访问，计数下降不代表全部工作归零 |
| ShadowCandidateFilterVisit / ShadowFrustumTests | 分别按灯/面访问共享候选、实际保守视锥判定 |
| ShadowDrawResolveVisit | 快照内实际首次几何/当前材质解析，不把命中转为重复解析 |
| ShadowDependencyCandidateVisit | Point提前检查对当前候选的单次影响范围访问，不能隐去该O(N)余项 |
| PointShadowEarlyReuse | 在六面列表生成之前命中，区别于原完整收集后的depth_reused |

以下旧11-21计数、像素缺陷与Release表保留为历史审计；本轮同条件前测在方向Mask修复之后重新构建，不能直接用旧表计算收益。

### 本轮独立样本与实际收益

2026-11-22，先构建/运行当前修复前Release，再单独构建/运行A，最后构建B后新进程运行两次；采样时没有cl/link、Editor/Player并发运行。
沿原`--shadow-audit`生产系统夹具：24个自有Cube、同一相机/灯范围、方向1024/局部512、512×512 RGBA32F、MSAA1，
每组40次预热/200个样本，5种灯开关×4种动作，详细诊断开启；无UI/Present/VSync/颜色接收Pass。
GPU为RTX3060 Laptop，driver raw=2559737856、queue0、64有效位、timestampPeriod=1ns。
CPU总量是含候选/依赖/投影准备/命令录制的墙钟，不含测试Fence等待、像素读回和格式化；CPU分项仍exclusive，不相加分位数。
未锁频/未完全隔离系统后台，单阶段的波动可达同量级，因此只报告原值，不计算确定提升百分比、不推算Editor/工业模型FPS。

实际静态计数，前测/两次B均按每帧核对，深度输出规则未变：

| 配置/步骤 | 源枚举轮数 | 源Mesh访问 | 按灯/面候选筛选 | Point额外当前依赖访问 | 当前材质/几何首次解析 | Point面/总深度Draw |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Point，前测 | 6 | 144 | 144（旧Frustum计数） | 无提前检查 | 24 | 0/0 |
| Point，A | 1 | 24 | 144 | 0 | 24 | 0/0 |
| Point，B | 1 | 24 | 0 | 24 | 24 | 0/0 |
| 方向+4Spot+1Point，前测 | 11 | 264 | 264（旧Frustum计数） | 无提前检查 | 64 | 0/5 |
| 同配置，A | 1 | 24 | 264 | 0 | 24 | 0/5 |
| 同配置，B | 1 | 24 | 120 | 24 | 24 | 0/5 |

表中前测Point的首次解析已是修复后当前代码的24项，而不是旧审计的所有耗时/计数；不同访问类型不能相加称唯一对象数。
仅动相机保持以上B计数；动灯/动Caster时Point仍6面/6 Draw、144次面筛选，混合仍11 Draw/264次面筛选，另有24项提前依赖检查。
源Mesh访问仍只24；没有减投影物、冻结更新或把六面当一个Pass。每组采样地图新增分配均为0。
无影配置不准备候选；沿原行为仍录一次方向clear-only，不把它算成Caster Draw或谎报没有GPU工作。
静态Point没有GPU Point Pass样本，显示未执行/N/A，而不是0ms；原GPU包络/每灯每面Query保留在各日志，不将其相加或与CPU相加。

CPU总录制 **P50/P95/Max ms**，每格n=200。A、B是相邻实现阶段，不声称每格改善：

| 配置/动作 | 本轮前测 | A：共享候选 | B：提前复用r1 | B：独立r2 |
| --- | --- | --- | --- | --- |
| 无影/静止 | .0081/.0156/.0314 | .0159/.0209/.0378 | .0110/.0201/.0453 | .0122/.0180/.0882 |
| 方向/静止 | .0926/.1156/.1419 | .0780/.1313/.1805 | .0795/.1217/.1687 | .0913/.1472/.1973 |
| Spot/静止 | .0706/.0881/.1080 | .0707/.1074/.1334 | .0623/.1218/.2136 | .1005/.1158/.1779 |
| Point/静止 | .2241/.2819/.3640 | .1765/.2825/.3701 | .1407/.2365/.4679 | .1429/.2279/.3480 |
| Point/相机 | .1410/.2408/.3322 | .1839/.2956/.3626 | .1408/.2305/.3212 | .1449/.2373/.3100 |
| Point/动灯 | .1562/.2687/.3635 | .2011/.3788/.6201 | .3504/.3855/.4797 | .2261/.3523/.4850 |
| Point/动Caster | .1550/.2835/.4209 | .1799/.2969/.4361 | .1954/.3160/.4582 | .2010/.3369/.5041 |
| 混合/静止 | .3026/.5322/.6118 | .2285/.3909/.6042 | .2209/.3490/.5042 | .2361/.3971/.5168 |
| 混合/相机 | .3652/.6266/.7269 | .2491/.4358/.5273 | .2260/.3919/.4918 | .2311/.4010/1.6099 |
| 混合/动灯 | .2985/.4207/.7116 | .2492/.4123/.5982 | .2751/.4732/.7112 | .2758/.4599/.6080 |
| 混合/动Caster | .2997/.6223/.7750 | .2488/.3678/.4777 | .2700/.4526/.5856 | .2728/.4418/.5999 |

**收益边界：** A明确消除混合重复源枚举，混合静态本次P50较前测降低；单Spot未见稳定改善。
B明确省去静态Point六面筛选，Point静态相对A的两次P50较低；但与前测“只动相机”的P50基本相当，不能把前测静态较慢全归因到算法。
混合静态B相对A落在波动范围，**计数下降但总耗时没有稳定额外改善**；变动帧增加了提前检查，Point/混合部分P50/P95反而上升。
这些余项/动态成本没有隐藏，也不宣称所有帧变快、零CPU维护或模型性能专项完成。

原始证据（均在`build/sentwin/`，全部20组及GPU实例保留）：

- `shadow-collect-20261122-baseline-build.log`、`shadow-collect-20261122-baseline-release.log`。
- `shadow-collect-20261122-step-a-build.log`、`shadow-collect-20261122-step-a-release.log`。
- `shadow-collect-20261122-step-b-build.log`、`shadow-collect-20261122-step-b-final-build.log`、`shadow-collect-20261122-step-b-release-r1.log`、`shadow-collect-20261122-step-b-release-r2.log`。
- A EXE SHA256=`3625299E49495FE67D6DE7DBD5CAF1CE1E33B086DB83923869F3A2E3C7F49958`；B=`27F5F14558E72A5CF00158115071BAEED1CB5E4D8A72B7F9A3EEC10A5ABA731D`。

### 本轮自动验证与未执行边界

最终相关CTest **17/17通过、0跳过，14.92秒**：新`SenTwinShadowCandidateReuseValidationTests`，扩展的Point生成、正式Point接收、
方向Mask正常/16 sampler降级、混合预算/多视图、Collector、方向资源/视图/材质、局部资源、纹理维护/驻留和Profiler/Capture。
新CPU Collector测试分别断言“一次枚举+六次独立筛选”和旧独立调用次数；计数测试不用FPS阈值。
新真实Vulkan测试断言静态命中时只有Spot筛选、Point六面收集为0，另保留一次Point当前依赖检查；原深度像素确证最后Caster删除、Active/Transform/Mask变化后无旧影。
还覆盖相机/接收参数不误失效、影响盒外变化、Missing、换槽/Scene scope/lifetime及两帧槽。
Point生成测试新增同UUID纹理invalidate/新alpha上传、当前UV、对象槽覆盖、Chunk释放/重新就绪和真实双LOD GPU替代；每次变化都验证完整6面更新，随后静态复用。
原六方向/12边/8角、相机外Caster、镜像/双面、Model整体indexed与分页Chunk、共享实例、多view接收/能力降级均继续通过。

`shadow-collect-20261122-validation.log`中新增复用与扩展Point生成各 **Validation errors=0**，各另有2条既有Steam隐式层JSON缺失Loader消息，未屏蔽。
最终五项GPU再以verbose执行5/5通过（3.72秒），`shadow-collect-20261122-validation-final.log`逐进程确认Validation errors=0、Loader消息各2条。
CTest证据：`shadow-collect-20261122-ctest-final.log`（首轮与5项聚焦结果也保留）。
Editor Debug成功见`shadow-collect-20261122-debug-build.log`；最终GPU/CPU测试目标、Profiler及Player Debug成功见`shadow-collect-20261122-final-debug-build.log`，
单独资源依赖单测重建见`shadow-collect-20261122-unit-build.log`。原Shader与编译目标保留，没有修改Shader。
最终Editor与CompileShaders增量检查同样成功，见`shadow-collect-20261122-final-editor-check.log`。
本轮没有运行正式Player窗口/发布包、桌面Scene/Game端到端视觉验收、真实最低规格GPU或工业Model性能样本；GPU夹具与Player构建分开报告。
没有操作用户Scene/资源、全量Reimport、清缓存、暂存或提交；旧人工验收状态不改记通过。

后续实现：[方向光Alpha Mask修复](directional-shadow-alpha-mask.md)已补材质/驻留Chunk接线。以下缺陷像素、源码路径及性能表是修复前基线，
不改写旧证据；静态Point逐面CPU收集尚未在该正确性批次优化。

2026-11-21，审计`codex/integration-acceptance`当前未提交源码，承接[局部阴影交付](local-shadow-final-acceptance.md)与[Profiler最终回归](profiler-final-regression.md)。
本轮只定位、补按需诊断和隔离测试，不修复阴影算法、更新策略或材质效果，不操作用户Scene、源资产、`.meta`、Library，不暂存/提交。

## 当前结论

1. **方向光 Alpha Mask 缺口仍存在。** `VulkanDirectionalShadowDepthPass`创建的Pipeline只有`shadow_depth.vert`，没有fragment、材质Descriptor、UV或Alpha Cutoff。
   `VulkanRenderer::record_directional_shadow_pass`构造`ShadowGpuDrawItem`时保留`opaque=true/casts_shadow=true`默认值，不读取实际材质。
   因而Mask按完整几何写深度；Blend也没有按局部光的“不投影”策略过滤。不是PCF或接收端GGX问题。
2. **静态Point深度复用不等于CPU免收集。** `VulkanPointShadowSystem::record`先逐面调用6次`collect_spot_shadow_geometry`，生成6组精确依赖，
   再比较资源身份、6个矩阵和依赖值；命中只跳过后续6个深度Pass。颜色/强度/接收Bias不重绘已经实现，不能重做成新功能。
3. **Spot/Point重复准备同一Scene候选。** 每次局部收集都重新枚举Model/range/驻留Chunk，调用公共Collector，重建对象查找表，
   并解析当前材质、Alpha纹理绑定。最大4 Spot+1 Point为10次局部收集；加方向光再1次，不因Scene/Game双视图简单乘2。
4. **方向光还有Chunk接线缺口。** Renderer调用Collector时传入空驻留列表；Collector对有Chunk bounds的binding只发有合法驻留记录的Chunk，
   并抑制后续submesh整Mesh回退，故这条调用不能生成这些Chunk Caster。已有`ShadowCasterCollectorTests`明确断言空驻留时只剩普通Mesh。
   不应以手工构造`ShadowGpuDrawItem`的批次测试或局部光的Model/Chunk像素通过，声称真实方向光Chunk链路通过。
   仅补驻留列表也不够：当前方向draw解析仍只认可整体`indexed_binding_ready`/buffer，没有局部分页Chunk的range解析分支。

这些是当前实现问题/成本，不是本轮已修复项。旧交付的“当前驻留几何、方向Mask及重复扫描”限制继续保留。

## 实际链路与共享边界

```text
Scene::extract_render_data 全Scene发布（不按主相机可见性筛掉对象）
  → RenderProxy 的节点/材质槽/range/bounds/pose与内容代际
  → Renderer VulkanModelBindings::resolve 解析当前合法GPU几何
  → Directional Collector（当前缺Chunk驻留输入）
    或 Spot/Point 的 collect_spot_shadow_geometry（每灯/面重建驻留观察）
  → 公共 ShadowCasterCollector 按光视锥保守AABB筛选
  → 解析真实draw range、当前材质、Alpha绑定
  → 深度Pass → 同一Scene共享阴影图
  → Scene/Game分别选灯、分别写各image的接收UBO/Descriptor → material_surface直接光
```

Scene发布保留祖先Active和稳定对象ID；RenderProxy只携当前可用元数据/几何，Renderer不把Warm Cache当新Scene需求。
Caster不依赖主相机可见列表，场外Caster仍可入光视锥。当前Collector不制造流式需求、不请求所有LOD0、不同步加载模型。
局部光按同一Scene scope/lifetime生成一次图，Scene/Game各有最多32灯的接收索引映射，不能复用另一视图的灯数组索引。
方向光投影使用Scene相机与有效Game相机覆盖的合并范围，Player改用实际Game相机；两view共享该图。
相机变化可能改变方向光矩阵，但不进入Point精确深度依赖；Scene broad generation变化也不能自动当作Point深度失效。

| 输入/路径 | 当前局部光行为 | 方向光差异及后续风险 |
| --- | --- | --- |
| 普通Mesh/Primitive | binding_ready后用原VulkanMesh，uint16索引；世界变换来自Caster | 几何可画，但不读取材质；每Caster线性搜索Scene mesh列表 |
| Model整体indexed回退 | 既有GpuMesh、uint32索引、submesh base_vertex；保留node/binding/submesh身份 | 按mesh UUID+node找range，未完整匹配binding/submesh且base vertex固定0；需要定向几何回归，不宜宣称所有回退正确 |
| Model/Chunk/LOD | 观察实际Resident Chunk/合法range，保守选当前最粗非空LOD；分页buffer/offset沿原资源 | 真实Renderer未提供Chunk驻留列表，不能靠独立Collector能力代替集成 |
| 材质槽覆盖 | `ModelInstance::material(node,mesh,submesh,fallback)`优先有效对象覆盖，否则来源材质 | 不调用该解析，Alpha/双面作者配置没有完整进入方向深度 |
| Alpha Mask | 共用`material_alpha.glsl`；alpha=clamp(opacity×BaseColor.a)，严格alpha<cutoff discard | 顶点专用深度Pipeline不执行这些规则 |
| UV/纹理 | BaseColor自身UV0/UV1和transform、原MaterialUv UBO；Alpha不做sRGB RGB变换 | 没有UV/纹理Descriptor，无法保留孔洞 |
| 纹理未就绪/缺失 | Mask所需有效2D sRGB BaseColor尚不在合法GPU cache时AlphaUnavailable，该灯安全无影；默认无图仍可按opacity判定 | 不检查Alpha驻留，可能直接画完整轮廓 |
| Blend | 明确排除，不支持彩色透明阴影 | Renderer仍沿opaque默认true提交 |
| 双面/负缩放 | 原CCW/CW/双面3种Pipeline；镜像取determinant<0反转front face | 方向深度原来全局CullNone，工业FBX安全回退不能在优化中无条件删除；主Model镜像还沿其既有double-sided安全回退 |

实际接收Shader保留：方向阴影只乘方向直接光，Spot/Point只乘对应局部直接光；IBL、AO约定、Emissive不被整体乘暗。
Spot仍3×3二维PCF；Point仍9方向域tap逐tap重新选面，六张常规Vulkan ZO投影深度，不是归一化径向距离。
局部4+1槽/10面、完整六面发布、22 sampler能力判断/16 sampler回退、资源slot generation和原Fence/serial退休全部保持。

接口文档另有口径差异：`local-shadow-interface.md`描述Spot Normal Bias带`(1-NdotL)`缩放，
而当前`spot_shadow.glsl`实际直接使用`position+normal*normalBias`，与Point都是世界单位法线偏移；本轮以Shader为准，不改变偏移效果。

## 诊断契约

沿原`FrameDiagnostics`追加预注册名称和固定数组，不创建第二Recorder/Profiler面板/缓存权威；旧枚举索引不移动。
CPU新增分项是详细采集开关控制的Scope，无采样/无执行为N/A，不每帧写Console/磁盘。

| 指标 | 精确定义 |
| --- | --- |
| ShadowCollectCalls | 公共Collector调用次数，通常每个有效灯/面一次；不是重绘面数 |
| ShadowMeshVisit/ModelVisit | Collector外层候选访问，含随后因Active/就绪等拒绝的候选；不能只数输出Caster |
| ShadowRangeVisit/ChunkVisit/ResidencyVisit | 原Collector实际range、Chunk bounds、驻留输入访问；range有预扫描和主扫描，两者都计 |
| ShadowGeometryCollectCalls | 局部准备器调用次数；Spot与Point共用，但每次仍重建准备数据 |
| ShadowPreparationModel/Range/ChunkVisit | 局部准备器生成驻留观察时实际访问数，包含资格检查；不是历史GPU cache全表扫描 |
| ShadowLookupVisit | 局部对象查找表插入/Model range线性查找、方向draw解析线性搜索的来源项访问；不假装计量std::map内部比较 |
| ShadowDrawResolveVisit | 对已筛出的Caster进行当前几何/材质/Alpha解析的次数，未必最终提交 |
| ShadowFrustumTests | 公共Collector调用光视锥/bounds判定的次数，不等于深度Draw数 |
| PointShadowDependencyVisit/CompareCalls | 构造精确draw依赖的项数/完整收集后进入比较块次数；不是逐字段比较次数 |
| DirectionalShadowFaces/LocalShadowFaces | 实际开始的深度RenderPass，包含clear-only面；Point命中后为0个局部面 |
| ShadowDepthDrawCalls | 深度批次实际vkCmdDrawIndexed调用，不等于实例数或Caster数 |
| ShadowGeometryPrepare | 准备器exclusive时间，子Collector和DrawResolve已扣除；inclusive才包含其子工作 |
| ShadowCasterCollect / ShadowDrawResolve | 公共筛选/查找与当前材质解析的实际CPU阶段 |
| PointShadowCompare | 原精确资源/矩阵/依赖比较块；不含前面的六面收集与依赖构造 |
| ShadowDepthRecord | 深度batch构建、实例写入和命令录制，不含等待GPU完成 |

“候选枚举”按这些真实调用边界报告，不把一个Point称为一次Spot，也不把每面重建驻留/查找表隐藏在0 Draw中。
Collector visit、预处理visit、lookup visit是不同逻辑访问，不能相加后称作唯一对象数量；深度缓存命中只表示GPU重绘省略。

## 固定测量协议

复用现有`SenTwinEnvironmentSessionValidationTests`、生产三个阴影系统、Texture系统和QueryPool/Fence，新增按需入口：

```powershell
& ./build/sentwin/Debug/SenTwinEnvironmentSessionValidationTests.exe --shadow-audit-validation
& ./build/sentwin/Release/SenTwinEnvironmentSessionValidationTests.exe --shadow-audit
```

Debug只作Validation/计数/像素正确性，Release才记录性能。固定24个项目自有Cube、共享普通Mesh，固定相机/光范围，
方向图1024、局部图512，离屏颜色目标512×512 RGBA32F（Debug64×64）、MSAA1、无UI/Present/VSync/接收Pass。
Release每组40次预热/200次采样，五种开关×静止/只动相机/只动灯/只动Caster四种状态；所有组详细诊断开启。
CPU是实际生产收集/比较/录制，**没有额外Collector重放**；旧11-13的重放基准不能作为本轮同条件前测。
测量包含当前小型CPU诊断开销，不是无插桩引擎性能，也不是完整Editor/Player宿主帧或工业模型FPS。
Scene/RenderProxy发布与两view边界属于源码审计/原集成测试；这个新夹具直接提供受控SceneRenderData，
方向普通Mesh的draw组装对应Renderer当前代码，不冒称执行了完整桌面Renderer或真实导入Model性能采样。
合计record计时还包含夹具内的方向投影构建；正式Renderer这项位于uniform更新阶段，不混同两个调用边界。

方向资源初始化后，正式Renderer即使方向Cast Shadows关闭仍录一次clear-only深度Pass；夹具保留这一行为，不把无影配置伪报为没有任何GPU工作。
局部开关通过真实作者字段控制，不能用`SENTWIN_PERF_NO_SHADOW`当作全局局部光关闭开关：当前它只参与方向投影构建。
GPU按Frame/灯/面分别记录，不把包含/重叠区间相加；无Point深度重绘显示未执行，不填0ms。
Query在原测试提交Fence完成后读取availability，不新增生产WAIT_BIT/同步读回/逐帧DeviceWaitIdle。
测试夹具的正常Fence等待、单点深度读回和结果格式化不计入CPU record区间；不将CPU与GPU相加当帧时间。

## 当前正确性与计数验证

Debug新GPU探针已复现：同一个`Mask opacity=0, cutoff=.5`输入，方向图采样深度`0.49484053`，
Spot图采样`1.0`（clear/透光）。前者仍写实心深度，后者正确丢弃片元。
这是已确认缺陷的观察，不是“方向Mask已通过”；探针不会把必须保持这个错误作为长期测试断言。
Validation及同步校验错误0，另有2条既有Steam隐式层JSON缺失Loader消息，分开记录。
证据：`build/sentwin/shadow-cpu-audit-20261121-validation-r2.log`。

相关CTest **12/12通过、0跳过，8.11秒**：FrameDiagnostics/Capture、ProfilerModel、Collector、Directional View/Material/资源，
真实Environment、Point六面/接收、混合局部光及正式Mesh/PBR/颜色/法线/Alpha/导入Chunk像素。
这些测试通过不补上上述方向Mask/真实Chunk集成缺口；方向资源/批次测试包含模拟backend，不冒充真实方向材质像素。
日志`build/sentwin/shadow-cpu-audit-20261121-ctest.log`。
Editor Debug及相关目标构建通过；新增夹具初轮命名/只读Project路径接线错误的日志保留，修正后重建复跑，不改生产资产逻辑。

静态24 Mesh的逐帧实际计数（Debug与两次Release均核对一致，不是FPS指标）：

| 开关 | 公共Collector枚举轮数 | Mesh候选访问/光视锥判定 | 局部准备轮数 | lookup来源项访问 | 解析Caster | Point依赖项 | Point重绘面 | 总深度Draw |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 无影 | 0 | 0/0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 仅方向 | 1 | 24/24 | 0 | 300 | 24 | 0 | 0 | 1 |
| 仅Spot | 1 | 24/24 | 1 | 24 | 4 | 0 | 0 | 1 |
| 仅Point | 6 | 144/144 | 6 | 144 | 24 | 24 | 0 | 0 |
| 方向+4Spot+1Point | 11 | 264/264 | 10 | 540 | 64 | 24 | 0 | 5 |

本场景Model/Range/Chunk预处理访问为0，因为只有普通Mesh；不能外推为Model场景没有准备成本。
方向lookup300是24个Caster逐一`find_if`在同一个24项列表中的1+…+24次访问，不是300个不同对象。
Point静态仍6次收集/144个候选访问/24项依赖，只有深度面和Draw归零。
相机移动保持这组Point复用；移动灯或Caster时Point恢复6面/6 Draw，混合上限变为11 Draw。
仅Spot始终逐帧重绘1面，混合始终重绘4个Spot面；方向图即使无影配置仍有1次clear-only Pass，表中没有把它算成Draw。

## Release 当前性能基线

同一个Release/O2二进制分别新进程运行两次，每次20组×200个有效样本；构建/CTest/Editor/Player不与性能采样并发。
设备为RTX3060 Laptop GPU，driver raw=2559737856，queue0、64有效位、timestampPeriod=1ns；未锁频/完全隔离系统后台负载。
原始证据为`build/sentwin/shadow-cpu-audit-20261121-release-r1.log`和`shadow-cpu-audit-20261121-release-r2.log`。
Release验证层关闭，日志中的errors=0不是Validation验证结果；真实Validation结果是上一节单独的Debug运行。

第一次样本，CPU为record含收集/比较/方向投影准备的P50/P95/Max ms；GPU为这个**仅阴影提交的Frame包络**P50/P95 ms。
GPU包络包括方向clear，不能称作完整场景GPU帧；各灯/面另有独立Query，不将子区间相加当总量。

| 配置 | 动作 | CPU P50/P95/Max ms | GPU包络 P50/P95 ms | Point重绘面/总深度Draw |
| --- | --- | --- | --- | --- |
| 无影 | 静止 | .0085/.0144/.0271 | .006464/.007008 | 0/0 |
| 无影 | 相机 | .0084/.0141/.0253 | .006496/.007008 | 0/0 |
| 无影 | 灯 | .0083/.0137/.0331 | .006464/.007008 | 0/0 |
| 无影 | Caster | .0084/.0139/.0204 | .006496/.007008 | 0/0 |
| 仅方向 | 静止 | .0418/.0613/.0764 | .011008/.011520 | 0/1 |
| 仅方向 | 相机 | .0418/.0587/.0842 | .011104/.011808 | 0/1 |
| 仅方向 | 灯 | .0420/.0684/.1116 | .011488/.012384 | 0/1 |
| 仅方向 | Caster | .0413/.0587/.0942 | .010848/.011488 | 0/1 |
| 仅Spot | 静止 | .0419/.0595/.1073 | .012800/.013600 | 0/1 |
| 仅Spot | 相机 | .0422/.0625/.0846 | .012736/.013440 | 0/1 |
| 仅Spot | 灯 | .0421/.0607/.1031 | .012768/.013472 | 0/1 |
| 仅Spot | Caster | .0416/.0615/.0880 | .012832/.013504 | 0/1 |
| 仅Point | 静止 | .1498/.1972/.2661 | .006080/.006624 | 0/0 |
| 仅Point | 相机 | .1443/.1919/.2603 | .006112/.006624 | 0/0 |
| 仅Point | 灯 | .1675/.2272/.3146 | .049472/.051488 | 6/6 |
| 仅Point | Caster | .1672/.2282/.2950 | .049376/.051328 | 6/6 |
| 方向+4Spot+1Point | 静止 | .2999/.3855/.4581 | .034688/.035616 | 0/5 |
| 方向+4Spot+1Point | 相机 | .3025/.4083/.6899 | .034944/.035712 | 0/5 |
| 方向+4Spot+1Point | 灯 | .3006/.3920/.5463 | .079424/.080480 | 6/11 |
| 方向+4Spot+1Point | Caster | .2985/.3881/.7113 | .079328/.080512 | 6/11 |

静态分项exclusive CPU的P50/P95 ms（各n=200；不同分位数不能相加）：

| 配置 | 公共Collector | 准备器余项 | draw/材质解析 | Point比较 | 深度batch/录制（含方向clear） |
| --- | --- | --- | --- | --- | --- |
| 无影 | N/A | N/A | N/A | N/A | .0072/.0122 |
| 仅方向 | .0139/.0201 | N/A | .0054/.0072 | N/A | .0194/.0294 |
| 仅Spot | .0039/.0054 | .0005/.0008 | .0064/.0090 | N/A | .0121/.0189 |
| 仅Point | .0129/.0187 | .0019/.0027 | .0325/.0460 | .0014/.0019 | .0075/.0125 |
| 方向+4Spot+1Point | .0368/.0503 | .0034/.0042 | .0574/.0738 | .0015/.0020 | .0359/.0509 |

合计record还包含协调、依赖数组/字符串构造和容器清理等未单列工作；不能把这些子阶段相加后声称已解释全部CPU成本。
Point静态“.0075ms深度录制”是本夹具仍存在的方向clear，不是Point暗中重绘了深度。

实际GPU Pass实例举例（首次样本，各n=200，P50/P95 ms）：

| 组/实例 | GPU时间 | 语义 |
| --- | --- | --- |
| 无影 Directional面0 | .006336/.006880 | clear-only，没有深度Draw |
| 仅方向静态 Directional面0 | .010880/.011392 | 1个batch/24实例 |
| 仅Spot静态 Spot面0 | .007168/.007168 | 实际光视锥筛出4实例/1 Draw |
| 仅Point静态 Point六面 | N/A，未执行 | CPU仍收集六面，不能填写0ms冒充GPU样本 |
| 仅Point动灯 Point面0..5 | 各面均.007168/.008192 | 6个独立面实例，各4实例/1 Draw；原日志保留owner/face身份 |
| 混合动灯 4个Spot面 | 各面均.006144/.007168 | 四灯各自独立，不相加进含它们的Frame区间 |

第二个独立进程的record CPU P50/P95/Max ms：无影静态.0083/.0142/.0196；方向静态.0404/.0596/.0947；
Spot静态.0406/.0585/.1080；Point静态.1493/.1977/.2629、动灯.1634/.2203/.3046；混合静态.2819/.3679/.5117。
两次全部20组均核对实际枚举/访问次数和200有效样本，采样期间地图新增分配=0；不把0新增地图等同全部驱动分配为0。
这是当前重复性观察，不是修复前后；本轮没做优化，也没有可靠同条件旧版本，不计算提升百分比或推算FPS。

Release测量目标与Editor Debug构建日志为`shadow-cpu-audit-20261121-release-build.log`、`shadow-cpu-audit-20261121-debug-build2.log`；
最终GPU验证目标重建见`shadow-cpu-audit-20261121-validation-build.log`。
测量EXE SHA256=`B72AC8A02C8C83A6C6FBA6C7431CB8DA17C2C68888058B7F43815D2220874B06`，
Debug GPU探针SHA256=`BEB29E86DA3108366FD88601293163E13D782F5A076B5E133577542FABEE0838`。
本轮未重新发布/运行Player、未测工业Model/Chunk性能、未做桌面Scene/Game端到端像素/多设备验证；原交付证据与待人工项不改记为本轮通过。

## 后续文件范围与必须保留的行为

| 批次 | 建议文件范围 | 验收条件 |
| --- | --- | --- |
| 方向深度正确性 | `VulkanRenderer.cpp`方向draw接线、`VulkanDirectionalShadowDepthPass.*`、现有Alpha共享Shader/局部深度求值、Collector驻留适配；不新增模型/纹理资源系统 | Mask opacity/贴图/UV/cutoff、Blend排除、材质槽覆盖、真实导入整体/分页Chunk/LOD/base vertex、镜像/双面GPU像素；不改变既有接收隔离 |
| CPU候选准备共享 | `SpotShadowGeometry.*`、`ShadowCasterCollector.*`、Renderer帧内准备边界、Spot/Point协调器 | 同一合法Scene发布的候选/驻留观察与lookup只准备一次，各灯/面仍保守筛选；不把主相机可见列表当全集 |
| 精确静态失效 | `VulkanPointShadowSystem.*`、`PointShadowDepthDependency.h`和现有Scene/proxy/材质/纹理代际发布点 | 真正无变化时跳过必要之外的收集/比较；变换、Active、子网格/LOD驻留、材质槽/Mask UV与贴图内容变化立即失效；相机/非深度灯参不误失效 |
| 回归与记录 | 原CPU Collector/View/资源测试、正式GPU阴影/Model像素测试、本次按需夹具、接口/交付/架构文档 | 同配置当前值与后测分别保存；未重绘面CPU仍可观测；不以Debug FPS阈值证明优化 |

任何共享快照仅有原Renderer/Scene帧生命周期内的权限，不能持裸Component/ModelInstance跨Scene/Project缓存。
键至少区分scope/lifetime、稳定对象/组件/资源身份、内容/姿态/材质/驻留及Alpha纹理代际，不能只用粗粒度Scene generation或hash相等当证明。
Model的`material_generation`、`source_resource_binding_version`、RenderProxy的`published_pose_generation`与缓存topology各有独立来源；
普通Mesh当前还会直接读取可变材质引用，未证明其完整失效链之前不能仅凭Scene发布复用旧Alpha结果。
不能发布半套六面、错误矩阵旧图；不能改六面方向/ZO深度、PCF、预算仲裁或因预算不足关闭照明。
纹理未就绪仍安全无影；当前驻留限制、完整实例发布、共享消费者/取消、Ticket/Fence/Descriptor原槽退休与Shutdown规则不变。
本轮不实现静态候选缓存、复杂光空间结构、阴影算法、GI、Clustered或RenderGraph重构，也不标记任何人工验收通过。

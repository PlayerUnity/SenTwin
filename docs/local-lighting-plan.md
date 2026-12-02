# SenTwin 点光与聚光实时照明扩展方案

2026-11-03：[PBR直接光](pbr-direct-lighting.md)将Directional/Point/Spot共用的正式BRDF升级为GGX；原相对单位、距离窗、cone与32灯预算未改。
下列历史Release微基准测的是旧简化BRDF，不能当作新GGX性能；本PBR批仅完成相关Debug正确性/像素验证，不宣称新的性能收益。

当前交付入口：[最终回归、测量与验收B](local-lighting-final-review.md)。
已接原方向阴影、Point/Spot无阴影直接光、数据/编辑/命令/保存/ABI8脚本与Player；
预算1024源选择/256候选/两类合计32上传，实际Model各绘制分支仍复用原mesh pipeline和相机Descriptor。
本轮补回归、正式包Shader验证、独立启停夹具与Release微基准，并消除源预算内多余堆维护，不重写渲染系统。
微基准不是完整工业场景/Player全帧性能；人工集中验收尚未确认，不因自动构建/Shader成功宣称完成视觉验收。
最终45/45 Debug、3/3 Release回归通过，Editor/Player/托管Debug及测量Release目标通过；
正式包内Shader像素Validation错误0，独立Player实际运行12秒后正常关闭、包内哈希不变。
1024源重选P95仍0.2619–0.2771ms，高于本方案建议0.25ms，作为未达标项保留。
Point/Spot阴影、烘焙/Mixed/GI、IES/Cookie、体积光、面光源、物理单位及Unity等价能力仍未实现。
下文是原设计及逐阶段记录，所有“当前缺口”“尚未实现”按该段日期与阶段理解。

日期：2026-10-28。原文为审计与接口设计，以下“当前缺口”保留该时点背景。
Point实时照明阶段见 [Point前向照明](point-lighting-implementation.md)；Spot不在该点光批次。
后续聚光/编辑入口接入与集中手动验收A见 [聚光实施记录](spot-lighting-implementation.md)，区分自动验证与待用户视觉验收。
该接续批次26/26相关Debug CTest、Editor/Player Debug构建通过，真实Point/Spot Shader Vulkan Validation错误0；
共同预算源1024/候选256/上传32，局部阴影、C#灯API、最终Release性能/独立发布运行仍未计为完成。
后续C#与Runtime Mutation阶段见 [局部光脚本接线](local-lighting-script.md)：ABI/API统一8，
33/33相关Debug CTest及Editor/Player/托管构建通过，正式ManagedDistribution暂存通过。
脚本现已接入；独立Player窗口的集中验收、最终Release性能和局部阴影仍未计为完成。
后续组件/命令/保存阶段见 [数据阶段记录](local-lighting-data.md)：2026-10-29 Point/Spot数据闭环完成，
20/20相关回归和Editor Debug通过（数据阶段时点，尚未接真实照明）。
用户本批明确Active只复用GameObject，覆盖本方案原建议的独立Enabled字段；不实现第二份Active。

已读取根 AGENTS.md、asset-naming、architecture、development-guide、material-format、
mesh-chunk-architecture、component-property-coverage、camera-light-drawer-extraction，以及 Player 生命周期、
预检/打包相关文档，并对照当前源码。历史文档中“只有方向光阴影 CPU 数据”“Player 仍清屏”等描述
不是当前实现事实：真实 Vulkan 阴影、Player 场景绘制和 UI 路径已经存在。
本轮开始时工作区有1076项已有修改，全部保留；本轮仅新增本文，不改 Shader、渲染、Scene 或编辑器行为。

## 1. 推荐路线与不做事项

在现有组件风格下新增 `PointLightComponent`、`SpotLightComponent`，组件是配置唯一权威，Transform 是姿态唯一权威。
由 Scene 发布只读、稳定身份的局部光值数据；每视图做有界粗裁剪/选灯，复用现有前向 mesh 材质 Shader 累加无阴影局部光。
不把 LightObject 扩成另一套可写灯光集合，不改已有方向光亮度、选择规则或阴影算法。

首批范围：Enabled、Color、Intensity、Range；Spot 另有 Inner/Outer Spot Angle。
无局部光阴影、Cast Shadows 开关、Cookie、IES、灯光 Layer/Mask、烘焙/GI、物理灯具单位、面积光、体积光或光晕。
**无阴影局部光可能照亮墙后的表面**，不是遮挡查询或完整真实照明；不能添加一个不起作用的阴影选项。
不升级为 Deferred/Forward+/Clustered，不新增逐灯场景重绘，不修改模型导入、Chunk/LOD/Meshlet/Hi-Z/GPU Cache 调度。
已有 World/Overlay UI、天空和 Grid 不因局部光变成受光材质。

## 2. 当前真实能力、缺口与源码证据

以下名称来自本轮实际文件，不沿用旧行号作为实施定位。

| 路径/入口 | 已有能力与真实缺口 |
| --- | --- |
| `src/scene/LightObject.h` | LightType 只有 Directional；LightObject 有颜色/强度/阴影值及一份 Transform。不是已有通用灯集合。 |
| `DirectionalLightComponent.h/.cpp` | 颜色缺省(1,.96,.84)、强度1、阴影开启、strength1、bias .001、normal bias .02、distance100、resolution2048；方向不存组件。没有 Point/Spot/Range。setter 的非负裁剪不能当成完整 NaN/Inf 校验。 |
| `Scene.h/.cpp::directional_light / sync_* / reconcile_directional_light_selection` | 保留可写 LightObject 兼容桥；实际提取通过该桥的选中 ID 读取对应组件。双向 sync 仍存在，不能声称旧桥已经只读；新组件不得复制该双权威风险。 |
| `Scene.cpp::extract_render_data`、`SceneRenderData.h` | extraction_scope、content/camera/lighting/shadow-settings/mesh generation；缓存未 dirty 时直接返回；只发布一个选定 DirectionalLight 的值。无局部光数组。Active 使用祖先有效状态。 |
| `Scene.cpp::notify_component_changed` | `Impact::Lighting` 会把目标 ID 写进 directional_light_ 并同步方向光！它不是可直接给 Point/Spot 复用的通用通知。 |
| `Scene.cpp::set_runtime_game_object_transform / set_runtime_render_pose` | 运行时姿态可局部 patch 已提取缓存而不重建；当前只 patch Mesh/Model/Camera/选定方向光。新增光若只接全量提取会在此路径停在旧位置。render-only 插值姿态也必须接入。 |
| `RenderProxy.h/.cpp` | Model 节点/范围含稳定选择 ID、世界矩阵、bounds、generation、已发布 GPU 范围；Scene owns runtime。局部光不应成为模型 proxy/驻留需求或逐 Chunk 灯列表的第二权威。 |
| `VulkanRenderer.h::UniformBufferObject` | View/Projection、单方向光 direction/color、DirectionalShadowUniform。无局部光 buffer；不应把全灯列表塞进每物体 push constants。 |
| `VulkanRenderer.cpp::create_descriptor_set_layout / create_camera_descriptor_sets` | set0 binding0 相机/方向光 UBO；binding1 comparison shadow、binding2 raw shadow；set1 是材质纹理/UV。Scene/Game 各有每 swapchain image 的 UBO/descriptor。 |
| `VulkanRenderer.cpp::draw_frame / update_camera_uniform_buffers` | 已等待当前 fence 和被 acquire image 的 images_in_flight fence，再写 image_index 对应持久映射 coherent UBO。资源下标是 swapchain image，不可误当 current_frame 槽位。 |
| `DirectionalShadowViewBuilder.* / DirectionalShadowMaterial.*` | 方向光视图、Scene/Game coverage、texel snapping、ZO/Y flip、uniform 与9-tap PCF契约；保留。 |
| `ShadowCasterCollector.* / rhi/vulkan/VulkanDirectionalShadowSystem.* / VulkanDirectionalShadowDepthPass.*` | 真实 caster/深度 pass、深度附件与采样器、last-use serial/延迟退休、分辨率变更；不是待重做的空壳。 |
| `shaders/mesh.vert / mesh.frag` | 普通/实例化路径输出世界位置和逆转置法线；法线贴图导数TBN、金属/粗糙/AO/emissive/alpha及双面分支。实际是简化前向着色，详见下一节。 |
| `VulkanRenderer.cpp::record_scene_objects_pass`、`rhi/vulkan/VulkanModelDrawPass.cpp::execute` | 普通 MeshRenderer 使用共享 mesh pipeline；导入模型的 Chunk、选定LOD、实例化、indirect与indexed回退使用传入的同组 opaque/double-sided/blend pipeline、camera descriptor。无需给模型另写一套点光算法。 |
| `scene/Component.h`、`editor/ComponentDescriptorRegistry.*`、`ComponentPropertyId/Registry.*` | 当前16种登记组件，稳定ID独立于label；命令校验/属性通知可复用。没有 Point/Spot 类型、属性、约束或有限值验证。 |
| `ComponentSnapshot.* / GameObjectSnapshot.h / GameObjectSubtreeSnapshot*.cpp / SceneAuthoringSnapshot.cpp` | 分别覆盖组件删除恢复、创建模板、子树复制/Prefab、Play恢复；包含显式类型列表和variant访客，不会因为新增类自动生效。 |
| `Scene.cpp::save_to_file / load_from_file`、`assets/prefab/PrefabAssetSerializer.cpp` | Scene v5组件数组及Prefab显式类型分支；当前只有DirectionalLight。新类型必须兼容读取旧文件，不能靠旧Scene loader静默跳过未知组件。 |
| `editor/DirectionalLightComponentDrawer.* / InspectorPanel.cpp / InspectorPropertyEditCoordinator.*` | 值 Drawer → 原 Property Registry/ComponentPropertyCommand → 唯一 EditSession；可扩展，不把灯光编辑搬回 EditorLayer。 |
| `editor/HierarchyPanel.cpp / HierarchyController.cpp / CreateGameObjectCommand.*` | 创建模板只含Directional；Camera/Directional有原删除/复制保护。局部光应是普通可创建/删除/复制对象，不扩大该保护规则。图标/filter/组件排序也有显式分支。 |
| `managed/SenTwin.ScriptCore/Handles.cs / RuntimeUI.cs / CoordinateQueries.cs` | 已有稳定对象/组件引用与运行期校验示例；没有通用GetComponent反射，也没有托管Light/DirectionalLight读写API。不能宣称只需开放现成属性。 |
| `runtime/NativeManagedBridge.* / RuntimeBehavior.h / SceneRuntimeMutation.cpp` | 既有桥和MutationQueue可复用；SetValue目前仅放行部分UI属性，不是任意Registry属性写入口。必须补灯光白名单与读值边界，不能放开所有属性。 |
| `build/PlayerBuildPreflight.cpp / player/PlayerSceneSession.cpp` | 都有组件字符串白名单；Preflight还把非Directional的color当vec4，Point/Spot新增后必须明确按vec3校验。 |
| `CMakeLists.txt / build/PlayerDataBuilder.cpp / player/PlayerRuntimeContext.cpp / editor/EditorLayer.cpp` | 正式编译/安装、包内必需Shader、启动校验和Editor构建清单都已含mesh Shader及shadow_depth；新Shader include的依赖不是当前自动跟踪能力。 |

### 2.1 真实材质模型与颜色输出

当前 `mesh.frag` 不是 Cook–Torrance/GGX：没有观察向量或半角向量项，所谓 specular 是
`pow(NdotL, mix(96,2,roughness))`，F0由metallic/base_color混合。当前结果为：

```text
ambient = base_color * .18 * occlusion
directional = shadow_visibility * directional_color_times_intensity * (diffuse + specular)
result = ambient + directional + emissive
```

无方向光时仅方向项为零，不是环境光也归零。新局部光必须在这一模型上添加方向/距离/锥形项，
不趁机换BRDF、调整环境光、gamma、roughness或方向光默认值。只有局部直射项逐灯累加，环境/AO/emissive仅算一次；
方向光阴影只能乘方向项，不能把整幅局部光都乘进原阴影。

颜色路径证据：导入器 `AssimpMeshImporter.cpp::texture_is_srgb` 将BaseColor/Emissive标成sRGB，
`rhi/vulkan/GpuTexture.cpp` 映射到sRGB VkFormat，由采样器硬件解码；normal/metallic/roughness/AO为线性数据。
标量颜色直接参与Shader计算，没有统一的旧灯色/顶点色转码层。
Scene/Game离屏颜色为 `VulkanOffscreenRenderTarget.h` 的RGBA8 UNORM；没有HDR/曝光/色调映射，过亮会在该目标饱和。
`player_present.frag` 直接采样该图；`VulkanSwapchain.cpp::choose_surface_format` 优先BGRA8 sRGB/nonlinear，
否则回退设备首格式。Editor再经现有ImGui呈现，不能仅凭这些代码就宣称所有后端最终编码已经严格一致。

新灯Color约定为**线性RGB数值**，不在shader再pow/gamma一次；保留既有输出路径。
Inspector标注“Linear RGB”，数值不做隐式转换；若后续加sRGB选择器，转换必须仅在新灯UI输入边界且显式说明。
颜色测试同时区分离屏线性像素与最终呈现；Editor/Player视觉一致性、饱和不是本轮顺带修正全局色彩空间的授权。

## 3. 新组件数据契约（推荐值，不是已实现功能）

| 配置 | Point | Spot | 校验与语义 |
| --- | --- | --- | --- |
| Enabled | true | true | 和祖先Active共同生效；禁用不删除组件 |
| Color | (1,1,1) | (1,1,1) | 线性RGB，每分量[0,1]、有限；亮度由Intensity控制 |
| Intensity | 1 | 1 | [0,10000]有限，非物理的相对直射强度，不叫lumen/candela/lux |
| Range | 10 | 10 | [.001,100000]世界单位、有限，球形支持域半径 |
| Inner Spot Angle | — | 20° | 全锥角，0≤inner≤outer；内部满角权重 |
| Outer Spot Angle | — | 30° | 全锥角，[.1°,175°]；外部权重0 |

边界策略：组件构造使用上述安全默认；读取/赋值遇到非法数据返回明确失败，不静默接受NaN或写入部分值。
支持inner=outer硬边锥，走单独比较分支，不除以零。Spot的Range是沿射线的最大距离/球域半径，
不是把锥轴长度当作另一个不一致距离限制。

每对象每种组件最多一个、要求Transform；允许不同灯光组件共处一个对象，分别贡献，不强行改旧组件互斥。
因此局部光稳定key为 `(GameObjectId, ComponentType)`，不能只用对象ID去重Point/Spot。
实例identity仅是运行期绑定校验，重加/clone生成新identity，不序列化，不成为另一份配置权威。
新增组件不保存位置、方向或world matrix，只保存上述自身字段。

### 3.1 Transform规则

复用已经发布的完整祖先world matrix，不从对象局部Euler另算，也不对同一父级应用两次。

```text
position = M * (0,0,0,1)
Spot emission_direction = normalize(mat3(M) * (0,0,-1))
```

采用SenTwin现有方向光/相机的局部-Z出射约定；与Unity的轴命名不要求相同。
方向是“从灯向外”，片元表面朝灯的L则相反。
非均匀缩放/父级旋转造成的affine shear使用完整变换轴，不强行TRS分解；方向归一化，Spot仍为圆锥而非椭圆锥。
镜像保留有向-Z，负Z可能翻转聚光方向，不用abs(scale)抹掉镜像。
Point不使用旋转/方向，但父级仍影响其世界位置。

**Range和Intensity不随任何Transform Scale放大/缩小**；Scale仍可通过父链影响位置及变换后的Spot轴方向。
这是“方向使用变换轴”，不是声称shear下Scale对方向绝对无影响。
非有限、非affine、零缩放、近奇异矩阵/零方向拒绝本帧贡献并提供稳定诊断；不用上帧位置或零向量伪造有效灯。
条件数/相对行列式阈值由独立测试固定，不仅用绝对det阈值误杀合法小尺度；大坐标溢出同样拒绝。
物理插值/运行显示姿态从现有render-pose发布路径更新局部光值，不为灯另造动画或插值系统。

### 3.2 衰减与局部着色

推荐无奇点的美术型距离函数；这不是Unity实现复刻，也不宣称光通量守恒：

```text
d = length(light_position - surface_position)
x = d / range
window = square(max(1 - x^4, 0))
distance_attenuation = window / (1 + square(d / r0))   // r0固定为1世界单位
```

d≥Range直接返回0；Intensity与Color不负责Range截断。越接近源越有界，远离近似平方衰减并平滑归零；
改Range会改变截断窗，灯具尺寸不从Transform Scale取值。d≤1e-6世界单位处L不可定义，局部直射返回0，避免NaN。
CPU镜像用于边界测试，GPU为实际着色，二者数值容差一致。

Spot令 `c = dot(emission_direction, normalize(surface_position-light_position))`，
`ci=cos(inner/2)`、`co=cos(outer/2)`；一般分支 `t=clamp((c-co)/(ci-co),0,1)`，
角权重 `t*t*(3-2*t)`，等角单独用硬边。Point角权重恒1。
可预先上传cos值，Shader不逐片元算角度/余弦。

局部项使用已计算的材质/法线和与原方向项一致的简化diffuse/specular，只替换L和乘距/角权重。
保留alpha discard/双面/法线贴图与导入顶点色策略。无局部光分支维持原方向光数学顺序，建立0灯像素基线。
若实施中提取Shader小函数，不能引起方向项默认画面变化而以“更真实”为理由接受。

## 4. 数据所有权、Generation和依赖方向

```text
Point/Spot组件 + 已发布Transform（Scene权威）
  → SceneRenderData中的局部光值快照、独立local_lighting_generation
  → 纯CPU LocalLightViewBuilder（借用快照、当前view/projection）
  → 有界LocalLightUniform值块
  → VulkanLocalLightSystem（每view/image映射buffer）
  → 原mesh.frag直射累加
```

上图LocalLightViewBuilder/VulkanLocalLightSystem均是拟新增专职模块名，不是已存在类。
CPU builder不依赖Scene、EditorLayer、Vulkan对象或C#；GPU系统不反查GameObject、不持有组件地址。
Renderer只绑定、调度与管理既有生命周期接点，不再堆一份可编辑灯列表。
新数据不经过LightObject，不增加PointLightObject/SpotLightObject双向sync。

推荐 `SceneLocalLightRenderData` 只存稳定key、实例identity、有效active/enabled、世界位置/单位方向、
线性颜色、强度、Range、角度派生值及必要源代际。组件原值仍只由组件拥有；派生值可丢弃重建。
SceneRenderData的extraction_scope隔离同ID不同Scene。借用仅在同步构建期间有效，不跨帧存组件/Scene裸指针。

新增 `ComponentPropertyChangeImpact::LocalLighting` 和 `local_lighting_generation`，与旧Lighting/ShadowSettings分开。
局部属性写入发布SceneOnly/RenderData/LocalLighting，不重新指定方向光，不推进ShadowSettings、不重建管线。
灯的Range是照明体积，不是Mesh Bounds/选择Bounds，不能用修改模型Bounds/Visibility/RenderProxy代际实现失效。

必须覆盖的发布入口：添加/移除/恢复组件、删除/复制对象、属性预览/提交/取消/Undo/Redo、
祖先Active、祖先/自身Transform与reparent、运行时Mutation、render-only插值姿态、Scene/Project替换、Play恢复/Stop。
仅在全量extract分支加两个if不够；现有缓存patch路径必须同步更新对应局部灯及其代际。
运行插值的pose signature即使不推进authoring generation，也必须使上传key改变。
SceneRestoreTransaction的prepare/commit/rollback/失败回滚保存或失效该派生状态，不让旧缓存落入新Scene。

失效边界：

| 变化 | 静态/世界灯池 | 每视图裁剪/选灯 | GPU上传 | 明确不失效 |
| --- | --- | --- | --- | --- |
| Color/Intensity/Enabled/Range/Angles | 更新相应记录/局部代际 | 重算，颜色/强度也影响超限优先级 | 各image在安全复用时更新 | 阴影资源、模型几何/批布局 |
| 灯或祖先Transform/Active/reparent | 更新受影响灯，保留未变灯 | 重算 | 更新该view/image值块 | 模型需求/高精LOD强载 |
| 相机移动/切换、投影/成像区域变化 | 不重采Scene全部灯 | 各视图独立重算 | 选中/打包内容变才更新 | 静态灯配置/模型资源 |
| 材质/Chunk LOD/驻留变化 | 不重建灯池 | 不因这些无条件重算 | 不因这些无条件上传 | 既有模型调度策略 |
| Scope/Runtime Epoch/restore | 清旧借用、重建发布身份 | 重算 | 即使0灯也写正确count | 不沿用旧Scene同ID灯 |

## 5. 候选、排序、裁剪与性能预算

以下是建议MVP上限和验收预算，**尚无实现/实测收益**，不能当作现有性能数字。

- Scene渲染源池上限1024条有效局部光记录；超限按稳定key取前1024并明确统计/提示。
  Scene仍保存全部组件，不能截断文件；按key而非相机优先截断是MVP限制，超大场景可能丢掉重要灯。
- 每视图粗裁剪后最多保留256条候选；最终Point+Spot合计最多上传32条，不是各32。
- 只扫描已发布灯池，不每draw/每fragment反查Scene，不遍历Mesh三角形或请求未驻留LOD。
  Scene灯池在本地灯发布变化时更新；持久reserve和有界工作数组避免逐帧GPU资源创建。
- Point/Spot都可用位置±Range的AABB做保守frustum相交，复用现有 `Frustum::intersects`，
  使用本视图真实P*V和Vulkan device-Z契约。Spot首批不做激进锥体裁剪；Shader再判断实际锥形。
  **不能仅测试灯中心是否在屏幕内**，屏幕外灯也可能照亮可见物体；不将灯做Hi-Z遮挡剔除。
- 相交候选优先级建议：`score = intensity * linear_luminance(color) * R²/(R²+distance_to_camera²)`；
  用double算分并检查有限性。score量化为 `floor(16*log2(1+score))` 降序，同桶按稳定key升序。
  用有界top-K保留256，再取前32；上传时按稳定key升序，稳定浮点累加顺序。
  这是有说明的视觉重要性近似，不是逐像素最优；量化不能完全消除越界换灯跳变。
  不在首批引入跨Scene历史权威、每Mesh灯表或复杂滞回；超限换灯须人工检查，必要时单独评估。
- Scene/Game独立视图key：Scene extraction_scope、局部源/pose代际、camera身份及当前V/P/有效extent/相机位置。
  纯重绘不重选灯；Game无有效camera/输出时count=0，不复用Scene相机结果。Player只消费其运行视图。
  相机/输出查询不引起RT重建、GPU等待或磁盘读取。

建议诊断只记录计数/耗时/稳定key，不每帧刷Console：source、invalid、source_truncated、frustum_culled、
candidate_truncated、uploaded、upload_truncated、builder cache hit、bytes uploaded；超限提示只在状态改变时发布。

预算与评测：

| 项目 | 计划预算/方法 |
| --- | --- |
| CPU每视图 | 至多1024个bounds测试与有界top256；固定夹具Release目标p95≤.25ms/视图，实际硬件测量后报告，不保证任意设备 |
| Fragment | 最多32次局部循环，Range/锥体/NdotL尽早拒绝；1080p单视图全屏约6636万次循环上界，双视图/overdraw另算，不假装32灯免费 |
| GPU时间 | 固定视角/分辨率/材质，0/1/8/32灯分别测SceneModel/GameModel时间；报告总帧及材质overdraw，不只CPU计时 |
| 0灯回归 | 原场景像素/方向阴影不变；0灯跳过循环。重复暖跑的GPU噪声区间与差异分开，不预承诺FPS提升 |
| 缓存 | 静态相机/灯不重建灯池或重复上传相同块；相机变只重选灯，不重新提取全部Scene/模型/文字 |

## 6. Vulkan上传与Shader ABI

建议单独新增 **set0 binding3，fragment-stage UBO**，保留binding0/1/2与原UniformBufferObject/阴影字段布局，
set1材质descriptor和物体push constants不变。32条64-byte记录加16-byte header，共2064 bytes，
低于Vulkan最小16KiB maxUniformBufferRange；仍检查设备limit和std140 offset/sizeof，不能依赖vec3隐式padding。

```text
uvec4 header                         // count，其余保留为0
Light[32] each:
  vec4 position_range               // xyz世界位置，w Range
  vec4 color_intensity              // xyz线性RGB，w相对强度
  vec4 direction_cos_outer          // xyz出射方向（Point用安全固定方向），w cosOuter
  vec4 cone_type                    // x cosInner，y类型0=Point/1=Spot，其余保留0
```

不上传CPU稳定ID字符串到Shader；GPU记录类型不复用旧只有Directional的LightType做不兼容数值扩展。
所有inactive槽位清零/安全初始化，count受32上限限制；第一次绑定即有合法0灯块，不绑定null buffer。

`VulkanLocalLightSystem` 管理每视图×swapchain-image的持久映射HOST_VISIBLE|HOST_COHERENT buffer、
上传key/数值诊断；按现有image fence完成点写入，**不能仅按current_frame覆盖image_index资源**。
descriptor set继续由原Renderer相机布局管理，借用对应buffer写binding3；新系统不创建第二份相机descriptor权威。
旧pool的UBO容量由2N增为4N，maxSets仍2N，N为swapchain image数；sampler容量不变。
附加buffer载荷2N×2064 bytes（N=3时12384 bytes），不含VkDeviceMemory对齐/驱动开销；不是按两帧误报固定占用。

每个image单独记last-upload key；同一view上帧相同不等于当前image已有该值。
Scope替换、清空灯池时count=0也必须使旧image内容失效。初建/交换链重建/Shutdown走既有安全生命周期，
不新增每帧vkDeviceWaitIdle、queue idle、descriptor重分配、临时staging、GPU读回或磁盘访问。
只因目标resize但资源兼容时不重建局部光buffer；交换链image数改变才按现有重建安全点替换。

共享camera layout增加binding后，opaque/double-sided/blend及其共用pipeline layout必须一致重建/验证。
Grid/Sky不读binding3，但仍需兼容layout；阴影depth pass的独立布局保持原样。
首批优先在mesh.frag内局部组织小函数，不引入庞大公共Shader头。
若后续确实拆 `.glsl` include，CMake需显式include路径及依赖跟踪，避免只改include而仍打包旧SPIR-V。

## 7. 组件、命令、保存与C#接线

### 7.1 原生/编辑器

ComponentType只在末尾追加，不重排已有数值。StableTypeId/PropertyId可使用当前未占用的0x0011/0x0012段，
实施时复查最新表再定，不能和ComponentType序号混用。
新增Point/Spot值校验及snapshot版本1；建议Spot角度在Registry中为同一个Vec2原子属性
（inner/outer全角），Inspector显示两个控件，各输出完整有效pair，避免跨属性预览/Undo产生非法中间锥角。
若坚持独立属性ID，也必须先给出成对校验/原子提交方案，不能静默自动修改另一字段。

复用ComponentDescriptor、Scene add/remove/default factory、ComponentSnapshot、Property Registry与原命令，
Drawer仅读值/输出编辑意图，无renderer/GPU/Scene生命周期。连续拖动一次历史、Escape回滚、无变化不入历史，
Scope/组件删除安全取消，ModelNode源选择保持只读，Play下持久编辑锁不变。
Hierarchy创建使用原GameObjectSnapshot/CreateGameObjectCommand；不要用“先建空对象再执行独立Add命令”制造半次创建历史。
点光/聚光图标、组件筛选、选中焦点范围可增加有界范围辅助，但不得改模型Picking或让Range充当物体几何。

必须更新ComponentSnapshot的capture/type/validate/apply/restore，以及显式subtree capture/clone、
SceneAuthoringSnapshot组件表、Prefab序列化/实例化、Scene创建/保存/加载；测试失败时不能降低“组件全部捕获”断言。
新Scene/Prefab写组件类型 `PointLight` / `SpotLight` 和中性描述字段，不新建Light资产格式或扩展名。
旧Scene/Prefab缺新组件时原样读取、方向光默认不变。每个新组件可加自己的data_version=1，
不为新增类型强行升级所有旧资产或重新导入模型；未知版本/损坏值明确拒绝。
旧版本Player不会自动理解新类型，应由当前Player打包/版本校验明确拒绝而非静默丢灯。

### 7.2 C#和Runtime Mutation

建议沿现有 `TryGetRigidbody` 风格在 `GameObjectHandle` 添加 `TryGetPointLight/TryGetSpotLight`，
返回只含稳定对象身份、组件kind/instance identity和原运行Scope的PointLight/SpotLight引用。
Color复用现有Vector3并注明线性RGB，不创建第二套数学库。
读Enabled/Color/Intensity/Range、Spot Inner/Outer角度；设置走既有RuntimeBehaviorWorld MutationQueue，
Spot提供原子SetAngles或相同pair属性。异步排队的设置在原安全Tick边界生效，读值语义明确为当前已提交值。
首批不承诺通用组件反射或运行时动态添加灯组件，创建/删除仍使用已有能力范围。

增加窄的read-local-light值查询和SetValue灯属性白名单；提交与实际apply两次验证Scope/组件identity/范围，
沿用SceneRuntimeMutation与Property Registry校验/通知，不走EditorCommandStack或污染Authoring Undo。
同ID移除再添加、旧Scene/Stop/Script卸载后的引用拒绝；不能仅检查PlaySession漏掉RuntimeEpoch变化。
Pause沿用现有回调/队列策略，不另开不受控逐帧脚本链。

NativeManagedBridge当前ABI为7，新增函数表/结构时原生、ScriptHost、ScriptCore和尺寸/版本测试必须一起更新；
采用显式版本化窄请求/响应，不把组件裸指针或C++内存布局传到托管层。
可以复用现有桥传输封装，但不把灯属性硬塞进命名为UI/InputField的JSON入口；
若新增ABI字段则递增版本并拒绝旧组合，不能声称ABI无需改就已有灯读写能力。
Play运行改变只影响运行Scene；Stop按原authoring snapshot恢复新组件配置，密码/UI生命周期不在本轮变更范围。

## 8. 实施批次与实际文件范围

| 批次 | 主要文件范围（新增名为建议） | 交付门槛 |
| --- | --- | --- |
| A 数据/编辑契约 | 新scene/PointLightComponent.*、SpotLightComponent.*及共享窄校验值模块；Component.h、ComponentProperty*、ComponentSnapshot*、Scene.cpp、GameObjectSnapshot.h、GameObjectSubtreeSnapshot*、SceneAuthoringSnapshot/RestoreTransaction、PrefabAssetSerializer；ComponentDescriptorRegistry、Point/Spot Drawer、InspectorPanel/Coordinator、HierarchyPanel/Presentation、EditorI18n、CMake | 无GPU先测默认/非法值/角度pair、Scene/Prefab兼容、创建/删除/复制/恢复、Undo/Redo、Play恢复；禁止只有Inspector能调但不能保存 |
| B 世界数据/裁剪 | SceneRenderData、Scene发布/运行cached patch；新scene/LocalLightViewBuilder.* | 独立数学/排序/限额/Scope/父级变换测试，无Vulkan/Editor依赖；确认Lighting副作用隔离 |
| C GPU/材质 | 新rhi/vulkan/VulkanLocalLightSystem.*；VulkanRenderer布局/池/绑定/生命周期窄接点；mesh.frag；CMake及GPU测试 | 同一shader覆盖普通Mesh/Model/Chunk/instanced/indirect回退；0灯方向光阴影像素回归，多视图image同步验证 |
| D 托管/Player | RuntimeBehavior/SceneRuntimeMutation、NativeManagedBridge、ScriptHost桥、ScriptCore灯引用；PlayerBuildPreflight、PlayerSceneSession、PlayerRuntimeContext、PlayerDataBuilder、打包清单与测试 | 原队列/身份校验，原生托管ABI一致，真实发布包Scene+Shader运行，Stop恢复 |
| E 回归/预算 | tests/scene、tests/editor、tests/rhi、tests/runtime、tests/build、托管测试；architecture/editor-progress/本文接续记录 | CTest与Editor/Player/托管Debug，Shader编译/Validation；固定场景Release测量和集中人工验收，准确列未执行项 |

A阶段添加新组件时须同步调整Player白名单/预检或明确阻止未完成能力发布，不能允许打出静默缺灯包等到D才发现。
若只改mesh.frag，正式打包仍使用原mesh.frag.spv文件名，无需虚构新的必需Shader；
但必须检查CompileShaders、Editor构建清单、Player模板安装、PlayerDataBuilder必需文件和PlayerRuntimeContext校验，
用发布包实际文件验证。新建Shader文件才逐项更新全部清单。
不更改模型资产/Chunk payload格式、UUID或导入设置；图标优先复用既有灯图标，不复制Unity品牌资源。

## 9. 验证计划与主要风险

自动测试需覆盖：

1. 默认、边界、NaN/Inf、缺字段/未知版本、inner=outer/inner>outer、0强度/禁用；距离0/近距/Range±epsilon、背锥/内锥/半影。
2. 父级平移旋转/非均匀/镜像/shear、Range不随Scale改变、非法Transform；运行父级移动、reparent、render-only插值不留旧灯。
3. 灯中心在屏幕外但Range覆盖视锥仍入候选；近远面/Vulkan Y flip、不同Scene/Game相机；无相机/零extent安全0灯。
4. 0/1/32/33/256/257/1024/1025灯、稳定key tie、容器重排、同对象Point+Spot、不活跃/删除/同ID跨Scope不串灯；超限诊断准确。
5. 独立组件Snapshot、原子角度pair命令、连续预览一次历史、Escape、Undo/Redo、Scene/Prefab/子树复制/删除恢复、Play/Stop恢复；原方向光ID/值/阴影代际不变。
6. std140 sizeof/offset/count零初始化；每view×image独立数据；image复用/resize/交换链重建、Scene切换/Shutdown无过期descriptor/在途覆盖。
7. GPU像素：固定平面/球、单Point/Spot衰减和半影、真实材质/法线/alpha/双面、两个彩色灯叠加、局部项不被方向阴影错误乘暗；原方向光无局部光前后对照。
8. 普通Mesh与导入Model、已发布Chunk/LOD、instanced/indirect/回退一致；加灯不增加几何draw次数/需求/强载高LOD，0灯图像不变。
9. Native/Managed参数、旧ABI拒绝、generation/组件identity、排队apply时失效、Pause/Stop、脚本卸载；运行改变不进入Scene Undo。
10. Preflight/Player白名单与保存完整性、缺/旧Shader拒绝；Editor与独立发布Player真实场景和打包资源，而非只有源码目录Shader测试。

复用现有DirectionalShadowViewBuilder/Material/ShadowCasterCollector/VulkanDirectionalShadowSystem回归，
以及ComponentPropertyRegistry、SceneComponentMutation、Prefab/Play快照、Inspector/Hierarchy、NativeManagedBridgeAbi、
PlayerBuildPreflight/SceneSession/DataBuilder/BuildService测试目标；以实施时 `ctest -N` 为准，不预报未运行数量。

风险与留白：

- 材质是简化前向/LDR，强光饱和、非物理高光及最终色彩路径差异仍在，不用新灯掩盖或顺带重写。
- Forward最多32灯循环与工业模型透明overdraw可能昂贵；先按预算实测，不因超预算直接升级渲染架构。
- Source上限与视图选灯近似有可见换灯风险；所有截断均可诊断，不能宣传无限灯数。
- Scene缓存局部patch、Play恢复和多视图image key漏接比公式更容易造成旧灯/串灯，应先测再接GPU。
- 本轮没有运行新的CTest、构建或视觉验收，因为只新增设计文档；上述为后续门槛，不是已通过结果。

## 10. Unity参考边界

只参考功能模型：Point为有位置/范围的全方向光，Spot为有位置/方向/范围的锥形光，暴露Color/Intensity及内外角。
Unity 6 URP文档列出相应属性；innerSpotAngle API还注明SRP使用范围，说明不同管线不能机械视作同一实现。
本方案的单位、轴、衰减、默认值、限额与排序均是SenTwin明确选定的契约，不宣称复刻Unity默认画面或内部算法。

- [Unity 6：Types of Light component](https://docs.unity3d.com/6000.0/Documentation/Manual/Lighting.html)
- [Unity 6 URP：Light component Inspector reference](https://docs.unity3d.com/6000.0/Documentation/Manual/urp/light-component.html)
- [Unity 6：Light.innerSpotAngle](https://docs.unity3d.com/6000.0/Documentation/ScriptReference/Light-innerSpotAngle.html)

未读取或复制Unity源码，也未引入其品牌资源。本阶段到此为止，不开始实现局部光或重做方向光阴影。

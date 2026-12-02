# SenTwin PBR 与基础环境光照自动收尾

接续（2026-11-14）：下文保留的三项Inspector历史失败已在[提交前定向修复](integration-acceptance-inspector-20261114.md)中复现并处理，
原三项3/3、相关17/17通过；用户授权逐图审阅后定向更新基准，容差与状态断言未放宽。PBR人工A/B仍未因此通过。

2026-11-08。接续[PBR工作流集成](pbr-workflow-integration.md)、[IBL接入](ibl-rendering.md)和[HDR显示](hdr-display-pipeline.md)。
**集中手动验收A/B未收到用户反馈，保持待验收；自动测试、开发者观察、Shader编译均不替代用户验收。**
本轮不修改正式材质/光照/LOD算法，只补测量夹具、正式材质Alpha像素断言和文档。保留已有工作区，不暂存、不提交。
不清用户Library、不删.meta、不改原Scene、不全量Reimport，不将本批视为原空Scene FPS问题的完整解释或解决。

## 唯一正式颜色/HDR链路

| 边界 | 当前契约与源码 |
| --- | --- |
| 作者颜色 | 材质/方向/点/聚光RGB是场景线性sRGB/Rec.709 primaries；Inspector以Linear Float数值编辑，不把线性值乘255冒充感知Hex。旧值不批量转换，灯强仍为非物理相对单位 |
| 颜色贴图 | BaseColor/Emissive RGBA8 sRGB Artifact→SRGB VkFormat采样，只解码RGB，Alpha不解码；正式Shader不再pow一次 |
| 数据与顶点 | Normal/M/R/MR/AO为Linear UNORM；MR固定B/G、标量R；导入顶点色保留原线性乘色策略，不再无条件解码 |
| 环境源 | 支持的Radiance RGBE直接float解码→离线RGBA16F Cube/LUT；不经8bit中转，不从HDR缩略图反推光照输入 |
| 表面求值 | `material_surface.glsl`共享材质、独立UV0/1变换、世界法线与视线；直接光共享`pbr_lighting.glsl`，IBL共享`environment_lighting.glsl` |
| 线性照明 | GGX直接光+全局静态IBL+Emissive；AO仅间接漫反射，方向阴影仅对应方向直接光；有效环境替换简单ambient，非重复叠加 |
| HDR场景 | Scene/Game各自RGBA16F（能力后备RGBA32F）、MSAA1；Mask先discard、Blend在HDR内按原srcAlpha/oneMinusSrcAlpha混合，再进入显示变换 |
| 曝光/色调映射 | 原每视图显示Pass：`linearHDR × 2^EV`→选定FilmicFit或LegacyClamp；EV[-16,16]，数值有限/负值保护在共享函数中，非自动曝光 |
| 显示编码 | `view_display.frag`输出display-linear，SRGB显示附件编码一次；ImGui/Player再采样该SRGB图时硬件解码，写SRGB交换链再编码，不额外Gamma。Player present Shader仅采样、不另做tone map |
| UI/辅助 | HDR天空参与场景曝光；Grid、World UI、描边和Overlay按原曝光后/Unlit顺序合成，World UI借用原场景深度。不把UI当PBR表面 |

FilmicFit是Narkowicz 2016 ACES曲线近似，**不是完整ACES色彩管理**。旧Scene可继续LegacyClamp，旧灯光强度未迁移成Lux/Lumen。
交换链要求sRGB格式+SRGB_NONLINEAR；不支持的表面明确失败，没有宣称非sRGB后备已实现。当前是SDR输出，不是HDR显示器输出。
半透明排序沿原对象/Chunk策略，不宣称精确逐三角透明排序/OIT或完整玻璃材质。

## 当前能力及保留边界

- 标准Metallic/Roughness单次散射GGX直接光：Trowbridge-Reitz D、精确separable Smith、Schlick、Lambert分能；F0=.04与金属BaseColor混合，r最低.04、alpha=r²。
  Directional/Point/Spot共享同一BRDF，点光距离窗、聚光锥形和32局部光预算不变；只有已有方向光阴影。
- 静态全局IBL：diffuse保存E/π、prefilter Cube按反射方向/粗糙度采样、LUT组合F0*A+B；漫反射与镜面/天空共用逆Y旋转和gain。
  AO不遮直接光、间接镜面或Emissive。环境不感知墙壁，室内漏光是能力边界，不等于局部遮挡/GI。
- 法线矩阵用CPU逆转置；GPU仍用Normal专用UV屏幕导数TBN，+Y green，保留镜像UV/负缩放/真实双面与退化安全处理。
  Artifact可保存Tangent但正式Vertex尚不消费，不宣称完整MikkTSpace；Normal/AO可编辑Strength仍未提供。
- 独立`.mat` v3线性HDR Emissive Color/Intensity，兼容v1/v2原贴图亮度、UUID和原子保存；导入`.material`已有因子贯通。
  材质内容Undo未实现；对象绑定和Scene环境/显示仍走原命令，二者不混用。Emissive不包含Bloom或照亮其他对象。
- GPU材质球复用正式颜色/HDR/GGX/IBL，但使用固定中性C=.18环境、固定灯光/独立相机、0EV/FilmicFit。
  Key含固定环境/显示配方版本、内容和相关依赖代际；不承诺与任意Scene光照逐像素相同。
  Model Project缩略图和CPU材质fallback仍简化，不能算正式PBR预览一致性通过。

**未支持**：完整GI、动态或局部反射探针/盒投影、SSR、自动曝光、Bloom、完整ACES、局部点/聚光阴影、Shader Graph及高级材质模型。
未新增Deferred/Clustered/RenderGraph、SSR、Transmission/Clear Coat或实时场景环境卷积。

## 生命周期和静态审计

`EnvironmentImportJob`只用于显式离线/Editor导入；正式Renderer环境更新不调用解码卷积。Player不执行Editor导入/预计算。
运行时复用原TextureSystem/Residency/UploadQueue，四图完整就绪才发布；同Scene加载中可用上一完整集合，终态Missing/失败采用明确简单回退，保留UUID。
Project UUID、Scene scope/lifetime、Artifact Registry generation及请求代际共同拒绝旧结果；跨Scene不得沿用旧作者环境。
旧GPU上传允许安全完成，但过期结果不能重新绑定新Scene；descriptor帧槽pins、Fence和原退休机制决定实际释放。

运行帧使用future零超时查询、原上传完成集合和有界预览服务；确定性Failed不会被可见单元格每帧重排，取消不伪装成Failed。
预览需求释放/宽限、Inspector优先、完整Chunk发布和GPU预算规则保持原实现，稳态不重新准备/校验全部几何。
环境gain/yaw或EV只更新常量，不重新创建RT/pipeline或逐帧写盘。

这里的“无新增GPU等待”不等于引擎全程零等待：原帧槽Fence、首次Editor呈现、swapchain重建和Shutdown仍保留既有安全等待。
`VulkanEnvironmentSystem::cleanup`等待CPU取消/drain仅在生命周期安全点；不将它写成逐帧GPU等待。
测试夹具自己的readback/Fence和同步资源释放不是生产帧实现，也不计入GPU timestamp区间。

## 验证覆盖索引

| 范围 | 自动证据入口 | 不可替代的待验收项 |
| --- | --- | --- |
| 颜色/数据/Alpha | TextureColorSpace、PointLightValidation真实GpuTexture+正式Shader；CPU参考与GPU像素 | 跨设备/编辑器颜色观感 |
| 金属/粗糙度/法线/AO/自发光 | PbrLighting、SurfaceNormal、PointLightValidation、MaterialAsset/Inspector/PbrWorkflow | 实际项目艺术效果与内容适配 |
| 三种直接光/方向阴影 | PointLightValidation及DirectionalShadow View/Material/Caster/System | 工业模型接缝、阴影观感 |
| Mesh/实际Model/Chunk | Assimp实际导入2Chunk，indexed/instanced/indirect正式Shader像素；ModelInstance | 大模型LOD/流式性能不在本轮 |
| Alpha/双面/负缩放 | 正式Mesh Mask拒绝/保留/精确阈值；真实Blend pipeline的HDR(4,2,1)×.5=(2,1,.5)；原镜像/双面像素 | 复杂交叉透明排序 |
| HDR/显示/UI | ViewDisplayValidation真实RGBA16F混合/EV/双视图/采样编码/队列帧/resize；WorldUI/RuntimeUI像素 | Editor全控件、Grid/描边全部样式和设备表面矩阵 |
| 材质球 | ModelPreviewValidation真实共享Shader、预览相机、LUT参考、HDR透明混合、预算和Fence | 与任意Scene不同固定光照并非缺陷 |
| 环境切换/缺失/取消/Shutdown | Environment/EnvironmentSessionValidation/PbrWorkflow，旧代际拒绝、实际文件缺失和显式重试、上传中drain | 长期压力与所有驱动时序 |
| 发布/Player | PbrPlayerPublication、原MaterialPlayer/PlayerData/Preflight/Service、包内正式SPIR-V GPU像素 | 新一轮独立Player桌面完整操作和用户验收 |
| 稳定性 | PreviewService/ApplicationSession、TextureMaintenance：失败数千次不重试、需求取消、描述符冷却回收 | 非工业压力/长期泄漏专项 |

不将历史桌面截图或Shader编译当成上述所有项通过。11-04实际Player观察仍是历史证据；本次用户手验反馈尚缺。

## 测量方法

本轮只扩展现有PointLightValidation夹具的`--pbr-benchmark`，正式SPIR-V与原RT/display类复用，不建立第二个Renderer。
测量模式显式关闭Validation；正确性另用开启synchronization validation的GPU测试执行。

1. IBL增量：512×512、RGBA32F、MSAA1、固定实际导入quad（2Chunk的完整索引）、同一相机/一盏方向光、0局部光，m=.5/r=.5。
   简单环境与真实RGBA16F Cube/LUT IBL交错采样，每组40次预热、200次记录；GPU时间仅包围mesh render pass，排除预计算、上传、readback和CPU等待。
   这不是1920×1080生产场景成本，IBL也不是额外每灯重绘Pass；差值只代表这个受控采样。
2. 新显示Pass：1920×1080，每视图独立HDR/显示目标，MSAA1，固定HDR(4,2,1)，FilmicFit，EV -4..+4，分别1/2视图。
   每组40次预热、200次GPU timestamp；source clear/init不计入，完整显示Pass及其依赖计入；无窗口、VSync、DPI、ImGui或工业内容。
3. HDR内存：读取实际`vkGetImageMemoryRequirements.size`，按HDR颜色+显示颜色+唯一共享深度相加；不是仅宽高乘字节，也不是整张卡VRAM。
   不含交换链、阴影、Hi-Z、纹理/预览池和driver堆开销；两视图相加而不重复算borrowed depth。
4. 资源稳定：400个mesh样本中fixture buffer/image/shader数量与环境upload/submission计数不增长；400个显示样本中RT身份/内存需求不变。
   这不把每次测试提交新建的测试command/Fence当成生产分配，也不冒称全面长期泄漏检测。
5. 环境峰值：`SenTwinEnvironmentMeasurements <新绝对目录> <512|4096>`，每个新进程生成自有RGBE半球测试图，调用原完整导入/原子发布。
   Source 512×256或4096×2048；Standard cube128/diffuse16/LUT64/samples128。记录准备、发布、实际payload与OS进程PeakWorkingSet/PeakPagefileUsage。
   后者是进程峰值工作集/commit（含DLL/CRT/导入与发布），不是精确函数堆、GPU显存或磁盘换页量。
   源文件刚写入，OS文件缓存为热；“新进程”不冒称OS冷缓存，未做冷启动FPS比较。

## 2026-11-08 实际结果

设备：Windows x64、Ryzen 7 5800H（16逻辑CPU）、NVIDIA GeForce RTX 3060 Laptop GPU、驱动610.74。
Release `/O2`，GPU timestamp period=1ns、64有效位；三次新进程、每组40预热+200样本。
测量时没有运行SenTwinEditor/Player、构建或CTest；未锁频/改功耗策略。第一次前P8/47°C/210MHz，
三次结束为P0/51–52°C/2002MHz（显存7001MHz），端点功率22.00–45.20W；这是前后快照而不是连续功耗采样。
OS、驱动和Shader缓存并未清理，后两次含热进程外缓存因素，不能称为OS冷缓存或跨硬件保证。

### GPU耗时与目标内存

| 正式Shader/Pass样本 | 第1次p50 / p95 ms | 第2次p50 / p95 ms | 第3次p50 / p95 ms |
| --- | --- | --- | --- |
| 512² Mesh简单环境回退 | .038432 / .051456 | .037152 / .037760 | .037696 / .039008 |
| 同Mesh静态IBL | .044512 / .059168 | .043136 / .044192 | .043968 / .045408 |
| 1920×1080显示Pass，单视图 | .038432 / .039392 | .038688 / .039456 | .038656 / .039808 |
| 1920×1080显示Pass，双视图合计 | .076896 / .078176 | .076864 / .078272 | .076960 / .078240 |

IBL不是新全场景Pass：上表交错样本p50差约.006ms，只代表2Chunk quad的这个受控片元负载，不外推工业模型成本。
显示Pass源为固定HDR清色，没有窗口、DPI、VSync或Editor布局；**不是完整Scene/Game/Player帧时间，不提供FPS承诺**。
CPU提交、测试Fence/readback不在GPU计时内。正式主窗口GPU整帧、跨设备、长时间功耗/温度稳定性本轮未测。

实际附件为RGBA16F（VkFormat 97）、D32F（126），MSAA1。每视图HDR allocation requirement=17,694,720字节（16.875MiB），
display=8,847,360（8.4375MiB），唯一深度=8,847,360（8.4375MiB）；合计**33.75MiB/视图、67.5MiB/双视图**。
不重复算display借用的深度；不是进程/显卡总内存，也不含driver保留堆或交换链。
三次各400个mesh有效样本没有新增fixture buffer/image/shader或环境上传；预上传集合125,936字节。
各400个display有效样本遍历EV -4..+4，RT image身份和实际内存需求不变。
这证明这些固定资源的稳定性，不宣称包括生产所有descriptor/所有资源的长期零泄漏。

### 环境预计算峰值（CPU）

两个自有RGBE输入都含最大4的线性HDR，Standard输出1,880,048字节（1.793MiB），max half=4；
无已有导入产物，每个样本新目录/进程，含首次共享LUT生成。结果不是缓存命中性能。

| 源样本 | 三次准备ms | 三次原子发布ms | 解码RGB float | 进程峰值工作集范围 | 进程峰值commit范围 |
| --- | --- | --- | --- | --- | --- |
| 512×256，RLE文件11,313B | 2091.82 / 2165.68 / 2287.01 | 130.352 / 105.885 / 125.345 | 1.5MiB | 41.00–41.36MiB | 28.32–28.36MiB |
| 4096×2048，RLE文件548,915B | 3042.11 / 2973.91 / 3054.03 | 127.116 / 145.681 / 137.782 | 96MiB | 130.91–131.25MiB | 118.10–118.12MiB |

基线工作集约22.4–22.85MiB、private commit约9.64–9.69MiB。峰值由Windows进程计数器记录，包含运行库与发布开销，
并非从文件压缩大小猜测，也不是函数独占内存；prepare peak与完整进程peak都保留在原始日志。
源由本进程刚写入，OS缓存热；没有执行OS冷盘、最大质量档或多个并发导入的性能测量。
原每Project单导入/取消/预算规则不变；本轮未把约2–3秒预计算搬到运行帧。

### 自动回归、构建和发布

- `pbr-final-acceptance-ctest.log`：相关Debug CTest **33/33，66.17秒，0失败**，不是全仓库通过声明。
  包含托管、ABI、颜色/法线、三类灯/方向阴影、正式Model/Chunk像素、HDR显示、Preview失败/取消、
  真实环境Missing/重试/Scene切换/在途退休、材质文件失败恢复和实际Player发布。
- Debug Editor、Player、CompileShaders独立命令退出0：`pbr-final-acceptance-clean-debug-build.log`。
  原ScriptCore/Host/Compiler/Tests增量构建0警告/0错误，托管与生命周期CTest也通过；无ABI变更。
  测量工具改为显式`EXCLUDE_FROM_ALL`后最终增量构建也退出0：`pbr-final-last-debug-build.log`、`pbr-final-last-release-build.log`；
  它不进入产品默认构建或常规CTest，不增加运行帧工作。
- Release测量目标构建退出0：`pbr-final-acceptance-release-build.log`，原测试源保留`/UNDEBUG`会产生D9025宏覆盖警告，
  不改变产品Release宏。没有用历史Release Editor/Player二进制冒充本轮重建或主窗口性能验证。
- Debug正式mesh、display、材质球、环境session、UI和纹理维护GPU夹具均记录Validation errors=0。
  Release再单独开启Validation执行正式像素断言，`pbr-final-release-validation.log`退出0、Validation errors=0。
  两条Steam Overlay/Fossilize JSON缺失loader消息仍存在并单列，没有屏蔽、计入应用Validation或假称设备环境完全干净。
  测量模式Validation明确关闭，不能拿测量日志的零计数替代上面的正确性运行。
- 本次新隔离项目/包：`build/pbr-b63c2555/{Project,Player}`。正式BuildService/Preflight/DataBuilder发布、
  暂移开此夹具Assets/Library后从包加载Scene及环境四图再恢复；包包含26个SPIR-V，像素夹具从包内加载实际使用的正式Shader执行。
  包含23个独立`.mat`、1个导入`.material`、1个Model、6个Texture（含环境四图和LUT）、1个Environment、1个Scene，
  builtin primitive按原身份恢复；含License/字体/托管依赖，无作者`.hdr`/`.meta`或源码绝对路径回退。
  证据：`build/pbr-b63c2555/{publication-result,published-shader-validation}.txt`。
  这是包闭包、PlayerSceneSession和真实GPU包Shader验证，不是本轮独立Player桌面视觉/退出验收。

首轮组合Debug构建曾因新增夹具Vertex初始化编译失败，修复后测试目标及独立产品构建均退出0；原失败日志保留，
不将`pbr-final-acceptance-debug-build.log`总体退出1写成全命令成功。没有修改生产Shader或像素公差来迎合结果。

### 扩大Inspector回归：3项历史失败仍复现

重新构建当前`SenTwinPrefabDataTests`后执行6项，`pbr-final-inspector-ctest.log`：3通过、3失败，3.34秒、CTest退出8。
CameraLightDrawer、LocalLightData、AssetInspectorPanel通过；**本轮合计39项不同CTest为36通过/3失败，不是全绿**。
构建退出0，另有MSB8015（旧CL tlog无效导致强制重编译）警告；未清构建缓存掩盖它。

| 失败 | 本次证据及处理边界 |
| --- | --- |
| InspectorPanel | `tests/editor/InspectorPanelTests.cpp:365`仍要求旧`Missing or unavailable asset preview`，Panel当前明确显示`Preview missing`；未为本轮通过而改文案/弱化断言 |
| InspectorResource | 损坏`.mat`后显式`reload_material_assets()`/Refresh不能维持已知Registry身份+ParseFailed断言；扫描器反序列化失败不登记该条目，后续reload移除错误/缓存。这是实际失败安全缺口，不归类为无害快照差异 |
| InspectorUi | `01-initial`比较失败，221,614个差异像素；已查看本次actual与原golden，包含新增Missing状态/共享编辑提示、默认→紫红回退、Linear Float代替旧Uint8、旧Texture Slot移除及布局变化，未批量重录基线，也未把全部差异自动判为正确 |

截图与环境证据：`build/sentwin/Testing/InspectorUi/17941086186064127/`，1000×1200、DPI1、Inter14px、ImGui1.92.8、
无比较mask，隐藏OpenGL测试窗口，不是正式Vulkan材质画面或用户人工反馈。
这三项在11-02颜色空间记录中已有失败，本轮仍复现；未做干净工作区前后归因，不宣称由本轮引入或已经修复。
保留用户已有Registry/Inspector改动，不在PBR收尾顺带重构其修复路径；**整套工作流验收仍有这三项未通过**。
InspectorResource在该断言后提前结束，其后断言不能计为本次已执行通过。

### 日志与剩余验收

原始测量位于`build/sentwin/pbr-final-{benchmark,gpu}-{1,2,3}.log`和`pbr-final-env{512,4096}-{1,2,3}.log`。
测量入口为测试代码，不进入Editor/Player运行帧；新建隔离输出保留，用户项目未改动。

**人工验收A/B仍待用户反馈。** 本轮没有重跑完整Editor新控件鼠标交互、最终示例布局桌面视觉/正常退出、
独立Release Player桌面性能、跨GPU/驱动、复杂透明排序、长期压力或工业大模型性能。
11-04桌面观察仅为历史记录，不抬升为本轮用户通过。
历史[颜色空间扩大回归](material-color-space.md#扩大回归仍未通过没有批量更新基线)中三项Inspector问题本轮仍复现，详见上节，
不被33项定向绿灯抹去、不批量重录基线。本批PBR测量不解释或宣告解决原空Scene FPS残余。

继续使用[集中手动验收B](pbr-workflow-integration.md#一次集中手动验收-b)的一次完整流程，
本轮对应的新隔离Project为`build/pbr-b63c2555/Project/PbrLab.project`，包为同根`Player/SenTwinPlayer.exe`。
一次性反馈即可；保持“定向PBR验证完成、扩大回归3项未通过、人工待验收”，不自动扩展渲染功能。

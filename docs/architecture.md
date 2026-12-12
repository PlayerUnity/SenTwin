# SenTwin 架构说明

## 模型 Prefab 与可编辑零件（2026-12-08 目标）

新导入的模型采用 Unity 6 的模型 Prefab 工作流。导入生成只读模板，放入场景时复用 Prefab 命令创建真正可编辑的 GameObject 子树。场景独立保存子对象身份、摆放和覆盖。重新导入按稳定节点身份合并模板变化。生成模板和场景子对象共同引用原有网格、材质与分块渲染资源。

现有 ModelComponent 模型实例由兼容路径读取。显式转换可将已放置模型迁移到新的实例结构。下文日期段落记录已交付的实现。后续开发以[模型技术方案](model-import-architecture.md)和[分阶段实施路线](model-prefab-implementation.md)为准。

## Player 单场景替换与最终验收（2026-12-01）

正式包复用 Build Settings/Manifest 的唯一启用 Scene 列表及依赖闭包；StartupSceneUuid 只用于首次启动。
PlayerSceneSession 维护真实活动 UUID、Play/RuntimeEpoch/Physics generation，Behavior、Physics、UI、相机和异步发布读取同一活动身份。
候选只在后台读取/解析/CPU 校验，主线程复用原加载器构造；成功 present 后的原帧预算边界才停止 A、退休旧借用并接纳 B。
Scene/AssetManager 地址、窗口和 Device 保留，共享缓存复用；其他帧槽的引用与原 Fence/延迟退休不变，没有切换专用全局等待。
退出前失败/取消保留 A；退出后的必要初始化失败清理 B 并进入明确致命状态，不伪称无损恢复。

ScriptCore SceneManager 经原 Native/Managed 回调作用域网关请求/查询/取消，ABI/API 9 严格匹配。
有界值记录不保活旧脚本；B 从自己的生命周期进入。Editor Play 返回 NotSupported，不操作作者 Scene。
当前支持的是单个活动场景的替换，不支持叠加场景、常驻对象、转场动画或 Editor Play 内切换。
阶段、首次有效 present 与最高质量资源驻留分开，原子构造/初始化仍可能产生长帧。
最终验收区分自动回归、独立进程窗口验证与用户手验，见[验收记录](runtime-scene-switch-acceptance.md)、
[实现边界](runtime-scene-switch-plan.md)及[C# 接口](csharp-scene-api.md)。以下日期段落为历史快照。

2026-11-30：[基础 PBR 工作流](pbr-foundation-workflow.md)补齐 Normal/AO 强度：作者 `.mat` v4 与导入 CPU 材质统一进入现有材质 Descriptor UBO，正式 Shader、GPU 材质球和 Player 共用。
环境绑定状态由现有 Renderer 会话发布，Editor 只消费匹配 Scene scope/lifetime 的值；后台 HDR 预计算、上传和资源退休仍由原所有者负责。

2026-11-22交付验证：[方向Mask/阴影CPU最终验收](local-shadow-final-acceptance.md)区分正式GPU夹具、发布包Shader和真实Player进程，
记录独立工程、原始前后测与资源边界。自动33项通过不等于用户视觉通过；当前仅安排该页一轮集中手验，不扩展阴影算法或Scene/模型调度职责。

## 阴影候选共享与Point收集前复用（2026-11-22）

现有Collector拆分prepare/filter；Renderer在最终Scene发布后创建本次命令录制私有的懒准备候选快照，方向/Spot/Point共享源枚举、驻留观察和查找，
不共享最终光视锥/面结果、不按主相机可见性剔除。快照借用的Component/Model指针不跨帧保存，不拥有Scene或新增LOD需求。
Point在六面筛选之前用当前精确深度依赖及保守影响盒检查完整缓存；未变跳过六面CPU收集，变化仍完整六面发布，未知Alpha安全无影。
Scope、稳定灯/资源owner、slot generation、驻留几何/LOD/Bounds和Mask代际保留原所有权；不将颜色/强度/接收Bias算作深度失效。
原GPU布局、选灯/面数/显存预算、能力降级和Fence退休不变。Spot/方向更新规则不在本轮改写；仍有一次当前候选/依赖检查，不是重型空间索引或零维护缓存。
两步独立Release样本、计数口径和自动测试见[阴影CPU审计接续](shadow-correctness-cpu-audit.md)。

## 方向光 Mask 深度材质（2026-11-21）

方向光复用Spot/Point当前材质/驻留Chunk解析，保留原Opaque vertex-only批次；Mask使用原Alpha Shader/材质Descriptor及同一有界帧槽arena。
无新材质格式、TextureManager、主场景binding或PBR算法；Blend统一不投影，未知Alpha清图且状态变化告警。实现、兼容变化与GPU证据见[方向Mask](directional-shadow-alpha-mask.md)。

## 无变化帧维护与Profiler最终回归（2026-11-19）

CPU Asset Cache的字节/条目统计增量维护，引用明细仅显式采样；超预算回收游标每轮最多64项，释放前重验引用。
Preview原CacheEntry按状态转移维护摘要，原队列元数据增量计费；缓存压力共用每帧64项公平检查，不以限释放数量冒充限检查。
Registry分片、PendingChunk及按灯/面ShadowCaster收集发布真实访问量，不改变阴影/LOD算法或原Fence安全点。
最终回归、A/B/C/D诊断开销口径及未迁移任务见[最终回归记录](profiler-final-regression.md)。人工B待反馈，原工业空Scene问题未关闭。
相关CTest41/41、Debug Editor/Player/托管、Release测量及独立发布运行通过；四项真实Vulkan Validation错误0，环境Loader消息分列。
已接准入仍只有Model读取、Texture解码、Preview准备；主线程四lane共同实际计费，不把所有async搬入新Executor。
Player一次导出沿原Recorder/Exporter，1024/128帧容量不扩大，不改变Pass/等待；内存按Owner/别名/未知分列，不相加当RSS。
当前Release样本仍有数百ms不可拆提交、Inspector主要CPU成本及大型预览预算拒绝，不能用稳态均值隐藏加载尖峰。

## 资源主线程提交（2026-11-18）

Renderer 所有的值型 ledger 组合原 FrameWorkBudget：选定 Model/Texture/Preview 完成泵与上传 CPU 段共享实际耗时，
完成泵共用 2ms/32 步，整体 18ms 软准入，保留 Model 16ms 与上传 4ms 原子/字节配额，不把 CPU/GPU/内存合并。
跨帧轮转首步、原计划完整发布、原结果 lease/取消代际与 Fence 退休不替换；完成队列水位反压原生产者。
FrameDiagnostics 记录每帧实际提交，Profiler 观察上一完整 Renderer 帧及等待/字节/原因，非拥有 TLS 仅作帧内路由。
范围、未迁移项、测试与精确语义见[提交预算](resource-commit-budget.md)；不是原 FPS 或人工验收已解决声明。
最终24/24定向CTest、Editor/Player/依赖Managed Debug通过；六项核心各重复5次通过，三项真实Vulkan Validation错误0，Steam Loader环境消息另计。

## 资源后台工作准入（2026-11-17）

在原 Texture/Model async 与 Preview Worker 前接共享值型 permit，不建 Executor，不持 Scene/AssetManager。
按硬件留余量的总槽、CPU/I/O、类别额度、描述符计数/估算字节与工作预留；Queued/Granted/Running/结果保留分开。
原 Owner 继续决定共享消费者、取消、代际、主线程提交和 GPU 退休；Profiler 只低频观察进程/分类估算，不把它们冒充实际 RAM。
Model 上游意图队列、Import/Scene 验证等未迁移项与内存未知边界明确保留；不是整个引擎统一有界已完成的声明。
实现、配置和逐项 async 审计见[有界准入记录](resource-work-admission.md)。人工 A 和原 FPS 残余状态不变。
本批22/22相关CTest、Editor/Player/依赖Managed Debug通过；三项真实Vulkan夹具Validation错误0，既有Steam Loader环境消息分列。

## Profiler面板（2026-11-17，集中手验A待反馈）

独立ProfilerPanel消费原FrameDiagnostics只读快照；ProfilerSession在宿主泵最多4Hz冻结，ProfilerModel做有界投影，EditorLayer只接线和转发。
帧总览、CPU包含/独占、GPU提交/完成/视图/灯面实例、TaskId详情与Owner预算各自保留时间/范围语义，不相加重叠区间，不从历史条目消失推断任务完成。
UI最多1024曲线点、512个TaskId及64详情事件；隐藏不自动冻结，暂停只冻结显示。清空在原宿主边界推进诊断代际，不清缓存或取消领域任务。
原TaskTrace增加进程范围的按类型轻量计数；Owner预算取原服务已校验配置，未发布额度和字节显示N/A，不创建调度权威。原冻结/单writer导出升为schema v3并保留v1/v2字段。
相关10/10 CTest、Editor Debug通过，两项Profiler测试各重复5次通过；真实Query Validation错误0。未进入调度修改，不宣称Release开销或原空Scene FPS已解决。
实现、缺失额度/内存语义和一次集中手动验收A见[Profiler面板](profiler-panel.md)。收到反馈前不标人工通过。

## GPU Timestamp采集（2026-11-17）

沿Renderer原QueryPool、2帧槽位和Fence扩展有界实例采集；非拥有适配器不创建第二份生产帧池或同步等待。
96实例/槽、384个Query，按真实Directional/Spot/Point面、Scene/Game、Compute、UI、HDR和离屏预览录制，未执行与N/A保留原因。
Recorded与成功Submitted分离，保留提交/完成帧、队列、Scene/Project代际、视图和延迟；原Fence完成点bulk availability读取，不跨队列拼绝对时间、不相加重叠区间。
FrameDiagnostics追加128 GPU帧历史和schema v2冻结导出；开关不改变Pass顺序，原Hi-Z策略计时仍独立运行，缺失计时不当作0。
13/13定向CTest、真实Query/正式Spot/Point同步Validation、30个SPIR-V与Editor/Player Debug通过。
Release小型负载测得非零开销，并非完整Editor性能结论；配置、数值和未执行项见[GPU采集记录](gpu-timestamp-capture.md)。原空Scene残余与PBR/阴影人工状态不变。

## CPU性能与后台任务采集（2026-11-17）

沿原FrameDiagnostics单调时钟/Scope扩展包含与独占时间、有界1024帧历史、4096任务事件和只读冻结快照。
原16个context窗口和大历史只有单份宿主存储，worker不复制大TLS；任务事件使用32×256固定SPSC槽，满则计Dropped，不串行化全部worker。
TaskTrace只记原ticket/control的值型身份、阶段、时间和已知字节；不保活Scene/Asset/结果、不改变调度/发布/取消权威。
Editor与Player接宿主输入/更新/等待/Present/主动sleep；Editor面板按真实调用边界分层，不重复求和父inclusive和子exclusive。
View菜单提供开关与单次后台JSON导出，导出只读冻结值、不逐帧写盘，不新增GPU等待。细节、阶段边界、未知内存和测试见[CPU采集记录](cpu-diagnostics-capture.md)。
本批14/14定向CTest、Editor/Player Debug通过；未测Release开销，不宣称原空Scene FPS已修复，既有PBR/阴影人工验收状态不变。

## 局部阴影交付回归（2026-11-13，人工B待反馈）

本轮无新阴影算法：37/37相关Debug CTest、Editor/Player/托管Debug与Release测量目标完成；包内正式混合/Point像素Validation错误0。
独立Player在作者Assets/Library离线的自建示例中运行12秒、正常关闭exit0、包SHA256不变；这是Debug生命周期smoke，不是视觉通过。
Release固定24Cube/512图样本Point动态6面6Draw约.0304ms GPU，4Spot+1Point最多10面；Point静态0深度Draw但仍6次当前Caster收集/比较。
当前逐面重建驻留候选/查找表的CPU重复工作没有被本轮改成新静态缓存；空Scene为0收集/0Draw，资源退休与保留缓存分别断言。
显存64/128MiB是地图预算，另有预建实例arena/receiver UBO；不能当作完整Renderer显存。
完整配置、接口、样本分布与局限及集中手动B见[交付记录](local-shadow-final-acceptance.md)和[接口](local-shadow-interface.md)。
不将本轮通过推论为工业大模型性能或原空Scene FPS问题完全解决。

## 点光阴影正式照明（2026-11-13）

`VulkanPointShadowSystem` 接通正式共享材质，只调制对应 Point 直接光；六张 2D 图统一投影 ZO 深度，
固定 9 tap 在方向域逐 tap 重新选面/投影。Normal Bias 为世界单位，Depth Bias 为 ZO 偏移，不混用径向编码。
完整 22 sampler profile 在创建 Pipeline 前检查设备能力；不足走原 16 sampler 路径、保留 Spot 和无阴影 Point，不分配 Point 地图/arena。
沿原局部池预算/整组六面发布/Fence退休，Scene/Game receiver 分离，Player 使用同一 Shader；当前最多 4 Spot+1 Point/10 深度面。
精确 Caster 值、稳定几何 incarnation/content version、Mask 纹理代际和灯位置/Range决定重绘；颜色/光强/Bias/Strength不重绘。
CPU 仍收集当前驻留 Caster，不宣称零扫描。Inspector 只读 GPU 状态；作者五字段仍沿原事务/Scene/Prefab/ABI8 mutation。
本轮28/28相关CTest、Editor/Player/托管Debug及真实GPU Validation通过；不冒称桌面Player点光视觉验收已通过。
实现、自动证据及未执行的集中视觉/跨设备验证见[点光照明接入](point-shadow-lighting.md)。以下章节为对应日期历史状态。

## 点光六面阴影生成（2026-11-12，尚未接收端采样）

独立`VulkanPointShadowSystem`复用局部资源池Point槽、现有Caster/几何和深度Pass实现。
六张2D图按+X/-X/+Y/-Y/+Z/-Z，统一RH ZO投影深度，同帧整组最多六Pass；先准入六面再记录，完整mask63才Ready。
每面有保守光视锥，不依赖主相机列表；不请求额外Chunk，不使用Geometry Shader或跨帧旧面拼接。
沿原地图预算/真实Fence退休，另有65536实例整组预算、固定10MiB双帧arena；统计是Renderer只读值，不保存Scene。
正式点光仍无阴影，不增加六图采样binding，也不把生成Ready当成照明已接通。详见[六面生成契约/测试](point-shadow-generation.md)。
聚光基础影子已获用户确认可见，其余手验仍未补写通过。

## 聚光实时阴影（2026-11-11，人工验收待反馈）

`VulkanSpotShadowSystem`复用Renderer局部资源池，最多四灯/四个透视深度Pass，每帧更新且Scene/Game共享。
独立深度Pass复用原几何/Caster/纹理材质绑定；仅当前驻留Chunk/已就绪indexed，不制造Chunk Demand。
CCW/CW/DoubleSided三条预建Pipeline与共享Alpha/UV支持Mask；Blend不投影，Mask缺图关闭对应灯阴影。
正式512B UBO/四张raw深度图用当前32灯ID+kind映射，固定3×3 PCF只调制对应Spot直接项；共计16 fragment sampler。
资源、调试Descriptor、frame实例Buffer和view/image UBO沿原Fence生命周期，配置经原编辑事务与ABI8 Runtime Mutation。
详见[聚光实施/验收A](spot-shadow-implementation.md)。下节为11-08历史基础；Point尚无可见阴影，不提前进入六面绘制。

## 局部阴影配置与有界资源基础（2026-11-08，尚无局部阴影画面）

Point/Spot作者数据追加LocalShadowSettings，默认Cast Shadows=false，原Property Registry/命令/EditSession、快照、Scene/Prefab与Play恢复复用。
局部组件data_version写2、兼容1/缺字段；旧数据仍无局部阴影。Prefab刷新按字段保留阴影覆盖，Player Preflight复用同一读取校验。
原ABI8结构布局不变，通过追加明确opcode读写C#五个配置属性；Native mutation/组件共享同一校验，不新增脚本灯光权威。
Renderer拥有独立VulkanLocalShadowResources；4 Spot+1 Point固定槽，Point为六个完整深度面，稳定ID/组件identity/slot generation分离。
复用方向深度资源后端，分配前用实际Image memory requirements准入；64MiB当前/候选、128MiB含退休、最多32图。
原帧Fence完成epoch决定退休，Scene scope/lifetime撤销旧权限，clear后的fallback有效；没有新增DeviceWaitIdle或局部几何阴影Pass。
当前仅配置/资源初始化，正式材质尚不采样局部阴影；后续先Spot再Point。方案、预算、文件边界和验证记录见[局部阴影方案](local-shadow-plan.md)。

## PBR / IBL 自动收尾与测量边界（2026-11-08）

唯一正式链路：颜色sRGB采样RGB解码/线性数据→共享材质/法线→GGX直接光+单个静态全局IBL+HDR Emissive→
各视图浮点HDR内透明混合→手动`2^EV`→FilmicFit（ACES近似）或LegacyClamp→sRGB显示附件，曝光后辅助/UI再合成。
Display采样/最终sRGB交换链的decode/encode是存储往返，无第二次tone map；当前仅SDR输出。
Scene持有作者环境/显示配置；Renderer持有每视图HDR/display及借用深度，原TextureSystem/UploadQueue拥有环境图，
每帧槽pins/Fence与退休保持GPU在途安全。环境完整四图才发布，Project/Scene lifetime/Generation拒旧结果；缺失保UUID并安全回退。
运行帧不执行环境卷积；gain/yaw/EV不重建pipeline或RT。原预览准入、稳定Failed/显式重试、消费者宽限/取消不变。

本轮仅加强测试/测量和文档，相关CTest33/33、Editor/Player/托管Debug构建、真实GPU Validation及包内Shader验证通过。
额外6项Inspector检查为3通过/3失败：旧预览断言、损坏材质显式Refresh丢失已知登记、截图基线不符；历史缺口仍保留，不代表整套工作流验收通过。
Release固定样本测量显示Pass约.039ms/单1080p视图、.077ms/双视图，RT allocation requirements为33.75/67.5MiB；
这是单设备离屏局部Pass数据，不是完整帧时间/FPS或工业模型性能承诺。配置、分布、环境预计算峰值及日志见[最终记录](pbr-final-acceptance.md)。
GPU材质球共用正式求值但固定环境/相机；Model缩略图/CPU fallback仍简化，资产内容Undo未实现。
未支持完整GI、动态/局部探针、SSR、自动曝光、Bloom、完整ACES、局部光阴影、Shader Graph及高级材质模型。
**用户集中手验A/B未反馈，人工待验收**；原空Scene FPS问题不因本轮通过而标记完全解决。以下各节为对应日期历史记录。

## PBR 编辑、环境与发布工作流（2026-11-04 收尾）

独立材质v3新增线性Emissive颜色/强度，兼容v1/v2原贴图亮度；经原编辑协调/原子保存/资源内容代际发布，
普通Mesh/Model/GPU材质球共享正式求值，材质内容不进入Scene Undo。因子进入原材质descriptor UBO/key并按原策略退休，
不改Push/Instance/脚本ABI或新建材质权威。源`.material`已有自发光因子也不再被忽略。
EnvironmentImportCoordinator仅管理一个显式Project导入，复用EnvironmentImportJob；UI只请求与展示，Project泵负责提交。
提交先轮询原Registry后台保存完成，再在主线程接收原索引的窄变更；不做全项目扫描、不与非线程安全Registry并发写。
环境选择/导入状态/失败原因/显式重试复用原Display弹窗/EditorPicker；环境绑定重试按Scene Scope和UUID核验。
当前World Canvas v2发布复用Scene读取校验，修复旧Preflight版本白名单误拒绝。示例/证据/边界见[PBR集成](pbr-workflow-integration.md)。

## 静态环境 IBL 正式渲染（2026-11-04 接续）

Scene/Game/Player 与 GPU 材质球已接入共享 `environment_lighting.glsl`：E/π diffuse、GGX roughness Mips、BRDF LUT，
有效环境替换简单 ambient；AO 只影响间接漫反射，直接光/镜面/Emissive 不被整体压暗。背景和照明共用逆 yaw。
Scene display v2 保存环境 UUID/gain/yaw/背景，沿原命令/Revision/Undo/快照；曝光仍清楚分组，旧 v1 默认 None。
VulkanEnvironmentSystem 只协调完整四图集合；GPU 权威仍是原 TextureSystem/Residency/UploadQueue，Scene scope/lifetime/Project 隔离，
每视图/帧槽 pins 沿原 fence 和退休；没有运行帧卷积或调参重建 pipeline。真实 RGBA16F Cube 上传已实现。
资源所有权、公式、22项CTest/GPU证据、简化预览差异与未测项见[IBL接入记录](ibl-rendering.md)。
以下“无IBL”描述均为对应历史子批状态；当前仍无局部环境遮挡/GI、动态探针、资产内容Undo或完整Unity渲染能力。

## 静态环境资源/离线预计算（2026-11-04）

EnvironmentAsset是原Artifact系统里的`.environment`索引，引用4个原RGBA16F Texture Artifact；不是第二套资产数据库。
Radiance RGBE直接float解码，离线生成radiance cube、E/π diffuse cube、GGX roughness Mips与Project共享BRDF LUT。
原AssetLoadTicket后台取消/drain；Project operation token/Generation校验后在非绘制边界原子发布完整集合，失败恢复旧根。
Registry身份/依赖/启动索引沿原权威增量更新，Player收集实际四个依赖，不带HDR源或开发路径。
本批没有Scene环境设置/Renderer采样、HDR Cube GPU上传或动态反射。当前主场景仍使用直接光与简单环境回退，不宣称已显示IBL。
契约、预算、工具用法、发布/恢复规则与验证见[环境预计算](environment-precompute.md)。

## Metallic/Roughness PBR 直接光（2026-11-03）

Directional、Point、Spot 与材质球共用 `material_surface.glsl`/`pbr_lighting.glsl`：GGX D、精确 separable Smith、Schlick、
Lambert 分能，roughness r→alpha=r²；不再用 NdotL 的幂高光。相机 UBO 尾部显式视点，Scene/Game 独立，预览用自己的 fit/orbit 相机。
不改灯光单位、Range/cone、统一32局部光预算或模型 indexed/instanced/Chunk/LOD/fallback 提交路径。
AO仅乘明确标注的简单 diffuse environment fallback；方向阴影仅乘对应直接光，Emissive独立加。
材质球复用原 Preview backend 的有界临时 HDR 与正式显示 Pass，固定0EV/FilmicFit；pipeline缓存，Fence完成后释放临时图，仍走原Handle退休。
未增加资产格式/UUID/公开脚本API；旧场景数值不写回，但统一BRDF升级会改变外观，LegacyClamp仅为显示算子。
公式、实际绘制证据、限制及集中手动验收A见 [PBR直接光](pbr-direct-lighting.md)。**IBL尚未完成**，也没有局部光阴影或完整Unity渲染能力。

## Scene/Game/Player HDR 与显示边界（2026-11-03）

Scene v6 的 `display_settings` v1 保存手动 EV 和 LegacyClamp/FilmicFit；旧 Scene 缺字段保持 Legacy，灯光强度不迁移。
正式 Renderer 每视图以受支持 RGBA16F（否则 RGBA32F）照明与透明混合，独立 display sRGB 目标借用原深度，
曝光后再画 Grid、World UI、描边/Overlay；Player 和 ImGui 只消费显示目标。交换链必须支持 sRGB 附件，不静默错误编码。
显示配置走 Scene 命令/唯一 EditSession 和 Play 快照；Scene 查看 EV override 不保存、不污染 Game/Player。
沿原 fence 安全点管理 resize/descriptor/depth 借用生命周期，无每次调参的目标/Pipeline 重建或逐帧 DeviceWaitIdle。
具体公式、限制、资源顺序和验证见 [HDR 显示链路](hdr-display-pipeline.md)。本HDR批本身未交付GGX（接续见上节）；IBL/自动曝光与HDR显示器输出尚未交付。

## 法线矩阵与导数TBN（2026-11-02）

正式GPU仍不消费导入Tangent，保留原Vertex/Artifact，世界法线继续使用已有CPU逆转置矩阵；材质球补正确的安全逆转置。
共享normal_surface.glsl使用Normal独立UV/Transform、正交TBN和真实bitangent handedness，退化/零向量有限回退。
原Model工业镜像no-cull不变，普通Mesh补同样安全回退；flat transform parity避免把镜像当成真实双面背面，后者只翻最终映射Ns一次。
不改LOD/Chunk/Hi-Z，不新增无效Normal Strength，不需要Reimport。契约及证据见[法线记录](normal-tangent-space.md)。

## 材质颜色与纹理采样边界（2026-11-02）

材质/灯光数值和顶点乘色保持原线性解释；BaseColor/Emissive的RGBA8 sRGB图由GPU仅解码RGB，Alpha及Normal/M/R/MR/AO保持线性。
导入复用原用途/颜色空间/采样器缓存键与稳定UUID；原TextureSystem校验实际GPU格式，不匹配槽位保UUID并使用语义默认，且首次状态变化诊断。
同UUID改格式需原invalidate/Generation/上传/退休；不新建TextureManager、不静默改共享Artifact。UI原生纹理解释不被材质槽规则替代。
Inspector材质/灯光统一Linear Float控件，尚无感知sRGB/Hex模式；HDR源模型贴图显式拒绝有损RGBA8降格，完整float上传仍未支持。
契约、兼容及本轮验证见[颜色空间记录](material-color-space.md)。这不是GGX/IBL/HDR显示交付。

## Model Preview 最终验收与FPS残余（2026-11-02）

预算/失败/消费者取消回归及真实GPU验证通过；Editor Debug、托管和Release构建完成。原隔离驱动已支持固定窗口/相机的A/B/C及删除后重复六组，按真实任务/Chunk/退休门槛与连续区间采样，不用删除后120帧冒充稳态。
本轮只增加按需逐Key/阶段诊断和验收接线，不改LOD/材质/主渲染算法。实测失败Key稳定、无重复准备/几何校验，但空目录删除后仍有约0.90ms宿主CPU差异，主要已测阶段为EditorUi，内部原因待定位。
原工业工程FPS问题**未完全解决**，详见[最终验收、数据与一次手动步骤](model-preview-final-acceptance.md)。

## Asset Preview 消费需求与安全取消（2026-11-02）

Project可见单元格与Inspector沿原Service按完整Key共享任务，以消费者租约续期；默认750ms宽限、一次请求2000ms保留。
到期索引每帧最多处理128项，不扫描历史cache续期；最后需求消失撤队、协作取消CPU、释放准备输出、使GPU发布失效，已提交资源继续原Fence退休。
正常需求取消不进入失败冷却；Scene切换不关闭仍有可见需求的Project预览。数据、统计口径和验证见[需求生命周期](asset-preview-demand-lifecycle.md)。

## Asset Preview 失败与恢复边界（2026-11-02）

原Service统一管理错误类别/恢复条件、失败记录配额、驱逐后的Project准入冷却及主动compare-and-retry。
暂时队列等待/已有GPU请求沿原队列与Fence推进；确定性失败、CPU容量暂停和用户/生命周期取消不因可见query自动重启。
重试用新Generation隔离旧CPU/GPU结果，UI仅展示并发起意图；不新建重试服务或修改Scene/资产内容。
详见[失败、等待与UI策略](asset-preview-failure-policy.md)。

## Model Preview 预算准入（2026-11-01）

Preview沿原Service/Provider/Renderer权威区分准备预留、排队描述符、共享CPU输出、单帧上传与GPU驻留预算。
仅预览使用有界metadata-only索引，先估最低完整LOD成本；不可满足的请求明确失败，不无限延期或截取部分Chunk。
不可变几何证书按Key/Generation复用完整校验；共享CPU lease覆盖队列/Renderer/Inspector，GPU仍按原Fence退休。
六类预算、保守拒绝边界与验证见[预算准入记录](model-preview-budget.md)。不修改Scene加载、LOD、Chunk Demand或Mesh Cache策略。

## 删除模型/空 Scene/启动最终集成验收（2026-11-01）

Scene 拥有对象、Proxy、需求与异步发布权限；Project 缓存可跨空 Scene 保留；GPU 仍由原 Ticket、帧槽与延迟退休保护。
真实上传中切 Scene 暴露取消计划错误等待全部 Chunk Resident 的收尾缺陷：现在取消/过期计划释放 CPU 发布计划及 Pending owner，
不再等待冷 Chunk，实际上传目标继续由原 typed parent lease 保活；真实失败不伪装成功。不改材质、光照、LOD 或绘制算法。
隔离31 Mesh/4模型真实Editor流程及上传关闭、Release同布局对照、Registry快启动与原28项CTest证据，见
[最终验收记录](resource-maintenance-final-acceptance.md)。旧章节的“本轮未测”是各历史批次边界，不代表本次集成结果。
显式诊断可全扫；legacy CPU Asset Cache 尚有历史扫描路径，不声称所有缓存访问均为常数时间或工业工程性能已全面保证。

## 纹理与运行时资源有界维护（2026-10-31）

TextureResidencyManager沿原entries权威增加Pending/Ready索引、惰性帧引用和增量统计；预算/元数据回收轮转最多64项。
Vulkan Pending、退休、Descriptor及运行时Chunk待清理队列均有检查上限；共享资源不因切Scene被全局取消。
Descriptor使用续上纹理需求，generation隔离旧上传与旧Image，preload按Scene scope失效；Project Preview和Shutdown保持原权威。
4096条软上限沿原冷却保护活动消费者；详见[纹理运行时维护与验证边界](texture-runtime-maintenance.md)。
19/19 Debug CTest及Editor/Player Debug构建通过；真实Vulkan夹具Validation错误0，2条既有Steam Layer加载器环境错误单列。
CPU/Scene夹具各10次、真实Vulkan夹具5次重复通过；不据此宣称工业模型FPS或工程打开时间已改善。

## Mesh Cache 有界维护（2026-10-31）

原 GpuMeshCache 维护增量准入/分配记录与真实未终结票据计数；轻量统计/active_entries 不触碰历史 Mesh/Chunk。
预算内零扫描，超预算与退休各轮转最多64项，回收前重验共享引用、票据及安全epoch；锁外析构。
Factory 锁外执行，weak订阅与强类型上传lease隔离clear/失败/晚到通知，原页池/上传/在途权威不变。
共享引用数与驻留明细只做显式诊断；准入估算不再冒充实际分配。见[数据口径与验证边界](mesh-cache-maintenance.md)。
15/15相关Debug CTest及主夹具20次重复通过，Editor/Player Debug构建成功；真实GPU/Release性能未测。
纹理及启动历史遍历未在本轮治理，不宣称完整FPS/打开速度问题已解决。

## 空场景历史资源维护基线（2026-10-31）

核实 Warm 缓存不等于 Scene demand，但 Mesh statistics/预算与 Texture 历史维护仍有逐帧全扫；
旧 Mesh pending 实为未全部驻留，现明确为 notFullyResident，真实 job/ticket/分配分开诊断。
补按需 Frame/Registry 插桩与自动工作量夹具，不改变缓存、驻留、退休、渲染算法或清理用户 Library。
17/17 相关 Debug 回归及 Editor/Player Debug 构建通过；已确认路径、所有权和后续修复范围见 [基线记录](model-resource-maintenance-baseline.md)。
本轮不是增量化修复或 FPS/工程打开性能收益交付。

## 材质工作流最终集成边界（2026-10-31）

独立.mat/原Registry/共享AssetManager显示值、对象槽命令、原Preview服务与正式Player闭包保持各自权威；
材质资产内容保存不进入Scene Undo/Revision，对象绑定才进入原Scene历史。Mesh为单槽，Model为保守稳定guard的对象多槽覆盖。
正式发布验证已覆盖.mat→Texture、对象覆盖→.mat依赖与包迁移冷加载；真实Player Mesh/Chunk提交、包内Shader和原GPU退休有自动证据。
本轮无生产实现变更，未借验收重构Renderer/Residency；未实现资产内容Undo、标准PBR/IBL或Shader Graph。
当前支持范围、36项回归、真实GPU/Player运行与仍待用户执行的集中验收B见 [最终集成记录](material-workflow-integration.md)。

## 材质失败安全（2026-10-31）

统一 source/CPU 状态与保存错误的展示契约；未绑定白色默认与 Missing 紫红回退分离，用户 UUID 不变。
已知损坏 `.mat` 保留最后有效值与身份；依赖恢复沿原失效/发布链路。失败草稿关闭前 review/discard，
强制收尾尝试原 `.mat`/UUID 的 Library 恢复副本，不注册资产。GPU 驻留/在途与退休权威保持不变。
具体策略、文件范围、验证与限制见 [Missing 与失败安全](material-failure-safety.md)。

## 对象材质槽绑定（2026-10-31）

ModelComponent 新增 stable slot → Material UUID 对象覆盖，ModelAsset 的导入级 remap 不变。
复用原 AssetReference/SetMaterialReferenceCommand、Inspector 资源协调、Scene/Prefab 快照与持久化；
ModelInstance 只解析派生值，Chunk/legacy 实际绘制和描边共用槽位解析。
槽位采用 source path/mesh content/range/原始材质完整 guard，失配保留 orphan 而非猜配。
Scene 拖放使用实际命中对象；没有可靠 Model 子网格命中时要求 Inspector 选槽。
源材质显式复制复用 Project 原创建服务，不自动绑定、不进入 Scene Undo。
详见 [材质绑定工作流与限制](material-binding-workflow.md)。

## 材质共享发布与 Shader 球预览（2026-10-31）

AssetManager 同 UUID 缓存为显示值权威；合并 UUID 通知更新 Model 的派生材质代际，不改变几何绑定或 Scene Revision。
大小预览共用内容/依赖 Key、原 AssetPreviewService 与 VulkanAssetPreviewRenderer 的 target/退休链路。
正式 Mesh/Model 和材质球共同 include material_surface.glsl；球使用固定环境，不宣称与任意 Scene 完全等价。
材质 Pipeline 缓存最多四个变体；未扩展成独立预览引擎。
实现边界、验证和集中手动验收 A 见 [即时预览与共享更新](material-live-preview.md)。

## Project Material Inspector（2026-10-29）

原 AssetInspectorPanel 发值意图，MaterialAssetEditCoordinator 持有唯一资产字段 Before/失败草稿，
原 Project 服务负责校验、原子保存与增量通知；不进入 Scene Undo，不新增窗口或纹理加载器。
同一 `.mat` v2 兼容 v1，复用现有 CPU TextureBinding/UV/Alpha 与 Shader 契约。
当前仅支持已有 runtime Texture Artifact；源图独立导入、已加载 Model 材质热更新和正式 GPU 预览仍有边界。
细节与本批验证见 [材质 Inspector 工作流](material-inspector-workflow.md)。

## 独立 Material 创建与原子保存（2026-10-29）

创建阶段沿用当时 `.mat` v1/JSON UUID 与原 Registry/Project 事件；后续 Inspector 的 v2 增量见上节，不新增资源数据库。
右键目标目录发一次创建意图；文件验证/原子发布后才登记、刷新与选择。
Asset Inspector changed 与 commit 分离，失败保留当前Project草稿和旧有效文件，不逐帧写盘。
改名/移动复用既有Project文件操作，Scene引用仍为UUID；无Shader/光照算法变更。
准确提交顺序、剩余限制和验证见 [创建与保存记录](material-asset-creation-save.md)。
最终15/15相关Debug CTest通过，SenTwinEditor Debug构建成功；无新的光照/渲染算法，未做本批GPU或窗口手动验收。

## Editor / Player 生命周期复核（2026-10-29）

两端已共享Behavior/脚本、Mutation、物理、输入和Runtime UI；本轮仅把重复的
reconcile→fixed_step→write_back协议收敛到PhysicsSceneBridge，统一阶段失败传播，修复Player忽略写回失败。
Editor返回值明确表示帧归属，避免失败/被抑制的Runtime帧落入普通Scene更新兜底。
不新增会话/Engine权威；作者快照/Undo与发布包加载等宿主职责、既有输入和停止时点差异保留。
实际调用链、剩余差异和验证范围见 [生命周期审计](runtime-host-lifecycle-audit.md)。
最终25/25相关Debug CTest通过，Editor/Player及托管Debug构建成功；未执行本轮GUI故障注入或Vulkan Validation。

## ModelInstance / Vulkan 绑定边界（2026-10-29）

ModelInstance及其CreateInfo不再持有GpuMesh；节点保留MeshRef、artifact内容版本与共享CPU MeshRenderMetadata。
Scene发布的RenderProxy只填CPU范围/Bounds；Renderer的VulkanModelBindings解析副本从原GpuMeshCache按精确版本取得GPU leases。
异步PendingUpload、驻留/LOD/Hi-Z、缓存退休和Fence策略仍由原渲染模块负责；首次覆盖完成仍由Renderer通知CPU实例。
普通MeshRenderer/VulkanMesh适配以及RenderProxy共享类型中的GPU字段尚未迁移，不宣称整个Scene已纯CPU。
完整所有权、失效/销毁规则、验证与剩余边界见 [模型GPU边界记录](model-gpu-boundary.md)。
35/35针对性Debug回归、Editor/Player Debug构建通过；同一双实例导入模型在Editor及独立Player实际提交绘制并正常关闭，
窗口Khronos层未发现VUID，自动GPU像素回归报告Validation错误0。未将小场景运行计为大型工业模型/GUI压力验收。

## 局部光最终回归与测量边界（2026-10-29）

当前已具备原方向光/阴影、Point/Spot无阴影实时直接光、编辑/命令/保存/ABI8脚本及Player接线。
Scene/Game各自选灯，使用view×acquired-image持久UBO；普通Mesh与Model/Chunk各分支共享mesh Shader和set0，
不按灯重复提交场景，不修改Chunk/LOD/Meshlet/Hi-Z/GPU Cache策略，World UI仍无光照。
有效源选择1024/候选256/Point+Spot共同上传32；源发布数组本身未截断，不宣称任意灯数有界CPU扫描。
本轮扩展超预算像素、Reparent/mesh失效隔离、包内Shader验证及有明确范围的Release微基准。
LocalLightViewBuilder仅在超过1024有效源时才建立源截断堆，未超预算时省去多余堆维护；原稳定选灯规则不变。
实际结果、性能口径、未执行的完整工业场景测量及集中验收B见 [最终回归记录](local-lighting-final-review.md)。
最终45/45 Debug、3/3 Release回归通过，Editor/Player/托管Debug与Release测量目标构建通过；
正式独立包运行12秒、正常关闭且包内哈希不变。1024源重选P95仍为0.2619–0.2771ms，未达建议0.25ms目标；
不能据小夹具成本或进程smoke宣称工业场景/用户视觉验收通过。
以下历史阶段的“未接C#”“Spot尚无照明”等描述只代表该阶段时点，不是当前功能清单。

## 局部光Runtime脚本接线（2026-10-29）

GameObjectHandle提供Point/Spot组件引用，仅保存稳定ID、Scene Scope/Session/Epoch/组件identity。
同一NativeManagedBridge ABI8及RuntimeBehaviorWorld队列进入原Property Registry/LocalLighting通知；
连续角度写读叠加原队列，不新增灯状态权威。Editor/Player复用Scene函数，无Editor Undo或World UI受光扩展。
接口、示例与真实验证边界见 [局部光Runtime接线](local-lighting-script.md)。
33/33相关Debug CTest、Editor/Player/托管及正式托管发布暂存通过；独立Player窗口视觉与最终性能留待收尾。

## 聚光与局部光编辑入口（2026-10-29）

Point/Spot共用Scene局部光值数组、LocalLightViewBuilder、VulkanLocalLightSystem和32灯总预算，
key为对象ID+灯光种类。Spot使用已发布世界变换轴-Z及CPU半角余弦；内外角为度/全角，无局部阴影。
Hierarchy/组件/属性命令沿原路径；独立Drawer显示单位和范围，选中范围线复用ImDrawList及坐标查询，不进入Picking/资源/序列化。
本批实现、验证边界及待执行的集中验收A见 [聚光记录](spot-lighting-implementation.md)；未计为C#灯API或最终性能收尾完成。
26/26相关Debug回归、Editor/Player Debug构建通过；真实聚光Shader Validation错误0，用户视觉验收尚未确认。

## PointLight 前向照明接续（2026-10-29）

PointLight组件→Scene纯值世界光快照→独立LocalLightViewBuilder→每视图/image的VulkanLocalLightSystem
→共享mesh.frag。稳定源1024/候选256/上传32，新增set0 binding3 UBO，不逐灯重绘或改变模型调度。
复用原简化BRDF，环境/emissive只一次，方向光阴影不乘局部项。Spot仍不发光，无局部阴影。
实现、诊断及实际验证边界见 [Point前向照明](point-lighting-implementation.md)。

## 点光/聚光数据阶段（2026-10-29）

独立PointLightComponent/SpotLightComponent使用原组件/属性命令与唯一EditSession；内外锥角以Vec2原子提交，
Active/姿态只来自GameObject。新类型追加稳定ID，Scene/Prefab/子树/Play快照和Player预检接入同一校验。
LocalLighting通知独立于旧方向光Lighting，局部属性不触发全RenderProxy重建或方向光阴影失效。
20/20相关回归、Editor Debug与独立头检查通过。本阶段尚无局部光Shader/GPU数据或实际照明，
验证与限制见 [数据阶段记录](local-lighting-data.md)。

## World Space Canvas 当前边界（2026-10-28）

既有 Canvas 支持 Overlay/World Space；共用 Rect、字体、裁剪、Button/InputField 与唯一 Runtime UI 焦点。
World 在逻辑域布局后应用根及祖先变换一次，接当前 Scene/Game/Player 透视相机与场景深度，LESS、不写深度；
Scene 只做编辑预览，运行交互在 Game/Player。World Pointer 为显式 opt-in Collider Blocking MVP，
不等于完整视觉遮挡：无 Collider 不透明网格不阻挡输入，透明/不可见 Collider 仍可能阻挡。
World 嵌套 Canvas 明确拒绝，交叉 Canvas/透明模型非精确 OIT；没有第二套 UI 树或逐 Canvas 离屏 RT。

本轮局部布局指纹只保留真实几何依赖；Pivot/单位/输入策略/排序变化不再强制子树文字重排，
排序输出及 presentation generation 仍更新。双视图热缓存/两帧在途 GPU 验证无新增 UI atlas/staging/upload，
专项 Validation errors=0。44/44相关回归、Editor/Player/托管 Debug 和发布包 Shader/字体验证通过。
正式 Editor/独立 Player World Scene、真实 IME/多 DPI 人工结果尚未收到，不宣称全面视觉验收完成。
准确坐标、所有权、资源预算、性能证据与限制见 [最终收尾记录](world-space-canvas-final-review.md)。
下文 Runtime UI 仅 Overlay/缺 InputField 等表述保留历史阶段背景，以本节及链接为当前 World Canvas 状态。

## Hub 与 Editor 启动交接

Hub 通过当前用户目录下每次启动独立的原子状态文件监测 Editor，使用 token、项目 UUID
和 PID 隔离旧结果。启动进程与首帧就绪分开：隐藏的 Editor 完成初始化和两次成功呈现后
显示窗口并报告 Ready，Hub 才结束启动任务和过渡页。大型资源继续原有异步加载。
状态读取在后台执行；失败、提前退出、超时明确处理，关闭 Hub 不强杀 Editor。
不修改 Native/Managed ABI、Scene 格式或 Player 生命周期。
协议、真实验证范围和已知切窗限制见 [Hub 启动交接](hub-editor-startup.md)。

## Project 文件浏览交互

ProjectDirectoryDisplayList 继续按目录内容版本和搜索条件复用结果；搜索只过滤当前目录名称。
ProjectPanelState 持有稳定资源身份、固定选择锚点和缩略图逻辑尺寸；列表/网格共享完整排序结果
与可见项裁剪，观察状态不进入 Scene 数据。批量删除先确认值快照、规范化选中子树根，
再以项目 Generation 绑定的顺序队列调用既有 ProjectFileOperations 后台服务。
失败停止剩余项，已完成项保留恢复目录，不承诺整组原子删除或 Scene Undo。
规则、实机证据和未验收项见 [Project 文件区](project-browser.md)。

## Inspector 展示边界

2026-10-23 Panel 接线复审后补齐：Header Active/Layer 通过已有 InspectorObjectController 借 Scope/ID 和原命令提交，
Name 仍复用共享改名协调；Panel 在清展示观察值前验证自身观察到的共享会话目标，隐藏/失效不依赖控件继续绘制。
组件拒绝与 Prefab 准备失败保留原 UI drag 取消意图，Prefab 替换后结束本帧详情，下一帧按 ID 重读。
本批未接管 Script Manifest/编译、Project 保存或 Preview/GPU 生命周期；Script 展示组装/资源 Picker 编排仍是明确暂留责任，
不宣称 Inspector 全部拆分完成。保留的接线及替换条件见 [Inspector 集成记录](inspector-integration-final.md#保留的接线和替换条件)。

2026-10-23 正式集成：删除最后的 InspectorLegacyDrawers/宿主回调桥、Behavior/Prefab 绘制和组件菜单协调实现。
Panel → 独立 Drawer/InspectorObjectController/InspectorPrefabSection → 原命令与唯一 EditSession；
Layer 只保留当帧绑定、Project/Selection/UI Editor 跨模块协调和原服务生命周期，未接管 GPU/编译所有权。
77/77 回归与实际 ImGui 窗口截图/输入及 Scene/历史断言通过；正式 Vulkan Editor、高 DPI、Preview/跨面板组合待人工。
Layer.cpp/h 当前 5753/704 行，include 67/74，仍未达到整个计划低于 3000 行完成线。
以下段落保留各批历史边界，最终删除清单、独立编译证据、未证实编译提速及人工项以
[Inspector 集成收尾](inspector-integration-final.md) 为准。

2026-10-23 Project Asset：AssetInspectorPanel 在原 Inspector 窗口内独立拥有预览/材质展示状态，
Scene GameObject 继续走组件 Drawer/命令，Project Material 则交原 EditorProjectPanel 保存与 Registry 事件。
资产操作按 Project token、UUID、路径与原预览 Generation 重验，不进入 Scene Undo；原材质显示同步保留。
Panel 只借用现有 PreviewService/纹理 bridge，应用层完成 pump/上传/退休；隐藏只解除可见绑定，不接管服务生命周期。
旧 Layer 资产绘制、状态与 legacy 回调已删除。边界、GPU 夹具与正式桌面未验收项见
[Asset Inspector 记录](asset-inspector-extraction.md)。

2026-10-23 Script：InspectorPanel 直接调用 ScriptComponentDrawer，Script Picker 自持；
Drawer 只消费值快照并输出类型化属性/绑定/源码定位意图，无编译、Managed 或程序集所有权。
ScriptInspectorController 缓存已发布 Manifest，借用稳定 ID/Scope、原栈与唯一 EditSession，
复用 ComponentPropertyCommand 的 ScriptSnapshot 重载与 AddComponentCommand。
宿主原编译更新之后始终刷新 Manifest，隐藏 Inspector 不阻塞结果处理；Generation 变化取消旧编辑/Picker。
原服务决定等待 Stop 和程序集发布，未改 ABI、调度或热重载策略。边界、证据及脚本/UI/Physics 人工清单见
[Script Drawer 记录](script-inspector-extraction.md)。

2026-10-23 UI：五类独立绘制函数仅消费 Runtime UI authoring 值与稳定 ID/Scope；
Panel 持有 Texture/Font Picker 并建立原 ID 作用域。属性/引用分别复用原协调器/命令和唯一会话，
向宿主返回 UI Editor drag 取消意图，不保存另一份选择、布局树或事务。
Runtime UI 格式、布局/命中/预览和异步资源准备/退休不变，Drawer 不拥有纹理、字体或 GPU。
Button 事件/计数仍归宿主，Font 拖放通过已有 Project 载荷/原属性命令补接；不新增控件或加载系统。
Debug 和 55 项相关回归通过，正式 UI Editor 联动和画面人工项见 [UI Drawer 记录](ui-drawer-extraction.md)。

2026-10-22 Rigidbody/Collider：独立值快照 Drawer 仅覆盖既有 Box/Sphere 及 Rigidbody 属性，
Panel 直接绘制；已有 InspectorPropertyEditCoordinator 经 Registry 读值/校验，借用唯一会话和原属性命令。
公开 Drawer 不包含组件/物理后端实现，不拥有 World/Body/Runtime Session；Layer 仍负责原物理可视化和生命周期。
Layer Header 的 Physics Layer、只读 Sleeping、Play 持久编辑锁和组件互斥/删除约束不变。
Debug 与 45 项相关回归通过，正式画面/DPI 人工项未验收，见 [物理 Drawer 记录](physics-drawer-extraction.md)。

2026-10-22 Model/MeshRenderer：Panel 直接调用两种独立值快照 Drawer，Picker 状态归 Panel；
无状态 InspectorResourceController 通过稳定 ID/Scope 与原引用命令协调选择、替换、清除。
Project 模型保持 Artifact UUID/Generation 语义，材质路径载荷校验当前 Registry 所属；确认时重查 UUID。
异步 runtime 仍由既有 Scene/任务/生命周期提交，绑定后重新读展示值，不跨命令保存 ModelInstance。
原 Mesh 选择 UI 尚不存在，本批不新增；原内联 Material 参数语义保留，不声称完成材质编辑事务化。
边界、回归和人工项见 [Model/Mesh Drawer 记录](model-mesh-drawer-extraction.md)。

2026-10-22 Transform：Panel 直接调用独立 TransformComponentDrawer；无状态 InspectorEditController
借用原唯一 EditSession/CommandStack，统一 Inspector/Gizmo 的预览、提交、取消与控件交接。
Layer 删除两套目标/Before/operation/changed；原 TransformCommand、Local/World 数学与 Scene 通知不另建。
宿主保留生命周期和 ImGuizmo 输入绘制。Debug 及 37 项回归通过，正式桌面/Gizmo人工项待验收，
详见 [Transform 提取记录](inspector-transform-extraction.md)。不是整个 Inspector 拆分完成。

2026-10-22 Camera/DirectionalLight：Panel 原生调用独立 Drawer，Drawer 只输出带 Scope/ID/PropertyId 的值操作，
无组件/Scene 指针、宿主接口或事务所有权。无状态 InspectorPropertyEditCoordinator 经 Registry 读值，
借用唯一会话和原命令完成预览/提交/取消，写入仍由领域 resolver → Registry → Scene 原通知链执行。
剩余组件的泛型属性入口也委托同一协调器，专属 Script Snapshot 仍暂留宿主（Transform 见后续记录）；
原 source tag 之外增加 descriptor 身份检查，防止不同编辑种类误认会话。
完整边界与验证见 [Camera/Light Drawer 记录](camera-light-drawer-extraction.md)，不代表 Inspector 全部拆分结束。

2026-10-22 第一批：InspectorPanel 拥有窗口/选择分流、Header、组件顺序/通用标题与增删菜单、
名称 buffer 和 picker 展示状态；Scene/Selection/CommandStack/EditSession/Revision 保持原权威来源。
Name 复用已有 HierarchyController 名称协调，Active/Layer 复用原命令；组件增删返回带 Scope 的值请求，
由宿主安全点重校验执行。ModelNode 源选择保持只读，失效不升格到 owner 编辑。
复杂 Drawer/Prefab/预览/资产编辑/事务仍通过明确的临时同步能力连接；Panel 不拥有资源或任务，
不存回调/Scene/组件地址。该边界只是第一批提取，不是完整 Inspector 独立。
隐藏时原共享事务 reconcile 和 Panel 失效检查继续；会话输入归属观察避免干扰 Hierarchy 共用的改名。
后续能力和当时的验收边界见 [Inspector 集成记录](inspector-integration-final.md)。

## Hierarchy 表现层

2026-10-22 最终结构复核：结论限定为 **Hierarchy 独立及依赖治理完成**，不是整个 EditorLayer 拆分完成。
依赖为 Layer → Panel → Controller → 既有命令/Scene；Panel/Controller 本地包含闭包与独立测试
实际编译/链接均无 EditorLayer。没有万能服务 Context、friend 或宿主 UI 回调网，
唯一 Selection/CommandStack/EditSession/Revision 不变；Session、异步模型提交和关闭阶段仍由宿主协调。
Layer.cpp 当前 8426 行，未达到整个计划低于 3000 行的完成线；直接 include 数仍为 75，
实际头修改扇出从 6 个生产 TU 收敛到 3 个，不以头数量代替编译证据。
下一主体为 Inspector Header、逐 Component Drawer、单一事务协调；不新增另一套事务或资源所有权。
本轮指标、回归证据与人工未验收边界见[最终复核报告](hierarchy-split-final-review.md)。

独立 UI 回归复用 Panel/Controller、真实 Scene/命令与共用受控 resolver，在独立 GLFW/ImGui 测试宿主中
驱动输入并截图；不链接 EditorLayer，也不修改产品 Renderer。图像/几何与场景身份、顺序、Selection、
历史和 Revision 同时比较。真实 ImGui 行源生成拖放载荷，禁止用直接命令提交冒充鼠标成功。
运行和边界见[自动 UI 回归](hierarchy-ui-regression.md)；该 GL 测试宿主不是正式 Vulkan Editor 的 OS 输入验收。

2026-10-22 编译边界：ImGuiLayer.h 仅暴露稳定调用/值协议，不再包含 EditorLayer.h；
独占宿主在 ImGuiLayer.cpp 构造/析构，关闭与异步提交阶段保持原时序。
EditorLayer.h 改动不再传播到 VulkanApp、VulkanRenderer、VulkanRhiRenderer，
详见[头文件依赖与实测](editor-header-dependencies.md)。没有新增 Renderer/资源服务或全局 Context。

2026-10-21 正式集成收尾：删除 Layer 的 11 个旧 Hierarchy 操作/转发函数，
菜单、Scene Prefab 和 UI Editor 直接复用同一 Controller；宿主只保留帧、事件、Session
和跨模块资源生命周期协调。Panel 取消与 Scope/源删除清理已补齐，
独立测试编译/链接记录不含 EditorLayer，Debug 构建及 11 项相关 CTest 通过。
真实桌面与生命周期组合尚未验收；指标和边界见[最终复核报告](hierarchy-split-final-review.md)。

2026-10-21：HierarchyController 已接管稳定 ID 选择、范围锚点、对象剪贴板、共用名称编辑协调、
创建/删除/复制粘贴及单/批量移动提交，复用现有命令/Scope/TRS 策略。Controller 不拥有 Scene、
Selection、EditSession 或资源，只逐调用借用权威服务；Prefab 拖入与 Model 快照创建也走原命令。
行投影/绘制/展开/滚动和 Session 观察值已继续迁入独立 HierarchyPanel；EditorLayer 仅保留绑定、
调用顺序及跨面板 Project Registry/生命周期集成。Panel 逐调用借用服务，向 Controller 发送操作，
对外只交付带 Scope 的资产/聚焦等值请求，不拥有 Scene、选择、事务或资源。
实施与测试边界见[职责总览](editor-layer-responsibilities.md)和[自动 UI 回归](hierarchy-ui-regression.md)。

最终验收见[Hierarchy 验收记录](hierarchy-final-acceptance.md)。当前保留可见行裁剪但仍每帧构建
展开行，不能声称已实现事件驱动列表缓存。HierarchyStats 只做低频 Trace 诊断。
已有对象拖动使用独立的作用域载荷和 ID/TRS 批量快照，Project Model Artifact 拖动仍走创建实例路径；
二者不与 Inspector 引用替换混用。批量移动前整体校验、失败回滚；最终 Debug 与 21 项相关 CTest 通过，
独立小场景实际确认单对象换父、移根、同级插入和 Undo/Redo。多选长拖及 sx1 仍未实机验收，
689 节点模型工具拖动未提交的疑点保留，详见验收记录，不能宣称全部通过。

HierarchyInteraction 在既有 EditorSelection 上定义点击、右键目标、范围锚点及展开行导航；
不持有对象指针。Scene Picking/命令通知按事件请求祖先展开和一次性定位，范围选择使用
完整展开的对象行，而非裁剪后的屏幕行。键盘路由必须同时通过 Hierarchy 焦点、InputRouter、
文本/弹窗/活跃控件检查。操作边界见[选择与基础操作](hierarchy-selection.md)。

HierarchyPresentation 统一行几何、图标、状态和命中，不持有 Scene/Component 指针。
HierarchyPanel 继续从 GameObject 层级与 ModelInstanceNode 构建裁剪行，EditorSelection 区分
对象选择与导入源节点选择。源节点只读保护先于 Inspector 组件和 Prefab 操作，展开/滚动
是 Editor Session 观察状态，不修改 Scene。详见[显示边界](hierarchy-presentation.md)。

## Project 模型实例拖放

Project 的模型拖动传递带项目/Scene Generation 的 Model Artifact UUID 值载荷；Scene 和
Hierarchy 共同提交延迟创建请求，通过 PersistentArtifactRegistry 解析源文件与当前 Artifact UUID，最终
只执行一条 CreateGameObjectCommand。悬停预览不创建对象或加载资源；Inspector
保留替换模型引用语义。内存 GameObjectSnapshot 区分容器插入位置与可选同级位置，
Scene 捕获/恢复保留 Hierarchy 顺序，不改变磁盘 Scene 格式。
放置当前复用 Bounds Picking，不是三角面贴合，详见[规则与验收](model-project-drag-drop.md)。

## 模型查看优化最终验收口径

各轮引用、绑定、Demand、Residency、Visibility和局部Transform更新的边界及最终验收
集中记录于[模型查看最终验收](model-viewing-final-acceptance.md)。性能结果必须区分
Debug + Validation与Release无Validation；不同相机、视口和场景不能混为同组收益。
InFlight每提交使用记录与Fence/Timeline退休不因静态缓存命中停止。
尚未真实执行的Reimport、资源替换及生命周期组合不得凭单元测试标为验收通过。

## 镜头变化与模型局部更新

ModelInstance保留现有dirty子树更新与祖先Bounds汇总，RenderProxy沿用
last_updated_nodes更新动态Transform/Chunk Bounds；静止仍扫描可变节点接口，
但不重复计算World/Bounds。相机变化不使对象World/Bounds失效。
Visibility候选内通过GpuMeshChunkLodState即时值快照一次校验当前Chunk，
填充该候选的LOD状态时复用；不跨帧缓存Range有效性，不改变LOD/Hi-Z判定。
范围、计数与真实验证限制见[第六步记录](model-motion-local-update.md)。

## Visibility Key 材料与候选依赖

ModelInstance的不可变材料表签名按独立绑定版本复用，不随镜头变化重新哈希整套
纹理和UV。可见性Key使用Scene提取作用域及候选成员身份，不使用Scene总Generation；
Transform/Bounds、相机、视口、LOD、逐Chunk Range/Residency和Hi-Z边界仍独立校验。
新增作用域及GpuMesh替换身份为运行时数值，不序列化。已补做真实加载/删除/Undo，
剩余专项验收见
[Visibility Key记录](model-visibility-key-optimization.md)。

## GPU Range 实时校验路径

GpuMesh的Chunk Range通过VulkanBufferPagePool单次实时解析分配Handle并比较完整
范围身份；GpuPageAllocator维护PageId到数值下标的索引，页面移除后修正位置。
不缓存跨帧有效性结论，不改变上传状态推进、InFlight使用或延迟退休。
本次最终Debug构建、实际加载/删除/Undo及一次GPU收尾已通过，
完整专项验收边界见[第五步收尾](model-step-five-acceptance.md)。

预算计划仍逐帧计算，排序只移动数字下标，保留原稳定比较规则、保护条件、滞回、
预算和决策顺序。BudgetSort为DemandBudget独占子计时，总计按原始帧求和。

## Demand 工作集与相机几何依赖

Chunk Demand 的现有拓扑缓存原地复用候选、UUID offsets 和历史身份集合；候选只持
GpuMesh 弱引用，不能阻止淘汰。成员、实例独立绑定版本、Active 或弱引用失效时重建，
不使用会因相机/Transform 改变而递增的 Scene 总 Generation。

几何值缓存属于这个工作集：按视口、相机矩阵/位置/速度、节点 World/Bounds 版本、
实际 Chunk Bounds 和 LOD 元数据失效。它只保存数值，不保存 Scene/Component 指针。
命中后复用 Frustum/投影结果，但每帧仍计算 Selection、近期可见性及加载年龄权重。
相机变化不重建成员集合；当前几何失效仍按整个工作集重算，尚未做到单对象局部重算。

排序使用候选索引，不搬移/复制 GPU 引用或字符串；排序输入数值完全未变才复用顺序。
本轮 Residency 快照每帧继续校验 GPU Range Generation，再用于同一轮 Restore。
只跳过已验证驻留且仍需要的无变化调用；卸载、Uploading、恢复预算及失败处理保留。
Visibility/Hi-Z 原算法和每帧历史推进不变。诊断同时记录独占子阶段与按每帧相加的
Demand/Visibility 总分位数，不能将父阶段细分后的下降冒充收益。
实测与限制见[Demand/LOD 优化记录](model-demand-lod-optimization.md)。

## IndexedFallback 收集与实际绑定

ModelDrawPass 的 IndexedFallback 收集仅保留实例数据、Range、分组和 submission
去重，不记录 Pipeline、Descriptor、Chunk Vertex/Index Buffer 或实例模式 PushConstant。
Meshlet 和 DirectFallback 在接受 submission 后仍显式绑定完整图形状态；间接 Indexed
提交显式恢复实例模式，不能依赖收集阶段或前一次直接绘制留下的 PushConstant。
Instance Binding 1 继续由现有有效性检查和计算/图形 Pass 恢复路径提供。

Pipeline/Descriptor 状态仍局限于本次 execute 的同一 Layout；Compute 返回 Graphics 时
保留原有完整重新绑定。Indexed 页 Buffer 的值状态仅在最后的连续提交区间内使用，
比较 Buffer、Offset 和 Index Type；进入该区间时为空，不跨 CommandBuffer、RenderPass
或 Layout 复用，不持有资源。Draw 顺序、数量、去重、容量和退休路径不变。
实际绑定/Draw 计数使用原有 5 秒 Trace，默认关闭，不进入 Console；验证记录见
[命令记录诊断](model-command-record-diagnostics.md)。

## 模型引用集合与每帧 GPU lease

Renderer 用 ModelInstance 独立绑定版本缓存 UUID/ChunkIndex 集合；相机、名称及普通
Transform 不使绑定缓存失效。PendingUpload 使用独立任务身份，Warm 使用已有缓存版本，
Preview 保留事件式维护。InFlight 共享不可变身份集合，但每帧槽仍在 Fence 完成后释放
lease；旧集合替换不释放其他未完成帧的引用。缓存不拥有运行时/GPU 对象。
实测及验证边界见 [引用维护记录](model-reference-maintenance.md)，不代表 LOD 或完整帧优化完成。

## 可关闭的模型完整帧诊断

命令记录诊断使用同一独占计时栈，区分材质需求、Descriptor查询/创建、批次绑定、
Guard/Cull、提交遍历和Indexed命令记录。Scene/Game残差与逐帧遍历计数也单独记录；
子阶段从父阶段扣除，不能把拆分后的父计时下降称为算法优化。
实测与后续边界见 [命令记录诊断](model-command-record-diagnostics.md)。

`SENTWIN_FRAME_DIAGNOSTICS=1` 启用宿主主线程的固定容量计时，默认关闭。
Frame 从输入 Begin、事件处理覆盖至 Renderer 和输入 End；嵌套 Scope 使用
独占时间，避免将 Command Record 与子阶段重复相加。统计按视口需求、相机
矩阵变化和模型引用状态分组，5 秒限频写 Trace，不进入 Console。
记录 P50/P95/Max、未归属时间及缓存/重建计数；不开启时不调用时钟或格式化。
这是 CPU 墙钟诊断，Fence/Acquire 等待不等于 GPU 执行时间，也不改变调度、
缓存或生命周期行为。计时口径、真实 sx1 数据与限制见
[完整帧诊断](model-frame-diagnostics.md)。

## 模型启动索引与 Warm 引用维护

2026-11-01：同一 PersistentArtifactRegistry v2 分别保存源身份、Artifact 身份/文件指纹和依赖索引。
有效工程先读索引，不先全扫，不无变化保存，不预加载全部材质。v1/缺失/损坏/根路径或平台不匹配进入有进度的恢复。
首个可交互呈现后，AssetLoadTicket/async 协议的私有核对任务按逐文件指纹复用，周期轮转小批身份审计；不靠目录 mtime。
主线程分片复制快照、按 Project 操作令牌及两类 Registry Generation 验证，交换已准备的索引并预算化发布变化。
Worker 不接触活跃非线程安全 Registry；变化才异步原子保存，Player 发布快照保持只读，不创建 .meta 或修复磁盘。
此缓存不替代运行时 UUID、Artifact Payload、Range 和校验和验证；Scene 加载不重复全量刷新。
数据字段、取消、恢复、文件访问计数与实测边界见 [Registry 启动与核对](registry-startup-maintenance.md)。

GPU Mesh Cache 的 topology_generation 只随成员增加、移除或替换变化，不随命中
或 Touch 变化。Renderer 据此缓存 Warm 引用身份，不额外持有几何 shared_ptr；
引用集相同则不重建，Instance/PendingUpload 的保留操作只访问对应类别。
删除 Scene 对象清除 Active Demand，但允许 Warm Cache 为 Undo 和复用保留资源。
淘汰和 GPU 释放仍遵守原预算、In-Flight Frame 与延迟退休规则，不以删除时同步
释放全部资源来掩盖每帧维护成本。

## Runtime UI 2D 旋转

UIRect 保存有限的 `rotation_degrees`，绕 Pivot 旋转并组合父级变换。
布局四角、凸多边形裁剪、命中、Image/Texture/字形绘制使用共享几何；
Game View 与 Player 复用相同 Vulkan UI Pass。旧 Scene/Prefab 缺字段默认 0°。
Inspector 通过 ComponentPropertyRegistry 和命令事务编辑角度。
旋转手柄尚未实现；继承旋转的元素不使用原轴对齐鼠标 Move/Resize。
详细语义、验证范围与限制见 [Runtime UI 旋转](runtime-ui-rotation.md)。

资产扩展名、序列化类型与旧格式兼容规则见[资产命名规范](asset-naming.md)。

## UI Editor 设计画布与编辑态选择

UI Editor 同时显示当前 Scene 中启用、有效 Active、参考尺寸合法且未隐藏的 Canvas。
工作区按 Sort Order、稳定 GameObjectId 绘制；重叠命中使用相同规则的逆序。
每个 Canvas 有标题、参考尺寸和独立边界，标题拖动只改变观察布局，不改变 Scene
Transform、Canvas Sort Order、Rect、Dirty 或 Undo。Fit 当前与 Fit 全部共用观察变换；
完整取景允许低于通常的 5% 缩放，以容纳大工作区。
观察位置按 Canvas GameObjectId 保存到项目 Editor Session，不进入 `.scene`；仅恢复
Session 对应的当前 Scene，删除、Scene/Project 切换会清理失效 ID。静止时复用
Canvas 列表与 Scene UI 值快照，按内容 Generation/字体 Generation 更新每 Canvas
布局和绘制缓存；离屏 Canvas/控件跳过绘制与纹理预览查询。字体 Registry 元数据
最多每秒检查一次，字体加载仍在后台。此实现不新增 Runtime UI 对象树或 RenderPass。

UIEditorViewport 的纯 authoring 数学提供网格与父级/同级 Rect 边缘、中心吸附。
设计坐标网格默认 8，可设 1～256；网格默认关、对齐默认开。对齐优先于网格，
触发容差为 6 DPI 像素除以观察 Zoom，Alt 临时绕过两种吸附。Resize 只改变移动
边/中心，保留固定对边与 Minimum Size。候选 Rect 在手势开始时从有效布局捕获
为值，辅助线只在手势期间绘制，不进入 Scene 序列化或 Runtime RenderPass。
聚焦 UI Editor 且无文本输入、弹窗、Ctrl/Alt/Super、鼠标手势时，方向键每次
1 设计单位、Shift 为 10；使用按键重复事件和现有属性命令自动合并，松键/失焦/
切换选择断开合并。现有 Editor 快捷键优先，工作区屏蔽全局路由时复用原有
Undo/Redo 入口；不增加 Runtime Input 绑定。

工具栏“创建”和画布右键共用 Canvas/Image/Text/Button/Empty UI Object 入口。
创建仍使用 Scene 的 GameObjectSnapshot 与 CreateGameObjectCommand：Canvas 明确
创建在 Scene Root；控件挂在当前 Canvas 或属于它的选中有效 UIRect 下。工具栏
使用可见工作区中心，右键使用点击位置；共享 Rect 计算把坐标转换为 Anchored
Position，并限制到父级裁剪与可见画布交集。跨帧菜单只保存作用域、稳定 ID 和
坐标，提交时校验旧 Scene Generation、已删除/失活/改挂父级。无 Canvas 明确
提供创建 Canvas，不自动生成隐藏根节点。所有结构修改推迟到画布遍历结束。
创建/Redo 后共用选择回调并展开 Hierarchy 祖先路径；编辑菜单和聚焦快捷键
复用已有 Delete/Duplicate 命令与 Hierarchy 剪贴板，UI 粘贴指定明确父级，
Hierarchy 保留原有同级粘贴语义。删除不涉及 Project 纹理/字体文件。

UI Editor 在选中 Canvas 的 Reference Resolution 下复用 UIRuntimeLayoutSystem、
SceneUIImageVisuals 和 UITextDrawCache，显示 Image、中文 Text 与 Button 配色。
编辑器只对最终布局像素坐标作统一面板适配，不另写 Anchor/Pivot 公式；
纹理通过已有 AssetPreviewService 安全 Handle，字体路径由 EditorRuntimeContext/
AssetRegistry 解析并后台加载。Game View/Player 保留 RuntimeUIRenderPass。
支持按最终层级/控件绘制顺序点击选择，稳定 GameObjectId 共用 EditorSelection、
Hierarchy 和 Inspector；Hierarchy 新选择自动切换对应 Canvas，选框复用布局与裁剪。
编辑态命中不使用 Runtime RaycastTarget/Button 冒泡，也不触发 Pointer/Click；
按钮文字子对象选中 Text 自身。空白仅清除 GameObject 选择，保留 Project 资产选择。
隐藏/失活/删除节点及旧 Scene 作用域不可命中。左键拖动通过共享 Canvas Scale
和观察 Zoom 转换为 Anchored Position，使用现有组件属性 EditSession 预览，
释放只提交一条 Undo。Escape、失焦、删除、切换或画布观察变换变化取消；
四角和四边手柄通过固定对边公式调整 Size Delta 与 Anchored Position，二者
合成一个属性命令；最小可见尺寸遵守 Minimum Size（编辑手柄安全下限 0.001）。
手柄仅属于 Editor Overlay，Text 不新增 ResizeMode。缩略纹理/编辑器字形抗锯齿不是正式 Shader 的
像素级等价。详见 [Runtime UI 架构](runtime-ui-mvp-architecture.md)。

UIEditorViewport 在布局输出之后负责 5%～200% 指针锚定缩放、观察平移、Fit 和
100%；仅为编辑器内存状态。Resize/DPI 保持可见画布，不修改 Scene 数据。
InputRouter 的工作区所有权显式屏蔽 Scene/Game/Runtime 输入，捕获与失焦边界
由现有窗口输入状态控制；不新增 GLFW 回调或消息循环。

## Scene/Game 交互式视口 Resize

Scene/Game 的尺寸请求在下一安全帧边界直接采用最新值，不再等待尺寸停止变化
125ms。面板请求尺寸与实际图片显示 Rect 分离：过渡帧按现有 Render Target
比例居中显示，Picking、Gizmo、Game 输入与 UI Hit Test 使用实际图片 Rect。
尺寸变化保留兼容的主 Graphics Pipeline 和 Hi-Z Compute Pipeline，仅重建
尺寸相关目标、Hi-Z Image/Descriptor/查询资源，并失效旧深度历史。

当前仍等待 Scene/Game 纹理使用者的全部 In-Flight Frame Fence 后才释放旧资源；
完成该等待的视口路径不再重复调用 vkDeviceWaitIdle。Swapchain/其他调用保留原安全
路径。此实现消除防抖饥饿与过渡拉伸，但尚不是完全异步的 Render Target 退休系统，
重 GPU 负载下 Resize 仍可能受 Fence 等待影响。

## 2026-10-08 Windows x64 Player MVP 回归边界

Build Settings 持有有序 Scene UUID 列表及 Startup Scene；后台
`PlayerBuildService` 按 Preflight → 依赖收集 → Data/Manifest 构建 → 校验 →
原子发布处理构建。`SenTwinPlayer` 从自身安装根读取只读 Manifest 和 Data，
按 UUID 加载单个启动 Scene；Renderer、Input、C#、Physics 和 Runtime UI
使用 Player Session，不初始化 EditorLayer、ImGui 编辑器 Dock 或 Scene Undo。
便携 ZIP 及其解压目录可通过 `VerifyPlayerPackage` 校验 Manifest 文件大小、
SHA-256、包内路径与禁带文件。运行日志写入用户数据目录。

本轮完整 Debug/Release CTest 各 159 项、Debug/Release Editor 与 Player 构建及带 Camera/Cube/UI
的真实 Player 窗口检查，分别验证了自动契约和一条实际渲染/关闭路径；
**不能由此推断所有资产组合、交互、GPU 驱动或异机发布均已验收**。
特别是项目级 Build/Build & Run 按钮、Hub 新建项目、复杂工业 Model、
方向光阴影视觉效果和脚本驱动 UI 仍需真实项目逐项手测。
本机 Editor 直接打开中文空格路径测试项目时还发现并修复了关闭顺序问题：
项目级 C# 编译服务销毁后，ProjectPanel 必须使用事先缓存的任务视图，
不能再通过悬空服务指针查询。修复后 Play/Pause/Step/Stop 和窗口关闭冒烟通过。
Windows x64 单启动 Scene 是当前 MVP；Linux/麒麟、运行时 Scene 切换、
安装向导、增量补丁、加密和在线发布尚未实现。完整证据和操作清单见
[打包与最终验收](packaging.md)。

## 2026-10-07 Player 独立 Vulkan 场景输出

`SenTwinPlayer` 的 Scene 模式现在从包内 `PlayerManifest`/UUID 索引建立只读
`PlayerSceneSession`，再把其 Scene 绑定到 `VulkanRenderer::init_player`。后者复用
Editor 已有的 Artifact 流送、模型批处理、Chunk/LOD/Meshlet、Hi-Z、方向光阴影和
Runtime UI 绘制路径；最终 Game Render Target 通过 Player 专属全屏呈现管线输出到
Swapchain，不经过 EditorLayer 或 ImGui。Runtime Tick 仅由 Player 主循环调用一次，
Renderer 不重复更新 Scene。Player 使用 Game Camera；没有有效 Camera 时沿用现有
安全视图回退。

窗口最小化/零尺寸时不提交 Vulkan 帧；恢复和 Resize 通过现有 Swapchain 重建路径。
重建和关闭先等待 GPU 使用结束，再退休呈现 Descriptor、Render Target、UI Buffer、
Font Atlas 与 Texture；普通 Texture/Model 上传沿用帧内上传与缓存生命周期。
Scene UI 点击通过 InputRouter 的 Player 输入快照、Layout/Hit Test、Pointer/Keyboard
事件系统处理，不读取 ImGui 全局输入。Scene 模式包必须携带渲染 SPIR-V 与
`Data/Fonts/Inter-Regular.otf`；缺失时启动给出明确错误，旧格式 Model Artifact
给出 Reimport 诊断，不伪装为已绘制。隐藏窗口的现行格式工业 Model Artifact
检查记录了模型 Draw，且修复了初次 Hi-Z Descriptor 布局和 Scene RenderProxy
清理时的 GPU Mesh 引用残留。包内 UI Texture Artifact 也经过真实 GPU 上传；
失败纹理保持安全占位并等待失效/Reimport，而不逐帧重试。实际画面、鼠标点击、窗口重建及正式发布包仍需
用户桌面验收；自动/隐藏窗口 GPU 检查不替代这些验证。

## 2026-10-07 Player 输入宿主与固定 Runtime Tick

Player GLFW 窗口通过 InputSystem 驱动唯一输入帧，项目 Action、C# Behavior 和
Physics 使用独立 Session 身份。Player-only 路由不依赖 Editor/ImGui；暂停、单步、
固定步 Mutation 安全点和退出清理不调用 Editor Undo 或 Stop Snapshot 恢复。
具体顺序及未接通的图形边界见 [Player Runtime 输入](player-runtime-input.md)。

## 2026-10-07 Player Startup Scene 生命周期

Player 新增只读包索引、UUID Startup Scene 加载和 PlayerSceneSession，持有 Input、
Physics、Behavior、可选包内 C# Host 与 UI Session/Layout；不建立 Editor 项目。
日志写入 LocalAppData，失败回滚/重复关闭不保存包内 Scene。
此节记录当时的清屏阶段；模型 GPU 和 Scene/UI 提交的当前状态见本文顶部。
格式、顺序、验证和当前限制见 [Player Scene lifecycle](player-scene-lifecycle.md)。

## 2026-10-06 独立 Player 清屏入口

新增 Windows x64 `SenTwinPlayer` 目标、PlayerMain、PlayerRuntimeContext 和参数解析。
默认只从 exe 同目录解析包；显式 `--build-output` 仅作为开发内容覆盖。
复用底层 GLFW/Vulkan Context/Swapchain，不启动任何 Editor 面板或 ImGui。
此节记录最初的 `ClearOnly` 引导阶段；当前 Scene 模式见本文顶部。
构建、包布局、缺失依赖及手动验证边界见 [Player bootstrap](player-bootstrap.md)。

## 2026-10-06 Player / Editor 公共运行时边界

公共身份、资源路径、已发布脚本程序集查询和初始化/释放顺序已提取到
`src/runtime/`；Runtime Scene Mutation 应用实现不再位于 EditorLayer。
AssetManager 提供不扫描、不 Import、不修复/保存 Registry 的冷启动快照入口；
InputRouter 提供无 ImGui 的 Player 路由。Editor 保留原启动与 Play/Stop 行为。
此节记录当时的 Editor 宿主依赖；Scene 模式现由独立 Player 初始化同一 Renderer。
具体调用链、初始化顺序、已拆除与待拆分部分见
[Player 运行时边界](player-runtime-boundary.md)。

## 2026-10-06 Runtime UI MVP 现状与边界

Runtime UI 复用 Scene 的 `GameObjectId`、层级、组件快照与命令体系；
`UICanvas`、`UIRect`、`UIImage`、`UIText`、`UIButton` 已接入 Scene/Prefab
持久化、复制和 Play/Stop Authoring Snapshot。Canvas 目前只有 Screen Space
Overlay。Game View 场景绘制后通过独立 Runtime UI Pass 绘制矩形、共享纹理
及字形；不把 UI Quad 放进模型 SceneRenderData、Chunk Demand、LOD、Meshlet、
Hi-Z 或模型 Picking。输入由 InputRouter 的 Game View 快照进入布局、命中和
Pointer/Keyboard 事件，再向 Runtime Behavior/C# 分发 Button Click；订阅使用
稳定对象身份和 Play Session，Stop 不写回编辑 Scene。

UIImage 的 Texture 只保存 Asset UUID，正式纹理使用共享 Texture Residency；
未就绪或缺失时使用安全占位，旧绑定按 Generation 拒绝。字形 Atlas 和 UI Pass
按 Frame In Flight/目标重建边界回收，项目字体按 UUID 解析；可见项目字体目前
仍在渲染线程同步加载，首次显示大字体可能卡顿。包内有 Inter 及 Runtime UI
Shader，**没有随包分发中文字体**：Windows 开发环境可使用系统黑体回退，
独立项目在其他环境须提供项目字体。不得把系统字体视为可分发资源。

当前 Layout 对未变节点复用计算结果，Text 有字形绘制缓存，但 Renderer 和
输入路由仍逐帧采集 Scene UI 值，绘制命令也逐帧构造；因此“海量静止 UI
完全不遍历或重建控件”尚未满足，需要独立的 UI 变更 Generation/缓存失效
收敛及真实压力测量。真实 UI GPU 绘制、资源删除/Reimport、窗口 Resize、
项目切换和关闭竞态不能由纯值单元测试推断已完全通过。

MVP 不支持 Scroll View、Input Field、World Space Canvas、动画、复杂布局、
富文本或完整导航系统。下方 2026-10-04 的基础边界是历史阶段记录，不能
作为当前组件接入状态。

## 2026-10-04 Runtime UI 基础边界

已加入语言与图形后端无关的 Canvas/Rect/Image/Text/Button 纯值类型、布局/绘制/
交互接口及 `RuntimeUiSession` 身份生命周期。它们以现有 `GameObjectId` 为
对象身份；当前尚未注册 Scene Component、接入 Game View 或持久化，打开
编辑器不会出现 UI。职责映射、Play/Stop、资源 UUID 与后续接入顺序见
[Runtime UI MVP 架构](runtime-ui-mvp-architecture.md)。

## 2026-10-04 Physics MVP 收敛状态

当前 Physics 是每个 Play Session 独立的 Jolt-backed `PhysicsWorld`，由
`PhysicsRuntimeSession` 按固定步推进；Edit Scene、Undo/Redo 和持久 Revision
不接收物理模拟结果。Stop 先使 Runtime 请求失效、销毁 Body/World，再由
Authoring Snapshot 恢复场景。Scene/Project/Play Generation、稳定
GameObjectId/ColliderInstanceId 与 index+generation Body Handle 隔离旧结果，
组件不持有 Jolt 指针。Box/Sphere Collider 和 Dynamic/Kinematic Rigidbody
支持 Scene/Prefab/Snapshot、Add/Remove/Undo/Redo；无 Rigidbody 的 Collider
作为 Static Body。Physics Query 首版只有 Raycast（LayerMask、Trigger 策略），
C# API 和 Collision/Trigger 回调通过 Native/Managed 值 ABI 映射。

Scene View Physics Debug Draw 是 Editor Overlay，使用有预算的纯值快照，
不进入 SceneRenderData 模型 Pass、LOD/Chunk/Meshlet/Hi-Z 或 GPU Cache。
固定步最多追赶 8 次；Sleeping Dynamic 不重复读取 Pose 或写回 Transform，
只有 Shape/关键配置变化才重建 Body。默认上限为 2048 Body、4096 Body Pair
和 4096 Contact Constraint，覆盖 1000 Static + 100 Dynamic 自动压力场景；
这不是无限容量或编辑器实测帧率承诺。统计每 120 帧写 Trace，正常物理帧不刷 Console。
具体实现和已知边界见 [Physics runtime integration](physics-runtime-integration.md)。

未实现 CapsuleCollider、MeshCollider、Compound Collider、PhysicsMaterial Asset、
Joint、CharacterController、Vehicle、Cloth、Ragdoll、ShapeCast/Overlap、
RaycastAll、完整 Collision Matrix 编辑器、网络确定性物理，也不声称完整 Unity Physics 等价。

## 2026-10-02 Physics 基础（历史阶段，已被上方 MVP 状态取代）

新增独立的值类型 `PhysicsWorld`/`IPhysicsBackend` 边界和 Jolt 首个后端。
每个未来 Runtime Scene/Play Session 将独立拥有 World；对象映射使用稳定 ID
及 index+generation+world_id 句柄，不保存 Jolt Body 指针。当前只有无窗口
后端初始化、Body 基础操作和测试；尚无 Collider/Rigidbody Component、Inspector、
Scene Tick 或 C# 物理 API。详见 [Physics foundation](physics-foundation.md)。

## 2026-09-17 Project Model 缩略图闭环

ModelPreviewSource 后台有界读取容器索引、最低完整 LOD 索引和实际引用顶点，
不读取 Meshlet 数组或请求全部 LOD0。应用服务将 Model Payload 交给独立离屏
渲染器，复用现有图形提交及 Frame Fence；Render Ticket 保存请求 Generation
和服务 Session，完成且身份有效才注册 ImGui 纹理并 publish_ready。
Project 可见树形行使用真实 GPU Handle。Preview 引用独立于 Instance 和
Active Model Demand，最后 UI GPU 使用完成后才释放。删除、Reimport 和项目
切换拒绝旧结果，退休不增加逐预览 Fence、同步等待或 Scene Modified。

## 2026-09-16 Material 预览发布

MaterialPreviewProvider 在现有服务后台生成固定球体 RGBA8，通过 Texture 已验证
的共享上传与 Handle 退休适配器发布。Texture 和 CPU Material 共用预算，Model
几何不被该适配器消费。纹理按 UUID 解析，缺失使用语义默认值；近似 CPU 着色
不修改 Scene Shader。Material 重建使用 200ms debounce 和 Generation 校验；
关联纹理目前采用 Registry 缓存值的保守失效，尚无精确反向依赖索引。

## 2026-09-16 Texture 源文件预览路由

Registry 扫描为 PNG/JPEG/TGA/BMP/HDR 源文件维护随机 UUID `.meta`。
Project 可见行通过服务查询，后台 Provider 准备像素，渲染线程复用共享上传
Timeline/Fence，完成并校验 Generation 后发布受控 Handle。树形行内使用
非交互 AddImage 保留原 Selectable 的选择、拖拽、右键身份；未就绪保留 `[T]`。
预览不创建 Artifact、不进入 Scene Residency、Revision 或 Undo 历史。

更新时间：2026-08-12

## 1. 文档定位

本文以当前仓库源码为准，描述 SenTwin 已经落地的结构、仍在收敛的技术实现和后续规划。

状态定义：

- **已实现**：已有实际代码路径，并且可以参与编辑器运行或自动化测试。
- **部分实现**：主流程已经接通，但兼容性、性能、工具体验或平台验证尚未达到生产要求。
- **规划**：只有数据类型、格式预留或设计结论，不能视为已完成能力。

SenTwin 当前仍是面向国产化环境的三维引擎与编辑器技术原型，不是完整商业引擎。主要开发和验证环境是 Windows、Visual Studio 2022、CMake 与 Vulkan；麒麟 Linux 和国产 GPU 尚未完成实机验证。

## 2. 总体分层

```text
VulkanApp
├── Window
│   ├── IWindow
│   └── GlfwWindow
├── RHI
│   ├── IRhiRenderer
│   ├── NullRhiRenderer
│   └── VulkanRhiRenderer
├── Editor
│   ├── EditorLayer / ImGuiLayer
│   ├── EditorProjectPanel
│   ├── EditorSelection
│   └── EditorCamera
├── Scene
│   ├── GameObjectContainer
│   ├── GameObject + Components
│   ├── ModelInstance 运行时适配
│   └── SceneRenderData
├── Assets
│   ├── AssetManager
│   ├── Asset Registry
│   ├── Persistent Artifact Registry
│   ├── Model Import
│   └── CPU Asset Cache
└── Vulkan Runtime
    ├── VulkanTextureSystem
    ├── VulkanVisibilitySystem
    ├── VulkanModelDrawPass
    ├── GPU Cache / Residency
    └── VulkanRenderer
```

核心数据流：

```text
FBX / OBJ / glTF / GLB
        ↓ Assimp（仅导入阶段）
SenTwin CPU Assets
        ↓ Import Transaction
.model / .mesh / .material / .texture
        ↓ Runtime Loader / Cache
GameObject + Components / ModelInstance
        ↓
SceneRenderData
        ↓
VulkanVisibilitySystem
        ↓ VisibleDrawList
VulkanModelDrawPass
        ↓
VulkanRenderer
        ↓
Command Buffer Submit / Present
```

### 2.1 运行环境与目录边界

SenTwin 将运行环境明确分为四类。各类目录具有不同的所有者和生命周期，不能通过进程当前工作目录混用：

| 目录类别 | 上下文 | 当前内容 | 写入原则 |
| --- | --- | --- | --- |
| Hub Installation | `HubRuntimeContext` | `SenTwinHub`、Hub Resources 和 Hub 运行依赖 | 正式安装环境按只读资源处理，不保存 Editor 或项目数据 |
| Editor Installation | `EditorRuntimeContext` / `EditorInstallation` | 按版本隔离的编辑器、`assets/editor`、Shader、Template 和运行依赖 | 由 Manifest 标识；正式安装环境按只读资源处理 |
| Hub / Editor User Data | `HubUserDataContext` / `EditorUserDataContext` | Hub 设置、Editor 安装注册表、最近项目、日志、Editor 设置和会话 | 位于用户配置目录；Hub 与 Editor 相互隔离 |
| User Project | `ProjectContext` | `.project`、Assets、Library、Logs、Temp、ProjectSettings | 只保存该项目的数据，不得回写 Editor Installation |

Windows 上 Hub User Data 默认位于 `%LOCALAPPDATA%\SenTwin\Hub\`，Editor User Data 默认位于 `%LOCALAPPDATA%\SenTwin\Editor\`；麒麟 Linux 为两者预留对应 XDG 配置目录。User Project 可以位于用户选择的任意安全、可访问目录，正式打包版本不得把 Hub 或 Editor Installation 当作项目根目录。

Windows 正式布局已分离 Hub 和 Editor：Hub 位于 `Hub/`，Editor 位于 `Editors/<version>/`，可以并存多个版本。Hub 通过 `EditorInstallationRegistry` 和 `EditorManifest.json` 发现 Editor，不再假定 Editor 与 Hub 位于同一目录。CMake/CPack 分别生成 Hub 与带版本的 Editor 发布包，并执行各自的安装布局检查。开发构建可以由 CMake 注入 Development Editor Candidate，但正式包不扫描源码或 `build` 目录。

```text
SenTwin Installation
├── Hub/SenTwinHub.exe
├── Hub/Resources
└── Editors/<version>
    ├── EditorManifest.json
    ├── SenTwinEditor.exe
    ├── Runtime/dotnet
    ├── Managed
    ├── Tools/SenTwin.ScriptCompiler
    ├── ManagedLicenses.json
    ├── assets/editor
    ├── shaders
    └── Templates

%LOCALAPPDATA%/SenTwin
├── Hub
│   ├── HubSettings.json
│   ├── InstalledEditors.json
│   ├── RecentProjects.json
│   └── Logs
└── Editor
    ├── User Settings
    ├── Sessions
    └── Logs

User Project
├── <ProjectName>.project
├── Assets
├── Library
├── Logs
├── Temp
└── ProjectSettings
```

### 2.2 编辑器与项目上下文

**已实现**

- `EditorRuntimeContext` 从可执行文件位置发现 `InstallationRoot`，并提供 EditorResources、Shader、Font、Icon、Theme、Built-in Resource 和 Template 根目录。正式路径不依赖进程 Current Working Directory；Debug 开发构建可以使用 CMake 注入的开发根目录作为兼容来源。
- `ProjectDescriptor` 是 `.project` 的 UTF-8 描述数据，保存格式版本、引擎版本、项目名称、项目 UUID 和各项目目录名称。
- `ProjectContext` 保存规范化绝对路径，包括 ProjectFile、ProjectRoot、AssetsRoot、LibraryRoot、LogsRoot、TempRoot 和 ProjectSettingsRoot。Asset、Registry、Artifact、Scene、Import、项目日志和项目会话从该上下文取路径。
- `ProjectSettingsService` 读写 `ProjectSettings/ProjectSettings.json`，第一版保存默认 Scene、VSync/MSAA/LOD/Meshlet/Hi-Z 渲染选项、Linear/Gamma 颜色空间、模型导入默认值和项目单位。文件采用 UTF-8、临时文件和原子替换；缺失或损坏时返回默认设置，损坏只产生项目日志警告，不阻止项目启动。
- `EditorSession` v2 位于项目 `Library/EditorSession.json`，只保存可丢弃的用户工作状态：当前/最近 Scene、ImGui 面板布局、Scene Camera、稳定 GameObjectId 选择和 Project 面板目录。它不写入 `.scene` 或 `ProjectSettings`，并通过 `ProjectUuid` 拒绝跨项目恢复。
- Session 中 Scene 和 Project 目录使用当前 Assets 相对路径，选择使用稳定 GameObjectId；不存在、越界或属于其他项目的数据会按字段安全丢弃。Scene 尚未具备独立 Asset UUID，因此当前/最近 Scene 属于文档路径状态，而不是通用资源引用；其他资源引用仍由 Scene/Component 的 Asset UUID 管理。
- 有效 Session 优先于项目默认 Scene；Session 无效时使用 ProjectSettings 中的 Assets 相对默认 Scene，再回退到项目已有 Scene或内存 Untitled。模型导入入口已应用项目级导入默认值；渲染选项、颜色空间和项目单位目前为持久化数据模型，尚未全部动态接入 Vulkan 重建流程。
- `ProjectLoader` 读取并验证 `.project`，阻止目录越出 ProjectRoot，准备必要目录并检查权限。结构化错误覆盖文件缺失/损坏、格式版本、UUID、安全路径、目录创建、权限和引擎版本不匹配。
- `EditorProjectLifecycle` 是 SenTwinEditor 当前项目的唯一生命周期状态机，维护 `Unloaded → Loading → Loaded → Closing → Closed`，任一加载或初始化错误进入 `Failed`。它接收 ProjectLoader 成功结果，并强制实际模块按 Project Log、AssetManager、Asset Registry、Artifact Registry、Scene Session、Renderer 顺序上报；取消或乱序会拒绝继续初始化。关闭时由现有 Renderer 反向收尾 GPU 上传、后台任务、Scene 和 Asset 资源，最后关闭项目日志并释放生命周期持有的 ProjectContext。
- 关闭窗口并通过未保存 Scene 确认后，Lifecycle 在最终收尾 UI 帧之前进入 `Closing`。Editor 随即禁止新的 Import/Reimport、Asset Event、Model/Chunk/Texture/GPU Upload，取消未提交的 Import 与 Artifact Job，通过 Upload Queue Timeline/Fence drain 已提交任务，保存允许保存的 Scene 和 EditorSession，再依次释放可见性/CPU-GPU Cache、Scene、AssetManager、Registry、Vulkan 资源，项目日志最后关闭。`ProjectContext` 在 `complete_close()` 前始终保留。
- `Project Diagnostics` 面板只读显示项目身份、`.project`、项目目录、当前 Scene，以及 Asset/Artifact/Persistent Registry 的条目与健康状态。面板可打开项目和日志目录、请求全量 Registry 重建，并在确认后清理项目 Temp 与未引用 Artifact；Project UUID 不提供编辑入口。
- `ProjectCreationService` 提供不依赖 UI 的事务式项目创建：在临时目录生成标准结构，从 `EditorRuntimeContext::TemplateRoot` 应用 Empty 模板，通过 `ProjectLoader` 验证后再发布最终目录；失败不会留下半成品项目。
- `ProjectTemplateCatalog` 扫描 `TemplateRoot/*/Template.json`，向 Hub 提供模板身份、名称、说明、图标、格式版本、可用状态和诊断；当前仅启用 Empty，损坏、版本不兼容或携带生成缓存/固定 ProjectUuid 的模板不可创建。
- `OpenExistingProjectJob` 在 Hub 后台对用户明确选择的 `.project` 执行完整 `ProjectLoader` 加载；只有成功结果才提交到 `RecentProjectsStore` 并启动 Editor，失败结果不会进入最近项目或调用项目创建服务。
- Hub 的 `Locate Project` 通过后台加载候选 `.project` 并比较稳定 `ProjectUuid`：一致时仅更新原记录规范化路径且保留 LastOpenedTime；不一致时要求用户明确选择作为新项目添加，禁止按文件名猜测身份。
- `HubPlatformShell` 集中处理已校验绝对 `.project` 的文件管理器定位与路径复制；Windows 使用 Shell/Clipboard 宽字符 API，不经过命令解释器，麒麟 Linux 保留结构化平台扩展入口。
- `EditorLaunchService` 只接受已验证的 `ProjectContext` 和具体 `EditorInstallation`，使用该安装的可执行文件传递绝对 `--project` 路径；它不自行搜索版本，不会切换工作目录。
- `EditorLaunchService` 同时跟踪由当前 Hub 启动的 Editor 进程（ProjectUuid、PID、StartTime、Executable、运行状态）；同项目重复启动必须经用户选择聚焦或新实例，Hub 不拥有或终止 Editor 进程。
- `EngineVersionCompatibility` 在 Hub 启动 Editor 前比较项目与本地 Editor 的 `major.minor.patch` 版本：完全一致为 Compatible；仅 patch 不同或项目未声明版本为 Warning，必须由用户确认；major/minor 不同或版本格式非法为 Incompatible，并阻止启动。ProjectLoader 允许 Warning 结果继续进入 Hub，但拒绝 Incompatible。
- `HubTaskQueue` 为 Hub 提供统一任务视图，覆盖项目校验、项目创建、模板扫描和 Editor 启动。任务统一使用 Queued、Running、Completed、Failed、Cancelled 状态，并记录进度、耗时、错误和取消能力；后台结果由主线程按预算提交，完成历史有保留上限，关闭 Hub 时取消并等待尚未结束的可取消任务。
- `HubErrorPresenter` 将 ProjectLoad、ProjectCreation、Template 和 EditorLaunch 的结构化错误转换为简洁用户提示；底层错误码、路径、参数和文件系统诊断写入 Hub Trace 日志并可复制。相同稳定错误会合并计数，避免重复卡片或弹窗风暴。
- SenTwinHub 复用 spdlog 封装，但日志固定写入 `HubUserDataContext::logs_root`，文件名使用 `SenTwinHub-<timestamp>.log`。文件 sink 通过 `std::filesystem::path` 打开并写入 UTF-8，支持中文用户目录。事件按 `Hub.Startup`、`Hub.TemplateScan`、`Hub.ProjectValidation`、`Hub.ProjectCreation`、`Hub.RecentProjects` 和 `Hub.EditorProcess` 分类；Editor User Data 和项目 Logs 不参与 Hub 日志，轮询更新不产生日志。
- `EditorUserDataContext` 提供 Editor 设置根目录、Editor Logs 和按 ProjectUuid 隔离的会话路径，始终位于安装目录与项目目录之外。
- `RecentProjectsStore` 使用 `HubUserDataContext::recent_projects_file` 以 UTF-8 原子保存最近项目，按 UUID/规范化路径去重；路径失效会标记不可用，而不是删除历史记录。

### 2.3 命令行项目启动流程

**已实现**

`EditorCommandLine` 支持 `--project <path>`、`--project=<path>`、相对路径、空格和中文路径，以及 `--help`。正式启动顺序为：

```text
发现 EditorRuntimeContext
→ 解析 EditorCommandLine
→ 初始化 EditorUserDataContext / RecentProjectsStore
→ 选择并通过 ProjectLoader 校验项目
→ 固定 ProjectContext
→ 初始化项目日志
→ 初始化 VulkanApp、AssetManager、Scene、Renderer 和 Editor UI
```

项目选择优先级为：显式 `--project`、最后一次成功打开的项目、Debug 开发兼容项目。显式项目加载失败时立即停止，不会静默打开其他项目。最近项目恢复也必须重新通过 `ProjectLoader`，不能复用旧 `ProjectContext`。

### 2.4 SenTwinHub 与本地 Editor 版本管理

**已实现（本地版本管理 MVP）**

- Development Compatibility 只用于 Debug 开发构建，并且仅在没有显式项目、也没有可恢复最近项目时启用。
- 兼容入口可以使用源码开发根目录构造旧项目上下文，但不再修改 `std::filesystem::current_path()`；运行时项目路径仍全部来自构造出的 `ProjectContext`。
- Release/正式打包不注入开发根目录，不得回退读取安装目录内的 Assets、Library、Logs 或 Temp。

- `HubRuntimeContext` 保存 Hub Installation、Hub Resources、EditorsRoot、Hub Settings、Hub Logs、InstalledEditors Registry 和 Template Catalog 路径，不再持有单一 Editor 路径假设。
- `HubUserDataContext` 将 HubSettings、InstalledEditors、RecentProjects 和 Hub Logs 隔离到 `%LOCALAPPDATA%/SenTwin/Hub`；`EditorUserDataContext` 只保留 Editor 设置、日志和按 ProjectUuid 隔离的会话。
- `EditorManifest` 标识每个 Editor 安装的版本、平台、架构、可执行文件、BuildType/Commit、MinimumHubVersion、DotNetRuntimeVersion、ScriptApiVersion 与必需资源，并检查格式、路径越界和平台/架构。
- 正式 Editor 包携带私有 .NET 10 Runtime、hostfxr/nethost、ScriptCore/ScriptHost、ScriptCompiler/Roslyn 和 Managed License 清单；它不依赖系统 dotnet、源码目录、NuGet Cache 或开发机绝对路径。Hub 包不携带且不初始化项目脚本 Runtime。Windows x64 为当前发布目标，CMake RID 选择为麒麟 Linux 预留 linux-x64 与 linux-arm64；Native/Managed 边界不使用 C++/CLI 或 Win32 专属 ABI。
- `EditorInstallationRegistry` 持久化多个本地 Editor，支持 ID/版本/路径查询、去重、校验、默认版本和失效记录；`EditorInstallationScanner` 只扫描受管 EditorsRoot 中带 Manifest 的直接子目录。
- `EditorVersionResolver` 按项目 EngineVersion 返回 ExactMatch、CompatibleMatch、VersionMissing、InstallationMissing、InstallationDamaged 或 Incompatible；既有项目不会静默改用默认 Editor。
- Hub 安装页由 Registry 驱动，支持导入本地 Manifest、设置默认 Editor、重新校验和移除记录。Create Project 使用明确 EditorVersion 并写入 `.project`。
- Distribution Package 使用本地 ZIP、PackageManifest、文件大小/SHA-256 和路径安全校验；`EditorInstallationService` 按验证、临时解压、完整性检查、原子发布、Registry 登记的事务流程安装。
- `EditorUninstallService` 区分 Remove Record 和 Uninstall Managed Editor。只有位于 EditorsRoot、带安全 Marker 且未被运行进程使用的受管安装才允许删除；外部导入版本只能移除记录。
- Hub 已支持 zh-CN/en-US 的 `HubLocalizationCatalog`，页面、状态、任务和错误文本通过 TextId 集中管理；技术日志、路径和版本号不翻译。

**尚未实现**

- 网络 Editor 版本目录、下载、断点续传、在线更新和安装源签名校验。
- 账号、授权、云项目/云同步、团队协作和远程服务。
- 插件市场、插件下载/安装、依赖解析和更新。

## 3. Application、Window 与 RHI

### 3.1 Application

**已实现**

- `VulkanApp` 负责窗口、RHI 后端和应用主循环的组合。
- 应用层通过窗口抽象工作，不直接把 GLFW 类型扩散到场景和资源代码。
- 日志统一通过 spdlog 封装接口输出。

### 3.2 Window

**已实现**

- `IWindow` 定义窗口能力。
- `GlfwWindow` 提供当前 Windows/GLFW 实现。
- 原生句柄限制在窗口和 Vulkan Surface 适配边界。

**部分实现**

- 抽象边界已经存在，但尚未提供 SDL、Wayland 或麒麟专用窗口实现。

### 3.3 RHI

**已实现**

- `IRhiRenderer` 是渲染后端接口。
- `VulkanRhiRenderer` 是当前图形后端。
- `NullRhiRenderer` 支持无图形设备、测试和架构验证场景。

**部分实现**

- 当前 RHI 仍偏薄，部分 Vulkan 生命周期由具体后端直接管理，尚不是完整的跨 API 资源抽象。

## 4. Scene 与 GameObject + Component

### 4.1 统一对象身份

**已实现**

- `GameObjectId` 提供稳定对象 ID。
- `GameObject` 保存 Name、Active、Parent、Children 和 Component 集合。
- `GameObjectContainer` 支持创建、查找、复制、删除和修改父级。
- 父子关系支持循环检测。
- `TransformComponent` 保存 Local Position/Rotation/Scale，并传播 World Transform。
- Reparent 支持选择是否保持世界坐标。
- Scene GameObject 删除已通过 `DeleteGameObjectCommand` 接入 Undo/Redo。命令只保存纯值子树快照、稳定 ID、原父级/兄弟位置和选择状态，不保存运行时或 GPU 指针。
- EditorCommandStack 同时限制历史条数和快照字节；大型子树计入 Undo History Bytes，超限释放最旧命令，Redo 清空立即释放快照。

当前组件：

- `TransformComponent`
- `MeshRendererComponent`
- `ModelComponent`
- `CameraComponent`
- `DirectionalLightComponent`

普通 Primitive 与导入模型已经使用同一套 GameObject 身份体系。旧的普通可渲染对象所有权路径已经移除。

### 4.2 ModelInstance 适配

**现有实现及兼容边界**

- `ModelComponent` 通过 GameObject 包装运行时 `ModelInstance`。
- 模型保留导入节点名称、父子层级、局部 Transform、Mesh/Material 引用以及 Chunk/LOD/Meshlet GPU 路径。
- GameObject Transform 和 Active 可以控制整个模型。
- 模型节点可以作为编辑器内部子选择。

`ModelInstance` 当前仍是模型运行时资源和节点数据的适配对象，不等同于第二套编辑器对象身份。后续可以继续收敛其所有权，但不应在未验证前直接移除。

新模型 Prefab 入口采用同一套 GameObject 身份创建可编辑零件，基于生成模板及 MeshRenderer 子资源绑定恢复。ModelComponent 与 ModelInstance 保留在既有数据的兼容链路，待显式转换经实测后逐步收敛。见[实例化与兼容转换](model-prefab-implementation.md)。

### 4.3 Camera 与 Light

**部分实现**

- Camera 和 Directional Light 已通过组件进入 GameObject、Hierarchy、Inspector 和 Scene 保存格式。
- Scene 中仍保留少量 `CameraObject` / `LightObject` 兼容适配数据，用于现有 Game View 和光照路径同步。
- 这些兼容对象不是新的场景对象体系，后续应在渲染数据提取稳定后继续收敛。

### 4.4 Scene 格式

**已实现**

- 当前 Scene 格式版本为 v5。
- 保存内容包括 GameObjectId、Name、Active、父子关系、Transform、组件和资源引用。
- `MeshRendererComponent` 保存 MeshRef / MaterialRef。
- `ModelComponent` 保存 ModelRef 与 Instance Transform。
- 加载时通过 AssetManager 和 Artifact Registry 恢复资源。
- Missing Material 使用默认材质；Missing Model 保留缺失状态并输出日志。
- 旧版 `objects` / `model_instances` 场景可以迁移读取，重新保存后写入 v4。
- 项目首次打开按“有效 EditorSession → Assets 中已有 Scene → 内存 Untitled”选择初始 Scene。Untitled 包含基础 Camera 和 Directional Light，但启动阶段不写入 `.scene`。
- Untitled 第一次保存进入 Save As，目标必须位于当前项目 `Assets` 内；已有 Scene 只会被打开，不会在首次启动流程中被覆盖。

### 4.5 SceneRenderData

**已实现**

`Scene::extract_render_data()` 从组件化场景提取只读渲染快照：

```text
GameObject + Components
        ↓
SceneRenderData
├── Camera
├── Directional Light
├── Mesh Renderers
└── Models
```

渲染模块不再依赖多套编辑器选择索引，也不直接把场景对象容器作为模型绘制列表。

## 5. Editor

**已实现**

- Docking 编辑器布局。
- Scene、Game、Hierarchy、Inspector、Project、Console 面板。
- 基于 `GameObjectId` 的 `EditorSelection`。
- Hierarchy 展示 GameObject 父子结构，并可展开模型节点。
- Inspector 使用 GameObject Header 与组件区域。
- Primitive 和 Model 支持选择、复制、删除、改名、Active、Transform。
- W/E/R Gizmo 支持移动、旋转和缩放。
- Q/鼠标中键支持 Scene 相机平移。
- Project 支持创建 Material、导入模型、刷新、移动、重命名、删除和 Reimport。
- Hierarchy/Inspector 的 Scene GameObject 删除支持撤销和重做，并复用 Scene mutation 路径同步 Selection、Transform、Bounds、SceneRenderData、RenderProxy、Picking 与 Visibility。

**部分实现**

- Play/Pause/Step/Stop、内置 Runtime Behavior 与 C# Script MVP 已形成同一 `RuntimeBehaviorWorld` 生命周期闭环。此处原为物理和 Player 接入前的阶段记录；当前已具备 Physics MVP 与 Windows x64 单启动 Scene Player，验收边界见本文顶部。
- 通用 Add/Remove Component、Prefab MVP 与 ScriptComponent Inspector 已接入；多选组件编辑仍未形成。
- Project Asset 文件删除（包括 `.meta` 与 Artifact）不属于 Scene Undo/Redo；当前删除历史只覆盖 Scene GameObject。
- 场景资源管理仍以默认场景和打开/保存操作为主，不是完整的多场景工作流。

## 6. Asset Registry 与 AssetManager

### 6.1 Asset Registry

**已实现**

- `AssetRegistry` 和 `AssetRegistryEntry` 提供 UUID 到相对路径的双向索引。
- 启动和 Project Refresh 使用同一套扫描与差异比较逻辑。
- 可识别 Added、Modified、Moved、Removed。
- 检测空 UUID、保留 UUID、重复 UUID和重复路径。
- Material 文件移动或重命名时 UUID 保持不变。
- 删除资源后使运行期缓存失效，并触发 Missing Asset 回退。

项目 Material 使用 `assets/**/*.mat`；`AssetManager` 负责加载和缓存 MaterialAsset。

### 6.2 Persistent Artifact Registry

**已实现**

- `Library/ArtifactRegistry.registry` 持久化 Artifact 身份和来源关系。
- 保存 Artifact UUID、类型、相对路径、Source UUID、Source Path、依赖和格式版本。
- 建立依赖与反向依赖索引。
- 支持 Valid、SourceMissing、ArtifactMissing、Orphaned、ImportFailed 生命周期状态。
- 支持 reconcile、从磁盘修复/重建和 Clean Unused Artifacts。

磁盘 Artifact 生命周期和内存 Residency 是两个独立概念，不能混用。

## 7. 模型导入与 Artifact

导入产生的模型 Prefab 模板、持久节点映射和可编辑实例是后续交付目标。以下小节记录现有导入与 Artifact 能力，新增模型模板按[技术方案](model-import-architecture.md)的版本化发布方式接入。

### 7.1 导入边界

**已实现**

- `IMeshImporter` 是统一模型导入接口。
- `AssimpMeshImporter` 是当前实现。
- `ModelImportService` 负责选择 Importer、复制源文件、处理依赖和启动导入。
- 当前入口识别 FBX、OBJ、glTF 和 GLB。
- Assimp 只存在于编辑器/资源导入阶段；运行时不直接解析源模型。

导入结果转换为 SenTwin 自有 CPU 数据：

- `ModelAsset` / `ModelNode`
- `MeshAsset` / `SubMesh`
- `MaterialAsset`
- `TextureAsset`
- 骨骼与动画数据类型预留

**部分实现**

- 节点树、顶点、索引、法线、切线、UV、顶点颜色、材质、纹理和包围盒已有实际转换路径。
- 骨骼权重可以读取并写入顶点流，导入统计能够识别骨骼和动画数据。
- `SkeletonAsset` 层级输出和 `AnimationAsset` 转换尚未实现；当前只记录明确的 Deferred 信息，不能描述为已支持骨骼动画。
- FBX、OBJ/MTL、glTF/GLB 的材质语义差异已有映射，但复杂 DCC 材质、特殊扩展和所有 Assimp 版本差异尚未完整覆盖。
- 工业模型节点层级默认保留；大模型拆分策略仍需根据真实数据持续调优。

### 7.2 外部纹理依赖

**已实现（基础版本）**

- 导入服务收集模型实际引用的外部纹理。
- 支持相对路径、绝对路径、常见纹理目录和 `.fbm` 目录。
- 项目内使用稳定的模型依赖目录保存纹理。
- 支持 TGA、PNG、JPG/JPEG、BMP 和 HDR 依赖识别。
- `.meta` 保存依赖路径、哈希和类型；未变化依赖可在 Reimport 时复用。
- 缺失纹理使用对应默认纹理，不阻断模型导入。
- 文件路径通过 UTF-8 路径适配处理。

**部分实现**

- 仍需继续用中文路径、同名贴图、源目录移动和不同 DCC 导出方式做真实资产回归。

### 7.3 `.meta`、增量导入与事务

**已实现**

- 模型源文件旁保存 `.meta`。
- `.meta` 保存 Source UUID、源文件哈希、Import Settings 哈希、Importer 版本、Artifact 版本和依赖哈希。
- 未发生变化时可以跳过 Reimport。
- 导入使用临时写入、验证、发布和 Registry 更新组成的事务。
- 模型移动/重命名同步 `.meta` 和依赖目录。
- 模型删除支持影响预览、Artifact 清理、共享 Artifact 保留和 Registry 修复。

### 7.4 SenTwin Artifact

**已实现**

- `.model`：模型节点和资源引用。
- `.mesh`：顶点、索引、Chunk、LOD、Meshlet 与 GPU Layout 元数据。
- `.material`：导入材质数据。
- `.texture`：纹理描述、Mip 表和 Payload。
- Artifact Header 包含类型、格式版本、文件范围和内容哈希。
- 旧 Mesh Artifact 会明确要求 Reimport，不静默按新格式读取。
- `.mesh` 支持 Chunk Payload Range 和按 Range 读取。

Artifact 是当前内部格式，不承诺跨引擎版本长期稳定；格式升级必须通过版本号和 Reimport 处理。

## 8. CPU/GPU 资源分层与缓存

### 8.1 CPU Asset Cache

**已实现**

- CPU ModelAsset / MeshAsset 缓存键包含 Asset UUID、Artifact Format Version 和 Content Hash。
- 多个实例可以共享反序列化后的 CPU Asset。
- 提供 Hit、Miss、Load Count、Resident Bytes 和 Eviction Count 统计。
- Reimport、删除和 Artifact 版本变化会使缓存失效。
- CPU Cache 不包含 Vulkan 类型。

**部分实现**

- Residency 和预算机制已有基础实现，但仍需更多长时间运行、场景切换和压力测试。

### 8.2 GPU Mesh Cache 与内存

**已实现**

- `GpuMeshCache` 允许同一 Mesh 的多个 Model Instance 共享 GPU Mesh。
- GPU 资源引用区分 Instance、Pending Upload、Renderer In-Flight 和 Warm Cache。
- 删除最后一个实例后，Warm Cache 不再参与可见性需求。
- `GpuPageAllocator` 和 `VulkanBufferPagePool` 使用大型 Page 分配 Vertex、Index、Meshlet 和 Indirect Range。
- `StagingBufferPool` 提供分级、持久映射和复用。
- `GpuUploadQueue` 支持批量 Copy、上传预算、Ticket 和 Timeline/Fence 完成跟踪。

**部分实现**

- 分页分配、预算、延迟释放和资源重载已经接通，但距离稳定的生产级显存管理仍需要碎片化、压力和设备兼容验证。

## 9. Chunk、LOD、Meshlet 与 Hi-Z

### 9.1 Chunk Residency

**已实现**

- Chunk 状态机：

```text
Unloaded
→ QueuedForRead
→ ReadingArtifact
→ ReadyForUpload
→ Uploading
→ Resident
→ QueuedForEviction
→ Unloaded
```

- 支持单 Chunk Artifact Range、异步读取、批量上传、预算和冷却时间。
- Chunk Candidate 只来自 Active Scene Model、Pending Upload 和显式 Preload，不来自全部 Warm Cache。
- 首次显示使用 InitialCoverage，避免在 Chunk 未完整准备时显示破碎模型。

**部分实现**

- 优先级、预算和流送策略可以运行，但需要固定大模型场景继续调参。
- 首次加载、场景切换和极端内存压力下的视觉稳定性仍需持续验证。

### 9.2 LOD

**已实现**

- 导入阶段使用 meshoptimizer 生成多级 LOD。
- 运行时基于屏幕空间误差、滞回和最短保持帧选择 LOD。
- 目标 LOD 未 Resident 时继续绘制当前 LOD，避免直接消失。

**部分实现**

- LOD 质量、误差阈值和工业模型适用性尚未形成通用配置。

### 9.3 Meshlet

**已实现**

- 每个 Chunk 的每个 LOD 离线生成 Meshlet。
- Artifact 保存 Meshlet、Vertex Remap、Primitive、Bounds 和 Cone。
- 支持 CPU Meshlet 可见性和 `vkCmdDrawIndexedIndirect`。
- Range、Bounds、Cone 或 Indirect 数据无效时回退普通 Indexed Draw。
- 不要求设备支持 Mesh Shader。

**部分实现**

- 当前是 Indexed/Indirect 兼容路径，不是 Vulkan Mesh Shader 管线。
- Meshlet 粒度、提交数量和 CPU 成本仍需以大模型性能基线调优。

### 9.4 Hi-Z

**已实现**

- Scene View 与 Game View 分别保存深度历史。
- Compute Shader 构建 Hi-Z Depth Pyramid。
- Meshlet Bounds 可以进入遮挡测试并生成间接绘制结果。
- 首帧、相机快速移动、窗口缩放、深度无效、场景切换和模型刚加载时禁用遮挡剔除。
- 使用可见/不可见确认历史降低瞬时误判。
- 无效结果回退普通 Indexed Draw。

**部分实现**

- 当前 Hi-Z 是可切换的优化技术路径，不保证对所有模型和驱动都获得正收益。
- 仍需固定相机路径下比较关闭/开启后的 FPS、1% Low、Draw Call 和误消失次数。

## 10. Texture 与 Material

### 10.1 Material

**已实现**

- 独立 `.mat` Material 资源、UUID、Project 创建、选择和 Inspector 编辑。
- Scene 通过 MaterialRef 引用资源。
- 多个对象共享同一 Material 时可以同步更新。
- 独立 `.mat` 当前保存 Base Color、Metallic、Roughness 和基础 Texture Slot。
- 导入模型使用的 CPU Material 另外支持 Double Sided、Alpha Mode，以及 Base Color、Normal、Metallic、Roughness、Metallic/Roughness、Occlusion 和 Emissive 纹理语义。

独立 `.mat` 与导入模型的 `.material` 当前仍是两条相关但尚未完全统一的数据路径，不能把导入材质的全部能力视为 `.mat` Inspector 已经具备。

### 10.2 TextureAsset 与颜色空间

**已实现**

- `TextureAsset` 保存用途、ColorSpace、PixelFormat、Sampler、Mip 描述和数据 Payload。
- Base Color 与 Emissive 使用 sRGB 语义。
- Normal、Metallic、Roughness 和 Occlusion 使用 Linear 语义。
- 未压缩 RGBA8 纹理可以离线生成完整 Mip 链。
- 缺失纹理按语义使用默认资源，不阻断模型显示。

### 10.3 多 UV

**部分实现**

- CPU/GPU Vertex 当前包含 Texcoord0 和 Texcoord1。
- 每个材质纹理 Binding 保存 Texcoord Set 与 UV Transform。
- Shader 数据路径支持每张纹理独立选择 UV0/UV1，并应用变换。
- 缺失 UV1 时回退 UV0并记录日志。

这不是任意数量 UV Set 的完整实现。超过 UV1 的数据、更多 DCC 扩展和复杂纹理坐标生成方式属于后续按实际资产需求深化的功能。

### 10.4 Texture Residency

**已实现**

- `TextureResidencyManager` 定义 Unloaded、LoadingArtifact、Decoding、ReadyForUpload、Uploading、Resident、Evicting 和 Failed。
- `VulkanTextureSystem` 统一管理默认纹理、GPU Texture Cache、异步上传、Descriptor、Missing Texture 回退和生命周期。
- `.texture` 读取与必要处理不阻塞模型完整轮廓显示。
- GPU 上传复用 `StagingBufferPool`、`GpuUploadQueue` 和 Timeline/Fence。
- 上传未完成时继续绑定默认纹理。

**部分实现**

- Mip Residency 和预算驱逐已有基础逻辑，但还需要更完整的真实大纹理压力验证。
- 当前主要运行格式仍是 RGBA8 等未压缩格式。

### 10.5 BC 纹理压缩

**规划，数字孪生前期不实施**

PixelFormat 已为 BC1、BC3、BC5、BC7 预留枚举，但当前没有完整的离线 BC 编码管线，不能描述为已支持。

需要时按以下约束实现：

- Base Color、Emissive 使用 sRGB 压缩格式。
- Normal 使用 BC5 Linear。
- Metallic、Roughness、Occlusion 使用 Linear 数据格式。
- 压缩只发生在资源导入阶段。
- `.texture` 保存完整压缩 Mip Payload。
- 运行时直接上传 Vulkan 压缩格式，不进行纹理压缩。
- 导入或发布前检测设备格式支持；不支持时生成或使用 RGBA8 Artifact。

## 11. Vulkan Renderer 模块边界

### 11.1 VulkanTextureSystem

负责：

- 默认纹理
- Texture Residency
- GPU Texture Cache
- 异步上传
- Texture Descriptor
- Missing Texture 回退
- 纹理生命周期

`AssetManager` 和 CPU `TextureAsset` 不依赖 Vulkan 类型。

### 11.2 VulkanVisibilitySystem

负责：

- Active Model Demand
- Chunk Priority 与 Chunk Residency
- LOD 选择
- Meshlet Visibility
- Hi-Z Controller
- 可见性历史和统计

输入 `SceneRenderData`、Scene/Game Camera 和 Viewport，输出 `VisibleDrawList`。Warm Cache 不进入每帧可见性计算。

### 11.3 VulkanModelDrawPass

负责：

- 消费 `VisibleDrawList`
- 材质和纹理绑定
- GPU Instancing
- Indexed Draw
- Meshlet Indirect Draw
- Instance/Indirect/Occlusion 绘制资源
- Draw Call 和回退统计

### 11.4 VulkanRenderer

- `VulkanRenderer` 是帧宿主：确定视图需求和尺寸，在原帧槽／交换链图像安全点维护资源、接线和录制，负责 submit/present。它仍保留 Asset Commit、运行时资源引用和诊断的帧内调用，不拥有纹理、模型或预览服务的算法。
- `VulkanViewTargets` 分别拥有 Scene、Game 的 HDR 颜色和主深度、Display 颜色及其显示源绑定。Display 只借同代主深度；Resize 在原完成信号下事务换代。Swapchain/缓存保留原 Owner，frame slot、swapchain image、view 和 attachment generation 不是同一个索引。
- `MainViewPassSequence` 是 Scene/Game/独立 SenTwinPlayer 的共用显式顺序，只在本次录制借用输入。Hi-Z、`VulkanModelDrawPass`、Selection、Runtime UI、光照/阴影与资产预览各自执行原算法和 Barrier；不存在第二套 Layout 状态。阴影图可共享，接收集按视图及交换链图像隔离，失效回退为无阴影照明。
- `VulkanViewDisplaySystem` 将当前视图 HDR 转成显示颜色；Grid、World UI、描边和 Screen Overlay 沿现有深度及混合规则叠加。Editor ImGui 与 Player fullscreen 消费相应视图的有效输出和代际，不能在跳过 Pass 时把旧图当新产出。

以 [最终 Pass 读写、同步与验收表](renderer-pass-resource-boundary.md) 为准。当前保留显式编排；已知的 WSI/退休安全边界单独跟踪，不因职责提取默认引入 RenderGraph、资源别名或多队列调度。

## 12. 测试与能力边界

**已实现**

- 当前 CMake 配置注册 89 项自动化测试，实际数量以 `ctest -N` 为准。除 GameObject、Scene、Asset、Artifact、GPU Residency、LOD、Meshlet、Hi-Z 和 Texture 等引擎能力外，也覆盖 Runtime/Project Context、ProjectSettings、EditorProjectLifecycle、项目加载与事务式创建、命令行解析、最近项目、双项目隔离、项目启动、Undo/Redo、Component 描述/快照/Add/Remove 以及 Hub 无窗口端到端流程。Hub 端到端测试使用独立临时 RecentProjectsStore 与假 Editor 进程启动器，不读取用户真实配置，也不要求 Vulkan 窗口；同时验证 Editor Installation、Editor User Data 与两个 User Project 的 Assets、Library、Logs、Temp、ProjectSettings 和会话边界。

**仍需补足**

- 自动化渲染图像对比。
- FBX、OBJ、glTF、GLB 的固定资产回归集。
- 超大模型长时间运行和显存压力测试。
- Release 性能基线持续对比。
- Linux / 麒麟和国产 GPU 的构建、驱动及 Vulkan 兼容验证。

## 13. 推荐后续顺序

当前代码中的相应基础模块多数已经接通，后续应先做真实资产回归和边界收敛，再扩展新能力：

```text
FBX 外部贴图自动复制（完善真实资产兼容）
→ 纹理异步 GPU 上传（完善取消、预算和压力场景）
→ VulkanTextureSystem（继续收敛纹理职责）
→ VulkanVisibilitySystem（继续收敛可见性职责）
→ VulkanModelDrawPass（继续收敛绘制职责）
→ 收敛 VulkanRenderer
→ 持续更新文档
→ 按实际需求深化多 UV
→ 按实际需求实现 BC 离线压缩
```

数字孪生前期优先保证模型层级、资源稳定性、交互、可见性和大模型性能。完整 PBR、任意多 UV 和 BC 压缩不应抢占上述主流程的稳定化工作。

## 14. Scene GameObject 层级编辑

Scene GameObject 层级位置统一由 `ParentId + SiblingIndex` 表示，空 Parent 表示
有序 Scene Root。`ReparentGameObjectCommand` 已覆盖 Root/Parent 间移动、跨
Parent、Root 排序、同 Parent 兄弟排序及 Keep World/Keep Local Undo/Redo。
Hierarchy 拖拽只在合法 Drop 时提交命令，不先修改 Scene。

Scene 文件 v5 为每个 GameObject 保存 ParentId、显式 SiblingIndex 和 Local
Transform；World Transform 仍是运行时派生数据。v4 及更早文件缺少显式顺序时，
加载器按文件中的稳定出现顺序推导，首次保存升级为 v5。该升级不改变 Asset、
Artifact 或资源 UUID 格式。

## 15. Component 属性编辑与 Undo/Redo

`ComponentPropertyRegistry` 是可序列化组件属性的统一访问层，属性身份使用稳定
`ComponentPropertyId`，值使用受控的 `ComponentPropertyValue`。Inspector 实时预览、
`ComponentPropertyCommand` Execute、Undo 和 Redo 均通过 Registry 写入并按
`ChangeImpact` 通知 Scene；命令历史不保存 Scene、Component、Asset 或 Vulkan 指针。

- CameraComponent：Field of View、Near Plane、Far Plane。
- DirectionalLightComponent：Color、Intensity；方向由 GameObject Transform 决定。
- ModelComponent、MeshRendererComponent：当前无普通可编辑持久属性。

Camera 尚无 Projection Mode 和 Orthographic Size。MeshRenderer 尚无组件级 Double
Sided、Cast Shadow、Receive Shadow；DrawPass 的 Double Sided 来自导入材质。
ModelRef、MeshRef、MaterialRef 使用专用类型安全命令修改；普通组件属性命令仍将
它们登记为只读，避免绕过资源运行时生命周期。

属性控件激活时保存 Before，拖动期间通过事务预览，结束时提交一条历史，Escape
恢复 Before。New/Open/Switch Scene、Project Close 和 Editor Close 会先取消活跃
属性事务。普通 Save 与保持同一 Scene Identity 的 Save As 保留历史；保存点通过
Scene 指纹判断，使 Undo 回到保存状态时标题栏 `*` 消失，Redo 离开后恢复。

## 16. Scene 资源引用命令

`SetMaterialReferenceCommand`、`SetMeshReferenceCommand` 和
`SetModelReferenceCommand` 只保存 Project/Scene Scope、GameObjectId、稳定 Slot、
Before/After UUID 与必要的 Request Generation，不持有 Asset、ModelInstance、
GpuMesh、Upload Ticket 或 Vulkan Handle。Inspector、Project 拖拽、资源选择器和清除
按钮均通过这些命令进入同一持久引用与运行时同步路径。

Scene v5 对 MeshRenderer/Model 组件只序列化 `mesh_ref.uuid`、
`material_ref.uuid` 和 `model_ref.uuid`，不序列化绝对路径或运行时对象。空 UUID 表示
清除引用；Missing UUID 原样保存。加载时通过当前 Registry 解析，因此资源移动或改名
不会改变 Scene 身份，Reimport 使用当前 Artifact Version/Content Hash。Missing Material
使用默认材质，Missing Mesh 不保留旧运行时 Mesh，Missing Model 不伪造 ModelInstance。

Scene 内的资源引用修改支持 Undo/Redo。Project Asset 文件的删除、移动、改名和
Reimport 是项目文件/Registry 操作，不进入 Scene Undo 历史；Scene Undo 只恢复 UUID
身份，不恢复磁盘文件、旧 Artifact 或已退休的 CPU/GPU 对象。

## 17. 连续编辑事务与命令合并

Inspector 数值/文本、Hierarchy Name 与 Scene Gizmo 共用唯一的
`EditorEditSession`。Begin 保存稳定 Scope、GameObjectId、Component/Property 身份和
完整 Before；Preview 只走统一命令写入路径且不进入历史；Commit 最多记录一条命令；
Cancel 通过稳定 ID 恢复 Before。会话不保存 Scene、GameObject、Component、ImGui
控件或渲染资源地址。

对象或 Component 消失时取消；Selection 改变时先结束合法编辑；Scene/Project 切换、
Editor Shutdown、模态弹窗和 Play Mode 边界统一关闭当前会话。Scope 失效不会向新
Scene 应用旧命令，同时会关闭 Preview 标记。Preview 不推进文档保存 Revision，Commit
只推进一次，Cancel 恢复保存点状态。

自动时间合并只适用于命令显式提供的稳定 `EditorCommandMergeIdentity`，并要求相同
Project、Scene Identity/Generation、GameObject、Component、Property、Merge Key、
编辑来源与 C++ 命令类型。结构命令默认禁止合并；Save 建立合并屏障，Scene/Project
切换清空历史。

## 18. Scene Revision State

标题栏 `*`、保存提示与关闭确认以 `SceneRevisionState` 为唯一修改状态权威。状态包含
CurrentStateId、SavedStateId、单调递增 NextStateId 和 MutationGeneration。新加载的
Scene 与新建 Untitled Scene 都从 clean 初始状态开始；Save 只把当前 StateId 记为
SavedStateId。

命令成功进入历史时由 `EditorCommandStack` 分配唯一 AfterStateId，并在命令中保存
Before/After StateId。Undo 恢复 Before，Redo 恢复原 After；从 Undo 状态产生新命令时
仍从单调 NextStateId 分配，因此清空 Redo 不会复用废弃分支。Preview 和 Cancel 不改变
Revision，EditSession Commit 只分配一次。非命令修改使用
`SceneRevisionState::record_external_mutation()`。

## 19. Editor Command Scope

编辑命令统一使用 `EditorCommandScope { ProjectUuid, SceneIdentity,
SceneGeneration }`。ProjectUuid 来自 `ProjectContext`；SceneIdentity 是编辑器会话内的
内存 Scene 文档身份，不使用显示名称或文件路径；SceneGeneration 在 Scene 实例替换
或同一文件重新加载时递增。Untitled Scene 同样分配独立身份。文件移动或改名只更新
文档路径，不改变当前内存 Scene Scope。

`EditorCommandStack` 在 Execute、Undo、Redo 和事务 Commit 前集中验证当前 Scope。
Scope 失配返回 ProjectMismatch 或 SceneMismatch，清理/隔离旧历史，不向当前 Scene
执行命令。历史命令仍只持有稳定身份和值快照，不保存 Scene 裸指针。

## 20. Component Add/Remove 与持久化生命周期

`ComponentDescriptorRegistry` 使用稳定 `ComponentType/StableTypeId` 描述组件名称、分类、
可添加性、可删除性、重复、依赖与互斥规则。当前登记 Transform、Camera、
DirectionalLight、MeshRenderer 和 Model；Transform 是必需组件，不能重复添加或删除。

Inspector 底部 Add Component、搜索与分类菜单，以及组件标题 Remove 菜单只提交
`AddComponentCommand` / `RemoveComponentCommand`。首次添加或删除形成类型安全
`ComponentSnapshot`；Undo/Redo 通过 Scene 原子 API 恢复，不保存 GameObject、Component、
Scene、Asset、ModelInstance 或 Vulkan 裸指针。弹窗、编辑事务和快捷键归属在 Scene/
Project 切换及 Shutdown 时统一取消。

Camera/DirectionalLight 添加、删除和恢复会重新选择有效运行时对象，并推进独立 Camera/
Lighting Generation；无方向光时 Renderer 使用安全零光照回退。MeshRenderer 会更新
SceneRenderData、Bounds、Picking、Visibility、材质绑定和运行时引用计数；Missing Mesh
保持 UUID 且不绘制，Missing Material 保持 UUID并使用默认材质。Model Remove 复用
RuntimeDetach，失效旧 Load/Upload/Chunk 请求；Undo 仅按 Model UUID 创建新异步请求，
不恢复旧 ModelInstance 或 GPU 对象。

Scene v5 为每个 GameObject 保存真实 `components[]`、持久属性和资源 UUID。同一对象的
多组件集合可保存并重开；Runtime Instance、GpuMesh、Upload Ticket、Vulkan Handle、
Residency 和缓存状态不进入 Scene 文件。Save 保留历史；Save As 成功后按当前安全策略
更换 Scope 并清空旧历史；New/Open、Project 切换和 Shutdown 清理交互与历史后再释放系统。

## 21. Scene Modified 与历史生命周期

`SceneRevisionState::is_modified()` 是标题栏 `*` 和未保存确认的唯一权威来源。用户可
撤销编辑全部通过 `EditorCommandStack`；旧格式迁移与持久化自动修复使用统一
`record_external_mutation()`。Model Loading、Missing 解析、Bounds、Visibility、
RenderProxy、Chunk/GPU Residency 和 Runtime Reference Count 不推进 Revision。

Save 建立保存点但保留历史；Save As 成功后建立新的 Scene Identity/Generation 并
清空历史。New/Open/Scene 切换清空当前历史，Project 间 Undo/Redo 完全隔离。

## 22. Scene Undo/Redo 支持矩阵与安全边界

Scene 编辑历史当前覆盖以下用户操作：

- Transform Inspector 数值编辑，以及 Gizmo Move、Rotate、Scale（Local/World、Snap）。
- GameObject Name、Active。
- CameraComponent 的 Field of View、Near Plane、Far Plane。
- DirectionalLightComponent 的 Color、Intensity。
- MaterialRef、MeshRef、ModelRef 的绑定、替换与清除。
- GameObject Create、Delete、Duplicate、Reparent。
- 完整子树删除/复制恢复、Root 顺序、Parent/Children 关系和兄弟排序。

ModelComponent 和 MeshRendererComponent 当前除专用资源引用外，没有可由普通
`ComponentPropertyCommand` 修改的持久属性。Camera 尚无 Projection Mode 和
Orthographic Size；Renderer 尚无组件级 Cast Shadow、Receive Shadow、Double Sided。
这些不存在的字段不得为了扩充 Undo/Redo 覆盖而虚构。

Project 磁盘 Asset 的创建、删除、移动、改名、`.meta` 变更和 Reimport 不属于 Scene
Undo/Redo。磁盘操作不会创建 Scene Command；Scene Undo 也不会恢复磁盘文件、旧
Artifact 或旧 CPU/GPU 对象。

资源命令只保存 UUID。资源移动或改名后按当前 Registry 解析；Reimport 后使用当前
Artifact Generation、Version 和 Content Hash。资源不存在时仍恢复 UUID：Missing
Material 使用默认材质，Missing Mesh 不沿用旧 GpuMesh/Bounds/Picking，Missing Model
不创建伪 ModelInstance。异步结果提交前校验 Project、Scene、GameObject、Component/
Property、Asset UUID、Request Generation 和 Artifact Generation；旧结果返回
`AsyncResultExpired`，不得覆盖 Undo/Redo 后的新引用。GPU 使用中的资源继续进入现有
Unreferenced/Retired/Warm Cache 和 Timeline/Fence 回收流程，不同步销毁。

Parent 丢失采用按命令区分的统一策略：Delete Undo 与 Duplicate Redo 恢复快照时，若
原 Parent 已不存在，则完整子树降级恢复到 Scene Root，并在成功结果中记录诊断；
Reparent 的目标或历史 Parent 丢失时严格返回 `TargetMissing`，不改变当前层级或
Transform。Create 的目标 Parent 丢失同样拒绝执行。所有快照恢复先验证完整结构和整棵
子树的稳定 GameObjectId 冲突，失败时不得留下半棵子树。

`EditorCommandStack` 默认最多保存 256 条命令，并使用可配置的快照内存预算（默认
64 MiB）。容量或字节超限时从最旧历史开始释放；清空 Redo 会立即析构其全部快照。
单条命令超过总预算时允许完成编辑和 Revision 更新，但不进入历史，并明确提示该操作
不可撤销。Failed、Cancelled、NoChange 不占用历史。Trace 在历史状态变化或每 120 帧
记录 Undo/Redo/Merged/Dropped Count 与 Snapshot Bytes。

当前已知限制：历史不跨 Scene/Project 保存；Save As 更换 Scope 后清空历史；Prefab
仅支持 MVP 实例、属性覆盖、Revert 和 Unpack，不支持嵌套、Variant、Apply、组件增删
及节点结构覆盖；任意多选属性编辑和未登记的自定义 Component 仍不支持；独立 `.mesh` 绑定 UI 仍以
当前产品实际入口为准；自动化测试不替代真实 GPU、超大模型和长时间 Editor 压力回归。

下一阶段在现有通用 Component 工作流上增加多选批量编辑、Descriptor 创建参数 UI 和
未来组件扩展，并继续执行真实 GPU、超大模型、长时间 Undo/Redo 与 Shutdown 压力回归。
新增路径仍须使用 Scene 原子 API 与命令系统，禁止命令持有组件裸指针或复制 GPU
Runtime 数据。

## 24. Prefab MVP、实例同步与覆盖

本节记录普通用户 `.prefab` 的既有实现。生成模型 Prefab 将复用纯数据模板、实例化命令和场景关联，模板来源由导入流程维护。可写用户 Prefab、模型 Variant 和覆盖边界见 [Prefab 数据模型](prefab-data-model.md)及[模型 Prefab 实施路线](model-prefab-implementation.md)。

Prefab Asset 使用稳定 `AssetUuid`，Prefab 文档内部节点使用稳定
`PrefabNodeId`；Scene 实例继续使用 `GameObjectId`，二者通过实例节点映射关联，
不按名称或兄弟顺序猜测身份。`.prefab` 保存 Name、Active、Local Transform、
可序列化组件及 Model/Mesh/Material UUID，不保存 Asset、Component、ModelInstance、
GPU 对象、Vulkan Handle、Job 或 Upload Ticket。

Project 拖入通过单条实例化命令恢复完整子树，Redo 复用首次生成的 GameObjectId。
多个实例共享 Prefab Asset，但不共享 Scene 对象或运行时实例；删除一个实例不修改
其他实例或磁盘 Prefab。Scene 保存实例关联、节点映射、Prefab 源基线和当前实例值，
所以 Missing Prefab 时仍保留可恢复 Scene 数据，不伪造磁盘资产。

Authoring 对象可通过 Hierarchy 对象行的“保存为 Prefab”，或把 Hierarchy
`SENTWIN_GAME_OBJECT` 拖到 Project 的有效 Assets 目录/当前网格空白区域创建 `.prefab`。
两个入口共享 `PrefabCreationService`：完整捕获子树、写临时文件、重新加载验证、原子发布，
随后通过 `ProjectAssetEventQueue` 增量提交 AssetRegistry 和 ProjectDirectoryCache；不执行
全量资产扫描。发布和 Registry 提交成功后，源对象使用构建阶段产生的
`GameObjectId -> PrefabNodeId` 映射原地关联为第一个实例，不删除或重新创建 Scene 对象，
初始 Override 集合为空。磁盘 Prefab 创建不是 Scene Undo；源对象关联是独立的 Scene
Mutation，并推进 Scene Revision。文件发布后若 Registry 或关联失败，文件保留用于 Refresh
修复，源对象保持普通对象，禁止留下半关联身份。

Project 中的 `.prefab` 拖回 Scene/Hierarchy 仍走 `InstantiatePrefabCommand`：每个实例生成
独立 GameObjectId，单次创建形成一条 Scene Undo/Redo，Redo 复用首次 ID。Prefab 创建会
规范化 Windows 文件名并生成唯一文件名；同一个对象进行两次独立拖放会有意创建两个
Prefab Asset（例如 `Cube.prefab`、`Cube (1).prefab`），而一次 Drop Delivery 只提交一次。

Prefab 更新使用源基线、当前实例值和新 Prefab 的三方同步。Name、Active、Camera、
DirectionalLight、Behavior 标量属性及 ModelRef、MeshRef、MaterialRef 按
`PrefabNodeId + ComponentPropertyId` 独立判断；实例已覆盖的字段优先，未覆盖字段继续
跟随 Prefab。实例根 Local Transform 始终独立。结构或组件集合变化不能安全合并时
报告冲突并保留实例，不静默删除对象。

Inspector 显示覆盖字段，并提供可撤销的 Revert All 和实例根 Unpack。Unpack 仅解除
Prefab 关联，保留当前 GameObject 子树。覆盖编辑继续走现有 Transform、Name、Active、
ComponentProperty 和资源引用命令；资源 UUID 切换沿用 Request/Artifact Generation、
RuntimeDetach、Warm/Retired 与 Fence/Timeline 生命周期。Project 文件创建、删除、移动、
改名和 Reimport 不伪装成 Scene Undo。

当前逐项 Apply 支持将 Camera Field of View 覆盖写入可写的用户 `.prefab`，详见 [单字段 Apply](prefab-data-model.md#single-field-apply)。嵌套 Prefab、Variant、组件增删覆盖和节点结构覆盖列入后续阶段。
Play Mode 的 Runtime 修改由 Authoring Snapshot 在 Stop 时恢复，不写回 Prefab 或 Edit Scene。
原生系统文件选择窗口、真实鼠标拖放和完整 Editor Shutdown 仍必须做人工验收；自动测试只
验证服务、命令、数据和生命周期契约，不能替代这些操作。

## 23. Editor Play Mode Snapshot 与异步生命周期

Play Mode 使用单一 Scene 所有权和 Authoring Snapshot，不维护第二套 Renderer Active
Scene。身份拆分为稳定 `SceneIdentity`、仅 New/Open/Scene 切换变化的
`AuthoringScopeGeneration`、每次 Play 唯一的 `PlaySessionGeneration`、隔离运行时结果的
`RuntimeEpoch`，以及标记已恢复缓存的 `RenderGeneration`。Play/Stop 不改变 Authoring
Scope，因此进入 Play 前的 Undo/Redo 历史在 Stop 后仍然有效。

Enter 通过 Preflight、结束连续编辑、捕获 `SceneAuthoringSnapshot` 与独立的 Editor Session
Snapshot、冻结命令历史后启动 Runtime。Pause 停止 Tick；Step 只执行一次固定 Tick。Stop
当帧进入 `ExitingPlay`、停止 Tick和新 Runtime Request、推进 RuntimeEpoch 并取消 Runtime
Scene Load；下一安全帧先构建 Candidate SceneState，再通过 prepare/commit/finalize 原子
恢复。成功后恢复 Revision、Command Scope、历史和有效 Selection，随后回到 Edit。失败不
执行 `Scene::clear()`，保留当前 Scene 并进入 `RestoreFailed`。

Model AssetLoadJob 与 GPU Model Upload 的值身份包含 Project、Scene、RuntimeEpoch、
PlaySession、GameObject、Component/Property、Asset UUID、Request 和 Artifact Generation。
Stop 后 Runtime 结果返回 `AsyncResultExpired`。Texture Upload 由 Scene lifetime 变化取消旧
绑定，Chunk Demand 只从恢复后的 Scene/Pending Upload 重建，Runtime Reference 由当前实例
所有者重新收敛。已提交 GPU Upload 继续走 Timeline/Fence；GpuMesh、Texture、Chunk Page
继续进入现有 Unreferenced/Retired/Warm Cache，不同步销毁。

Scene/Project 替换与 Shutdown 会使 Runtime 身份失效、取消 Scene Load、释放 Play Snapshot
和恢复通知，并在释放 Scene/Asset/Renderer 前清空历史。Renderer 只接收包含身份与
Generation 的 `SceneRestoreNotification`，据此失效 Hi-Z 和 Visibility 历史；Deferred 回调
不保存 Scene 或 GPU 裸指针。
### 23.1 Runtime Behavior 生命周期与 Mutation

`RuntimeBehaviorWorld` 由单次 Play Session 所有，以稳定 GameObjectId、Behavior TypeId、
组件槽位和 Runtime Instance Generation 管理实例，不长期保存 GameObject、Component 或
Scene 裸指针。生命周期顺序为 Awake、OnEnable、Start、FixedUpdate、Update、LateUpdate、
OnDisable、OnDestroy；状态保护确保 Awake/Start/Disable/Destroy 不重复调用。单个回调失败
只禁用对应运行时实例，错误折叠后汇总到 Console，完整信息和计数进入 Trace。

内置 `RotatorBehavior` 按 DeltaTime 更新旋转；`MoverBehavior` 和 `SpawnerBehavior` 是用于
验证输入边界与 Runtime Mutation 的内置 C++ 行为。Mover 通过运行时输入快照移动，Spawner
通过 Mutation Queue 创建 RuntimeOnly 对象。创建、删除、Active、Transform 和 Behavior
Enabled 修改在安全边界按稳定序列提交；运行时对象和修改不进入 Authoring Undo/Redo、
SceneRevisionState 或磁盘 Scene，Stop 后由 Authoring Snapshot 全部恢复。

Runtime Tick 只有编辑器主循环的一个入口，双 View 不重复执行。Pause 仅停止 Behavior Tick，
不会冻结 UI、渲染、异步任务、GPU Timeline 或资源退休；Step 在 Paused 状态完整执行一个
固定 Runtime Tick。单纯 Behavior/Transform Mutation 不改变 Model、Chunk、LOD、Meshlet、
Hi-Z 或 GPU Cache 策略，GPU 使用中的资源继续走既有 Timeline/Fence 生命周期。

## Language-neutral Script runtime boundary

SenTwin executes registered built-in C++ Runtime Behaviors and project C#
behaviors through the same `RuntimeBehaviorWorld`. The `IScriptRuntime`,
`IScriptModule`, and `IScriptBehaviorFactory` contracts remain the
language-neutral adapter boundary, while `CSharpScriptRuntime` is the first
production backend. Runtime instances cross that boundary only as
`ScriptInstanceHandle` values qualified by a module generation; VM objects and
language-specific ownership never enter the Scene or RuntimeBehaviorWorld.
Script assets are identified by UUID, not path. The Fake Runtime remains a
contract-regression seam; the integrated C# path deliberately promises only
conservative Stop-boundary reload, not in-Play seamless hot reload.
`ScriptComponent` persists only Script Asset UUID, stable Script Type ID,
Enabled and typed serialized properties. Component/Authoring snapshots,
subtree cloning and `.scene` save/load include those values; runtime handles,
diagnostics and module state are excluded. Load results map to Ready, Missing,
Failed or Expired by request generation, and Inspector can report that state.

### C# 用户脚本第一版技术决策

C# 是 SenTwin 第一版用户脚本语言，目标框架固定为 `.NET 10 LTS`。Editor 与开发期
Player 使用 CoreCLR JIT；原生 C++ 侧只通过 .NET 官方 Hosting API（`nethost` 定位
`hostfxr`，再由 `hostfxr` 初始化并托管 Runtime）进入托管世界。平台边界不得依赖
仅限 Windows 的 C++/CLI。第一版不使用 Native AOT，也不把 Native AOT 作为编辑器脚本
编译、加载或换代路径的兼容目标。

项目脚本的编译和装载单元是整个项目，而不是单个源文件：一个项目的所有 `.cs` 最终生成
一个 `ProjectScripts.dll`。Script Asset UUID 继续标识项目内脚本资产，稳定 Script TypeId
标识该程序集内可实例化的脚本类型；二者不等价于 DLL 路径或托管对象地址。第一版由 SenTwin
生成并控制脚本项目与引用集合，只允许 .NET 基础类库和 SenTwin 明确提供的托管 API/SDK，
不解析、恢复或加载用户任意 NuGet 包。

`IScriptRuntime`、`IScriptModule` 和 `IScriptBehaviorFactory` 保持 C++ 与具体托管后端之间的
语言无关边界。当前 CoreCLR 后端通过这些接口接入，但不得让托管对象、`GCHandle`、
`AssemblyLoadContext`、CoreCLR/hostfxr handle 或其他 Runtime Handle 穿过 Authoring/Scene
持久化边界。`ScriptBehaviorAdapter` 是 C# 实例接入既有 `IRuntimeBehavior` 生命周期的唯一
适配方向；Awake、Enable、Start、FixedUpdate、Update、LateUpdate、Disable、Destroy 仍由
单一 `RuntimeBehaviorWorld` 排序和调度，不建立第二套 Managed Tick、定时器或生命周期系统。

第一版程序集更新采用 Stop 边界换代，不做运行中无缝热重载。开发期可以在编辑或 Play
期间发现变更并编译候选 `ProjectScripts.dll`，但新程序集只有在 Play 完全停止、
`RuntimeBehaviorWorld` 已执行 Disable/Destroy、全部脚本实例句柄已释放后才能应用；下一次
Play 使用新的程序集代际。运行中的 Scene、托管实例和旧代际不得被就地迁移。编译失败保留
最后一次可用程序集和诊断，不改变当前 Play Session。

Scene 的 Script 数据严格限定为 Script Asset UUID、Script TypeId、Enabled 和类型化序列化
属性。`ScriptComponent` 的 Runtime State/Diagnostic 仅是瞬态编辑器反馈；Managed Object、
`GCHandle`、`AssemblyLoadContext`、模块代际和 Runtime Handle 都不得写入 `.scene`、Prefab、
Component Snapshot 或 Undo/Redo。现有 generation-qualified `ScriptInstanceHandle` 只用于
运行期适配与过期结果隔离。

路径和所有权沿用现有上下文边界：`EditorRuntimeContext` 只定位随 Editor Installation
部署的 .NET Host、Runtime 和 SenTwin 托管 SDK 等只读依赖；脚本源码、项目编译中间产物、
`ProjectScripts.dll`、诊断与缓存只能位于当前 `ProjectContext` 的 Assets/Library/Temp/Logs
边界内，不依赖 Current Working Directory，也不得写回 Editor Installation。
`EditorProjectLifecycle` 负责在 Project Closing 时停止接受脚本编译/装载请求，使结果代际
失效，并在销毁 `ProjectContext` 前等待脚本任务与托管运行时引用收敛。目录布局、编译服务、
CoreCLR Host、AssemblyLoadContext 卸载策略和关闭路径均已按这些所有权边界实现并纳入回归测试。

C# API 第一版只暴露 SenTwin 明确设计的、句柄化且可校验代际的高层 Scene/Entity/Component、
输入、日志和 Runtime Mutation 能力。用户 C# 不得直接访问 Vulkan、Renderer、GpuMesh、
Chunk Cache、原生对象裸指针或可绕过 RuntimeBehaviorWorld/Mutation Queue 的线程与资源
所有权入口。渲染和流式资源仍完全遵循现有 C++ Renderer、Timeline/Fence 和 Cache 生命周期。

### NativeManagedBridge ABI v1

原生与托管边界固定为版本化 C ABI。所有跨边界结构以 `Size` 和 `AbiVersion` 开头，只使用
固定宽度整数、UTF-8 byte view、POD 数据和显式 C 调用约定函数指针；`std::string`、
`std::vector`、C++ 类、异常和 STL 容器不得跨越 ABI。错误使用固定容量 UTF-8 缓冲区返回，
不把托管内存或临时字符串地址交给 C++ 保存。

原生对象身份只通过 `SenTwinNativeHandle { Value, Generation }` 传递。C# 不保存 GameObject、
Scene、Component、Asset 或其他原生对象地址。v1 原生回调表固定预留 Log、对象 Handle/Generation
验证和 Runtime Mutation 提交入口；Runtime Mutation 已连接现有 `RuntimeBehaviorWorld` Mutation
Queue。托管导出使用 `UnmanagedCallersOnly` 静态入口，所有
Managed 异常必须在该边界内转换为 `SenTwinManagedBridgeError`，不得展开至 C++。

加载时双方同时验证结构大小和 ABI 版本。任一版本、大小、必需入口或回调不兼容都会终止
Bridge 加载，不能降级后继续调用。`DotNetHost` 负责单次 CoreCLR 初始化；项目级 collectible
`AssemblyLoadContext` 由 `CSharpScriptRuntime` 管理，加载 `ProjectScripts.dll`、发现类型、创建
稳定 Handle+Generation 实例，并通过唯一的 `RuntimeBehaviorWorld` 执行用户生命周期。

### C# Script MVP 验收边界（2026-09-29）

已实现：C# 项目级确定性编译、Script Asset UUID 与 ScriptComponent 绑定、类型发现、生命周期、
Inspector 序列化属性及 Undo/Redo、Stop 边界保守重载、统一 ScriptDiagnostic 与项目隔离。
Play 中编译成功只进入 PendingReload，当前 Play Session 不替换程序集；Stop 完成 Disable/Destroy、
实例释放和 collectible LoadContext 回收后才应用新代际。单实例异常、Missing/CompileFailed/
TypeMissing 和过期 Generation 不停止其他 Runtime Behavior。

自动化覆盖 DotNetHost、ABI、编译成功/失败、Asset UUID、Manifest、类型/属性、生命周期、
Pause/Step/Stop、Runtime Mutation、Missing Script、托管异常、Generation 过期、LoadContext 卸载、
Scene/Project 隔离、Shutdown 与正式安装布局。Debug 全量 CTest 为 `128/128` 通过。

尚未实现：运行中无缝热重载、C# 调试器、任意 NuGet、Native AOT Player、Python 后端和脚本沙箱。
由于本次自动化环境未暴露原生窗口输入，Cube 自动旋转、输入移动、Inspector 实际点击、Undo/Redo、
保存重启、错误定位、Play 中改脚本和项目切换仍需人工 UI 验证；不得由自动测试结论替代。

## Directional shadow CPU data foundation

`DirectionalLightComponent` now persists CastShadows, Strength, Bias,
NormalBias, Distance and validated 1024/2048/4096 Resolution settings. They use
the existing ComponentPropertyCommand path and advance Lighting plus the
separate Shadow Settings generation without requesting an unconditional
Graphics Pipeline rebuild. Older Scenes receive safe defaults.

`DirectionalShadowViewBuilder` is Vulkan-independent. It bounds the active
camera slice by ShadowDistance and optional caster bounds, selects a stable
light up axis, builds Vulkan ZO/Y-flipped orthographic matrices, and snaps the
light-space center to shadow texels. Invalid light/camera/viewport/bounds input
returns `Valid=false`, allowing the main render to continue with shadows
disabled for that frame. This stage creates no shadow image, render pass,
descriptor, pipeline, framebuffer, or Vulkan handle.

## Asset Preview architecture and acceptance status

Asset preview identity is `(ProjectUuid, AssetUuid, ArtifactGeneration,
PreviewType, size, settings/dependency generations)`. UI queries are nonblocking;
worker results pass through `ReadyForGpu`, and only renderer publication can make
a handle Ready. Scheduling priority is Inspector, currently visible Project rows,
recently visible entries, then warm cache. The cache independently limits entry
count, CPU bytes and GPU bytes; frame gates limit upload bytes and offscreen
render count. Eviction returns opaque handles to the renderer for timeline/fence
retirement rather than destroying Vulkan objects on the UI or worker thread.

The providers and cache do not submit Scene demand and do not participate in
SceneRenderData, Chunk/LOD/Meshlet, Hi-Z, Picking or production draw statistics.
Project close rejects new work, cancels queued work, expires completions and
exposes an idle barrier before ProjectContext destruction.

Texture CPU preparation, Texture/CPU Material GPU upload, Model indexed offscreen
draw recording, service/pump/publication and Project/Inspector image display are
now connected. Inspector Model orbit/zoom/reset uses direct GPU output and redraws
only on camera/resource/size changes. This is still not a production Asset Browser:
Model texture/alpha parity, precise reverse dependency indexing and legacy Model
preview compatibility are not complete.

### Lifecycle verification boundary — 2026-09-17

`create_project_preview_registry` copies UUID/path resolution data into owned
Providers; its worker closures do not retain ProjectContext/AssetManager addresses.
`AssetPreviewApplicationSession::close` stops requests, invalidates generations,
joins active workers and then drops Providers before project CPU systems release.
The join is safe but not a bounded-latency cancellation of an ongoing filesystem read.

Texture/Material pending upload closures own their Image and shared upload ticket.
Deletion, Reimport or a changed service session prevents binding/publication but
does not discard ownership before the upload completes. Published descriptors
and images retire after their last UI frame serial. Model tickets similarly wait
for the submission Frame Fence and last UI use before descriptors/targets retire.
Failed/Cancelled/Stale CPU results are rejected at the upload entrance.

Shutdown uses the renderer's existing upload drain followed by its existing
`vkDeviceWaitIdle` teardown barrier, then destroys Preview descriptors/resources
before ImGui and Vulkan Device destruction. Ordinary invalidation/eviction does
not introduce a device-idle wait or one Fence per preview. This is not a claim of
fully asynchronous editor shutdown.

Real Vulkan validation fixtures exercise submitted Texture deletion/project-close
and Model deletion/reopen/retirement; deterministic tests cover Material Reimport,
LRU eviction, handle replacement and worker join. These are NOT UI disk deletion,
live Reimport or ProjectA→ProjectB manual acceptance. Current GPU geometry is
preview-owned; it does not reuse the Scene GpuMeshCache for all geometry. Independent
Preview references do not count as Instance/Active Model Demand. See the dated
acceptance table in editor-progress.md for actual manual coverage and open gaps.

## Project tree/grid final acceptance — 2026-09-18

### Implemented and inspected

- ProjectPanelState owns directory navigation, stable asset identities, range anchor,
  search and thumbnail size. Project selection does not overwrite GameObject selection;
  Inspector explicitly chooses its display source.
- Toolbar navigation/search, directory-only left tree, adjustable split and right
  virtual grid are connected. Versioned ProjectDirectoryDisplayList is reused until
  current-directory generation/search changes; the grid introduces no recursive scan.
  Existing background full Refresh remains available.
- AssetGridLayout clips rows; AssetCell and preview queries run only for visible cells.
  One cell hit region covers image/name; aspect fit, fixed name area, UTF-8 labels,
  ellipsis, tooltip and themed hover/selection feedback are shared.
- Interaction controller routes single/Ctrl/Shift selection, blank clearing, directory
  double-click, existing resource opening, context menu and existing rename/drag paths.
  Hidden-by-search selection is retained; actual deletion clears invalid identities.
  Unsupported batch actions are disabled. Existing Material/Model/Scene payloads are
  reused; independent Mesh drag/rename capabilities are not invented.
- Project and Inspector share the application-owned AssetPreviewService/providers,
  with separate size/settings keys and Inspector priority. Texture uses real pixel
  upload, Material uses an approximate CPU PBR sphere followed by the same upload,
  Model uses independent GPU indexed offscreen drawing and minimum complete LOD.
  Inspector big previews and existing model orbit/zoom/reset are connected.
- CPU/GPU session and request checks reject obsolete results. Moves retain UUID
  identity; deletion/Reimport invalidate results. Handles/descriptors/targets retire
  after their last GPU use; normal-frame retirement is bounded. Closing stops requests
  before releasing project state. Preview is not Scene visibility or Active Model Demand.

### This acceptance run

Debug SenTwinEditor build succeeded. All 16 relevant CTest cases passed. Actual GPU
Texture upload/sampling and Model offscreen indexed drawing ran (not skipped):
validation errors = 0 for both. Model fixture recorded 2 draws / 2 triangles and
506 red + 506 green output pixels. The Vulkan loader separately reported two missing
Steam layer JSON files; this is not a warning-free machine configuration.

Large-directory fixture: 10,000 real temporary files; 120 cached scrolling queries;
960 px width / 600 px viewport / 64 px thumbnails; maximum 66 visible cells;
1 list rebuild and 120 list cache hits. Initial display-list build = 515.487 ms;
cached list query + layout = 0.018225 ms/frame (Debug, single run, concurrent tests).
These are CPU fixture measurements, not real editor UI/frame or preview-cache timing.
The test cleans up its own temporary directory.
Actual editor GridBuildMs and PreviewCacheHit during large textured-directory scrolling
remain unverified; runtime Trace already records these counters. No task-storm claim
is made for an unobserved user session.

### Remaining limits and manual acceptance

Automated contract/GPU fixtures do not validate real Project/Inspector presentation,
industrial-model completeness, mouse/keyboard routing, Hub project switching or full
Editor shutdown. These remain manual checks, not silently accepted functionality.
The model preview owns preview geometry buffers rather than fully sharing all Scene
GpuMeshCache geometry. Material texture dependency invalidation conservatively folds
registered texture generations; a precise reverse-dependency index remains future work.
The legacy material picker still has its own scan/I/O behavior; it is not the grid
display-list or preview query path. Final shutdown uses the existing device-safe drain,
not a claim of fully asynchronous shutdown. This is not a complete production Asset Browser.

Manual checklist:

1. Check narrow/wide toolbar, breadcrumbs, Back/Forward/Up, split resize and directory tree.
2. Keep a Cube selected; navigate/select Project assets and return to GameObject Inspector.
3. Check single/Ctrl/Shift/blank selection, search-hidden selection, double-click once,
   right-click on selected/unselected assets, supported rename and existing drag targets.
4. Scroll a large real directory; record TotalAssetCount, VisibleCellCount, GridBuildMs,
   DirectoryListRebuildCount/CacheHit and preview cache/task counters from Trace.
5. Check real Texture, Material sphere and small/industrial Model thumbnails, loading,
   missing and failure states; verify Inspector uses a larger preview.
6. Rapidly switch assets; orbit/zoom/reset Model preview; hide/collapse Inspector.
   Confirm no wrong-asset image and no Scene Modified/Undo change.
7. Delete during Texture upload / Model render; Reimport Material/texture dependencies;
   rename/move through supported operations and check UUID continuity.
8. Switch Project A/B, close/reopen, evict/replace previews, then shut down after GPU work.
   Inspect Validation/Trace for stale publication, premature destruction and errors.

Model Mesh/Material subasset expansion is explicitly a later stage. No unsupported
subasset hierarchy/data is fabricated. Dependency graph, animation, audio, Shader
and Scene preview types are also outside this acceptance.
## Project page comparison and regression — 2026-09-19

This pass used the local Infernux `ProjectPanel.cpp` implementation and its
1245×653 repository demo screenshot as the reference. The live SenTwin Editor
was observed at 856×512 and 1707×1021; a live Infernux editor with identical
DPI, window and directory content was not available. Therefore pixel-for-pixel
parity is **not verified**.

The SenTwin Project page now follows the reference structure: a single `Path:`
label, directory-only tree (200 logical px when space permits), right-side
64 logical px grid, and `[..]` inside the grid. Back/Forward/Up, search and
nonfunctional View controls were removed. Project-only styling sets the gray
surface, 12×8 grid padding, 14 px tree indent, 64 px aspect-fitted image,
single-line centered filename without extension, Project-only gray surface,
neutral hover overlay and
2 px red selection outline. Layout scales for DPI and keeps a usable one-column
grid in a narrow panel. Refresh/Import remain in the existing context menu.
This does not change the global theme.

One AssetCell input region covers image and label. The interaction controller
uses stable UUID/path identity; release (not press) selects, a drag release
does not select/open, a second release on the same item within 0.4 s opens
once, Ctrl toggles and takes precedence over Shift, and Shift uses the current
primary asset in the current list order. Selected-item right-click preserves
the selection. Model/Scene rename now edits the inline name area through the
existing deferred file-operation path; unsupported batch operations and model
Mesh/Material subasset expansion remain absent. Project selection does not
change GameObject selection. No new preview/asset architecture was introduced.

Live SenTwin observations: Texture images, Material CPU-approximation sphere,
Model GPU thumbnail and the corresponding larger Inspector Material/Model
previews were visible and Ready. The Project tree opened the Model and Material
directories. This is visual evidence for the observed assets, not a proof for
every texture, industrial model, drag/drop destination or directory size.

Build: SenTwinEditor Debug succeeded. Relevant CTest: 17/17 passed, including
Project state/layout/cache, preview service/providers and real Texture/Model GPU
fixtures. GPU Validation fixtures recorded zero validation errors; the Vulkan
loader also reported two missing optional Steam JSON manifests. The live
SenTwin startup log enabled VK_LAYER_KHRONOS_validation. Full live Editor
shutdown could not be completed because window automation detected user input;
do not infer a clean shutdown from the fixture tests.

The 10,000-file CPU fixture remained one display-list build and 120 cache hits
over 120 scrolling queries, with at most 66 visible cells. Live small-directory
Trace showed 2 total/2 visible cells, 1 preview cache hit, and roughly
0.35–0.74 ms GridBuildMs samples; list rebuild count held at 4 while cache
hits increased from 6716 to 7556. These observations do not establish live
10,000-item GPU/preview behavior. Grid rendering still uses the existing
ProjectDirectoryCache and only queries previews from clipped visible cells.

Still unverified in live UI: comparable Infernux screenshot at the same DPI,
Ctrl/Shift selection, inline rename, resource drag/drop, delete, Reimport,
project switch, large-directory scrolling, handle replacement/eviction and
full Editor shutdown. Deletion/Reimport were not run on the user's project.
The GPU fixtures exercise deletion during submitted upload and Model indexed
rendering/retirement, but cannot replace those UI/lifecycle checks.

The Infernux runtime PNG icons and PingFang font have no adequate per-asset
provenance for SenTwin redistribution; they were not copied. SenTwin keeps
centralized text placeholders and its licensed Inter font. Independent model
Mesh/Material subasset enumeration/expansion is a future data-model task.
SenTwin does not claim Infernux's complete asset creation, clipboard, prefab or
subasset workflow.
## Input Action system final boundary — 2026-09-30

The platform layer keeps current/previous Keyboard and Mouse state in fixed-size
storage. `InputRouter` is the single Editor/Scene View/Game View ownership decision;
the Action runtime consumes the routed immutable device snapshot and evaluates
precompiled bindings. Control paths and qualified Action-name hashes are resolved
when an asset is loaded, not rebuilt each frame.

Runtime publication uses one immutable `InputActionSnapshot` per host frame. It
contains Project UUID, Play Session, input generation, frame sequence and Action
Asset generation. `RuntimeBehaviorWorld` and all C# behaviors share that snapshot;
the Native/Managed boundary exposes only a callback-scoped POD array, never Scene,
GameObject, Component, managed-object or platform-window pointers.

`.input` reads run asynchronously and publish only after Project/asset/request
generation validation. Move/rename resolves through Asset UUID. Delete selects an
empty runtime asset and reports once. Project close invalidates outstanding results
before ProjectContext release. Stop, Scene/Project changes and focus loss invalidate
the routed snapshot and release cursor capture. Script assembly reload cannot retain
the callback-scoped input view.

Input traces are rate-limited and include InputDevicePollMs, InputRouteMs,
InputActionResolveMs, ActiveActionMapCount, ActiveActionCount,
ResolvedBindingCount, SnapshotBytes and DroppedExpiredSnapshotCount. The normal
Action-evaluation/snapshot path reuses compiled bindings and preallocated snapshot
storage; the 1000-Action regression verifies stable capacity and resolution state.

Implemented: Keyboard/Mouse, Button/Axis1D/Axis2D, Action Maps, Actions, Bindings,
1D/2D composites, Press interaction, Game View routing, `.input` editor and C#
queries. Not implemented: Gamepad, Touch/XR, local-player device pairing, runtime
rebind UI, Tap/Hold/MultiTap, recording/replay, vibration or a complete Unity
PlayerInput equivalent. See `csharp-input-api.md` for script-facing behavior.

## C# 自动刷新补充（2026-10-16）

ScriptSourceMonitor 在后台轮询并提供窗口焦点/Play 的异步补查；仅将脚本增量事件提交到现有 ProjectAssetEventQueue，不扫描重建 Registry。编译输出按 Generation 隔离，Manifest/源码/输出使用 SHA-256 验证；运行中成功结果等待 Stop 发布，当前会话不混用程序集。Play 门禁拒绝未完成、失败或过期的源码/DLL。身份、取消、反馈与真实验收边界见 [script-auto-refresh.md](script-auto-refresh.md)。

# SenTwin 当前进度与交接说明

## 基础 PBR 工作流（2026-11-30）

现有材质 Inspector 接通 Normal/AO Strength；旧 `.mat` 按 1/1 兼容，导入因子无需重导，正式 Scene/Game/Player 与 GPU 材质球共用求值。
Display 明确区分环境加载/缺失/失败与天空背景，保留场景曝光和 LegacyClamp，提供显式 Unity R/A → B/G 迁移说明。
导入切线正交化、镜像手性与导数回退继续支持；完整 MikkTSpace bake 一致性仍不承诺。独立验证资源及证据见[工作流记录](pbr-foundation-workflow.md)。

## 方向Mask与阴影CPU最终验收（2026-11-22，自动部分通过，视觉待反馈）

同一Alpha图的Direction/Spot/Point联合像素已覆盖Opaque/Mask/Blend/Missing、普通Mesh、真实导入与分页Chunk、镜像/双面、移动/删除/切Scope；
无新阴影算法/RenderGraph/工业性能专项。最终相关CTest33/33，Editor/Player Debug与Release测量目标通过，包内Shader正常/降级真实GPU Validation错误0。
正式构建服务生成独立`build/local-shadow-acceptance-20261122-final/{Project,Player}`，12对象，普通Card与导入模型共用自有Mask贴图。
245个Manifest数据文件验证通过；作者Assets/Library临时离线的独立Player运行15秒、2619渲染帧、Model/Chunk/fallback实际绘制，正常退出且整包哈希未变。
这是进程/发布验证，不是视觉或Release FPS；原前测与最新两次后测分列收集CPU/总record/访问/重绘/Draw/GPU，动态Point部分CPU回退仍保留。
唯一一次集中手验的工程/包路径、步骤和所有证据见[最终验收](local-shadow-final-acceptance.md)。旧手验段落为历史，不要求另做一轮；未暂存/提交。

## 阴影Caster CPU收集（2026-11-22，自动回归完成）

分A/B构建并独立记录Release样本。A在同次命令录制内共享全Scene合法候选/驻留观察/查找和当前材质解析，各灯/面仍独立筛选；
B在Point六面收集前检查保守影响范围内精确依赖，静态命中跳过六面列表，不只减少Draw。
24 Cube混合灯源枚举11→1、源访问264→24；静态Point面筛选144→0（仍检查24项当前依赖），混合面筛选264→120。
Point静态P50相对A降低；混合静态B相对A无稳定额外耗时收益，变动帧部分样本成本增加，不能宣称全部变快或工业FPS问题解决。
当前值失效覆盖成员/Active/Transform/Bounds、驻留Chunk/LOD、材质槽/Mask UV及alpha贴图generation/就绪；Scope/slot/resource owner代际与完整六面发布保留。
相关CTest17/17、实际GPU Validation错误0、Editor/Player Debug和Release测量目标通过。细项、原始日志及两阶段P50/P95/Max见[审计接续](shadow-correctness-cpu-audit.md)。
未改Shader/阴影算法、分辨率/预算、Scene格式或C# ABI；未新建空间索引/模型调度、同步GPU等待或全量重导。
本轮未实跑正式Player窗口/发布或工业Model性能；旧人工验收状态不改记通过，未暂存/提交。

## 方向光 Alpha Mask（2026-11-21，自动验证完成）

已复用现有材质/Alpha/UV、对象槽覆盖和当前驻留几何，补方向Mask及整体indexed/分页Chunk；保留Opaque快速路径与方向原保守剔除/偏移。
Blend统一MVP不投影、未知Alpha清图并给出状态诊断；不改PBR/Scene格式/Native-Managed ABI，不要求重导用户资源。
相关CTest16/16、真实正常/降级GPU像素Validation错误0、Shader编译及Editor Debug通过。兼容变化、实例arena增加2MiB双槽上限及限制见[实现记录](directional-shadow-alpha-mask.md)。
本批无需单独手验；旧集中验收状态不改为通过，不进入Point CPU优化，未暂存/提交。

## Profiler/调度与稳态维护（2026-11-19，自动回归通过，人工B待反馈）

确认CPU Cache统计/预算内维护与Preview摘要/预算评估仍有历史遍历后，沿原Owner补增量摘要及64项公平检查，
未重复重写GPU Mesh/Texture缓存。增加192 CPU项、128 Preview项各2048帧、真实Scene删除/切空Scene长计数及阴影逐面工作回归。
相关CTest41/41（38项84.98秒+发布3项31.04秒，0跳过），核心6项各重复5次全部通过；四项真实Vulkan复跑Validation错误0，既有Steam Loader消息另计。
Editor/Player/托管Debug、Release测量/发布目标构建成功；四组Release Editor各9阶段、Debug上传中关闭、正式Release Player两次30秒正常退出且包哈希不变。
诊断开销与被测工作分开；没有可信旧版前测，不计算修复提升。详细样本仍指向Inspector主要CPU成本，
长原子Model提交及两份大型Preview预算拒绝均未隐瞒；不是工业模型FPS已解决或全引擎Job System完成。
Player有界1024帧短尾窗与完整进程烟测、真实GPU像素分开报告；最终证据、未接路径和集中B见[最终回归记录](profiler-final-regression.md)。
不暂存、不提交；人工集中B未通过，不将原Profiler人工A或工业模型FPS问题自动关闭。

## 资源主线程提交（2026-11-18，定向自动验证通过）

已接 Model handoff/准备/最终完整发布、Texture 结果/注册/Resident 发布、Preview CPU 完成泵和上传 CPU 录制的共享实际计费。
沿用原 Model/上传/Preview 配额，增加跨帧公平和完成拥塞反压，不重写任务、缓存或 GPU 生命周期。
Profiler 展示完整来源帧、实际提交/步骤、待提交覆盖量/最老等待、原子超限原因与回压；未知独立上传指标仍 N/A。
当前范围及最终验证见[提交预算记录](resource-commit-budget.md)。无须单独手验，原 Profiler A 和空 Scene FPS 残余状态不变。
24/24 CTest通过（25.45秒，0跳过），Editor/Player/依赖Managed Debug成功；六项核心各5次（合计30次、34.41秒）通过。
三项真实Vulkan Validation错误0；既有每进程两条Steam Loader JSON环境消息另计。没有新Release/FPS收益声明，未暂存、未提交。

## 资源后台工作准入（2026-11-17，定向自动回归通过）

按用户后续要求继续调度：先 Texture 测试/Editor Debug，再接 Model 读取、Preview 原 Worker；不新增 Executor。
总量/CPU/I/O/类别额度、描述符和估算预留有界，原共享消费者、取消/代际、提交/GPU 退休不替换。
Profiler 增加明确估算语义的进程/分类行；不是实际 RAM 硬限或全引擎并发上限，Model 上游意图/其他 async 尚有明确未迁移范围。
最终测试/构建及边界见[有界资源准入](resource-work-admission.md)。本阶段不需手验；之前 Profiler 人工 A 仍待反馈，未暂存/提交。
22/22相关CTest通过（23.90秒，0跳过），Editor/Player及依赖Managed Debug构建成功；真实纹理维护/纹理预览/模型预览Validation错误0，
两条Steam Loader环境消息另计。不是Release/FPS、全部异步系统或用户真实项目峰值内存验证通过。
四项核心测试最终各连续10次通过（合计40次、50.57秒）；未触及用户原Scene、`.meta`和Library，未暂存/提交。

## Profiler面板（2026-11-17，自动通过，人工A待反馈）

新增View→Profiler，复用原CPU/Task/GPU快照及Dock/主题/本地化；不替代Console、Background Tasks或新建资源/任务权威。
提供毫秒曲线/分位数、包含/独占、精确GPU身份与N/A、TaskId及Owner预算；4Hz发布，隐藏不自动冻结，显示暂停不暂停引擎，清空不清缓存，单次后台schema v3导出有结构化失败提示。
10/10相关CTest（0跳过，3.24秒）、Editor Debug通过；两项Profiler各重复5次通过（3.70秒），真实Query同步Validation错误0（2条Steam Loader环境消息另计）。
仍沿用数学目录兼容junction；未手验真实窗口/DPI、未测Release面板开销，不推断原FPS残余解决。不暂存/提交、不改用户Scene。
完整[集中手动验收A](profiler-panel.md#集中手动验收-a一次完成后反馈)只需一次集中反馈；在此暂停，不继续调度修改。

## GPU Timestamp采集（2026-11-17，自动验证完成）

复用原QueryPool/帧槽位/Fence，补实际Pass实例、灯/面身份、提交/完成代际、采样延迟及N/A原因；记录异常/取消不接受旧池结果。
96实例/槽、384 Query、128 GPU帧历史，超限计Dropped；schema v2沿原只读快照/单次后台导出，无新等待/读回/Present，不改变渲染顺序。
13/13定向CTest（0跳过）、两项Timestamp测试各重复5次、真实Query及正式Spot/Point同步Validation错误0；30个SPIR-V、Editor/Player Debug成功。
Release三进程微负载：CPU记录P50增量约1.7–1.8μs、结果读取0.8–1.0μs、GPU span 4.928–11.616μs，非零成本；不外推Editor FPS。
仍沿用既有数学目录兼容junction。完整窗口/其他设备验证未冒充通过；无须本阶段手验，未暂存/提交，不改变原FPS/PBR/阴影验收结论。
详情与原始日志位置见[GPU Timestamp记录](gpu-timestamp-capture.md)。

## CPU性能与任务采集（2026-11-17，自动验证完成）

扩展原FrameDiagnostics：包含/独占Scope、1024帧历史、线程有界任务事件、只读快照与版本化JSON后台导出。
覆盖Editor/Player宿主、输入、Scene/脚本/物理、Editor各主要面板、资源/提交/记录及等待/Present/主动sleep；不新增渲染或资源权威。
原任务ticket/control接稳定ID/代际与真实CPU阶段，记录取消请求但不提前结束仍运行任务；未知数据明确N/A，详细关闭保留轻量gauge。
14/14相关CTest通过（24.04秒），两项采集测试各重复5次通过（9.13秒）；Editor/Player/依赖Managed Debug构建成功。
验证使用临时数学目录junction兼容既有未完成迁移；删除链接被工具策略拒绝，当前仍保留`src/math -> src/input/math`，目标13个源文件未改动。不是原工作区直接干净配置成功的声明。
交付与边界见[CPU采集记录](cpu-diagnostics-capture.md)。无需手动验收；未测Release/Vulkan或解决原FPS残余，不变更此前人工待验状态，不暂存/提交。

## 提交前 Inspector 三项门槛（2026-11-14，定向自动验证完成）

建立`codex/integration-acceptance`保留现有修改；三项旧失败先复现0/3，再修复至3/3，相关17/17回归通过（46.06秒，0跳过）。
保留新建/移动但未入持久索引的材质UUID与ParseFailed/最后有效值，显式Refresh和worker共用原Registry身份输入，删除/无效新文件不造身份。
旧预览文案断言更新并补选择隔离；截图逐点审阅13状态不变、容差不变，发现并修复长路径挤出绑定按钮后定向更新，原基准已备份。
正常13图差异均0；故意破坏480保护区像素仍被拒绝。Editor/Player Debug及独立头检查通过，未暂存/提交。
证据和边界见[本轮记录](integration-acceptance-inspector-20261114.md)。历史PBR段落中的3项失败已由本轮接续关闭，**不是全仓/Release或用户手验全部通过**。

## 聚光/点光阴影交付回归（2026-11-13，人工B待反馈）

37/37相关CTest通过（58.34秒，0跳过），Editor/Player/托管Debug、Release测量目标完成；实际GPU与包内混合/Point接收Validation错误0。
独立Player自建包12秒/1125帧正常关闭exit0；运行时作者Assets/Library离线，整包SHA256未改变，测试目录已恢复。
Release小型固定样本记录CPU/GPU、实际地图requirements、Draw/面数及前后空Scene维护；不使用Debug FPS，不承诺工业性能。
仍按面重复收集当前Caster（上限10次），静态Point虽0深度Draw仍有CPU比较成本；Blend/当前驻留/22 sampler/方向Mask等边界不抹去。
集中示例/手验B和完整证据见[交付记录](local-shadow-final-acceptance.md)，字段/Shader见[接口](local-shadow-interface.md)。
**自动交付验证完成不等于全部验收通过，收到B反馈前暂停。** 不暂存、不提交，不将原空Scene FPS问题标记完全解决。

## 点光阴影正式照明接入（2026-11-13，本阶段自动验证完成）

正式 Point 直接光、Inspector 状态及既有 C# 五字段闭环已接通；方向域固定 9 tap，Scene/Game 独立 receiver 身份。
保留共享局部预算与六面原退休；普通颜色/光强/Bias/Strength修改复用精确依赖一致的深度图。
完整 22 sampler 设备支持 Point 阴影，额度不足保留原 16 sampler/Spot 与无阴影 Point，明确显示原因。
补充正式 GPU 六方向/边角/闭室、真实 IBL 隔离、近灯/Range、共享/槽交换/上传中删除回归；
最终28/28相关CTest通过（41.81秒，0跳过），Editor/Player/托管Debug与Shader编译完成；RTX3060真实GPU Validation错误0。
隔离包`build/ll-7401354d`包含新Point正式Shader并通过包内PBR/Spot像素回归；有效Point接收另由专项像素验证，非桌面Player视觉通过。
本轮证据、22 sampler限制、预算/更新语义与未执行项见[点光照明记录](point-shadow-lighting.md)。
本阶段不要求独立手验，集中视觉待最终发布阶段；不宣称原空 Scene FPS 问题已解决。以下保留各批历史边界。

## 点光阴影六面生成（2026-11-12，接收端采样待后续）

Point六张独立2D图统一面序/Up/ZO投影深度，整组六面同帧更新；复用原池、Caster/材质Alpha、实际Mesh/Model/Chunk及退休。
一个Point最多六Pass，与Spot合计最多十Pass；六面实例合计65536，容量/Alpha失败不发布半组，旧Scope/Generation拒绝。
Inspector明确显示仅生成、不采样；正式点光目前仍无可见阴影。专项CPU/真实GPU已覆盖面方向/边角、深度参考及取消/失败/Model回归，
最终构建/整组测试证据见[点光生成记录](point-shadow-generation.md)。本批不要求独立手验，不将聚光其余待确认项目标成通过。
26/26相关CTest通过（37.49秒，0跳过），Editor/Player及托管Debug构建完成；RTX3060六面深度与参考一致，Validation错误0。
这是生成与生命周期验证，不是正式Point接收采样或最终PCF接缝通过；未执行独立桌面点光视觉、Release成本及跨设备验证。

## 聚光深度/正式照明接入（2026-11-11，集中手动验收A待反馈）

四个有界Spot深度槽接入正式对应直接项，Scene/Game共享灯视图；复用实际Mesh/Model/Chunk资源及Alpha/UV语义。
Inspector沿原属性事务新增只读生效原因/实际尺寸与按需GPU深度图，不保存GPU状态；原C# ABI8属性和Runtime Mutation不变。
真实GPU回归扩展至完整indexed与分页Chunk、共享实例、双视图、Mask纹理及预算/Scene生命周期；最终证据见
[聚光实施记录](spot-shadow-implementation.md)。不把Shader编译当视觉通过；点光阴影未实现，集中手验收到反馈前不标记通过。
最终24/24相关CTest通过（34.41秒，0跳过），Editor/Player/托管Debug完成，RTX3060正式及包内Shader Validation错误0。
专用示例/包`build/spot-shadow-acceptance-20261111-c`：Player实际运行12秒正常关闭退出0，包文件SHA256不变；不是用户视觉通过。

## Point/Spot阴影配置与资源基础（2026-11-08，自动验证完成）

原Inspector增加Cast Shadows（默认关）、Strength、投影Depth Bias、世界单位Normal Bias及256/512/1024分辨率，无无效Softness开关。
沿原命令/单次手势历史、Scene/Prefab/快照/Play恢复；局部数据写v2兼容v1。C#通过原ABI8的追加opcode和Runtime Mutation共用校验，结构布局未改。
独立Renderer局部池复用方向资源后端，4 Spot+1 Point（六面）稳定槽；当前/候选64MiB、含退休128MiB/32图上限，完整替代后切换。
失败保旧或无阴影、稳定失败不重复分配；资源释放由原已完成Fence epoch驱动，不按过去帧数猜测。
17/17相关CTest最终通过（42.23秒，含Managed fixture），Editor/Player及托管Debug构建通过；真实Vulkan资源测试Validation错误0。
两灯样本实际分配10.25MiB，替换并含旧六面退休时34.25MiB；不是显卡总量或完整阴影性能测量。
**仅配置/资源基础，不是可见的局部阴影，不要求本阶段手验**；证据和后续边界见[方案/实施记录](local-shadow-plan.md)。

## PBR / 基础环境光照自动收尾（2026-11-08，人工待反馈）

已核实颜色→线性GGX/静态IBL→HDR透明混合→EV→FilmicFit ACES近似/LegacyClamp→sRGB及曝光后UI链路。
复用正式Shader新增Mask/真实HDR Blend三提交路径像素断言；实际Assimp Model/2Chunk、材质球、环境生命周期和发布均有自动证据。
33/33相关CTest通过（66.17秒）；Editor/Player/Shader和托管Debug构建通过，Release正式像素Validation错误0。
扩大Inspector回归6项为3通过/3失败，合计36/39：旧预览文案断言、损坏`.mat`显式Refresh身份保留失败、`01-initial`截图不符仍复现。
未重录基线/放宽断言，**不能宣布整个工作流自动验收全绿**；具体证据见最终记录。
新隔离示例/包为`build/pbr-b63c2555/{Project,Player}`，包内环境Artifact/LUT/SPIR-V/配置/License闭包通过，
不是本轮独立Player桌面视觉或正常退出通过。

Release同一RTX3060 Laptop：三轮各40预热/200样本，1080p显示Pass单视图p50约.039ms、双视图.077ms；
双HDR/display/深度目标allocation requirements共67.5MiB。Standard环境导入512×256与4096×2048各3轮，
进程峰值工作集约41.0/131.3MiB。配置、原始值/限制见[最终自动收尾](pbr-final-acceptance.md)。
不外推完整Editor/Player帧时间或FPS，本轮不改正式渲染/LOD算法、不解释原空Scene残余。

已支持标准Metallic/Roughness GGX直接光、静态全局IBL、手动曝光、选定色调映射和当前法线/颜色链路。
未支持完整GI、动态/局部探针、SSR、自动曝光、Bloom、完整ACES、局部光阴影、Shader Graph及高级材质模型；
资产内容Undo、可编辑Normal/AO强度、完整MikkTSpace和Model真实PBR缩略图仍有限制。
**集中手动验收A/B未收到用户反馈，不能标记通过**。继续一次[集中验收B](pbr-workflow-integration.md#一次集中手动验收-b)，
无需逐步反复测试；未执行的设备/桌面/长期验证在最终记录中单列。未暂存、未提交，保留已有工作区和用户资源。

## PBR 工作流收尾（2026-11-04）

原材质Inspector补`.mat` v3线性HDR自发光（兼容v1/v2）、真实范围/Tooltip；原Display弹窗补环境Picker、显式HDR导入、
状态/失败原因及两类重试。Preview profile将固定环境版本、显示算子/EV和渲染配方纳入现有Key，内容/纹理代际保持原规则。
专用隔离PBR示例Project/Player发布夹具覆盖球阵列、颜色/法线、自发光、三类灯、IBL与World/Overlay UI。
实际验证和一次集中手动验收B见[PBR工作流收尾](pbr-workflow-integration.md)；旧子批的“未支持”按历史日期理解。

## 静态环境 IBL 接入（2026-11-04 接续）

正式 Mesh/Model、Scene/Game/Player 共享 IBL；四个 RGBA16F Cube/LUT 全部就绪才发布，跨 Scene/Project 拒绝旧代际。
原纹理缓存/上传/帧槽退休复用；gain/yaw 只改 UBO，Scene display v2 和原 Undo/保存接通，目前环境入口为 UUID 文本。
GPU 材质球使用构建时生成的自有常量中性环境，Model 缩略图/CPU fallback 仍简化，非任意 Scene 一致预览。
最终22/22相关CTest通过，三个真实GPU回归各连续5轮通过且Validation错误0；Editor/Player Debug、Shader及托管依赖构建成功。
完整证据/限制见[IBL渲染记录](ibl-rendering.md)。无环境/失败用简单回退，不是IBL；静态环境不感知墙壁。
未做独立Player桌面IBL/Editor控件手验或Release性能，本步骤不单独手验，等待配置/发布收尾统一验收。
不开展更大示例Scene/HDR Emissive收尾，不宣告原空Scene FPS问题已解决。以下旧状态按原子批日期理解。

## 静态环境离线资源（2026-11-04）

新增`.environment`原Artifact索引，Radiance RGBE保HDR、E/π diffuse、GGX Mip和共享LUT；原Registry/UUID/后台任务及Player闭包。
显式SenTwinEnvironmentCompiler离线入口，取消/Project token/Generation拒旧结果、失败回滚旧根，无UI/逐帧卷积。
相关CTest17/17与Environment连续5次回归通过；Editor/Player/Compiler Debug、Shader及托管依赖构建成功。
详见[环境预计算交付记录](environment-precompute.md)。尚无主场景IBL、GPU Cube上传或环境编辑控件，本步骤无需手动验收。

## PBR 直接光接续（2026-11-03）

正式 Mesh/Model 与材质球使用共享 GGX/Smith/Schlick/Lambert，显式视点驱动高光；不修改原点光/聚光衰减、单位和灯数预算。
材质球接共享HDR显示、独立预览相机及原预算/退休；CPU近似fallback也移除旧pow高光，但不冒充GPU等价预览。
保留清楚标注的简单漫反射环境回退，AO/方向阴影/Emissive分工和公式见 [直接光记录与验收A](pbr-direct-lighting.md)。
本阶段仅直接光，IBL、局部阴影、高级材质和资产内容Undo未完成；完成构建/自动回归后暂停等待一次集中手验A反馈。

## HDR 目标、手动曝光与显示（2026-11-03）

Scene/Game/Player 接入独立 HDR→EV→FilmicFit/LegacyClamp→sRGB display，Grid/World UI/描边/Overlay 在曝光后合成，借用原深度。
Scene 配置版本化保存和命令/唯一 EditSession/Play 隔离接通；Scene 查看覆盖不保存。
RGBA16F 能力检查与 RGBA32F 后备、sRGB 交换链显式要求、Player Shader 发布清单见 [HDR 记录](hdr-display-pipeline.md)。
本批不是 GGX/IBL/自动曝光/HDR 屏幕输出，Preview 显示统一仍待后续；验证结果在上述记录中单独说明，不要求本批手验。

## 法线矩阵与切线空间（2026-11-02）

保留导数TBN和GPU/Artifact格式；修复材质球非均匀法线、镜像UV符号、T/B正交handedness与退化向量保护。
保留工业Model no-cull，普通Mesh补镜像安全回退；Shader用世界transform parity区分镜像与真正背面，不改源FBX绕序。
Normal独立UV0/1及Transform、Linear/+Y绿色契约明确；不新增Normal Strength，不全局Reimport。测试/构建与未执行项见[法线记录](normal-tangent-space.md)。

## 材质颜色/纹理采样统一（2026-11-02）

复用原材质/纹理/Artifact与GPU权威：颜色图只由SRGB格式解码RGB，数据与Alpha不解码；同源不同用途沿既有独立稳定UUID。
补运行时槽格式校验与默认回退、同UUID格式冲突拒绝、descriptor实际格式身份；保留UI原生采样与原退休机制。
材质和灯光Inspector统一Linear Float数值，不重解释旧材质/灯色/顶点色，不改变格式版本或UUID；sRGB/Hex感知输入仍为后续子项。
HDR模型源贴图明确拒绝静默RGBA8降格，完整float资源/显示未实现。本批不是PBR/IBL/HDR升级；构建与最终测试见[颜色空间记录](material-color-space.md)。

## 模型预览最终验收（2026-11-02）

Editor Debug/Release与托管构建完成；13/13相关CTest通过（16.79秒、0跳过），4个关键夹具各5轮通过，真实Model/Texture Vulkan Validation错误0（既有Steam loader错误单列）。
隔离真实Editor六组Release一致条件采样通过，16个Scene/source/meta哈希未变；失败Key各准备一次，无稳态重准备/完整校验，任务与在途预算收敛。
仍测得A→D_A宿主CPU p50 8.7303→9.6315ms，GPU 0.5169→0.5909ms；CPU增量主要落在EditorUi，具体原因未定位，不将原空Scene/FPS问题关闭。
本轮仅诊断/夹具收尾，未改LOD/渲染策略；已暂停等待[一次集中手动验收](model-preview-final-acceptance.md)。以下较早批次的Release未测说明是其历史范围。

## Project / Inspector Preview 需求生命周期（2026-11-02）

原Service增加按完整Key共享的消费者租约、有界宽限与到期索引；撤销无需求队列、协作取消模型CPU准备，GPU结果失效后仍沿原Fence/退休。
可见query才续期，内部队列推进不续期；需求取消不污染确定性失败冷却。同项目Scene切换保留有效Project需求，Player不引入Editor预览服务。
最终Editor/Player Debug及相关目标构建成功，17/17相关CTest通过（15.75秒、0跳过）；真实Model提交后到期拒绝发布且保持Fence安全。
5个关键夹具各5轮通过；真实Model/Texture Vulkan验证错误均0，既有Steam loader环境错误单列。Release未重建，未测工业工程FPS。
测试、实际预算与交付边界见[需求生命周期](asset-preview-demand-lifecycle.md)。

## 预览失败稳定性与主动重试（2026-11-02）

复核query本身不会重置仍保留的Failed；修复失败记录驱逐后的昂贵重试入口，新增有界失败配额与原服务内准入冷却。
等待、取消、硬失败和临时失败分离；Inspector与Project原菜单通过观察代际比较主动重试，不新增窗口/重试队列或Scene历史。
Editor Debug及相关目标构建成功，最终12/12相关CTest通过（15.85秒、0跳过）；Service/Inspector/Texture GPU Bridge各5轮通过。
真实Model/Texture Vulkan验证各0个Validation错误，既有Steam Layer JSON缺失环境错误单列。Release未重建，未测工业工程FPS，不宣称空Scene降帧已全部解决。
完整状态矩阵、预算/代际恢复规则和验证证据见[失败策略](asset-preview-failure-policy.md)。

## 大模型预览预算准入（2026-11-01）

复核并收敛64 MiB读取检查、32 MiB缓存与8 MiB上传之间的缺口，选择明确拒绝现有完整上传路径不支持的请求。
预览metadata-only、准备/输出共享计费、一次几何校验、硬失败与有界延期、公平dispatch及完整上传后发布均在原服务接线。
Editor Debug构建成功，最终11/11相关CTest通过（14.50秒），关键用例5轮；真实Model/Texture Validation错误0，既有Steam loader环境错误单列。
较大metadata或完整几何超限会明确预算失败；本轮未测工业工程Release FPS改善，不将拒绝请求宣称为全部大模型缩略图已支持，无需本阶段手动验收。
不重新导入、不改用户Scene，不改主场景LOD/Chunk/Mesh缓存；完整预算与测试证据见[记录](model-preview-budget.md)。

## 删除模型/空 Scene/启动最终验收（2026-11-01）

隔离保留源UUID的4模型/31 Mesh夹具走原创建、删除、Undo/Redo、共享实例、Scene切换与关闭流程；不保存测试Scene、不清Library。
实测发现并修复取消Model上传计划等待冷Chunk全驻留造成Loading不退出；仅改变失效发布计划收尾，真实GPU在途lease保持原生命周期。
28/28相关Debug CTest通过，Editor/Player Debug、托管及Release测量目标构建；真实Validation与完整CPU/GPU采样证据见
[最终记录及一次集中手动验收](resource-maintenance-final-acceptance.md)。不宣称17935 Mesh/OS冷盘/长期压力已测，待集中手动反馈。
未暂存、未提交，全部已有工作区修改保留。

## Registry 索引启动与后台核对（2026-11-01）

同一 Registry v2 兼容保存源身份、Artifact 身份与依赖，正常先加载索引、无变化不重写；缺失/损坏/v1 明确恢复。
首个可交互呈现后启动私有核对任务，主线程快照/通知分片及 Project token/Generation 验证，周期审计同时间戳异常；原资源读取仍校验。
保存使用同目录临时文件原子替换并保留旧有效文件；Project 取消/关闭及 Player 只读边界保持原职责。
最终9/9相关Debug CTest通过（48.10秒、0跳过），启动夹具连续3次通过，Editor/Player Debug构建成功。
512小Artifact空Scene真实独立进程Ready单样本约2186→1200ms；无变化启动身份解析/保存为0，中文工程正常启动/关闭成功。
这是有OS缓存的Debug微型场景，不是工业工程或物理冷盘收益；完整失败与未测边界如实记录。
测试、构建与前后测量证据见 [交付记录](registry-startup-maintenance.md)，未将无窗口逻辑 gate 称作真实交互帧或 OS 冷缓存收益。
不清理 Library、不删除源资产、不暂存或提交。

## 纹理与运行时资源维护收敛（2026-10-31）

实现Pending/Ready索引、惰性引用、增量统计、有界公平回收、4096条Warm软上限；
修复切Scene全局取消共享纹理、Cached Descriptor丢失纹理需求及旧上传/旧preload失效边界。
扩展2048历史项和模型删除/恢复夹具，新增真实Vulkan维护/替换/Shutdown回归。
最终19/19 Debug CTest通过（12.28秒、0跳过），Editor/Player Debug构建成功；CPU/Scene夹具各10次和真实Vulkan夹具5次重复通过。
真实Vulkan Validation错误0，系统缺失Steam Layer JSON的2条加载器环境错误单列。见[交付记录](texture-runtime-maintenance.md)。
不清Library，不暂存或提交，不宣称工业模型FPS/启动速度收益，无需本步骤单独手动验收。

## Mesh Cache 历史维护成本修复（2026-10-31）

实现增量条目/准入与分配记录、票据事件Pending计数、预算内零扫描及64项有界公平回收；
显式诊断仍可全量校验。补充1024历史项、失败/取消、共享/重绑与晚到通知回归。
最终15/15 Debug CTest通过（5.40秒，0跳过），主夹具连续20次通过，Editor/Player Debug构建成功。
4/32冷Mesh及1024历史项轻量维护零Mesh/Chunk访问，回收每轮最多64项；未测真实GPU/FPS或工程启动改善。
数据口径、实际文件范围和日志见[Mesh Cache 维护](mesh-cache-maintenance.md)。
不清理Library，不改纹理、Registry、Chunk/LOD/绘制算法，不暂存或提交。

## 模型删除后维护与启动诊断基线（2026-10-31）

复核真实历史 17935 Warm Mesh/空 Scene 日志与当前调用链；区分准入估算、实际页分配、非驻留 Chunk 和真实上传。
新增按需维护计数/耗时、Registry 分阶段文件访问诊断，以及 4/32 模型删除/清理/空 Scene 的工作量夹具。
17/17 相关 Debug CTest 通过（9.31秒，0跳过），Editor/Player Debug 构建成功；另启用 Registry 诊断夹具通过。
完整一致性重编译后无 CRT 错误；未清理用户 Library、删除源资产、暂存或提交。
诊断已完成，Mesh/纹理增量化与启动优化未实施，不宣称 FPS/工程打开已修复。见 [基线与修复分界](model-resource-maintenance-baseline.md)。

## 材质最终集成验收（2026-10-31）

本轮仅补正式创建/编辑/Scene重开/包依赖闭包夹具、可复现独立Player运行脚本与交付文档，未改生产渲染或资产格式。
最终36/36相关Debug CTest通过（38.98秒，0跳过）；Editor/Player/ManagedDistribution Debug构建成功。
双槽导入Model指定对象覆盖、共享.mat与两张真实Texture Artifact经正式BuildService发布，迁移和隔离作者路径后冷加载通过。
包内正式Shader及材质GPU预览Validation errors=0；独立Player运行12秒正常关闭、247个包文件哈希不变，实际Mesh/Chunk绘制与纹理驻留有日志证据。
源图独立导入、资产内容Undo、标准GGX PBR/IBL/HDR曝光和Shader Graph未计完成；深输出路径及长期压力未专项验证。
准确能力范围、证据、限制和**待用户执行的集中手动验收B**见 [最终集成记录](material-workflow-integration.md)。
用户尚未反馈手动验收，不以CPU/GPU夹具或窗口smoke替代编辑交互/画面验收。以下各节保留历史批次边界。

## 材质 Missing 与失败安全（2026-10-31）

未绑定、Loading、Resolved、Material/Texture Missing、解析失败、保存失败分开显示；
Missing 材质使用内部紫红回退，Normal 使用原平坦法线，持久 UUID 保留。
真实损坏保留最后有效显示值；失败草稿跨资产保留，关闭前明确 Review/Discard/Cancel，强制收尾尝试 Library 恢复。
详情、最终验证及未手验项见 [交付记录](material-failure-safety.md)。

## 材质对象绑定接续（2026-10-31）

普通 Mesh 保留单槽；Model 新增稳定 guard 的逐对象多槽覆盖、真实槽位 Inspector、原 Picker/拖放/清除。
Scene drop 修正为鼠标命中对象，Model 无可靠子网格时要求在 Inspector 明确选槽。
显式源材质复制使用原 Project 创建服务和新 UUID，不自动替换、不随 Scene Undo 操作文件。
Scene/Prefab/快照/复制/异步 attach/共享材质更新保持同一绑定权威。
保守 Reimport 失配、复制表达边界及最终验证结果见 [交付记录](material-binding-workflow.md)。

## 材质即时预览与共享更新（2026-10-31）

材质球接入原离屏服务，复用正式材质求值 Shader；普通 Mesh 与已有 Model UUID override 同步更新，
Cancel 恢复，大小图同代际，不依赖模型重导入或 SceneRenderData 全刷新。
不代表逐对象多槽赋值 UI、标准 PBR/IBL 或完整材质模型缩略图完成。
测试、限制及待用户执行的集中手动验收 A 见 [交付记录](material-live-preview.md)。

## 独立 Material 创建与保存（2026-10-29）

补右键目标目录、结构化创建失败、同目录原子保存及结束编辑提交；失败草稿可在当前Project重试。
不生成重复 `.mat.meta`，不改变 v1/UUID/Scene命令边界；不新增光照、PBR或纹理绑定功能。
文件范围、验证和未完成项见 [创建与保存记录](material-asset-creation-save.md)。
最终15/15相关Debug回归通过（27.69秒、0跳过），SenTwinEditor Debug构建成功。
POSIX/真实窗口右键与GPU验收未执行；失败草稿仅属当前Project会话，不提供进程退出恢复。

## Editor / Player 生命周期小范围收敛（2026-10-29）

完成真实宿主调用链审计，仅提取重复的物理同步/模拟/写回协议，修复Player丢弃姿态写回失败。
同时修正Editor失败帧返回约定，避免误触发普通Scene更新兜底；渲染循环未修改。
不重构整套Tick/Stop，不改变脚本ABI；Editor作者恢复、Player只读发布及既有输入时点仍各自保留。
失败边界、测试/构建和未执行项见 [生命周期复核](runtime-host-lifecycle-audit.md)。
最终25/25相关Debug回归通过（21.44秒、0跳过），Editor/Player与托管Debug构建通过。
真实Editor故障注入、窗口手动验收及Vulkan Validation未执行；不计为整套生命周期统一完成。

## 模型GPU绑定边界迁移（2026-10-29）

移除ModelInstance公共结构的GpuMesh强引用及构造时GPU查询，改为共享CPU拓扑元数据和精确artifact内容版本。
渲染侧解析缓存复用原GpuMeshCache及原退休/在途策略，不另建模型、资产或驻留权威；Editor AABB拾取改读同源CPU Bounds。
这不是完整RHI重构，也未提取Editor/Player运行时生命周期；普通Mesh和RenderProxy过渡类型的剩余耦合保留。
实际测试/构建、真实发布包运行与未执行项见 [迁移记录](model-gpu-boundary.md)。
最终35/35 Debug CTest通过（23.24秒、0跳过），Editor/Player Debug与公共头检查构建通过。
Editor及独立Player真实加载两个共享导入实例，只保留1个GPU Mesh缓存条目；普通Mesh与Chunk提交均有日志证据，正常Shutdown。
上传中GUI删除/切Project及大模型长期压力仍未实际窗口验收，相关Scope/取消/drain有无窗口回归，不混为一谈。

## 点光/聚光最终回归（2026-10-29）

本轮补测试、发布验证夹具和测量/交付文档；按实测消除源预算内多余堆维护，
没有更改照明算法、选灯规则、材质或模型调度。
Point/Spot共用32灯预算，编辑/保存/ABI8 Runtime接线已有；原方向光阴影保留，局部光无阴影。
真实Shader像素验证、完整Model绘制分支绑定审计、独立Player启停和人工视觉验收分别记录，不能互相冒充。
最终自动结果、Release微基准及待执行集中验收B见 [最终回归](local-lighting-final-review.md)。
最终45/45 Debug（69.77秒、0跳过）、3/3 Release通过；Editor/Player/托管Debug及所需Release目标构建成功。
正式共享材质Scene包与包内Shader实际运行通过，独立Player12秒运行/正常关闭/包哈希不变。
源预算内省去堆维护后1024源CPU重选P50约0.256ms、P95为0.2619–0.2771ms，仍未达0.25ms建议值。
用户尚未提供A/B视觉反馈，不计为人工验收通过；完整工业场景性能与未支持功能明确保留。
以下为历史阶段记录，其“未接C#”等范围声明不覆盖后续批次。

## Point/Spot Runtime脚本接线（2026-10-29）

GameObjectHandle组件引用及Native/Managed ABI8接入原MutationQueue、Property Registry和派生通知。
组件/Scope失效、角度队列读写、no-change、Play隔离与真实Player托管路径具备针对性测试。
当前记录与编译示例见 [局部光Runtime接线](local-lighting-script.md)；本阶段不另要求手动测试，不计阴影或最终性能收尾完成。
33/33相关Debug CTest通过（65.19秒、0跳过），Editor/Player/托管及ManagedDistribution Debug构建成功。

## 聚光与局部光编辑入口（2026-10-29）

Spot接入Point已有值快照、裁剪/预算、同一帧槽上传和正式mesh Shader；两类合计最多32灯。
已有Hierarchy/Add Component/独立Drawer复用原命令和唯一EditSession，补全单位/边界/无阴影说明及选中范围Gizmo。
自动验证与集中手动验收A步骤见 [聚光记录](spot-lighting-implementation.md)，手动结果尚待用户反馈。
26/26相关Debug CTest通过（56.82秒、0跳过），Editor/Player Debug与头检查构建通过，真实Vulkan Validation错误0。
本批没有局部阴影、C#灯API或完整性能/发布运行验收。

## PointLight 前向实时照明（2026-10-29）

接入纯值世界光发布、运行姿态缓存patch、保守视锥裁剪与确定性有界选灯；
每视图/image持久UBO通过原共享mesh Shader覆盖Mesh及导入Model/Chunk，不增加逐灯场景提交。
Spot仍是数据阶段，无局部阴影、C#灯API或独立手动视觉验收。
本轮测试与构建结果、诊断入口和限制见 [Point前向照明](point-lighting-implementation.md)。

## 点光/聚光数据与命令闭环（2026-10-29）

新增两类组件及Hierarchy创建/Inspector属性，复用原命令、Revision、快照/Prefab与Play恢复。
内外角原子保存/撤销，有限值与范围统一校验，Active不复制；Player预检/加载白名单同步接入。
20/20相关CTest通过（42.71秒），Editor Debug和独立头检查通过。
真实照明与C#灯API未实现，构建/回归结果见 [数据阶段记录](local-lighting-data.md)，不要求本阶段手动验收。

## World Space Canvas 自动回归与性能收尾（2026-10-28）

现有 Overlay/World 共存，Text/Image/Button/InputField、二维编辑器与运行 Pointer/IME 投影接线已落地。
修复 World 局部布局失效范围过宽：仅改世界单位比例的32文字夹具，从33布局重算/32文字重排降为0/0；
Pivot/Pointer/不适用屏幕配置也不再重排，排序层仍更新，改单个叶控件只失效必要数据。
真实双 World pass 加 Overlay、两个在途槽位，warm后24帧 UI atlas/staging/upload 增量均0，Validation errors=0。
没有新增每 Canvas RT、DeviceWaitIdle、GPU同步读回或模型/Chunk/LOD调度变更；未证明耗时/FPS提升。

Editor/Player/托管 Debug、独立头检查通过；最终44/44相关CTest通过（41.23秒，0跳过）。
正式Player构建服务生成的包内World Shader/字体已实际用于GPU验证，原PlayerSceneSession/托管流程通过；
尚未运行独立Player窗口完成World Scene显示/输入组合验收，未把Overlay示例运行冒充该结果。
输入遮挡限显式Collider MVP；透明交错、交叉/嵌套Canvas、首用字体卡顿等边界见
[最终收尾记录](world-space-canvas-final-review.md)。集中手动A/B结果未收到，代码/自动检查收尾不等于人工通过。
不包含世界锚点标签、避让、曲面UI、VR、多点触控或完整Unity UI等价能力；本轮停止等待集中验收。

## InspectorPanel 接线与独立回归补齐（2026-10-23）

按最新审计基线继续，已有 Panel 的窗口/选择分流/Header/菜单/展示状态保持唯一实际路径。
Active/Layer 提交迁入已有 ObjectController，复用原命令；Name 继续共用现有改名协调与唯一 EditSession。
补齐隐藏 Scope/目标失效处理、组件/Prefab 失败取消标记传播、结构操作后按 ID 重读/结束本帧。
独立 Panel 测试新增真实 Prefab Revert 鼠标事件与子树替换、菜单禁用约束、隐藏失效与 Header Undo/Redo；
取消标记失败组合为受控事务测试，不冒充 UI Editor 跨面板拖动。
Debug/独立头检查成功，最终 78/78 相关 CTest（68.91 s）通过，无跳过，原截图基准未重录。
Layer.cpp/h 保持 5753/704，Panel.cpp/h 为 531/80；行数增加为失效保护，不是整体 Inspector 完成或性能收益。
Script 展示组装、资源 Picker 编排及四类宿主值意图的暂留归属/替换条件已记录，
正式 Vulkan Editor、跨面板/Gizmo/UI Editor、高 DPI/Preview 和生命周期组合等待人工测试。
接线及替换条件见 [Inspector 集成记录](inspector-integration-final.md#保留的接线和替换条件)；本批不扩大到 Play/关闭重构。

## Inspector 正式集成收尾（2026-10-23）

已删除最后的 legacy 回调、Behavior/Prefab/组件操作宿主实现及薄转发；Panel 自持展示/Picker 状态，
Drawer 与协调器不依赖 EditorLayer，原 Selection/命令/唯一事务及异步/GPU 生命周期不复制。
Debug、独立头检查通过，最终确认 77/77 相关 CTest 通过（67.74 s，无跳过），新增 13 检查点实际 ImGui 输入/截图和 Scene/历史联合回归。
Layer.cpp/h 6117/719 → 5753/704，include 70/75 → 67/74；本轮源码/测试/CMake 净 +170 行。
同条件单样本：无修改 6.888→5.505 s、Panel.cpp 14.325→15.178 s、Layer.h 37.133→59.342 s，重编译范围未变，不能声明编译提速。
Inspector 结构集成完成但正式 Vulkan Editor、高 DPI、跨面板拖放、Preview、生命周期组合待人工；长路径挤压按钮仍是已知展示限制。
整体 Layer.cpp 低于 3000 行完成线仍未达到，剩余 Scene/Game、UI Editor、Play/项目关闭等不在本批迁移。
详细模块代码量、全历史净增无法恢复的口径、证据与手动清单见 [集成收尾报告](inspector-integration-final.md)。本轮停止等待验收。

## Project Asset Inspector 分离（2026-10-23）

AssetInspectorPanel 独立 Material 编辑/Model/Texture 预览与展示状态；删除 Layer 四份旧资产函数及相机/绑定/路径状态，
移除 preview/material/hide_preview legacy 回调。原 Project 服务保存/改名/Modified/Moved 事件与 Scene 材质同步保留，
资产保存不进入 Scene Undo；组件资源替换继续原命令。预览服务与 GPU 生命周期仍属原应用/渲染层。
Layer.cpp/h 6346/734 → 6117/719，include 71/76 → 70/75；不是整体 Inspector 拆分完成。
SenTwinEditor Debug、独立头检查及相关测试目标构建通过；最终 75/75 CTest（61.81 s）通过，无跳过。
Texture/Model 真 GPU Validation 各 0 条验证错误；各 2 条 loader/environment 错误单独保留。
正式 GPU Inspector 预览、DPI/鼠标/自动文件改名及项目切换组合待用户验收，
边界、日志与手动清单见 [Asset Inspector 记录](asset-inspector-extraction.md)。

## Script Inspector Drawer（2026-10-23）

独立类型化属性、脚本选择、编译/运行/Missing/等待 Stop 与错误定位展示；Panel 自持 Picker，
原 ScriptSnapshot 属性命令、AddComponentCommand 与唯一 EditSession 协调，不迁移编译或程序集生命周期。
删除 Layer 的 Script 绘制/事务/attach 算法及 Before/PropertyId/changed/目标副本，
外部脚本拖入也复用同一协调器；隐藏时仍刷新 Manifest 并拒绝旧 Generation/Scope 请求。
Layer.cpp/h 6725/770 → 6346/734，直接 include 保持 71/76；不是整个 Inspector 或 EditorLayer 拆分完成。
SenTwinEditor Debug/独立头检查与相关目标构建通过；最终 **65/65 CTest 通过（47.84 s），无跳过**。
自动与人工边界、构建记录及脚本/UI/Physics 联合清单见 [Script Drawer 记录](script-inspector-extraction.md)。
正式桌面、真实外部 C# 编译/Play/Stop 和跨面板生命周期组合仍待用户人工验收。本批不继续其他迁移。

## 五类 UI Inspector Drawer（2026-10-23）

接续中断任务，独立 Canvas/Rect/Image/Text/Button 绘制，删除 Layer 旧实现/声明/legacy 分支与通用资源 Picker helper。
32 普通属性和 Texture/Font 引用继续原命令、布局通知与唯一 EditSession；Picker 状态归 Panel，无纹理/字体/GPU 所有权迁移。
保留控件/ID/格式和 Play 规则；Font 按钮按本次要求补接原 Project 载荷/Font 命令，未新增控件或加载系统。
Button 事件/计数仍归宿主，C# 回调仍未连接。UI Editor 鼠标拖动/缩放与资源异步生命周期未搬迁。
Layer.cpp/h 7112/788 → 6725/770，include 75/76 → 71/76，整体拆分未完成。
Debug Editor、独立头检查及相关测试构建通过，**55/55 CTest 通过（34.95 s），无跳过**。
原 9 项 Runtime UI/UI Editor 回归通过；新增属性/资源/会话/布局/实际 ImGui 控件检查通过。
正式 UI Editor 鼠标联动、跨窗口拖放、真实字体/图片/GPU 显示及切换关闭组合仍待人工，
详见 [UI Drawer 记录](ui-drawer-extraction.md)。本批停止等待验收。

## Rigidbody / Collider 独立 Drawer（2026-10-22）

迁移当前 Box/Sphere Collider 各 7 项、Rigidbody 14 项，Panel 原生绘制，删除 Layer 旧实现/声明/分支。
复用 Registry、ComponentPropertyCommand、原通知与唯一 EditSession；公开 Drawer 接口不传播物理组件或后端实现头。
控件 ID、单位/范围/默认值、Layer Header、只读 Sleeping、Edit/Play 锁定与组件约束保留，未新增物理能力。
Layer.cpp/h 7266/794 → 7112/788，include 75/76 不变；宿主仍保留可视化/生命周期，不宣称整体拆分完成。
Debug Editor/独立头检查通过，相关 **45/45 CTest 通过（35.82 s），无跳过**。
新增测试覆盖 28 属性事务、真实 ImGui 拖动/Combo/输入、保存重开和真实 PhysicsSceneBridge 描述；
正式 Editor 物理线框、DPI 及切换关闭组合仍待用户人工验收。见 [物理 Drawer 记录](physics-drawer-extraction.md)。

## Model / MeshRenderer Drawer 与资源绑定协调（2026-10-22）

两种 Drawer 已独立，Panel 持有资源 Picker 并直接绘制，删除 Layer 对应旧实现/声明/转发分支。
无状态 InspectorResourceController 通过稳定 ID/Scope、原三类引用命令和唯一编辑会话协调替换/清除；
保留 Artifact UUID、Project/Scene Generation、Missing fallback 和原异步生命周期，未调整模型/GPU 算法。
引用变更后重读展示快照，不保留跨命令 runtime 指针；Picker 确认按当前 UUID/路径重新校验。
原 Mesh Picker 不存在，本批未新增；内联 Material 参数保留既有非事务语义，不宣称新增属性历史。
Layer.cpp/h 7622/800 → 7266/794 行，include 76/76 → 75/76；不是整个 Inspector 或总拆分完成。
Debug Editor、独立首 include 检查和相关测试构建成功，最终 **42/42 CTest 通过（35.49 s），无跳过**。
初次三个缺失测试 EXE 已补建并全部重跑，失败/未运行日志保留。
真实 ImGui headless Panel Picker/绑定/Clear/Undo/失效检查通过；正式桌面跨窗口拖放、DPI、
真实模型加载和切换关闭组合仍待用户验收。详见 [Model/Mesh 记录](model-mesh-drawer-extraction.md)。本批停止。

## Transform Drawer 与唯一 EditSession（2026-10-22）

Panel 原生调用 Transform Drawer，无状态 InspectorEditController 统一协调 Inspector/Gizmo，
保留原 TransformCommand、通知、Euler/Local/World 及唯一会话/历史。删除 Layer 原绘制、
控件处理、Reset、Gizmo commit 和两套 Transform 事务缓存。
Layer.cpp/h 7972/826 → 7622/800 行，不代表整个 Inspector 或总拆分计划完成。
Debug Editor/独立头检查构建成功，最终 **37/37 CTest 通过（30.84 s）**。
首次新测试因夹具漏加 Transform 触发空 optional 断言，已修复并完整重跑，无跳过。
真实 ImGui headless 控件及真实 Scene/命令/World/Bounds/Proxy 测试通过；
正式桌面/Gizmo鼠标/DPI/切换关闭人工项待用户验收，见 [Transform 记录](inspector-transform-extraction.md)。
本批停止，不继续其他组件迁移。

## Camera / DirectionalLight Drawer 与编辑协调（2026-10-22）

已独立原 Camera 3 项、DirectionalLight 8 项属性的控件，Panel 不再将这两个组件转发回宿主。
Drawer 只接快照与稳定 ID，返回编辑值操作；无状态协调器借用原会话/命令，经 Registry 校验、
预览/提交/取消，通知继续原 Scene/渲染/阴影路径。其他泛型属性入口委托同一协调器，避免双实现；
Script Snapshot/Transform 专属编辑和其他复杂 Drawer 仍暂留宿主，未宣称 Inspector 整体完成。
补齐名称/Transform/Script 的 descriptor 身份检查，避免共同 source tag 误认新属性会话。
Debug Editor、三份 Drawer/协调器独立头检查及属性 Registry 测试构建通过，相关 **36/36 CTest 通过（31.25 s）**，无跳过。
新增 ImGui FOV 拖动/数字输入 Enter、颜色拖动、分辨率 Combo、一次历史/Undo、非法输入回滚和生命周期失效回归通过。
Layer.cpp/h 当前 7972/826 行；未达到整个计划低于 3000 行的完成线，不声明性能提升。
正式 Editor/DPI/阴影画面及切换关闭人工项尚未验收，范围和日志见 [Drawer 记录](camera-light-drawer-extraction.md)。

## InspectorPanel 第一批提取（2026-10-22）

已接续完成窗口/选择分流/Header、组件排列/通用标题/折叠、Add/Remove 菜单 UI 与展示状态归属。
Name/Active/组件操作复用原命令，ModelNode 仍只读，增删值请求在宿主安全点重校验后提交。
隐藏时失效检查和事务收尾继续；额外防止折叠 Inspector 提交 Hierarchy 共用来源的改名。
复杂 Component Drawer、Prefab/材质/预览/Script 业务和单一编辑事务协调仍留宿主，
临时同步接线有明确能力和逐项删除条件，不是整个 Inspector 拆分完成。
当前 Layer.cpp/h 8180/836 行，Panel.cpp/h 308/93 行；未达到整体拆分完成线。
Debug Editor、独立头检查和相关测试构建成功；33/33 CTest 通过（30.77 s），无失败/跳过。
新增 headless Inspector 控件测试不等于正式桌面/高 DPI/跨面板人工验收，后者尚未执行。
后续范围及集中手验见 [Inspector 集成记录](inspector-integration-final.md)。

## Hierarchy 独立及依赖治理最终复核（2026-10-22）

本阶段结构结论为“Hierarchy 独立及依赖治理完成”；整体 EditorLayer 拆分未完成。
EditorLayer.cpp 实质拆分基线 9785 → 8426 行（-13.89%），h 975 → 856 行，h 直接 include 73 → 75。
Panel/Controller 共 1758 行；本轮生产净修改 0，固定八生产文件阶段净增 316 行。
完整阶段总净增量缺少可靠全文件基线，明确不以 Git HEAD 或局部净值冒充。
单 Editor Debug 暖缓存串行：无修改 5.97 s、Panel.cpp 单 TU 20.06 s、Layer.h 三 TU 37.65 s；
未把恢复构建、首次测试构建或不同实现文件计时混算成收益。
Debug Editor、独立头检查及相关测试构建通过，26/26 CTest 通过（37.31 s），无跳过。
实际 Panel 窗口截图 23 检查点通过，额外三次重复 18.62/18.71/18.92 s，超容差像素均为 0；
差异/失败证据负向自检通过，未更新基线或加入遮罩。完整 Vulkan Editor/OS 输入、高 DPI、大模型、
跨面板拖入和 Play/切换/关闭人工项仍待验收，不将 Panel 夹具的结果冒充这些项目已通过。
完整证据、自动 UI 结果和人工未验收清单见 [最终复核报告](hierarchy-split-final-review.md)。

整个拆分完成线仍为 EditorLayer.cpp 低于 3000 行。下一轮 Inspector 依次处理 Header、
Component Drawer、唯一编辑事务协调；Scene/Game、Prefab、Play/关闭按各自真实依赖另行评估。
本轮不继续迁移，不自动保存测试操作或执行用户拒绝的真实资产删除/Reimport。

## Hierarchy 自动 UI 回归（2026-10-22）

新增原生 GLFW + 既有 ImGui OpenGL3 测试宿主，截图包含真实 HierarchyPanel；事件走 ImGui 输入队列，
完整行鼠标路径已实际覆盖换父、上下插入、取消和多选失败回滚，不使用伪造 payload 或直接提交命令代替。
固定独立项目、1000×720 / 1× DPI / Inter 14px / Theme / Dock / 初始选择展开；无真实 Session 读写或测试操作自动保存。
23 个图像/几何/Scene/Selection/命令/Revision 检查点，三次默认比较全部通过且超容差像素为 0；
比较器负向自检保存 600 像素差异并由 Hierarchy 保护阈值正确拒绝。相关 CTest 18/18、Debug Editor 构建通过。
不等于正式 Editor Vulkan / OS 输入、高 DPI 或大模型 UI 验收；范围及运行方法见 hierarchy-ui-regression.md。

## EditorLayer 编译边界（2026-10-22）

已切断 EditorLayer.h 经 ImGuiLayer.h 向应用/渲染后端传播；
值成员/命令基类保留完整依赖，worker 状态与实现专用头移回 cpp。
独立包含编译与 Debug Editor 构建通过；同条件头文件注释改动从 6 TU / 80.21 秒变为
3 TU / 34.24 秒（单次暖缓存，非稳定收益比例）。直接 include 73 → 75，未以减少数量掩盖隐式依赖。
详细保留理由、相关回归最终结果和未做的真实 UI 验收见 editor-header-dependencies.md。
最终 Debug Editor/独立包含编译通过，相关 CTest 16/16 通过（15.91 秒）。
部分首次测试目标构建约 744 秒，不与 Editor 增量构建收益混算。

## Hierarchy 正式集成收尾（2026-10-21）

10 月 22 日补查修正：实际补上 restore_play_selection 的 Reveal 通知（上一轮仅在删除恢复处接入）。
SenTwinEditor Debug 再构建成功，11/11 相关 CTest 再次通过；真实 Play/Stop 仍未手动验收。

已删除 EditorLayer 的 11 个迁移后薄转发/旧声明，所有入口使用同一 HierarchyController。
补齐拖放取消、源删除/Scope 失效和关闭待操作清理，Stop 恢复选择后请求一次 Reveal。
独立 Scene/命令测试不链接或间接 include EditorLayer；SenTwinEditor Debug 构建与相关 11/11 CTest 通过。
本轮 Layer.cpp/.h 为 8388/864 行（共 -89）；生产代码 -51、测试 +92，净 +41 行（含 10 月 22 日补查），不代表性能提升。
暖缓存无修改构建 5.13 秒，包含 Layer.h 实际改动的 6 TU 构建 71.58 秒，Panel 单 TU 15.65 秒，
不是同改动 A/B。完整依据及人工清单见 [Hierarchy 最终复核](hierarchy-split-final-review.md)。
未做本轮真实桌面/大型模型/Play 切换组合验收，不自动保存测试场景或执行用户拒绝的资产操作。

## 独立 HierarchyPanel（2026-10-21）

已迁移完整窗口/行/搜索/菜单/重命名/拖放展示及全部对应展示状态，Layer 不再保存展开、过滤、
滚动和源节点观察集合。Panel 借用当前服务，操作仍走 HierarchyController 和原命令；
Session schema/ImGui ID 不变，模型与源节点权限不变。共享资产请求在同帧由宿主消费，Model commit 点不变。
Debug 构建及新增完整 headless Panel 回归通过；独立窗口验证见 [Hierarchy 自动 UI 回归](hierarchy-ui-regression.md)。
真实 UI、大模型、DPI 和完整拖放组合未验收；原每帧列表/搜索重建问题未优化。

## HierarchyController（2026-10-21）

已实质迁移选择/锚点、对象剪贴板、共用名称编辑、创建/删除/复制粘贴、单/批量拖动决策和提交，
以及 Project Model/Prefab 的现有实例创建协调；旧入口已接同一 Controller，无第二套 Selection/Undo。
SenTwinEditor Debug 构建及 9 项相关 CTest 通过，含新增真实 Scene+现有命令的 Controller 测试。
本节为 Controller 阶段记录，后续 Panel 绘制/观察状态迁移见上；生命周期/Project 资源集成仍在宿主。
没有真实 UI 验收或性能收益结论。
职责见 [EditorLayer 职责总览](editor-layer-responsibilities.md)。请在独立项目手动检查选择、名称编辑、拖动和 Undo；
真实资产删除/Reimport 仍须单独许可，不自动执行。

## Editor 窗口品牌（2026-10-19）

窗口标题改为 SenTwin，左上角/任务栏图标使用用户图片生成的多尺寸 application.ico，
由 Windows 资源直接嵌入；不改 SenTwinEditor.exe 文件名、内部 API 或项目格式。
Hub 左侧继续使用原 Logo，新 PNG 仅用于独立启动窗。Editor/Hub Debug 构建通过，
ICO 七种尺寸与资源路径校验通过；实际桌面图标刷新效果待用户重启验收。

## Hub 启动过渡与 Editor 首帧交接（2026-10-19）

Windows 过渡现已改为独立无边框启动窗，按主屏工作区居中，不再跟随 Hub 移动。
按用户后续要求，仅启动窗读取本次新 Logo，Hub 左侧恢复原 Logo；新增安装/包校验规则。实机已检查正常启动、
新 Logo、独立窗口和移动 Hub 后启动窗不随动；5 项相关测试及 Debug Hub 包布局通过。

Hub 显示真实阶段与居中转圈提示（不显示进度条或耗时），通过独立 token/ProjectUuid/PID
状态通道等待首帧；内部计时仍用于超时和日志。
Editor 隐藏初始化，成功呈现后显示并发出 Ready；失败、提前退出及 180 秒超时分别处理。
进程创建成功不等于启动完成，不把 GPU/C# 加载搬进 Hub，不等待全部异步模型驻留。
直接启动 Editor 保持原行为。独立项目实机已观察过渡页、Editor 显示、过渡关闭、关闭
Hub 后 Editor 保持运行。一次自动化强制回切触发 GLFW 原生异常，未声称修复；
完整边界、测试与未验收项见 [启动交接](hub-editor-startup.md)。
补测修复快速退出丢失最后错误的竞态；真实失败弹窗已显示具体原因并可关闭。
最终正常启动约 1.46 秒就绪（仅小项目单次数据），未出现额外控制台；8 项相关 CTest
再次通过。真实 180 秒超时、打包版和多 DPI 仍未验收。

## Scene 背景、默认停靠与调速提示（2026-10-19）

读取用户正常退出时保存的 Session，并按实际打开窗口记录默认停靠结构和比例：
右侧 Inspector 通高，左上 Hierarchy/Scene，左下 Project/Console。已有 Session 优先，
Window → Reset Layout 可主动恢复新默认，不修改 Scene。
Scene 使用独立编辑器天空配色分支，缩窄地平线灰雾、调整下半部与网格对比；
Game/Player 保留原天空。右键+滚轮调速时显示基于初始 2.5 单位/秒的倍率，沿用输入路由。
实现与验收范围见 [视觉规格](editor-visual-spec.md)。不是 Unity 像素级复刻；
真实右键滚轮及不同 DPI 的交互待用户验收。

## Project 搜索、缩略图和多选删除（2026-10-19）

接通右上当前目录名称搜索、右下 16～128 尺寸滑条和紧凑列表、Ctrl+滚轮、固定锚点
Ctrl/Shift 多选、文件区 Ctrl+A、统一批量删除确认及后台顺序恢复式删除。
目录树和文件区有区分表面及可拖动边界；不修改 Scene/Undo，不新增完整 Unity 资产数据库能力。
实机已检查搜索、滑条、分隔拖动、全选、右键保留多选和删除取消，实际修改键鼠标/滚轮
及确认后的整条 UI 删除流程待用户验收。规则和清单见 [Project 文件区](project-browser.md)。

## 用户自制编辑器图标接入（2026-10-19）

用户提供 44 张 PNG，原字节及校验记录保存在 assets/editor/icons/custom。
接入 Project 类型回退图标、Hierarchy 模型/相机/灯光/UI、变换工具及 Inspector 组件标题；
保留真实资产缩略图、按钮回调、布局命中和缺图矢量回退。不读取桌面或 Infernux 路径。
不支持的音频、Capsule/Mesh Collider、蒙皮/精灵渲染及动画组件不增加虚假入口。
通用控件、手形平移和无既有 billboard 槽的图片保留未接入状态。
独立固定图集避免中文字体在帧内重排导致 UV 失效；由既有 ImGui Vulkan 后端管理。
完整对应、未接入资源和来源记录见[图标清单](../assets/editor/icons/custom/README.md)。

## Hierarchy 最终验收状态（2026-10-19）

当前不能判整体验收通过。21 项相关 CTest 已重建并通过，含批量移动回滚及真实 Scene 磁盘顺序测试；
最终 Debug 构建已成功；独立 90 对象场景实际完成单对象换父、移根、同级插入及 Undo/Redo，
日志确认世界误差 0、对象数量不变、每次拖动一条历史。两个项目新程序启动/退出均开启 Validation，
未发现 Validation 错误。多选长拖尚未实机验收；sx1 副本实际已换为 689 节点模型，不能代替 sx1 测试。
该模型只读源 Inspector 和双击聚焦已确认，但工具拖动未形成提交，保留人工复测疑点。
已发现扁平列表仍每帧重建、搜索仍重复计算，性能复用要求尚未达标；本轮未扩展缓存架构。
小场景指定 571 样本窗口 CPU P50/P95/Max 为 0.6250/0.7321/1.3811ms，88 逻辑行只绘制 36 行，
但重建 571 次、复用 0。完整 13 项状态、统计口径、限制和手动清单见 [Hierarchy 最终验收](hierarchy-final-acceptance.md)。

## Hierarchy 选择与基础操作（2026-10-18）

复用 EditorSelection 完善范围锚点、多选右键目标、方向导航、输入焦点隔离和 Scene 事件定位。
删除/剪切沿用组合命令，未支持的多选操作明确禁用；源节点保持只读。
Debug 和 14 项相关 CTest 通过。真实面板已确认单击及重命名取消；组合键及其他实机项目
尚未全部验收，详见[选择规则和验收清单](hierarchy-selection.md)。不继续扩展拖动。

## Hierarchy 显示整理（2026-10-18）

新增 Scene 标题和统一行样式，区分普通对象、模型实例及只读源节点；源根显示为“源层级”，
不改变实际模型结构。展开箭头不再改变源节点选择，模型默认折叠；只读节点不暴露 owner 编辑入口。
展开/滚动仅保存到 Editor Session，继续使用可见行裁剪。Debug、相关 CTest 与独立 AK117
实际面板检查结果及未验证项见[显示规则与验收](hierarchy-presentation.md)。本轮不扩展源节点编辑或拖动。

## Project 模型拖放统一（2026-10-17）

Project → Scene / Hierarchy 已统一创建 Model GameObject，支持落点标记、根对象、
子对象和同级插入反馈，沿用 CreateGameObjectCommand 与异步实例生命周期。
拖动载荷改为项目/Scene Generation 和 Model Artifact UUID；Inspector 保留模型替换语义。
Scene 放置目前复用 Bounds Picking，不是精确三角面贴合。
SenTwinEditor Debug 构建成功，10 项相关 CTest 通过。
真实鼠标拖放与大模型性能仍待人工验收，详见 [操作及边界](model-project-drag-drop.md)。

2026-10-18 已修复普通 AssetRegistry 不包含 FBX/OBJ 导致所有拖动失败的问题，
改用 PersistentArtifactRegistry 与模型预览一致的身份映射。Debug 构建和 6 项相关
CTest 通过；独立 AK117 副本实际拖入 Scene、Hierarchy 空白及对象内部均成功，模型显示正常。
其余组合及大模型性能仍待验收。

## Editor 统一菜单与选择器（2026-10-17）

添加组件、Model、Material、UI Texture、Font 和 C# Script 已接入共用搜索式选择器，
提供分类、搜索、禁用原因、路径区分、键盘确认和取消、工作区边界约束；确认仍走
原有命令系统，并重新校验当前项目、Scene、目标对象和资源身份。普通右键菜单沿用
已有子菜单机制及统一主题，非模态菜单失焦关闭，模态确认保留；弹窗阻止底层 Scene/Game 输入。

Debug 构建与 8 项相关 CTest 通过。独立项目实测了搜索、Esc、Enter 添加一次组件，
查看材质列表及同名路径；未保存 Scene。方向键真实手感、其余类型完整绑定及
Undo/Redo、项目切换、Game 输入隔离仍交由用户验收，详见 [验收步骤与限制](editor-popup-and-picker.md)。

## Editor 视觉表面层级（2026-10-16）

参照用户提供的 Unity 2022.3 截图，将应用底板、面板、标签、工具栏、输入框、浮动菜单统一到 `EditorTheme` 中的中性灰阶；Project、Hierarchy 和 Console 统一使用蓝色选中语义，组件标题保持中性灰。字体、窗口 ID、Dock 布局及 Scene/Game 渲染路径不变。颜色针对现有 sRGB Vulkan UI 输出集中转换，未修改模型或 Runtime UI Shader。

SenTwinEditor Debug 构建和主题、Console、Project 状态、资源网格共 4 项 CTest 通过。独立测试项目已在 100% DPI、1920×1009 Swapchain 下启动，并查看真实窗口；本次启动日志未发现 Validation Error / VUID。多 DPI 控件测试是无窗口几何测试，不等于真实显示验收。菜单、Inspector 属性、Play/Stop、拖动停靠及其他 DPI 的完整人工验收仍待用户确认。详见 [视觉规格](editor-visual-spec.md)。

## C# 自动刷新闭环（2026-10-16）

编译反馈已收敛到底部统一状态区，错误计数切换 Console，编译诊断可打开对应源码；显示 Play 检查与手动重试提示，不自动排队运行。相关 9 项 CTest 与 Debug 构建通过，底部状态、Console/源码跳转和修复恢复已用独立测试项目真实验证。详情见 [编译反馈 UI](script-auto-refresh.md#编译反馈-ui)。

外部脚本保存后台检测、增量资产事件、防抖编译、隔离 Generation 输出、源码/DLL 哈希校验、Play 前异步门禁和停止后应用已接入。Debug 构建与选定 10 项 CTest 通过；独立 Editor 已验证 AAA→BBB、Play 中等待 Stop、语法错误拒绝 Play 和修复恢复。外部写入采用文件工具模拟，VS/Rider 按钮操作等未人工验证项见 [验收记录](script-auto-refresh.md)。

## Script 创建与挂载体验（2026-10-15）

创建前命名、同目录生成匹配类名、Add Component 按编译类型搜索、Hierarchy/Inspector 脚本拖入、明确未绑定/编译状态及稳定 UUID 绑定已接入。保留单 ScriptComponent 限制；既有源码改名不自动进行类重构。验证范围与人工验收步骤见 [script-creation-workflow.md](script-creation-workflow.md)。

## Project 右键文件与文件夹工作流

补齐打开、资源管理器定位、相对/绝对路径复制、文件夹重命名、文件/文件夹剪切移动和删除确认。
树形目录菜单在 TreePop 后统一打开，避免展开目录的 ImGui ID 作用域冲突。
文件夹/非模型文件删除先移到当前项目 Library/DeletedAssets；不属于 Scene Undo。
目录内模型保持 UUID，更新元数据及 Registry，并沿用运行时解绑与 GPU 延迟退休。
明确未实现资产复制时的新 UUID 重映射和批量操作，不显示假能力。
说明与验收边界见 [Project 右键菜单](project-context-menu.md)。

## Project自定义目录与模型拖入

新增创建文件夹、按当前Project目录导入模型，以及外部模型文件落点排队。
保留原ModelImportJob事务、UUID、Registry提交、项目内模型拖移与Prefab拖放。
目录不是资产，不生成目录UUID；旧调用未指定目标时仍兼容Assets/models。
使用边界、测试与尚需真实UI验收的项目见
[Project目录与导入工作流](project-folder-import-workflow.md)。

## Project文件夹/文件图标与中文模型名称

Project网格使用原创矢量黄色文件夹与折角文件图标，取代Folder、[File]等缩略图区文字占位。
图标颜色集中在EditorTheme，不读取Windows Shell或Infernux图片，不新增GPU纹理缓存。
已有Texture/Material/Model真实预览仍优先显示；失败状态以警示点和Tooltip保留。
原单个Selectable继续拥有选择、双击、右键与拖拽，不增加重叠按钮。
已测试100/125/150/200%图标几何边界、非法尺寸与目录缓存，真实UI外观待用户确认。

中文模型修复：Model Container sourcePath显式UTF-8写入/解码，拖入Scene的对象名称、
模型选择列表和FBM目录保持中文；不更改Artifact格式版本或UUID。
中文FBX名称/路径、Container/Meta/Registry事务往返相关2项CTest已通过。
未自动重新导入用户的地形1029；原失败文件需用户在新版中Reimport后再拖入。

## 2026-10-15模型显示后查看：最终验收进行记录

本轮不新增算法，已复核前六步边界并完成Editor Debug构建，相关18项及补充4项CTest
共22/22通过。建立独立ProjectUuid的sx1验收副本，不覆盖原Demo。
Release构建、实际配置与UI覆盖状态见[最终验收记录](model-viewing-final-acceptance.md)。
不得把约3 FPS称为流畅，也不得把Debug Validation开销当作Release性能结论。

## 2026-10-15第六步：镜头/对象变化最小优化

确认Transform/Bounds已有局部更新，不为低耗时阶段另建缓存。
已消除Visibility单次候选内逐LOD重复Chunk驻留校验，增加实际重算计数。
SenTwinEditor Debug构建及16项相关CTest通过；真实sx1已加载并开启Validation。
静止模型World/Bounds与Proxy Chunk Bounds重算为0，仍保留13625节点dirty扫描。
本轮与历史双视口窗口不等条件，不宣称固定帧率或等条件性能提升。
实测、剩余瓶颈与未验证UI项见[第六步记录](model-motion-local-update.md)。

## 2026-10-15第五步构建与实测收尾

5A/5B最终Editor Debug构建已完成；5C只改预算需求索引稳定排序，不改预算决策。
相关12项CTest通过。真实sx1加载、删除、Undo与一次正常GPU关闭已检查。
Key稳定约8.7～10ms，驻留约80～89ms，预算部分窗口35→24ms；完整帧仍约290～305ms，
后续还出现427～432ms波动，不宣称固定收益或流畅。Scene内容变化、GPU历史重建及
系统负载差异限制A/B归因。当前用户接管镜头测试，专项未验证项和最新数据见
[第五步收尾](model-step-five-acceptance.md)。

## Visibility Key 材料签名复用

实际旧诊断版后台Trace确认Key约74.7ms。已实现ModelInstance不可变材料表签名按
绑定版本复用，并将Key的Scene总Generation替换为提取作用域/候选身份，保留
逐Chunk Residency/Range检查和逐帧Hi-Z。代码与自动测试不代表真实收益。
最终完整Debug构建已通过，真实模型加载、删除/Undo已补做；剩余专项UI验收仍需明确区分。
见[Visibility Key记录](model-visibility-key-optimization.md)。

## Residency / GPU Range 检查优化

已加入驻留细分诊断，实际sx1后台Trace发现页面重复查询与分配记录重复查找。
已实现单次实时Range身份校验、单次记录查找和PageId数值位置索引；不缓存有效性，
不改变上传和退休机制。最终Debug构建、实际模型加载/删除/Undo及GPU收尾已补做，
具体计时与未验证项见第五步收尾，不把历史不同条件数据当严格完整帧收益。
见[驻留检查记录](model-residency-range-optimization.md)。

## 2026-10-14 Demand/LOD 命中后重复工作优化

现有工作集原地复用、GpuMesh弱引用、几何值/历史权重分离、索引排序，以及同轮
Residency快照复用已实现。Debug构建及10/10相关CTest通过。真实sx1静止双视口：
Demand总P50 443.652→179.545ms，完整帧630.332→363.907ms，Draw1716/命令5917不变。
Visibility仍约76ms，主要是命中判断的全资源Key准备，未以关闭剔除等方式跳过。
用户已移动镜头，候选复制和引用重建均0，但Visibility/批次准备导致移动仍明显卡顿。
删除/Undo、GPU收尾和最终版本补充验证见
[Demand/LOD优化记录](model-demand-lod-optimization.md)。未宣称达到30/60FPS。

## 2026-10-14 IndexedFallback 重复绑定优化

只延后 collection 的无 Draw 绑定，并局部复用最终 Indexed 页 Buffer；Meshlet、
DirectFallback、Legacy 与实例 Buffer 保留完整提交状态，Indexed 显式恢复实例
PushConstant。Debug 构建与8/8相关CTest通过，真实sx1双视口/Validation/正常关闭完成。
相同静止观察条件：PipelineBufferBind P50 98.179→2.871ms，完整帧725.428→632.634ms；
模型 Draw 1716、间接命令5917保持不变，引用重建0。完整帧P95仍波动，低帧率未解决。
真实GPU全路径强制覆盖、Release和移动轨迹对照未做，不把策略单测等同画面验证。
详细计数、测试条件和剩余瓶颈见[命令记录诊断](model-command-record-diagnostics.md)。
未继续实施材质缓存、Transform/Bounds、Demand/LOD或可见性优化。

## 2026-10-14 Command Record拆解（未优化算法）

Debug构建、6/6相关CTest和真实sx1静止/用户移动采样完成。静止的旧CommandRecord
约244ms主要来自Pipeline/Buffer绑定约126ms、提交遍历约64ms；新增独占子计时后
父阶段约3ms是时间归类变化，不是性能优化。移动造成批次布局失效时，材质句柄解析
约211ms、额外批次准备约123ms。引用集合重建仍为0，References约0.07–0.10ms。
最终版本补计轻量Descriptor touch和Cull实例复制；详见
[命令记录诊断](model-command-record-diagnostics.md)。未执行Release/关闭Validation对照，
诊断阶段未实施后续优化；其后绑定延后已完成（见上节），材质解析复用和Fallback分组缓存仍未实施。

## 2026-10-14 资源引用按变化更新

Debug Editor 构建及 6/6 相关 CTest 通过。真实 sx1 双视口静止窗口 References（含
InFlight）P50 从历史258.452ms降至0.0882ms，集合重建0/复用14（7帧）；完整帧仍
826.368ms，尚未解决低帧率。新旧尺寸一致但未留存旧相机矩阵，不能当作严格轨迹 A/B。
详情、剩余瓶颈与未验证项见 [引用维护记录](model-reference-maintenance.md)。

## 2026-10-14 sx1 显示后完整帧定位（未改算法）

- 增加默认关闭的完整宿主帧计时与缓存计数，5 秒限频 Trace，固定采样容量，
  独占嵌套扣除及未归属残差；SenTwinEditor Debug 构建成功，相关 CTest 6/6 通过。
- 实际启动 Demo，sx1 完整取景 Render Ready，RTX 3060 Laptop/Debug/Validation。
  静止双视口窗口 P50 1129.991 ms；Chunk Demand/LOD 478.498 ms、引用含 InFlight
  258.452 ms、Command Record 剩余 251.984 ms、Visibility 77.242 ms。
  缓存仍全部命中，Bounds 约 3.374 ms、CPU Fence 等待约 0.104 ms。
- 经用户确认删除实例后，清理完成空场景 256 样本 P50 13.033 ms/P95 14.841 ms。
  删除事件所在帧仍约 2063 ms；Undo 保持 ID、恢复 Render Ready，但 GPU 缓存恢复
  仍慢。未保存测试 Scene，磁盘 Scene 修改时间保持 2026-10-13 17:20:14。
- 仅 Scene 的就绪短窗口 P50 1129.625 ms；因窗口宽度改变，不当作严格等尺寸 A/B。
  相机只采集取景动画移动帧，连续自由导航仍未验证；低 FPS 窗口仅 5 帧，
  P95 等于 Max，不能替代长时间统计或 Release 基准。
- 排序和完整阶段 P50/P95/Max、日志位置、开关说明见
  [完整帧诊断记录](model-frame-diagnostics.md)。下一步优先减少命中后仍执行的
  Demand、引用集合和剩余命令准备工作，本步未声称修复 1 FPS。

## 2026-10-13 sx1 场景加载与 Chunk 恢复

- 最近日志确认导入事务完成，但缓存重放模型未完成 GPU 就绪；约 900 ms/帧，
  模型 Draw 为 0。Chunk 调度对每个候选线性查询整个预算数组，恢复又硬限 8 个/帧。
- 预算决策建立 Key→Index 哈希索引，保留原排序/决策；缓存恢复改用数量 256、
  字节 32 MiB、CPU 分配入队约 2 ms 的三重预算，实际传输仍由现有上传队列限额。
  单次分配不可抢占，允许一个超大任务推进，完整覆盖和延迟退休规则不变。
- SenTwinEditor Debug 构建成功，相关 CTest 6/6 通过；新增 7193 项查找、移动/复制、
  缺失 Key、数量/时间/字节预算与超大任务推进测试。测试计划构建及两组查找
  47.137 ms，模拟小任务准入 29 帧；并非真实 GPU 或用户模型首帧数据。
- 未重新导入用户 sx1，也未进行真实 GPU/鼠标验收；185.15 秒完整导入仍属待优化。
  分阶段基线与后续顺序见[大模型性能计划](model-import-performance-plan.md)。

## 2026-10-13 模型场景启动与删除后空场景维护

- Demo 历史日志显示启动期间重复扫描 2175 个 Artifact，两次深度依赖修复各约
  19 秒，均发生在 ImGui 首帧之前。启动允许复用有效持久依赖索引，Scene 加载
  不再重复刷新已初始化的 Registry；手动 Refresh 仍执行完整修复。
- 删除后 Active Model Demand 和模型 Draw 已归零，但残留 7161 个 Warm Mesh
  引用每帧重新组织。现在按 GPU Cache 成员 Generation 更新 Warm 引用，未变化
  的引用不重复移除/插入；按引用类别遍历，避免空 Instance 查询扫描全部 Warm 项。
- 不同步清空 GPU Cache，不改变模型绘制、LOD、Chunk 或延迟退休规则。
- SenTwinEditor Debug 构建成功；ModelArtifact、ModelInstance、
  ModelRuntimeResourceReference、ModelDeleteLifecycle 四项 CTest 4/4 通过。
- 对实际 Demo 项目只读检测：2175 个 Artifact，依赖重建 0 次，修复阶段
  2626.13 ms。7161 个 Warm 引用的 120 次空运行引用保留操作为 0.521 ms。
  这些不是完整编辑器启动时间或完整帧耗时；真实窗口体验尚未手动验收。
- 缺失、损坏或过期索引仍需修复；首次导入后的模型在场渲染卡顿不属于本次
  已验证的修复范围。请使用新 build/Debug/SenTwinEditor.exe，旧安装版本不会自动更新。

## 2026-10-12 Hub 原生标题栏跟随主题

- 移除强制浅色 Windows 标题栏策略；启动与切换深浅主题时同步原生标题栏。
- Windows 11 使用 HubTheme 的背景、文字和边框颜色，旧系统按支持能力回退。
- 保留系统装饰、关闭/最大化/最小化按钮、拖动和 Resize；不做无边框自绘窗口。
- 新增真实原生窗口 DWM 属性测试；可见窗口的失焦、拖动及不同 DPI 外观仍需手测。
- SenTwinHub Debug 构建成功，相关 CTest 4/4 通过；原生测试实际执行，确认
  深色→浅色→深色的 DWM 属性及系统窗口样式，非跳过或仅模拟。

## 2026-10-09 Hub 中性显示名称

- Hub 窗口、侧栏、关于页、中英文文案、文件选择标题及启动错误提示移除
  SenTwin 品牌文字，显示名称统一为 Hub，编辑器称为 Editor/编辑器。
- 不修改 SenTwinHub.exe/SenTwinEditor.exe 产品文件名、包识别协议、用户数据目录、
  安装 Registry 或内部 API 名称，避免已有项目与安装记录失效。
- Hub Debug 构建成功，相关 CTest 7/7 通过；新增中英文文本目录无 SenTwin/SENTWIN
  品牌字符串回归检查。真实窗口外观仍待用户确认。

## 2026-10-09 Hub 页面与配色调整

- 正式导航只保留 Projects、Installs、Settings；Discussion 页面入口及绘制已移除。
- HubTheme 改为中性深灰/蓝色强调，浅色主题对应白灰/蓝色；危险操作保留红色。
  配色为 Unity 风格参考，不复制品牌资源，也不声明像素一致。
- 项目创建/打开、安装、卸载和设置业务路径不变；本次不改变 Editor 主题。
- SenTwinHub Debug 构建成功，主题、导航和控件 CTest 3/3 通过，覆盖中英文、
  深浅主题与 100%～200% 逻辑 DPI；真实桌面外观仍待用户重新打开 Hub 验收。

## 2026-10-09 Runtime UI 旋转闭环

- SenTwinEditor 与 SenTwinPlayer Debug 构建成功；本步重新构建并执行的
  11 项相关 CTest 全部通过（包含真实 GPU Validation 测试）。
- 原实现缺少完整旋转语义，本次补齐 UIRect 角度、父子变换、四角、
  多边形裁剪、命中、Vulkan Image/纹理/文字与编辑器只读预览。
- Scene/Prefab 缺角度字段默认 0°，复制与 Snapshot 保留角度，Inspector
  角度使用属性命令 Undo/Redo。Game View 与 Player 使用同一运行时绘制路径。
- 真实 GPU 回读验证三种绘制各 0°/90°/37° 共九项通过，同步 Validation
  错误为零；两条 Steam Layer JSON 缺失为环境 Loader 诊断。
- 未添加旋转手柄，旋转元素的原轴对齐鼠标移动/缩放暂时禁用。
  编辑器真实交互与发布 Player 外观未手动验证，不能以 GPU 测试替代。
- 手动步骤及性能限制见 [旋转验收说明](runtime-ui-rotation.md)。

## 2026-10-09 UI Editor 多 Canvas 工作区

- SenTwinEditor Debug 构建成功，相关 CTest 19/19 通过；真实鼠标操作尚未验收。
- 同时显示多个有效 Canvas 的标题、参考尺寸、边界和已有 UI 内容；下拉选择、
  标题点击与 Hierarchy 选择确定当前 Canvas。Fit 当前和 Fit 全部均已接入。
- 标题拖动只更新项目 Editor Session 的观察位置，不改变 GameObject Transform、
  Canvas Sort Order、UI Rect、Scene Dirty 或 Undo。重叠绘制与命中按 Sort Order/ID。
- 静止时复用 Canvas 列表、UI 内容快照及每 Canvas 绘制缓存；离屏 Canvas/控件
  跳过绘制和纹理预览查询。内容改变后仍会重新提取 UI 快照，不宣称节点级增量。
- 测试覆盖两个 Canvas、排序/重叠、切换、Fit All、负工作区位置、拖动边界不跳变、
  Session JSON 往返与旧会话兼容、Scene/Project 切换和失效 Canvas ID 清理。
- 手动待验收：创建两个不同尺寸/Sort Order 的 Canvas；Fit 全部后拖动标题，确认
  Game View UI 位置和 Scene Dirty 不变；交叉选中两侧 UI；保存 Scene、关闭重开
  确认位置恢复；切换 Scene/项目，确认不出现旧 Canvas。

## 2026-10-09 UI Editor 吸附、辅助线与键盘微调

- SenTwinEditor Debug 构建成功，相关 CTest 19/19 通过；真实操作待用户验收。
- 网格/对齐独立开关，网格大小 1～256（默认 8）；Alt 临时关闭并在工具栏提示。
  父 Rect 与有效同级 Rect 提供边缘和中心参考；屏幕容差按 DPI/Zoom 换算。
- 移动和 Resize 复用纯设计坐标吸附，Resize 不移动固定对边；辅助线只在编辑
  手势期间显示，不保存到 Scene、不进入 Game View 或 Player。
- 聚焦且无文本输入/弹窗/冲突修饰键时方向键 1、Shift+方向键 10；按键重复
  属性命令合并，同次持续按键一次 Undo，松键/失焦/换对象断开合并。
- 自动测试覆盖父级/兄弟边缘中心、Zoom 容差、网格/Alt、固定边、输入策略和
  连续微调 Undo/Redo；实际鼠标、键盘和不同 DPI 手感仍需用户手动验收。

## 2026-10-09 UI Editor 创建工作流

- SenTwinEditor Debug 构建成功；相关 CTest 19/19 通过。真实 UI 交互尚未验收。
- 工具栏“创建”和画布右键提供 Canvas、Image、Text、Button、Empty UI Object；
  无 Canvas 时有明确创建入口。Canvas 是普通 Scene 根对象，控件使用当前 Canvas
  或同 Canvas 的选中有效 UI 父级；点击位置/可见中心转换复用 Runtime Rect 公式。
- 复用 CreateGameObjectCommand，创建后选择并展开 Hierarchy 路径；Button 保留
  默认 Text 子对象。删除/副本/复制粘贴沿用 Scene 命令和 Hierarchy 剪贴板，
  UI Editor 聚焦且没有文本输入/弹窗时支持 Delete、Ctrl+D/C/V。
- 自动测试覆盖创建位置、失效作用域/父级、稳定 ID、组件与子树复制、删除恢复、
  Scene 保存重开及 Missing Font/Texture UUID；真实右键菜单和键盘鼠标尚未验证。
- 手动：创建 Canvas，在画布右键创建 Button；确认 Text 子对象、Hierarchy 路径
  展开与 Inspector 同步；Undo/Redo 后 ID/父级保持，保存重开后 Button 仍在。

## 2026-10-09 UI Editor 尺寸手柄

- SenTwinEditor Debug 构建成功，相关 CTest 16/16 通过；真实鼠标手动验收未执行。
- 四角、四边中点八个可见手柄和边框命中，EditorTheme 管理 DPI 尺寸；
  固定对边、按 Pivot/拉伸 Anchor 调整 Size Delta 与 Anchored Position。
- 两属性合成一次 EditSession/Undo，失败或 Escape/失焦/删除/切换/Resize
  安全取消。Text 只复用现有文本区域、换行与裁剪，无新的 ResizeMode。
- 仅 UI Editor Overlay；没有修改 Runtime UI、Game View、Player 绘制。
  未实现旋转、锁定宽高比或吸附；真实鼠标手动验收未执行。

## 2026-10-09 UI Editor UIRect 拖动

- SenTwinEditor Debug 构建成功，相关 CTest 16/16 通过；真实鼠标手动验收未执行。
- 左键拖动更新 Anchored Position，复用 ComponentPropertyCommand 与共享
  EditorEditSession；PreviewUpdate 走 Scene 属性通知，释放只提交一条 Undo。
- 屏幕位移除以 Zoom 和共享 Canvas Scale；嵌套 Parent、Anchor、Pivot 不改动。
  Escape、失焦、删除/禁用、Scene/Project 切换或 Resize/观察变换改变安全取消。
- 无变化拖动不新增历史，Space+左键/中键保持观察平移；仅 Edit 允许持久拖动。
- 真实 Image/Text 鼠标拖动和三方面板/Game View 同步尚未手动验证。

## 2026-10-09 UI Editor 可视化选择

- SenTwinEditor Debug 构建成功，相关 CTest 13/13 通过；真实 UI 手动验收未执行。
- 点击 Image/Text/Button 视觉区域按共享绘制顺序选最上层有效 GameObjectId；
  与 Hierarchy、Inspector 共用 EditorSelection，并绘制裁剪后的选框。
- Hierarchy 新选择 UI 对象自动聚焦所属 Canvas；空白只清除 GameObject 选择，
  不清除 Project 资产选择。按钮文字子对象选中 Text 自身，不触发 Runtime Click。
- 编辑器隐藏/失活节点及其子树、透明/禁用视觉、删除和旧作用域安全排除；
  Space+左键/中键仍用于观察平移。未实现控件拖动、调整尺寸。
- 自动回归覆盖重叠/嵌套/裁剪、Canvas 隔离、文字身份、选择跟随、删除和作用域；
  真实 UI 三方选择同步仍待用户手动验证，不能以自动测试代替。

## 2026-10-09 UI Editor 工作区导航

- SenTwinEditor Debug 构建成功，相关 CTest 13/13 通过；未执行真实编辑器鼠标验收。
- 新增鼠标中心滚轮缩放（5%～200%）、中键和 Space+左键平移、Fit Canvas、100%。
- 观察坐标层复用原预览输出，不修改 Rect/Scene/Dirty/Undo；Resize/DPI 后保留
  可见画布。暂不跨重启保存 Zoom/Pan，Canvas/Scene/Project 切换重置。
- InputRouter 明确隔离工作区和 Runtime；文本编辑、失焦及已有 Scene/Game
  捕获时不开始导航。真实鼠标手感与 Play 下隔离仍待用户手动验收。

## 2026-10-08 UI Editor 只读设计预览

- SenTwinEditor Debug 构建成功，相关 CTest 12/12 通过（含新增
  SenTwinUIEditorPreviewTests）；真实 UI Editor/Game View 截图对照尚未验证。
- 所选 Canvas 按 Reference Resolution 显示，工作区中性背景、边界明确。
- Image/Text/Button 使用 Runtime 布局、父链裁剪、层级顺序及视觉适配器；
  字形位置与换行共用 Runtime 实现，中文及 Missing Font 回退使用现有字体核心。
- Image UUID 复用 AssetPreviewService 的完成 Handle 和安全占位，字体文件后台
  读取，Scene/Project/Generation 变化拒绝旧结果。未改动 Game/Player UI Pass。
- 只读：不支持控件点击、拖动、缩放。纹理为 512 档预览，文字缩小抗锯齿可能
  与 GPU Runtime UI 不同。UI Editor 与 Game View 的真实位置/外观对照仍需用户
  手动测试，不能以单元测试代替。

## 2026-10-08 Scene/Game Resize 修复

- 移除 Scene/Game 125ms 停止拖动防抖，下一安全帧直接应用最新有效尺寸。
- 过渡图片等比例居中；尺寸请求与图片/输入 Rect 分离，避免过渡拉伸与坐标漂移。
- 分辨率变化复用 Hi-Z Compute Pipeline；保留 Frame Fence 安全等待，移除其后的
  重复全设备等待；Resize 创建日志改为 Trace。
- SenTwinEditor Debug 构建成功，11 项相关 CTest 通过。新增连续 120 帧尺寸变化、
  隐藏/零尺寸/恢复、图片宽高比例和偏移测试。
- 真实 UI 拖动与本轮 GPU Validation 尚未验证。手动检查 Scene/Game 分隔条连续
  拖动、重新 Dock、Picking/Gizmo、Game UI 点击、隐藏恢复；重负载 Fence 等待仍存在。

新建资产采用 `.scene`、`.prefab`、`.input`、`.mat` 等中性名称；旧 `n` 前缀扩展名仅作读取兼容。详见[资产命名规范](asset-naming.md)。

本轮命名收敛完成 SenTwinEditor Debug 构建和 **11 项相关 CTest**（含 Managed）验证，覆盖
Registry、Prefab、Input Action、资产编辑、Artifact 事务、项目隔离、Player 预检/依赖/数据构建与启动 Scene。
15 个本地资产文档迁移后 UUID 和持久数据保持不变，无重复 UUID；未跟踪的开发 Prefab 与旧 Registry
原件备份到 `.codex-temp/asset-naming-backup-20261008`。新 Player 包使用规范扩展名，保留原文件内容。
本轮未进行原生保存窗口的实际点击验证。

## 2026-10-08 Build Settings + SenTwinPlayer MVP 最终回归

完整 Debug/Release 构建和两配置各 **159/159 CTest** 通过，包含 BuildSettings、Player 构建服务、
依赖/包校验、Managed、Prefab、Input、Physics、阴影、Runtime UI 与 Editor Play
相关测试。Debug/Release 的 SenTwinEditor 和 SenTwinPlayer 目标构建通过；
Release 便携 Player 样包及其 ZIP 解压目录各通过 221 个 Manifest 文件校验。
用当前 Debug Player 从非项目工作目录加载带 Camera/Cube/Canvas/Button/Text
的开发样包，在真实窗口看到 Cube 和 UI，Khronos Validation 已启用；
关闭返回 0，日志记录 7,764 帧、模型 7,764 次、UI 69,876 次绘制及
`Active=0 Retired=0 ExternalReferences=0`。简单 Release ZIP 样包也从无关
工作目录启动、最大化/最小化恢复并正常关闭；它没有 Camera，不能用于
模型/UI 视觉验收。
另用当前 Debug Player 的相同图形样包运行一次 Validation：最大化、最小化
恢复后继续绘制，退出码 0；过滤的 stdout/stderr 未捕获 VUID 或
Validation Error。拖拽 Resize、失焦输入及长时间 GPU 压力仍未验证。
直接以 `--project` 打开 `build` 内中文空格路径的测试项目，真实点击
Play → Pause → Step → Stop 后正常关闭。首次关闭暴露 ProjectPanel 在
ProjectLifecycle 释放 C# 编译服务后解引用旧指针的访问冲突；改为使用关闭前
缓存的任务视图后重测退出码 0。该样例是测试项目副本，不能替代 Hub 创建项目。

这不是完整人工验收：本机 Hub 新建项目被“没有可用版本”阻挡；真实项目的
Build/Build & Run/Cancel、中文空格路径、两 Scene 启动选择、复杂资产与脚本、
失焦/拖拽 Resize、复杂场景的 Editor Play/Stop、跨项目切换、异机启动均需用户实测。
自动测试覆盖相应数据/服务路径，不能代替这些 UI 与发布环境检查。
Release 测试源此前在 `NDEBUG` 下把 `assert(...)` 内的 fixture 初始化一并跳过，
导致测试异常/挂起；现仅对 `tests/` C++ 源保留 Release 断言，产品目标未改。
详见 [打包与最终验收](packaging.md)。

## 2026-10-07 Build Settings 按钮接入

Build、Build & Run、Cancel Build 已连接后台 `PlayerBuildService`，显示阶段、进度、耗时和错误；Background Tasks 与 Console 收摘要，Trace 留路径详情。只有本次 Project/Generation 匹配、未取消且全部文件通过校验并原子发布时，Build & Run 才启动新的 SenTwinPlayer。项目切换和 Editor 关闭会取消旧请求。相关构建测试通过；系统目录选择器及真实 Editor 按钮点击/Player 启动仍待人工验收。

## 2026-10-07 独立 Player 场景渲染阶段

Scene 模式已接通包内 UUID Scene/Artifact 索引、现有 Vulkan 模型路径、阴影、
Runtime UI Canvas/Image/Text/Button 与无 ImGui 的 Swapchain 呈现。开发测试包中
含 Camera、Directional Light、Cube、Canvas/Button/Text，Khronos Validation
启动并安全退出；130 帧记录 ModelDrawCalls=130、UiDrawCalls=1170，未见 VUID。
相关 Player/Input/UI/Texture 等 CTest 18/18 通过；SenTwinPlayer 与 SenTwinEditor
Debug 构建成功。
旧 v1 Model Artifact 被明确拒绝并提示 Reimport；现行格式工业 Model Artifact
在隐藏窗口完成 164.6 MiB GPU 上传，并记录 8274 次模型 Draw、3195 次 UI Draw；
退出码 0，未见 VUID 或页池残留。真实画面、UI 点击、Resize/最小化恢复及正式
分发包桌面操作仍需人工验证，不能用隐藏窗口统计代替视觉验收。
另用包内 113 MiB `.texture` Artifact 验证 Runtime UIImage 的 UUID 解析与 GPU
上传：Source=false、Artifact=true、TextureGpuEntries=7（含 6 个默认纹理），
上传队列归零，退出码 0；这证明纹理资源就绪，不代替肉眼检查最终像素。

## 2026-10-07 Player 输入与 Behavior/Physics 接入

Player 窗口由 InputSystem 单点驱动 GLFW 与 Runtime-only 路由，加载包内项目
Input Action；补齐独立 Session Generation、Pause/Resume/单步、固定步 Mutation
提交和输入边沿消费、运行时对象创建/删除网关及退出解锁。不修改 Editor
输入/Play 调用路径，不建立 Undo 或用于 Stop 恢复的 Scene Snapshot。

Player/Editor Debug 构建成功，相关 CTest **29/29** 通过，包括真实包内私有 .NET、
实际项目 C# 编译、生命周期、异常隔离、删除、Jolt 重力和碰撞。
已有单 Cube 测试包的真实窗口启动/WM_CLOSE 冒烟退出码 0，Khronos Validation
启用，没有捕获到 VUID/Validation Error。该窗口包无 C# 和输入资产，不能代替
脚本输入的真实桌面手测。Alt-Tab、鼠标锁定/恢复和用户包手测尚未完成。
此段记录输入宿主阶段；当前模型和 UI 绘制状态见本文顶部。详见 [Player Runtime 输入](player-runtime-input.md)。

## 2026-10-07 Player 单 Scene 生命周期

新增 `Scene` Manifest、只读 `Data/AssetIndex.json`、UUID Startup Scene 候选加载和
PlayerSceneSession。Input/Physics/Behavior、可选已发布 C# Host 与 UI Session/Layout
进入独立运行循环；日志使用 LocalAppData，不创建或保存 Editor 项目目录。
Player/Editor Debug 构建成功，Player 相关 CTest 7/7 通过。
此段记录单 Scene 生命周期阶段；当前独立绘制状态见本文顶部。真实画面和游戏程序集
手动验收仍未完成。详见 [生命周期说明](player-scene-lifecycle.md)。

## 2026-10-06 Runtime UI MVP 收敛检查

当前已接入 Canvas/Rect/Image/Text/Button 的 Scene 与组件快照、Hierarchy/
Inspector 命令入口、Game View Overlay、Pointer/Keyboard Button Click，以及
C# 稳定对象引用订阅和 Runtime 修改；Stop 使用原 Authoring Snapshot 恢复。
相关纯值/Scene/Command/Managed 测试覆盖了布局、命中、Click、组件约束、
快照和桥接。此次修正了 ComponentDescriptorRegistry 测试仍按 14 个组件
计数的问题：UIButton 已是第 15 个登记项，并补了其依赖/重复约束断言。

Debug Editor 与全部测试目标已构建，全量 CTest 为 **144/144 通过**；
其中原先 HubApplicationTest 要求异步 TemplateScan 必定写日志，
与立即关闭存在竞态，已改为检查同步完成的 Startup 记录。
正式 Editor ZIP 构建及包布局校验通过，已核对 6 个 Runtime UI Shader
和 Inter/OFL 文件。真实编辑器已启动；Debug 日志确认启用
`VK_LAYER_KHRONOS_validation`，`SENTWIN_VALIDATE_UI_OVERLAY=1` 的独立
矩形探针记录 `Draws=1`，本次日志未检出 VUID。探针不覆盖真实 Texture、
Font Atlas、Button 与 GPU 退休竞态；验证进程退出码为 1，未拿到明确的
正常 Shutdown 记录，故不宣称 GPU Shutdown 完整通过。自动测试也不能代替用户
在 Game View 中亲自确认中文、纹理、Button、Pause/Step/Stop、重启、
Resize、删除/Reimport、Hub 项目及 GPU Shutdown 竞态。

包布局现在明确要求 6 个 Runtime UI Shader SPIR-V 和 Inter/OFL 文件；
资源目录由 EditorRuntimeContext 从安装根解析，不依赖源码工作目录。
但安装包未包含许可明确的 CJK 字体，Windows 会尝试系统黑体，跨平台
独立分发的中文回退尚未完成。可见项目字体首次加载仍可能阻塞渲染线程。
Layout/Text 局部缓存已存在，但 Renderer/输入路由依旧每帧采集 Scene UI，
海量静止控件的无全量遍历性能目标尚未达成，也无真实大场景帧率验收。
此处不增加 Scroll View、Input Field、World Space Canvas、动画或复杂布局。

## 2026-10-04 Physics MVP 最终收敛

基础物理包含独立 Play Session World、Box/Sphere Collider、Dynamic/Kinematic
Rigidbody、Static Collider、固定步、Pause/Step/Stop、Transform 写回和父子换算、
Collision/Trigger 派发、C# Rigidbody 与 Raycast/LayerMask，以及 Scene View
Physics Debug Overlay。Layer 属于 GameObject，随 Scene/Prefab/Duplicate 保存，
Inspector 修改走 Scene Undo/Redo。运行时物理不推进 Authoring Revision。
Sleeping Body 不重复写 Transform；Pose 写回只读取活跃 Dynamic Body；
Shape/关键配置变更才替换 Body。模型导入不会按 Chunk/Meshlet 自动生成 Collider。

验收记录：SenTwinEditor Debug、Release 构建均通过，136/136 项 CTest 通过，
SenTwin.ScriptTests Debug 通过。Release 分发目标生成
`SenTwinEditor-0.1.0-windows-x64.zip`，布局校验通过，并独立检查其中包含
Editor、私有 .NET Runtime、ScriptCore/ScriptHost、Shader、模板及 Jolt MIT 许可。
新增 1000 Static + 100 Dynamic Body 自动压力
测试，默认容量从 1024 调整到 2048 Body；此项仅证明创建、固定步与清理，
不能推断编辑器大场景的实际帧率。真实 Debug 编辑器中创建 Cube、添加 Box
Collider/Rigidbody 后，确认重力下落、Pause 按钮、Stop 恢复、Physics Debug
线框和组件 Undo/Redo；临时组件与 Cube 已撤销。Step 按钮可操作，但因 Cube
当时已离开视野，单步位移未视觉确认。启动日志启用
`VK_LAYER_KHRONOS_validation`；本次手测日志无 Vulkan VUID，已有用户项目的
C# Script 编译另有 3 条诊断，不能据此宣称该项目脚本物理回归通过。
诊断均来自项目 `Assets/Scripts/NewScript3.cs`：重复 `ScriptTypeId`、重复
`InputProbe2` 类型及重复 `Update`；本次未修改该用户脚本。
项目/Scene 切换、Script Reload、100/1000 对象真实 UI 性能、完整 GPU
Shutdown 竞态等人工场景仍为未验证，不由自动测试代替。

任何未执行的人工压力场景必须保持“未验证”，不能由单元测试推断 UI 帧率
或 Vulkan 无错误。尚无 Capsule/Mesh/Compound Collider、
PhysicsMaterial Asset、Joint、CharacterController、Vehicle、Cloth、Ragdoll、
ShapeCast/Overlap、RaycastAll、完整 Collision Matrix、网络确定性物理和完整
Unity Physics 等价能力。

## 2026-09-17 启动后无法编辑：Scope 初始化顺序修复

根因不是默认进入 Play：Renderer 原先在 ImGui 初始化之前绑定 Scene，而 ImGui
初始化调用 set_contexts 清空 SceneIdentity/Generation。后续 Activate/Transform 等
命令使用空 Scene Scope，返回 InternalError，历史进入危险失败保护；Play preflight
也报告 current Scene 无效。现在先初始化 UI/ProjectContext，再绑定 Authoring Scene。
不绕过 Play 编辑权限或命令栈失败保护。绑定 Trace 记录 PlayState、Scope 和有效性。

新增 SenTwinEditorStartupBindingOrderTests 检查真实应用初始化顺序；这是一项源码
集成契约检查，不冒充启动运行测试。命令栈、Transform Inspector、Play Identity、
Controller 和 Preflight 相关测试一并回归。

SenTwinEditor Debug 构建及 6 项相关 CTest 通过。真实空 smoke 项目启动 Trace 为
PlayState=Edit、scene-document:1、Generation=1、ScopeValid=true；Active 修改、
Undo、Redo 成功并正确切换标题 `*`。进入 Play 锁定编辑，Stop 事务恢复后仍使用
同一 Authoring Scope；Position X 输入 0→1 并按 Enter 保持新值，提交一条
Change Position，Undo 恢复 0 和干净 Revision，随后正常关闭。测试未保存 Scene。

## 2026-09-17 Asset Preview 最终生命周期验证

结论：真实链路、相关自动测试和基础 Editor/GPU Shutdown 已验证；完整手动
压力验收尚未全部完成。没有新增预览类别。补充上传入口状态保护、关闭 Trace
和生命周期测试，保留原有项目和 Scene 渲染体系。

| 功能 | 实现与真实证据 | 验收边界 |
| --- | --- | --- |
| Texture 缩略图 | CC.jpg Project 行显示真实图，Inspector 显示独立大图；实际共享上传完成 | UI 上传中删除未验证；真实 GPU 测试已模拟删除事件 |
| Material 缩略图 | Metal.mat、Red.mat 显示材质球；Metal Inspector 显示真实大球 | CPU PBR 近似；UI 更新中 Reimport 未验证 |
| Model 缩略图 | AK117 Project 图与大预览；真实离屏 26 Draw / 19,367 三角形 | 最低完整 LOD、v2 容器；工业模型压力验收未完成 |
| Inspector 大预览 | 本轮 Texture→Material→AK117→pk Preparing→Texture→AK117，图像身份一致 | 基础短序列通过；大量连续快速切换压力未验证 |
| Model 交互预览 | 前轮实际旋转/缩放/Reset/折叠通过；本轮滚轮真实重绘到 Generation 2 / Ticket 6 / 新 Handle | 多模型持续旋转压力未验证；本轮瞬时自动拖动未产生回调，不据此声称重测旋转通过 |
| GPU Shutdown | 启用 Validation 的 Editor 使用真实 Preview 后正常退出；GPU barrier Result=0，释放后 Tickets/Requests/PreviewOwners=0 | 正常关闭通过；上传/绘制恰好进行中关闭由 GPU 测试覆盖，UI 竞态压力未验证 |

自动验证：SenTwinEditor Debug 构建成功；全部 10 项 Preview CTest 与 Chunk Demand、
Runtime Reference、Meshlet Visibility、Directory Cache 共 14 项通过，无跳过。
真实 Khronos + synchronization validation：Texture 提交后删除/关闭不发布、Image
持有到 shared queue drain；Model 提交后删除拒绝发布、同项目重开拒绝旧 session、
last-use retirement 通过。Model 实测红/绿像素均 506、2 次 Indexed Draw，资源/同步
Validation errors=0。Texture errors=0。各 GPU fixture 的两个 Steam JSON loader
环境错误仍存在，不计作已修复。Texture 测试首轮因新夹具缺少必需 name 并访问
空结果而超时，已补 name/显式数量检查，最终完整重跑通过。

生命周期覆盖：Material 更新中 Reimport 拒绝旧 generation；Failed/Cancelled/Stale
不进入上传；旧 Handle 替换等 last-used frame 完成才解绑；LRU 容量/字节预算淘汰；
close 等待被阻塞 Worker 完成，禁止后续请求；项目切换/同 UUID 重开隔离均有自动
测试。真实 Vulkan fixture 的失效事件不是 UI 磁盘操作，不替代手动删除/Reimport。

真实 Editor 证据：`build/material-preview-smoke/Logs/SenTwinEditor-20260917-142826.log`，
Validation layer enabled；未发现 VUID/SYNC-Hazard/Validation Error。Model 离屏开始
前及重绘后正式 Scene 均为 3 Draw/frame、84 DrawBatch/Instance；GpuMesh refs=306、
ChunkUploads=0 保持不变，Preview 没有加入正式 Draw/Visibility/Demand。项目当时
已有两个 Scene 模型，不把正式需求错误宣称为零。没有进行 Scene 编辑或保存。

仍未手动验证：UI 上传中删除 Texture、Material Reimport、绘制中删除 Model；
ProjectA→ProjectB 切换、独立 Close Project 后重开；真实容量压力淘汰；大量资产
滚动/切换和工业大模型压力。原因是本轮未执行这些可变磁盘与跨项目 UI 场景，
不是因为自动测试已覆盖就视为完成。正常 Editor 关闭会走项目关闭清理，但不
等价于独立关闭/切换项目的验收。

仍未接通/已知限制：Texture Inspector 的尺寸/Mip/格式/颜色空间仍仅提示文字，
未绘制具体 metadata 数值，Normal 显示模式控件未接入；Model 纹理/Alpha parity、
完整 Scene CPU/GPU 几何 Cache 共享、精确材质反向依赖索引、Legacy 容器预览未
完成。动画/音频/Shader/Scene 缩略图、依赖图不在当前范围。当前不宣称生产级
Asset Browser。关闭会 join 正在读文件的 Worker，并使用既有全局 device-idle
屏障，不能描述为完全无等待 Shutdown。

## 2026-09-17 Inspector Model 鼠标交互

Model 大预览支持区域内左键拖动 Orbit、滚轮距离缩放与 Reset View。相机参数
仅属于 Inspector UI；模型选择变化恢复默认角度和距离比例，再按当前 Bounds
计算中心、距离和裁剪面。沿用 128/256/512 尺寸档位和直接 GPU 输出。
相机变化复用缓存的最低完整 LOD 数据，不重新读取模型、不读回图片；同帧
变化合并为最新 Generation。GPU 请求在 UI 输入之后消费，保证持续拖动可
绘制当前请求。隐藏/折叠暂停未提交绘制，旧提交安全退休，展开后按需恢复。
静止不持续重绘，操作不进入 Scene 历史或 Modified。真实 AK117 鼠标验证已
观察旋转、缩放及重置画面变化，静止/折叠 Draw 计数保持 6，Undo/Redo 为 0；
模型切换与工业大模型由用户继续验收。材质仍为近似因子，非正式 Shader parity。

## 2026-09-17 Inspector 真实资产大预览

Texture、Material、Model 资产 Inspector 使用对应 128/256/512 尺寸的独立 Key，
通过已验证的统一 Handle 解析接口显示真实图片，不放大 Project 64 像素缩略图。
请求采用 Inspector 优先级，GPU 消费也跨类型按优先级调度。折叠预览、面板
不可见、被裁剪或尺寸无效时停止新增请求；切换选择与尺寸不复用旧 UI 绑定。
Missing/Failed 显示明确警告及占位区域。GameObject Component Inspector、
Scene Revision、Undo/Redo 和绑定操作保持原路径。本阶段仅静态 Model 大预览，
不提供旋转交互；已移除未接通的 Orbit 和 Normal 显示模式占位控件。
选择/尺寸/隐藏/删除与跨类型优先级自动测试通过，三类真实大图待用户手动验收。

## 2026-09-17 Project Model 缩略图接通

已接通后台最低完整 LOD → 独立离屏真实 Draw → 实际 Fence 完成 → 身份校验
→ GPU Handle 发布 → Project 图片绘制。真实 AK117 UI 验证：26 Draw、19,367
Triangle，Published=true、ImageDraw=true，Active Model Demand 为 0。
12 项相关 CTest、Debug 构建和 Vulkan 资源/同步 Validation 验证通过。
删除中绘制、重复查询、缓存命中、新 Generation 和延迟退休已覆盖测试。
工业大模型待用户验收；超预算明确失败，不降级到全 LOD0 或残缺轮廓。
本步骤不增加 Inspector 交互，模型材质仅近似因子，不承诺贴图/透明裁剪一致。

## 2026-09-17 Model 离屏真实 Draw

预览渲染器对已准备的完整低 LOD Payload 记录独立 Pipeline/Descriptor、
Vertex/Index 和材质因子，实际 Indexed Draw；GPU 完成后才返回 Ready 或发布
到现有服务。真实 Vulkan 验收：2 Draw、2 Triangle、两个 Mesh 各 506 个着色
像素、Validation 资源/同步错误 0。退休按实际最后使用 serial 延迟。
项目级最低完整 LOD 读取适配器仍缺失，应用层尚未调度 Model GPU；不能宣称
导入模型已在 Project/Inspector 显示。当前默认/因子材质是近似不透明预览。

## 2026-09-16 Material 真实缩略图闭环

已有 CPU 材质球复用共享上传/发布/退休路径，真实 Debug Project 已显示红色和
金属材质缩略图。UUID 纹理解析不再是占位；支持 CpuMaterialAsset 的六种语义、
通道映射和缺失默认值。CPU 球是近似预览，不保证与 Scene Shader 一致。
默认 200ms debounce，拒绝旧 Generation；纹理依赖目前保守全纹理失效。
`.mat` 未新增不存在的 UUID 纹理槽；Model GPU 预览仍未接入。

## 2026-09-16 Texture Project 闭环修复

源 JPG 等纹理登记持久 UUID（`.meta`），Refresh 同步 Provider 来源快照。
未登记文件明确 Failed；有效上传发布后，原树形 Selectable 行内按比例绘图，
替换 `[T]`，不改变选择、拖拽和右键入口。已在 Debug 编辑器项目 444 中
实际看到 textures/CC.jpg 缩略图，并确认上传完成、发布和 ImageDraw Trace。
本次未接入 Material/Model GPU 预览，旧验收记录不代表 Texture 当前状态。

更新时间：2026-08-12

## 1. 当前结论

SenTwin 已经从基础 Vulkan 编辑器雏形推进到“组件化场景 + 项目资源闭环 + 自有模型 Artifact + 大模型运行时技术验证”阶段。

当前可以完成的主流程：

```text
创建/编辑 Material
→ 导入 FBX、OBJ、glTF 或 GLB
→ 生成 .meta 和 SenTwin Artifact
→ Project 拖入 Scene
→ Hierarchy 显示模型层级
→ Transform / Active 控制实例
→ 保存 Scene
→ 重启后通过 ModelRef 恢复
```

这仍然是工程化原型。Chunk Residency、LOD、Meshlet、Hi-Z、GPU 分页和纹理 Residency 已经有可运行代码与测试，但不能等同于经过大量项目验证的生产级方案。

## 2. 状态标记

- **已实现**：代码路径存在，能够运行或有自动化测试覆盖。
- **部分实现**：主流程存在，但仍需兼容性、性能或工具体验完善。
- **规划**：尚未形成完整可用链路。

## 3. 已实现功能

### 3.1 编辑器与场景

- Scene、Game、Hierarchy、Inspector、Project、Console 面板。
- Unity 风格顶部播放工具栏和 Scene 工具栏。
- Scene EditorCamera、右键飞行、滚轮、Q/鼠标中键平移和 F 聚焦。
- W/E/R Move、Rotate、Scale Gizmo。
- Local/World、Grid 和 View Gizmo。
- `GameObjectId`、`GameObject`、`ComponentType` 和 `GameObjectContainer`。
- Name、Active、Parent、Children、复制、删除和 Reparent。
- `TransformComponent` 的 Local/World Transform、父子传播、循环检测和保持世界坐标。
- `MeshRendererComponent`、`ModelComponent`、`CameraComponent`、`DirectionalLightComponent`。
- 基于 `GameObjectId` 的 `EditorSelection`。
- Hierarchy/Scene/Inspector 选中同步。
- Primitive 和导入模型使用统一 GameObject 身份。
- Scene 点击模型选择 Model GameObject。
- Model Active、Transform、复制和删除。
- `SceneRenderData` 统一提取 Mesh、Model、Camera 和 Directional Light 渲染数据。

### 3.2 Scene 保存与加载

- Scene v4 使用 GameObject + Components 格式。
- 保存 GameObjectId、Name、Active、父子关系、Transform 和资源引用。
- 保存 MeshRef、MaterialRef、ModelRef 和 Model Instance Transform。
- 兼容读取旧版 Scene，重新保存时写入 v4。
- Material 缺失时回退默认材质并记录 Missing Asset。
- Model 缺失时保留缺失状态并记录 Missing Model。
- Empty 项目无有效 Session 且没有 `.scene` 时打开不落盘的 `Untitled`，保留基础 Camera 和 Directional Light；首次保存要求用户选择当前项目 `Assets` 下的路径。
- Session 失效时会回退到 `Assets` 中已有 Scene；只有项目确实没有 Scene 时才创建内存 Untitled，启动不会覆盖已有文件。

### 3.3 Material 资源闭环

- `.mat` 独立资源格式。
- Project 右键创建 Material。
- 自动生成 UUID并保存到 `assets/materials/`。
- Project Refresh 后显示 Material。
- Inspector 编辑 Base Color、Metallic、Roughness 等基础属性。
- Material 从 Project 拖到 Scene 对象完成绑定。
- 多个对象共享同一 Material。
- Material 移动、重命名后 UUID 保持不变。
- Material 删除后缓存失效并回退默认材质。

### 3.4 Asset Registry

- UUID 与相对路径双向索引。
- 递归扫描项目 Material 资源。
- 启动和 Project Refresh 共用 Registry 刷新路径。
- 检测空 UUID、保留 UUID、重复 UUID 和重复路径。
- 对比刷新前后 Added、Modified、Moved、Removed。
- 资源移动、重命名和删除后刷新引用与缓存。

### 3.5 Model Import

- `IMeshImporter` 和 `AssimpMeshImporter`。
- `ModelImportService` 统一选择 Importer 和执行导入。
- Project 的 `Import Model...` 入口。
- 支持入口：FBX、OBJ、glTF、GLB。
- 保留模型节点父子层级、节点名称和局部 Transform。
- 读取 Vertex、Index、Normal、Tangent、UV0/UV1、Vertex Color。
- 读取 Mesh、SubMesh、Material、Texture 和骨骼权重；能够检测并统计动画数据。
- 三角化、法线/切线补全、重复顶点处理、包围盒和单位/坐标系转换。
- 导入模型可从 Project 拖入 Scene。

### 3.6 模型源文件生命周期

- 模型 `.meta`。
- Source UUID 和稳定 Artifact UUID。
- Source Hash、Import Settings Hash、Importer Version、Artifact Version 和依赖 Hash。
- 增量 Reimport；未变化时跳过。
- 导入事务：临时写入、验证、发布、Registry 更新。
- 模型移动/重命名同步 `.meta` 和纹理依赖目录。
- 外部删除检测与 SourceMissing。
- Reimport、Registry reconcile/repair/rebuild。
- Clean Unused Artifacts。
- 删除影响预览。
- 删除 Model Asset 后清理非共享 Artifact、运行实例和缓存引用。

### 3.7 Artifact Registry

- `.model`、`.mesh`、`.material`、`.texture`。
- `Library/ArtifactRegistry.registry` 持久化 Registry。
- Source 到 Artifact 的依赖图和反向依赖。
- Artifact Header、Content Hash、Format Version 和范围校验。
- `.mesh` 二进制 Section 与 Chunk Payload Range。
- 旧 Mesh Artifact 明确要求 Reimport。
- Registry 扫描、生命周期状态、修复和无用 Artifact 清理。

### 3.8 CPU/GPU Cache 与异步加载

- 线程安全 CPU ModelAsset/MeshAsset Cache。
- Cache Key：UUID + Artifact Version + Content Hash。
- Cache Hit/Miss、Load Count、Resident Bytes、Eviction Count 统计。
- `AssetLoadJob` / Ticket 异步读取和反序列化。
- 任务状态：Queued、Loading、ReadyToCommit、Completed、Failed、Cancelled。
- 结果提交前校验 UUID、Content Hash 和 Registry Generation。
- `GpuMeshCache` 共享同一模型的 GPU Mesh。
- Instance、Pending Upload、Renderer In-Flight 和 Warm Cache 引用跟踪。
- 删除最后一个实例后，Warm Cache 不进入每帧 Chunk/LOD/Meshlet/Hi-Z 候选。

### 3.9 GPU 上传与内存

- 少量大型 GPU Buffer 与 Range 引用。
- `GpuPageAllocator` 和 `VulkanBufferPagePool`。
- Vertex、Index、Meshlet、Indirect Page 类型。
- `StagingBufferPool` 分级、持久映射和复用。
- 批量 Buffer/Image Copy。
- Timeline Semaphore 优先、Fence 兼容。
- 每帧 16/32/64 MB 上传预算。
- Shutdown 停止接收任务、取消未提交任务、等待已提交 Ticket并按顺序释放资源。

### 3.10 Chunk、LOD、Meshlet 与 Hi-Z

- Chunk Residency 状态机。
- 单 Chunk Artifact Range 异步读取。
- Chunk 批量 GPU 上传。
- InitialCoverage 首次显示策略。
- Chunk Priority、视锥 Margin、快速移动预取和 Scene/Game View 需求并集。
- GPU Budget、冷却时间和加载/卸载滞回。
- meshoptimizer 索引/顶点优化和多级 LOD。
- 屏幕空间误差 LOD、Resident 后切换和 LOD 滞回。
- 每个 LOD 离线生成 Meshlet。
- CPU Meshlet 可见性和 Indexed Indirect Draw。
- Range/Bounds/Cone/Indirect 异常时回退普通 Indexed Draw。
- Scene/Game Hi-Z Depth Pyramid。
- 首帧、快速移动、窗口缩放、深度无效和场景变化时关闭遮挡剔除。
- Chunk、LOD、Meshlet、可见/剔除/提交和性能统计日志。

### 3.11 Texture 与 PBR 基础语义

- `TextureAsset` CPU 数据结构和 `.texture` Artifact。
- Base Color、Normal、Metallic、Roughness、Metallic/Roughness、Occlusion、Emissive 语义。
- Assimp 对 FBX、OBJ/MTL、glTF/GLB 的基础材质映射。
- 外部纹理依赖复制，覆盖普通目录和 `.fbm` 目录。
- TGA、PNG、JPG/JPEG、BMP、HDR 依赖识别。
- 中文路径 UTF-8 适配。
- 缺失纹理默认资源。
- Base Color/Emissive sRGB；Normal/Metallic/Roughness/Occlusion Linear。
- 未压缩 RGBA8 Mipmap 生成。
- UV0/UV1 和每纹理 UV Transform 基础路径。
- `TextureResidencyManager` 和 `VulkanTextureSystem`。
- 纹理异步 GPU 上传、默认纹理占位、GPU Cache、Descriptor 和生命周期。

### 3.12 Renderer 模块拆分

- `VulkanTextureSystem` 管理纹理需求、Residency、Descriptor 和回退。
- `VulkanVisibilitySystem` 管理 Active Demand、Chunk、LOD、Meshlet 和 Hi-Z 决策。
- `VulkanModelDrawPass` 管理模型批次、材质绑定、Instancing、Indexed/Indirect Draw 和模型绘制资源。
- `VulkanRenderer` 已删除迁移后的 Instance/Indirect/Occlusion 重复缓存和辅助函数。
- `VulkanRenderer` 当前边界是帧生命周期、Render Target、Pipeline/Render Pass 调度、Command Buffer 提交和 Present。

### 3.13 编辑器安装与用户项目分离

**已实现**

- `EditorRuntimeContext`：从编辑器安装位置解析 Editor Resources、Shader、Font、Icon、Theme、Built-in Resource 和 Template 路径；正式路径不依赖 Current Working Directory。
- `ProjectDescriptor`：定义 UTF-8 `.project`，包含项目身份、版本和 Assets/Library/Logs/Temp/ProjectSettings 目录配置。
- `ProjectContext`：为项目文件及全部项目目录提供规范化绝对路径，并已作为 Asset、Registry、Artifact、Scene、Import、项目日志与会话的路径来源。
- `ProjectSettingsService`：已提供 UTF-8、原子读写和损坏回退，保存默认 Scene、基础渲染选项、颜色空间、模型导入默认值与项目单位；文件只位于当前项目 `ProjectSettings/ProjectSettings.json`。默认 Scene 和模型导入默认值已接入现有流程，其余设置先作为持久化模型保留。
- `EditorSession` 已升级为 ProjectUuid 隔离的 v2 用户会话，记录当前/最近 Scene、Dock 面板布局、Scene Camera、GameObjectId 选择和 Project 面板目录。无效路径、对象已删除、目录越界或 ProjectUuid 不匹配时安全回退，临时 UI 状态不会进入 `.scene`。
- SenTwinEditor 已移除运行期 Current Working Directory 切换；Scene 打开/保存/Session/性能基线路径限制在当前 `AssetsRoot`，Shader、Hi-Z 和模型绘制 ShaderRoot 由 `EditorRuntimeContext` 显式传递，不再依赖全局 RuntimePaths。
- 开发构建只在启动边界保留 `SENTWIN_DEVELOPMENT_ROOT`、开发 ShaderRoot 和 legacy project fallback；剩余边界及正式安装行为记录在 `runtime-path-compatibility.md`。
- `ProjectLoader`：验证项目文件、格式版本、UUID、引擎版本、目录安全性和权限，并返回结构化 `ProjectLoadResult` / `ProjectLoadError`。
- `ProjectCreationService`：支持项目名称与 UUID 生成、Empty 模板、临时目录写入、加载验证和原子发布；不覆盖已有非空目录。
- `SenTwinHub` 已是独立可执行程序，提供首页、项目、安装和设置页，不初始化 VulkanRenderer、Scene、AssetManager 或项目 Artifact 系统。
- `HubRuntimeContext` 已移除 Hub 同目录单 Editor 假设，分别管理 HubInstallationRoot、HubResourcesRoot、EditorsRoot、Registry、Template Catalog 和开发 Editor Candidate。
- `HubUserDataContext` 已与 `EditorUserDataContext` 分离：HubSettings、InstalledEditors、RecentProjects 和 Hub Logs 位于 `%LOCALAPPDATA%/SenTwin/Hub`；Editor 设置、日志和 Session 位于 `%LOCALAPPDATA%/SenTwin/Editor`。
- `EditorManifest` / Loader 已实现，校验 EditorId、EditorVersion、Platform、Architecture、Executable、BuildType/Commit、MinimumHubVersion、资源目录和安装 Marker。
- `EditorInstallationRegistry` 已支持多 Editor 安装记录、ID/版本/路径去重查询、默认 Editor、原子保存和损坏配置回退；`EditorInstallationScanner` 可增量发现 EditorsRoot 中带 Manifest 的本地版本。
- Hub 安装页已由 Registry 数据驱动，可显示版本、平台、架构、路径、校验状态和默认版本，并支持 Locate Editor、重新校验、设置默认版本和 Remove Record。
- `EditorVersionResolver` 已按项目 EngineVersion 区分精确匹配、兼容匹配、版本缺失、安装缺失/损坏和不兼容；多个兼容候选时按确定性规则选择，不静默用默认 Editor 打开旧项目。
- 项目创建窗口已从有效本地 Editor 中选择 EngineVersion，并将其写入 `.project`；没有可用 Editor 时不允许创建。
- Distribution Package 已支持本地 `SenTwinEditor-<version>-windows-x64.zip`，校验 PackageManifest、EditorManifest、文件大小、SHA-256、Zip Slip 和符号链接逃逸。
- `EditorInstallationService` 已实现验证、临时解压、完整性检查、原子发布和 Registry 登记的事务式本地安装；失败或取消不留半安装版本。
- `EditorUninstallService` 已区分只移除记录与安全卸载文件；只能删除 EditorsRoot 内带 Marker 的受管安装，外部 Locate 版本不允许由 Hub 删除。
- Hub 与 Editor 已分别生成发布包，正式目录为 `Hub/` 和 `Editors/<version>/`；包布局验证排除源码、测试项目、Library、Logs、Temp 和构建缓存。
- `HubLocalizationCatalog` 已将 Hub 主页、项目页、安装页、设置页、创建项目、版本错误和任务状态收敛为 zh-CN/en-US TextId，语言切换写入 HubSettings。
- `ProjectTemplateCatalog`：Hub 已通过模板描述文件展示 Empty 模板并预检格式与内容安全；接口为后续数字孪生、基础三维和空白 Vulkan 模板预留，目前这些扩展模板尚未启用。
- `Open Existing Project`：Hub 支持选择明确的 `.project`，后台完成路径规范化和完整加载，成功后写入最近项目并启动 Editor；加载失败显示分类、路径和原因。
- `Locate Project`：失效卡片可重新定位 `.project`；UUID 一致才修复原路径，UUID 不一致会显示对比确认窗口，并允许作为独立新项目添加或取消。
- Hub 路径操作：项目卡片支持在资源管理器定位和复制规范化路径；操作前校验绝对路径、扩展名与文件存在性，失败显示结构化错误。
- Editor 启动：创建后打开、Open Existing 和最近项目双击统一通过 `EditorLaunchService` 启动 `SenTwinEditor --project <absolute path>`，支持中文与空格路径并返回结构化系统错误。
- Editor 进程状态：Hub 跟踪本次会话启动的 Editor PID 和运行状态；重复打开同一 Project 时显示 Focus Existing、Launch New、Cancel，关闭 Hub 不会终止 Editor。
- Engine 版本边界：项目版本与本地 Editor 完全一致时直接启动；仅 patch 不同或未声明版本时显示确认警告；major/minor 不同或版本格式非法时阻止启动并显示原因。
- Hub 后台任务模型：`HubTaskViewModel` / `HubTaskQueue` 已统一接入项目校验、项目创建、模板扫描和 Editor 启动状态；支持进度、耗时、错误、取消标记、主线程限额提交、完成记录限量保留及关闭收尾。
- Hub 错误体验：`HubErrorPresenter` 已统一 ProjectLoad、ProjectCreation、模板和 EditorLaunch 错误；主页只显示简洁且去重合并的错误卡片，并提供 Copy Details、Open Log 和关闭操作，详细诊断进入 Hub User Data 下的 Hub 日志。
- Hub 日志：已接入现有 spdlog 封装并按 Hub.Startup、TemplateScan、ProjectValidation、ProjectCreation、RecentProjects 和 EditorProcess 分类；日志只写入 `HubUserDataContext::logs_root`，不写入 Editor User Data 或项目 Logs，高频轮询不会进入该文件。
- 正式安装布局：Hub 包只发布 SenTwinHub、Hub 依赖和 Resources；Editor 包按版本发布 SenTwinEditor、EditorManifest、运行依赖、assets/editor、shaders 和 Templates。正式启动只使用 InstallationRoot，开发构建继续保留 DevelopmentRoot 注入。
- `EditorUserDataContext`：Windows 使用 `%LOCALAPPDATA%\SenTwin\Editor\` 保存 Editor 设置、Editor Logs 和按 ProjectUuid 隔离的 Session；最近项目不再存放于该目录。
- `RecentProjectsStore`：在 Hub User Data 内原子保存、去重、排序和恢复最近成功项目；损坏配置不会阻止显式 `--project` 启动。
- `EditorCommandLine`：支持 `--project`、`--project=<path>`、相对/空格/中文路径和 `--help`。
- 启动时在 Vulkan、AssetManager 和 Editor UI 之前确定 `ProjectContext`。项目选择顺序是显式命令行、最近成功项目、Debug 开发兼容项目。
- `EditorProjectLifecycle` 已接入正式 Editor 启动，统一维护 Unloaded、Loading、Loaded、Closing、Closed 和 Failed 状态；强制 ProjectLoader、项目日志、AssetManager、Asset Registry、Artifact Registry、Scene Session、Renderer 的真实初始化顺序，并在退出时包住现有 Renderer/GPU/后台任务/Scene/Asset 反向收尾及最后的日志关闭。加载失败、阶段乱序、初始化取消和正常关闭已有独立测试。
- 项目关闭已前移到最终状态 UI 之前：关闭期间禁用新 Import/Reimport 与运行时上传，取消未提交任务，drain 已提交 Timeline/Fence，保存 Session 后才释放 Scene、Cache、Asset/Registry 和 ProjectContext；项目日志保持到生命周期完成之后。
- View → Project Diagnostics 已提供项目只读诊断页，显示 ProjectName、ProjectUuid、项目文件及 Assets/Library/Logs/Temp/ProjectSettings、当前 Scene 和 Registry 健康状态；提供打开项目/日志目录、重建 Registry 和安全清理 Temp/未使用 Artifact 的入口，不允许修改 ProjectUuid。
- 已增加 ProjectLoader、ProjectCreationService、EditorUserDataContext、RecentProjectsStore、命令行、双项目隔离和完整启动流程测试。
- Hub 端到端工作流测试已覆盖首次空列表、最近项目恢复、中文项目创建、已有项目打开、路径失效与 Locate UUID 校验、损坏/不兼容项目、Editor 缺失、空格路径启动、重复启动和关闭时任务取消；测试完全使用临时目录和假 Editor 启动器，不访问真实 RecentProjectsStore，也不创建 Vulkan 窗口。
- Hub MVP 阶段验收已覆盖创建、添加、校验和打开项目，Editor 接收规范化绝对 `--project`，以及 Editor Installation、Editor User Data、ProjectA、ProjectB 之间的资源、Library、日志、Temp、ProjectSettings 和项目会话隔离。

三类目录的当前边界：

| 类别 | 保存内容 | 约束 |
| --- | --- | --- |
| Hub Installation | SenTwinHub、Hub Resources 和运行依赖 | 不保存 Editor 或项目数据 |
| Editor Installation | 按版本隔离的 Editor、Manifest、资源、Shader 和 Template | 正式环境不保存项目数据 |
| Hub User Data | HubSettings、InstalledEditors、RecentProjects 和 Hub Logs | 不进入 Editor 用户目录或项目目录 |
| Editor User Data | Editor 设置、日志和按 ProjectUuid 隔离的 Session | 不进入 Hub 用户目录或项目目录 |
| User Project | `.project`、Assets、Library、Logs、Temp、ProjectSettings | 项目间完全隔离 |

**开发兼容边界**

- 只有 Debug 构建在未指定项目且无法恢复最近项目时，才允许使用开发根目录兼容入口和临时 Current Working Directory 切换。
- 显式 `--project` 加载失败不会回退；Release/正式打包不会把 Editor Installation 当作 User Project。

**尚未实现**

- 网络 Editor 版本目录、下载、断点续传、在线更新、安装源签名与自动回滚。当前是本地多 Editor 版本管理 MVP，不是完整的在线 Editor Version Manager。
- 账号、授权、云项目/云同步、团队协作和远程服务。
- 插件市场、插件下载/安装、依赖解析和更新。

## 4. 部分实现与需要继续收敛的内容

### 4.1 Scene

- Camera/Directional Light 已组件化，但 Scene 内仍有少量兼容适配数据需要逐步收敛。
- `ModelInstance` 仍承担模型节点与运行时 GPU 绑定适配，不应误认为已经完成纯组件化运行时。
- 多 Scene 创建、切换、首次空项目 Untitled 和 Session 恢复已形成基础工作流；显式项目默认场景配置仍未实现。

### 4.2 Model Import

- 四种格式使用统一 Assimp 路径，但复杂材质、特殊 FBX 版本和不同 DCC 导出差异仍需固定资产集验证。
- FBX 外部贴图复制已有基础实现，仍需完善中文路径、同名贴图、源目录移动和更多 `.fbm` 布局的真实回归。
- 骨骼权重读取已有基础；`SkeletonAsset` 层级输出、`AnimationAsset` 转换、动画播放和 GPU Skinning 尚未实现。

### 4.3 Texture

- 纹理异步上传和 Residency 已接通，但大纹理压力、取消、场景快速切换和预算驱逐仍需长期验证。
- UV0/UV1 与纹理 UV Transform 已接通；任意多 UV Set 尚未实现。
- 当前不应把 PixelFormat 中的 BC 枚举描述为 BC 压缩已完成。

### 4.4 大模型运行时

- Chunk、LOD、Meshlet、Hi-Z 和 GPU 分页已经可运行，但仍是技术实现阶段。
- 需要固定模型、固定相机、固定分辨率和 Release 构建持续做性能基线。
- Hi-Z 在不同场景可能增加 Compute 与提交成本，必须以结果决定是否开启。
- Residency 策略和参数仍需防止模型误消失、抖动和频繁重载。

### 4.5 Renderer

- Texture、Visibility 和 Model Draw 已拆分。
- `VulkanRenderer.cpp` 仍包含部分模型异步提交、性能日志和 Scene pass 编排代码，后续应继续按明确职责提取，不能重新堆积功能。

### 4.6 平台

- Windows Debug 构建是当前主要验证路径。
- 麒麟 Linux、Wayland/X11、国产 Vulkan 驱动和国产 GPU 尚未实机验证。

### 4.7 Hub 与项目入口体验

- Hub/Project Browser UI 和本地多 Editor 版本主流程已实现，但 UI 与安装流程仍处于 MVP 阶段，需继续做真实安装包、路径失效、升级和恢复验证。
- Development Editor 候选只用于 VS/CMake 开发便利，不默认写入正式 InstalledEditors Registry；正式 Hub 不扫描源码构建目录。

## 5. 规划功能

- 物理 World（此处为历史规划，现已实现 MVP）、独立 Runtime Player 和 Play Runtime/C# 调试器；C# Script MVP 已完成自动化闭环。
- 未登记的自定义 Component、Descriptor 创建参数 UI 和批量 Add/Remove。
- Undo/Redo 已支持 Transform、Name、Active、创建 GameObject 和删除完整 GameObject 子树。删除命令恢复稳定 ID、原父级/兄弟顺序与安全选择，并覆盖 Missing Asset、Model RuntimeDetached、异步恢复和历史内存预算。剩余命令为复制、Reparent、组件属性和资源引用。
- Scene GameObject 删除不会删除磁盘 Model、`.meta` 或 Artifact；Project Asset 删除仍不进入 Scene Undo History。
- Prefab MVP 已完成；嵌套、Variant、Apply、组件增删和结构覆盖仍在后续规划。
- 多选和完善的 Snap。
- 运行中无缝脚本热重载；当前只支持 Stop 边界保守重载。
- 动画播放、Animator 和 GPU Skinning。
- 阴影、多光源和完整光照体系。
- 自动化渲染截图对比。
- Linux / 麒麟持续集成和国产 GPU 兼容矩阵。
- Hub 网络版本目录、下载、在线更新与签名验证。
- Hub 账号、云项目、团队协作和插件市场。

### 5.1 BC 纹理压缩

**后续按实际需求实施，数字孪生前期可以不做。**

目标方案：

- Base Color、Emissive：sRGB BC 格式。
- Normal：BC5 Linear。
- Metallic、Roughness、Occlusion：Linear 数据格式。
- 只在导入阶段压缩。
- `.texture` 保存完整压缩 Mip Payload。
- 运行时只上传压缩数据，不执行压缩。
- 检测设备支持；不支持时使用 RGBA8 Artifact。

## 6. 推荐开发顺序

当前步骤中的基础模块和通用 Component Add/Remove 闭环已经存在。近期以 `current-roadmap.md` 为唯一短期优先级入口：

```text
1. 扩展 Component 工作流
   增加多选批量编辑、Descriptor 创建参数 UI 和未来组件登记。

2. 执行 Component 真实项目回归
   覆盖复杂组合、Missing Asset、异步恢复和保存重启。

3. 完善生命周期压力验证
   覆盖对象/Scene/Project 失效、过期异步结果和 Shutdown。

4. 继续执行真实资产与历史压力回归
   验证超大层级、长时间 Undo/Redo、预算淘汰和 Editor Shutdown。

5. 固定真实资产集验证
   验证 FBX 外部贴图、大模型完整性、LOD 和 Residency。

6. 继续收敛 VulkanRenderer
   只迁移已有职责，不在本阶段横向增加渲染特性。

7. 按真实需求深化多 UV 和 BC 压缩
   当前不作为数字孪生主流程的阻塞项。
```

## 7. 当前测试与构建

当前 CMake 配置注册 83 项测试；实际数量以 `ctest -N` 为准。测试集还覆盖以下项目环境能力：

- GameObject、Transform、Hierarchy、Selection。
- Model Instance、InitialCoverage 和运行时引用。
- Asset Registry、Model Artifact、AssetLoadJob。
- Staging、Upload Shutdown、GPU Page、Vulkan Page Pool。
- Chunk Demand、Priority、Residency 和 Upload Scheduler。
- LOD、Meshlet、Hi-Z。
- Texture ColorSpace 和 Texture Residency。
- ProjectLoader、ProjectCreationService 和 EditorCommandLine。
- EditorUserDataContext 与 RecentProjectsStore。
- 两个独立项目的 Assets、Library、Logs、Temp、ProjectSettings、Scene 和 Registry 隔离。
- 显式/相对/中文项目路径、最近项目恢复、损坏项目和非项目工作目录启动。
- Hub 本地多 Editor Registry、Manifest、Distribution Package、安装/卸载、版本解析和正式安装布局。
- EditorCommandStack、事务、Transform、Name、Active、CreateGameObject 与 DeleteGameObject 命令；历史按条数和快照字节双重限制。

常用命令：

```powershell
cmake --build build --config Debug --target ALL_BUILD -j 1
ctest --test-dir build -C Debug --output-on-failure
```

并行 MSVC 构建如果出现同一个 `vc143.pdb` 写锁竞争，应避免同时从 Visual Studio 和命令行构建，或暂时降低并发。

## Component 属性命令收敛

- Camera 的 FOV、Near、Far 和 DirectionalLight 的 Color、Intensity 已支持实时
  预览、单事务提交、Escape 取消、合并和 Undo/Redo。
- 属性值计入历史内存预算；Failed、Cancelled、NoChange 不入历史，清空 Redo
  立即释放值快照。
- New/Open/Switch Scene、Project/Editor Close 会取消未提交属性事务；普通 Save
  不清历史，保存点指纹负责标题栏 `*` 的 Undo/Redo 状态。
- ModelComponent 与 MeshRendererComponent 当前没有普通可编辑持久属性。
- ModelRef、MeshRef、MaterialRef 在普通属性 Registry 中维持只读，并已通过
  SetMaterialReferenceCommand、SetMeshReferenceCommand、SetModelReferenceCommand
  接入专用 Undo/Redo 和运行时同步。

## Scene 资源引用 Undo/Redo（已完成）

- Material 绑定、替换、清除及 Missing 默认材质回退已进入命令历史。
- MeshRef 切换、清除和 Missing 安全状态已进入命令历史；当前产品仍只公开已有的
  Primitive/正式 Mesh 入口，不虚构 `.mesh` UI。
- ModelRef 切换、清除、Loading/Uploading 取消、RuntimeDetach、Warm Cache 重建及
  Missing Model 已进入命令历史。
- Scene 保存只写 UUID；Missing 和空引用可以关闭、重启后恢复。
- Save 保留历史和保存点；New/Open Scene、Project 切换与关闭会取消活跃交互并清理
  不同 Scope 的历史。
- Project Asset 文件删除、移动、改名、Reimport 不属于 Scene Undo/Redo。Missing Asset
  Undo/Redo 只恢复引用 UUID，不恢复磁盘 Asset、`.meta` 或 Artifact。
- 当前不存在 Camera Projection Mode、Orthographic Size，也不存在组件级 Double
  Sided、Cast Shadow 或 Receive Shadow。

## 8. 修改约束

- 不重新搭建框架，不恢复旧场景对象体系。
- 新 Scene 功能使用 GameObject + Component。
- 新资源引用使用 UUID / AssetHandle。
- Assimp 只用于导入阶段；运行时只读取 SenTwin Artifact。
- CPU Asset 不依赖 Vulkan 类型。
- Vulkan API 只在渲染线程使用。
- Warm Cache 不得进入无实例的每帧可见性计算。
- Meshlet、Hi-Z 或 Indirect 数据异常时必须回退 Indexed Draw，不能让模型消失。
- 缺失 Material/Texture 使用默认资源；缺失 Model 保留明确状态和日志。
- 磁盘 Artifact 清理与内存 Residency 分开处理。
- 新纹理功能进入 `VulkanTextureSystem`。
- 新可见性功能进入 `VulkanVisibilitySystem`。
- 新模型绘制功能进入 `VulkanModelDrawPass`。
- 不继续把功能状态直接加入 `VulkanRenderer.cpp`。
- 每次代码修改后执行对应构建和测试。

## 9. 建议接手阅读顺序

1. `docs/editor-progress.md`
2. `docs/current-roadmap.md`
3. `docs/architecture.md`
4. `docs/development-guide.md`
5. `CMakeLists.txt`
6. `src/core/EditorRuntimeContext.h`
7. `src/core/ProjectDescriptor.h`
8. `src/core/ProjectContext.h`
9. `src/core/ProjectLoader.h`
10. `src/core/ProjectCreationService.h`
11. `src/core/EditorUserDataContext.h`
12. `src/core/RecentProjectsStore.h`
13. `src/core/EditorCommandLine.h`
14. `src/VulkanApp.cpp`
15. `src/scene/Scene.h`
16. `src/scene/GameObject.h`
17. `src/scene/SceneRenderData.h`
18. `src/assets/AssetManager.h`
19. `src/assets/registry/AssetRegistry.h`
20. `src/assets/artifact/PersistentArtifactRegistry.h`
21. `src/assets/import/ModelImportService.h`
22. `src/assets/import/AssimpMeshImporter.h`
23. `src/assets/artifact/ModelArtifact.h`
24. `src/rhi/vulkan/VulkanTextureSystem.h`
25. `src/rhi/vulkan/VulkanVisibilitySystem.h`
26. `src/rhi/vulkan/VulkanModelDrawPass.h`
27. `src/VulkanRenderer.h`
28. `src/editor/EditorLayer.h`
29. `src/editor/EditorProjectPanel.h`

## 10. 交接判断

当前最重要的不是继续增加孤立功能，而是：

1. 完成 GameObject 复制、Reparent 和组件属性的 Undo/Redo 接入；删除已完成。
2. 完成 Scene、资源引用和 Hub 双项目隔离回归。
3. 用固定真实资产集和 Release 场景继续验证模型、纹理及大模型稳定性。
4. 收敛 Renderer 子系统边界，并保持文档、Artifact 版本和测试同步。

## Reparent 收敛状态

- `ReparentGameObjectCommand` 已接入 Hierarchy 上方/主体/下方与 Root 空白落点。
- 已支持 Root/兄弟排序、跨 Parent、Keep World/Keep Local 和多次 Undo/Redo。
- Scene/Project 切换、对象或 Parent 删除、循环与 NoChange 均安全拒绝或清理历史。
- Reparent 后通过 Scene mutation 入口更新移动子树 Transform、Model Bounds、
  RenderProxy、SceneRenderData、Picking、Visibility 和 Scene 脏状态；无关 Model
  Instance generation 保持不变。
- Scene v5 显式保存 Parent、Root/Children 顺序和 Local Transform；旧 Scene
  按文件出现顺序稳定迁移。World Transform 不作为权威数据重复保存。

数字孪生前期应优先保证节点层级、资源引用、场景交互、大模型稳定显示和可诊断性。完整 PBR、任意多 UV 和 BC 压缩可以根据项目数据需求后置。

## 连续编辑生命周期

- Transform 数值输入、Camera/Light、GameObject Name、Hierarchy Rename 和 Gizmo
  Move/Rotate/Scale 使用同一 `EditorEditSession` 规则。
- 对象/Component 删除、Selection 或 Scope 改变、模态窗口、Play Mode 和 Shutdown
  不会遗留 Editing 状态。Trace 汇总 Began、Committed、Cancelled、NoChange、
  InvalidScope、DuplicateCommitPrevented；高频 Preview 不进入普通 Console。
- 自动合并使用完整稳定身份及限定窗口；不同对象、属性、来源和命令类型不合并。
  Create/Delete/Duplicate/Reparent 默认禁止自动合并，Save 和结构命令形成边界。

## Scene Revision 审计完成

- Inspector、Gizmo、Hierarchy、结构、Name/Active、组件属性和资源引用编辑均走命令栈。
- 标题栏星号与未保存确认只查询 SceneRevisionState；Save 保留历史，Save As 和 Scene
  切换清空历史并释放快照。
- 旧 Scene 迁移通过 external mutation 标记待保存；Runtime Model/GPU/Chunk、Missing、
  Bounds、Picking 和 Visibility 更新不会污染 Modified。
- Project UUID、Scene Identity/Generation 与异步 Request/Operation Token 隔离旧结果。

## Scene Undo/Redo 最终覆盖状态（2026-09）

已接入统一 `EditorCommandStack`：Transform Inspector、Gizmo Move/Rotate/Scale、Name、
Active、Camera FOV/Near/Far、DirectionalLight Color/Intensity、MaterialRef、MeshRef、
ModelRef，以及 Create、Delete、Duplicate、Reparent、Root/兄弟排序和完整父子子树恢复。
Hierarchy、Inspector、Selection、Picking、Bounds、SceneRenderData、RenderProxy 与
Visibility 使用现有 Scene mutation 通知同步，不维护第二套缓存路径。

ModelComponent 与 MeshRendererComponent 当前没有资源引用之外的普通可编辑持久属性；
Camera Projection/Orthographic、组件级阴影和 Double Sided 也尚不存在。上述项目不是
遗漏接入，而是当前数据模型/Renderer 尚未提供对应属性。

资源引用历史只保存 UUID。Missing Material 使用默认材质；Missing Mesh 保留 UUID 并
进入无旧 Mesh 的安全状态；Missing Model 保留 GameObject/ModelComponent/UUID，不伪造
Runtime Instance。资源移动或改名按 UUID 继续解析，Reimport 使用当前 Artifact；旧
Asset/Model/Mesh/Texture/GPU/Chunk 异步结果由统一请求身份判定为
`AsyncResultExpired`。运行时回收继续使用 Unreferenced、Retired、Warm Cache 和
Timeline/Fence，不同步销毁 GPU 使用中的对象。

Project Asset 文件创建、删除、移动、改名、`.meta` 和 Reimport 不支持 Undo，也不会
进入 Scene 历史。Scene Undo 仅恢复引用身份，不恢复磁盘文件。

Parent 丢失策略已固定：Delete/Duplicate 的快照恢复降级到 Scene Root，并返回带诊断的
Success；Reparent 和 Create 严格拒绝缺失 Parent，不部分修改层级。恢复前统一检查
Snapshot 完整性及全部稳定 GameObjectId 冲突。

历史默认上限 256 条、默认快照预算 64 MiB且可配置。超限从最旧项淘汰，Redo 清空立即
释放；超预算单命令执行但不记录，并提示不可撤销。Failed、Cancelled、NoChange 不计入
历史。Trace 记录 Undo/Redo/Merged/Dropped Count 和 Snapshot Bytes。

## Component Add/Remove 阶段完成（2026-09）

- 稳定 ComponentDescriptor、依赖/互斥/重复约束和类型安全 Snapshot 已完成；Transform
  始终不可重复添加或删除。
- Camera、DirectionalLight、MeshRenderer、Model 支持 Add、Remove、Undo、Redo；
  Snapshot Bytes 计入历史，Failed/Cancelled/NoChange 不入历史。
- Inspector Add Component 支持搜索、分类和不可用原因；标题菜单 Remove 只提交命令，
  Undo/Redo 后 Drawer 从真实组件集合立即刷新。
- Camera/Light Generation、活动选择、Scene/Game View、Picking 和无灯光回退已同步。
- MeshRenderer RenderData、Bounds、Picking、Visibility、资源引用、Missing 与缓存生命周期
  已同步。Model Remove 进入 RuntimeDetach，Undo 仅按 UUID 建立新异步实例请求。
- 异步 Model CPU Load/GPU Upload 提交验证 Project、Scene、GameObject、Component/Property、
  Asset UUID、Request Generation 和 Artifact Generation，旧结果返回 AsyncResultExpired。
- Scene v5 保存真实多组件集合、持久属性和资源 UUID，不保存 Runtime/GPU 状态；重开后
  稳定 ID、组件集合和 Missing UUID 保持一致。
- Save 保留历史；Save As、Scene/Project 切换与 Shutdown 按 Scope 规则清理交互和历史。
  命令析构不访问已释放的 Scene、Asset 或 Renderer。

当前 CMake 注册 99 项测试，最近一次 Debug `SenTwinEditor` 构建及全量 CTest 为 99/99。
下一阶段保留完整多选组件编辑、Prefab、组件创建参数 UI，以及真实 GPU/超大模型压力回归。

## Play Mode 生命周期阶段完成（2026-09）

- 完成 Play 身份模型、状态机、Enter Preflight、Authoring/Editor Snapshot 和候选 SceneState。
- Enter 冻结 Authoring CommandStack；Runtime 修改不进入历史或 SceneRevisionState。
- Pause/Resume/Step 使用独立接口，双 View 每帧只产生一次 Runtime Tick。
- Stop 分为当帧屏障和下一安全帧事务恢复，恢复 Revision、Scope、Undo/Redo 与 Selection。
- Model CPU Load/GPU Upload 校验 RuntimeEpoch 和 PlaySessionGeneration；Texture、Chunk Demand
  与 Runtime Reference 在 Scene 恢复或生命周期切换时通过现有 Generation/所有者路径收敛。
- Project Close 与 Editor Shutdown 先阻止新请求、取消 CPU/Texture/Chunk 工作并安全 drain 已
  提交 GPU Upload，再释放 Play Snapshot、历史、Scene、Asset 和 Renderer。
- Renderer 恢复通知只包含稳定身份和 Generation，并重置 Scene/Game Hi-Z 与 Visibility 历史。

### Runtime Behavior 最终回归

- `RuntimeBehaviorWorld` 已接入单一 Runtime Tick，覆盖稳定生命周期、父级 Active/Enabled、
  Pause、Resume、固定 Step、错误隔离、性能统计和 Stop 逆序清理。
- 已实现内置 C++ `Rotator`、`Mover (Built-in Validation)` 与
  `Spawner (Built-in Validation)`。Mover 使用 Game View 输入快照；Spawner 只通过稳定顺序的
  Runtime Mutation Queue 创建 RuntimeOnly 对象。
- Runtime 创建/删除、Active 和 Transform 修改不进入 Undo/Redo，不推进 Authoring Revision，
  不标记 Scene Dirty；Stop 事务式恢复进入 Play 前的 Scene、Selection、Scope 与历史。
- Pause 不冻结编辑器 UI、渲染、异步资源收尾、GPU Timeline 或 Retired/Warm Cache 流程；
  双 Scene/Game View 不会重复 Tick。
- Missing Behavior 被保留但不实例化；单个 Behavior 回调错误不会阻止其他实例或导致崩溃。

该历史阶段仍不包含运行中无缝热重载、C# 调试器、物理世界、独立 Runtime Player，以及
“退出 Play 时应用 Runtime 修改”功能；Stop 始终恢复进入 Play 前的 Authoring 数据。
## Script runtime boundary

- Added language-neutral Script runtime/module/factory contracts and safe instance handles.
- Added persistent `ScriptComponent` identity data with non-serialized runtime state.
- Added lifecycle adapter and generation-expiry validation using a Fake Runtime.
- Script identity/properties participate in Component/Authoring snapshots,
  subtree clone and `.scene` save/load; Inspector reports Missing/Failed state.
- C# behaviors now use the same RuntimeBehaviorWorld as built-in C++ behaviors; Roslyn compilation,
  CoreCLR hosting, managed type/instance dispatch and Stop-boundary reload are integrated.

## Directional shadow data/view foundation

- DirectionalLight now stores validated CastShadows, Strength, Bias,
  NormalBias, Distance and 1024/2048/4096 Resolution values.
- Snapshot, Scene save/load, old-Scene defaults, Inspector command editing,
  Undo/Redo, Lighting Generation and Shadow Settings Generation are connected.
- CPU-only DirectionalShadowViewBuilder produces stable view/projection,
  WorldToShadow, frustum, coverage and texel size with texel snapping.
- Vulkan shadow-map allocation, depth pass, sampling and lighting integration
  are intentionally not implemented in this stage.

## Asset Preview acceptance audit (2026-09-12, historical; superseded below)

- Completed: typed preview contracts, registry, asynchronous service, request
  coalescing, four-level priority, LRU entry/CPU/GPU budgets, per-frame upload and
  render gates, project/generation isolation, stale rejection and retired-handle
  handoff.
- Completed: CPU PBR Material sphere provider, lowest-complete-LOD Model provider,
  isolated Vulkan preview target allocation, Project visible-row query logic and
  Asset Inspector placeholder/interaction path.
- Verified: Debug `SenTwinEditor`, 108/108 CTest, package resource audit and a
  Validation Layer startup without validation messages.
- Not accepted visually: the executable does not own/pump/publish the preview
  service, TexturePreviewProvider is absent, and the Vulkan layer does not yet
  upload preview pixels or record Model preview draws. Real Project thumbnails
  and Inspector images therefore remain unavailable.
- Future preview types not implemented: dependency graph, animation, audio,
  Shader and Scene thumbnails. Current work is not a production Asset Browser.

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

## Prefab MVP 最终回归（2026-09-22）

已完成的代码与自动化范围：`.prefab` 创建/往返与 Registry 识别、Project 实例化服务、
多个实例稳定 ID 隔离、Prefab 更新三方合并、属性覆盖优先级、Revert All、Unpack、
Undo/Redo、Scene 保存重开、Missing Prefab/资源 UUID、Model Runtime Reference、项目生命周期、
Play/Stop Authoring Snapshot 恢复和 Runtime Behavior 清理。Prefab 更新按属性合并，同一组件中
已覆盖字段保留，其他未覆盖字段仍可跟随资产更新。

本次 `SenTwinEditor` Debug 构建成功。相关 11 项 CTest 全部通过：PrefabData、
EditorCommandStack、AssetRegistry、ModelRuntimeResourceReference、EditorProjectLifecycle、
PlayModeIdentity、EditorPlayModeController、SceneRestoreTransaction 以及三组 RuntimeBehavior
测试。Debug Editor 已启动且窗口保持响应。

当前自动化环境未暴露原生窗口输入，因此以下真实 UI 操作标记为 **未验证**：从 Project
拖入真实 `.prefab`、两个实例材质覆盖的可视结果、Inspector Revert/Unpack 点击、资源移动/
删除期间的实时 UI、真实 Model Loading 中删除、Project 切换、连续 Play/Stop 画面以及带
GPU 工作的 Editor Shutdown。自动测试结果不能替代这些手动项目验证。

明确边界：不支持嵌套 Prefab、Variant、Apply To Prefab、组件增删覆盖和节点结构覆盖；
Project 磁盘 Asset 的创建、删除、移动、改名和 Reimport 不属于 Scene Undo。

## Save As Prefab 闭环验收（2026-09-27）

已接通 Hierarchy 右键“保存为 Prefab”和 Hierarchy GameObject 拖入 Project 有效目录/网格
空白区域两个入口。二者复用同一 `PrefabCreationService`、原子文件发布、增量 Registry/
DirectoryCache 提交和源对象关联流程。源子树完整保存稳定 PrefabNodeId、层级、兄弟顺序、
持久组件与资源 UUID；源对象原地成为第一个实例，不改变 GameObjectId、Parent、Transform、
Selection 或组件，初始 Override 为空。Project Prefab 拖回 Scene 支持多个独立实例，实例化、
Revert 和 Unpack 使用现有 Scene 命令历史；创建磁盘 `.prefab` 本身不属于 Scene Undo。

失败契约经测试覆盖：构建/序列化失败不产生部分结果；临时文件失败或重新加载验证失败不
发布最终文件；重复 AssetUuid 被拒绝；Registry 提交失败保留已发布文件并给出 Refresh 修复
路径；源对象关联失败回滚关联状态且不删除文件；损坏映射不会留下半关联实例。中文路径、
唯一重名、Missing UUID、Scene 保存重开、项目生命周期、Play/Stop 恢复和 Runtime Resource
生命周期均纳入自动回归。

本次 SenTwinEditor Debug 构建成功，全量 CTest `119/119` 通过。当前自动化环境无法驱动原生
Windows 文件选择窗口或真实鼠标拖放，因此右键文件窗口、Hierarchy -> Project、Project ->
Scene、Inspector Revert/Unpack 的真实点击，以及带在途 GPU 工作的项目切换/Editor Shutdown
仍标记为 **未手动验证**。自动测试不能替代上述系统 UI 与拖放验收。

明确未实现：Apply To Prefab、Nested Prefab、Prefab Variant、组件增删覆盖和节点结构覆盖。

## C# Script MVP 最终验收（2026-09-29）

已实现：C# 编译、ScriptComponent 绑定、生命周期、Inspector 属性、保守重载、错误诊断。
自动测试覆盖 DotNetHost、NativeManagedBridge ABI、编译成功/失败、Asset UUID、Script Manifest、
类型发现、属性序列化、生命周期顺序、Pause/Step/Stop、Runtime Mutation、Missing Script、
Managed 异常、Generation 过期、collectible AssemblyLoadContext 卸载、Scene/Project 隔离、
Shutdown 与安装布局。

验收结果：SenTwinEditor Debug/Release 构建成功；完整 Debug CTest `128/128` 通过；Release Managed
构建 0 警告/0 错误；正式 ZIP 安装布局校验通过。正式包在非项目工作目录执行 `--help` 成功，
包内私有 Microsoft.NETCore.App 10.0.9 和 ScriptCompiler 可独立启动。Debug Editor 打开真实项目
后窗口恢复响应，并通过正常窗口关闭路径安全退出。

本次 Windows 自动化接口没有暴露可控制的原生窗口，因此以下真实 UI 项保持 **未手动验证**：
Cube 自动旋转、输入移动、Pause、Step、Stop 恢复、Inspector 属性、Undo/Redo、保存重启、编译
错误定位、Play 中修改脚本、项目切换，以及正式 ZIP 的完整项目脚本 UI 运行。自动测试不能替代
这些结论。

尚未实现：运行中无缝热重载、C# 调试器、任意 NuGet、Native AOT Player、Python 后端、脚本沙箱。
## Input Action final acceptance — 2026-09-30

Implemented and connected:

- GLFW Keyboard/Mouse double-buffered input and focus/cursor reset.
- Central Editor, Scene View, Game View and Runtime routing.
- Button, Axis1D, Axis2D, Action Map, Action, Binding and 1D/2D Composite runtime.
- UUID-backed `.input` serialization, Registry identity, asynchronous reload and
  Project isolation.
- Three-column `.input` editor with save/discard/cancel and dirty state.
- Immutable Native/Managed snapshot plus C# name and UUID-reference queries.
- Pause/Step edge isolation, Play/Stop generation invalidation, empty-input fallback
  after asset deletion and rate-limited performance Trace.

The default Gameplay/UI definition is generated only when the user creates an
Input Action Asset. A pre-authored valid `.input` is intentionally not copied into
the Empty project or Editor package because it would embed a fixed ProjectUuid and
AssetUuid and pollute every new project. The creation service generates fresh stable
identities and publishes the normal Project asset event.

Automated acceptance covers 1000 Actions, repeated name queries, Chinese project
and asset paths, ProjectA/ProjectB isolation, reload/deletion generations,
Play/Stop loops, Pause/Step routing, focus loss, cursor capture, Native/Managed ABI,
C# safe defaults and Script assembly lifecycle. Real Play/Pause/Step/Stop and
Scene/Game View focus behavior must still be confirmed in the live Editor checklist;
automated tests are not presented as manual UI evidence.

Not implemented: Gamepad, Touch, XR, local multiplayer device pairing, runtime
rebinding UI, Tap/Hold/MultiTap, input recording/replay, vibration, or a complete
Unity PlayerInput equivalent.

Final automated run: SenTwinEditor Debug and Release builds succeeded. The same
8-test Input/C#/ABI group passed in both configurations (16 configuration-specific
runs total). It includes the managed Script tests, native/managed ABI, C# Runtime,
Input Core/Router, Action evaluation, `.input` serialization/Registry/Generation,
and Input Actions editor model. The Release distribution ZIP built successfully;
its layout verifier found the Editor, private managed runtime, ScriptCore/Host and
Empty project template resources. `SenTwinEditor.exe --help` ran from the staged
package. There is intentionally no static `.input` in the package: default content
is generated with fresh Project/Asset/Map/Action/Binding identities only when the
user chooses Create Input Actions.

Manual checklist still requiring a controllable Editor window:

1. Enter Play with Game View focused; verify Gameplay actions and no Scene-camera motion.
2. Focus Scene View; verify camera input and no Runtime action delivery.
3. Pause while holding an input, release it, resume, and confirm no delayed edge.
4. From Paused, Step repeatedly and confirm one snapshot/tick per click.
5. Stop, Play again, and confirm the previous session's held/pressed state is absent.
6. Hide/collapse Game View and resize it to zero; confirm Runtime receives neutral input.
7. Lock the Game View cursor, move outside it, then lose window focus; confirm unlock/reset.
8. Modify/Reimport/delete the active `.input`; confirm reload or one empty-input warning.
9. Open Project A then Project B with similarly named assets; confirm complete isolation.
10. Close the Project and Editor while input/script work is active; inspect Trace for stale access.

The current automation environment exposed no controllable native Editor window, so
the ten items above are explicitly **not manually verified** in this run.

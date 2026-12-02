# SenTwin Metallic/Roughness PBR、基础 IBL 与 HDR 显示方案

2026-11-30 接续：[基础 PBR 工作流](pbr-foundation-workflow.md)记录 v4 Normal/AO Strength、环境绑定状态与 Unity 通道迁移，保留原渲染管线。

2026-11-08：[自动收尾与实测](pbr-final-acceptance.md)完成33项定向回归、Editor/Player/托管Debug构建、
Release正式Shader/显示Pass GPU测量与环境导入峰值记录；另有带Validation的真实像素验证，不以Shader编译代替渲染验收。
扩大Inspector回归另有6项中3失败（旧预览文案、损坏材质Refresh身份、安全/布局截图基线），未标记整体验收全绿，详见最终记录。
当前已支持共享Metallic/Roughness GGX直接光、单个静态全局IBL、手动EV、FilmicFit ACES近似/LegacyClamp、
线性颜色与导数TBN法线链路。最终输出仍为sRGB SDR，不是HDR显示器输出或完整ACES颜色管理。
完整GI、动态/局部探针、SSR、自动曝光、Bloom、局部光阴影、Shader Graph及高级材质模型未支持。
Model缩略图/CPU fallback仍简化，材质资产内容Undo未实现；本次不改变工业模型算法或宣告原FPS问题解决。
**用户集中手验A/B未反馈，人工验收不得标记通过**；以下按日期保留设计和子批历史事实，以本条链接为当前状态入口。

2026-11-04 工作流收尾见[PBR集成与集中验收B](pbr-workflow-integration.md)：复用材质Inspector补HDR Emissive、
Display环境选择/导入/重试、显式固定Preview profile key、实际包闭包与专用隔离示例；不增加高级材质或另一套渲染引擎。

2026-11-04 IBL 渲染接续见[正式接入记录](ibl-rendering.md)：Scene/Game/Player 真实 Cube/LUT、共享求值、完整集合发布、
Scene display v2/命令/UUID包闭包及GPU材质球已实现；后面的未交付表保留原设计时点，不代表最新状态。
Model缩略图/CPU fallback仍简化；环境Picker/导入状态完整UI、示例Scene及独立Player视觉收尾未在本批宣称完成。

2026-11-04 接续：[静态环境资源与离线预计算](environment-precompute.md)。本批采用`.environment` Artifact索引引用原Texture产物，
diffuse保存E/π，派生内容代际不可变、根UUID稳定，规格与采样上限以实施记录为准；替代第7节早期optional metadata/存E设想。
仅资源、预计算与Player依赖，尚未接Scene/Game/Preview的IBL采样，不能把预计算产物当作已显示IBL。

2026-11-03 接续：[PBR直接光实施与集中验收A](pbr-direct-lighting.md)交付共享GGX及材质球HDR显示；IBL仍未完成。
本次用户要求统一升级现有简化高光，因此实施不保留拟议的独立Legacy BRDF profile；LegacyClamp仅控制显示。
以下公式仍为采用的基线；原“当前缺口/尚未交付”表描述设计审计时点，不覆盖后续实施记录。

日期：2026-11-02。状态：**源码审计及分批设计，不是渲染升级交付或视觉验收报告**。

2026-11-03 HDR/display 子批接续见 [HDR 显示链路](hdr-display-pipeline.md)：正式 Scene/Game/Player 浮点目标、手动 EV、
FilmicFit ACES近似及曝光后 UI。下面“当前源码事实”表保留原审计时点；本批不交付 GGX、IBL 或完整预览显示统一。

后续颜色输入/纹理采样子批见 [材质颜色空间](material-color-space.md)：仍为原简化BRDF，未交付GGX/IBL/HDR显示。
该批统一线性Float控件和运行时槽校验；感知sRGB/Hex编辑模式仍未实现，不将后面的完整目标视为已交付。

法线基础子批见[法线/导数TBN修复](normal-tangent-space.md)：保留GPU格式与工业no-cull回退，以transform parity区分镜像和真实背面，
而非立即实现下文目标中的严格CW pipeline迁移；不新增Normal Strength或强制Reimport。

本轮仅新增本文；不改用户 Scene、资产、Registry、Library、Shader 或 Renderer，不重新导入模型，不暂存、不提交。
开始时工作区有 1167 项已有变更，暂存区为空；它们不是本轮成果。

## 1. 范围与结论

目标是复用已完成的材质资产编辑/保存/绑定工作流，在现有 Forward 上建立统一线性材质求值、
GGX 直接光、一个静态环境的基础 IBL、HDR 中间目标、手动曝光和 SDR 色调映射。
**HDR 中间计算不等于 HDR 显示器输出**；首期最终输出仍为 sRGB/SDR。

不引入 Deferred、Clustered、完整 RenderGraph、GI、SSR、动态反射探针、Shader Graph；
不改 Chunk/LOD/Meshlet/Hi-Z 算法、预算或需求调度，不借机重做材质编辑器、RHI 或资产数据库。
不接局部光阴影、烘焙/Mixed Lighting、IES/Cookie、体积光、面光源及高级材质层。

推荐顺序：固定契约和兼容性 → 打通缺失材质因子/法线 → HDR 与显示合成 → GGX 直接光 → 离线 IBL → 预览/Player 集成验收。
HDR、GGX、IBL 为独立可验证批次，不用“Shader 已编译”替代实际普通 Mesh/Model/Chunk 绘制验收。

### 阅读依据

已读取根 `AGENTS.md`、`asset-naming.md`、`material-format.md`、`material-workflow-plan.md`、
`material-inspector-workflow.md`、`material-live-preview.md`、`material-workflow-integration.md`，
`local-lighting-plan.md`、Point/Spot 实施记录、`local-lighting-final-review.md`，
`architecture.md` 的材质/纹理/Renderer/方向阴影/Preview 章节，`artifact-format.md`、
`asset-preview-design.md`、`model-preview-budget.md`、`asset-preview-demand-lifecycle.md`、
`model-vertex-color-policy.md`、World Space Canvas 实施记录，并沿下表核对当前代码。
历史段落中的“CPU 材质球”“只有阴影 CPU 数据”“所有 .mat 先转 .material”不是当前完整事实。

Unity 参考仅采用公开工作流：线性光照、颜色/数据纹理分离、显式材质参数、HDR 后处理。
不宣称 Built-in Standard、URP、HDRP 使用完全相同 BRDF、单位、曝光或内部渲染顺序。

## 2. 当前源码事实与缺口

| 链路 | 当前证据与能力 | 缺口/本方案处理 |
| --- | --- | --- |
| 正式材质 | `shaders/mesh.frag` include `material_surface.glsl`；方向光和最多 32 个 Point/Spot 共用它 | 高光为 `pow(N·L,mix(96,2,r))`，没有 V/H，不是 GGX；环境为 `baseColor*.18*AO`，不是 IBL |
| 正式顶点 | `mesh.vert` 同时支持 push-constant 和 instanced 数据，输出世界位置、逆转置法线、UV0/1、顶点 RGB | 相机 UBO 无显式世界位置/正交观察方向；GPU Vertex 无 tangent，即使 CPU Artifact 有切线也不消费 |
| 普通 Mesh | `VulkanRenderer::record_scene_objects_pass` 从共享 authored 材质投影到 `ModelInstanceMaterial`，绑定 set1，使用正式 mesh pipeline | 单材质槽；不能仅改 Model 的实例数据，遗漏普通 Mesh push-constant 路径 |
| 导入 Model/Chunk | `VulkanModelDrawPass::execute` 的完整 submesh、Chunk/选定 LOD、instanced/indexed/indirect 路径复用正式 pipeline 与 set0/set1 | 扩展常量/布局必须覆盖每条实际提交路径，不改几何选择策略 |
| 材质资产 | `.mat` v2/兼容 v1；`MaterialAssetSerializer`、`material_surface_data`；独立 UUID、原子保存、共享发布、对象覆盖已接通 | 不再实现另一套 Material Inspector、保存器或隐藏实例；资产内容 Undo 仍未实现 |
| 导入因子 | `CpuMaterialAsset`/`ModelArtifact` 保存 emissive、normal_scale、occlusion_strength；Assimp 读取并转换部分因子 | `resolve_model_material`/`ModelInstanceMaterial` 未携带这些因子，Shader 只取 Emissive 贴图、不乘 factor；不能把“可存”当作“已显示” |
| authored Emissive | `.mat` 只有 Emissive TextureRef；投影 CPU 数据时有贴图给 factor=1、无贴图给 0 | 无独立 HDR 发光颜色/强度；正式 Shader 还忽略该 CPU factor，无贴图发光未接通 |
| 纹理解释 | Assimp 的 `texture_is_srgb` 将 BaseColor/Emissive 标 sRGB；Normal/M/R/MR/AO 是 Linear；`GpuTexture` 映射 RGBA8 UNORM/SRGB，由硬件解码 | 不手工重复 gamma 解码，不按槽静默改共享纹理全局设置；HDR 颜色纹理需有显式 Linear 格式规则 |
| 纹理实际格式 | `TextureAsset` 有 Rgba16Float、Cube、BC 等枚举及层/Mip 描述；Artifact 可保存维度/格式 | `GpuTexture::enqueue_upload` 实际只接受单层 RGBA8 Texture2D；`generate_texture_mips` 也只支持 RGBA8；有枚举不等于能上传 HDR/Cube/BC |
| HDR 源图 | Assimp 当前 `decode_image_memory` 用 `stbi_load_from_memory` 得到 RGBA8 | 识别 .hdr 扩展不等于保留线性 HDR；环境导入必须用 float 解码，不能把已压缩为 LDR 的数据恢复成 HDR |
| 通道/UV | 分离 M/R 取 R，packed MR 取 B/G，AO 取 R；6 个运行槽分别有 UV0/1 与 mat3；UV1 缺失沿原 UV0 回退 | authored 仅允许默认 RGBA swizzle、strength=1；导入绑定可存更多值但正式 Shader 未完整执行；不宣传任意通道映射 |
| 法线 | 当前在变换后的 Normal UV 上用世界位置导数构造 TBN；双面先按 gl_FrontFacing 翻 N | 仅检查 UV determinant；T numerator 未除以 determinant 的符号、切线零长/采样法线零长无完整保护；镜像 UV、负缩放及双面组合须专测，见第 5 节 |
| Height | `resolve_model_material` 在无 Normal 时把 Height 绑定当作 Normal 使用 | 不是真正 bump/parallax；PBR 路径不得把标量高度直接当 XYZ 法线，Legacy 路径暂保留以免静默改旧图 |
| 顶点色/因子 | Assimp 对颜色值直接复制；mesh.vert 传 RGB，Shader 原值相乘；导入默认忽略顶点色，旧/程序 Mesh 默认可用 | 没有统一输入色域标记或自动 sRGB 转码；不能对所有旧顶点色批量幂变换，也不能宣传顶点 alpha 参与当前透明度 |
| 颜色控件 | AssetInspectorPanel BaseColor 标注 Linear，却直接 ColorEdit4；LocalLight 标 Linear RGB；DirectionalLight/UI ColorEdit 也原值直传 | 未统一感知 sRGB 色块/Hex 与线性数值模式；ImGui 本身不会替项目完成线性契约 |
| 灯光 | Directional 及既有实时阴影；Point/Spot 为线性色、相对强度，统一每视图源 1024/候选 256/上传 32 | 不是 Lux/Lumen。保留强度、Range 窗与全锥角规则，不在升级 BRDF 时暗中重标定旧灯 |
| 阴影 | `DirectionalShadowViewBuilder`、`VulkanDirectionalShadowSystem/DepthPass` 已真实接线；shared surface 做 9-tap PCF | 深度/比较采样是线性数据；只遮方向直接光。caster pipeline 当前只有 vertex stage、no-cull，无材质贴图/Alpha Cutoff；不能宣称透明/Mask 阴影正确。当前 receiver 偏移用已贴图法线，目标改用独立几何法线 |
| Scene/Game RT | `VulkanOffscreenRenderTarget` 固定 RGBA8 UNORM、sample_count=1；mesh pipeline 也为 1x | 过亮在离屏就被截断；无 HDR/曝光/正式 tone map。ProjectSettings 有 MSAA/Linear/Gamma 字段不代表已切换实际 pipeline |
| 显示 | `player_present.frag` 直接采样；Swapchain 优先 BGRA8_SRGB + SRGB_NONLINEAR，找不到则取首个格式；Editor 将离屏图经 ImGui 显示 | 需显式验证 fallback 的编码，不能假设所有设备最终自动 sRGB；无统一显示转换模块 |
| Blend | 正式透明为 straight alpha：SRC_ALPHA/ONE_MINUS_SRC_ALPHA，深度不写；Opaque/Mask 写深度 | 当前普通 Mesh/Model 不构成完整统一透明排序；本方案不承诺交叉透明/OIT，透明必须在 HDR 中混合、不能逐物体 tone map |
| Sky/Grid/描边/UI | procedural_sky 有 Editor 分支的 sRGB 常量解码；Game 分支直接用常量。Grid 不受光；World UI 深度测不写，Overlay 无深度；描边在离屏后续 pass | 当前都进入 LDR 图，未定义曝光边界；不能把整个现有离屏图直接曝光后使文字/选中颜色变样 |
| 材质球 | `asset_preview_material.frag` include 正式 surface；固定球/相机/方向光，不含场景局部光/阴影；目标仍 RGBA8 UNORM | 已是真实 GPU Shader，但不是任意场景逐像素复现；需共享 PBR/HDR 显示代码和固定环境，不重建预览服务 |
| Model 缩略图 | `asset_preview_model.frag` 是独立简化法线/基础色高光，自己执行 `c/(1+c)` 和 `pow(1/2.2)` | 不是正式材质结果；当前 UNORM 图通过默认 ImGui/SRGB 输出时有再次编码风险，须像素测试确认，不把源码推断写成实测 |
| Texture 缩略图 | Provider 按语义保留 RGBA8 元数据；HDR 源图在 worker 做 Reinhard+sRGB；float Artifact 缩略图不支持 | HDR 图片可预览不代表环境 HDR 可进入主渲染；数据图可视化与材质采样是不同用途 |
| Player | 共享 VulkanRenderer standalone 路径；Preflight/Collector/DataBuilder、PlayerRuntimeContext 和 CMake 都有包内 Shader/资源要求 | 后续新增显示 Shader、环境派生依赖和渲染配置必须同步所有清单，不从源码 assets/开发 Library 回退 |

上述为源码审计，不是本轮 GPU 像素、Validation 或性能实测。架构旧章节保留历史描述，应以较新材质/局部光交付记录和当前代码为准。

## 3. 统一输入/输出契约

### 3.1 色域与采样表（新 PBR 路径）

工作色域采用 **线性 sRGB/Rec.709 primaries、D65**，不是 ACEScg；暂不做广色域色彩管理。
Alpha、UV、方向、深度、法线和标量数据绝不应用 sRGB 传递函数。

| 输入/输出 | 保存/接口语义 | Shader/显示边界 | 默认与限制 |
| --- | --- | --- | --- |
| BaseColor factor | 线性 RGB；新数据反射率 [0,1] | 与已解码颜色纹理、可选线性顶点 RGB 相乘 | 未绑定纹理为 1；旧超范围有限值按兼容规则保留，不静默改文件 |
| BaseColor Texture | LDR sRGB RGBA8，alpha 线性 coverage | SRGB VkFormat 采样只解码 RGB 一次 | 不在 Shader 再 pow；不从文件名猜格式 |
| Metallic/Roughness | 线性 [0,1]，Roughness 是 perceptual roughness r | factor × data texture 后 clamp；MR B/G，分离 R/R | 保留现有 ORM 规则，不把 Unity smoothness 直接当 roughness |
| Normal Texture | Linear UNORM，切线空间 +X/+Y/+Z，+Y green-up | `2*rgb-1`，应用 normal_scale 到 XY 后安全归一化 | Missing/退化用 (0,0,1)，不使用白色法线；DirectX -Y 输入需显式导入转换 |
| AO Texture/strength | Linear，AO R∈[0,1]，strength∈[0,1] | `ao=mix(1,sampleAO,strength)`，首期仅乘间接漫反射 | 无图为 1；不乘直接光、镜面 IBL、Emissive 或屏幕 UI |
| Emissive factor | 非负有限**线性 HDR RGB**，允许 >1 | `emission=factor*(hasMap?sampleMap:1)` | 新材质默认 0；色相加线性强度作为 UI 表示，不持久化两个互相独立权威 |
| Emissive Texture | LDR sRGB；将来显式 HDR Linear 的受支持格式 | LDR 硬件解码；HDR 不解码；不能复用 tone-mapped 缩略图像素 | 首批用 LDR 图×HDR factor 即可支持 >1，不先扩展所有 HDR 材质图 |
| 顶点 RGB | 线性乘色数据，保留现有 use_vertex_colors | 不按颜色贴图自动解码；旧 DCC 数值原样解释 | 新导入需要显式来源选项才做一次颜色转换；顶点 alpha 不纳入首期升级 |
| 灯光 Color | 线性 RGB，沿用现有有效范围 | 强度乘色仅一次 | 灯光强度仍是相对单位，非物理计量 |
| 环境 radiance | Linear HDR RGBA16F；alpha 不参与照明 | env rotation 后采样；无 sRGB decode，无预曝光/tone map | env gain 独立于曝光；环境缺失有明确中性回退与错误 |
| BRDF LUT/阴影/深度 | Linear 数据纹理，LUT RG 为 A/B | 不解码、不曝光、不 tone map | 不复用颜色缩略图或 sRGB view |
| Scene HDR color | Linear RGBA16F，保留 >1 | 所有受光表面与透明混合的输入/输出 | 不在材质末尾 clamp 到 [0,1]；FP32 求值并防 NaN/FP16 溢出 |
| Display color | tone-mapped **display-linear** RGB [0,1] | 写 SRGB 附件时硬件编码，采样该 SRGB 图时硬件还原 display-linear | 用于 UI 合成；display-linear 与 scene-linear 含义不同，不能混作照明输入 |
| Swapchain | 首期 SDR sRGB nonlinear | 最终 SRGB attachment 编码到屏幕 | UNORM fallback 在最终 present 边界显式编码；需整页先在线性目标合成 |
| Overlay/World UI 色 | 显示参考线性值；Hex/设计稿为 sRGB | UI 边界转换一次，曝光后线性 alpha 混合 | 保持 World UI 默认 Unlit，字体 atlas 是 coverage 数据，不作颜色解码 |
| Grid/描边/Gizmo | 显示参考颜色，主题 Hex 为 sRGB | 曝光后合成；Grid/World Gizmo 复用深度，描边复用 mask | 不受灯光和曝光；不可通过“反曝光”伪造正确顺序 |

### 3.2 颜色选择器与编码规则

复用现有 Panel/Drawer、属性 EditSession 和资产编辑协调，不新建窗口或 Scene Undo 系统。
增加小型共享颜色边界辅助：sRGB 色块/Hex/感知 RGB 与显式 Linear 数值模式；两者清楚标注，
显示从保存的 linear 转 sRGB，用户提交从 sRGB 转 linear。Opacity 不转换。
HDR Emissive 使用色相/颜色和非负强度的编辑表示，输出唯一 linear RGB；不把 >1 截成普通 ColorEdit 的 [0,1]。
转换后的值才进入原校验/Before/Preview/Commit/Cancel；颜色模式切换本身不产生编辑或保存。

当前旧数据原始数值没有统一来源标记：既有 BaseColor/灯色/顶点色按当前 linear 解释继续读取，
**不在加载时对历史值统一做 sRGB decode**。Directional 控件原值直传也不能据外观猜其文件是 sRGB。
EditorTheme 已将主题 Hex 解码一次，应复用而非再次转换；检查 ColorEdit 的预览色块与自定义绘制，
不能只换 Tooltip。UI 的旧颜色数值保持，后续新 Hex 编辑只在 UI 边界转换。

sRGB 使用分段标准函数，不用 `pow(x,2.2)` 替代：decode 分界 .04045/12.92/2.4，encode 分界 .0031308/12.92/1/2.4。
线性值 .18 的 sRGB 显示约 .461；sRGB .5 解码约 .214，是必须有的 CPU/GPU测试锚点。
中间 SRGB display texture 的 encode→sample-decode 是正确存储往返，不是给最终颜色额外加一遍 gamma；
Shader 输出仍为 display-linear。禁止手工编码后再写 SRGB attachment。

## 4. 数据发布、GPU 布局与责任边界

### 4.1 最小扩展

- 继续由 MaterialAsset/CpuMaterialAsset 管作者值，ModelInstanceMaterial 只保留可重建的派生值。
  将 Emissive factor、normal_scale、occlusion_strength 贯通到普通 Mesh、Model 和材质球；不引入可独立编辑的 GPU 材质副本。
- 保留现有物体 push constants、GpuInstanceData 的主字段，不继续往 160-byte 物体 push constants 无界加字段。
  每材质因子放 set1 的显式 std140 常量块（可扩展现有 binding6 的 UV block），用 vec4 对齐/打包，避免 CPU bool 对应 GLSL bool。
  UUID+内容 Generation 是缓存 key；同 UUID 内容变化更新原材质绑定派生缓存，静止帧不分配资源。
- set0 相机块增加 camera world position、orthographic view-to-camera direction/type；Scene/Game/Player 每视图、每安全帧槽独立。
  所有声明该 UBO 的 mesh/grid/sky Shader 必须同时核对布局，Preview 的相机也提供相同求值需要的值。
- Point/Spot set0 binding3 与 32×64-byte record 不因 PBR 增长；复用现有世界方向、衰减、选灯和上传服务。
- 新环境描述符选用未占用的 set2，保持生产 set0/1；Selection 是另一 pipeline layout，虽然也用 set2 仍需独立校验布局，不混绑。
  描述符持有 renderer-side 资源，Scene 只发布环境 UUID、数值配置及 Generation，不保存 VkImage/GpuTexture 指针。

实际 binding/偏移实施时以 SPIR-V reflection/static_assert/设备 maxUniformBufferRange、maxPushConstantsSize、descriptor limits 验证。
GPU ABI 变化统一重编译 Shader 与原生调用方；不能热用旧 SPIR-V。原生/托管公开脚本 ABI 本阶段不变。

### 4.2 所有权与失效

| 权威 | 负责 | 不负责 |
| --- | --- | --- |
| Scene/Camera 与序列化 | render profile、环境 TextureRef、环境旋转/强度、视图曝光配置；稳定身份和作者 Revision | GPU 图像、卷积任务、缓存驻留 |
| 原资产编辑协调/AssetManager | 唯一草稿、共享 UUID 值发布、原子保存与依赖失效 | 替每个引用对象克隆材质、标记全部 Scene Dirty |
| 原导入/Artifact/Registry | 环境 float 解码、离线派生输出与依赖、版本/内容哈希、Player 闭包 | 每帧预计算、后台直接修改非线程安全 Registry |
| VulkanTextureSystem/GpuTexture | 环境和材质纹理的上传/驻留、Descriptor、在途引用和延迟退休 | 另一套环境资产数据库或独立全局 Texture Cache |
| Renderer-side 小型 Environment/Display 模块（拟新增） | 绑定完整环境结果、每视图 HDR/display RT 与曝光 pass、格式能力检查；Renderer 只编排 | Scene 命令、项目磁盘编辑、LOD 决策、通用 RenderGraph |
| AssetPreviewService/现有预览 Renderer | 原消费者/预算/代际、preview-only RT 与共享求值；正常 Handle 退休 | 主 Scene 模型调度或另一套曝光/材质权威 |

材质内容改变只影响该材质因子/纹理绑定与必要 batch 派生缓存；不触发 Mesh 上传、全模型重载或全 SceneRenderData 重建。
曝光改变只更新该视图常量，不使材质/IBL 失效。环境 rotation/gain 不重做卷积，只更新采样变换/常量。
环境源/预计算版本改变才失效派生 IBL。旧完整环境可明确标注 Updating 后保留，或用安全环境；不混用不同源代际的半套资源。
关闭/切项目先失效 operation token，再取消/拒绝旧结果，GPU 提交只在完成后退休；Scene 切换不关闭仍有消费者的 Project 预览。

## 5. 法线、UV、双面与负缩放

世界为当前 RH/+Y/-Z 资产坐标；保留导入 UV flip 设置及 Vulkan projection flip，不再任意倒图。
法线贴图约定 +Y；来源 -Y 的转换是显式 importer option，计入导入哈希与版本，不能靠贴图名称猜测。
CPU 已有的 tangent.w 不等于 Shader 正在使用它；首期继续使用**修正后的导数 TBN**，不为 PBR 改整个 GPU Vertex/Chunk 格式。
这不保证与 MikkTSpace 烘焙完全一致，需写成限制；后续若实物测试要求，另立 tangent 贯通批次。

以变换后的 Normal UV 求导：

```text
det = du_dx*dv_dy - dv_dx*du_dy
Traw = (dPdx*dv_dy - dPdy*dv_dx) / det
Braw = (-dPdx*du_dy + dPdy*du_dx) / det
T = normalize(Traw - Ng*dot(Ng,Traw))
h = sign(dot(cross(Ng,T), Braw))
B = h*cross(Ng,T)
Nt = safeNormalize(vec3(decoded.xy*normalScale, decoded.z), vec3(0,0,1))
Ns_front = safeNormalize(T*Nt.x+B*Nt.y+Ng*Nt.z, Ng)
```

Ng 用世界矩阵逆转置；world position 导数含实际非均匀缩放，UV transform 的旋转/镜像/剪切自然进入该 frame。
对 det、Traw/Braw、投影后切线、解码法线检查有限性/相对退化，再归一化；不让 normalize(0) 流入 BRDF。
当前公式缺少 `/det` 的符号，例如 P=(x,y,0)、UV=(-x,y) 应得到 T=-X/B=+Y；纳入独立 CPU+GPU反例测试后再改。
用相对尺度退化判断避免大 UV tiling 被绝对 epsilon 误杀；UV 不可微/奇异时退回 Ng，不以非法大向量伪造 frame。

镜像和双面不能混为一谈：当前 Model 对 winding-reversing transform 强制 no-cull 并设置 double-sided bit，
普通 Mesh 只看材质 double_sided；必须分别测试，不能宣称两条路径已等价。
目标 PBR 路径将 transform parity 与 authored double_sided 分开，有限 pipeline variant 处理 CW/CCW，
真正双面时以正确 gl_FrontFacing 对 **最终映射 Ns** 作 faceSign 翻转。Ng、Ns、采样 TBN 与 face sign 不能各翻一次。
普通 Mesh/Model/实例化/阴影 caster 同样遵守有效面规则；奇异/非有限 transform 不提供可靠 frame，安全拒绝/回退并限频诊断。
保留镜像/非均匀缩放下的点光位置、聚光变换轴和世界 Range 语义，不用法线修复改变灯光 Transform 契约。
Height 仅作为数据保留；新 PBR 显示不把它当 Normal，提示 unsupported 而不改原 UUID/Artifact。

## 6. 标准 Metallic/Roughness 直接光

### 6.1 选定公式

首期为各向同性、单次散射 Cook–Torrance GGX + Schlick Fresnel + separable exact Smith G，Lambert diffuse。
这是常用 Metallic/Roughness PBR 基线，不是完整物理材质，也不宣称能量多重散射/Unity 各 pipeline 逐像素等价。

```text
B = clamp(linear baseColorFactor * decodedBaseColorTexture * optionalLinearVertexRGB, 0, 1)
m = clamp(metallicFactor * sampledMetallic, 0, 1)
r = clamp(roughnessFactor * sampledRoughness, 0.04, 1)
a = r*r                         # GGX alpha；a²=r⁴，不能再错误平方成 r⁸
V = perspective ? normalize(cameraPosition-P) : constantDirectionToCamera
L = normalize(surfaceToLight)
H = safeNormalize(V+L)
NoV=max(dot(Ns,V),0); NoL=max(dot(Ns,L),0)
NoH=max(dot(Ns,H),0); VoH=clamp(dot(V,H),0,1)
F0 = mix(vec3(0.04), B, m)
F = F0 + (1-F0)*(1-VoH)^5
q = (1-NoH*NoH) + NoH*NoH*a*a
D = a*a / (PI*q*q)
G1(x) = 2*x / (x + sqrt(a*a+(1-a*a)*x*x))
G = G1(NoV)*G1(NoL)
fSpec = D*G*F / (4*NoV*NoL)
fDiffuse = (1-F)*(1-m)*B/PI
direct = (fDiffuse+fSpec)*Li*NoL*visibility
```

NoV/NoL≤小阈值直接跳过该无贡献项，H 退化保护，核心求值 FP32。
用稳定 q 表达及 r_min=.04，避免在 D 分母用粗大的统一 epsilon 抹掉低粗糙度高光；边界数值测试后固定 shader/reference 公共常量。
不把 perceptual roughness 和 alpha 存成两份作者值；r=0 文件仍可保存，求值钳制不回写。
材质/灯光/环境值须有限；新 HDR 输出对超 FP16 可表示值作有诊断的有限保护，不截成 1，也不接受 NaN/Infinity。
PBR 的 B 钳制是用户显式切到新 profile 后的求值规则，不回写旧材质；迁移前列出超范围历史值，不能静默把源值改成反射率。

### 6.2 灯、阴影与间接项分工

- Directional：Li=原 linearColor×原 Intensity；PCF 仅乘该灯的直接漫反射和镜面。
- Point/Spot：同一个 BRDF，Li 乘现有有界距离窗与预计算聚光角权重；无额外逐灯场景绘制，无局部阴影。
  Range、零距保护、全角、内外相等硬边及最多 32 灯保持，不改成未经校准的物理 1/d²。
- Ng 用于方向阴影 normal bias/几何一致性，Ns 用于材质照明；阴影不是 AO。
- 本轮路线保留现有几何 caster 限制，不顺带扩为透明阴影项目；Mask 受光/裁剪正确不等于 Mask 投影正确，验收需分开报告。
- AO 首期只乘 diffuse IBL。specular occlusion、bent normals 均未实现，不添加无效开关。
- Emissive 只加一次，不乘阴影/AO/直接光；进入 HDR、受曝光/tone map 影响。不产生 GI，也不自动产生灯或 bloom。
- PBR 环境取代原 `B*.18*AO`，不能新 IBL 上再保留原 ambient 叠加；无环境时选择明确中性默认环境或 0 间接项。

GGX 的 1/PI、V 相关高光、metallic 分能会改变旧画面，即使强度数字不变。因此必须显式按第 9 节迁移，
不以“更物理”为理由自动调低/调高所有旧场景灯、贴图或颜色。

## 7. 基础静态 IBL 与离线预计算

### 7.1 最小资源路线

首期一个 scene-wide 静态环境，无局部探针、box projection 或实时场景捕获。
Scene 保存源环境 TextureRef UUID、rotation、非负 gain；源为显式导入的线性 HDR equirectangular `.texture`。
复用原 TextureAsset/Artifact/Registry，不建立第二套资源库，也不靠绝对路径运行时加载 .hdr。

导入/构建阶段产生 radiance cube、diffuse irradiance cube、specular prefilter cube 和全局 BRDF LUT（均为现有 Texture Artifact 类型）。
派生关系拟在源 Texture Artifact 的版本化可选 environment-build metadata 中记录：角色→UUID、源内容哈希、算法版本/参数。
生成 UUID 复用项目既有稳定子资源规则，以源 UUID+角色绑定，内容变化推进 Generation 而不每次换身份；算法不兼容则有版本记录。
Registry 仍是唯一依赖索引；这些输出是可重建 Artifact，不是新的可编辑材质/环境权威。
旧 Texture reader 保持兼容；未知必需环境 metadata 由发布预检报不支持，不能静默把任意普通纹理猜成预计算结果。

`TextureAsset::validate` 目前 Color/Emissive usage 强制 sRGB；首期环境使用已有 Data+Linear 并附明确环境角色 metadata，
不简单把所有 Color 校验放宽。若以后让 HDR Emissive 纹理可编辑，单独扩展“颜色语义+HDR Linear格式”验证矩阵。
当前 validator 对 payload 字节数不完整推导，增加 float/cube 时必须补每格式 texel 大小、6面×所有Mip范围、乘法溢出及有限 HDR 值校验。

### 7.2 固定约定

| 输出 | 初始建议规格（不是已实现预算） | 内容 |
| --- | --- | --- |
| radiance | 256²×6 RGBA16F，完整 mip | 去除曝光/显示曲线的源环境辐射，用于背景与预过滤输入 |
| diffuse | 32²×6 RGBA16F，1 mip | `E(N)=∫ hemisphere Li(ω) max(N·ω,0) dω`，**包含 PI 积分** |
| specular | 256²×6 RGBA16F，9 mip | GGX importance-sampled prefilter；mip k 对应 r=k/(mipCount-1)，使用 a=r² |
| BRDF LUT | 256² RGBA16F，1 mip，RG保存 A/B | X=NoV、Y=r；相同 GGX/Smith/Schlick 的 split-sum 积分；B/A通道不能颠倒 |

LUT 首期用已有 Rgba16Float，而不为节省少量字节提前扩完整 RG16F 资产格式；alpha/未用通道置确定常量。
specular 最低粗糙度与 LUT 域统一为 r_eff=max(r,.04)；mip0 是该最小粗糙度的近镜面卷积，不能在 LUT 按 .04 而预滤按不一致的 .2。
离线固定 Hammersley 序列/seed；首版卷积/LUT 建议每 texel 1024 samples，离线耗时需测量再定，不进入运行帧。
常量环境 C 应得到 diffuse=PI*C、prefilter=C；这是归一化与重复 PI 的核心测试。

使用：

```text
specularAlbedo = F0*LUT_A(NoV,r_eff) + LUT_B(NoV,r_eff)
diffuseIBL = clamp(1-specularAlbedo,0,1)*(1-m)*B * irradiance(Ns)/PI * ao
R = reflect(-V,Ns)
prefiltered = sampleSpecular(R, lod=r_eff*(mipCount-1))
specularIBL = prefiltered * specularAlbedo
Lo = sum(directLights) + envGain*(diffuseIBL+specularIBL) + emission
```

split-sum 是近似；漫反射使用同一 LUT 的半球镜面能量余量，不再用与粗糙度无关的 `F(NoV)` 将粗糙非金属的漫反射在掠射角压到零。LUT 内容及预计算不变，不加多重散射补偿或镜面 AO。相同 BRDF 约定用于 LUT 生成和运行，不从来源不明的 LUT/Shader 各抄一半。
rotation 逆变换 Ns/R/背景方向，gain 只乘一次，不乘 LUT，不把曝光烧进环境。

specular 预滤令 N=V=输出方向，按 GGX 的 a=r_eff² 采样半向量 H，反射得到 L，对有效 NoL>0 的源 radiance 作 NoL 加权并归一化。
采样 PDF=`D*NoH/(4*VoH)`；源 mip 由 sample solid angle 与 cube texel solid angle 的比值确定并限于有效层级，记录在预计算版本。
BRDF LUT 同样 importance-sample H，累积 `Fc=(1-VoH)^5`、`Gvis=G*VoH/(NoH*NoV)`，
`A=mean((1-Fc)*Gvis)`、`B=mean(Fc*Gvis)`；被拒绝的采样贡献0，分母使用总采样数，不仅是命中数。
NoV=0 端点按统一小正阈值极限处理；GGX/Smith 定义、r_min、PDF、sample count 的改变必须使派生内容/LUT版本失效。

Cube 面序固定 +X,-X,+Y,-Y,+Z,-Z；每面行首为 t=-1，s/t∈[-1,1]，方向表：
`+X=(1,-t,-s), -X=(-1,-t,s), +Y=(s,1,t), -Y=(s,-1,-t), +Z=(s,-t,1), -Z=(-s,-t,-1)`。
equirect UV=`(atan(z,x)/(2PI)+.5, acos(clamp(y,-1,1))/PI)`，源 row0 为北极；查表前归一化。
用六面彩色标记、轴向太阳点、接缝和环境旋转像素测试验证 Vulkan 实际约定，而不凭“OpenGL习惯”再翻一次 Y。

### 7.3 上传与预算

扩展原 GpuTexture/GpuUploadQueue 以接受严格校验的 RGBA16F 2D 和单 Cube 的六面/mip 上传、cube-compatible image/view；
VulkanTextureSystem 继续统一管理 Pending、驻留、Descriptor 与退休，不新建全局环境 Texture Cache。
新增模块只持有原缓存句柄及不可变完整环境绑定，所有面/Mip和LUT就绪才发布；旧环境期间的上传失败不污染已发布集合。
正常显示不做卷积、GPU读回、DeviceWaitIdle，不按每帧重新上传天空。

建议单源 HDR≤4096×2048、编码文件≤64MiB，编码/解码峰值分别核算；float 解码输出约128MiB，另计卷积输入/输出及临时内存，
初始 worker 峰值硬上限256MiB、同时1项、等待队列≤4项且只持有有界请求描述符；读取前查尺寸/字节溢出，超限结构化拒绝。
上述环境GPU输出合计约8.55MiB（两份完整256 cube、32 irradiance、256 LUT，不含对齐）。
每项目同时保留当前/待发布环境各1套（LUT共享），源CPU结果发布/取消后释放，不按视图复制纹理。
统一纹理上传预算内分批输送明确的 face/mip regions；单 region 无法满足上传上限时拆行或明确拒绝，
不得复制前一轮 Model 预览的永久“Waiting预算”缺陷。预算与安全退休同时计费，换环境高峰不绕过总驻留限制。
这些是实施初值，需性能数据调整，不是本轮实测或性能收益承诺。

程序天空与 IBL 不默认互相推导：初期提供显式、中性、无烘焙太阳的内置环境，旧 procedural sky 留 Legacy。
PBR 默认背景采样同一环境；需要保留程序背景时标注“背景与 IBL 不一致”。不每帧把方向光太阳烘进环境，
外部 HDR 自带太阳时也不暗中去除；用户须了解直接太阳和贴图太阳可能叠加的限制。

## 8. HDR Pass 顺序、UI 与资源所有权

### 8.1 新 PBR 视图顺序

```text
方向阴影 depth（原系统，线性数据）
  → Scene/Game 各自 HDR：Sky + Opaque/Mask Mesh/Model + Blend Mesh/Model
  → [未来启用真实 MSAA 时：HDR color resolve；本轮保持1x]
  → 曝光：sceneLinear * exp2(exposureEV)
  → SDR tone mapping → display-linear → display SRGB attachment
  → Grid/世界调试线（display颜色、只读原深度）
  → World Space Canvas（Unlit、不曝光、只读原深度）
  → Scene 选择mask/描边；Game ScreenSpaceOverlay UI
  → Editor ImGui显示/编辑器Overlay，或Player present
  → 最终显示编码/Present
```

曝光首期仅手动 EV compensation，0EV=乘1；不自动测光、不引用 Lux/Lumen、不暗中随镜头调整。
首期作者配置由 Scene render settings 唯一保存 profile、environment 和 exposureEV；Game/Player 消费它，Scene 视图默认跟随。
若提供 Scene 观察曝光 override，它只属于显式标注的 Editor 视图会话，不回写 Camera/Scene，不成为第二份作者配置；
每视图常量仍独立，Preview使用自己的固定配置，不借当前Game槽。
曝光必须在累加全部直接/间接/Emissive 与透明混合后执行一次。
选择固定公开公式的 fitted filmic 曲线作为首期默认：
`T(x)=clamp((x*(2.51*x+.03))/(x*(2.43*x+.59)+.14),0,1)`，逐RGB、输入x≥0。
它是常称 ACES-fit 的近似曲线，**不是完整 ACES/RRT/ODT 或 ACEScg 管线**，高饱和色相偏移是已知限制。
代码/文档固定命名 FilmicFit v1，不把“ACES”做未经实现的全套能力标签。Legacy 使用原 clamp/no-tone-map，不套此曲线。
EV 首期建议[-16,+16]有限；输入/FP32中间计算有范围保护，HDR RT 不允许 INF，不能通过 clamp 到1伪造 HDR。

透明在 scene-linear HDR 中按原 straight alpha 合成；先求带光照的RGB，再由硬件乘 coverage，不能Shader又乘alpha导致双重预乘。
Mask cutoff 在材质采样后、曝光前判定；显示变换不改变 Alpha，不为字体/Mask做 gamma。
保留现有透明排序限制，禁止 tone map 每个透明 draw 再混合；如需要统一排序另列小批次，不把本方案宣传为 OIT。

World UI 默认明确选择“显示参考 Unlit，不参与曝光”，不是“因为在世界中就必须受曝光”。
它继续被场景深度遮挡、按原规则裁剪/排序/交互，不写主深度、不进入 Hi-Z；与透明模型精确交错仍有限制。
保留其双视图矩阵、Canvas正面和镜像规则；不能因改变 pass 顺序更改 UI 命中或 Collider 输入语义。
Grid 和描边曝光前后颜色不变，但仍须正确做一次 sRGB UI 边界转换，不能保留硬编码gamma数值再重复编码。

### 8.2 RT 与同步

拟在现有 VulkanOffscreenRenderTarget 上增加明确格式/用途创建参数，或由小型 ViewDisplayTarget 组合现有目标，
不把其 color_format 全局改成浮点而遗漏 ImGui/Preview/UI 用户。

| 资源 | 格式/用途 | 所有权/同步 |
| --- | --- | --- |
| 每视图 scene color | RGBA16F，attachment+sampled；默认1x | 原Renderer-side视图资源，保留resize generation/last-use机制；不得假定帧提交后就可销毁 |
| 每视图 depth | 原深度格式，1x | 主几何写，Hi-Z/World UI/Grid/selection按原约定只读；display RT借用或显式安全共享该深度，不复制产生另一权威 |
| 每视图 display color | R8G8B8A8_SRGB，attachment+sampled | 曝光/tone map写，UI加载混合；ImGui注册此图而非HDR图，最后采样仍按原Handle生命周期 |
| 曝光/view constants | 显式16字节对齐块 | 与原view×安全frame/image槽保持一致；Scene/Game不能互相覆盖；Preview独立view参数 |
| 环境/材质资源 | 上文的Linear/SRGB纹理及Descriptor | 原TextureSystem统一缓存、上传完成票据与延迟退休 |

RGBA16F 须检查 sampled、linear filter、color attachment **及blend**能力；sRGB display 须检查附件/采样/混合。
缺能力给结构化Unsupported或明确留Legacy，不静默降成LDR还声称HDR。Swapchain非SRGB设备需显式最终编码路径；
Editor必须先将整页UI合成到线性可正确混合目标，再编码到UNORM swapchain，不能只修player_present而遗漏ImGui。
若该后备路径未交付，明确报不支持新显示配置，禁止默默继续输出错误色彩。

新增HDR附件写→fragment sample、display写→ImGui/present sample、共享depth写→只读的layout/access/stage依赖，
不能依赖queue顺序代替Vulkan内存屏障。ModelDrawPass中途结束/恢复render pass的load兼容性也需更新。
单个视图目标如果沿用现有跨帧复用，应以原队列顺序、显式barrier和实际完成串行证明安全；
若改为帧槽RT则同时更新UI descriptor选择并核算倍增显存，不能用“UBO有帧槽”证明RT也隔离。
多视图目标不共享可写HDR/display图；readonly环境/LUT可共享。

1x下每视图新增RGBA16F HDR约8B/px，原RGBA8改作display约4B/px，depth沿用。
1920×1080约新增15.82MiB/视图（相对旧单LDR），两视图31.64MiB；若独立帧槽或MSAA需另乘实际驻留份数。
不因为ProjectSettings有msaa_samples就宣传已有MSAA；首期固定1x。以后启用必须检查浮点/深度共同sample count、
resolve颜色及World UI/Hi-Z深度读取策略；不是只改rasterizationSamples。
resize/swapchain/项目关闭按原安全点解除UI引用并退休HDR/display整套资源，不在普通调参帧分配Pipeline/Buffer或全局等待。

## 9. 旧 Scene、材质与发布兼容

1. **显式渲染profile**：拟在原Scene渲染配置加入版本化 `LegacyForward`/`PbrLinearHdr`，缺省字段读取为Legacy。
   新模板在PBR交付后显式写PBR；现有Scene不自动升级。Scene revision只因用户改配置推进，打开文件不自动保存。
   `ProjectColorSpace::Gamma/Linear` 目前只是持久化设置，不把它当可靠历史渲染模式；PBR要求Linear，冲突要提示并由用户显式选择。
2. Legacy 保留原BRDF、.18 ambient、LDR、旧sky/法线/Height兼容显示；不混入IBL或新曲线。
   共享输入/安全校验可复用，但数学行为改变只在PBR路径生效并有两套基线测试。不是长期复制两套完整Renderer。
3. 原方向/局部光颜色与强度数字不改；PBR场景可显式重新布光，但不写自动Lumens/Lux换算或未验证的强度迁移系数。
4. `.mat` 拟升级v3承载emissive HDR RGB、normal_scale、occlusion_strength及明确颜色语义；兼容v1/v2。
   旧材质有Emissive图时默认factor=1、无图默认0，normal/AO强度默认1；不把旧图发光默认为0导致消失。
   HDR/高级字段只能在Shader链已贯通后显示；旧BaseColor有限超范围值保留并提示，新PBR反射率编辑有明确范围，用户确认才归一化。
5. 导入`.material`已保存的因子由新PBR消费，无需为接线强制重导所有模型；改变法线来源规则/环境导入时，才按内容/设置哈希重建相关Artifact。
   旧format、UUID、稳定材质槽和对象覆盖优先级不变；共享资产内容不自动克隆或污染Scene Undo。
6. 新Scene配置/材质格式与环境metadata升级必须有read/write回归和拒绝未知必需版本规则，旧Player不能静默猜新数据。
   新Player继续读旧包所需分支；新包Manifest声明render profile/最低渲染能力版本，并完整携带对应SPIR-V和环境派生闭包。
7. 不自动改`.meta`或重写Registry，不将源.hdr路径带入运行包；环境Missing保留UUID，Preview/Editor可回退，正式发布缺依赖则Preflight报错。
   Shader include属于构建依赖，运行包加载编译结果；新增include要加入真实增量编译依赖，不能只复制源码include到Data/Shaders。

## 10. 材质球、Model 预览与缩略图

保留 AssetPreviewService、Provider、预算/失败/消费者策略及原Renderer/Handle退休，不再建一套离屏引擎。

- 材质球：继续固定球、相机、灯、背景，提供固定中性IBL、0EV/固定FilmicFit；共享Surface采样、GGX、IBL与显示函数。
  不使用当前Scene灯/阴影，不宣称与任何场景一样。preview相机含真实V，球scale固定时也不把错误normal矩阵扩散到任意模型。
- Model缩略图：当前简化路径必须明确标注，不能把它算入“正式PBR预览已支持”。拟独立小批贯通真实材质/UV/法线输入后，
  调用同一surface/lighting/display include；移除自身Reinhard+pow链。只用原完整几何准入结果，不改LOD/半上传发布/主Scene需求。
  若因预算/数据缺失保留简化模式，Key与UI模式都明确区分，不能静默降级成“真实材质Ready”。
- Texture缩略图：数据图显示模式与颜色图采样解释分离；HDR源图缩略图的tone map只影响该图片显示，不作为环境/材质加载结果。
  float Artifact支持与正式上传分开验收；不能用源文件fallback掩盖Player漏包。
- Key加入render profile、BRDF/display/provider版本、固定环境UUID及其依赖Generation、曝光和preview设置；
  已有content_generation覆盖未保存材质草稿，相关贴图变更只失效依赖Key。
- 草稿Preview/Commit/Cancel仍走原材质发布；取消重新发布Before并推进单调Generation，旧任务不能覆盖新状态。
- HDR中间图及display图均计入预览GPU预算/退休，不按旧RGBA8字节估计；尺寸沿64/128/256/512分档，
  在原128MiB级GPU/离屏预算中核算真实附加字节。Inspector优先、共享消费者、宽限、稳定Failed和取消规则不变。
  不放宽Model单请求8MiB完整几何限制来“支持PBR”，无容量为Waiting，确定性格式/硬上限为稳定Failed。
- 材质数值/曝光改变只改常量与请求Generation；pipeline按profile/format/blend/cull有限组合缓存，
  不把材质UUID、粗糙度、曝光、缩略图尺寸加入无限pipeline变体Key。不在UI draw读盘、等待GPU或新建目标。

## 11. 分批文件范围与验收门槛

以下均为**后续拟修改范围**，本轮未修改其中的生产文件。每批先保留已有工作区差异，不以HEAD整份diff计算本批成果。

| 批次 | 主要文件范围 | 交付/验收门槛 |
| --- | --- | --- |
| A 契约/兼容基础 | `src/scene/Scene.cpp/SceneRenderData.h`、`src/core/ProjectSettingsService.*`；拟新增纯值render profile/display settings；`tests/scene`/`tests/assets` | 旧Scene缺字段保持Legacy；新profile显式选择；项目色彩设置冲突可诊断；颜色分段函数/黑白灰/alpha无转换 |
| B 因子/法线 | `src/assets/MaterialAsset*`、`material/CpuMaterialAsset.*`、`artifact/ModelArtifact.cpp`、`scene/ModelInstance.*`；`VulkanRenderer.*`、`VulkanModelDrawPass.*`、`VulkanTextureSystem.*`、`ModelMaterialFlags.h`、`shaders/material_surface.glsl/mesh.vert`；原Panel/协调/Drawer小改 | authored/导入因子到GPU；push/instanced/indirect布局全覆盖；镜像UV/负缩放/双面/退化有像素与数学测试；v1/v2默认不变 |
| C HDR/display | `VulkanOffscreenRenderTarget.*`、`VulkanSwapchain.*`、`VulkanRenderer.*`；拟新增`src/rhi/vulkan/VulkanViewDisplaySystem.*`与`shaders/display_transform.glsl`/`view_display.frag`及fullscreen顶点；原Grid/selection/UI pass接点 | HDR>1保留、EV倍增、显示编码一次；两视图独立；World/OverlayUI、文字/网格/描边曝光不变、遮挡不变；resize/frames-in-flight Validation |
| D GGX直接光 | 拟新增`shaders/pbr_lighting.glsl`，拆分shared surface输入与光照main；mesh/material preview相机块及CMake include依赖；原LocalLight/DirectionalShadow测试扩展 | CPU reference与正式Shader一致；0/1/8/32/超预算灯；方向阴影只遮方向项；普通Mesh+实际导入Chunk所有draw路径受光；不改灯单位/预算 |
| E HDR环境/IBL | `TextureAsset.*`、`TextureMipGenerator.*`、`artifact/ModelArtifact.*`、原import事务/Registry依赖提交；拟新增`src/assets/texture/EnvironmentPreprocessor.*`；`GpuTexture.*`、`GpuUploadQueue.*`、`VulkanTextureSystem.*`；拟新增`VulkanEnvironmentSystem.*` | float/Cube格式及字节验证、确定性卷积/LUT；常量环境/六面/接缝；分批完整发布、预算、取消及旧代际拒绝；无需运行时源图/卷积 |
| F 编辑与预览 | `AssetInspectorPanel.*`、`MaterialAssetEditCoordinator.*`、材质/灯光Drawer共享颜色helper、`EditorI18n.h`；原Preview Types/Providers/Service，`preview/VulkanAssetPreviewRenderer.*`、ModelPublication；预览Shader | 不重复编辑器/加载器；共享材质全部引用更新；Cancel/失败草稿；球/Model标注真实模式；Key/预算/消费者/Handle退休回归 |
| G Player与集成 | `PlayerBuildPreflight.*`、`PlayerDependencyCollector.*`、`PlayerDataBuilder.*`、`PlayerBuildService.*`、`player/PlayerRuntimeContext.*`、`PlayerManifest.*`、CMake shader/install及`cmake/VerifyPlayerPackage.cmake` | 包内环境闭包/Shader与profile版本一致；移除开发路径后独立Player运行；旧Scene/材质/包兼容、编辑→保存→重开→发布一致 |

B批的材质常量/格式接线可先在Legacy不启用新值，供PBR使用；C批可用受控HDR测试图先验显示，不等待完整IBL。
F批不得在B/C/D尚未接通时先显示无效果的新选项；A-G每批必要时再拆“小数据测试→GPU接线”，不一次扩大成Renderer重写。

### 11.1 测试矩阵

现有可复用测试：`TextureColorSpaceTests`、`MaterialAssetWorkflowTests`、`MaterialInspectorWorkflowTests`、
`ModelArtifactTests`、`ModelInstanceTests`、`PointLightValidationTests`、`LocalLightViewBuilderTests`、
`DirectionalShadowMaterial/ViewBuilder`、`VulkanDirectionalShadowSystemTests`、`MaterialPreviewProviderTests`、
`ModelPreviewValidationTests`、`TexturePreviewValidationTests`、`AssetPreviewService/ApplicationSessionTests`、
`MaterialWorkflowPublicationTests`、`RuntimeUIRotationValidationTests` 与World Canvas相关回归。
实际CTest注册名以CMake为准，不把源文件名误当可执行测试名。

后续新增专门PBR/显示/环境测试，至少包括：

1. CPU数值：sRGB阈值往返、.18/.5基准、alpha不变；r=0/.04/1、m=0/1、NoL/NoV近0、零距、H退化、NaN/Inf拒绝。
   GGX reference参数化比较，验证metal无漫反射、非金属F0=.04；检查因子/采样默认及AO/阴影/Emissive影响范围。
2. 法线：UV0/1及missing fallback、旋转/非均匀/负UV tiling、父级负缩放和shear、单/双面、奇异UV、零法线与Height限制。
   平坦图应等同几何法线；已知±X/±Y切线法线受光方向正确；不以“没有NaN”替代方向正确性。
3. 纹理/环境：真实HDR>1保存加载、六面/mip完整范围与浮点格式、损坏/丢面/溢出拒绝；常量环境PI测试、方向/旋转和LUT端点。
   重导/删除/替换/多消费者/上传中关闭；旧Generation不发布，未全部上传不Ready，预算不无限延期。
4. GPU像素：生产SPIR-V、普通Mesh、实际Assimp导入多Chunk/共享材质、indexed/instanced/indirect分别验证；
   相机移动高光随V变化，正交镜头V一致，0灯不残留；方向阴影与无阴影Point/Spot同时存在，AO不误遮直接高光。
5. HDR/display：RGBA16F读回2/8/16等>1值；EV+1曝光前恰为2倍、tone map后非线性；最终sRGB码值一次编码。
   sRGB/UNORM swapchain模拟或实际fallback；Scene/Game不同曝光/环境不串槽；透明HDR混合顺序reference、Mask边缘及深度。
6. UI/辅助：相同文字/UI色/选中橙色在EV-4/0/+4的显示值不变，背景/受光表面应变；World UI依然遮挡且Unlit；
   Grid不污染Hi-Z，Selection仍按原mask；Overlay无需相机，不因Game相机Missing出现曝光旧图。
7. 编辑/兼容：v1/v2/v3、旧Scene、Prefab/UUID/Model槽覆盖、共享材质即时发布/Cancel；资产内容不推进Scene Revision，绑定仍Undo。
   同图跨颜色/数据语义不静默改全局导入配置；保存失败留旧文件和草稿，缺失保原UUID。
8. Preview/Player：相同固定fixture下材质球和正式renderer同参数比较；Model简化模式不得混淆；草稿/依赖/环境变化后旧图不覆盖新Key。
   隔离项目经正式发布服务打包，移开源码Assets/开发缓存后启动，检查包内shader/hash/环境依赖；Player不得引入Editor Preview服务。
9. 生命周期：两视图×乱序acquired image、resize、Scene/Project切换、Play/Pause/Step/Stop、shutdown；
   Vulkan synchronization validation检查descriptor/layout/use-after-free，固定release serial断言退休安全。

### 11.2 性能与构建验收

每批跑相关CTest及Shader编译；生产路径受影响时构建SenTwinEditor/SenTwinPlayer Debug，编辑器托管依赖沿原构建，
不改脚本ABI。最终另构建Release测量目标，不拿Debug FPS与Release混比。
真实Vulkan不可执行时明确写未执行，不以CPU测试、旧报告或Shader编译冒充GPU通过。

同分辨率/相机/布局/配置与后台状态对比Legacy、PBR直接光、PBR+IBL，灯数0/1/8/32，并测Scene/Game双视图和Preview可见/不可见。
记录CPU选灯/常量更新/录制、GPU几何/IBL增量/display/辅助UI各阶段ms、draw和descriptor更新数、RT/纹理/退休峰值字节。
IBL首期每像素约diffuse cube、spec cube、LUT各一次采样；display每视图一次全屏pass，不按灯新增整场景draw。
初始建议display在1920×1080单视图GPU≤0.3ms作为待测目标，非交付保证；若未达标先测带宽/格式，不直接扩RenderGraph或改LOD。
静止帧不得新增IBL构建、纹理全量扫描、磁盘保存、材质pipeline增长；数值拖动不创建新pipeline，资源池/退休量必须最终回落到有界状态。
保留旧空Scene FPS问题的独立诊断：本设计既不解释也不宣告修复此前EditorUi残余，不把新PBR成本混入原问题基线。

## 12. 当前结论、限制与参考

**已有并应复用**：独立材质资产、参数/贴图Inspector、原资产事务/保存/UUID、共享更新、真实对象/Model槽绑定、
Missing回退、GPU材质球、统一Point/Spot Forward直接光与方向阴影、原Preview需求/预算/取消、Player资源闭包。

**尚未交付**：标准GGX、基础IBL、场景HDR/曝光/统一tone map、完整Model材质缩略图与统一颜色控件。
本方案的资源预算、文件范围、公式和迁移策略都属于拟实施内容，本轮未跑构建、CTest、GPU或Release测量，未修改渲染。
资产内容Undo、HDR显示器输出、自动曝光、GGX多重散射、完整MikkTSpace切线贯通、精确交叉透明、动态反射、GI及高级材质仍为明确边界。

Unity官方参考（查阅日期2026-11-02）：

- [Linear/Gamma工作流](https://docs.unity3d.com/6000.0/Documentation/Manual/LinearRendering-LinearOrGammaWorkflow.html)：采用正确输入/输出边界，而非仅把项目设置标签改成Linear。
- [TextureImporter.sRGBTexture](https://docs.unity3d.com/6000.0/Documentation/ScriptReference/TextureImporter-sRGBTexture.html)：颜色图采样解码与法线/数据/HDR的Linear解释分离。
- [RenderTexture.sRGB](https://docs.unity3d.com/cn/6000.0/ScriptReference/RenderTexture-sRGB.html)：附件写入与采样转换成对定义，避免手动重复编码。
- [Standard Shader Smoothness（历史版本）](https://docs.unity3d.com/es/530/Manual/StandardShaderMaterialParameterSmoothness.html)：只用于说明Unity smoothness/贴图通道与SenTwin roughness不是同一存储协议；不作为URP/HDRP算法依据。

下一步应先确认本方案的Legacy显式迁移、固定FilmicFit、World UI不曝光与静态环境范围，再按批次实施；本设计阶段无需手动验收。

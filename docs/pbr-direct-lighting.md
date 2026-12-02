# SenTwin Metallic/Roughness 直接光 PBR

2026-11-03。接续 [颜色空间](material-color-space.md)、[法线/TBN](normal-tangent-space.md)、[HDR 显示](hdr-display-pipeline.md)。
本批实现直接光，不实现 IBL；不改用户 Scene、资产 UUID、格式、灯光单位、距离窗、聚光规则或 Chunk/LOD/Hi-Z 调度。
不暂存、不提交。以下区分实现、自动证据和等待反馈的集中手动验收 A。

## 1. 统一公式

正式 `material_surface.glsl` 与材质球都 include `pbr_lighting.glsl`；Directional、Point、Spot 调用同一函数。
选择各向同性单次散射 Cook–Torrance：Trowbridge–Reitz/GGX D、精确 separable Smith G、Schlick Fresnel、Lambert diffuse。
不是 Schlick-GGX 的 k 近似，也不是多重散射 GGX，不宣称与 Unity Built-in/URP/HDRP 逐像素相同。

所有颜色/光照在 linear sRGB/Rec.709 primaries 计算。B 是现有因子×已解码 BaseColor 贴图×可用顶点色后的反射率，求值 clamp [0,1]，不回写旧资产。
Metallic m clamp [0,1]，perceptual roughness r clamp [.04,1]；文件可保存 r=0，但求值采用 r_min=.04。
法线 N 使用已有逆转置/归一化/导数 TBN；Normal 槽仍用自己的 UV Set/Transform、+Y green 和镜像/双面规则。

```text
alpha = r²                       # GGX alpha；alpha² = r⁴，不是 r⁸
V = normalize(cameraPosition - P) # surface -> camera
L = normalize(surfaceToLight)
H = normalize(V + L)
NoV = max(dot(N,V),0); NoL = max(dot(N,L),0)
NoH = clamp(dot(N,H),0,1); VoH = clamp(dot(V,H),0,1)
F0 = mix((.04,.04,.04), B, m)
F = F0 + (1-F0)*(1-VoH)^5
q = (1-NoH²) + NoH²*alpha²
D = alpha² / (PI*q²)
G1(x) = 2*x / (x + sqrt(alpha²+(1-alpha²)*x²))
G = G1(NoV)*G1(NoL)
fSpec = D*G*F / (4*NoV*NoL)
fDiffuse = (1-F)*(1-m)*B/PI
direct = (fDiffuse+fSpec)*Li*NoL*visibility
```

GPU 将 `G/(4*NoV*NoL)` 分析约去 NoV/NoL，等价为：

```text
Vsmith = 1 / [(NoV+sqrt(alpha²+(1-alpha²)*NoV²))
               *(NoL+sqrt(alpha²+(1-alpha²)*NoL²))]
```

避免在分母塞一个过大 epsilon 来压平光滑表面高光。F 的五次方用乘法；不再用 `pow(NdotL)` 冒充正式 BRDF。
N/V/L 安全归一化，零向量/非有限输入返回无直接贡献；NoV/NoL≤1e-6 或退化 H 也不求奇异项。
r_min、稳定 q 和 FP32 中间值保持低粗糙度有限；最终 radiance 沿 HDR 契约保护到 [0,65504]，不在1截断。
非金属有介电高光和漫反射；金属漫反射为0、镜面为 BaseColor 着色。此单次散射模型在粗糙金属上会损失能量，没有多重散射补偿。

## 2. 光、环境回退、阴影和兼容

- Directional Li 仍为原线性色×原相对 Intensity。PCF 只乘该灯直接项；NormalBias 用未贴 Normal Map 的基底法线，
  即现有平滑顶点逆转置法线（非法时才用导数几何回退），不把它误称为每三角形严格面法线。
- Point/Spot 保留 `(max(1-(d²/R²)²,0))²/(1+d²)` 的 Range 距离窗、原零距保护和预计算 cone smoothstep/相等角硬边。
  未改 Lux/Lumen、1/d² 标定或聚光全角规则；两类合计最多32灯，仍为有界 per-pixel loop，没有逐灯整场景重绘。
- AO 只影响下面的简单漫反射环境回退，不乘直接光或 Emissive。Emissive 贴图在最后独立加一次，不受方向阴影或 AO 压暗。
- **IBL 尚未完成**。过渡回退明确为 `B*(1-F0)*(1-m)*.18*AO`，这是 diffuse-only 常数照明近似，
  不是天空采样、反射环境、irradiance cube 或 IBL；没有间接镜面。金属在没有合适直接反射方向时很暗是本阶段边界。
  后续 IBL 应替换该项，不能叠加两次 ambient。
- 本次用户明确要求升级“当前简化高光”，故本批统一替换正式 BRDF，不保留两套 per-light 算法，也不新加无效果 profile 开关。
  旧文档中拟议的独立 Legacy BRDF profile 本批没有实施。`LegacyClamp` **只是显示算子**，不是旧 BRDF 开关。
  灯强度/材质数值、Scene v6/display v1、`.mat` v2/兼容v1均不改；因此旧画面会变（含1/PI和视线/金属分能），不静默重标定灯光来掩盖变化。
- 不增加 Normal Strength、Emissive factor 或 AO strength 控件。原 CPU 导入字段中尚未贯通正式 GPU 的这些因子仍是限制，
  本批只保证现有可用纹理/因子路径；不把“CPU能存”写成“GPU全部支持”。
- Alpha Opaque/Mask/Blend、独立 UV0/1、Normal TBN、工业 no-cull/双面与 Missing 语义回退沿原链路。
  方向阴影仍保留原 caster 的透明/Mask 局限；Point/Spot 不产生阴影。

## 3. 相机、实际绘制与布局

正式相机块尾部追加16字节 `camera_position`：xyz 为世界位置、w=0。
Scene 来自 EditorCamera，Game/Player 来自对应 GameCamera，仍各有自己的安全 image/frame 槽 UBO。
CPU `sizeof=288`、`offsetof(camera_position)=272` 有静态断言；mesh vert/frag 同步重编译。
Grid/Sky 只读取旧前缀，偏移不变；没有逐像素 inverse(view)，未扩 Vertex/InstanceBuffer/物体 push constants、Artifact 或托管 ABI。
w=1 可表示固定 direction-to-camera，GPU回归验证了该数学分支；本批未增加公开正交 Camera 编辑/API 能力。

普通 Mesh 的 push-constant、Model indexed/instanced、Chunk/选择后的 LOD、indirect 与现有 indexed fallback
都由 `VulkanRenderer`/`VulkanModelDrawPass` 使用同一 mesh pipeline 和对应相机 set0。没有为 PBR 再造模型提交服务或几何缓存。
实际导入夹具仍经过 Assimp 生成两个 Chunk，然后逐条 indexed、instanced、indirect 读像素。
该夹具不运行完整工业流式/Hi-Z/LOD 调度，不能把它包装为工业性能或每种 LOD 调度的端到端验收。

## 4. 材质球与正式显示共享

正式材质球继续用 AssetPreviewService、固定球/固定白色方向光、纹理系统、预算/Generation/消费者和 Handle 退休。
预览相机块从96扩到112字节，尾部为实际 fit/orbit 相机 position；不借 Scene/Game UBO。
固定球的方向光仍用原 material preview 强度1，方向沿原 PreviewLighting；环境回退与正式路径同式。
它用于比较材质，不承诺与任意 Scene 的相机/灯光/阴影逐像素相同。

为了保留 HDR 高光与正确 Blend，材质球不再直接写 LDR：

```text
原 Preview backend 的临时 RGBA16F（不支持则RGBA32F）+depth
  -> 共享正式 surface/GGX，在线性HDR中透明混合
  -> 复用 VulkanViewDisplaySystem / view_display.frag，固定0EV + FilmicFit
  -> 原 Preview UNORM 显示目标（保存 display-linear） -> ImGui 最终 sRGB 编码
```

正式 Scene 的 display SRGB 附件是 encode/sample-decode 存储往返；Preview 现有 UNORM 目标不做这次往返，
但两者显示函数/输出语义相同，不能对 Preview 再手工 Gamma；8位linear与8位sRGB的存储量化精度不同。
没有每片元先 tone map 再混合，也没建第二套渲染引擎。

原显示模块仅扩展为“已有 image/framebuffer + 已由预览 Owner 管理的 source set”入口。
一个共享 display pipeline，材质 pipeline 继续最多4种 alpha/cull variant；参数拖动或大小变化不重建 pipeline。
Shader 字节沿 Renderer 启动时现有加载入口缓存，不在 Inspector draw 读盘。
临时 HDR 复用 backend target/descriptor，而不是另起纹理管理器；预算先保守预留24B/px（RGBA32F+最宽深度），
加原显示目标8B/px，单请求超硬限返回 RequestTooLarge，不用无限 BudgetExceeded。
准备就绪后按实际HDR格式计入原 `gpu_image_bytes`，不能因未进cache绕过预算。
完成 Fence 后在原 completed_output 释放临时 HDR；取消/旧结果则在原 retire/collect 安全点释放。重复完成不重复扣字节。
backend 成员声明顺序保证其寿命晚于持有临时 HDR 的资源析构；无 DeviceWaitIdle、GPU同步读回进生产帧。

离线 CPU fallback 保留“CPU approximate”标签（解析球、采样/背景仍近似），但移除了旧 pow 高光，使用 double CPU GGX参考和同一 FilmicFit公式。
Model 缩略图的独立简化 Shader 不在本批“材质球”范围内，仍不宣称是真实材质 PBR 结果。
服务没有跨进程持久 GPU 缩略图，本次重启新构建后不会从旧进程取旧 BRDF 图片；现有内容/依赖/编辑 Generation 规则不变。

## 5. 自动验证

- `build/sentwin/pbr-final-build.log`：SenTwinEditor、SenTwinPlayer Debug、CompileShaders 与核心测试目标成功。
  原构建依赖的 ScriptCore/ScriptHost/ScriptCompiler/ScriptTests Debug 同步成功，0警告/错误；没有公开脚本ABI变化。
  `pbr-preview-cancel-build.log` 是最后补充临时HDR取消回归的测试重建记录，生产源码未因此再次变化。
- `pbr-final-ctest.log`：**22/22相关CTest通过，13.29秒，0跳过**。
  覆盖PbrLighting、PointLightValidation、ModelPreviewValidation、VulkanAssetPreviewRenderer、MaterialPreviewProvider、
  ViewDisplaySettings/Validation、TextureColorSpace、SurfaceNormal、MaterialAsset/InspectorWorkflow、LocalLightData/ViewBuilder、
  DirectionalShadowMaterial/ViewBuilder/System、Runtime/World UI、PlayerDataBuilder/BuildPreflight/BuildService/Startup。
  不是全仓库CTest通过声明；此前Inspector截图/资源类遗留失败未在本批改基线或隐瞒成全绿。
- `pbr-repeat-ctest.log`：CPU BRDF、正式mesh像素、预览像素3项各重复5轮通过，8.34秒；不是15种不同测试。
- `pbr-last-gpu-ctest.log`：实际GPU为 **NVIDIA GeForce RTX 3060 Laptop GPU**。
  正式Mesh/预览/显示3个夹具的 synchronization Validation 错误均0；各夹具另有2条既有Steam Layer JSON缺失loader报错，未屏蔽。
  GPU readback/Fence等待只在测试，不进生产帧。

CPU参考使用独立double运算和未约分Smith G，而GPU用约分visibility形式。
有正面灰介电 `(.48/PI diffuse + .01/PI specular)`、纯金属 `B/(4PI)` 的解析锚点、r_min、视线变化、掠射角/零向量、
BRDF互易性和粗糙表面的确定性半球积分（单次散射反射不超过入射约束）。不是仅断言“没有NaN”。

正式GPU验证M=0/.5/1、R=0/.04/.2/.5/1、正视/斜视/掠射，逐个对照CPU值，
indexed/instanced/indirect各执行；Scene/Game模拟各持独立6个camera缓冲，换Game视点后Scene高光不变。
已有Normal UV1/独立Transform、镜像/非均匀/双面/退化UV、平坦Normal、真实导入2Chunk无Tangent及色彩/Alpha/packedMR回归全部保留。
新增AO=0仍有直接光、方向阴影不灭Emissive/Point、恢复方向光只加对应项的像素检查。
正式PBR输出大于1的高光后，**实际采样该浮点图**进入正式display pass，EV -4/0/+4与sRGB像素对照通过，不只在CPU计算曝光。
原灯光夹具仍覆盖0/1/32/超预算、稳定选择、Range窗、Spot内/外/相等/宽角/零距、混合灯种以及多image/view。

预览不只检查“有颜色”：固定平面在默认和另一个orbit相机下，按实际inverse VP求中心交点和真实预览位置求V，
CPU GGX+FilmicFit与正式材质球Shader逐通道对照（8bit目标±1）。Blend用例验证先混HDR背景再tone map。
原红/绿Model和材质预览各506像素，球输出正常；这些计数不冒充球/工业模型所有像素与任意Scene一致。
共享display pipeline仅1份，原材质variant缓存保持有界；硬预算拒绝不录制、不建材质pipeline，临时HDR完成/重复完成/过期发布拒绝后字节正确回收。

精度：原普通颜色/法线/衰减绝对误差2e-4未放宽；只有新的高动态GGX对照采用每通道 `2e-4+abs(reference)*5e-5`，
避免用LDR绝对误差拒绝>1000的合法峰值。RGBA8 sRGB硬件解码继续沿原单独5e-4 RGB容差，Alpha保持原2e-6。
首次packedMR像素出现高光角度FP32误差放大，颜色语义夹具改为精确对齐V/L，而非放宽旧测试；
首次新增阴影夹具在projection Y flip后落在阴影UV外，补正确world-to-shadow平移，未修改生产PCF来让测试“变暗”。

正式mesh SPIR-V与 `Player/Debug/Data/Shaders` SHA256一致：

- vertex：`5CE7D43DE159F925266824ED92C8D426612D1307F82ECF19E49F7B99F6FA2F1B`
- fragment：`6085A59638579877186D4549ECE45D8F44F57116EF319A8B159F32BBBFDF83B5`

本批未执行Release性能、完整工业模型窗口/全部LOD调度矩阵、独立发布Player的PBR视觉、多驱动或全DCC法线bake一致性；
旧局部光Release微基准不得拿来充当新GGX成本，也不宣告原空Scene FPS问题已解决。
正式方向阴影和UI基础回归通过，不等于补齐原透明caster/OIT/IBL缺口。手动视觉仍待下面一次集中验收A。

## 6. 集中手动验收 A（本批完成后一次执行）

使用本次 Debug 构建重新启动 SenTwinEditor，打开测试工程；创建并另存一个新 `PbrDirectA.scene`，不要覆盖正式工作 Scene。
无需清 Library、删 `.meta`、全模型 Reimport，也不要改变全局色彩管理。材质内容尚无资产 Undo，绑定仍有 Scene Undo。

1. Scene 工具栏“显示”选择 FilmicFit、作者曝光0EV，关闭 Scene View 覆盖。
   创建地面 Plane `(0,-1,0)`、Scale `(12,1,12)`；四个 Sphere 位于 `(-2.4,0,0)`、`(-.8,0,0)`、`(.8,0,0)`、`(2.4,0,0)`。
   Game Camera Position `(0,2.5,9)`，Rotation `(-12,0,0)` 度。保留原方向光朝向，白色、Intensity=2（相对单位）、原方向阴影开启。
2. Project 右键创建四份独立 Material，Base Color Linear RGB都用 `(.7,.25,.08)`：
   分别设 `(Metallic,Roughness)=(0,.15),(0,.8),(1,.15),(1,.8)`。给地面另设中性 `(.2,.2,.2)`、M=0、R=.9。
   从 Project 将 `.mat` 拖到对应对象 Inspector 材质槽。选 Project 材质看固定球预览；调 Roughness 再 Escape，检查场景/球回到原值。
3. 在 Scene 中右键+WASD改变观察位置；不要只旋转灯。光滑球高光应随视线明显移动，粗糙球高光更宽；非金属保留漫反射，金属镜面带 BaseColor 色。
   同时打开 Game，改变 Scene 观察位置不应让 Game 的高光跟着 Scene 相机串动。金属背向所有直接光时很暗，不能据此认定已有 IBL。
4. 方向光强度降至 .05（暂时不改ambient系统）；创建红点光 Position `(-2,2,2)`、Intensity=6、Range=8；
   蓝聚光 Position `(2,3,2)`、Rotation `(-60,0,0)`、Intensity=12、Range=8、Inner=25°、Outer=50°。
   移动灯和相机，检查颜色叠加、距离窗和内外锥平滑边界。切方向光 Cast Shadows 只改变方向直接项；局部光照到物体后方仍可能出现，因为没有局部光阴影。
5. 恢复方向光强度2，开启 Scene 查看曝光覆盖，依次 -2/0/+2EV：HDR亮部应平滑变化，Grid、描边、UI颜色不随曝光变化，Game仍用作者0EV。
   关闭覆盖，再改作者 EV，Game/Player配置才应一起改变；结束拖动一次 Undo 应恢复作者EV。
6. 加入一个已导入模型，将相同 `.mat` 通过 Inspector 指定真实材质槽；复制一个共享实例，改共享材质检查两者同步而非隐藏副本。
   若已有**带 runtime Artifact**的 +Y Normal/AO/Emissive 图，再验证平坦法线与不绑定接近、AO不整体压暗直接高光、Emissive不被方向阴影消灭。
   没有合适贴图时把这三项记为未验，不把源 PNG 缩略图当 runtime 贴图支持，也不因此要求全局 Reimport。
7. 保存 Scene/材质，重开后复查。需要检验 Player 时通过原 Build Settings 发布到新的短可写目录，运行包内 SenTwinPlayer；
   Game和Player应使用同一作者显示配置，Project材质预览仍是固定预览光照。先前 HDR 批发现长路径打包复制失败，未在本批扩修。

请一次反馈：构建版本、使用的Scene、异常步骤/材质参数、截图，以及上述缺贴图等未验项。
到此暂停，**只完成 PBR 直接光；IBL 尚未完成**。是否继续 IBL 或其他阶段待本次反馈，不自动开始。

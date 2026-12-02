# SenTwin 基础 PBR 工作流

2026-11-30。以当前源码为准；沿用现有渲染、资源、材质 Inspector 和正式发布流程，不迁移用户工程。

## 审计与实现

| 链路 | 此前实际状态 | 本轮结果 |
| --- | --- | --- |
| 导入材质 | Assimp 已写入 glTF 等来源的 Normal scale、Occlusion strength 和贴图场景语义；二进制 `.material` 已有两个标量 | `ModelInstance.cpp::resolve_model_material` 消费两个标量；复制为可编辑 `.mat` 时保留，不重复乘导入贴图的同一强度 |
| 作者材质 | `.mat` v3 无 Strength，Inspector 无入口 | `MaterialAssetSerializer` v4 新增 `normal_scale` / `occlusion_strength`；v1–v3 缺省均为 1。旧 UUID 及按需原子保存不变；旧编辑器不能读取 v4 |
| 普通 Mesh、Model、GPU 材质球 | 已共用材质求值，但 GPU UBO 丢了 Normal/AO 标量 | `model_texture_demand` → `VulkanTextureSystem` 原材质 binding 6 → `material_surface.glsl`；Scene/Game/Player/GPU Preview 共用。无新增 Descriptor binding 或 push/instance/vertex 布局 |
| 正式贴图加载 | 首轮真实 Editor/Player 发现：普通磁盘贴图以 Unknown GPU 格式入队，提交却和解码得到的具体格式比较，导致合法贴图使用回退。程序生成/直接注册的图未走此路径 | `VulkanTextureSystem::cache_texture` 保留已准入的 UUID/Artifact 版本/哈希/代际到上传提交；未知格式从实际解码资源确定，明确格式仍需一致。GPU 磁盘回归要求 descriptor 从 fallback 变为正式纹理 |
| Inspector 与预览 | 原草稿/内容代际可共享更新；CPU 预览已有近似强度 | `AssetInspectorPanel` 两个实时控件，复用提交/取消/保存失败规则；材质 Preview Key 更新。GPU 球保持固定中性环境、灯、相机和 0 EV / FilmicFit；CPU fallback 与 Model 简化缩略图不承诺同画面 |
| 环境 | 已有 Radiance RGBE 浮点 HDR 导入、后台卷积、四个产物、资源上传与生命周期；未配置或背景/绑定失败容易混淆 | `VulkanEnvironmentSystem` 明确未配置、加载中、就绪、缺失、失败，状态按 Scene scope/lifetime 和 UUID 显示；仍可按需重试，加载期间注明是否仍用上一套完整 IBL |
| HDR 显示 | HDR → 手动曝光 → FilmicFit 或 LegacyClamp → 显示编码已经存在 | 菜单显示实际算子，提供 0 EV 重置，继续按 Scene 保存与 Undo；旧 Scene 默认与作者现有值不改。Scene View 预览覆盖仍不保存 |
| 切线空间 | `MeshVertexStreams` / Artifact 保存切线与手性，但 GPU 顶点不读取；正式走导数 TBN | `AssimpMeshImporter` 校验完整来源帧，T 对 N 正交，计算 bitangent 符号，防御坏数据。镜像、非均匀缩放、双面、退化 UV 沿正式共享回退；不把结果声称为 exact MikkTSpace |

### Strength、兼容与切线

- **Normal Strength** 有限非负，通常使用 0–2：0 完全保留未贴图法线；1 保持原贴图力度；大于 1 放大解码后的切线空间 XY，再安全归一化。无有效 Normal Map 时不产生细节。
- **AO Strength** ∈ [0,1]，取线性 AO 的 R，计算 `mix(1, AO.r, strength)`。只改变 IBL 间接漫反射及原简易漫反射回退；不盖住直接光、间接镜面、自发光或阴影。没有贴图时 AO=1。
- 旧独立材质读入默认 1/1；**既有导入材质若原本携带非单位因子，现在会按源材质生效**。不覆盖材质文件，不重导入：运行时读取的是旧 Artifact 已有字段。材质内容编辑不进入 Scene Undo；绑定及场景显示/环境设置依旧进入。
- 导入切线标准为 `T ⟂ N`，`B = w × cross(N,T)`，`w = ±1`。有合法源切线仍保留其方向，缺失时原设置可要求 Assimp 生成；不是 MikkTSpace 生成。工业 FBX 绕序与 Mesh/Chunk/Artifact 布局不变；本轮不强制 Reimport。
- 正式着色对 **Normal 自己的 UV0/UV1 与 UV Transform** 求导，能处理 UV 镜像、旋转、负世界缩放和双面；退化 UV/不可定义基底保留未贴图法线。GPU 不需要 CPU tangent；UV1 缺失用 UV0。+Y 绿色沿当前 UV 的 +V，-Y 源图请显式在外部转换，不能根据文件名猜。
- **MikkTSpace 差异**：平面三角形可以与同向、同手性的切线基相符；导数 TBN 不持有 Mikk 的逐角分裂、跨三角插值和烘焙基底，所以平滑低模/UV 接缝仍可能和 Unity/DCC 不同。要追求逐像素一致，需独立实现 Mikk 生成/源切线选择、GPU 顶点流和 Engine/LOD/Chunk 兼容，并用实物 bake 验证；本轮未做该顶点管线迁移。

## HDR 环境怎么配置

1. 把受支持的 Radiance RGBE `.hdr` 放入此工程 Assets，通过 Project 导入或等待 Registry 登记。支持的 RGBE 编码及大小限制见[环境预计算](environment-precompute.md)，不承诺 EXR 和所有 HDR 变体。普通图预览不会生成 IBL。
2. 打开 Scene 工具栏的 **显示（Display）→ 导入 HDR 环境**，从已登记源选择。后台生成 radiance Cube、漫反射、镜面粗糙度 Mip 和 BRDF LUT；就绪后点「使用已导入环境」或「选择环境」。导入成功不自动改 Scene。
3. 确认「环境 GPU：就绪」并检查强度大于 0；旋转 Y 同时影响漫反射、镜面和选用同一环境的背景。天空选「程序天空」或「黑色」也可保留 IBL；反之只有程序天空、UUID 为空时只有简单漫反射回退，**不会产生环境镜面反射**。环境背景等不到资源时回退程序天空。
4. 「缺失」是 UUID/产物/依赖不存在，「失败」包括坏文件、格式不匹配、上传失败。先修复源或产物，再点对应的「重试环境导入」或「重试环境绑定」；绑定重试只重读/上传，不卷积。跨 Scene 不使用旧环境；同 Scene 切换只临时保留上一套完整资源。
5. 在同一面板选 FilmicFit（Narkowicz ACES 近似，**不是完整 ACES**）或 Legacy Clamp；+1 EV 为 2×，0 EV 不增益。只想比较 Editor 画面可用不保存的 Scene View 曝光覆盖，不要改 Game/Player 作者值。

卷积仍由原后台 Job 做；正式 Player 从包内读取 Artifact/LUT，不导入 HDR、不预计算。上传、候选完整后切换、GPU pins 与原 Fence 退休不变。
已配置但加载失败，与引擎不支持某种 HDR/探针，是两件不同的事。

## 从 Unity Standard / URP Lit 迁移

本轮提供**显式离线转换说明**，不是 Unity 资产导入器，也不做自动通道探测。先在 Unity 查看材质是否真的从 Metallic 贴图 Alpha、BaseMap Alpha 或常量获取 Smoothness；不能只看文件名：

| Unity 实际输入 | SenTwin 作者值 / 贴图 |
| --- | --- |
| 常量 Metallic / Smoothness | Metallic 保留；Roughness = 1 − Smoothness |
| 常见 Metallic(R)/Smoothness(A) | 用图像通道编辑器在 **Linear / raw** 下保存新 RGBA 图：输出 B=原 R，G=1−原 A，R=0、A=1（MR 不使用它们）。正式 Inspector 选「Packed MR (B/G)」 |
| Smoothness 还乘标量，或取 BaseMap Alpha | 先按 Unity 最终取样规则得到有效 Smoothness，再反相写 G。例如 A=.8、标量=.5 → G=.6，而不是把 SenTwin Roughness 因子设成 .5；BaseMap 的覆盖率 Alpha 单独处理 |
| 分开图 | Metallic 写金属度到 R，Roughness 写 1−有效 Smoothness 到 R；选择「Separate (R)」 |
| AO | 将 Unity 使用的实际源通道显式复制到 R（常见工作流用 G）；导入 Linear，再调 AO Strength |

若贴图已经烘入最终 M/R 值，SenTwin 的 **Metallic 与 Roughness 因子均设为 1**；正式 Shader 会乘这些因子，不能留默认 metallic=0 或 roughness=.5。示例：Unity R=.7/A=.9 → SenTwin B=.7/G=.1。先另存并导入转换产物，原资产 UUID / 原贴图仍不动。BaseColor / Emissive 使用 sRGB 颜色导入，GPU RGB 解码一次；Normal / Metallic / Roughness / AO 用 Linear，不能对数据图做 sRGB 反相或 Gamma 转换。Alpha 不解码。不要把 Unity 原 R/A 图直接拖给 B/G 槽，也不要把不兼容的正常贴图打包方式（例如改变通道的 BC5/DXT5nm）视为 SenTwin RGB 切线图。

还有不同：相同材质值不保证 Unity 的光照单位、衰减、阴影、BRDF LUT、环境、色调映射或高光完全同画面；静态全局 IBL 不知道墙壁位置。HDR Emissive 可以超过 1，但不照亮邻物。GI、SSR、动态/局部反射探针、Bloom、自动曝光、Shader Graph、完整 ACES 色彩管理和高级材质模型分别留待独立任务。

## 独立验证工程

本轮已发布：`E:/Dev/NexusEngine/build/pbr-workflow-20261130-final/`。打开 `Project/PbrLab.project`；正式运行入口为 `Player/SenTwinPlayer.exe`。三个场景均为 31 个对象。

生成器：`SenTwinPlayerBuildServiceTests --pbr <workspace> <新的空路径（目录不能已存在）>`，通过现有 PlayerBuildService 产出 Project/Player。也可跑 `SenTwinPbrPlayerPublicationTests` 创建随机隔离目录。源图为自有数学 RGBE / Normal / AO，许可随包，资产命名使用 `.project`、`.scene`、`.mat`、`.texture`。

1. 用 SenTwinEditor 打开 `Project/PbrLab.project`，再从 Project 打开 `Assets/PbrSample.scene`。等待环境就绪；有方向/点/聚光及作者启用的阴影。
2. 比较两行金属度 0 / 1 的球，每行粗糙度 0.1 / 0.5 / 0.9。低粗糙度高光集中，粗糙高光更宽；金属反射带 BaseColor 色而没有介电漫反射。旋转环境检查亮斑和背景方向。场景和预览光源不同，不拿相同坐标逐像素硬比。
3. 比较 `Normal Strength 0` / `Normal Strength 2` 的同一棋盘法线；比较 `AO Strength 0` / `AO Strength 1` 的同一 AO。沿不同强度观察 HDR Emissive 与 Overlay/World UI。用 `PbrWithoutEnvironment.scene` 对照同几何/灯光但无 IBL，再打开 `PbrExposurePlusOne.scene` 对照同环境 +1 EV；这些比较场景只为 Editor 保留，包的启动 Scene 是 `PbrSample.scene`。
4. 若要保存试验，请另存验证场景；不要打开生产工程做对照改动。启动发布包的 `Player/SenTwinPlayer.exe` 对比未改过的启动场景。

## 测试和实跑（2026-11-30）

复现命令从仓库根目录执行。机器上使用 VS 2022 自带的 CMake/CTest，Vulkan SDK 1.4.350 的 glslang：

```powershell
cmake --build build/sentwin --config Debug --target CompileShaders SenTwinEditor SenTwinPlayer SenTwinMaterialAssetWorkflowTests SenTwinPbrWorkflowTests SenTwinAssetImportTests SenTwinEnvironmentTests SenTwinEnvironmentSessionValidationTests SenTwinPointLightValidationTests SenTwinModelPreviewValidationTests SenTwinTextureMaintenanceValidationTests SenTwinPlayerBuildServiceTests --parallel 8
$focus = '^SenTwin(Environment|PbrWorkflow|TextureMaintenanceValidation|MaterialAssetWorkflow|MaterialInspectorWorkflow|AssetImport|PbrLighting|ViewDisplaySettings|ViewDisplayValidation|SurfaceNormal|MaterialPreviewProvider|EnvironmentSessionValidation|PointLightValidation|PointShadowFallbackValidation|PointShadowGenerationValidation|DirectionalShadowMaskValidation|DirectionalShadowMaskFallbackValidation|PointShadowLightingValidation|ShadowCandidateReuseValidation|ModelPreviewValidation|PbrPlayerPublication|MaterialPlayerPublication|PlayerBuildService|LocalShadowAcceptance|LocalShadowPlayerPublication)Tests$'
ctest --test-dir build/sentwin -C Debug -V -R $focus
& ./build/sentwin/Debug/SenTwinPlayerBuildServiceTests.exe --pbr (Get-Location).Path E:/Dev/NexusEngine/build/pbr-workflow-repro
cmake -DPLAYER_PACKAGE_DIR=E:/Dev/NexusEngine/build/pbr-workflow-repro/Player -P cmake/VerifyPlayerPackage.cmake
& ./tools/TestLocalLightPlayer.ps1 -Package E:/Dev/NexusEngine/build/pbr-workflow-repro/Player -Seconds 14
```

若从未构建过整个测试集，先构建 `$focus` 所列的现有测试可执行目标（Publication 测试使用 PlayerBuildService 及 GPU 夹具）；本轮实际日志保留了构建分批情况。

- **定向 CTest 25/25 通过、0 跳过（70.90 秒）**。`build/sentwin/pbr-workflow-20261130-final-ctest.log`。Debug Editor/Player 和 CompileShaders 成功，托管构建随 Editor 目标完成；见 `pbr-workflow-20261130-debug-build.log`、`pbr-workflow-20261130-regression-build.log`、最后的 `pbr-workflow-20261130-disk-texture-build.log`。
- **实际 Vulkan，RTX 3060 Laptop**：新 Normal 力度 0 / 0.4 / 2 与独立法线参考吻合，覆盖 indexed/instanced/indirect；AO 的 0/0.25/1 对照与直接光不变通过。既有直射 GGX 高光和真正离线预过滤的像素测得粗糙度高时亮斑展宽、中心峰值降低；异向环境随旋转改变反射和背景，曝光经过正式 HDR 显示 Shader。没有调整旧像素公差。
- GPU 材质球共享 PBR / FilmicFit 和 Vulkan 显示输出回归通过；环境的空配置、等待、Ready、Missing、Corrupt、重试、帧 slots 和跨 Scene 拒绝旧结果通过。磁盘纹理回归使用真实 `.texture` Artifact 和 GPU 描述符，不调用直接注册旁路。
- GPU 夹具及包内 Shader 验证均 **Validation errors=0**；既有 Steam 两条 Loader 缺失 JSON 消息单列。正式包有 266 个 Manifest 数据文件，环境根、4 个预计算纹理与 3 个 Normal/AO 纹理都在包内；主 Mesh、Point、Preview、显示 SPIR-V 的 SHA256 与本轮构建产物一致。
- **独立 Player 实跑**：包外工作目录启动，14 秒、645 渲染帧、退出 0、包哈希不变。日志确认三张 Normal/AO 和全部四张 IBL 纹理实际驻留（退出 14 张 GPU 纹理含 7 默认贴图，pending=0）。包内 SceneSession 在作者 Assets/Library 暂离线时也通过，已恢复此自有 fixture 的源目录。实跑证据：`build/pbr-workflow-20261130-final/player-smoke-20261130-115545/player-trace.log`。
- **Editor 实跑**：用隔离用户目录和受控 Scene 相机打开同一 Project，渲染并正常退出，七张纹理同样驻留、无 Validation 错误，`PbrSample.scene` SHA256 不变。日志在 `build/pbr-workflow-20261130-final/editor-smoke/editor-trace.log`。
- 首轮应用实跑证明仅检查启动和包文件哈希不足：IBL 成功而 Normal/AO 仍回退。修复后用新目录重新发布；早期 `build/pbr-workflow-20261130` 仅为故障证据，不是交付目录。

未做：用户桌面逐项视觉验收、Editor/Player 不同相机画面的逐像素比对、全仓库 CTest、跨驱动/最低规格实体设备、Unity/DCC exact MikkTSpace 实物 bake 对照。以上 GPU 测试不宣称工业场景 FPS 或 Unity 画面等价。
未改生产场景、未清 Library、未删除用户 `.meta`、未全量重导；未暂存、未提交。

### 球体近景轮廓黑线回归（2026-11-30）

低细分平滑球的边缘三角形仍然可见，但其插值法线可能略过视线切平面，使直接光和 IBL 同时归零。在独立 SenTwinPlayer 上将 IBL 的 `N·V` 拒绝分支标成洋红色，确认标记与细黑线重合。它与球面内部随环境旋转的宽暗带不是同一现象。

正式场景与 GPU 材质预览在同一材质 Shader 中，仅对和可见几何面方向一致、却越过视线切平面的着色法线作校正：保留切平面方向，给 `N·V` 留一个略高于 BRDF 归零阈值的正值。保持阴影接收偏移原法线、单面背面规则、材质参数及环境资源不变。定向 Vulkan 像素回归覆盖直接光、金属 IBL、负缩放、背面与原有双面/法线图用例；旧 Shader 在新增回归失败，修复版保留原公差。隔离 Player 同机位对照中，细黑线消失，内部环境反射和高光保留。

纯色非金属球拉远后仍可能看到另一种带色暗边：旧 IBL 用与粗糙度无关的 Fresnel 权重将掠射漫反射压向零，而镜面项使用粗糙度相关的 LUT，两者分能不匹配。漫反射改用同一 LUT 返回的镜面能量余量；隔离 Player A/B 中底排暗边减轻，金属反射保持。GPU 回归用真实烘焙 LUT 验证粗糙介质在均匀白环境中从正视到掠射仍保留应有能量。此修正不改变直接光、AO 范围、LUT 格式或资源，不是抗锯齿；几何轮廓仍按现有单采样规则绘制。

# SenTwin 静态环境 IBL 正式接入

新建空场景默认使用白色方向光、强度 2 和程序天空照明。方向光角度参考 Unity 6 Universal 3D 的示例场景，转换为 SenTwin 的 -Z 前向。程序天空为背光面提供漫反射补光，并近似粗糙度对天空反射的影响。Scene 和 Player 使用同一配置和 FilmicFit 显示变换。天空照明可在 Scene 的「显示」面板关闭，已绑定的 HDR 环境拥有优先权。场景保存该选项，既有场景缺少该选项时沿用原来的回退光照。

2026-11-30：[基础 PBR 工作流](pbr-foundation-workflow.md)补充真实绑定状态、上一套环境过渡和天空/IBL 区分；AO 强度现在只调间接漫反射，仍不是局部遮蔽模型。

2026-11-08新增[最终自动收尾](pbr-final-acceptance.md)：重复真实GPU验证、包内Shader/环境闭包、Release受控IBL增量、
显示Pass/RT内存和离线预计算峰值；不把环境反射出现或Shader编译当作用户人工验收通过。

2026-11-04。接续[离线预计算](environment-precompute.md)、[直接光](pbr-direct-lighting.md)和[HDR 显示](hdr-display-pipeline.md)。
本批只接入已有静态资源，不修改用户 Scene、不重新导入模型、不改变 Chunk/LOD/Hi-Z、灯光单位或衰减。
这是单个全局静态环境，不是局部探针、GI、自动曝光或完整 Unity 渲染实现；不代表此前空 Scene FPS 问题已解决。

同日工作流收尾补上环境Picker、显式HDR导入/状态/重试、材质HDR自发光和发布示例，见[PBR工作流集成](pbr-workflow-integration.md)。
下文“仅UUID文本”等为本IBL子批的交付边界，不覆盖该接续记录。

## 求值与显示契约

`environment_lighting.glsl` 由正式 `material_surface.glsl` 和天空 Shader 共享；材质球使用同一个 surface/BRDF/IBL。
普通 Mesh、Model 的 indexed/instanced/Chunk/indirect 绘制沿原正式 Shader，不新增每灯/每环境整场景重绘。
输入均为场景线性值，共用世界法线、视线、金属度与 perceptual roughness；`r∈[.04,1]`、GGX `alpha=r²`。

令 `B=BaseColor`、`m=metallic`、`F0=mix(.04,B,m)`、`F=F0+(1-F0)(1-NoV)^5`：

- 间接漫反射：`(1-F)(1-m) B D(N) AO`；预计算 `D=E/π`，运行时**不再除 π**。
- 间接镜面：`P(reflect(-V,N),LOD) × (F0 × LUT.r + LUT.g)`。
- LUT 与直接光的 separable Smith/GGX 约定一致，不额外叠一次 Schlick Fresnel。
- specular 烘焙第 k 层使用 `max(k/maxLOD,.04)`。运行时 `.04→LOD0`，第一段线性插值至 `1/maxLOD→LOD1`，其余为 `r×maxLOD`。
- author rotation 是右手世界 +Y yaw（度）。所有 Cube lookup 使用同一个逆旋转 `(cx-sz,y,sx+cz)`，天空和照明方向一致。
- 强度是无量纲线性 gain，范围 0..65504，不冒称 Lux/Lumen；gain 不修改源 Artifact。

有效环境**替换**原简单 ambient，不重复叠加。无 UUID、Missing、解析或上传终态失败时，使用原明确标注的简单 diffuse fallback × gain；
它不是 IBL，纯金属在此回退下可能较暗。缺失引用保留原 UUID。失败每次请求只报告一次，内容/Registry 代际变化后可恢复。
同 Scene 正在异步加载新环境时保留上一份完整集合；终态失败清除旧集合并回退，不能永久冒用上一个环境。

AO 只乘间接漫反射；**不乘直接光、间接镜面或 Emissive**。没有添加镜面遮蔽近似。
方向阴影仍只影响对应直接光。全局 IBL 不知道墙壁、房间或局部几何遮挡，室内漏光是能力边界，AO 不等于 GI。

背景策略为 Procedural / Environment / Black。Environment 背景采样独立 radiance Cube，与照明使用相同 yaw/gain；
背景与照明可选择不同显示策略，显示 Sky 本身不能证明 IBL 有效。背景和受光表面进入原 HDR→EV→显示变换。
Grid、World UI、描边与 Overlay 保留原曝光后/Unlit 顺序，不套 PBR，不因环境 gain 改变 UI 颜色。

## 作者配置、兼容和命令

`ViewDisplaySettings.environment` 保存环境 UUID、gain、yaw、背景枚举；不放进材质资产。
Scene 外层仍为 v6，`display_settings` 从 v1 扩展为 v2，嵌套 environment v1；v1/缺字段默认 None，不自动重写旧文件。
旧版仅识别 display v1 的读取器会明确拒绝 v2，而不是静默丢环境配置。资产 UUID、材质格式和公开脚本 ABI 不变。

沿原 Display popup 分为“环境照明”和“曝光/显示”。目前环境入口是 **UUID 文本**，不是完整环境 Picker/导入状态窗口。
UUID 在结束编辑时走原 `SetViewDisplayCommand`；gain/yaw 走原 EditSession 的 preview/commit/Escape cancel。
Scene Revision、Undo/Redo、Play 作者快照和保存重开复用原路径；环境内容变化本身不产生材质/Scene 隐式副本。
Scene View 的 EV 查看覆盖仍不保存，不污染 Game/Player 作者设置。导入/选择状态 UI 的进一步完善属于下一批。

## 资源所有权和异步边界

`VulkanEnvironmentSystem` 仅协调完整集合和 descriptor，不是第二套 TextureManager、资产数据库或驻留权威。
GPU 图像依旧属于 `VulkanTextureSystem`/`TextureResidencyManager`，上传走原 `GpuUploadQueue`。

1. 主线程从原 Registry 取根及四个依赖路径，worker 只读并验证根、UUID、CRC、角色、RGBA16F/Cube/Mip、half 有限值。
2. 同时最多一个 CPU future；切换取消旧 worker 并合并最新需求，不建立无界 future 队列。每个依赖文件读取硬限 8 MiB。
3. CPU 完整验证后注册原纹理系统，原上传预算可分阶段推进；四图全部完成才发布 active bundle。
4. 请求身份包含 Project UUID、Scene runtime scope、Scene lifetime、环境 UUID、Artifact Registry generation 和单调请求代际。
   跨 Scene/Project 立即撤销旧发布权限和 active 集合；同 UUID 也不能越过 scope/lifetime。
5. Scene/Game × acquired-image 各有独立 32-byte UBO 和四张图的 shared pins。只有原 host fence 安全点才能更新该槽 descriptor/常量。
6. 无需求旧图经原纹理退休队列处理；descriptor 槽 pins 保留在途引用。已提交上传先 cancel/drain，不能直接强销毁。
7. Project close 取消请求；Shutdown/原 swapchain 安全点先 drain/fence，再销毁槽、descriptor 与纹理。没有新增生产逐帧全局等待或 GPU 回读。

`GpuTexture` 扩展 RGBA16F/六面 Cube 的真实 Vulkan image、Cube view、全 Mip upload/layout；设备必须支持采样、线性过滤和 transfer。
默认黑 Cube 沿原默认纹理保护，不将 sampler2D 的白图伪装成 Cube。材质和 UI 的 2D 槽拒绝 Cube。
Cube 的 Mip 是粗糙度语义，预算回收只能整图回收，不能按普通 2D 的细节裁剪改变 roughness 映射。
稳态只续用四个缓存身份；调 gain/yaw 只更新槽常量，不重读文件、不重做卷积、不重建 image/RT/pipeline。

## Preview 与 Player

GPU 材质球及材质缩略图复用正式 IBL/HDR/FilmicFit。固定环境是项目自有数学常量中性 `C=.18`，
构建时由 `SenTwinPreviewEnvironmentBuilder` 用原离线预计算生成四个 `.texture`，固定灯光、预览相机、0EV，不承诺与任意 Scene 逐像素一致。
资源安装在 Editor 的 `assets/editor/builtin/environment-preview`；不依赖作者 HDR 或第三方授权图。
Preview key 推进固定环境/算法配置代际，未复用旧直接光缩略图。沿原 Preview 需求、预算、失败/取消与 Handle 退休机制。
Inspector/Project 使用同一服务，参数不进入 pipeline key；预览不进入主 Scene 模型调度。

**保留简化路径**：Model Project 缩略图仍是独立简化 Shader；CPU 材质 fallback 仍近似，没有完整 IBL。
不能把它们算作正式材质渲染一致性。本批不扩大到 Model 预览管线重写。

PlayerDependencyCollector/Preflight 从 Scene display v2 读环境根，通过原依赖图收集 `.environment` 和四张 `.texture`。
包只需这些产物及正式 SPIR-V，不需要源 HDR、绝对路径、Editor 固定预览环境，也不运行 Editor 导入或环境预计算。
环境资源文件/算法契约沿上一批 v1，未建立第二套发布格式。

## 验证证据

- 最终合并 `ibl-combined-ctest.log`：**22/22 通过，26.11 秒，0 跳过**。在下列15项上补充
  AssetPreviewService/ApplicationSession、SceneAuthoringSnapshot/SceneRestoreTransaction、RuntimeUIRotation/WorldUIRender、PlayerManagedLifecycle。
  原Preview预算/稳定失败/消费者取消、Play作者数据恢复、World/Overlay绘制和托管生命周期回归保持通过；UI GPU Validation错误0。
  附加目标构建见 `ibl-regression-build.log` 和 `ibl-managed-session-build.log`；前者末尾有一次将CTest别名误作构建目标的MSB1009，
  相关真实目标均已构建，managed别名改由PlayerSceneSessionTests构建，最终合并运行不受该命令错误影响。
- `ibl-final-ctest.log`：15/15 相关 CTest，通过，12.28 秒，0 跳过；不是全仓库测试结论。
  Environment、PlayerDependencyCollector/DataBuilder/BuildService/BuildPreflight、TextureMaintenanceValidation、PbrLighting、
  ViewDisplaySettings/ViewDisplayValidation、SurfaceNormal、MaterialPreviewProvider、EnvironmentSessionValidation、PointLightValidation、
  VulkanAssetPreviewRenderer、ModelPreviewValidation。
- RTX 3060 Laptop 的正式 mesh SPIR-V 像素：金属/非金属、Cube/LUT、gain/yaw、六视图/帧槽、AO/Emission 分工、背面/双面，
  实际 Assimp 导入多 Chunk indexed/instanced/indirect；天空 HDR/旋转/Black；未放宽原直接光、法线、颜色测试公差。
- 真实离线亮斑预过滤后 GPU 读回：中心 sharp=24.0875、rough=.404446；侧边/中心分别 .181630 和 .872768。
  这是受控像素验证，不是生产环境质量/性能承诺。
- 真实环境会话验证完整 A→B、同 Scene 保留旧完整结果、Missing 稳定回退、跨 scope/lifetime 拒绝、独立槽、保存重开、
  invalidate 后 image pins 退休、上传中 Shutdown；1000 次 gain/yaw 更新未增加准备次数、GPU 缓存条目或 Pending。
- GPU 材质球验证真实固定环境、LUT CPU reference、独立相机、HDR 透明混合及 Fence 退休；三个 GPU 回归均 **Validation errors=0**。
  每个 GPU 进程另有两条既有 Steam Vulkan Layer JSON 文件缺失 loader 消息，单独保留，不混作 Validation 或屏蔽。
- `ibl-repeat-ctest.log`：上述三个 GPU 测试各连续五轮通过，12.59 秒；不是十五个不同测试。
- `ibl-host-final-build.log`：SenTwinEditor / SenTwinPlayer Debug 与 CompileShaders 构建成功；
  Editor 原托管依赖 ScriptCore/Host/Compiler/Tests 构建成功，公开 ABI 未改。
- 正式编译目录与Player staging的Shader SHA-256一致：mesh.frag
  `88923ABCC11DC8FFC3CF4C220F958D7AA8C5A7D5A2B8613E3F3ECF8A0E41BFBF`，procedural_sky.frag
  `20E8EDABE6F1111416D19944DF9749E0E9C14DF09B74D09B33325A823BA5C700`。
- EnvironmentTests 使用真实 PlayerDataBuilder，从 Scene 配置自动收集环境；移开隔离项目 Assets/Library 后包内四图仍可读取验证。
  这不是独立 Player 桌面 IBL 视觉验收。

早期 `ibl-first-ctest.log` 和 `ibl-gpu-final.log` 保留夹具失败历史，不当最终通过证据。
未执行：完整 Editor 桌面控件/Scene+Game 联动手验、独立 Player 桌面 IBL 画面、多驱动/平台、工业环境接缝质量、Release 性能与长期压力。
不拿离屏 GPU、包闭包或旧 Player 桌面记录冒充这些项目已通过。
本步骤不单独要求手验；停在 IBL 接入，配置/发布收尾后统一验收。

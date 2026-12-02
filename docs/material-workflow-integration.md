# SenTwin 材质工作流最终集成验收

日期：2026-10-31。目标为创建、编辑、预览、对象绑定、保存重开及正式 Player 发布闭环；
不开展工业模型性能专项，不增加光照/材质特性。用户尚未反馈本轮窗口验收，以下自动证据不等于手动验收通过。

## 职责与支持边界

- 独立 `.mat` 创建/保存仍由原 MaterialAssetCreationService/Serializer/Project owner 负责；UUID 在 JSON。
- 原 AssetInspectorPanel 发值意图，MaterialAssetEditCoordinator 管 Before/失败草稿，AssetManager 管共享显示值。
  Project 材质 Inspector 的显式按钮可撤销/重做已确认的 `.mat` 内容；Escape 只取消当前活动字段，详见[材质内容历史](material-content-undo-plan.md)。

- Preview 共用 AssetPreviewService、离屏 Renderer 和原 GPU 退休；固定球/相机/方向光，不加入主 Scene 的模型树/调度。
  共享 material_surface.glsl 不代表与任意场景环境逐像素相同；Model 资产缩略图仍有旧简化路径。
- 普通 Mesh 只有一个真实材质槽。Model owner 支持稳定 guard 的 node/mesh/submesh 槽；子选择只读，
  Scene 拖到 Model 不猜子网格，要求 Inspector 指定。编辑 UUID 内容影响所有引用者，换绑定只影响当前对象/槽。
- 对象槽覆盖优先于导入级 UUID remap，后者优先于原始导入/默认策略。清除是继承，Missing 不是隐式继承。
  Reimport 不匹配的覆盖保留 orphan、不误绑；完整 DCC 语义迁移未实现。
- 源材质只读，显式“创建可编辑材质副本”分配新 UUID，用户再确认绑定；Scene Undo 不增删磁盘资产。
- 当前七种贴图语义及参数/UV/Alpha 支持见 [格式](material-format.md)；仅源图、无 runtime Artifact 的资源不能宣称已能发布。
- Missing、损坏、失败草稿、关闭确认与 Library 恢复规则沿用 [失败安全](material-failure-safety.md)。

本页原工作流阶段未覆盖：标准 GGX PBR、IBL、HDR/曝光、Shader 编辑器/Shader Graph、
Transmission/Clear Coat 等高级材质；不宣称完整 Unity 材质能力。

## `.mat` 保存、冲突与 Player 发布

- 这里只撤销内容。对象引用哪个材质仍归 Scene Undo；不撤销磁盘上的创建、删除、移动、重命名或 Reimport。关闭并重开项目不会恢复 Undo/Redo 历史。
- 拖动只发布实时值，不写文件。确认编辑、撤销和重做在 Editor 主线程同步执行一次守卫保存；不存在后台旧保存任务。回到上次成功保存的内容时，核对磁盘仍是同一版本，不重写文件。
- 普通保存失败时，Inspector、材质球和共享场景引用继续使用当前值，磁盘保持上次成功版本。**保存材质**只重试当前确认值，不重新提交历史。切换资产保留草稿；关闭仍走检查、放弃或取消。
- 检测到外改时不重试覆盖。**从磁盘重新加载材质**提供两个明确选择：重新加载并放弃这份草稿（只清这一 UUID 的旧历史，不写磁盘），或继续保留冻结草稿。磁盘仍无法读取或 UUID 不匹配时，重新加载不会丢弃草稿。合法的同 UUID 移动保留历史，已观测删除再重建不继承历史。
- Editor 的 **Build / Build & Run** 在项目有未保存材质内容（含冻结冲突）时拒绝启动。正式构建 Worker 只读已保存文件，不读共享预览或恢复副本；打包前核对实际暂存 `.mat` 的身份、格式和贴图依赖。构建不等于冻结整个工程；输入改变使校验不一致时应重建。
- 隔离工程验证与一次集中手验见[材质保存一致性交付](material-content-undo-plan.md#保存一致性收尾)。

## 自动集成夹具

`SenTwinMaterialPlayerPublicationTests` 调用正式创建/编辑协调/原子保存、Assimp 导入事务、
Scene 保存加载和 PlayerBuildService，不使用假的 Player/DLL/Shader。生成小型 OBJ 与 runtime Texture Artifact 是测试数据，
不是新独立纹理导入系统，也不等于已经通过真实 UI 点击操作。

夹具包含两个共享 `.mat` 的 Cube、两个同资产的双槽 Model（仅第一个对象的一槽覆盖），
sRGB BaseColor 与 Linear 平坦 Normal、一个登记但不引用的纹理。
检查连续预览不落盘、提交仅保存一次、同 UUID 内容重开、对象覆盖隔离、实际源槽数量与正式内容版本 guard。
发布后迁移包及临时隔离作者目录，冷加载期间原 Project/Library/output 路径均不存在；以 Manifest 验哈希和相对路径、
检查 `.mat` 的两条贴图依赖齐全、未引用纹理不入包，再通过 PlayerSceneSession 冷加载共享实例与覆盖。
同一包的模型经原 CPU loader 解析，不从源 OBJ 或作者缓存恢复。检查结束恢复原作者目录供人工复用；
独立窗口运行时再次临时隔离作者目录，正常关闭后恢复。

包内 Shader Vulkan 像素测试、独立 Player 窗口运行与 UI 手验分开记录；单靠以上 CPU 测试不宣称正式模型已经可见。

## 资源与明显退化检查

静态帧不会重复保存材质；编辑结束/显式重试才写盘。材质通知只改共享值和受影响绑定/派生代际，
不清 GPU Mesh Cache、不重新导入/重载整个 Model，不改变 Chunk/LOD/Meshlet/Hi-Z 调度。
正式 Mesh/Model 共用现有 Shader/纹理系统；材质预览 Pipeline 按 blend/双面四种组合缓存，参数和尺寸不创建新变体。

预览并非零 Buffer 分配：每个新输出创建自有顶点/索引/常量缓冲和 descriptor，防止覆盖在途数据，
随原 completed serial 退休；请求合并、离屏次数/上传/图像与服务缓存预算限制并发存活输出。
不每次拖动创建永久 Pipeline，不新增 UI 同步读盘/GPU 等待；停止后的设备安全收尾不等于逐帧全局等待。
这里是源码、预算与回归夹具证据，不是长期泄漏压力/工业模型或 Release 性能结论。

## 本轮结果

Windows x64 / Debug，RTX 3060 Laptop GPU：

- 最终相关 CTest **36/36 通过，38.98 秒，0 跳过/NotRun**。包括新发布闭环、Preflight/Collector/DataBuilder/
  BuildService、Player SceneSession/真实托管生命周期、Managed、材质创建/Inspector、Mesh/Model 绑定、
  Scene/Prefab 恢复、共享/依赖失效、纹理语义、Preview service/session/provider、GPU 退休和 InstanceBuffer 帧槽回归。
- **SenTwinEditor Debug、SenTwinPlayer Debug、SenTwinManagedDistribution** 构建成功；受影响测试目标重建成功。
  本轮不改 Native/Managed ABI/API，没有托管功能扩展；托管验证不以旧 DLL 能加载冒充版本一致性。
- 正式服务生成保留项目 `build/mi-d8420005/Project/MaterialWorkflow.project` 与迁移后的包
  `build/mi-d8420005/Standalone/SenTwinPlayer.exe`，身份和测试计数见该根目录 `acceptance.json`。
  此 JSON 的 `window_tested=false` 只代表自动 CPU 发布夹具不启动窗口；之后真实窗口证据在 `player-smoke/result.json`。
- 夹具实际有 **2 个稳定源槽**。独立 `.mat` 和两条真实 Texture Artifact UUID 进入 Manifest 依赖闭包；
  未引用纹理未入包，无源 OBJ/MTL/C# 或预览缓存泄漏。迁移包和隔离作者路径后仍可冷加载共享材质与指定对象槽覆盖。
- 用**包内** `mesh.vert/mesh.frag` SPIR-V 运行正式 Mesh/Assimp Chunk indexed/instanced/indirect Vulkan 像素验证通过，
  Validation errors=0。该夹具的几何是测试数据，不冒充此 Scene 的最终视觉比对。
- 真实材质 GPU 预览 indexed draws=2，材质红/绿像素各 506；固定球与变体/尺寸复用断言通过，Validation errors=0。
  Texture sampled-descriptor 夹具亦为 0 error。各独立 GPU 夹具仍报告两条本机缺失 Steam implicit layer JSON 的 loader 消息，
  单独保留，不把它们隐藏为“所有日志无错误”。
- 从**空工作目录**启动独立 Player，期间原作者 Project/Library 不可用；运行 12 秒后正常窗口关闭、exit=0。
  包内 **247 个文件 SHA-256/成员完全不变**。启用 Khronos validation，stderr 没有 VUID/Validation Error/Warning 匹配。
  日志实际为 PrimitiveDraw=2、ChunkIndexedDraw=3、ChunkIndirectCommand=6，5770 帧、ModelDrawCalls=28828；
  TextureGpuEntries=8（6 个默认+2 个绑定纹理）、PendingTextureUploads=0。
  这些是正式场景提交/资源使用证据，不是视觉验收或性能/FPS收益。
- 静止窗口采样的 Texture entries/bytes、BufferPages、分配与复用计数保持稳定，Chunk/Texture failed=0；
  关闭前模型 GPU 缓存 ExternalReferences=0。未发现本小场景新增的逐帧资源增长或全模型重载，
  不将 12 秒运行称为长期泄漏/所有驱动压力验证。

本轮初始发布夹具缺少显式 Hub 根和生成纹理的归属/统计，已改成原导入事务发布并补齐计数；
Builtin 无磁盘路径检查亦已修正。未因此修改生产资源/渲染管线或降低校验。
深输出目录的初始夹具曾返回 `Package copy failed`；较短输出目录发布通过，长路径组合未专项定位/修复。
验收建议选短且不存在的输出目录；失败路径未发布半成品，不宣称所有 Windows 长路径均受支持。

实际修改仅限 `CMakeLists.txt` 的新验收目标、`tests/build/MaterialWorkflowPublicationTests.cpp`、
`tests/build/RunMaterialPlayerSmoke.ps1`，以及本文件、material-workflow-plan、material-format、architecture、editor-progress。
**本轮无生产 C++/Shader/托管实现变更**，没有改变模型调度、纹理 Residency 或资产磁盘格式。
所有已有工作区修改保留，未暂存、未提交。

证据：

- `build/sentwin/material-integration-native-build.log`：Editor/Player/ManagedDistribution。
- `build/sentwin/material-integration-final-tests-build.log`、`material-integration-publication-build.log`：最终相关目标重建；
  初轮大批构建误把 CTest 的 Inspector 分支名当作独立 target 而停止，后已用真实 PrefabData target 重建。
- `build/sentwin/material-integration-ctest.log`：最终完整 36 项（不以中间失败日志为最终结果）。
- `build/mi-d8420005/published-shader-validation.log`、`player-smoke/stdout.log`、`stderr.log`、`result.json`。
- Player 详细 Trace 在 `stdout.log` 的首行路径，属于系统用户数据目录；不写入发布包。

未执行：真实 Editor 窗口创建/拖放/Picker/Escape/跨 Project/失败关闭交互、完整 Scene/Game 双视图视觉比对、
全部贴图组合/透明排序、Release/工业模型性能、长时间或多驱动泄漏压力。用户尚未反馈 A/B，不声称手动通过。

最小复现（工作区根目录，PowerShell）：

```powershell
cmake --build build/sentwin --config Debug --target SenTwinEditor SenTwinPlayer SenTwinManagedDistribution SenTwinMaterialPlayerPublicationTests --parallel 6
ctest --test-dir build/sentwin -C Debug -R '^SenTwinMaterialPlayerPublicationTests$' -V
# 上一条打印新的 MATERIAL_WORKFLOW_PACKAGE 根目录；不要覆盖既有输出或 evidence 目录。
& tests/build/RunMaterialPlayerSmoke.ps1 -PackageRoot '<新根目录>/Standalone' -EvidenceRoot '<新根目录>/player-smoke'
```

脚本正常关闭窗口，超时/无法关闭时明确报告且不强杀；用户可按输出 PID 正常关闭测试实例。
该窗口 smoke 不替代下述编辑器手动验收。

## 集中手动验收 B（待用户执行）

1. 使用本次 Debug SenTwinEditor，在可丢弃测试项目中保存 Scene。Project 目标文件夹右键 → Create → Material。
   记下 `.mat` UUID；文件应只有一个身份，重名创建应编号，不覆盖旧文件。
2. Project 选择该资产：修改 Base Color/Opacity、Metallic、Roughness，绑定已有 runtime Artifact 的
   sRGB BaseColor/Emissive 与 Linear Normal/MR/AO。分别用 UUID、Picker、支持的拖放入口替换/清除，核对路径 Tooltip。
   只有源 PNG/JPEG 无对应 Artifact 时应明确拒绝，不能假装成功。
3. 同时观察大小材质预览与 Scene/Game：两个 Cube 赋同 UUID；拖动时同步、释放提交，Esc 恢复激活前值。
   Updating 可短暂存在，不应每帧保存、刷 Console、全模型重载或生成隐藏 `.mat` 副本。
4. 给双槽导入 Model 的一个 owner 指定一槽覆盖；另一个实例保持继承。
   编辑共享材质应更新两个 Cube 和被覆盖槽，不应改另一槽或未覆盖实例。清除后恢复继承来源。
   Scene 拖到 Model 没可靠子网格时应要求 Inspector 选槽，不可猜槽。
5. 换一个对象的绑定，然后 Scene Undo/Redo：只恢复绑定、不撤销资产内容或删除材质文件。
   编辑共享材质内容不让引用 Scene 无故 Dirty；不要把文本框内部 Undo 当作资产级 Undo。
6. 保存 Scene 和资产，关闭并重开，核对 UUID、参数、贴图和对象槽覆盖。移动/改名再重开，引用仍按 UUID。
7. 临时移走已绑定材质/贴图，确认 Missing 保留 UUID、材质紫红、Normal 不用白图；还原/Refresh 后恢复。
   可选将 `.mat` 设只读测试保存失败：草稿可重试，关闭明确 Review/Discard/Cancel；解除只读后保存。
8. File → Build Settings，添加已保存 Scene 并设 Startup，填写父目录存在而目标目录尚不存在的绝对输出路径，
   Build（或 Build & Run）。退出 Editor，将输出整体复制到不含项目 Assets/Library 的新位置，从包内 SenTwinPlayer.exe 启动。
   比较材质/贴图/覆盖，检查包内 Shader、Manifest 与资源齐全，Player 正常关闭且包不被写入。
9. 快速切材质/Project、关闭有进行中预览的项目，再关闭 Editor：旧图不覆盖新目标，无新增 VUID/悬空资源错误。
   请反馈步骤、截图与 Console/Trace；收到反馈前，本轮 B 保持待验收。

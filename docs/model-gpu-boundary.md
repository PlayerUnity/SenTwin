# SenTwin 场景模型与 Vulkan 绑定边界

2026-10-29；小范围迁移，不是完整RHI解耦。不修改资产/UUID/Scene序列化、脚本API、
Chunk/LOD/Meshlet/Hi-Z预算与算法，也不合并Editor/Player宿主生命周期。
保留本轮开始时1111项既有工作区修改；不暂存、不提交。

## 审计事实与迁移选择

原路径：`ModelInstanceCreateInfo.gpu_meshes`、节点`ModelInstanceMeshBinding.gpu_mesh`
直接存shared_ptr<Vulkan GpuMesh>。构造时读取其UV/SubMesh、Chunk LOD及驻留状态；clone复制GPU所有权。
Scene提取RenderProxy和运行插值又读取GPU的Bounds；Editor的AABB拾取也查询GpuMesh。
因此仅前置声明或换IGpuMesh不能解决资源所有权和CPU数据依赖。

GPU实际权威本来已在渲染侧：VulkanRenderer准备不可变CPU上传计划，
GpuMeshCache按`mesh UUID + artifact format/content hash + GPU layout version`共享资源；
PendingModelUpload持有异步资源，GpuUploadQueue/Ticket/PagePool管理上传和页范围。
不同内容版本进入原retired队列，原epoch/fence和外部引用共同保护销毁。
RuntimeResourceReferenceTracker是UUID/Chunk引用身份与在途lease，不是另一个GPU对象缓存。

本轮保留上述权威，只移走ModelInstance的GPU所有权：

```text
CPU MeshAsset ─→ 共享不可变 MeshRenderMetadata
                     ↓
ModelInstance: MeshRef + 内容版本 + CPU metadata / Transform / ID / Material
                     ↓
Scene.extract_render_data: CPU RenderProxy（gpu_mesh为空）
                     ↓
Renderer VulkanModelBindings: 精确查询原 GpuMeshCache，持有解析后的RenderProxy副本
                     ↓
原 Visibility / Chunk Demand / Draw / Shadow / Selection GPU pass
```

`MeshRenderMetadata`仅含源Handle/名称、index count、UV集数、SubMesh范围/Bounds、
Chunk Bounds及最低细节LOD号。不含Vk类型、资源句柄、状态机、回调或顶点/索引大payload。
GpuMesh上传时从同一个CPU资产制作它；Cache命中共享同一份metadata。
它没有指回GpuMesh的所有权，GPU销毁后CPU快照仍合法；也可完全不创建GPU对象而构造ModelInstance。
内容版本复用原artifact format/hash字符串，不使用最新UUID匹配或GPU地址伪装身份。

## 所有权与失效

- Scene只拥有CPU实例、资产引用和CPU元数据；clone共享元数据，不增加GPU对象引用数。
- Renderer的PendingModelUpload拥有尚未发布GPU引用；原请求Project/Scene/Runtime/Registry
  generation验证、取消和异步Ticket drain保持不变。删除/切Scene不能让旧请求发布到新对象。
- VulkanModelBindings是渲染数据缓存，不拥有Scene或另一套资产/驻留权威，不做IO、上传或GPU等待。
  它持有解析后的GPU leases；GpuMeshCache仍是唯一缓存与退休权威。
- 查询精确key，同时允许仍存于retired队列的旧内容版本。旧作者快照不被同UUID的新网格偷换。
  找不到精确内容时绑定为空，不回退最新版；新上传/缓存拓扑变化后可重新解析。
- 静态Scene publication和cache topology不变时复用原数组，不重新解析全部Mesh。
  绑定版本变化重建对应proxy；Transform/render-only插值只更新变化节点及其Chunk Bounds，
  不重拷贝字符串/拓扑或触发资源上传。独立published_pose_generation覆盖插值与权威generation碰撞。
- Scope切换、删除、对象替换用原Scene extraction scope、稳定GameObjectId及单调resource_binding_version隔离。
  缓存旧leases在重新解析期间保留，避免中途销毁仍需解析的退休版本。
- 最初覆盖集合仍由CPU拓扑配置，驻留完成由Renderer通过原mark_initial_chunk_resident通知。
  最低LOD/首次轮廓门禁不变；没有让CPU模型主动查询GpuMesh或提前宣布上传完成。
- In-flight引用与原GPU缓存retirement仍有效。Renderer Shutdown先按原机制完成GPU使用/上传，
  清draw/visibility缓存与绑定leases，再清GpuMeshCache，最后关闭PagePool。
  不新增每帧DeviceWaitIdle，也不依赖Scene析构触发最后一次GPU资源释放。

## 消费端和明确保留的边界

普通MeshRenderer/VulkanMesh路径不改；导入模型的实际Chunk/LOD/instanced/indexed/indirect、
材质及阴影/选择pass仍消费原VulkanVisibilitySystem和VulkanModelDrawPass数据。
Renderer各个需要模型GPU数据的入口使用同一个解析缓存，不建立每视图加载/驻留管线。
相机只改变原视图可见/需求数据，不成为网格绑定缓存失效键。

Editor原AABB Picking用相同源CPU SubMesh/Chunk Bounds和原世界变换；不改为三角形拾取或GPU读回。
ModelNode选择ID/范围、序列化、Undo恢复及C#身份均不变。Player使用同一个Renderer解析接点。

**剩余耦合**：RenderProxy/SceneRenderData仍是Scene与Renderer共用的过渡类型，
`RenderProxyMeshRange`保留强类型GpuMesh字段；Scene不填它，但类型边界尚未完全纯CPU。
Renderer的解析副本和原VisibleDrawList仍借用ModelInstance（材质/覆盖状态），需遵守同步Scope生命周期。
普通MeshRenderer→MeshAsset→VulkanMesh以及AssetManager部分GPU适配也仍保留。
进一步拆出纯CPU publication类型、移走所有借用实例及普通Mesh GPU适配会扩大多个绘制/预览接口，
不在本轮以完整RHI/ECS重写解决；不宣称整个scene目录已无Vulkan耦合。

## 验证入口

- ModelInstanceHeaderCheck独立翻译单元先包含公共头，若泄漏`VK_VERSION_1_0`即编译失败。
- ModelInstanceTests覆盖CPU创建/克隆/变换/材质/绑定版本与CPU RenderProxy；
  ChunkDemandWorkingSet沿用原驻留/LOD/预算断言，GPU绑定在测试的渲染适配侧提供。
- ModelBindingsTests验证Scene不拥有GPU、静态缓存复用、clone不增加GPU引用、
  精确旧版本退休保活/禁止最新版回退、重新上传绑定、Scope切换释放、render pose及generation碰撞，
  负/非均匀缩放Bounds只变换一次，以及未完成上传在目标删除/Project/Scene代际改变时拒绝发布和安全drain。
- GpuMeshResidencyTests验证CPU Bounds与GPU源Bounds一致，GPU资源释放后metadata仍合法，且不会阻止PagePool关闭。

Undo/Stop正式恢复入口在SceneRestoreTransaction::finalize按稳定UUID重新调用原queue_model_reference_runtime，
不恢复旧GpuMesh指针，也不新增恢复管线；现有同步prepare/commit/finalize/rollback策略保持原样。
不是承诺任意跨帧保存一份native CPU运行实例后可在缺失缓存时自动造GPU资源；精确绑定缺失明确不可绘制，
正常恢复/加载仍须走原Scene请求入口。首次解析/拓扑替换会持有额外渲染快照；未测大型模型CPU内存或FPS收益。

## 实际验证结果

最终 **35/35 Debug CTest通过，23.24秒，0跳过**。包含新增ModelBindings、独立公共头编译检查、
ModelInstance、ChunkDemandWorkingSet、InitialCoverage、RuntimeResourceReference、ModelDeleteLifecycle、
GpuMeshResidency、ChunkResidency/Scheduler、UploadQueueShutdown、AssetLoadJob、
Scene/Prefab/子树快照、RestoreTransaction/Candidate/Play与Project生命周期、Player加载/托管生命周期、
正式BuildService/Preflight/DataBuilder、实际模型预览、Point Shader、方向阴影、Selection、UI/World UI。
模型派生数据和TypedGPU字段不进入NativeManagedBridge，ABI/API不变；未修改托管源码。

构建成功：SenTwinEditor Debug、SenTwinPlayer Debug、EditorHeaderChecks及以上针对性测试目标。
公共头独立翻译单元已实际编译，不是只用文本搜索断言解耦。
VS2022 x64、缓存配套VS CMake 3.31.6-msvc6、build/sentwin、并行6，未清缓存。

真实GPU：RTX 3060 Laptop、Khronos Validation。
自动GPU回归（Point/ModelPreview/UI等）明确报告Validation错误0；
ModelPreview实际indexed draw=2、红/绿像素各506，不是仅创建组件或编译Shader。
既有两条SteamOverlay/Fossilize JSON缺失单独记录为loader环境消息，不计成Validation通过或失败。

### Editor与独立Player实际绘制

测试适配器 `SenTwinPlayerBuildServiceTests --model-boundary <workspace> <new-root>`
复用原导入器、ModelImportTransaction、ArtifactRegistry和正式PlayerBuildService，
将小OBJ生成当前正式Artifact，并在同一Scene放入2个共享导入模型、Cube、Plane、共享Neutral.mat及原灯光。
没有给Player加入Assimp或源文件导入能力；离线导入只在测试适配器中执行。

保留可编辑项目与独立包：

- `E:/Dev/NexusEngine/build/mg-1732/Project/LocalLighting.project`
- `E:/Dev/NexusEngine/build/mg-1732/Player/SenTwinPlayer.exe`

Player实际运行12秒，启用Khronos层，随后正常窗口关闭，exit0且包内所有文件SHA256不变。
不是只跑SceneSession，也没有强杀进程。
证据目录：`build/mg-1732/player-smoke-20261029-173345`。

日志确认：

- 两个导入实例创建/发布成功；首次uploadBytes=510，第二次=0。
- 两个Runtime owner共用1个GPU缓存active entry；2个Chunk resident，loading/failed均0。
- 稳定窗口PrimitiveDraw=2、ChunkIndexedDraw=1、ChunkIndirectCommand=2、Instance=4。
  两Chunk×两实例通过现有实例化/indexed MDI路径提交，未改变Draw Guard的原有fallback。
- Player总计7913帧、ModelDrawCalls=23733；这些是正确性/提交证据，**不是性能验收或FPS收益**。
- Shutdown日志：Active=1、Retired=0、ExternalReferences=0，随后原页池/资源关闭无错误。

Editor用同一项目和现有固定相机/ready后4秒自动退出测试开关实际运行；不是修改持久化相机。
Scene View实际PrimitiveDraw=3（含原Grid）、ChunkIndexedDraw=1、ChunkIndirectCommand=2、Instance=4；
模型首次上传510字节、第二实例0，正常完成Upload drain和GPU barrier(Result=0)。
Scene文件SHA256不变、Undo/Redo计数0，stderr未发现VUID/Validation Error。
这次测试为Scene单视图，不能冒充双视图交互或人工像素观感验收。
日志：`build/mg-1732/editor-stdout.log`、`editor-stderr.log`，
完整trace在该项目 `logs/SenTwinEditor-20261029-173727.log`。

### 范围、日志与未执行项

实际文件范围：

- 新CPU `assets/model/MeshRenderMetadata.h`；ModelInstance.h/.cpp。
- RenderProxy.h/.cpp、Scene.cpp的CPU范围/插值发布；EditorLayer仅替换原拾取中的Bounds来源。
- GpuMesh.h/.cpp共享CPU metadata；GpuMeshCache.h/.cpp增加精确版本查询，退休策略不变。
- 新 `rhi/vulkan/VulkanModelBindings.h`；VulkanRenderer.h/.cpp的解析接点、Pending所有权及Shutdown清理。
- ModelInstance/HeaderCheck、ModelBindings、ChunkDemandWorkingSet、GpuMeshResidency及正式发布测试适配器；CMake测试接线。
- 本文、architecture、editor-progress、model-reference-maintenance。

本轮未编辑VulkanVisibilitySystem/VulkanModelDrawPass的算法、预算、分组和提交策略，没有Shader、
资产格式/UUID、序列化或公开脚本API变更，也没有Editor/Player宿主生命周期提取。

日志均留在build：

- `model-gpu-boundary-first-build-20261029.log`、`regression-build`、`final-source-build`：阶段和应用/测试构建。
- `model-gpu-boundary-lifecycle-build-20261029.log`、`async-build`：补齐生命周期和异步目标。
- `model-gpu-boundary-delivery-ctest-20261029.log`：最终35项结果。
- `model-gpu-boundary-package-20261029.log`、`player-smoke`：正式发布及独立运行结果。
  上述简写文件名均以`model-gpu-boundary-`开头、`-20261029.log`结尾。

中间记录保留：首次33项回归有6项因目标未构建Not Run，补构建后最终35项全部执行通过；
新绑定夹具首次漏填合法Model.bounds，已修正测试数据并重新构建/通过，不把该次失败冒充引擎回归。

尚未进行真实窗口里的“上传中点击删除/切换Project”、长时间Reimport/Undo压力或大型工业模型性能验收；
相应取消/Scope拒绝/未完成Ranges drain、精确重绑和Scene恢复已有无窗口测试，但不等价于这些GUI组合。
Scene/Game视图策略回归通过，双视图实际编辑观感未在本批手动验收。
额外渲染快照的CPU内存/复制、批量旧版本查找及大模型性能未量化，不宣称FPS/内存收益。
上述RenderProxy类型、借用实例和普通Mesh资源适配的剩余耦合明确保留，不扩展为完整RHI重写。

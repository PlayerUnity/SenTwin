# Nexus Engine 当前进度与交接说明

更新时间：2026-07-30

## 1. 当前结论

Nexus Engine 已经从基础 Vulkan 编辑器雏形推进到“组件化场景 + 项目资源闭环 + 自有模型 Artifact + 大模型运行时技术验证”阶段。

当前可以完成的主流程：

```text
创建/编辑 Material
→ 导入 FBX、OBJ、glTF 或 GLB
→ 生成 .meta 和 Nexus Artifact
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

### 3.3 Material 资源闭环

- `.nmat` 独立资源格式。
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

- `.nmodel`、`.nmesh`、`.nmaterial`、`.ntexture`。
- `Library/ArtifactRegistry.nregistry` 持久化 Registry。
- Source 到 Artifact 的依赖图和反向依赖。
- Artifact Header、Content Hash、Format Version 和范围校验。
- `.nmesh` 二进制 Section 与 Chunk Payload Range。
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

- `TextureAsset` CPU 数据结构和 `.ntexture` Artifact。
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

## 4. 部分实现与需要继续收敛的内容

### 4.1 Scene

- Camera/Directional Light 已组件化，但 Scene 内仍有少量兼容适配数据需要逐步收敛。
- `ModelInstance` 仍承担模型节点与运行时 GPU 绑定适配，不应误认为已经完成纯组件化运行时。
- 多 Scene 创建、切换和项目默认场景配置还不是完整工作流。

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

## 5. 规划功能

- 完整 Play Mode 和运行时状态隔离。
- 通用 Add Component。
- Undo/Redo。
- Prefab。
- 多选和完善的 Snap。
- 脚本系统与运行时热重载。
- 动画播放、Animator 和 GPU Skinning。
- 阴影、多光源和完整光照体系。
- 自动化渲染截图对比。
- Linux / 麒麟持续集成和国产 GPU 兼容矩阵。

### 5.1 BC 纹理压缩

**后续按实际需求实施，数字孪生前期可以不做。**

目标方案：

- Base Color、Emissive：sRGB BC 格式。
- Normal：BC5 Linear。
- Metallic、Roughness、Occlusion：Linear 数据格式。
- 只在导入阶段压缩。
- `.ntexture` 保存完整压缩 Mip Payload。
- 运行时只上传压缩数据，不执行压缩。
- 检测设备支持；不支持时使用 RGBA8 Artifact。

## 6. 推荐开发顺序

当前步骤中的基础模块已经存在，接下来重点是完善、回归和收敛：

```text
1. FBX 外部贴图自动复制
   完善真实资产路径、中文、同名贴图和移动/Reimport。

2. 纹理异步 GPU 上传
   完善预算、取消、失败回收、场景切换和 Shutdown。

3. VulkanTextureSystem
   继续移除 Renderer 中的纹理职责。

4. VulkanVisibilitySystem
   稳定 Active Demand、Chunk/LOD/Meshlet/Hi-Z 和统计。

5. VulkanModelDrawPass
   稳定批次、Instancing、Indirect Draw 和 Indexed 回退。

6. 收敛 VulkanRenderer
   只保留帧、Target、Pass、Command Submit 和 Present。

7. 更新文档
   每次架构边界变化后同步 architecture.md 和本文件。

8. 按实际需求深化多 UV
   当前 UV0/UV1 足够时不要提前扩展。

9. 按实际需求实现 BC 离线压缩
   数字孪生前期不作为阻塞项。
```

## 7. 当前测试与构建

当前 CMake 注册 25 项测试，覆盖：

- GameObject、Transform、Hierarchy、Selection。
- Model Instance、InitialCoverage 和运行时引用。
- Asset Registry、Model Artifact、AssetLoadJob。
- Staging、Upload Shutdown、GPU Page、Vulkan Page Pool。
- Chunk Demand、Priority、Residency 和 Upload Scheduler。
- LOD、Meshlet、Hi-Z。
- Texture ColorSpace 和 Texture Residency。

常用命令：

```powershell
cmake --build build --config Debug --target ALL_BUILD -j 1
ctest --test-dir build -C Debug --output-on-failure
```

并行 MSVC 构建如果出现同一个 `vc143.pdb` 写锁竞争，应避免同时从 Visual Studio 和命令行构建，或暂时降低并发。

## 8. 修改约束

- 不重新搭建框架，不恢复旧场景对象体系。
- 新 Scene 功能使用 GameObject + Component。
- 新资源引用使用 UUID / AssetHandle。
- Assimp 只用于导入阶段；运行时只读取 Nexus Artifact。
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
2. `docs/architecture.md`
3. `CMakeLists.txt`
4. `src/VulkanApp.cpp`
5. `src/scene/Scene.h`
6. `src/scene/GameObject.h`
7. `src/scene/SceneRenderData.h`
8. `src/assets/AssetManager.h`
9. `src/assets/registry/AssetRegistry.h`
10. `src/assets/artifact/PersistentArtifactRegistry.h`
11. `src/assets/import/ModelImportService.h`
12. `src/assets/import/AssimpMeshImporter.h`
13. `src/assets/artifact/ModelArtifact.h`
14. `src/rhi/vulkan/VulkanTextureSystem.h`
15. `src/rhi/vulkan/VulkanVisibilitySystem.h`
16. `src/rhi/vulkan/VulkanModelDrawPass.h`
17. `src/VulkanRenderer.h`
18. `src/editor/EditorLayer.h`
19. `src/editor/EditorProjectPanel.h`

## 10. 交接判断

当前最重要的不是继续增加孤立功能，而是：

1. 用固定真实资产集验证模型和纹理导入。
2. 用 Release 固定场景验证大模型性能和误消失。
3. 完成 Renderer 各子系统边界收敛。
4. 保持文档、Artifact 版本和测试同步。

数字孪生前期应优先保证节点层级、资源引用、场景交互、大模型稳定显示和可诊断性。完整 PBR、任意多 UV 和 BC 压缩可以根据项目数据需求后置。

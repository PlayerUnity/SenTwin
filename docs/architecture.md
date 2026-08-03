# Nexus Engine 架构说明

更新时间：2026-07-30

## 1. 文档定位

本文以当前仓库源码为准，描述 Nexus Engine 已经落地的结构、仍在收敛的技术实现和后续规划。

状态定义：

- **已实现**：已有实际代码路径，并且可以参与编辑器运行或自动化测试。
- **部分实现**：主流程已经接通，但兼容性、性能、工具体验或平台验证尚未达到生产要求。
- **规划**：只有数据类型、格式预留或设计结论，不能视为已完成能力。

Nexus Engine 当前仍是面向国产化环境的三维引擎与编辑器技术原型，不是完整商业引擎。主要开发和验证环境是 Windows、Visual Studio 2022、CMake 与 Vulkan；麒麟 Linux 和国产 GPU 尚未完成实机验证。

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
Nexus CPU Assets
        ↓ Import Transaction
.nmodel / .nmesh / .nmaterial / .ntexture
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

当前组件：

- `TransformComponent`
- `MeshRendererComponent`
- `ModelComponent`
- `CameraComponent`
- `DirectionalLightComponent`

普通 Primitive 与导入模型已经使用同一套 GameObject 身份体系。旧的普通可渲染对象所有权路径已经移除。

### 4.2 ModelInstance 适配

**部分实现**

- `ModelComponent` 通过 GameObject 包装运行时 `ModelInstance`。
- 模型保留导入节点名称、父子层级、局部 Transform、Mesh/Material 引用以及 Chunk/LOD/Meshlet GPU 路径。
- GameObject Transform 和 Active 可以控制整个模型。
- 模型节点可以作为编辑器内部子选择。

`ModelInstance` 当前仍是模型运行时资源和节点数据的适配对象，不等同于第二套编辑器对象身份。后续可以继续收敛其所有权，但不应在未验证前直接移除。

### 4.3 Camera 与 Light

**部分实现**

- Camera 和 Directional Light 已通过组件进入 GameObject、Hierarchy、Inspector 和 Scene 保存格式。
- Scene 中仍保留少量 `CameraObject` / `LightObject` 兼容适配数据，用于现有 Game View 和光照路径同步。
- 这些兼容对象不是新的场景对象体系，后续应在渲染数据提取稳定后继续收敛。

### 4.4 Scene 格式

**已实现**

- 当前 Scene 格式版本为 v4。
- 保存内容包括 GameObjectId、Name、Active、父子关系、Transform、组件和资源引用。
- `MeshRendererComponent` 保存 MeshRef / MaterialRef。
- `ModelComponent` 保存 ModelRef 与 Instance Transform。
- 加载时通过 AssetManager 和 Artifact Registry 恢复资源。
- Missing Material 使用默认材质；Missing Model 保留缺失状态并输出日志。
- 旧版 `objects` / `model_instances` 场景可以迁移读取，重新保存后写入 v4。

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

**部分实现**

- Play/Pause/Step 目前主要是编辑器工具栏与状态入口，不代表完整运行时 Play Mode。
- 尚未形成通用 Add Component、Undo/Redo、Prefab、多选和脚本工作流。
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

项目 Material 使用 `assets/**/*.nmat`；`AssetManager` 负责加载和缓存 MaterialAsset。

### 6.2 Persistent Artifact Registry

**已实现**

- `Library/ArtifactRegistry.nregistry` 持久化 Artifact 身份和来源关系。
- 保存 Artifact UUID、类型、相对路径、Source UUID、Source Path、依赖和格式版本。
- 建立依赖与反向依赖索引。
- 支持 Valid、SourceMissing、ArtifactMissing、Orphaned、ImportFailed 生命周期状态。
- 支持 reconcile、从磁盘修复/重建和 Clean Unused Artifacts。

磁盘 Artifact 生命周期和内存 Residency 是两个独立概念，不能混用。

## 7. 模型导入与 Artifact

### 7.1 导入边界

**已实现**

- `IMeshImporter` 是统一模型导入接口。
- `AssimpMeshImporter` 是当前实现。
- `ModelImportService` 负责选择 Importer、复制源文件、处理依赖和启动导入。
- 当前入口识别 FBX、OBJ、glTF 和 GLB。
- Assimp 只存在于编辑器/资源导入阶段；运行时不直接解析源模型。

导入结果转换为 Nexus 自有 CPU 数据：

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

### 7.4 Nexus Artifact

**已实现**

- `.nmodel`：模型节点和资源引用。
- `.nmesh`：顶点、索引、Chunk、LOD、Meshlet 与 GPU Layout 元数据。
- `.nmaterial`：导入材质数据。
- `.ntexture`：纹理描述、Mip 表和 Payload。
- Artifact Header 包含类型、格式版本、文件范围和内容哈希。
- 旧 Mesh Artifact 会明确要求 Reimport，不静默按新格式读取。
- `.nmesh` 支持 Chunk Payload Range 和按 Range 读取。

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

- 独立 `.nmat` Material 资源、UUID、Project 创建、选择和 Inspector 编辑。
- Scene 通过 MaterialRef 引用资源。
- 多个对象共享同一 Material 时可以同步更新。
- 独立 `.nmat` 当前保存 Base Color、Metallic、Roughness 和基础 Texture Slot。
- 导入模型使用的 CPU Material 另外支持 Double Sided、Alpha Mode，以及 Base Color、Normal、Metallic、Roughness、Metallic/Roughness、Occlusion 和 Emissive 纹理语义。

独立 `.nmat` 与导入模型的 `.nmaterial` 当前仍是两条相关但尚未完全统一的数据路径，不能把导入材质的全部能力视为 `.nmat` Inspector 已经具备。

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
- `.ntexture` 读取与必要处理不阻塞模型完整轮廓显示。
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
- `.ntexture` 保存完整压缩 Mip Payload。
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

目标保留职责：

- 帧生命周期
- Render Target
- Graphics Pipeline 调度
- Render Pass 执行
- Command Buffer 录制与提交
- Swapchain 重建
- Present

**部分实现**

已经迁移到三个子系统的重复缓存、纹理管理、可见性决策和模型 Draw 辅助函数已从 Renderer 清理。当前 `VulkanRenderer.cpp` 仍承担部分异步模型结果提交、运行时引用同步、性能统计和 Scene Pass 编排，因此“只保留目标职责”仍是正在收敛的边界，不能描述为已经彻底完成。

新功能状态不得直接继续堆入 `VulkanRenderer.cpp`。纹理、可见性和模型绘制逻辑必须进入对应子系统。

## 12. 测试与能力边界

**已实现**

- 当前 CMake 注册 25 项自动化测试，覆盖 GameObject、Transform 层级、Scene 容器、Selection、Model Instance、Asset Registry、Model Artifact、AssetLoadJob、Chunk Residency、GPU Page、Upload Shutdown、LOD、Meshlet、Hi-Z 和 Texture Residency 等。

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

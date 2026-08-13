# Nexus Engine 架构说明

更新时间：2026-08-12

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

### 2.1 运行环境与目录边界

Nexus 将运行环境明确分为四类。各类目录具有不同的所有者和生命周期，不能通过进程当前工作目录混用：

| 目录类别 | 上下文 | 当前内容 | 写入原则 |
| --- | --- | --- | --- |
| Hub Installation | `HubRuntimeContext` | `NexusHub`、Hub Resources 和 Hub 运行依赖 | 正式安装环境按只读资源处理，不保存 Editor 或项目数据 |
| Editor Installation | `EditorRuntimeContext` / `EditorInstallation` | 按版本隔离的编辑器、`assets/editor`、Shader、Template 和运行依赖 | 由 Manifest 标识；正式安装环境按只读资源处理 |
| Hub / Editor User Data | `HubUserDataContext` / `EditorUserDataContext` | Hub 设置、Editor 安装注册表、最近项目、日志、Editor 设置和会话 | 位于用户配置目录；Hub 与 Editor 相互隔离 |
| User Project | `ProjectContext` | `.nproject`、Assets、Library、Logs、Temp、ProjectSettings | 只保存该项目的数据，不得回写 Editor Installation |

Windows 上 Hub User Data 默认位于 `%LOCALAPPDATA%\NexusEngine\Hub\`，Editor User Data 默认位于 `%LOCALAPPDATA%\NexusEngine\Editor\`；麒麟 Linux 为两者预留对应 XDG 配置目录。User Project 可以位于用户选择的任意安全、可访问目录，正式打包版本不得把 Hub 或 Editor Installation 当作项目根目录。

Windows 正式布局已分离 Hub 和 Editor：Hub 位于 `Hub/`，Editor 位于 `Editors/<version>/`，可以并存多个版本。Hub 通过 `EditorInstallationRegistry` 和 `EditorManifest.json` 发现 Editor，不再假定 Editor 与 Hub 位于同一目录。CMake/CPack 分别生成 Hub 与带版本的 Editor 发布包，并执行各自的安装布局检查。开发构建可以由 CMake 注入 Development Editor Candidate，但正式包不扫描源码或 `build` 目录。

```text
NexusEngine Installation
├── Hub/NexusHub.exe
├── Hub/Resources
└── Editors/<version>
    ├── EditorManifest.json
    ├── NexusEditor.exe
    ├── assets/editor
    ├── shaders
    └── Templates

%LOCALAPPDATA%/NexusEngine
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
├── <ProjectName>.nproject
├── Assets
├── Library
├── Logs
├── Temp
└── ProjectSettings
```

### 2.2 编辑器与项目上下文

**已实现**

- `EditorRuntimeContext` 从可执行文件位置发现 `InstallationRoot`，并提供 EditorResources、Shader、Font、Icon、Theme、Built-in Resource 和 Template 根目录。正式路径不依赖进程 Current Working Directory；Debug 开发构建可以使用 CMake 注入的开发根目录作为兼容来源。
- `ProjectDescriptor` 是 `.nproject` 的 UTF-8 描述数据，保存格式版本、引擎版本、项目名称、项目 UUID 和各项目目录名称。
- `ProjectContext` 保存规范化绝对路径，包括 ProjectFile、ProjectRoot、AssetsRoot、LibraryRoot、LogsRoot、TempRoot 和 ProjectSettingsRoot。Asset、Registry、Artifact、Scene、Import、项目日志和项目会话从该上下文取路径。
- `ProjectSettingsService` 读写 `ProjectSettings/ProjectSettings.json`，第一版保存默认 Scene、VSync/MSAA/LOD/Meshlet/Hi-Z 渲染选项、Linear/Gamma 颜色空间、模型导入默认值和项目单位。文件采用 UTF-8、临时文件和原子替换；缺失或损坏时返回默认设置，损坏只产生项目日志警告，不阻止项目启动。
- `EditorSession` v2 位于项目 `Library/EditorSession.json`，只保存可丢弃的用户工作状态：当前/最近 Scene、ImGui 面板布局、Scene Camera、稳定 GameObjectId 选择和 Project 面板目录。它不写入 `.nscene` 或 `ProjectSettings`，并通过 `ProjectUuid` 拒绝跨项目恢复。
- Session 中 Scene 和 Project 目录使用当前 Assets 相对路径，选择使用稳定 GameObjectId；不存在、越界或属于其他项目的数据会按字段安全丢弃。Scene 尚未具备独立 Asset UUID，因此当前/最近 Scene 属于文档路径状态，而不是通用资源引用；其他资源引用仍由 Scene/Component 的 Asset UUID 管理。
- 有效 Session 优先于项目默认 Scene；Session 无效时使用 ProjectSettings 中的 Assets 相对默认 Scene，再回退到项目已有 Scene或内存 Untitled。模型导入入口已应用项目级导入默认值；渲染选项、颜色空间和项目单位目前为持久化数据模型，尚未全部动态接入 Vulkan 重建流程。
- `ProjectLoader` 读取并验证 `.nproject`，阻止目录越出 ProjectRoot，准备必要目录并检查权限。结构化错误覆盖文件缺失/损坏、格式版本、UUID、安全路径、目录创建、权限和引擎版本不匹配。
- `EditorProjectLifecycle` 是 NexusEditor 当前项目的唯一生命周期状态机，维护 `Unloaded → Loading → Loaded → Closing → Closed`，任一加载或初始化错误进入 `Failed`。它接收 ProjectLoader 成功结果，并强制实际模块按 Project Log、AssetManager、Asset Registry、Artifact Registry、Scene Session、Renderer 顺序上报；取消或乱序会拒绝继续初始化。关闭时由现有 Renderer 反向收尾 GPU 上传、后台任务、Scene 和 Asset 资源，最后关闭项目日志并释放生命周期持有的 ProjectContext。
- 关闭窗口并通过未保存 Scene 确认后，Lifecycle 在最终收尾 UI 帧之前进入 `Closing`。Editor 随即禁止新的 Import/Reimport、Asset Event、Model/Chunk/Texture/GPU Upload，取消未提交的 Import 与 Artifact Job，通过 Upload Queue Timeline/Fence drain 已提交任务，保存允许保存的 Scene 和 EditorSession，再依次释放可见性/CPU-GPU Cache、Scene、AssetManager、Registry、Vulkan 资源，项目日志最后关闭。`ProjectContext` 在 `complete_close()` 前始终保留。
- `Project Diagnostics` 面板只读显示项目身份、`.nproject`、项目目录、当前 Scene，以及 Asset/Artifact/Persistent Registry 的条目与健康状态。面板可打开项目和日志目录、请求全量 Registry 重建，并在确认后清理项目 Temp 与未引用 Artifact；Project UUID 不提供编辑入口。
- `ProjectCreationService` 提供不依赖 UI 的事务式项目创建：在临时目录生成标准结构，从 `EditorRuntimeContext::TemplateRoot` 应用 Empty 模板，通过 `ProjectLoader` 验证后再发布最终目录；失败不会留下半成品项目。
- `ProjectTemplateCatalog` 扫描 `TemplateRoot/*/Template.json`，向 Hub 提供模板身份、名称、说明、图标、格式版本、可用状态和诊断；当前仅启用 Empty，损坏、版本不兼容或携带生成缓存/固定 ProjectUuid 的模板不可创建。
- `OpenExistingProjectJob` 在 Hub 后台对用户明确选择的 `.nproject` 执行完整 `ProjectLoader` 加载；只有成功结果才提交到 `RecentProjectsStore` 并启动 Editor，失败结果不会进入最近项目或调用项目创建服务。
- Hub 的 `Locate Project` 通过后台加载候选 `.nproject` 并比较稳定 `ProjectUuid`：一致时仅更新原记录规范化路径且保留 LastOpenedTime；不一致时要求用户明确选择作为新项目添加，禁止按文件名猜测身份。
- `HubPlatformShell` 集中处理已校验绝对 `.nproject` 的文件管理器定位与路径复制；Windows 使用 Shell/Clipboard 宽字符 API，不经过命令解释器，麒麟 Linux 保留结构化平台扩展入口。
- `EditorLaunchService` 只接受已验证的 `ProjectContext` 和具体 `EditorInstallation`，使用该安装的可执行文件传递绝对 `--project` 路径；它不自行搜索版本，不会切换工作目录。
- `EditorLaunchService` 同时跟踪由当前 Hub 启动的 Editor 进程（ProjectUuid、PID、StartTime、Executable、运行状态）；同项目重复启动必须经用户选择聚焦或新实例，Hub 不拥有或终止 Editor 进程。
- `EngineVersionCompatibility` 在 Hub 启动 Editor 前比较项目与本地 Editor 的 `major.minor.patch` 版本：完全一致为 Compatible；仅 patch 不同或项目未声明版本为 Warning，必须由用户确认；major/minor 不同或版本格式非法为 Incompatible，并阻止启动。ProjectLoader 允许 Warning 结果继续进入 Hub，但拒绝 Incompatible。
- `HubTaskQueue` 为 Hub 提供统一任务视图，覆盖项目校验、项目创建、模板扫描和 Editor 启动。任务统一使用 Queued、Running、Completed、Failed、Cancelled 状态，并记录进度、耗时、错误和取消能力；后台结果由主线程按预算提交，完成历史有保留上限，关闭 Hub 时取消并等待尚未结束的可取消任务。
- `HubErrorPresenter` 将 ProjectLoad、ProjectCreation、Template 和 EditorLaunch 的结构化错误转换为简洁用户提示；底层错误码、路径、参数和文件系统诊断写入 Hub Trace 日志并可复制。相同稳定错误会合并计数，避免重复卡片或弹窗风暴。
- NexusHub 复用 spdlog 封装，但日志固定写入 `HubUserDataContext::logs_root`，文件名使用 `NexusHub-<timestamp>.log`。文件 sink 通过 `std::filesystem::path` 打开并写入 UTF-8，支持中文用户目录。事件按 `Hub.Startup`、`Hub.TemplateScan`、`Hub.ProjectValidation`、`Hub.ProjectCreation`、`Hub.RecentProjects` 和 `Hub.EditorProcess` 分类；Editor User Data 和项目 Logs 不参与 Hub 日志，轮询更新不产生日志。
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

### 2.4 NexusHub 与本地 Editor 版本管理

**已实现（本地版本管理 MVP）**

- Development Compatibility 只用于 Debug 开发构建，并且仅在没有显式项目、也没有可恢复最近项目时启用。
- 兼容入口可以使用源码开发根目录构造旧项目上下文，但不再修改 `std::filesystem::current_path()`；运行时项目路径仍全部来自构造出的 `ProjectContext`。
- Release/正式打包不注入开发根目录，不得回退读取安装目录内的 Assets、Library、Logs 或 Temp。

- `HubRuntimeContext` 保存 Hub Installation、Hub Resources、EditorsRoot、Hub Settings、Hub Logs、InstalledEditors Registry 和 Template Catalog 路径，不再持有单一 Editor 路径假设。
- `HubUserDataContext` 将 HubSettings、InstalledEditors、RecentProjects 和 Hub Logs 隔离到 `%LOCALAPPDATA%/NexusEngine/Hub`；`EditorUserDataContext` 只保留 Editor 设置、日志和按 ProjectUuid 隔离的会话。
- `EditorManifest` 标识每个 Editor 安装的版本、平台、架构、可执行文件、BuildType/Commit、MinimumHubVersion 与必需资源，并检查格式、路径越界和平台/架构。
- `EditorInstallationRegistry` 持久化多个本地 Editor，支持 ID/版本/路径查询、去重、校验、默认版本和失效记录；`EditorInstallationScanner` 只扫描受管 EditorsRoot 中带 Manifest 的直接子目录。
- `EditorVersionResolver` 按项目 EngineVersion 返回 ExactMatch、CompatibleMatch、VersionMissing、InstallationMissing、InstallationDamaged 或 Incompatible；既有项目不会静默改用默认 Editor。
- Hub 安装页由 Registry 驱动，支持导入本地 Manifest、设置默认 Editor、重新校验和移除记录。Create Project 使用明确 EditorVersion 并写入 `.nproject`。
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
- 项目首次打开按“有效 EditorSession → Assets 中已有 Scene → 内存 Untitled”选择初始 Scene。Untitled 包含基础 Camera 和 Directional Light，但启动阶段不写入 `.nscene`。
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

- 当前 CMake 注册 60 项自动化测试，除 GameObject、Scene、Asset、Artifact、GPU Residency、LOD、Meshlet、Hi-Z 和 Texture 等引擎能力外，也覆盖 Runtime/Project Context、ProjectSettings、EditorProjectLifecycle、项目加载与事务式创建、命令行解析、最近项目、双项目隔离、项目启动和 Hub 无窗口端到端流程。Hub 端到端测试使用独立临时 RecentProjectsStore 与假 Editor 进程启动器，不读取用户真实配置，也不要求 Vulkan 窗口；同时验证 Editor Installation、Editor User Data 与两个 User Project 的 Assets、Library、Logs、Temp、ProjectSettings 和会话边界。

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

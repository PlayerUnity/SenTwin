# NexusEngine 项目交接文档

更新时间：2026-07-21

本文用于把当前 NexusEngine 项目迁移到新的 Codex 任务继续开发。当前应暂停新增功能，先以稳定交接、代码理解、风险确认为主。

## 1. 项目目标与当前阶段

NexusEngine 的目标是自研一套国产化方向的三维引擎与编辑器雏形，技术路线参考 InfEngine / Unity / 熔炉类编辑器体验：

- 使用 C++ 搭建底层引擎。
- 使用 Vulkan 作为首要图形 API，为 Linux、麒麟系统和国产 GPU 适配预留空间。
- 使用 Dear ImGui 搭建编辑器界面。
- 先完成可演示的编辑器雏形，再逐步完善材质、光照、资源系统、模型导入和平台适配。

当前阶段：已经从“能打开 Vulkan 窗口”推进到“具备 Unity 风格基础编辑器雏形”。现在已有 Scene / Game / Hierarchy / Inspector / Project / Console 面板，可以创建对象、编辑 Transform、编辑基础材质和方向光，并能在 Scene / Game 视图中看到实时渲染结果。

当前还不是完整商业引擎，主要仍处于原型和架构打底阶段。

## 2. 当前技术栈、编译环境和主要依赖

开发环境：

- Windows
- Visual Studio 2022 Community
- CMake Presets
- Vulkan SDK
- vcpkg

核心语言和构建：

- C++20
- CMake
- MSVC x64 Debug 构建

主要依赖：

- Vulkan SDK：渲染后端、Validation Layer、Shader 编译工具。
- GLFW：窗口、输入、Vulkan Surface 创建。
- Dear ImGui：编辑器 UI。
- ImGuizmo：Transform Gizmo。
- spdlog：日志系统。
- glm：数学库。
- nlohmann-json：Scene 保存 / 加载。
- glslangValidator：GLSL 编译到 SPIR-V。

当前 vcpkg 使用路径应以 `C:\vcpkg` 为准，不建议继续使用 Visual Studio 自带的 vcpkg 目录作为主 vcpkg root。

## 3. 已完成的功能

### 3.1 Vulkan 与窗口基础

- GLFW 窗口创建。
- Vulkan Instance / Surface / Physical Device / Logical Device。
- Vulkan Validation Layer 和 Debug Messenger。
- Swapchain 创建、销毁和窗口缩放重建。
- Depth Buffer。
- 多帧同步。
- 修复过 swapchain semaphore 复用导致的 Validation Error。
- 支持 Scene / Game offscreen framebuffer。
- 窗口 resize、Scene View resize、Game View resize 已有基础处理。

### 3.2 编辑器基础布局

- Dear ImGui Vulkan backend 接入。
- Docking 布局。
- Unity 风格基础编辑器布局。
- Scene 面板。
- Game 面板。
- Hierarchy 面板。
- Inspector 面板。
- Project 面板。
- Console 面板。
- Toolbar。

### 3.3 Scene 与对象编辑

- `Scene` 管理对象列表。
- `RenderObject` 增加名称、Transform、MeshRef、MaterialRef。
- 支持默认 Cube / Quad。
- 支持 Main Camera。
- 支持 Directional Light。
- Hierarchy 从 Scene 读取对象列表。
- 点击 Hierarchy 可选中对象。
- 支持右键创建 Cube / Quad。
- 支持删除、复制对象。
- Inspector 可编辑对象名称。
- Inspector 可编辑 Position / Rotation / Scale。
- 修改 Inspector 后实时影响 Vulkan 渲染。

### 3.4 Scene View / Game View

- Scene View 使用独立的 `EditorCamera`。
- Game View 使用 Scene 中的 Main Camera。
- 鼠标悬停 Scene 面板时可以控制编辑器相机。
- 右键 + WASD 才移动 Scene View 相机，避免和 W/E/R 工具快捷键冲突。
- Shift 临时加速移动。
- 鼠标滚轮前后移动。
- 右键 + 鼠标滚轮调节飞行速度。
- F 聚焦选中对象。
- 修复过上下、左右视角方向与 Unity 相反的问题。
- 修复过 A / D 方向反的问题。

### 3.5 Gizmo 与编辑体验

- 接入 ImGuizmo。
- 支持 Move / Rotate / Scale。
- 支持 W / E / R 快捷键切换工具。
- 支持 Local / World 模式。
- Gizmo 拖拽时屏蔽相机输入。
- Inspector Rotation 使用角度显示和编辑。
- Transform 内部旋转升级为四元数，减少欧拉角旋转异常。
- 增加 View Gizmo，显示 X / Y / Z 方向。
- 增加选中对象高亮。
- 增加 Scene View 地面基准网格。
- 地面网格只显示在 Scene，不显示在 Game。
- 地面网格不进入 Hierarchy，也不保存到 Scene 文件。
- 地面网格支持跟随相机的无限延伸效果和密度调整。
- Toolbar 增加网格显示开关和网格大小设置。

### 3.6 材质与光照

- 新增基础 Material 数据。
- Material 支持 baseColor、roughness、metallic、texture slot 预留。
- `baseColor` 已接入 Vulkan shader。
- Inspector 修改 baseColor 后，Scene / Game 视图会实时变色。
- Mesh 顶点增加 normal。
- PrimitiveMeshFactory 为 Cube / Quad 生成 normal。
- Fragment Shader 增加基础 Lambert 光照。
- Directional Light 的 rotation / color / intensity 已影响渲染。

### 3.7 资源系统雏形

- 新增 `AssetManager`。
- 新增 `AssetHandle`。
- 新增 `AssetUuid`。
- 新增 `MaterialAsset`。
- MeshAsset 由 AssetManager 管理。
- MaterialAsset 由 AssetManager 管理。
- RenderObject 开始通过 AssetHandle 引用 MeshAsset / MaterialAsset。
- 多个对象可以共享同一个 MeshAsset。
- 为后续 glTF / FBX 模型导入预留 Asset UUID。

### 3.8 保存 / 加载

- 使用 nlohmann-json。
- 默认场景路径：`assets/scenes/default.nscene`。
- 当前可保存 / 加载：
  - Camera
  - Light
  - RenderObject 列表
  - Transform
  - Mesh 类型 / MeshAsset 信息
  - Material 数据
  - Material color 显示效果

## 4. 当前工程目录和核心模块职责

主要目录：

- `src/`：引擎和编辑器主体源码。
- `src/platform/window/`：窗口抽象和 GLFW 实现。
- `src/rhi/`：渲染接口抽象。
- `src/rhi/vulkan/`：Vulkan RHI 实现。
- `src/rhi/null/`：NullRHI，实现无 Vulkan / 无显卡环境下的空渲染器。
- `src/editor/`：编辑器 UI、EditorLayer、ImGuiLayer、EditorCamera、Console、ProjectPanel。
- `src/scene/`：Scene、RenderObject、CameraObject、LightObject、Transform、MeshAsset 等场景数据。
- `src/assets/`：AssetManager、AssetHandle、AssetUuid、MaterialAsset。
- `shaders/`：GLSL shader 源文件。
- `assets/`：项目资源目录，当前包含 scene 文件和后续资源文件。
- `docs/`：架构和进度文档。

核心模块职责：

- `VulkanApp`：应用生命周期入口，负责 Window、Renderer、ImGuiLayer、Scene 的组合。
- `IWindow` / `GlfwWindow`：窗口和输入抽象，避免上层直接绑定 GLFW。
- `IRhiRenderer`：渲染器接口，为 VulkanRhiRenderer 和 NullRhiRenderer 预留统一入口。
- `VulkanRhiRenderer`：Vulkan RHI 的外部包装层。
- `VulkanContext`：Vulkan instance、device、queue、surface 等上下文。
- `VulkanSwapchain`：swapchain、image view、render pass、depth、framebuffer 等。
- `VulkanOffscreenRenderTarget`：Scene / Game 面板使用的 offscreen framebuffer。
- `VulkanRenderer`：当前主要 Vulkan 渲染逻辑，包括 mesh、pipeline、command buffer、sync、Scene/Game 渲染和 ImGui texture 注册。
- `VulkanMesh`：GPU mesh buffer。
- `VulkanBufferUtils`：Vulkan buffer / image / image view 工具函数。
- `EditorLayer`：编辑器主界面和各面板逻辑。
- `EditorCamera`：Scene View 第一人称编辑器相机。
- `ImGuiLayer`：ImGui 初始化、frame begin/end、Vulkan backend 对接。
- `EditorConsole`：编辑器内日志面板。
- `EditorProjectPanel`：Project 面板，读取真实 assets 目录。
- `Scene`：场景数据所有者。
- `RenderObject`：可渲染对象数据。
- `Transform`：位置、旋转、缩放，内部旋转使用四元数。
- `CameraObject`：Game View 使用的相机对象。
- `LightObject`：当前方向光对象。
- `AssetManager`：MeshAsset / MaterialAsset 的运行期管理雏形。

## 5. 重要架构决策及原因

### 5.1 Vulkan-first

选择 Vulkan 是因为它天然更适合跨平台和国产化适配路线。后续迁移到 Linux、麒麟系统、国产 GPU 时，Vulkan 比 DirectX 更符合目标方向。

### 5.2 保留 RHI 抽象

虽然当前只实现 Vulkan，但仍保留 `IRhiRenderer`。原因是后续可能需要：

- NullRHI 自动化测试。
- Vulkan 后端替换或重构。
- 为其他平台或实验后端预留接口。

### 5.3 Window 抽象包住 GLFW

窗口层不让上层直接依赖 GLFW。原因是后续 Linux / 麒麟适配时，窗口、输入、Surface 创建可能需要调整，抽象层可以减少影响范围。

### 5.4 Scene 和 Renderer 分离

Scene 负责数据，Renderer 负责渲染。之前对象创建逻辑曾在 Renderer 里，现在已经逐步挪到 Scene / Asset 层。这样做是为了避免 VulkanRenderer 变成“既管数据又管渲染”的大类。

### 5.5 Scene/Game 使用 offscreen 渲染到 ImGui

这是实现 Unity 风格编辑器的必要基础。Scene View 和 Game View 都先渲染到 offscreen image，再通过 `ImGui::Image()` 显示在面板中。

### 5.6 EditorCamera 和 Game Camera 分离

Scene View 是编辑器相机，Game View 是场景中的 Main Camera。这样才能实现 Unity 一样的“编辑器视角”和“游戏运行视角”分离。

### 5.7 Transform 内部使用四元数

Inspector 和 JSON 继续使用欧拉角，方便用户理解和保存；内部使用四元数，减少 Rotate Gizmo 单轴拖动时其它轴异常变化、旋转过大等问题。

### 5.8 AssetHandle + runtime pointer 过渡方案

RenderObject 现在开始使用 AssetHandle 引用 MeshAsset / MaterialAsset，同时保留运行期 shared_ptr。这样可以逐步从“对象直接持有资源”过渡到“对象引用资源”，不需要一次性大重构。

## 6. 当前正在进行的任务

最近正在推进的是资源系统和渲染数据解耦：

- Material 数据已经接入 Vulkan shader。
- Directional Light 已接入基础 Lambert 光照。
- MeshAsset / MaterialAsset 已开始由 AssetManager 管理。
- RenderObject 已开始使用 AssetHandle 引用资源。
- 为后续 glTF / FBX 导入预留 UUID。

当前工作区有一个未提交修改：

- `src/VulkanBufferUtils.h`：仅文件末尾增加空行 / 换行，不是功能改动。

## 7. 尚未完成的功能

- glTF 导入。
- FBX 导入。
- TextureAsset。
- 真正的资源数据库。
- Asset 文件落盘。
- MaterialAsset 独立文件创建、保存、加载。
- Project 面板右键创建资源。
- Project 面板拖拽资源到 Inspector / Scene。
- Scene 文件通过 UUID 恢复 MeshAsset / MaterialAsset 引用。
- PBR 材质。
- 阴影。
- 多光源。
- Camera Preview。
- 多 Camera。
- Entity / Component 或 ECS 化。
- Prefab。
- 撤销 / 重做。
- 多选对象。
- Snap 吸附。
- 真正的对象轮廓描边。
- Play Mode。
- 脚本系统。
- Python 绑定。
- 自动化测试。
- CI。
- Linux / 麒麟系统编译验证。
- 国产 GPU 实机验证。

## 8. 已知问题、技术债和潜在风险

- `VulkanRenderer.cpp` 仍然偏大，后续应继续拆分 Scene pass、Grid pass、Material/Light uniform、ImGui texture 注册等逻辑。
- AssetManager 还是运行期雏形，没有完整磁盘资产数据库。
- RenderObject 中仍有过渡期数据，Material / MaterialRef 的边界后续需要继续收敛。
- Scene 保存 / 加载仍需要进一步改成基于 UUID 恢复资源引用。
- Project 面板目前仍偏目录浏览器，不是真正资源管理器。
- 选中高亮目前是基础效果，不是专业 outline pass。
- 地面网格使用几何线段实现，远处可能出现线条断续和 aliasing，专业方案应改为 shader grid。
- 当前没有单元测试和渲染回归测试。
- 还没有在 Linux / 麒麟 / 国产 GPU 上验证。
- 部分旧文档可能存在编码乱码，例如 `docs/architecture.md` 后续建议重写。
- 如果运行时 exe 未关闭，重新编译可能出现链接失败，需要先关闭 `NexusEditor.exe`。

## 9. 当前编译、运行和测试方法

推荐先关闭正在运行的编辑器：

```powershell
Get-Process NexusEditor -ErrorAction SilentlyContinue | Stop-Process -Force
```

命令行编译：

```bat
cmd /c "call ""D:\Program Files\Microsoft Visual Studio\2022\Community\Common7\Tools\VsDevCmd.bat"" -arch=x64 -host_arch=x64 && set VCPKG_ROOT= && set TEMP=C:\Temp && set TMP=C:\Temp && cd /d E:\Dev\NexusEngine && cmake --build --preset windows-debug"
```

运行：

```bat
E:\Dev\NexusEngine\build\Debug\NexusEditor.exe
```

快速启动稳定性验证：

```powershell
$existing = Get-Process NexusEditor -ErrorAction SilentlyContinue
if ($existing) { $existing | Stop-Process -Force }
$p = Start-Process -FilePath 'E:\Dev\NexusEngine\build\Debug\NexusEditor.exe' -WorkingDirectory 'E:\Dev\NexusEngine' -PassThru
Start-Sleep -Seconds 8
if (-not $p.HasExited) {
    Stop-Process -Id $p.Id -Force
    Write-Output 'NexusEditor launched successfully and stayed alive for 8 seconds.'
} else {
    Write-Output "NexusEditor exited early with code $($p.ExitCode)."
}
```

Visual Studio 使用方式：

- 用 Visual Studio 2022 打开 `E:\Dev\NexusEngine` 文件夹。
- 等待 CMake configure 完成。
- 选择 `windows-debug` 配置。
- 启动项选择 `NexusEditor.exe`。
- 如果启动项没有出现，先确认 CMake 生成是否成功。

Shader 编译：

- CMake 中已有 GLSL 到 SPIR-V 的编译流程。
- 修改 `shaders/mesh.vert` 或 `shaders/mesh.frag` 后，重新构建即可生成对应 SPIR-V。

## 10. 修改代码时必须遵守的约束

- 不要重写整个引擎架构。
- 保留当前模块边界：Window、RHI、Vulkan、Editor、Scene、Assets。
- 不要让窗口层直接依赖 VulkanRenderer。
- Scene 负责对象和数据，Renderer 只负责渲染 Scene。
- 新功能优先遵循现有命名和文件组织。
- 修改 Vulkan 同步、Swapchain、offscreen framebuffer 时必须非常谨慎。
- 销毁 Vulkan 资源前要确认 GPU 不再使用，必要时 `vkDeviceWaitIdle`。
- Vulkan handle 销毁后应置为 `VK_NULL_HANDLE`。
- 不要用 assert 简单处理可恢复的 Vulkan 返回值，例如 `VK_ERROR_OUT_OF_DATE_KHR`、`VK_SUBOPTIMAL_KHR`。
- 新增编辑器功能优先接入 EditorLayer / ImGuiLayer，不要塞进 VulkanRenderer。
- 新增 Scene 数据必须考虑保存 / 加载。
- 新增资源引用必须考虑 AssetHandle / UUID。
- Inspector 显示的旋转继续使用角度，内部旋转继续使用四元数。
- Scene View 相机移动只允许在按住右键时使用 WASD。
- W / E / R 保留给 Move / Rotate / Scale 工具切换。
- 地面网格只属于编辑器可视辅助，不进入 Scene 保存。

## 11. 建议新任务优先阅读的文件列表

建议按以下顺序阅读：

1. `docs/editor-progress.md`
2. `docs/architecture.md`
3. `CMakeLists.txt`
4. `src/main.cpp`
5. `src/VulkanApp.h`
6. `src/VulkanApp.cpp`
7. `src/platform/window/IWindow.h`
8. `src/platform/window/GlfwWindow.h`
9. `src/platform/window/GlfwWindow.cpp`
10. `src/rhi/RhiRenderer.h`
11. `src/rhi/vulkan/VulkanRhiRenderer.h`
12. `src/rhi/vulkan/VulkanRhiRenderer.cpp`
13. `src/VulkanRenderer.h`
14. `src/VulkanRenderer.cpp`
15. `src/scene/Scene.h`
16. `src/scene/Scene.cpp`
17. `src/scene/RenderObject.h`
18. `src/scene/Transform.h`
19. `src/assets/AssetManager.h`
20. `src/assets/AssetManager.cpp`
21. `src/editor/EditorLayer.h`
22. `src/editor/EditorLayer.cpp`
23. `src/editor/EditorCamera.h`
24. `src/editor/EditorCamera.cpp`
25. `src/editor/ImGuiLayer.h`
26. `src/editor/ImGuiLayer.cpp`
27. `shaders/mesh.vert`
28. `shaders/mesh.frag`

## 12. 下一步建议执行顺序

建议新任务按以下顺序推进：

1. 先确认当前仓库能编译、能启动、Scene / Game / Inspector / Hierarchy 正常。
2. 处理或提交当前未提交的 `src/VulkanBufferUtils.h` 换行改动。
3. 检查 `docs/architecture.md` 编码问题，必要时重写为 UTF-8 中文。
4. 完善 Scene 保存 / 加载，让 MeshRef / MaterialRef 通过 Asset UUID 恢复。
5. 让 MaterialAsset 支持独立文件落盘，例如 `assets/materials/*.nmat`。
6. 增强 Project 面板，支持右键创建 Material、刷新资源、显示资源类型。
7. 拆分 `VulkanRenderer.cpp`，降低渲染器复杂度。
8. 设计并实现统一模型导入链路：采用 Assimp 覆盖 FBX、OBJ、glTF 和 GLB，不接入 tinygltf；运行时只加载 Nexus 自有 Artifact。
9. 增加 TextureAsset 和基础纹理采样。
10. 开始 Linux / 麒麟构建预研，增加对应 CMake preset。

## 13. 当前未提交文件及其修改目的

当前 `git status --short` 显示：

```text
 M src/VulkanBufferUtils.h
```

当前差异内容：

```diff
-    VkImageAspectFlags aspect_flags);
\ No newline at end of file
+    VkImageAspectFlags aspect_flags);
+
```

判断：这是文件末尾换行修正，不是功能修改。可以选择提交，也可以和下一次代码整理一起提交。

最近提交：

```text
58fa3de (HEAD -> main, origin/main, origin/HEAD) 完善 Scene View 编辑器交互、接入基础材质和方向光、搭建 AssetManager 雏形
1b919ee Initial commit: NexusEngine foundation
```

当前本地 `main` 与远程 `origin/main` 指向同一提交，除 `src/VulkanBufferUtils.h` 的末尾换行外，没有其它未提交功能改动。

## 14. 已讨论但尚未写入代码的重要结论

- 3 到 5 个月目标仍然合理。当前进度快，是因为很多功能是“雏形接通”，不是生产级完成。
- 给老板汇报时应强调：当前是技术验证和编辑器雏形，不是完整引擎。
- 后续国产化重点不是只换系统，而是要验证：
  - CMake 跨平台构建。
  - Vulkan loader / driver。
  - GLFW 在麒麟系统上的窗口和输入。
  - 国产 GPU 的 Vulkan 支持情况。
  - Shader 编译和 SPIR-V 兼容性。
- 模型导入已确定统一采用 Assimp，FBX 为主要来源，同时兼容 OBJ、glTF 和 GLB；Assimp 仅用于编辑器/资源导入阶段。
- 资源系统必须先做 UUID / AssetHandle，再做模型导入，否则导入后资源引用会很快混乱。
- 编辑器体验应继续向 Unity 靠近，但底层架构不要盲目复制 Unity。当前阶段先保留简单 Scene 对象模型，后续再评估 ECS。
- 不建议继续把功能堆到 `VulkanRenderer.cpp`。它已经是当前最大的技术债之一。
- Scene View 的网格、View Gizmo、选中高亮都属于编辑器辅助显示，不应该保存到场景文件。

## 15. 当前交接结论

当前项目已经具备可演示的编辑器雏形：

- 可以打开编辑器。
- 可以看到 Scene / Game 双视图。
- 可以创建、选择、删除、复制对象。
- 可以编辑 Transform。
- 可以编辑基础材质颜色。
- 可以编辑方向光并影响画面。
- 可以保存 / 加载场景。
- AssetManager 雏形已经进入工程。

下一阶段最重要的不是继续堆 UI，而是把资源系统做实，并为模型导入建立稳定路径。建议新任务优先从 Asset UUID 保存 / 加载、MaterialAsset 文件化、Project 面板资源创建、glTF 导入方案开始。

# NexusEngine 架构说明

## 当前阶段

NexusEngine 当前是一个早期三维渲染内核雏形，还不是完整编辑器。现阶段目标是把窗口、RHI、Vulkan 后端、Scene、Mesh、Shader 等模块拆清楚，为后续编辑器、资源系统、模型导入、Linux / 麒麟适配打基础。

## 分层结构

```text
main.cpp
  |
VulkanApp
  |
Window Layer
  |
RHI Layer
  |
Vulkan Backend
  |
Scene / RenderObject / Transform
  |
Mesh / Shader / Camera
```

## 主要模块

### Application

`VulkanApp` 负责应用生命周期：

- 创建窗口
- 选择 RHI 后端
- 运行主循环
- 触发资源清理

### Window Layer

窗口系统目前抽象为：

- `IWindow`
- `GlfwWindow`

GLFW 被包在窗口层后面，避免上层代码直接依赖 GLFW。后续如果要适配 Linux / 麒麟、X11 / Wayland 或其他窗口实现，可以优先改这一层。

### RHI Layer

渲染后端目前抽象为：

- `IRhiRenderer`
- `VulkanRhiRenderer`
- `NullRhiRenderer`

`NullRhiRenderer` 用于无 Vulkan、无显卡、自动化测试或空渲染环境。这样即使没有真实图形后端，应用主循环也可以跑起来。

### Vulkan Backend

Vulkan 后端拆成几个职责明确的类：

- `VulkanContext`：负责 Instance、Surface、PhysicalDevice、LogicalDevice、Queue
- `VulkanSwapchain`：负责 Swapchain、ImageView、RenderPass、Depth 资源、Framebuffer
- `VulkanRenderer`：负责 Pipeline、Descriptor Set、Command Buffer、多帧同步、渲染 Scene
- `VulkanMesh`：负责 Vertex Buffer、Index Buffer、Mesh 绑定和绘制
- `VulkanBufferUtils`：负责通用 Vulkan Buffer 创建和内存类型查找

### Scene Layer

Scene 层目前包含：

- `Scene`
- `RenderObject`
- `Transform`

`Scene` 负责创建、持有和更新场景对象。`VulkanRenderer` 只负责渲染 `Scene`，不再负责定义对象列表。

### Shader 编译流程

Shader 由 CMake 调用 `glslangValidator` 编译：

```text
shaders/mesh.vert
shaders/mesh.frag
        |
glslangValidator
        |
SPIR-V
        |
Vulkan pipeline
```

### 每帧数据

当前每帧数据分为两类：

- Uniform Buffer：保存 Camera 的 `view` 和 `projection`
- Push Constant：保存每个对象独立的 `model` 矩阵

这样每个对象可以有自己的 Transform，同时现阶段不需要为每个对象单独创建 Uniform Buffer。

## 当前渲染流程

```text
VulkanApp::run
  |
VulkanRhiRenderer::draw_frame
  |
VulkanRenderer::draw_frame
  |
update camera uniform buffer
update Scene transforms
record command buffer
  |
bind pipeline
bind descriptor set
for each RenderObject:
  push model matrix
  bind mesh
  draw mesh
present swapchain image
```

## 当前能力

- Vulkan 初始化
- GLFW 窗口抽象
- RHI 抽象
- NullRHI 空渲染后端
- 窗口 resize 后重建 Swapchain
- Depth Buffer
- Camera View / Projection
- Transform Position / Rotation / Scale
- 基础 Mesh：Triangle、Quad、Cube
- 多对象渲染
- Cube 每个面独立颜色
- CMake 自动编译 Shader
- spdlog 日志系统

## 下一阶段架构目标

- 把 `Scene::create_default_scene` 里的测试对象创建逻辑继续拆到 SceneBuilder 或资源层
- 增加 Material 抽象
- 增加 Texture 加载
- 模型导入统一采用 Assimp，优先支持 FBX，同时兼容 OBJ、glTF 和 GLB；运行时只加载 Nexus 自有 Artifact，详见 `docs/model-import-architecture.md`
- 接入 ImGui，开始编辑器 UI 雏形
- 增加 Linux / 麒麟 CMake Preset 和平台诊断信息

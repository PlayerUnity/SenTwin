# Nexus Engine

Nexus Engine 是一套面向国产化环境和数字孪生应用的自研三维引擎。当前阶段的目标不是一次性构建完整商业引擎，而是持续完善一套结构清晰、可构建、可运行、方便扩展的最小引擎与编辑器框架。

主要技术栈包括 C++、CMake、Vulkan、GLFW、GLM、ImGui、Assimp、spdlog、nlohmann-json 和 vcpkg。当前主要开发与验证环境是 Windows + Visual Studio 2022；麒麟 Linux 和国产 GPU 属于目标平台，但尚未完成实机兼容验证。

## 当前阶段

项目已经具备：

- 独立 `NexusHub` 与 `NexusEditor`。
- Hub 本地项目创建、打开及本地多 Editor 版本管理 MVP。
- GameObject + Component 场景对象体系。
- Material、Model、Texture、Asset Registry 与 Artifact Registry 基础闭环。
- Assimp 统一模型导入和 Nexus 自有 Artifact 运行时加载。
- Chunk、LOD、Meshlet、Hi-Z、CPU/GPU Cache 与 Residency 技术实现。
- Inspector、Hierarchy、Scene Picking、Gizmo 和多 Scene 基础编辑流程。
- Undo/Redo 基础架构，以及 Transform、Name、Active 和 GameObject 创建的首批接入。

当前近期任务、优先级和明确不做的内容见 [当前路线图](docs/current-roadmap.md)。完整能力状态见 [编辑器进度与交接说明](docs/editor-progress.md)。

## 快速开始

### 环境要求

- Windows 10/11 x64
- Visual Studio 2022，包含“使用 C++ 的桌面开发”
- CMake
- Vulkan SDK 或可用的 Vulkan Runtime/驱动
- vcpkg，当前预设默认使用 `C:/vcpkg`

### 配置与构建

```powershell
Set-Location E:\Dev\NexusEngine
cmake --preset windows-debug
cmake --build --preset windows-debug --target NexusEditor NexusHub
```

运行测试：

```powershell
ctest --test-dir build -C Debug --output-on-failure
```

更完整的 Debug、Release、Visual Studio 启动、`--project` 和打包说明见 [开发、构建与发布指南](docs/development-guide.md)。

## 文档入口

建议新开发者或新智能体按以下顺序阅读：

1. [当前路线图](docs/current-roadmap.md)：当前里程碑、下一步和禁止越界事项。
2. [编辑器进度与交接说明](docs/editor-progress.md)：已实现、部分实现、规划能力和优先源码。
3. [总体架构](docs/architecture.md)：模块职责和依赖方向。
4. [开发、构建与发布指南](docs/development-guide.md)：构建、运行、测试和打包。
5. [运行路径兼容边界](docs/runtime-path-compatibility.md)：Editor、用户数据和项目目录隔离。
6. [统一模型导入方案](docs/model-import-architecture.md)：Assimp、CPU Asset 和 Artifact 边界。
7. [Artifact 格式](docs/artifact-format.md) 与 [Model Container Artifact](docs/model-container-artifact.md)。
8. [Mesh 优化与 Chunk 架构](docs/mesh-chunk-architecture.md)。
9. [Material 资源格式](docs/material-format.md)。

## 核心架构约束

- Application 层不能直接依赖 GLFW 具体实现。
- Assimp 只用于资源导入阶段；运行时只读取 Nexus Artifact。
- CPU Asset 不得依赖 Vulkan 类型，Vulkan API 只在渲染线程使用。
- 新 Scene 功能必须使用 GameObject + Component，不恢复旧 RenderObject 体系。
- Scene 和资源引用使用稳定 GameObjectId、UUID 或 AssetHandle，不保存裸指针。
- 项目数据必须通过 `ProjectContext` 定位；编辑器资源必须通过 `EditorRuntimeContext` 定位。
- Hub、Editor Installation、Editor User Data 和不同 User Project 必须相互隔离。
- 纹理、可见性和模型绘制逻辑分别进入 `VulkanTextureSystem`、`VulkanVisibilitySystem` 和 `VulkanModelDrawPass`，不得继续堆入 `VulkanRenderer.cpp`。
- Meshlet、Hi-Z 或 Indirect Draw 数据异常时必须回退普通 Indexed Draw，不能让模型消失。
- 修改代码后必须完成与风险相匹配的构建和测试验证。

## 仓库目录

```text
assets/editor/  Editor 与 Hub 使用的字体、图标等内置资源
cmake/          CMake 模块、Manifest 与发布验证脚本
docs/           架构、进度、格式与开发说明
packaging/      Windows 发布说明
shaders/        Vulkan Shader 源码
src/            Engine、Editor、Hub 与 Vulkan 实现
Templates/      项目模板
tests/          自动化测试
```

`build/`、`Library/`、`Logs/`、`Temp/`、`_CPack_Packages/` 和发布 ZIP 都是生成内容，不属于源码。


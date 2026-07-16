# NexusEngine 编辑器阶段进度说明

更新时间：2026-07-15

## 当前目标

当前目标是做出一个类似 Unity / 熔炉路线的三维引擎编辑器雏形。

短期目标不是完整商业引擎，而是先完成这些核心闭环：

- 能创建场景对象
- 能在 Hierarchy 中管理对象
- 能在 Inspector 中编辑对象属性
- 能在 Scene 视口中看到对象
- 能通过 Gizmo 操作对象
- 能保存 / 加载场景
- 能区分编辑器相机和游戏相机
- 为后续材质、光照、资源系统、模型导入预留架构

## 当前已经完成的内容

### 1. 基础窗口与 Vulkan 渲染

已完成：

- GLFW 窗口创建
- Vulkan Instance / Device / Swapchain
- Vulkan Validation Layer
- Swapchain resize 重建
- 多帧同步
- per swapchain image semaphore 修复
- Depth Buffer
- Offscreen Render Target
- Scene View 渲染到 ImGui 面板
- Game View 渲染到 ImGui 面板

当前状态：

- 程序可以正常启动
- Scene 面板显示编辑器视角
- Game 面板显示游戏相机视角
- 窗口缩放和视口缩放已有基础处理

### 2. 编辑器 UI 框架

已完成：

- Dear ImGui 接入
- ImGui Vulkan Backend 接入
- Docking 布局
- Unity 风格基础布局
  - Scene
  - Game
  - Hierarchy
  - Inspector
  - Project
  - Console
- Toolbar
- Console 面板显示真实日志
- Project 面板读取真实 `assets/` 目录

当前状态：

- 已经具备基础编辑器外观
- 不再是单纯渲染窗口
- 有基本 Unity 风格工作区

### 3. Scene 数据结构

已完成：

- `Scene`
- `RenderObject`
- `Transform`
- `CameraObject`
- `LightObject`
- `Material`
- `MeshAsset`
- `MeshRef`

当前对象结构已经从早期的：

```text
RenderObject
  └─ VulkanMesh
```

演进为：

```text
RenderObject
  ├─ Transform
  ├─ MeshRef
  └─ Material
```

当前状态：

- RenderObject 不再直接语义上持有 VulkanMesh
- Mesh 通过 MeshAsset 管理
- Material 已经独立成数据结构
- Camera / Light 已经进入 Scene 数据

### 4. Hierarchy 场景管理

已完成：

- Hierarchy 从 Scene 读取对象列表
- 显示 `Main Camera`
- 显示 `Directional Light`
- 显示普通 RenderObject
- 选中对象
- 右键创建对象
  - Cube
  - Quad
- 删除对象
- 复制对象

当前状态：

- 已经具备基础场景对象管理能力
- 可以在编辑器里创建和组织简单场景

### 5. Inspector 属性编辑

已完成：

- 编辑 RenderObject 名称
- 编辑 Transform
  - Position
  - Rotation
  - Scale
- 编辑 Main Camera
  - Name
  - Position
  - Rotation
  - FOV
  - Near
  - Far
- 编辑 Directional Light
  - Name
  - Rotation
  - Color
  - Intensity
- 编辑 Material
  - Base Color
  - Roughness
  - Metallic
  - Texture Slot 预留

当前状态：

- Inspector 已经不只是显示数据
- 修改会写回 Scene 数据
- Transform 修改会实时影响 Scene / Game 视图

### 6. Scene View / Game View

已完成：

- Editor Camera 独立
- Game Camera 独立
- Scene View 使用 EditorCamera
- Game View 使用 Scene 中的 Main Camera
- 鼠标悬停 Scene 视口时可控制 EditorCamera
- Scene 视口尺寸变化时重建 offscreen framebuffer
- Game 视口尺寸变化时重建 offscreen framebuffer

当前状态：

- 已经完成 Unity 风格的相机分离：

```text
Scene View -> EditorCamera
Game View  -> Main Camera
```

### 7. Transform Gizmo

已完成：

- 接入 ImGuizmo
- 支持 Move
- 支持 Rotate
- 支持 Scale
- 支持 Local / World 模式
- Gizmo 修改会写回 Transform
- Inspector 数值同步变化

当前状态：

- 已经具备基础 Unity 风格对象操作体验

### 8. 场景保存 / 加载

已完成：

- 使用 `nlohmann-json`
- 默认保存路径：

```text
assets/scenes/default.nscene
```

- 保存内容包括：
  - Game Camera
  - Directional Light
  - RenderObject 列表
  - Transform
  - Mesh 类型
  - MeshAsset 名称
  - Material

当前状态：

- 可以保存当前编辑器场景
- 可以重新加载场景
- 已经具备基础场景持久化能力

## 当前完成度判断

如果目标是“3 到 5 个月做出编辑器雏形”，当前已经完成的是：

```text
基础编辑器雏形：约 75% - 80%
```

其中：

- 编辑器 UI 框架：约 80%
- 场景对象编辑：约 80%
- Scene / Game 视图：约 75%
- Transform 操作：约 70%
- 保存 / 加载：约 60%
- 资源系统：约 25%
- 材质光照：约 20%
- 模型导入：0%
- 国产化 Linux 适配：架构预留中，尚未实测

## 还没有完成的内容

### 1. Material 尚未进入 shader

当前 Material 只是数据和 Inspector UI。

还未完成：

- baseColor 影响渲染颜色
- roughness 影响光照
- metallic 影响光照
- texture slot 绑定真实纹理
- 材质 UBO / SSBO / push constant 设计

建议下一步：

- 先让 baseColor 进入 fragment shader
- 再接 Directional Light
- 最后再考虑 roughness / metallic

### 2. Directional Light 尚未参与渲染

当前 Light 是 Scene 数据。

还未完成：

- Light UBO
- shader 中计算 Lambert 光照
- 法线数据
- Mesh 顶点增加 normal
- 光照方向从 Light transform 计算

建议下一步：

- 给 Vertex 增加 normal
- shader 先做最简单的 directional diffuse

### 3. MeshAsset 还不是完整资源系统

当前 MeshAsset 是第一版抽象。

还未完成：

- 全局 AssetManager
- MeshAsset 复用
- MeshAsset UUID / handle
- 多个对象共享同一个 MeshAsset
- asset 文件落盘
- asset import pipeline

建议下一步：

```text
AssetManager
  ├─ MeshAsset
  ├─ MaterialAsset
  ├─ TextureAsset
  └─ SceneAsset
```

### 4. Project 面板仍然只是目录浏览

当前 Project 面板可以读取真实目录。

还未完成：

- 双击打开资源
- 右键创建资源
- 删除资源
- 重命名资源
- 拖拽资源到 Scene / Inspector
- 文件类型图标
- 资源导入状态

### 5. Transform Gizmo 还不完整

当前 Gizmo 可用，但还不是成熟体验。

还未完成：

- 快捷键 W / E / R
- F 聚焦选中对象
- Snap 吸附
- 选中物体轮廓
- 轴向锁定显示优化
- 多选对象操作

### 6. Game Camera 还不是完整游戏对象

当前 CameraObject 已经存在。

还未完成：

- Camera 作为普通 Entity / Component
- 多 Camera 支持
- Camera Preview
- Main Camera 标记
- Game View 分辨率设置

### 7. Scene 架构还不是 ECS

当前 Scene 是直接持有对象列表。

还未完成：

- Entity
- Component
- TransformComponent
- MeshRendererComponent
- CameraComponent
- LightComponent

当前结构适合原型阶段，但后续如果要做复杂编辑器，需要逐步演进成 ECS 或类似组件系统。

### 8. 模型导入尚未开始

还未完成：

- glTF 导入
- FBX 导入
- Assimp / tinygltf 选型
- Mesh 数据转换
- Material 数据转换
- Texture 导入
- 资源缓存

建议优先 glTF，再考虑 FBX。

### 9. 国产化 Linux / 麒麟适配尚未实测

当前技术路线是 Vulkan + C++ + CMake，方向上适合国产化。

但还未完成：

- 麒麟系统编译测试
- Linux GLFW 测试
- 国产 GPU Vulkan 驱动测试
- 文件路径大小写检查
- Windows 专有代码清理
- CI 跨平台构建

## 下一阶段建议优先级

### 优先级 1：让材质和灯光真正影响画面

目标：

- Material baseColor 进入 shader
- Directional Light 进入 shader
- Mesh 顶点增加 normal

完成后，当前 Material / Light 不再只是数据，而是真正影响渲染。

### 优先级 2：AssetManager

目标：

- MeshAsset / MaterialAsset 由 AssetManager 管理
- RenderObject 只保存引用
- 多对象可共享同一资产

这是后续模型导入的前置条件。

### 优先级 3：资源导入

目标：

- 先接 glTF
- 导入 Mesh
- 导入 Material
- 导入 Texture 路径

### 优先级 4：Scene 架构升级

目标：

- 从 RenderObject 过渡到 Entity + Component
- 让 Camera / Light / MeshRenderer 都成为组件

### 优先级 5：国产化验证

目标：

- 在 Linux 环境编译
- 在麒麟系统验证
- 在国产 GPU / Vulkan 驱动上验证

## 当前结论

当前编辑器已经完成了“第一阶段”和“第二阶段的大部分基础能力”。

它已经具备：

- Unity 风格基础布局
- Scene / Game 双视图
- Hierarchy
- Inspector
- Project
- Console
- Transform Gizmo
- 场景对象创建 / 删除 / 复制
- Camera / Light / Material / MeshAsset 雏形
- Scene 保存 / 加载

距离真正可用的三维引擎编辑器雏形，还差的核心是：

```text
材质光照真正进入渲染
AssetManager
模型导入
资源拖拽和资源绑定
Linux / 国产化验证
```

如果继续保持当前推进速度，做出一个可以演示的编辑器雏形是可行的。

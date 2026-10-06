# Runtime UI MVP：第一阶段边界与数据流

本阶段（2026-10-04）只建立纯 C++ 类型、接口和 Play/Project 生命周期身份，
**没有** Canvas/Rect/Image/Text/Button Scene Component、Inspector、序列化器、
实际布局、绘制、事件命中或 C# API；打开编辑器还看不到 Runtime UI。

## 当前实现映射与参考边界

| 职责 | Nexus 当前入口 | Infernux 参考点 | 本阶段选择 |
| --- | --- | --- | --- |
| 对象和层级 | `Scene` / `GameObject` / 稳定 `GameObjectId` | `UICanvas` 依附普通 GameObject、元素为其后代 | 不创建平行 UI 树；记录只引用对象 ID |
| 持久组件 | `ComponentType`、`ComponentSnapshot`、Scene/Prefab Serializer、`ComponentDescriptorRegistry` | Canvas/UI 元素分层与序列化字段 | 先定义纯值；下一阶段再登记真实组件和格式版本 |
| Play 隔离 | `PlayIdentityModel`、`EditorPlayModeController`、Authoring Snapshot/Restore | Runtime UI 状态不回写编辑态 | `RuntimeUiSession` 保留 Authoring Scope，Play/Stop 只替换运行时身份并失效派生缓存 |
| 输入 | `InputRouter` 的 Game View 焦点和不可变输入帧 | 独立 UI Event System、Selectable 状态 | `IRuntimeUiEventSystem` 以后消费已路由的值输入，不直接调用 GLFW/ImGui |
| 绘制 | `SceneRenderData` → Vulkan Scene/Game Render Target，Game View 用 ImGui 展示纹理 | 编辑器与运行时绘制后端分开、绘制列表按 Generation 缓存 | 预留 `IRuntimeUiDrawBuilder` / `IRuntimeUiRenderBackend`；以后在 Game Render Target 的独立 2D Pass 叠加，不能仅用 ImGui |
| C# | `NativeManagedBridge` 的 Play Session/Generation 校验 | UI 点击事件交给脚本 | 本阶段不改 ABI，后续传稳定 GameObjectId 与值事件 |

Infernux 的设计分离了 Canvas 缩放、Rect 收集、UI 事件状态机与绘制分发；Nexus
只借鉴这些职责，不复制 Python 对象生命周期、pybind 或源码。第一版仅规划
Screen Space Overlay；Camera/World Space、遮罩、复杂文本排版和导航系统延后。

## 数据与执行路径

```text
Scene 的 GameObject 层级 + UI Components（下一阶段）
  → IRuntimeUiSceneReader：按稳定 GameObjectId 提取平面纯值记录
  → IRuntimeUiLayout：Canvas 缩放、父 Rect、Anchor/Pivot → ResolvedRect
  → IRuntimeUiDrawBuilder：Image/Text/Button 视觉状态 → DrawCommand 列表
  → 独立 Runtime UI Render Backend：Game Target 上的 2D 叠加

InputRouter 的 Game View 输入 → IRuntimeUiEventSystem：最上层命中、
hover/press/release、键盘 Submit → 按 ID 派发到 Runtime/C#
```

Canvas 数据只负责参考分辨率、缩放与排序；Rect 只负责布局；Image 只保存
纹理 UUID、颜色与命中设置；Text 保存 UTF-8 文本、字体 UUID 和样式；Button
保存可交互配置与稳定目标 Graphic ID。Button 当前视觉状态属于运行时状态，
不能写回持久组件。缺失 Image/Font Asset 时保留 UUID，由将来的解析器显示
占位；移动、改名按 UUID 恢复。一个节点仍以原有 GameObjectId/Parent/Children
为身份和层级来源，`UiAuthoringRecord` 不是独立对象容器。

Runtime UI 不进入模型 `SceneRenderData`、模型 Picking、Chunk Demand、LOD、
Meshlet、Hi-Z、RenderProxy 模型 DrawCall 统计。Game View 当前由 ImGui 显示
渲染纹理；未来 UI Pass 必须产出同一目标里的像素，也能由 NexusPlayer 调用。

## 身份、生命周期与持久化规则

- Edit：UI 属性更改必须通过现有 Scene API/CommandStack，推进 Authoring
  Revision；Preview 不推进。真实组件登记前不开放编辑入口。
- Enter Play：保留 SceneIdentity 和 AuthoringScopeGeneration，创建新的
  PlaySessionGeneration/RuntimeEpoch；运行时布局、Hover、Pressed、Focus 和
  资源请求拥有独立 Generation。Pause 不处理新的 UI 交互，仍允许资源/GPU 收尾。
- Stop：同帧拒绝旧运行时 UI 输入和异步结果；Authoring Snapshot 恢复后清理
  运行时状态，保留原 Scene Command Scope、Revision 和 Undo/Redo。
- Scene/Project 切换或 Shutdown：先失效 Session，丢弃旧请求结果，随后才能
  释放 Scene/Project。异步提交需重验 ProjectUuid、SceneIdentity、Authoring
  Generation、Play Session、RuntimeEpoch、GameObjectId、Asset UUID、Artifact/
  Request/UI Generation；当前纯类型以 Asset Generation 表示外部版本。
- Scene 保存/加载、Prefab、复制和 Undo/Redo：后续真实 ComponentSnapshot
  只保存上述纯值、UUID、GameObjectId 引用和明确格式版本；复制子树时必须重映射
  Button 的内部目标对象 ID。缺失资源不抹除 UUID，损坏数据必须拒绝或按版本规则
  降级；不得保存 Vulkan/Asset/Scene/Component 裸指针或运行时交互状态。
- 渲染/布局缓存将按 Scene 结构、UI 值、Viewport、Asset Generation 失效，
  但本阶段只提供 Session 派生 Generation，不创建缓存或 GPU 资源。

## 当前 Canvas 数据阶段

`UICanvasComponent` 已作为现有 GameObject 的可序列化组件接入 Scene、
ComponentSnapshot、子树复制/删除快照、Prefab 与 Play Authoring Snapshot。
首版隐含 Screen Space Overlay，保存启用状态、参考分辨率、Constant Pixel Size/
Scale With Screen Size 模式、宽高匹配系数、排序值和数据版本；旧 Scene 无此组件时
保持原样。`collect_active_canvases()` 过滤父级失活及组件禁用，按 Sort Order、
GameObjectId 稳定排序，只返回值副本，不进入模型绘制列表。

Canvas 数据阶段未实现 Canvas Inspector 属性编辑、布局、UI 渲染、事件或 Game View 可见
输出。后续依次接入 Image/Text/Button、独立绘制和输入；每个可见
闭环之后暂停手动验证。

## Rect 数据与布局阶段

`UIRectComponent` 持久保存 Enabled、Anchor Min/Max、Pivot、Anchored Position、
Size Delta、Minimum Size 和数据版本；布局 Dirty/Generation 是运行时派生状态，
不写入 `.nscene`/`.nprefab`。属性编辑经过 ComponentPropertyRegistry 与现有
ComponentPropertyCommand；Play 内的改动只存在于运行态，Stop 恢复 Authoring Snapshot。

布局计算以当前 GameObject 父链上最近的有效 Canvas 为根。无父 Rect 时使用
Canvas 逻辑区域，有父 Rect 时逐级从父区域解析锚点；`Size = Anchor Span +
Size Delta`，再钳制到 Minimum Size；Pivot 决定最终左下角。Canvas 的
Constant Pixel Size 使用 1:1，Scale With Screen Size 由参考分辨率与 Game View
尺寸计算统一缩放。父 Rect、Canvas 或 Viewport 变化时重新计算，不缓存旧布局；
布局结果携带依赖指纹，父 Rect、Canvas 设置或 Viewport 变化都会使其变化；
本阶段尚未建立 UI 绘制缓存。无 Canvas、零/非法 Viewport、失活对象及非法数值
返回明确状态，不生成可绘制 Rect。负 Size Delta 合法，但最终尺寸不为负。

## 纯色矩形叠加绘制阶段

`UIDrawCommand` 从布局结果和显式提交的纯色视觉数据生成绘制命令：Canvas
排序、GameObject 层级遍历顺序、同一对象的控件顺序共同决定覆盖顺序。
`RuntimeUIRenderPass` 在 Game View 的场景 Render Pass 结束后，使用同一离屏
Color Target 的 Load Pass 进行 Alpha 混合；不写深度、不进入模型 DrawList、
SceneRenderData、Chunk/LOD/Meshlet/Hi-Z 或模型 Picking。Scene View 在此 MVP
阶段明确不显示 Runtime UI。隐藏或零尺寸 Game View 不提交 UI；Resize 和
Swapchain 重建后让布局失效，管线只在 Render Pass 兼容性变化时重建。
管线在现有 GPU idle/fence 安全点释放，当前纯色矩形仅使用 Push Constants，
没有额外的 UI GPU Buffer、Descriptor 或持久图片句柄。

`UIRectComponent` 仍是纯布局组件；没有显式视觉生产者时不会自动绘制矩形。
可选的 `NEXUS_VALIDATE_UI_OVERLAY` 仅用于一次真实 GPU 路径诊断，不是 Scene
内容。纹理、Text、Button 的视觉生产与交互仍属于后续阶段。

## 纯色 UIImage 阶段

`UIImageComponent` 是挂在现有 GameObject 上的纯色视觉组件，持久保存
Enabled、Color RGBA、Opacity 和 Raycast Target。Image 必须同时拥有
`UIRectComponent`，从布局结果获得屏幕位置和裁剪范围；最终 Alpha 为
Color Alpha × Opacity。Canvas、Rect、Image 或任一父对象失活均不产生绘制命令。
Scene/Prefab/子树快照只存持久数值，Play 修改由原有 Authoring Snapshot 在 Stop
时恢复。Hierarchy 的 UI/Image 创建和 Inspector 修改使用现有命令路径。
Raycast Target 本阶段仅保存，不代表 UI 事件系统已接通；Texture、Text、Button
仍未实现。

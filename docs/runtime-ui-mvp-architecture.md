# Runtime UI MVP：第一阶段边界与数据流

## 2026-10-09 UI Editor 多 Canvas 工作区

编辑器工作区可以同时预览多个有效 Canvas，使用既有 UIRuntimeLayoutSystem 和
Image/Text/Button 绘制数据。Canvas 标题显示名称与参考尺寸；下拉选择、标题点击
和 Hierarchy 选择可以确定当前 Canvas，Fit 当前/全部只改变观察相机。
标题拖动的位置是项目 Editor Session 中的纯值，不进入 Scene/Prefab 或 Runtime。
工作区位置不参与 Anchor/Pivot 计算，Game View/Player 中的位置与排序保持原规则。
离屏区域裁剪，静止场景复用内容和字体 Generation 缓存；发生内容变化时仍需重新
提取 Scene UI 快照，尚未实现节点级编辑器快照更新。Session 只恢复最后保存的
当前 Scene 工作区，不是全项目每个 Scene 的持久工作区库。真实 UI 操作需手动验收。

本阶段（2026-10-04）只建立纯 C++ 类型、接口和 Play/Project 生命周期身份，
**没有** Canvas/Rect/Image/Text/Button Scene Component、Inspector、序列化器、
实际布局、绘制、事件命中或 C# API；打开编辑器还看不到 Runtime UI。

## 当前实现映射与参考边界

| 职责 | SenTwin 当前入口 | Infernux 参考点 | 本阶段选择 |
| --- | --- | --- | --- |
| 对象和层级 | `Scene` / `GameObject` / 稳定 `GameObjectId` | `UICanvas` 依附普通 GameObject、元素为其后代 | 不创建平行 UI 树；记录只引用对象 ID |
| 持久组件 | `ComponentType`、`ComponentSnapshot`、Scene/Prefab Serializer、`ComponentDescriptorRegistry` | Canvas/UI 元素分层与序列化字段 | 先定义纯值；下一阶段再登记真实组件和格式版本 |
| Play 隔离 | `PlayIdentityModel`、`EditorPlayModeController`、Authoring Snapshot/Restore | Runtime UI 状态不回写编辑态 | `RuntimeUiSession` 保留 Authoring Scope，Play/Stop 只替换运行时身份并失效派生缓存 |
| 输入 | `InputRouter` 的 Game View 焦点和不可变输入帧 | 独立 UI Event System、Selectable 状态 | `IRuntimeUiEventSystem` 以后消费已路由的值输入，不直接调用 GLFW/ImGui |
| 绘制 | `SceneRenderData` → Vulkan Scene/Game Render Target，Game View 用 ImGui 展示纹理 | 编辑器与运行时绘制后端分开、绘制列表按 Generation 缓存 | 预留 `IRuntimeUiDrawBuilder` / `IRuntimeUiRenderBackend`；以后在 Game Render Target 的独立 2D Pass 叠加，不能仅用 ImGui |
| C# | `NativeManagedBridge` 的 Play Session/Generation 校验 | UI 点击事件交给脚本 | 本阶段不改 ABI，后续传稳定 GameObjectId 与值事件 |

Infernux 的设计分离了 Canvas 缩放、Rect 收集、UI 事件状态机与绘制分发；SenTwin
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
渲染纹理；未来 UI Pass 必须产出同一目标里的像素，也能由 SenTwinPlayer 调用。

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
不写入 `.scene`/`.prefab`。属性编辑经过 ComponentPropertyRegistry 与现有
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
可选的 `SENTWIN_VALIDATE_UI_OVERLAY` 仅用于一次真实 GPU 路径诊断，不是 Scene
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

## 当前 UI 可见性诊断（2026-10-08）

以上分阶段说明保留历史边界；当前代码已接通 Image、Text、Button 和纹理路径。
Canvas/Rect 本身仍不产生像素。Image/Text 需要有效 Rect 和启用的 Canvas 父链，
Overlay 仅显示于 Game View，Scene View 不显示；Edit 状态也可预览，不要求 Play
或存在 Camera（无 Camera 时先清背景，再绘制 UI）。

Game View 顶部 `UI Diagnostics` 默认关闭。开启后最多每秒采样一次 Canvas、有效
Rect、视觉命令、字形及实际记录的 Image/Text Draw 数，列出禁用、无 Canvas、
透明、裁剪、空文本和字体不可用等拒绝原因；详细数据只写 `UI.Visibility` Trace，
不刷用户 Console。不保存跨帧组件指针，不修改 Scene 或 Undo。
记录 VkCmdDraw 不代表已验证最终屏幕像素；真实显示仍需编辑器手动检查。

本次真实编辑器最小场景验证：无 Camera、Edit 状态，Canvas → 红色 Image →
中文 Text 在 Game View 可见，Scene View 不显示。诊断记录 Canvas=1、Rect=2/2、
Image Draw=1、Text Draw=6；Game Render Target 为 516×298（诊断栏展开后）。
启动日志确认启用 `VK_LAYER_KHRONOS_validation`，此场景绘制期间未发现 VUID。
这不代表已复现用户原场景的不可见问题，也不替代其他资源/Shutdown 场景验证。

## UI Editor 面板基础阶段

编辑器新增 `Window → UI Editor`（中文“窗口 → UI 编辑器”），默认关闭；首次打开
停靠到 Scene/Game 所在区域，已保存的位置优先。无 Canvas 时提供明确空状态和
“创建 Canvas”，通过现有 CreateGameObjectCommand 在 Scene Root 创建，可 Undo/Redo。
面板从当前 Scene 读取 Canvas，以 GameObjectId 定位，显示名称、参考分辨率和按比例
适配的空画布。多个 Canvas 可切换；禁用 Canvas 仍可查看数据，明确显示非激活提示。

UIEditorPanelState 仅保存打开状态、作用域和当前 Canvas ID；不持有组件指针或独立
UI 对象树。Scene/Project 切换清理临时身份，Canvas 删除后安全回到其余 Canvas 或
空状态。Editor Session schema 2 增加可选 `ui_editor_open`，旧 Session 默认关闭；
Dock 布局继续使用现有 ImGui ini 字符串保存，名称翻译不改变稳定 Dock 身份。

该基础阶段不绘制实际 Image/Text/Button，不支持拖动、缩放、选择或属性操纵；不改变
Game View 的 Runtime UI 渲染路径，也不创建新的 Runtime UI 系统或程序。

## UI Editor 只读设计画布（2026-10-08）

当前 UI Editor 按所选 Canvas 的 Reference Resolution 调用原有
UIRuntimeLayoutSystem，再统一缩放到面板工作区。没有编辑器专用 Anchor/Pivot
公式：屏幕 Rect、父链裁剪和层级顺序来自同一 Runtime 布局。只显示该 Canvas
的布局条目，嵌套的独立 Canvas 不混入。工作区为中性主题背景，设计画布有边界。

Image 与 Button 共用 SceneUIImageVisuals，包含 Enabled/Active/Opacity 与现有
Button 状态颜色；纹理 UUID 通过 AssetRegistry 和 AssetPreviewService 查询已完成
的安全 Handle，不在 UI 中读取纹理、上传或创建 GPU 资源。等待时灰色、Missing/
Failed 时品红，与 Runtime 的安全占位一致。纹理预览使用现有 512 档缓存，可能
比正式纹理分辨率低；HDR/数据纹理外观遵循现有预览 Provider，而非像素级 Shader 等价。

Text 共用 RuntimeFontFace、容量受限的 RuntimeGlyphAtlas 与 UITextDrawCache，
使用实际 Runtime 字形位置、行距、对齐、换行和裁剪。默认字体来自
EditorRuntimeContext；项目字体只通过 UUID 解析。字体文件在后台加载，结果按
Project/Scene/Generation 与 Registry 内容戳校验；缺失项目字体回退默认字体，
缺少全部字体时明确提示。编辑器将缓存的 R8 字形覆盖率绘制成水平像素段，不使用
ImGui 字体度量另行排版，也没有第二套 GPU Font Atlas。缩小显示时抗锯齿可能与
Game View 的 GPU 双线性采样不同，不能声称像素一致。

此阶段不支持控件点击、拖动、缩放或属性操纵；面板关闭/隐藏不继续请求，
Scene/Project 切换清理预览缓存和字体作用域。Game View 与 Player 仍使用原有
RuntimeUIRenderPass，预览不修改 Scene、Undo/Redo 或模型绘制路径。

手动对照：创建 Canvas → Image → 中文 Text，以及带 Text 子对象的 Button；
Window → UI Editor 打开后选择 Canvas，调整其 Reference Resolution、Anchor/
Pivot 与父 Rect。将 Game View 设成相同分辨率，或在 ScaleWithScreenSize 下使用
相同比例，核对位置、裁剪、顺序、纹理比例和禁用 Button 颜色。ConstantPixelSize
在不同 Game View 尺寸下不会整体缩放，不能直接以面板中的缩小图推断像素尺寸。
真实 UI 外观对照由用户手动验收，不以自动测试替代。

## UI Editor Resize Handles（2026-10-09）

参考 Infernux 的四角优先/边缘命中、固定对角/对边交互，SenTwin 显示四角和
四边中点共八个手柄，边框也可命中。手柄大小归 EditorTheme 并随 DPI 缩放，
不随 Canvas Zoom 改变。只给当前主选中的有效 UIRect 显示，父裁剪外不可见。
整个手势继续使用上一阶段共享 EditSession 的失焦/隐藏/删除/作用域取消规则；
切换 Canvas、Resize 或观察变换改变也取消，不产生半次历史。

UIEditorRectResize 使用 shared calculate_rect_layout 得到实际逻辑尺寸和父 Rect。
鼠标位移除以 Zoom × Canvas Scale；移动边决定新尺寸并限制 Minimum Size/
0.001 安全下限。SizeDelta = 新尺寸 − AnchorSpan，Position 的变化为
移动起点变化 + Pivot × 尺寸变化，因此固定对边不动，拉伸 Anchor 不改变。
无移动保持原值，不在按下时规范化尺寸；异常结果回退 Before。

UIRectResizeCommand 包含已有 SizeDelta/AnchoredPosition 属性命令，失败回滚，
一条 Undo/Redo 恢复两个属性，不保存 Scene 或 Component 指针。预览走现有
Scene 通知，Text 只更新原有区域、自动换行与裁剪，不新增 TextResizeMode。
不实现旋转手柄、比例锁定或对齐吸附；手柄不进入 Runtime/Game/Player 绘制。
真实鼠标验收待用户执行。

## UI Editor UIRect 拖动（2026-10-09）

左键按下有效视觉对象时选中它，使用 ComponentPropertyCommand 的
UIRectAnchoredPosition 开始现有共享 EditorEditSession。Before 为按下值；
候选值为 Before + 屏幕累计鼠标位移 / (观察 Zoom × 共享 Canvas Layout Scale)。
Pan 不进入差值；设计画布使用 Reference Resolution，因此正常 Canvas Scale
为 1。父 Rect、Anchor、Pivot 保持不变时共享布局公式对 Anchored Position
的导数为 1，不重复计算另一套坐标公式。

每帧 PreviewUpdate 走现有 Scene 属性通知，释放提交一条历史与 Revision。
无移动或回到原值不提交有效历史。Escape、窗口/面板失焦、隐藏、零尺寸、
对象/Rect 删除或禁用、Scene/Project 切换取消；拖动中 Resize、Fit/100%、
观察变换变化也取消，避免跳变。新编辑入口或 Play 开始前取消未释放的拖动。
拖动期间不进行滚轮观察导航；Space+左键、中键继续作为独立观察手势。
仅 Edit authoring 允许拖动，不改 Runtime Pointer/Button 行为，不支持控件缩放。
实际鼠标和 UI Editor/Game/Inspector 同步仍需用户手动验收。

## UI Editor 编辑态选择（2026-10-09）

UIEditorPreview 根据共享布局和视觉顺序建立只含稳定 ID/Rect/裁剪的命中记录。
点击当前 Canvas 的最上层有效 Image/Text/Button 视觉对象后调用现有
select_game_object，Hierarchy/Inspector 共用 EditorSelection；文字子对象选中
Text 自身，不冒泡为运行时 Button 点击。文本采用完整布局 Rect，字体准备中仍可
选中；透明、禁用视觉、失活、编辑器隐藏节点及其子树、删除对象不可命中。
Project/Scene/Generation 必须匹配，切换或清理后旧命中无效。

Hierarchy 新选择切换所属 Canvas（并按已有规则 Fit），同一选择不会每帧覆盖
用户手动选 Canvas。选框遵守父 Rect 裁剪。空白清除 GameObject 选择但保留
Project 资产选择；Space+左键/中键平移不选择。没有新增 Button 回调、Runtime
Pointer 状态、Scene Dirty 或 Undo 操作。本阶段不支持拖动/缩放控件。
真实画布、Hierarchy、Inspector 三方同步仍需用户手动验收。

## UI Editor 工作区导航（2026-10-09）

参考本地 Infernux UI Editor 当前主题 5%～200% 上下限、鼠标位置锚定缩放、
中键与 Space+左键平移。SenTwin 仍只观察选中的单一 Canvas：滚轮以指针位置为
中心缩放，工具栏提供 Fit Canvas 与 100%。100% 为一个参考像素对应一个
编辑器屏幕坐标像素；DPI 影响 Fit 留边，不改变 Rect 或 Reference Resolution。

UIEditorViewport 是纯观察状态，只在最终 Runtime 布局坐标之后转换。
Fit 模式随面板大小/DPI 重新适配；手动观察模式 Resize 保留中心并限制偏移，
确保画布至少有一部分可见。零尺寸安全停用，Canvas/Scene/Project 切换重置，
本阶段 Zoom/Pan 不跨重启保存，不写 `.scene`，不进入 Dirty/Undo。

UI Editor 绘制先于 Scene/Game；Runtime Tick 早于 ImGui NewFrame 时，路由还会
用当前平台指针、上次可见面板边界及 ImGui 窗口覆盖顺序检查工作区所有权，
避免第一下滚轮漏入 Game，也不把覆盖其上的浮动 Game 窗口当作工作区。
InputRouter 的 editor_workspace_input_captured 阻止同份滚轮、Space、鼠标事件
进入 Scene/Game/Runtime 和冲突编辑快捷键。文本输入、Scene Camera 捕获、Game
Cursor Lock 或窗口失焦时不启动导航；已开始平移在鼠标释放、Space 松开、隐藏
或失焦时结束。绘制仍为只读预览，不移动任何 UI 控件。

手动验收待用户执行：滚轮指针锚定、中键、Space+左键、Fit/100%、小面板与
DPI 变化；Play 下在 UI Editor 滚轮/Space 操作，确认 Game 行为无输入响应。

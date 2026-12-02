# SenTwin World Space Canvas 实施方案

当前接续（2026-10-28）：数据、显示、Collider Pointer MVP 与编辑器/InputField 接线已落地；
本轮缓存修复、44项回归、Editor/Player/托管 Debug、发布资源验证及未完成人工项见
[最终收尾记录](world-space-canvas-final-review.md)。完整视觉输入遮挡仍未完成，不以 Collider MVP 冒充。
以下“尚未实现/现状”仅为原方案审计时点，不是当前实现状态。

日期：2026-10-26。状态：**源码审计与接口设计，尚未实现 World Space Canvas**。

后续接续：数据/布局/世界几何与真实显示的实施范围、验证和手动A步骤见
[实施记录](world-space-canvas-implementation.md)。下文保留方案审计当时的现状，不能把其中历史缺口
当成后续代码未实现的证据；运行时World Pointer仍不属于显示阶段。
2026-10-28 指针阶段另见 [World Pointer 记录](world-space-canvas-pointer.md)：显式 Collider MVP，
不是完整视觉遮挡查询；下文保留原审计结论及完整能力门槛。

本轮仅新增本文档，不更改运行时、渲染、拾取、输入、Scene/Prefab 或脚本行为。
以本轮开始时的脏工作区为基线，保留全部既有修改，不以 Git HEAD 还原或重新实施坐标基础。
下文“现状”来自当前源码；“推荐/拟新增”不是已有功能或已通过的测试。
前批坐标基础的集中手动验收结果尚未收到，本文不声称其已人工通过。

## 1. 结论与范围

推荐在**现有 UICanvas** 增加 `ScreenSpaceOverlay / WorldSpace` 两种模式。
复用 Rect 布局、凸多边形裁剪、Image/字形数据、文本编辑模型、唯一 Runtime UI 焦点与事件路径。
World 模式先在 Canvas 逻辑平面完成排版和裁剪，再统一应用 Canvas GameObject 的权威 world matrix，
通过专职深度测试 UI 绘制接入现有场景颜色/深度目标；Overlay 继续原末尾叠加路径。

不能仅给当前 shader 加一个矩阵就宣布完成：当前布局/输入均假设 output 像素，
Scene View 没有 Runtime UI 绘制入口，也没有能保证与实际不透明渲染一致的 CPU 遮挡查询。
其中**输入遮挡验证是可交互 World Canvas 的交付门槛**，不可用 Collider 或 Bounds 近似冒充。

第一阶段不实现 Screen Space Camera、UI 光照、曲面/任意 Mesh 表面 UI、VR、世界锚点跟随、标签避让、
新物理或新 Picking 系统，不改 Chunk/LOD/Meshlet/Hi-Z 的调度和模型加载。

## 2. 当前真实实现与可复用边界

### 2.1 数据、布局及控件

| 当前文件 | 已有能力与真实缺口 |
| --- | --- |
| `src/runtime/ui/RuntimeUiTypes.h`、`src/scene/UICanvasComponent.h` | Canvas 只有 Enabled、Reference Resolution、ConstantPixelSize/ScaleWithScreenSize、Match、Sort Order；data version=1。无 render mode、世界尺寸/单位或相机绑定。 |
| `UIRectComponent.h`、`runtime/ui/UIRectLayout.h` | Anchor、Pivot、Anchored Position、Size Delta、Minimum Size、局部二维角度；正角在 Y 下坐标中顺时针。不是 GameObject 三维 Transform。 |
| `runtime/ui/SceneUILayoutSnapshot.h`、`UICanvasCollector.h` | 捕获稳定 ID、父/兄弟、Active、Canvas/Rect 值；没有 Canvas world matrix，不持有第二套拥有对象的 UI 树。 |
| `runtime/ui/UIRuntimeLayoutSystem.cpp` | 以 Game RT 像素建立根布局，Canvas 按 sort/id 排序，后代按 sibling/id 确定性遍历；值指纹和父 generation 缓存。相机无关，但 viewport 改变会清布局缓存。 |
| `runtime/ui/UIRotatedGeometry.h`、`UIDrawCommand.*` | 二维变换、旋转矩形、祖先凸多边形裁剪、裁剪后 UV；draw command 有 object/canvas ID、sort/paint/control、rect/clip/color/texture，不含三维位置或 VP。 |
| `runtime/ui/SceneUIImageVisuals.h`、`SceneUITextVisuals.h`、`UITextLayout.*` | 图片/文字复用同一布局；字形有真实字体度量和排版，UITextDrawCache/RuntimeGlyphAtlas 已存在。不是固定字符宽度。 |
| `RuntimeUIInputFieldSystem.*`、`UITextEditGeometry.h` | 单行编辑、字素边界、选择/滚动、密码、组合文本、真实 caret stops；运行态不属于持久配置。几何/鼠标/IME caret 目前都是 output 像素或其二维变换。 |

关键细节：当前每个参与布局的父 Rect 都参与子树 clip polygon 交集，不能假设已有独立 Mask 开关。
World 模式必须保留这一规则，不能把投影后的 AABB scissor 当作精确裁剪。
Canvas 本身可以没有 Rect；若有 Rect，布局从 Canvas 设计域开始继续应用根 Rect。
禁用/失活规则及 missing Texture/Font UUID 与回退继续沿用，不在本轮改变。

### 2.2 渲染、目标与深度

- `src/VulkanRenderer.cpp::record_game_view_pass` 先绘制 Game 场景，再调用 `record_runtime_ui_pass`。
  没 Game Camera 时仍清目标并显示 Overlay；这个能力必须保留。
- `record_scene_view_pass` 使用独立 EditorCamera；目前不调用 Runtime UI Pass。
  UI Editor 的二维预览不是 Scene View 中的三维 UI。
- `src/rhi/vulkan/ui/RuntimeUIRenderPass.cpp` 使用同一个目标的 load render pass，
  alpha blend，depth test/write 均关闭，sample count=1。
  Image 与 glyph 合并按 `(canvas_sort_order, paint_order, control_order)` stable sort。
- `shaders/runtime_ui_{rect,texture,text}.vert` 将像素 XY 除 viewport 映射到 clip XY，Z=0、W=1。
  当前 80-byte push constants 带三个顶点/UV、颜色和 extent；不能直接再塞 MVP 超过 Vulkan 最小128-byte保证。
- `src/VulkanOffscreenRenderTarget.cpp` 颜色/深度均单采样，深度 STORE，最终
  `DEPTH_STENCIL_READ_ONLY_OPTIMAL`，usage 有 sampled；load pass 重新借用同一附件。
  已有附件与 pass 依赖可以复用，但这不等于已有安全的 CPU 深度读回接口。
- `VulkanRenderer` 已有 AlphaMode Blend pipeline，模型在 `VulkanModelDrawPass::execute`
  内依材质选 pipeline。**没有可供 UI 注册的全场景统一透明排序队列**；不能把这一点写成现成能力。
- 该函数内模型执行后绘制不写深度的 Grid，结束场景 pass 后记录 Selection Outline；Hi-Z 使用既有深度历史。
  World UI 不写 scene depth，不应成为模型 Hi-Z 遮挡物，不改变其历史/需求策略。
- RuntimeFont/atlas/纹理解析继续归原服务和 renderer；atlas images/descriptors/staging 按 frame slot 和 fence 退休。
  现有首次可见项目字体可能在 render thread 加载并停顿，见 `runtime-ui-font.md`；本文不许诺解决它，
  也不允许新增每帧磁盘扫描或另建字体/纹理缓存。

### 2.3 相机、坐标与 Picking

复用 `src/math/CoordinateQuery.*`、`GeometryQuery.*`、`ViewportInteraction.*` 和
`runtime/SceneCameraQuery.*`，以 [坐标接线](coordinate-query-integration.md) 及
[收尾契约](coordinate-query-closeout.md) 为当前权威，不重写投影/反投影公式。

- GLM 列向量：`clip=P*V*world`；RH View 前向 -Z。Viewport 左上(0,0)，X右/Y下。
- Screen 是实际输出/RT 连续像素，不是 ImGui、桌面或窗口逻辑坐标；host Image → RT 仅转换一次。
  ViewportPresentation 的 fitted image 排除工具栏、Dock 和黑边；无效目标/黑边返回失败。
- 设备深度是原 `clip.z/clip.w` [0,1]，不是相机距离。主相机原 GLM RH_NO 与 Vulkan [0,1]
  的历史差异仍存在；本方案消费相同原矩阵，不顺带修正主投影或加 `.5*z+.5`。
- Scene 用 EditorCamera；Game/Player 用实际发布 SceneCameraRenderData，不能换成兼容 CameraObject 旋转公式。
  同一批复用 PreparedCameraProjection 和已校验 inverse；相机/Transform 查询不创建 RT。
- 数学核心测试覆盖正交、正反设备深度及无限远；**当前生产相机组件只有透视、常规深度**。
  当前检视范围未发现生产 TAA/jitter、MSAA target 或 reverse-depth 开关。
- `EditorLayer.cpp::select_scene_object_at` 的射线已走 `host_ray`，之后是 RenderProxy/Bounds 最近命中，
  含原 ModelNode 范围逻辑。不是三角形精确可见性，也不是 GPU ID picking。
- `src/physics/PhysicsWorld.h::raycast` 已有 origin/direction/max distance/layer/trigger 查询，
  只覆盖已建 Collider，不能判断无 Collider 工业网格、实际已发布 LOD/Chunk、alpha-mask 空洞的可见遮挡。
  当前未找到正式 GPU Picking 生产管线，不能声称“复用 GPU Picking”即可完成。

### 2.4 输入、编辑器、持久化及 C# / Player

- `UIHitTester` 用实际二维 transform/clip polygon 命中，Runtime 受 active/raycast_target/alpha 等规则限制。
  顶层顺序与 draw 顺序对应；`SceneUIButtonHitRouting.h` 将子 graphic 路由到最近 Button/InputField。
  UI Editor 则按作者选择规则拾取 Rect，不由 Runtime RaycastTarget 决定；候选/循环/菜单已经存在。
- `RuntimeUIPointerEventSystem` 唯一维护 hover/press/click ownership；`RuntimeUIKeyboardEventSystem`
  管理按钮导航；InputField 系统维护字段焦点。不能为 World Canvas 再建一个各自监听窗口的 EventSystem。
- `EditorLayer.cpp::build_runtime_input_snapshot` 与 `player/PlayerSceneSession.cpp` 当前都从现有 routed frame
  提取 Game pixel，布局、命中后消费按键，再发布 Action snapshot/派发原 UI 事件。
  Player 使用同一 VulkanRenderer 与 Runtime UI；不是仅清屏的旧占位实现。
- `player/PlayerSceneWindow.cpp` 当前做 logical→framebuffer 一次转换、发布实际 Game output，
  tick 在 draw 之前；Editor 也在输入阶段早于实际 GPU UI 绘制。未来深度 gate 必须正视这一异步时序。
- `platform` 文本输入能力通过现有 TextEditingPlatform 接口；IME 候选目前把二维 caret 经 fitted viewport
  映射至窗口 client。World 必须先投影三维 caret，再走这一个映射；Runtime UI 不含 Win32 API。
- `editor/UIEditorPreview.*`、`EditorUIEditorPanel.cpp` 是设计域平面预览和原 Rect 事务。
  共享 EditorSelection/唯一 EditorEditSession/ComponentPropertyCommand；目前旋转 Rect 的轴对齐鼠标移动/缩放有保护，
  不能在新增模式时假定三维 Resize/Gizmo 工具已经存在。
- `editor/UIComponentDrawers.*` 通过 InspectorPropertyEditCoordinator 和 ComponentPropertyRegistry
  处理 Canvas 五个字段；新配置必须延伸同一路径及原布局失效通知，不直接写组件或另建 Undo。
- `scene/Scene.cpp` 与 `assets/prefab/PrefabAssetSerializer.cpp` 分别显式保存/读取 Canvas 字段；
  ComponentSnapshot、SubtreeSnapshot/Clone、AuthoringSnapshot、默认创建也要同步覆盖，不能只改 Scene JSON。
- `managed/SenTwin.ScriptCore/RuntimeUI.cs` 已有 UIElement/Button/Text/Image/InputField 引用与原事件，
  UIElement 可切 active，InputField 有事件和 component identity。**没有 World Canvas API**。
  NativeManagedBridge 继续通过现有调用 Scope/稳定身份/Generation 校验；不向 C# 暴露 Rect 或 Component 地址。

## 3. 外部参考的实际范围

Unity 官方 Canvas 功能模型支持世界空间平面随 Transform 和透视显示、子 UI 沿层级排列，
Scaler 的世界模式区分逻辑尺寸和像素密度；GraphicRaycaster 把背面过滤、物理阻挡作为显式规则。
这只用于产品职责参考，不推断其内部渲染实现，也不认为物理阻挡天然等同所有可见几何。

参考链接：

- [Canvas](https://docs.unity3d.com/cn/2018.4/Manual/UICanvas.html)
- [Creating a World Space UI](https://docs.unity3d.com/es/2018.3/Manual/HOWTO-UIWorldSpace.html)
- [Canvas API（Unity 6）](https://docs.unity3d.com/cn/6000.0/ScriptReference/Canvas.html)
- [Canvas Scaler](https://docs.unity3d.com/kr/530/ScriptReference/UI.CanvasScaler.html)
- [Graphic Raycaster](https://docs.unity3d.com/es/current/Manual/script-GraphicRaycaster.html)

本地核对 `E:/Dev/Infernux/Infernux/python/Infernux/ui/` 下：

- `enums.py` 实际 RenderMode 只有 ScreenOverlay/CameraOverlay；ConstantPhysicalSize 标为 future。
- `ui_canvas.py` 按 structure_version 缓存元素，raycast/raycast_all 逆 DFS；
  `ui_render_dispatch.py` 共享属性提取、按 backend 分发及 revision 缓存；`ui_event_system.py` 分离事件状态。
- `inx_ui_component.py` 将 InxUIWorldComponent 明确标为 future。

可参考其布局/绘制/事件分工及缓存失效思路，**未找到可复用为现成功能的 World UI、场景深度遮挡或世界输入映射**。
不复制其源码、Python对象体系、UI皮肤或品牌资源；不把文档中的未来规划当作已实现架构。

## 4. 路线比较与推荐

| 路线 | 收益 | 成本/限制 | 决策 |
| --- | --- | --- | --- |
| 现有 UI 局部裁剪后直接输出世界几何 | 复用布局/UV/字形；原生透视插值和场景深度；不按 Canvas 分配 RT | 新 world shader/有界顶点上传、pass 接线；字体 atlas 放大清晰度和透明排序需验证 | **推荐首期** |
| 每 Canvas 离屏纹理再贴四边形 | 可以复用屏幕 pass 产图 | 文字经历 atlas→纹理→屏幕两次采样；近看模糊/斜视缩水；需投影分辨率预算、限额/降级、resize防抖、mip/过滤；每帧每 Canvas 图像/descriptor/fence退休；仍需逆射线输入/局部裁剪和深度遮挡 | 不作默认方案 |
| 重建 UI Mesh/材质/物理树 | 可使用普通模型入口 | 引入重复状态、资源/组件生命周期、Collider不等于可见几何，破坏既有 UI 事件 | 拒绝 |

“直接几何”不是第二套控件系统：CPU 仍只有原布局和视觉数据；Vulkan 仅新增这一模式的 backend 绘制路径。
在 renderer 的世界 UI alpha 合成位置加载既有颜色/深度，深度测试启用、写入关闭。
当前没有通用透明队列，因此首期可设专职 World UI pass 在现有模型绘制结束之后、Overlay 之前。
这能准确满足**不透明物体**遮挡，但不承诺与所有半透明场景材质逐像素正确交错。
不为本轮重写模型透明排序；需要透明玻璃正确穿插的项目列为后续透明合成问题。

## 5. 明确的坐标与产品契约（推荐）

### 5.1 平面、原点、单位与 Transform

World Canvas 的逻辑设计域为 `[0,W]×[0,H]`，左上原点、X右/Y下，与现有 Rect/排版一致。
新增 World Pivot `p=(px,py)` 同样按左上归一化，默认(.5,.5)。
设 `u=world_units_per_ui_unit`，默认0.01；应用已有二维 Rect 变换后，对设计域点 q：

```text
canvas_local = ((q.x-px*W)*u, (py*H-q.y)*u, 0)
world        = CanvasGameObject.world_matrix * (canvas_local, 1)
clip         = 当前视图 P * V * world
```

局部 XY 平面、Z=0，几何正面定义为局部 +Z。默认 identity Canvas 从 +Z 一侧观看可见，
不是自动朝向相机。默认 1920×1080 设计域对应19.2×10.8世界单位，调整 World Size/u 或普通 Transform 可改变。
800×600、u=.01、p=.5 的四角是(-4,+3,0)…(+4,-3,0)，中心为(0,0,0)。
Y 只在上述 UI→局部三维边界翻一次；之后消费现有带 Vulkan Y flip 的 P，不再 `1-y`。

Canvas world matrix **包含其父 GameObject 变换且只应用一次**；使用权威完整 affine matrix，不另乘子控件的
GameObject Transform。子控件仍由 Rect 决定二维位置/旋转；父 Canvas 移动会自然带动全部子 UI，
不能再手工给每个孩子重复加位移。Canvas 挂载对象的普通三维父链仍有效。
Canvas 自身若带 UIRect，继续以设计域作 parent 应用原 Rect，它只影响二维子域/图形，
不二次移动三维 Canvas 原点；World Pivot 是三维设计域原点，Rect Pivot 是二维排版/旋转点，Inspector 要区分标注。

### 5.2 尺寸、Scaler 与支持范围

- 拟新增 `world_size` 为逻辑设计尺寸，独立于 Overlay 的 `reference_resolution`；World 布局 scale=1。
  `reference_resolution/scale_mode/match` 保留但只对 Overlay 生效，World 模式下 Inspector 标注不适用。
  World 不随窗口分辨率重新放大设计域；更改 RT/DPI 只影响投影和像素密度。
- `u>0` 且有限；World Size为正有限值并有与布局/字形预算匹配的上限；Pivot限制[0,1]。
  不以负 u 提供翻转；普通 Transform 负责世界缩放。
- 正有限非均匀缩放可支持：布局保持逻辑单位，绘制用完整矩阵，命中用完整逆矩阵。
  可逆父链产生的 shear 也不以 TRS 分解悄悄丢失；病态/奇异/nonfinite matrix明确不可绘制/交互。
- 负缩放可支持为**明确镜像语义**：正面由变换后有向基 `normalize(cross(M*X,M*Y))` 定义，
  镜像可翻转正面；渲染顶点绕序须计入 UI-Y 翻转与 determinant，使背面判定和输入一致。
  若该路径未通过独立 GPU/数学回归，首期应显式拒绝该 Canvas 并显示原因，不能渲染/拾取各自猜测。
- 首期单面渲染、背面不交互，无双面开关；接近平行也拒绝。可逆非均匀缩放时不能直接用 M*normal
  或去除缩放的 rotation 判正面，应使用实际切平面有向基。射线/平面失败用现有 Result 语义。
- 投影接口不锁死透视；现有透视 Camera 是正式验收范围。正交/反向深度只做数学及可配置 pass 夹具，
  不伪造尚不存在的生产 Camera 模式。未来开启 jitter 必须让深度绘制与 probe 共用渲染矩阵，交互稳定矩阵
  与采样的像素对应需单独接入；目前不新增 TAA/MSAA/reverse-depth 功能。

### 5.3 嵌套和排序

当前布局遇到子 Canvas 就停止父 Canvas 子树，子 Canvas另作独立根，不继承父 Canvas Rect/scaler/裁剪。
**Overlay 保持这个旧规则**，不因新增模式改写旧 Scene。
首期 World Canvas 不允许有 Canvas 祖先，其下也不支持嵌套 Canvas：编辑器创建/切模式/换父先拒绝，
加载到不支持的 World 嵌套配置则明确诊断并不启用相关 World 子树，不回退为 Overlay。
普通非 Canvas 父对象和任意多层 Rect 子树受支持。完整嵌套世界 Canvas/override sorting另立阶段。

- 同一 Canvas：保留原层级 paint_order、control_order、稳定顺序；同平面使用 alpha绘制顺序，不加假 Z 偏移。
- 多个 World Canvas：首期按 `(sort_order升序、相机空间中心深度远到近、GameObjectId)` 提交，
  同 sort_order 常见不相交面板先远后近；不同 sort_order 是显式合成层覆盖优先级，仍不能穿透不透明 scene depth。
  输入反向遍历同一提交顺序，取通过局部命中和深度gate的首项，不另按距离排序造成矛盾。
- 此为常规透明排序，交叉/互相穿插平面、同面透明相互覆盖不是精确 OIT；明确列为限制。
  不为保证这些极端情况引入每控件深度写入、depth bias或整套透明系统重写。
- 所有 Overlay 在 World 合成之后，原 Canvas sort/id 顺序和 camera-independent行为不变；
  先尝试 Overlay Runtime 命中，再尝试 World，透明但 raycast_target=true 的旧命中规则也不私自重定义。

## 6. 数据与接口变更草案

拟在 `UiCanvasData` 新增：

```cpp
enum class UiCanvasRenderMode : std::uint8_t {
    ScreenSpaceOverlay = 0, WorldSpace = 1
};
// fields: render_mode, world_size{1920,1080}, world_pivot{.5,.5},
//         world_units_per_ui_unit = .01f
```

不增加 event_camera持久字段：首期事件只来自当前 Game/Player 实际呈现 Camera；
Scene View 的 EditorCamera只负责预览/作者选择。未来多相机路由需明确产品需求后再加。
无 per-Canvas RenderTarget、Camera、Vulkan handle、Collider 或脚本 Managed Object 字段。

实现时升级 Canvas data version至2并显式接受/归一化version1：缺失mode为Overlay；
旧 reference/scaler/sort 数值不改、UUID/ObjectId不变。Scene与Prefab读写、旧默认版本处理、
ComponentSnapshot::validate/apply、子树比较/复制、AuthoringSnapshot同步迁移，未知mode/version拒绝。
新字段分配新的 PropertyId/enum type，不重排既有编号；复用 ComponentPropertyCommand 与原 UI 通知/撤销。
改mode时结束/取消当前UI Rect/Inspector编辑并使layout/projection/input geometry失效，不能留下旧plane捕获。

模块与所有权建议：

| 模块 | 新增职责 | 不拥有 |
| --- | --- | --- |
| `runtime/ui/UIRuntimeLayoutSystem` | 按mode选择根设计域，输出显式Canvas坐标域；复用原Rect算法/clip/cache | 相机、Scene寿命、GPU |
| 拟新增 `runtime/ui/UIWorldCanvasGeometry.*` | 纯值局部平面映射、逆射线/正面/稳定命中几何，复用 math/Ray/Result | Scene、ImGui、Vulkan、C# |
| `SceneUILayoutSnapshot`或窄scene adapter | 捕获World Canvas稳定ID、world matrix/失效key；保留原模型SceneRenderData边界 | Component跨帧地址 |
| Renderer/`rhi/vulkan/ui` | 各视图投影、WorldUI pipeline、上传、depth probe与帧资源退休 | UI焦点/文本模型/Scene Undo |
| 原 Runtime UI输入系统 | 合并Overlay/World候选与可见性、唯一ownership、导航/文本/事件 | Win32、纹理或新物理世界 |
| UI Editor / UI Drawer | 模式/参数、二维设计预览、Scene作者选择，原Selection/EditSession | 运行时焦点/资源上传 |
| 原 NativeManagedBridge | 原事件/稳定句柄接线，必要时新增窄Canvas/Rect读值 | Panel地址/原生组件指针 |

不要把一个 `screen_rect` 在没有tag的情况下有时当像素、有时当逻辑单位。
可保留旧Overlay接口作兼容适配，将内部几何明确为Canvas-local rect/clip/transform，并给每批附mode与canvas ID。
字形advance/UV/clip仍由同一排版器生成；World路径不另做字符度量。

拟使用调用期/帧期派生值 `WorldCanvasFrame`（名称可随现有风格调整）：
稳定Canvas ID、UiScope、local_to_world/world_to_local、design_size、pivot/u、layout/transform generation；
逆矩阵每Canvas更新时一次，不每控件/每射线重算。相机准备值按视图一次；world pose变化不重建整个字形布局。
缓存key比较真实发布矩阵/数据，不能只依赖Scene Revision；Play render-only transform也必须失效。
Scene指针和asset/component指针不进入缓存或异步请求。

## 7. 渲染时序及生命周期

推荐首期接线顺序（不是已有完整流程）：

```text
当前Scope + UI配置/Runtime展示值 → Canvas-local layout/clip/glyph（原缓存）
Scene View自己的相机 / Game与Player实际相机 → per-view prepared projection
既有场景绘制（不改模型提交/透明调度） → 现有颜色 + 不透明depth
WorldUI alpha/depth-test/no-depth-write → 可选WorldUI visibility probe
Scene专有Grid/Selection诊断顺序按原契约接线；Game末尾原Overlay
Editor显示 fitted Image / Player present
Frame Fence完成 → 资源退休、probe结果可用（不等待新GPU工作）
```

具体WorldUI hook须固定在两视图中同样的场景完成点，并与Grid/Outline顺序做回归：
建议WorldUI在Grid和Selection视觉叠加之前；如需结束/重开load pass，只重接这一窄位置，
不移动模型任务/Hi-Z构建。不让WorldUI写depth或进入模型可见性列表。

CPU先在Canvas-local空间执行原凸多边形裁剪和UV插值，再经world/VP输出真正3D三角形；
不可CPU透视除法后直接当屏幕贴图绘制（会丢透视正确UV/深度/近面裁剪）。
采用有界frame-local vertex buffer或小uniform绑定VP/Canvas矩阵，不突破push constant限制。
透视正确的纹理/字形UV插值、穿越near plane的裁剪由标准齐次光栅路径处理。
Scissor仅作output粗裁剪；真正父子clip仍是原局部几何交集。

WorldUI depth compare与本视图实际主pass相同约定，初期常规LESS/等价只读可见性；
UI同平面子层靠提交顺序而不是互相写深度。与场景面完全共面可能z-fight，作者应留实际空间距离，
不引入大bias掩盖。采样/比较必须消费同一帧depth，不能使用Hi-Z前帧历史作点可见性结论。

现有target/renderer拥有颜色depth和所有GPU对象，Canvas/Panel不拥有。
新增buffer/probe按既有Frame Fence slot复用，读者/写者/descriptor/layout在实际record点验证。
Scene/Game各有view身份与extent/target generation，不交叉使用；resize/close后旧请求拒绝，
不新增每Canvas `vkDeviceWaitIdle`、同步读回或重复RenderTarget。

文本清晰度：先复用原字体/atlas，以有限、离散的raster density bucket按可见投影需求准备字形，
排版advance仍保持逻辑尺寸不随density改变；需在实现实验中确认atlas容量和上传成本。
首个渲染验证可固定受控density，但必须明确近看/掠射角模糊上限，不能宣称解决所有距离文字质量。
不采用每帧camera轻微变化就重栅整Canvas；无SDF/MSDF能力时不要声称已有无限缩放文本。

## 8. 输入、遮挡及焦点时序

### 8.1 平面映射与原事件复用

1. 原InputRouter确定Game/Player输入归属；读取已有snapshot的pointer，不新增GLFW轮询。
2. host→actual output一次，黑边/无Camera/失效output拒绝World交互；Overlay仍可无Camera运行。
3. 用已有prepared投影构造ray，以完整inverse affine转换到各Canvas局部；求Z=0正向交点并反解q。
   检查有限、非平行、正面、设计域/clip；world distance从世界交点计算，不能把缩放后的local t当世界距离。
4. q交给原二维hit tester/clip几何，按同一draw顺序产生稳定候选；继续原graphic→Button/InputField路由。
   API可提供“已经解析的pointer target/local position”，由原事件状态机消费，不能复制整套事件系统。
5. 原pointer event保留output pixel的既有含义；需要local位置的行为使用明确canvas ID/local值，不能悄悄改事件单位。
6. InputField的caret/selection/scroll/组合展示仍是原编辑模型；鼠标定位用命中Canvas-local实际glyph stops。
   拖动capture锁定原Canvas/字段，ray离开Rect仍按原capture规则处理；plane失效/behind/Scope变化安全取消。

### 8.2 遮挡的真实缺口与推荐验证路线

视觉可复用scene depth，CPU输入没有等价答案。不能只把Canvas平面交点距离与RenderProxy Bounds或Physics相比较：
这会让空洞、无Collider网格、不同LOD覆盖产生“看不见能点/看得见不能点”。透明材质不写深度也不能称为阻挡。

推荐先做**最小按需 GPU point visibility probe 可行性验证**，不要引入完整GPU Picking：

- 只对鼠标实际命中的World Canvas候选，使用当前场景sampled depth与候选交点投影depth判可见性；
  比较相同output像素/采样点、渲染矩阵和深度约定。连续Screen坐标到像素中心取样须显式定义并测边缘，
  不把一般连续数学射线接口改为全局+.5，也不以bilinear深度模糊过边界。
- 若多层候选或clip/透视边缘不能由点样本准确验证，优先以相同WorldUI几何/深度测试做小型probe，
  用同一候选序覆盖结果；不采模型ID、不加载最高LOD、不向模型提交新需求。
- 只写少量稳定候选标记/visibility到有界per-frame结果buffer，不读回整个depth/颜色，不为每Canvas建RT。
  Vulkan shader-write→host-read、非coherent invalidate、Frame Fence/target generation都必须有回归。
- 结果只能在既有fence已完成时消费；Pending/Unavailable不同于Visible。Scope、Scene lifetime、Play/epoch、
  组件identity、target extent/generation、camera/world/layout值、pointer/request序号都要校验。
  不能把旧结果用于新相机/新目标/同ID的新Scene，也不能靠等待GPU得到即时答案。

当前input tick先于draw，**异步gate会带来至少一帧或数帧确认延迟**，不是已解决的零延迟能力。
先验证probe成本/延迟再冻结接口；原UI事件状态机可接受Pending命中，但此时不得派发PointerDown、Click或取得文本焦点。
按下和释放必须属于同一候选/请求链；结果回来时重新校验，快速释放可记录小型有界待确认gesture，
拖动越界/删除/模式切换/过期则取消，绝不对后来移入的对象重放点击。
Pending期间暂占这一指针gesture，不能先执行game action后再补UI click；不可确认时取消该gesture，不补发过时game action。
hover可延迟但不能预先广播“命中”。队列长度、超时和取消结果要有确定规则和诊断，不藏无限积压。
首个实验限制每pointer最多一条pending gesture（含down/up状态），新冲突gesture取消旧项；
用单调时钟设置250ms硬超时，超时只取消不投递；该延迟预算需实际交互测量后才能定为正式默认值。

这部分是新窄能力而非现成服务，必须单独完成GPU/生命周期实验和交互验收才启用World运行时点击。
如暂不能提供可靠非阻塞gate，先交付**显式只读World渲染阶段**，World交互保持禁用/明确提示，
不得退而用Collider粗判宣称视觉/输入遮挡一致。CPU精确网格查询路线还需已发布几何/alpha-mask语义等大量新能力，
成本更高，首期不推荐；同步depth读回路线拒绝。

### 8.3 导航、IME与生命周期

保留原Tab/方向导航顺序与Pause规则；新增候选的mode/active/interactable/plane有效性过滤，不自建全局键监听。
键盘焦点不同于pointer遮挡：已有焦点不会因一块遮挡物经过就每帧失焦，但失效/隐藏/禁用/删除/Stop仍释放。
World字段是否允许脚本Focus继续原可用性策略，不把一次鼠标probe当永久授权。
导航或脚本聚焦成功不代表允许鼠标穿过遮挡物；提交仍由既有同一字段事件体系处理。

caret的Canvas-local四角→world→当前Game/Player Screen，裁剪后取合适可见锚点，
再经原TextEditingPlatform viewport映射到client/IME，绝不重复DPI/Y翻转。
caret在near后/投影无效时暂停候选定位或按明确策略取消组合，不沿用旧屏幕坐标；
Windows真实候选窗口透视、resize和跨DPI需人工验收，不由模拟事件证明。
密码值/组合文本不进入Scene/Prefab/Session、probe或常规诊断，沿用敏感展示/释放规则。

Scope/目标/world mode/plane失效、Scene/Project切换、对象删除、Stop、窗口失焦/最小化时，
原权威入口清理World派生帧、pending probe/gesture、capture/focus/IME会话；
资源退休仍继续，由renderer按fence完成。隐藏Inspector/UI Editor不能停止这一处理。

## 9. Editor、序列化和脚本边界

- UI Editor继续二维设计面编辑，World用world_size显示设计域，平移/缩放工作区不是修改GameObject Transform。
  不给每个SceneView建立第二套Selection。Canvas整体世界位置用原Transform/Gizmo/TransformCommand；
  子控件用原Rect/ComponentPropertyCommand，唯一EditSession协调竞争，拖动不重复移动子对象。
- Scene View新增World外观预览，用自己的EditorCamera和scene target/depth；不派发Runtime Button/InputField事件。
  作者选择可复用射线到Canvas-local后的**原UI Editor候选规则**，保留编辑器权限/ModelNode范围与工具优先级；
  遮挡/穿透选择要单独明确，不因Runtime raycast_target关闭就让作者无法选择对象。
  本轮不替换Scene几何Bounds Picking；新增UI候选在窄入口与原选择合并，并保持原非UI选择回归。
- Inspector新增Render Mode与World域参数，本地化、稳定控件ID/既有字段顺序兼容；Overlay配置不丢失。
  mode/尺寸等通过现有Property Registry和Inspector协调器；临时预览仍用现有EditSession。
- Scene/Prefab仅存配置；当前布局/逆矩阵/GPU visibility/focus/caret/password/请求generation不序列化。
  保存重开、复制/Prefab引用重映射、Undo/Redo、Play authoring恢复须覆盖新字段与mode。
- C# Button、InputField及Page显隐继续原API，无需让业务脚本重新做raycast。
  如需Canvas配置/局部坐标只读查询，按既有稳定ID+Play/Runtime Generation桥接另加窄API，
  不将Camera/Canvas原生指针留在托管侧，不建立第二套事件/计时器/Update。
- Player必须在同一RuntimeUI backend、input adapter和shader打包/preflight中加入World路径；
  不只在Editor可见。无有效Camera时World不可显示/交互而Overlay仍可工作。

## 10. 分步文件范围、门槛与回归

### A. 配置及纯数学/布局

文件：`RuntimeUiTypes.h`、`UICanvasComponent.h`、ComponentProperty/Id/Registry、ComponentSnapshot、
Scene/Subtree/AuthoringSnapshot、`assets/prefab/PrefabAssetSerializer.cpp`、`UIComponentDrawers.*`；
`UIRectLayout.h`、`UIRuntimeLayoutSystem.*`、`SceneUILayoutSnapshot.h`、拟新增UIWorldCanvasGeometry。

测试：version1默认Overlay、未知mode/version/非法值拒绝，Scene/Prefab/clone round-trip，原属性Undo/Redo和Revision；
world_size/scaler独立，root Rect有/无，anchor/pivot/嵌套Rect/旋转clip、Overlay数值完全兼容；
中心/四角ray往返，非均匀/镜像/父shear、奇异矩阵、背面/平行/near-plane、不同aspect/letterbox/DPI；
使用现有透视及纯数学正交夹具，不增加新生产Camera模式。独立核心测试不链接EditorLayer.cpp/Vulkan/C#。

### B. 同目标WorldUI渲染与遮挡probe实验

文件：`RuntimeUIRenderPass.*`或同目录小型World后端、`VulkanRenderer.*`窄hook、必要target只读depth契约、
WorldUI shaders、CMake shader编译/部署、PlayerRuntimeContext与PlayerBuildPreflight打包列表。
不修改模型加载、GPU Cache、visibility demand或主投影。

借鉴 `tests/rhi/RuntimeUIRotationValidationTests.cpp` 使用真实Vulkan受控离屏夹具：
倾斜Image/字体透视UV、原clip、近面穿越、局部孔洞、前后不透明遮挡、单面/镜像、多个Canvas排序、Overlay最后绘制；
实际UI pixels/depth probe结果对照，背景和主scene depth不被WorldUI改写，Validation无新增错误。
覆盖双视图/frame slots、resize/target替换/hidden/close、atlas页更新和过期probe拒绝。
测试readback属于验证工具，不能复制为生产同步等待。
测probe延迟与有界buffer/顶点/atlas成本，不承诺FPS提升；若gate不可靠，仅可记录只读渲染完成。

### C. Runtime输入最小闭环

文件：`UIHitTester.*`窄局部适配、RuntimeUIPointer/Keyboard/InputFieldSystem、SceneUIButtonHitRouting、
UITextEditGeometry/布局数据，Editor input adapter与`player/PlayerSceneSession.*`，沿用InputRouter/平台文本接口。

测试：Overlay优先、真正可见World Button命中、被不透明物遮挡拒绝、无Collider遮挡、孔洞可点、
runtime raycast_target/父graphic路由保持；pointer Pending→Visible/Blocked，快速down/up、拖出、超时、取消、
移动相机/面板/排序时旧结果拒绝、不同时触发Game Action、每次gesture最多一次click；
稳定字段focus/capture、文本定位/拖选/滚动/密码/IME标记/候选映射、Tab/Enter与Pause原策略；
删除/组件替换/隐藏/Stop/Scene/Project切换旧Scope不能投递同ID新对象。
纯事件测试不能替代真实GPU遮挡probe与正式窗口交互验收。

### D. Editor/Player集成与文档收尾

文件：UIEditorPreview/PanelState/Interaction、EditorUIEditorPanel必要接线、SceneView UI候选入口、
Inspector Drawer/本地化，既有C#桥接（仅必要新增接口）、Player shader/preflight/package。
不进行EditorLayer/Inspector大规模重构，不迁移Play/关闭流程。

自动回归复用CMake中实际已有目标：
`SenTwinCoordinateQueryTests`、`SenTwinCoordinateCameraTests`、`SenTwinViewportCoordinateTests`、
`SenTwinRuntimeCameraQueryTests`、`SenTwinUIRuntimeLayoutSystemTests`、`SenTwinRuntimeUIDrawCommandTests`、
`SenTwinUIHitTesterTests`、`SenTwinUITextLayoutTests`、`SenTwinRuntimeUIPointerEventTests`、
`SenTwinRuntimeUIKeyboardEventTests`、`SenTwinRuntimeUIInputFieldTests`、`SenTwinRuntimeUIRotationValidationTests`、
`SenTwinUIEditorPreviewTests`、`SenTwinUIEditorInteractionTests`、`SenTwinUIEditorOverlapMenuTests`、
`SenTwinUIComponentDrawerTests`、`SenTwinPrefabDataTests`与现有NativeManagedBridge/Player lifecycle/build tests。
新增纯几何和WorldUI Vulkan专项目标，不把旧测试通过当作新模式已覆盖。

实施完成时需构建SenTwinEditor/SenTwinPlayer及受影响托管Debug，记录实际CTest是否执行/skip和Validation结果。
后续人工验收应覆盖Scene预览与Game分离、透视/遮挡点击、InputField/Windows真实IME、100/150/200%DPI、
Player包及resize、Gizmo/Rect Undo/Redo、Play/Stop/Scene切换。**本审计阶段无需手动操作。**

## 11. 风险、未决验证与本轮产物

主要风险按优先级：

1. GPU可见性gate与输入先于draw的异步时序：必须验证延迟、gesture归属和失效，不可以粗碰撞降级冒充。
2. 当前主投影历史深度约定：必须精确复用，修投影是独立任务，不能混入WorldUI开发。
3. 世界字形清晰度/atlas预算与加载停顿：密度bucket实验后再定最终参数；不默认每Canvas RT。
4. 同面/相交Canvas及场景半透明排序：首期明确限制，不宣称完美交错。
5. root Rect与World Pivot概念、嵌套Canvas限制、负缩放正面与GPU绕序：需明确Inspector提示和专项回归。
6. 输入与renderer当前各自建立布局派生缓存：World必须消费同一带版本的逻辑/pose契约，
   不能一个取requested viewport、另一个取actual RT；允许派生缓存但不增加Scene/Selection/事务权威。
   当前renderer布局捕获还使用`"active-scene"`标签，输入使用command_scene_identity；
   新probe不能直接拿两者字符串比对后当成同一授权Scope，需由现有生命周期权威发布统一稳定视图身份，
   标签仅用于派生缓存，不能授权过期输入。
7. 前批坐标/DPI/IME真实窗口手动结果仍未提供；历史自动构建记录不能替代后续集成视觉验收。

本轮实际修改范围只有 `docs/world-space-canvas-plan.md`。
已完成AGENTS、相关Runtime UI/坐标文档与上列源码核对，并比较Unity功能模型和本地Infernux实际代码。
**本轮未运行CTest、未重新构建Editor/Player、未实施World模式或执行人工验收**；没有将历史构建结果计为本轮验证。
尚未完成World Space Canvas渲染/交互，也没有完成世界跟随标签、遮挡标签避让或新UI动画系统。

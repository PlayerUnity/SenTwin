# SenTwin World Space Canvas：数据、布局及显示阶段

2026-10-28 最新性能修复、44/44回归和发布包 GPU 验证见
[最终收尾记录](world-space-canvas-final-review.md)。本文显示阶段不接 Pointer 的表述为历史；
当前已接显式 Collider MVP 和 InputField。集中手动 A/B 仍未收到通过确认。

2026-10-26。接续 [实施方案](world-space-canvas-plan.md)。
本文记录显示阶段当时的范围（当时不接入 World Runtime Pointer）。
2026-10-28 后续已接入显式 Collider MVP 指针、二维 UI Editor 与 InputField，见
[指针与输入适配记录](world-space-canvas-pointer.md)。下文未接入描述为历史阶段限制。
这些工作仍不表示精确视觉输入遮挡或完整 World Space Canvas 已完成。

## 数据与坐标契约

- `UiCanvasRenderMode`：ScreenSpaceOverlay=0、WorldSpace=1；保留原 ComponentType/Descriptor、Transform 依赖和组件数量约束。
- Canvas data version=2。Scene/Prefab缺省版本按1读取并规范化；缺少mode默认Overlay。
  v1不可夹带World字段；未知版本/mode拒绝。Prefab写出规范化v2，旧文件对象ID/资产UUID不改变。
- `world_size` 是逻辑 UI 设计尺寸，范围[1,16384]；不是输出像素或世界米数。
  默认1920×1080。World Pivot默认(.5,.5)，范围[0,1]，从左上归一化。
- `world_units_per_ui_unit`默认.01，范围[1e-6,1000]；所有输入有限。
  Overlay的Reference Resolution/Scaler/Match仍保留并沿用旧行为，World不消费这些屏幕缩放参数。
- 已有Rect锚点、Pivot、二维旋转、尺寸、祖先裁剪算法不变；World布局scale=1，不随窗口/DPI改变设计域。
  子GameObject的三维Transform不再次应用到Rect。Canvas完整祖先world matrix只应用一次。

```text
q = 原二维Rect变换后的Canvas逻辑点（X右/Y下）
canvasObjectLocal = ((q.x-px*W)*u, (py*H-q.y)*u, 0)
world = CanvasGameObject.world_matrix * (canvasObjectLocal, 1)
clip = 当前视图P * V * world
```

实际几何快照的 `canvas_local_to_world` 已包含上述单位/Pivot/Y转换，直接映射逻辑q；
不能再乘一次u、Pivot或Canvas Transform。局部对象+Z为正面，单面显示；镜像正面取变换后有向XY基叉积。
现有P的Vulkan Y flip继续使用，不额外翻Y；原RH_NO/device[0,1]历史约定未修改。

## 只读世界几何

`runtime/ui/UIWorldCanvasGeometry.*` 是GLM/纯值数学模块，独立测试不链接EditorLayer、Scene、Vulkan或C#。
返回Result+optional，包含稳定Canvas ID、UiScope、Scene lifetime、Transform/Layout Generation、正逆矩阵、
逻辑设计域、单位法线Plane、四角、有限Aabb、mode、visible/front-face/geometry-interactable配置。
geometry-interactable仅表示几何可用，**不是已授权Runtime鼠标交互**，也不表示未被遮挡。

`SceneUIWorldCanvas.h` 是同步只读adapter：借用已有Scene与已发布Transform，返回值不保存组件地址。
读取不会刷新Scene、写Revision或创建命令；Scope仍由原生命周期权威提供，快照不是可跨Scene复用的授权句柄。
未发布/dirty变换返回TransformNotPublished；零缩放、病态/不可逆或非有限矩阵返回明确错误且无value。
支持可逆非均匀缩放、镜像与完整affine shear，不做TRS近似；浮点无法表达的结果拒绝，不能把NaN当正常Bounds。

World不支持Canvas祖先或任何嵌套Canvas；普通Transform父链和任意Rect子树支持。
`UiCanvasGeometryStatus::UnsupportedNesting`及布局diagnostics明确报告；不会当Overlay绘制。
Overlay→Overlay的原嵌套规则不改。

`UIRuntimeLayoutSystem` 复用同一布局算法，entry明确标记mode：Overlay rect为输出像素，World rect为逻辑单位。
默认collection=OverlayOutput，原运行时命中调用不变；WorldOnly/IncludeWorld供显式World消费者使用。
无窗口尺寸也可得到World设计布局。模式/尺寸/配置与Scope变化按原指纹/缓存失效；没有新增拥有对象的UI树。

## 属性、保存与脚本

新配置使用新增稳定PropertyId/enum type，原编号不重排。
Inspector通过原InspectorPropertyEditCoordinator、ComponentPropertyRegistry、ComponentPropertyCommand、唯一EditSession
进行预览/提交/Undo/Redo。原Canvas前五个字段及控件ID保持，新增四个配置追加在后。
Scene、Prefab、ComponentSnapshot、子树复制/比较/恢复和Play Authoring Snapshot保留配置。
不保存逆矩阵、GPU对象、焦点、光标、密码或visibility结果。

UICanvasData没有直接按C++内存布局跨语言传输；原C# UI引用/事件与NativeManagedBridge ABI 7未修改。
本批没有虚构新的托管Canvas接口。原C#稳定对象身份、Runtime Generation和事件路径保持。
Player打包/preflight增加 `runtime_ui_world.vert.spv`，不能拿缺少此shader的旧包代替新包验证。

## 实际渲染接线

复用 RuntimeUIRenderPass 的图片解析、字形atlas、排版、控件状态、solid decoration及凸多边形裁剪。
World只新增同一后端的深度测试配置与一个顶点shader，不建立第二套控件/字体/贴图生命周期。

```text
当前Scene/Runtime UI值 → WorldOnly设计布局/图片/字形
当前视图Canvas世界快照 + 本视图V/P → 每Canvas local_to_clip
原场景模型与Grid结束（depth已保存）
World UI：加载同一个颜色/depth，alpha blend，depth test，depth write=false
Scene：原Selection Outline → ImGui显示Scene Image
Game/Player：原Overlay → 原图像呈现
```

实际hook在原Grid之后、Selection Outline之前；没有移动模型pass、Chunk/LOD/Meshlet、Hi-Z构建或需求。
World不写scene depth，不成为Hi-Z遮挡物。Scene使用EditorCamera，Game/Player使用实际SceneCameraRenderData；
矩阵按本次record参数借用，不跨视图保留上次相机矩阵。Game无Camera时只保留原camera-independent Overlay。

CPU执行原Canvas-local clip/UV插值后，将三角形顶点乘完整local_to_clip，传入shader的仍是齐次clip坐标。
不在CPU透视除法，不丢失透视UV/near-plane裁剪；World scissor仅是整个output粗界，不冒充旋转父级裁剪。
新增push constants为96 bytes（低于128最小保证），每三角形提供clip位置、颜色和UV。
没有新增每Canvas/控件RT、GPU readback、每帧buffer创建或DeviceWaitIdle。

当前正式目标sample count=1、常规LESS深度；UI pipeline消费相同约定并禁用深度写入。
后端options保留sample/depth compare的显式输入，但不代表引擎新增了MSAA/reverse-depth生产相机。
没有生产TAA/jitter路径，本批也没有引入。与不透明几何的depth附件load/store/layout沿用原目标管理。

同Canvas保留paint/control顺序，不加微小Z偏移。多个World Canvas按sort_order、中心view depth远到近、稳定ID排序，
Overlay最后按原顺序绘制。场景半透明物体和交叉/相互穿插Canvas不是精确OIT；原模型透明合成没有统一队列，
不声称实现任意透明玻璃与UI的正确交错。共面UI与模型仍应留真实空间距离，不靠大bias掩盖。

Scene/Game各有一个World后端实例，避免同帧第二次记录替换第一个视图仍引用的GPU字形页。
共享原CPU font faces、glyph atlas和World排版缓存；GPU页仍按view/frame slot、原fence安全点持有和退休。
这是每视图有界的额外atlas驻留，不是每Canvas预览缓存；默认8页上限沿用原服务。
初始化、swapchain/目标兼容变化、项目关闭、最终cleanup走原renderer权威入口。
字体仅沿用现有raster密度：远看/放大/掠射角的清晰度有限，未实现SDF或自适应密度策略。

## 验证记录

VS 2022 x64，既有`build/sentwin`，Debug，并行6：SenTwinEditor、SenTwinPlayer、受影响测试目标及Shader编译成功。
ScriptCore/Host/Compiler/Tests托管Debug增量构建成功，0 warning/0 error；NativeManagedBridge ABI回归通过，ABI保持7。
最终相关CTest **30/30通过，0 failed、0 skipped，34.57秒**，包括：

- 独立Geometry/Layout/首include编译：单位/Pivot/Y映射、TRS/shear/负缩放、零/病态矩阵、非法值、
  World设计尺寸与窗口/DPI分离、嵌套明确拒绝、默认Overlay入口不输出World。
- 真实Scene/Prefab旧字段缺省、新数据保存加载、组件属性预览/一条历史/Undo/Redo、子树复制及删除恢复；
  共用原Scene/Inspector测试宿主，不链接EditorLayer.cpp。
- 原Overlay Vulkan回归15例及新增World Vulkan回归30例：真实生产Pass中的齐次透视、
  Solid/Image/Glyph/选区/caret、0/90/37度旋转、受控不透明depth遮挡。
  显式高排序层的较远UI能覆盖较近UI，验证未写scene depth；字形UV与CPU覆盖逐像素对照。
- World回归循环复用各frame slot并在已有fence完成后清理；Validation errors=0。
  仍报告既有2条Steam layer JSON缺失环境loader错误，未修改系统配置。
- Runtime UI Pointer/Keyboard/InputField、UI Editor预览/交互/重叠菜单、Descriptor/Snapshot、
  Hierarchy/Inspector及其UI证据、Player启动/Scene/托管生命周期/数据打包/build/preflight均通过。

Vulkan测试使用受控深度附件夹具，不冒充实际Cube鼠标操作；同步读回只存在于测试。
它覆盖frame slot的提交/完成/复用/cleanup，但不模拟所有真实多帧同时在途、atlas高压淘汰或设备丢失组合。
第一次专项失败是“遮挡后字形仍有固定最小像素数”的测试假设错误；实际2像素、CPU/GPU覆盖差异为0。
修正为覆盖对照主导的判断，未改depth bias、轮廓/模糊、渲染参数，也未跳过失败。

证据：`build/world-ui-debug-build.log`、`world-ui-final-debug-build.log`、`world-ui-additional-build.log`；
`build/world-ui-focused-tests.log`保留首次失败，`world-ui-focused-retest.log`及`world-ui-final-regression.log`保留通过结果。
最后补齐显示快照的Scene现有Play Session/Runtime Epoch后，Editor/Player再次Debug构建通过，
见`build/world-ui-scope-final-build.log`；这两个Generation直接借用Scene现有值，不创建新的生命周期权威。
详细Vulkan输出在`build/sentwin/Testing/Temporary/LastTest.log`。

尚未执行正式窗口显示人工验收；构建/离屏测试不能替代Scene/Game/Player最终画面。
World的三维专用拾取/Rect handles、UI Editor中的World二维设计域预览仍未接线；
本阶段通过Hierarchy选中对象和Inspector/原Canvas Transform Gizmo编辑，未改变原Scene Picking。
真正的Runtime Pointer、输入遮挡gate、World InputField的系统IME定位留在后续阶段。

实际文件范围：

- 数据/兼容：`RuntimeUiTypes.h`、UICanvasComponent、UICanvasSerialization、ComponentProperty/Id/Registry、
  ComponentSnapshot、GameObjectSubtreeSnapshotClone、Scene、PrefabAssetSerializer。
- 布局/几何：UIRectLayout、UIRuntimeLayoutSystem、SceneUIRectResolver及新增UIWorldCanvasGeometry/SceneUIWorldCanvas。
- 显示：RuntimeUIRenderPass、VulkanRenderer、`shaders/runtime_ui_world.vert`。
- 接线：UIComponentDrawers；EditorLayer仅增加Player shader打包清单项，没有重构Inspector或Play流程；
  PlayerRuntimeContext、PlayerDataBuilder及CMake。
- 回归：新增UIWorldCanvasGeometryTests；扩展UIComponentDrawerTests、RuntimeUIRotationValidationTests、
  ComponentSnapshotTests及PlayerStartup/DataBuilder/BuildService夹具；本记录与方案接续说明。

以上以本轮开始的脏工作区为基线，不将此前工作区的大量差异计为本轮产出；未暂存、未提交、未清理无关修改。

## 2026-10-28 续接收尾与复验

核对确认上批World数据、布局和显示代码及Shader已落地；本次没有继续开发Runtime Pointer，
也没有改模型、渲染调度、资源生命周期或用户显示设置。保留现有全部工作区修改，不暂存、不提交。

- 既有build/sentwin、VS 2022 x64、Debug、parallel 6：Editor、Player、Geometry/Scene测试宿主及Vulkan测试目标复建成功，
  Shader依赖检查通过；托管Debug增量构建仍为0 warning/0 error。
- 首次整组复验28/30通过；两项Inspector截图回归在绘制前的固定窗口检查失败。
  诊断记录实际DPI/content scale=1，工作区1920×1032，所请求1000×1200被Win32限制成1000×1061，
  不是World UI像素或投影失败。
- 只修改`tests/editor/InspectorUiTests.cpp`的测试窗口夹具：通过GLFW min=max显式固定1000×1200，
  保留原framebuffer断言、字体、主题、布局、输入序列、截图基线及全部差异容差。
  GLFW对非resizable窗口忽略尺寸限制，因此夹具使用resizable hint加相等的min/max；实际尺寸仍不可改变。
  未引入Win32消息hook、新UI框架、额外渲染目标或系统DPI更改。
- 增加尺寸失败的requested/client/framebuffer/content scale/work area诊断JSON，避免再把所有尺寸错误误报为DPI问题。
  失败证据保留在`build/sentwin/Testing/InspectorUi/17931845631377853/window-geometry-failure.json`及前序失败日志。
- 修复后两项Inspector截图回归2/2通过；随后完整复验 **30/30通过，0 failed、0 skipped，37.22秒**。
  原Overlay及World Vulkan回归均为Validation errors=0；两条既有Steam layer JSON缺失环境loader错误仍单独记录。

本次日志：`build/world-ui-resume-debug-build-20261028.log`、
`world-ui-resume-regression-20261028.log`（保留28/30失败记录）、
`world-ui-fixture-diagnostic-test-20261028.log`、`world-ui-fixed-extent-tests-20261028.log`、
`world-ui-resume-final-regression-20261028.log`。

本次源码修改仅为上述测试夹具；另补充本节文档。**真实Scene/Game/Player集中手动验收A仍未执行/未收到确认**，
不能把30项自动通过当作最终画面人工通过。下列显示步骤执行后暂停，后续交互范围不自动扩大。

## 集中手动验收 A：只验显示

使用临时项目/Scene，不覆盖现有用户Scene；保存为例如 `world-ui-display.scene`。

1. 在Hierarchy创建一个UI Canvas，Inspector设Render Mode=World Space；World Size=(800,600)、
   World Pivot=(.5,.5)、World Units Per UI Unit=.005；Canvas Transform位置/旋转=(0,0,0)，scale=(1,1,1)。
   暂勿嵌套到另一个Canvas。若Canvas自身带额外UIRect，请移除其不必要尺寸/位移影响，或使用无根Rect的默认Canvas。
2. 在Canvas下创建Text：内容 `World UI`、Font Size=48、Rect Size Delta=(600,100)、
   Anchor Min/Max和Pivot均(.5,.5)，Anchored Position=(0,-160)。
   创建Button并确保有UIImage背景；Rect Size=(260,80)、Anchored Position=(0,70)。
   可再加Text子对象作为按钮文字；本批按钮不响应Runtime点击。
3. Scene中只保留一个启用的Game Camera，Transform位置=(0,0,8)、旋转=(0,0,0)，透视FOV约45°。
   Scene View也从+Z一侧看向Canvas。Canvas局部+Z是正面，从背面不显示。
4. 创建不透明Cube，位置=(0,0,1)、scale约(1.2,3.2,.2)，使其位于相机与Canvas之间。
   移动Cube，应仅挡住相应UI区域；把Cube移开，文字/背景恢复。
5. 拉近/拉远Camera；旋转Canvas Y约30°并试非均匀缩放。核对文字、图片、按钮背景一起透视变形，
   Scene与Game视角不同但各自正确；父Rect裁剪不露出轴对齐矩形角落。
6. 切换Canvas Enabled、父Active和各控件Enabled；新增一个Overlay Canvas作对照，Overlay仍固定屏幕输出并在最后绘制。
   可加InputField检查背景/占位字外观，但不验鼠标焦点/输入；World Pointer尚未接入。
7. Undo/Redo、保存重开、Prefab保存/实例化，Play/Stop、resize；检查World尺寸不随窗口变化。
   用新Debug Player包打开同Scene核对显示。100%/150%/200%DPI与真实GPU窗口结果需记录。

确认A只代表显示阶段通过，不代表按钮、InputField、输入遮挡或World Canvas完整交互通过。

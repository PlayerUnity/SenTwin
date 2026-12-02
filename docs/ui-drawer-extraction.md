# Canvas / Rect / Image / Text / Button Inspector Drawer

2026-10-23，接续前次中断工作完成。本批迁移当前 UI 属性与资源操作，不增加控件，不修改 RuntimeUiTypes、组件 data version、Scene 格式、Renderer 或 Runtime UI 资源生命周期。

## 边界与状态归属

`InspectorPanel → UIComponentDrawers → InspectorPropertyEdit / resource intent → 既有协调器与命令 → Registry/Scene 原通知 → 原布局、预览及异步资源服务`。

- UIComponentDrawers 提供五类独立的类型化绘制函数，统一放在 UI 专属模块，私有字段捕获 helper 仅复用 UI 控件样板，不是万能 EditorUtils。它只接纯 authoring 数据快照、Scope/GameObjectId/ComponentType；不包含 EditorLayer 或组件实现，不持有 Scene、纹理、字体、GPU Handle、任务或 Runtime Session。
- InspectorPropertyEditCoordinator 新增有 Scope 校验的 UI 快照读取，编辑仍经过原 ComponentPropertyCommand、Registry 校验、唯一 EditorEditSession 及原通知。不创建第二份 Selection、Before、Dirty、历史或 UI 布局树。
- Texture/Font Picker 状态只由 InspectorPanel 持有，删除其对宿主暴露的访问器及 Layer 通用 open_asset_picker。Script Picker 的既有窄接线仍暂留，不扩大本轮。
- 文本输入继续使用原 65537 字节调用局部 buffer；ImGui 拥有活动输入，Scene/唯一会话拥有预览与 Before，不新增跨帧 Text 副本。窗口展开/控件存储和 Picker 的搜索/锚点仍归 Panel/ImGui。
- 资源操作扩展既有无状态 InspectorResourceController，使用原 Image Texture 与 Text Font 的 ComponentPropertyCommand。Panel 在原 PushID 内绘制资源控件/Picker，提交后重新读值，不跨命令持有组件/Registry 条目地址。
- Button 运行时计数和事件路由仍在宿主；仅按需传入计数值，Drawer 不拥有计数 map。当前 Panel 的 Play 持久编辑锁保持，所以没有借重构增加 Play 属性入口或 C# 回调。

## 保留的能力

| Drawer | 当前可编辑字段数 | 约束 |
| --- | ---: | --- |
| Canvas | 5 | Enabled、参考分辨率、Scale Mode、Match、Sort；原范围/模式 |
| Rect | 8 | Enabled、Anchor Min/Max、Pivot、位置、Size Delta、Minimum Size、旋转 |
| Image | 5 + Texture 引用 | 原色彩、Opacity、Aspect、Raycast 与空纹理纯色/Missing 行为 |
| Text | 8 + Font 引用 | UTF-8 内容、字体大小/颜色、横纵对齐、Wrap、Clip；不新增富文本/输入框 |
| Button | 6 | Enabled、Interactable、四种状态颜色；原事件路由/点击提示，不新增回调绑定 |

保留 UICanvas/UIRect/UIImage/UIText/UIButton 的 PushID、Header、控件顺序、速度、范围、精度、单位和 Tooltip。Canvas/对齐 Combo 复用已有 discrete 提交路径，Popup 选值形成原属性命令。Text 原本未暴露的 Raycast Target、Button target_graphic_id 等字段没有新增控件。

Image 保留 Select/Clear/Project 拖入；Font 保留同一个 Font 按钮与 Picker 中 Default (Inter) 清除行为。原 Font 按钮没有拖放入口，按本次明确请求补接现有 Project asset path payload 和原 Font 属性命令，不新增控件或加载服务。

Picker 只在打开时读取 Registry 值列表，确认按当前 UUID/类型/缺失状态重校验；拖放检查 payload 长度、NUL、项目路径归属和类型，不按同名文件猜测资源。通用 Project 载荷仍是原路径 ABI，不声称拥有模型载荷那种独立 UUID/Generation 编码。目标始终校验当前 Scope，异步请求的 Generation/准备/退休继续由原服务处理。

## UI Editor 协作

Inspector 与 UI Editor 共用原 EditorSelection/EditSession。新字段或资源操作先通过既有 finish 路径：遇到 `ui-rect-drag:` 时取消原预览，并以 cancelled_ui_drag 值通知宿主清理拖动输入 latch；有效 Inspector 编辑在 UI Editor 原 begin hook 前按原规则结束。选择、组件删除、Scope、隐藏、弹窗和 Play 的原生命周期 reconcile 不依赖 Drawer 是否绘制。

父子布局、裁剪、旋转、命中、Button 目标映射和预览仍消费同一份 Scene authoring 数据及通知。本批没有搬移 UI Editor 拖动/缩放实现，也未接管其字体缓存或 UI Texture/GPU 资源。

## 结构与自动验证

Layer.cpp 7112 → 6725 行（减少 387），h 788 → 770 行；直接 include cpp 75 → 71，h 保持 76。新 Drawer cpp/h 94/20 行；删除五份旧 Drawer 定义/声明/legacy 分支、四个无用 cpp include、五个前置声明和原资源 Picker helper。行数仅是结构指标，不代表性能提升或整个 Inspector/EditorLayer 拆分完成（尚未低于 3000 行）。

SenTwinEditor Debug、共享真实 Scene/命令测试及独立首 include 检查构建通过（parallel 6）。UI Drawer 头检查确认 EditorLayer/UIImageComponent/GPU 类型未被定义；共享测试 tlog 中 EditorLayer.h/cpp/obj 命中 0。

最终相关 **55/55 CTest 通过，34.95 秒，无跳过**；其中新增 SenTwinUIComponentDrawerTests 覆盖：

- 32 普通属性的类型化预览、原 Scene 通知、一次历史、Revision、Undo/Redo、无变化、Escape、非法输入、Scope/只读和目标失效。
- Texture/Font 的选择、Default/Clear、引用 Undo/Redo、中文/空格路径、通用载荷校验、类型拒绝、Missing 显示和独立 `.scene` 保存重开。资源 Registry 为受控值夹具，不声称完成真实图像/字体异步解码或 GPU 上传。
- 受控原 UI Editor drag descriptor/命令与 Inspector 的双向会话交接，取消旧预览和输入 latch 意图；不冒充实际鼠标缩放测试。
- 命令修改后原布局系统的父子位置/旋转传播、预览 draw identity、Raycast Target 命中变化和持久化。
- 真实 headless ImGui 的 Rect Rotation ID/几何、连续拖动、UTF-8 multiline 预览/失焦提交、完整 Panel 原生分流、实际 Texture Picker 键盘确认/Clear、Font Picker Scope 失效、Play 锁和 Canvas 展示。
- 原 Runtime UI 布局、命中、键盘/指针事件、文本、UI Editor PanelState/Preview 共 9 项回归，以及之前 Inspector/Hierarchy/命令/Scene/资源/Play 回归。

最终日志：`build/ui-drawer-final-debug-build-20261023.log`、`build/ui-drawer-runtime-tests-build-20261023.log`、`build/ui-drawer-final-regression-20261023.log`。
初次链接缺少测试使用的 InputDeviceState 实现已补齐；初次原生 Clear 按钮定位错误已修正测试坐标，未修改产品命中区域，失败记录保留于前序构建/focused 日志。修正后的测试重开流程明确初始化独立项目资源上下文。

## 需要用户人工验收的 UI Editor 联动

1. 正式 Editor 在原 Dock、字体/DPI 下检查五类 Header、顺序、折叠、资源按钮和 Missing 提示；不要把 headless 检查当作最终画面验收。
2. UI Editor 连续移动/缩放时切到 Inspector 改 Rect 或选择 Texture/Font；检查原预览收尾、选择同步、一次历史、Escape/Undo/Redo，以及反方向操作。
3. Project 向 Image 标签和 Font 按钮进行真实鼠标拖放，选择/清除/恢复默认；检查实际图片、字体、中文文本与 Missing/default fallback。该跨窗口拖放和 GPU/字体显示尚未人工执行。
4. 修改父 Rect 的 Anchor/Pivot/尺寸/位置/旋转，核对 UI Editor 与 Game 的父子布局、裁剪、Button 命中及四种状态颜色；C# Button 回调仍未连接。
5. 文本编辑/Picker 打开/拖动期间切选择、隐藏、删组件、Play/Stop、切 Scene/Project 或关闭；在独立副本按需保存重开，检查无残留输入或旧资源结果。

未更改用户真实 Scene/Assets，测试持久化仅写临时独立项目；未执行真实 Reimport 或资产删除。正式 UI Editor 鼠标、渲染画面及生命周期组合留待用户验收。本批停止。

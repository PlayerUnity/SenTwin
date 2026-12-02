# UI Editor 重叠对象选择菜单

日期：2026-10-26。在已手动验收的循环拾取上增加菜单，不改 Runtime UI、按钮事件、文本输入或资源管线。

## 快捷键与输入归属

检查发现 UI Editor 原有 Canvas 右键创建/编辑菜单不区分 Ctrl；本批在同一个工作区右键入口分流：

- Ctrl+右键（不带 Shift/Alt/Super）：在非标题的控件区域打开重叠对象菜单。
- 普通右键：原创建/编辑菜单不变。Ctrl+Shift/Alt/Super+右键不抢占为新菜单。
- 空白无命中时不打开重叠菜单，不自动加入 Canvas/Parent。
- 打开时将键盘焦点放在当前 UI 工作区，确认关闭后焦点返回这里，而不是恢复到此前的 Game/其他面板。
- 保留标题、导航、Resize/拖动区域的原有责任；左键拖动中不打开菜单。

只在 EditorUIEditorPanel 的既有 ImGui 输入入口识别；UIEditorOverlapMenu 不监听键鼠。
`EditorLayer::update_runtime_input` 原有当前指针/面板边界及 AnyPopup 捕获继续向 InputRouter
提供 workspace ownership，Game/Runtime/Scene camera 路由受其统一抑制，不新增全局监听或运行时分支。

## 数据与 UI 边界

- 继续调用同一 `UIEditorPreview::hit_test_candidates`，普通循环与菜单共享 candidates_at 适配，
  使用已有布局/裁剪/旋转/绘制次序和实时对象有效性过滤，不建立第二套命中算法或 UI 树。
- PanelState 持有 UIEditorOverlapMenu；跨帧只保留 Scope/View、稳定候选 ID、打开位置及 Selection serial。
  UIEditorOverlapMenu.h/.cpp 不依赖 EditorLayer，不拥有 Scene、资源、GPU、命令或 EditSession。
- 打开点为 Canvas 局部坐标。菜单每帧重验该点当前候选，确认时检查 Scope（含 Play）、View、候选顺序、
  外部 Selection 变化、可编辑权限及所选对象存在/Active/可见性；不匹配即取消，不选择 owner/Parent 替代。
- 目前只在既有 authoring_edits_allowed 状态打开/确认；Play 或持久编辑锁定时不确认菜单选择，
  不改变原有普通点击的只读选择能力。
- 行标题显示名称；第二行显示带 1-based 同级序号的完整父链路径，区分同父同名对象。
  Tooltip 给出完整名称、路径及 ID；显示数据只在同步调用内读取 Scene。
  ImGui 行 ID 用稳定 GameObjectId，名称中的 `##`/`###` 不作为 UI 身份。
- 当前 Selection 包含的项使用 Selectable 选中样式。确认产生稳定 ID 意图，宿主复用现有 apply_selection，
  不直接修改场景或执行命令。
- 弹窗宽高受 viewport 工作区域及 DPI 上限约束，最大逻辑高度 400，使用原生滚动和 ImGuiListClipper；
  只为可见行生成路径。标题、提示和固定标签接入 EditorI18n，用户对象名不翻译。

## 与循环选择衔接

菜单确认后，用本次重验的候选列表和所选 ID 定位循环，不复用菜单打开前的旧索引。
下一次普通点击若仍在打开点 4 个逻辑像素范围内，且 Scope/View/候选顺序未变化，选择所选项的下一项，
末项回到首项。菜单内指针移动以及从菜单返回打开点的空闲帧不消耗循环。
下一次点击若在别处，或期间发生外部 Selection/Scope/候选/View 变化或失焦，则恢复首项规则。
取消菜单不写 Selection/Scene/Revision/Undo；下一次普通点击重新从首项开始。

## 自动与人工验证

新增 SenTwinUIEditorOverlapMenuTests 复用已有真实 Scene 测试目标（不链接 EditorLayer.cpp）。
覆盖重名路径、选中标记、真实 ImGui 鼠标点选、Escape、Scope/权限失效、删除、200+ 行滚动限高、
中英文切换 ID 兼容与选择后循环接续；检查菜单动作不增加命令历史或 Scene Revision。
独立 Interaction/Preview 测试补充快捷键冲突、实际候选到菜单、未命中的 Parent 拒绝、取消和旧索引拒绝。

首次 Escape 测试因 CPU 夹具未启用真实 ImGuiLayer 的 NavEnableKeyboard 而失败，夹具已对齐配置后复测。
最终验证（2026-10-26）：VS CMake 3.31.6 / VS2022 MSBuild 17.14，Debug，并行度 6。
SenTwinEditor、SenTwinPrefabDataTests、SenTwinUIEditorInteractionTests、SenTwinUIEditorPreviewTests、
SenTwinUIEditorPanelStateTests 构建成功。最终相关 CTest **17/17 通过，墙钟 10.67 秒**，涵盖：
OverlapMenu、Interaction、Preview、PanelState、EditorSelection、UI Layout/Draw/Hit/Pointer/Keyboard、
InputField、InputFoundation、Hierarchy Controller/Panel、Inspector Panel/Transform、UI Component Drawer。
证据在 `build/sentwin/Testing/Temporary/LastTest.log`，不是全仓测试通过声明。
本轮重新生成后的 CMake File API JSON 引用检查为 0 缺失；未删除 .vs 或构建缓存。
工作区修改保留，不暂存、不提交、不清理无关内容。
不将 CPU ImGui 测试视为正式 Vulkan Editor 窗口验收。

人工清单：

1. 在 Button/Text 重叠内部按 Ctrl+右键：名称、层级路径和当前选中项正确；普通右键仍是原菜单。
2. 选 Button，回到原点击位置再普通点击，应选择候选中 Button 的下一项；换位置从首项开始。
3. 重名对象、中文名、长路径和大量重叠对象：行身份正确，滚动可达，弹窗不超主窗口。
4. Escape/点外部取消、删除对象、换 Scene/Project、Play/Stop/窗口失焦：不误选旧对象，不启动拖动。
5. Game View/Player 的按钮和 InputField 行为保持原样；检查菜单开关/选择不产生 Dirty 或 Undo。

本批完成后暂停，不增加搜索菜单、多选穿透、跨 Canvas 菜单或其他新功能。

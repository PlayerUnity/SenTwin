# UI Editor 重复点击与拖动

日期：2026-10-26。基于现有候选拾取，不复制 Unity 源码，不改 Runtime UI。

后续已增加 [重叠对象选择菜单](ui-editor-overlap-menu.md)，包含菜单确认后的循环接续规则；本文保留循环阶段的范围与证据。

## 本批交互规则

- 第一次普通点击在释放时选择候选首项；同位置后续释放依次循环，末尾回首项。
- 位置容差 4 个逻辑像素：ImGui 鼠标坐标除当前 EditorTheme DPI；没有循环超时，
  不依赖操作系统双击时间。双击作为两次普通按下/释放，不额外触发聚焦、改名或编辑。
- 纯重绘、字体更新或布局快照代号变化不重置；实际候选 ID/顺序变化才重置。
- Ctrl 点击使用现有 Selection toggle，Shift 点击使用 additive select；Ctrl 优先于 Shift。
  修饰键点击清除普通循环，不创建 UI 专用的范围选择或第二份 Selection。
- 按下不更改选择、不创建命令；超过 ImGui 既有 MouseDragThreshold 才开始拖动。
  当前 primary 在候选内时锁定 primary，否则锁定首项；后一种情况在开始拖动时选择该目标。
  修饰键按下不启动普通移动，以免切换多选意图变成移动。
- Resize Handle 优先于重叠控件，同样越过阈值才创建原有 Resize 事务；仅点 Handle 不循环。
  Canvas 标题、导航和其他专用区域继续使用原有入口，并清理普通循环。
- 开始拖动即废弃循环，拖动期间不重新命中或换目标，结束不补消费一次单击。
  移动仍通过唯一 EditSession 与原有 Rect 命令；只改被拖对象，子对象由布局继承父级移动。
- 空白、外部 Selection 修改、候选变化、鼠标明显移开、视口/Canvas 变换、Scene/Project/Play
  切换、失焦/关闭、删除或权限失效清理交互。自身选择提交立即确认 Selection 变更标记，
  不把自己的选择误认为外部操作。

循环与待拖动状态归 UIEditorPanelState 持有的独立 UIEditorInteraction，只保存 Scope、ID、
坐标、索引及输入标记，不保存 Scene/Component 指针，不拥有命令或 EditSession。
Selection 的轻量变更标记属于既有权威 Selection，不是 Scene Revision 或 Undo。

## 验证记录

实际修改：

- 新增 `UIEditorInteraction.h` 的纯输入策略及小型 Scope/View/Input/Intent 值类型；
  由 UIEditorPanelState 拥有并在 clear_scene/关闭时 reset，无 EditorLayer 依赖。
- `EditorSelection` 增加单调交互 change_serial；所有既有选择仍由该对象权威管理。
  select 的显式重选也更新标记，以捕获 Hierarchy 重新点击相同目标以及一帧内离开又返回的外部操作。
  clear/remove 无实际目标时不推进；没有引入 Scene Revision、Session 序列化或命令。
- `EditorUIEditorPanel.cpp` 接候选和输入意图：释放选择、阈值后绑定现有 Rect 事务。
  记录按下坐标作为现有拖动数学的起点，不在达到阈值时重置起点造成跳动/位移丢失。
  pending 指针可以移出工作区后继续越阈值开始拖动；未拖动而在工作区外释放不会消费单击。
- CMake 增加独立 SenTwinUIEditorInteractionTests（不链接 EditorLayer.cpp）；
  真实 Scene/命令的检查复用 SenTwinUIComponentDrawerTests 及唯一 EditSession。
  未修改主渲染、模型加载、Runtime UI、文本输入、按钮事件或资源生命周期。

自动覆盖包括循环/回绕、位置容差与移开返回、候选增删排序及短暂变化、外部选择、Scope/Play/View
变化、修饰键、按下不提交、拖动锁定、Resize 优先和失焦。另使用真实 ImGui AddMouse*Event 输入帧
验证双击仍只有两次普通释放选择及既有阈值；该 CPU 夹具不是正式 Editor 窗口截图测试。
真实 Scene 的父子布局检查验证 Button 移动不改 Text local 值、Text 单独移动不改 Button、
单击不增加 Revision/历史、连续预览只留一条历史及 Undo/Redo 一致。

中间验证曾因测试夹具把默认 ScaleWithScreenSize Canvas 当作 1:1，导致位移断言失败；
夹具改为借用真实 canvas_layout 的 scale，未修改布局或移动算法来迎合断言。
最终结果（2026-10-26）：VS CMake 3.31.6 / VS2022 MSBuild 17.14，Debug，并行度 6。
SenTwinEditor、SenTwinPrefabDataTests、SenTwinUIEditorInteractionTests、SenTwinUIEditorPanelStateTests
构建成功；EditorSelection/Preview 测试目标也已构建。最终统一相关 CTest **15/15 通过，墙钟 10.91 秒**：
UIEditorInteraction、UIEditorPanelState、UIEditorPreview、EditorSelection、UIRuntimeLayoutSystem、
RuntimeUIDrawCommand、UIHitTester、RuntimeUIPointerEvent、RuntimeUIKeyboardEvent、RuntimeUIInputField、
HierarchyController、HierarchyPanel、InspectorPanel、InspectorTransform、UIComponentDrawer。
证据：`build/sentwin/Testing/Temporary/LastTest.log`；不是全仓测试或正式窗口验收通过声明。
工作区原有修改保留，不暂存、不提交、不清理无关文件。

## 手动验收（用户已确认循环选择基础通过）

用户在后续菜单任务中确认循环选择已通过手动验收。以下保留为回归清单，
不据此推断所有 DPI、项目切换等组合均已分别验收；新增菜单仍按后续文档单独手动验证。

1. 使用本轮 Debug SenTwinEditor，打开已有含 Button/Text 的测试 Scene；在非 Handle 的重叠内部
   同点反复点击，观察 Text → Button → 其他实际命中对象 → 首项，Hierarchy/Inspector 同步。
2. 鼠标略微抖动、停顿后再点仍循环；移开、点空白、从 Hierarchy 重选后重新从首项开始。
   快速双击不应触发额外聚焦/改名，也不产生 Scene Modified 或 Undo。
3. 先选 Button，再从文字覆盖的内部拖：整个按钮与文字一起动；选 Text 再拖只动文字。
   未越阈值松开只选中；拖完不能补跳选，每次移动 Undo/Redo 只有一步。
4. 拖 Resize Handle、Ctrl/Shift 点击、失焦、Escape；删除重叠对象、换 Scene/Project、Play/Stop 后
   确认无旧候选/待拖动残留。试 100%/150%/200% DPI 和 pan/zoom 后重复操作。

保留既有边界：旋转 Rect 的选择使用真实多边形，但旋转元素拖动/Resize 仍沿用原有限制，
本批不增加旋转手柄；不新增重叠对象菜单，不让循环穿透到其他工作区 Canvas。
真实窗口鼠标、DPI 和跨面板组合仍须人工验收，构建成功不等于视觉通过。

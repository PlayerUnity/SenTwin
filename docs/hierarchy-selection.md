# Hierarchy 选择与基础操作（2026-10-18）

本文记录第二轮能力；当前全阶段结论与未验证项以[最终验收记录](hierarchy-final-acceptance.md)为准。

## 身份及选择规则

仍复用 EditorSelection、GameObjectId 与 Scene 命令系统，不建立第二套选择容器。
HierarchyInteraction 是无 Scene/ImGui 指针的交互策略；导航行是一次按键时临时构造的值视图，
并不是第二棵对象树。Scene/Inspector 沿用同一选择身份。

- 普通单击替换选择，设置主选中对象和范围锚点；Ctrl 单击增减，并更新锚点。
  新加入对象成为主选中对象，移除主对象时沿用 EditorSelection 的最后存留对象。
- Shift 从固定锚点选择到目标，目标成为主对象；反复 Shift 不移动锚点。
  Ctrl+Shift 合并范围；锚点不在当前展开/过滤行中时，回退到可见主对象或当前目标。
- 范围顺序来自完整展开的 GameObject 行，排除折叠后代和模型源节点，
  不使用 ImGuiListClipper 仅本帧绘制的屏幕子集。
- 右键已选对象保留多选集合，将右键对象设为主目标及锚点；未选对象替换集合。
  模型源节点右键转为该源节点的独立只读检查，不把 owner 当作可编辑选中集合。
- 空白左键清除选择及锚点；展开箭头不改变选择；双击对象沿用一次 Scene 聚焦请求。

## 键盘与输入归属

Hierarchy 必须真正获得窗口/子窗口焦点且 InputRouter 允许 Editor 快捷键。
仅鼠标 Hover 不授予键盘权限。应用失焦、搜索/重命名/Inspector 文本输入、
活跃控件、弹窗存在时不执行层级快捷键。

Up/Down 沿完整展开行导航；Right 展开或进入第一个子节点，Left 折叠或返回父节点。
源节点也可只读导航。Shift+Up/Down 范围选择只收集 GameObject，不提升源节点权限。
搜索临时强制展开时不保存折叠变化。列表子窗口使用 NoNavInputs，由层级策略管理选中和定位，
而不是依赖 ImGui 默认控件导航。F2、Delete、Ctrl+D/C/X/V 在层级路由内处理。
全局 Ctrl+D 入口已移到层级路由，Edit 菜单仍保留显式操作。

## 命令与能力边界

- 重命名、直接 Duplicate、指定父级创建和 Save as Prefab 只支持单选；多选菜单明确禁用并说明。
- Copy/Paste 支持现有多子树快照；父子同时选中只捕获最外层根。Paste 使用既有组合命令，
  空白右键 Paste 放在 Scene 根，普通对象右键 Paste 沿用同级粘贴。
- Delete/Cut 支持多个最外层选中子树，沿用 HierarchyCommandGroup，一次操作对应一次 Undo。
  选择含受保护 Camera/DirectionalLight 时整体禁止 Delete/Cut，不静默只删除其余对象。
- 不支持源节点独立删除、重命名、Duplicate 或组件编辑。过期源选择清空，
  不自动降级成具有编辑权限的 owner 选择。
- 选择、观察展开、定位和聚焦不写 Scene Revision，不进入 Undo。
  重命名继续使用现有 Preview/Commit/Cancel 事务，Escape 恢复 Before。

## 三方同步与生命周期

显式 Scene Picking 或命令选择通知才请求层级定位：展开祖先，必要时展开源路径，
只在目标位于滚动区外时定位一次，不每帧抢焦点或重置滚动。
显式 Scene 定位会清除层级搜索和组件过滤，以确保选择目标可以显示。
Scene/Project 原有 Generation 重置、Play/Stop 快照恢复和每帧 ID 验证继续使用；
删除 owner 或源实例失效后清理失效选择及范围锚点。

## 验证与待验收

SenTwinEditor Debug 已构建成功，14 项相关 CTest 通过。新增交互测试覆盖单击、Ctrl、
固定锚点 Shift、跨 1000 行范围、已选/未选对象右键、源节点权限转换、方向导航及输入隔离；
ImGui 测试补充真实子窗口焦点/方向键路由。现有命令测试覆盖删除/Undo、复制、重命名取消。

独立测试项目：build/model-drop-review-20261018，测试 Scene 为 HierarchyInteractionReview.scene，
包含 90 个对象及 AK117 模型。未修改原项目，也未保存测试操作。
已实际确认普通单击/Inspector 同步、F2 重命名、Escape 取消且无 Dirty。
自动化方向键未进入输入 Trace，正等待实体键盘复核；不据此宣称导航 UI 验收通过。
Ctrl/Shift 鼠标组合、多选右键、跨屏真实范围、删除/Undo、Duplicate、三方自动定位和
Play/Stop/切换项目的组合实机检查尚未全部执行，不能用 CTest 替代。

## 手动验收清单

1. 单击、Ctrl 增减、Shift 跨滚动范围；确认折叠父级内部对象不被纳入。
2. 右键多选集合中不同对象，集合保留；右键集合外对象，切换为单选。
3. 上下导航、左右展开及父子跳转；确认源节点仍只读。
4. 搜索或重命名输入时按方向键/Ctrl+D/Delete，确认只影响文本，不操作对象。
5. F2 修改后 Escape 无变化，Enter 一次提交；Delete/Undo、Copy/Paste 和单对象 Duplicate 正常。
6. 在 Scene 点模型，检查祖先展开、层级定位和 Inspector 同步；随后手动滚动不会被拉回。
7. 检查源节点右键及快捷键不会修改整个模型；再检查 Play/Stop 与 Scene 切换后无旧选择残留。

本轮不扩展拖动或模型源节点编辑。

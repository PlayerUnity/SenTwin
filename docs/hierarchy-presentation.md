# Hierarchy 显示结构（2026-10-18）

全阶段构建、实机和性能验收状态见[最终验收记录](hierarchy-final-acceptance.md)，未验证不视为通过。

2026-10-21：完整绘制、过滤/逻辑行生成、展开/滚动/重命名输入/拖放预览和 Session 观察值
现由独立 HierarchyPanel 持有。面板操作经 HierarchyController；Panel 不拥有 Scene、Selection 或 Undo。
窗口/控件 ID 与 Session schema 保留；仅改变职责位置，仍每帧构建行，不新增缓存算法。
本轮 headless Panel 测试与 Debug 构建不替代真实视觉/鼠标验收，详见职责文档第 13 节。

## 数据边界

Scene 的 GameObject 父子关系及容器同级顺序是对象层级的唯一来源。
ModelComponent 持有运行时 ModelInstance，ModelInstanceNode 是导入源数据，不是 GameObject。
HierarchyFlatRow 仅保存 GameObjectId、节点索引、深度和源节点标记；不另建可编辑对象树。
EditorSelection 继续与 Scene 选择、Inspector 共用；源节点使用 owner ID + node index。

## 显示及权限

- 搜索区下方固定 Scene 名称，未保存场景为“未命名场景”；星号沿用原有 Dirty 状态。
- 统一逻辑行高 24px、父子缩进 14px、图标 14px，随 EditorTheme DPI 缩放。
  字体或控件高度超过 24px 时扩大统一行距，避免裁字。
- 普通对象、模型实例、相机、灯光、UI、源节点使用原创代码绘制图标，无 Unity 外部素材。
- 每行只有一个命中区域；选中蓝色，面板失焦选中灰色，未选中 Hover 独立显示。
  箭头只改变展开状态；名称区域沿用既有对象选择规则。
- 模型默认折叠；用户展开或恢复同一 Scene 的 Session 状态除外。
  搜索临时展开不写入持久展开集合。Loading/Missing/Failed/Cancelled/Unassigned 为右侧紧凑标记。
- 模型根源节点显示“源层级”，实际名称、路径、索引仍在 Tooltip/Inspector 中可读。
  不删除或折叠掉真实模型节点，不改 Transform 或源文件。
- 源节点有锁图标及“源节点 · 只读”标记。右键只有只读说明和“选择所属对象”。
  Inspector 在任何 Prefab/组件编辑 UI 前返回只读视图；不显示变换 Gizmo，
  防止 Delete、Duplicate、Copy/Cut、Rename 误操作 owner。
  源节点不支持拖动、删除、重命名、组件编辑，未增加模型节点编辑功能。

## 生命周期与裁剪

保留扁平展开行和 ImGuiListClipper，仅提交可见行控件。生成展开行列表仍是原有每帧逻辑，
本轮未声称解决所有展开行准备成本。只读检查不改模型加载、LOD、Hi-Z、GPU Cache 或渲染提交。

展开对象 ID、源路径和滚动值写入已有 EditorSession.json 的可选 hierarchy 字段；
不进入 Scene 文件或 Undo。旧 schema 2 Session 不含此字段也可加载。
恢复需项目 UUID 和当前 Scene 路径一致，并重新查找存活对象；异步源节点恢复按源路径解析。
Scene/Project Generation 切换清空观察状态与待恢复身份，删除 owner 后清理对应条目。
Session 输入数量和路径长度有限制，滚动值需有限且非负。

## 验证记录

- SenTwinEditor Debug 首次构建成功；9 项相关 CTest 在末次测试补丁后重新运行全部通过。
  只读说明换行和对象右键选择修正已随选择操作阶段完成 Debug 构建。
- 新增无 GPU ImGui 测试：100/125/150/200% DPI 行高/缩进、箭头/名称点击隔离、
  万行可见裁剪、空列表、紧凑状态及类型权限；Session 测试覆盖展开/滚动往返、旧格式兼容。
- 使用 build/model-drop-review-20261018 独立项目实际拖入 AK117：观察到加载状态、
  加载完成仍折叠，实例/源箭头不切选择，源节点 Inspector 只读且 Gizmo 隐藏，
  右键只读菜单及“选择所属对象”可用；原项目未修改。
- Missing/Failed 的真实 UI、删除后 Undo、切换 Scene/Project、重启恢复滚动、
  大模型真实面板和多 DPI 实机视觉未逐一执行；对应自动测试不能代替人工验收。

## 手动验收

1. 打开有模型的 Scene，确认 Scene 标题、模型默认折叠和 Loading 状态。
2. 选择另一对象后只点模型展开箭头，确认 Inspector 不跳转；再点名称正常选择。
3. 展开“源层级”，确认缩进、只读标记；点源节点后 Inspector 不出现可编辑组件。
4. 右键源节点，检查没有删除/重命名/拖动入口；选择所属对象恢复正常 Inspector。
5. 切换到 Scene 或 Inspector，观察失焦选中状态；展开/收起不应新增 Dirty 或 Undo。
6. 在测试 Scene 检查对象删除、切换 Scene 后无残留；保存测试 Scene 后重启检查展开和滚动恢复。

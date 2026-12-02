# UI Editor 重叠拾取候选层

后续重复点击与拖动仲裁实现见 [UI Editor 重复点击与拖动](ui-editor-click-cycle.md)。本文保留候选阶段范围和证据。

日期：2026-10-26。本批只增加候选查询，不接入循环点击，不改变点击、拖动、运行时 UI 或 InputField。

## 当前真实路径

- `EditorUIEditorPanel.cpp::draw_ui_editor` 使用 `UIEditorViewport` 把窗口鼠标坐标转换为工作区坐标，
  先命中当前最上层工作区 Canvas，再减去该 Canvas 的工作区位置，得到预览局部像素坐标。
  标题栏和 resize handle 仍走原有分支，不加入普通控件候选。
- 场景 `content_generation` 变化时提取 `UiLayoutSceneSnapshot`、Image/Text 视觉数据；
  EditorHidden 被转成快照的 `active=false`。可见 Canvas 列表和布局继续使用原有缓存，
  Preview 仅在来源/字体代际变化或 glyph 失效时更新，不为每次查询重新布局。
- `UIRuntimeLayoutSystem` 按 Canvas 排序、父子树和 sibling_index 生成 paint_order，
  同 sibling_index 按稳定 ID 排序；计算 Canvas scale、继承旋转、视口及祖先交集裁剪多边形。
- `UIEditorPreview::update` 从这些布局和视觉值生成现有 pick_items；Text 使用整个可见 Rect，
  不等待字体加载，也不使用字形像素或 Runtime Raycast Target 决定编辑器可选性。
- 原 `hit_test` 取最前方的一个 ID，`draw_ui_editor` 重新查询 Scene 中对象并检查可见/Active，
  然后更新共享 `EditorSelection`。编辑权限由 `authoring_edits_allowed` 等现有路径控制，
  “可以选中”不等于“允许修改”。
- Rect 移动/缩放使用唯一 `edit_session_`，通过 ComponentPropertyCommand / UIRectResizeCommand
  预览、提交或取消。失焦、Escape、目标失效、选择变化和工作区变化沿用既有收尾，不迁移事务。
- Scene generation、项目绑定/关闭等路径清理 Canvas preview、版本和字体；候选层不增加清理责任。

## 新接口和候选顺序

`UIEditorPreview::hit_test_candidates(canvas_pixel, project, scene, generation)` 返回拥有自身存储的
`std::vector<GameObjectId>`，不保存对象/组件地址，不改变 Selection、Revision 或命令历史。

1. 只查询当前 Preview 所属 Canvas 的缓存 pick_items，不合并其他工作区 Canvas 或自动追加祖先。
2. 沿现有 `(canvas_sort_order, paint_order, control_order)` 稳定排序的逆序查询，即由前到后。
   每个 GameObject 的第一次实际命中决定其候选位置；同 ID 后续视觉元素去重。
3. 与单目标 API 共用同一几何判断：变换后的 Rect 多边形、clip_rect、祖先/Viewport clip_polygon。
   不忽略旋转，不拿 AABB 代替实际形状，不重新解释裁剪/透明/禁用规则。
4. 空或不匹配的 Project/Scene/Generation 返回空；首项与旧 hit_test 一致。
   旧 API 保留短路返回，不为单目标点击分配完整候选列表。
5. 坐标由现有 Viewport 反变换提供；DPI 影响编辑器观察变换和 margin，Canvas scale 已由布局应用，
   查询端不再次乘除 DPI 或 Canvas scale。调用者仍须限制在可交互工作区、非标题区域。

单次查询只遍历已有绘制几何并按稳定 ID 去重，没有 Scene 树扫描、磁盘读取、字体加载或 GPU 回读。

## 有效期与删除

结果是“当前预览快照”的值，不是实时 Scene 授权凭证。Scene 内容变化后沿原有更新路径替换几何；
删除对象即使仍残留旧视觉输入，也因不再有布局条目而不会成为新查询结果。clear/切 Scope 后旧查询返回空。
已经返回的 vector 不会自动清空，但仅含安全 ID，不产生悬空引用。后续循环选择接线必须在使用时重验
当前 Project/Scene Scope、Scene 中 ID 存在及原有权限，不能跨帧直接信任旧列表。

本批没有长期保存候选、循环索引、第二份 Selection 或新的 UI 生命周期系统。

## 验证

复用独立 `SenTwinUIEditorPreviewTests`，不链接 EditorLayer.cpp：覆盖 Button/铺满 Text、非重叠、
多层顺序、打乱输入顺序、同对象多视觉去重、无视觉 Parent/Canvas 不追加、旋转与祖先裁剪、
Canvas 2x 缩放、Viewport pan/zoom/工作区偏移及 100%/150%/200% DPI 数学变换、删除与旧视觉输入、
禁用/隐藏、Scope 切换及 clear。断言候选首项与旧 API 一致，重复查询不改变 layout generation。

2026-10-26 验证结果：使用 `build/sentwin/CMakeCache.txt` 中的 VS CMake 3.31.6，
Visual Studio 17 2022 / MSBuild 17.14，Debug，构建并行度 6。
SenTwinEditor 和全部本轮测试目标构建成功。最终相关 CTest **9/9 通过，墙钟 1.14 秒**：

- SenTwinUIEditorPreviewTests（新增候选断言及旧单目标、Rect 拖动/缩放数学回归）。
- SenTwinUIEditorPanelStateTests、SenTwinEditorSelectionTests。
- SenTwinUIRuntimeLayoutSystemTests、SenTwinRuntimeUIDrawCommandTests。
- SenTwinUIHitTesterTests、SenTwinRuntimeUIPointerEventTests、SenTwinRuntimeUIKeyboardEventTests。
- SenTwinRuntimeUIInputFieldTests。

测试证据：`build/sentwin/Testing/Temporary/LastTest.log`。
代码修改仅限 UIEditorPreview.h/.cpp 和现有 UIEditorPreviewTests.cpp；另新增本文档。
复用现有 CMake 测试目标，无需修改 CMake、EditorUIEditorPanel、EditorSelection、事务、
Scene/Project 生命周期或 Runtime 代码。原有工作区修改未还原、未暂存、未提交。

数学与状态测试不代替真实窗口 DPI 人工验收；循环点击、重叠菜单和拖动目标锁定不是本批功能，
不宣称已经实现。界面仍按原有单目标入口选择，反复点击不会因本批自动切换层级。

# InspectorPanel 第一批提取（2026-10-22）

本批只迁移窗口、选择分流、Header、组件编排/标题和增删菜单展示。
**不是 Inspector 拆分完成**，不迁移复杂 Drawer、资源/项目生命周期或全部编辑事务。
本轮是在已有未收尾实现上继续接线、修复和测试，不覆盖工作区其他用户修改。

## 已迁出

`src/editor/InspectorPanel.h/.cpp`：

- Inspector 稳定窗口/i18n ID；GameObject、Project Asset、只读 ModelNode 分流。
- 无选择、失效源节点、Missing/不支持的 Project Asset、Play 不可编辑提示。
- GameObject Header 的 Active、Name、Physics Layer；复用现有 property 命令，
  Name 使用同一个 HierarchyController::edit_name 和唯一 EditorEditSession，不另建改名逻辑。
- 原 15 类组件显示顺序、通用组件标题/图标/折叠和 Remove 菜单。
  仍复用 ComponentDescriptorRegistry/InspectorComponentMenu 的增删约束和 Theme/DPI。
- Add Component 按钮、EditorPicker 搜索/分类/键盘交互；结果是带 Scope/稳定对象 ID 的增删请求。
  宿主在 Panel 返回后重检 Project/Scene Scope、authoring、选择来源、目标和唯一事务，再执行原命令。
- Panel 自持名称 buffer/目标 ID、Add 目标、待 Remove 值、六个 picker 的展示状态。
  组件折叠仍由原 Inspector ImGui window storage/组件 ID 保存，未新增另一份折叠或 Session schema。

原 Header/窗口主体/通用组件标题/Add popup 绘制和对应状态已从 EditorLayer 删除。
宿主 `draw_inspector` 组装仅本帧借用的 InspectorPanelFrame，消费值结果，不传整个 EditorLayer。
Panel 的本地 quoted-include 闭包 93 文件，无 EditorLayer/ImGuiLayer；不使用 friend、
Scene/Asset/GPU 所有权或后台任务，不保留 frame、回调、GameObject/Component 地址。

## 生命周期和权限

Scene/Scope reset、Play Enter 沿现有宿主协调调用 Panel.reset；原共享事务的结束/取消仍在原生命周期。
宿主 reconcile_active_edit_session 在面板绘制前运行，不受 Inspector 折叠影响。
Panel 在 Begin 前检查选择/Scope/picker 失效；折叠或切入只读/资产状态时，仍收尾自己观察到的 Inspector 编辑。
观察量只是唯一 EditSession 的 begin counter 与实际 ImGui 输入窗口归属，不是第二份事务状态机。
Hierarchy 的改名也使用 Inspector source tag，因此不能仅凭 source tag 提交；专门回归保证
折叠 Inspector 不会擅自提交 Hierarchy 正在进行的改名。
重置释放本窗口的旧输入/撤销缓冲，不抢其他面板的文本焦点。

ModelNode 分流先保存源选择身份，再由现有 Controller 清失效身份；失效后不降格为 owner Header。
合法源节点只显示源名称/路径/索引/绑定数；只有明确点击 Select Owner 才切换对象选择。
Play 下仍展示源节点身份，不提供其 owner 的组件编辑/增删入口。
Prefab 操作可能替换子树，Panel 按返回值立即停止或按稳定 ID 重取对象；每个复杂 Drawer 返回后重新取对象，
不会保留跨结构命令的对象/组件地址。

## 暂留宿主及过渡接口删除计划

`InspectorLegacyDrawers` 仅在本次同步 draw 中借用，不缓存 lambda；八个明确能力不是任意宿主访问接口。
这些是**实际剩余耦合**，不能因没有 include EditorLayer 就称完整独立 Inspector。

| 临时能力 | 当前保留原因 | 后续移除条件 |
| --- | --- | --- |
| component(ID, type, read_only) | Transform、Model/Mesh/引用、Camera/Light、UI/Physics/Behavior/Script Drawer 仍依赖宿主事务和服务 | 按组件逐批迁移，不重写业务；每个迁出 Drawer 删除对应分支，最后删除整个回调 |
| prefab(ID) | Revert/Unpack、实例关联和快照命令边界 | 独立 Prefab 操作协调后删除，不混入本轮 UI 提取 |
| preview(path)、hide_preview | 原 AssetPreview session/GPU consumer 生命周期及隐藏处理 | 预览模块获得明确借用协议后移除，Panel 不接管 GPU |
| material() | Project 材质资产的保存/重命名/Scene 引用同步 | 材质资产 Drawer 独立后删除，保持原资产编辑语义 |
| add_items(ID) | 动态 Behavior registry、Script manifest/Asset Registry 与可用类型 | 领域提供稳定菜单值快照后替代，不让 Panel 扫描磁盘/Registry |
| script_drop(ID) | 原 C# 类型绑定、资产验证和命令路径 | 专属资源操作入口迁出后改值请求并删除 |
| finish_edit(context) | 唯一事务收尾，同时涉及 Gizmo/UI Editor drag 的宿主标记 | 单一编辑事务协调独立后替代，不为此新增第二个 Controller |

剩余资源 Drawer 暂用五个具体 picker 引用访问器，状态仍归 Panel；随各 Drawer 迁出一并删除，
不是把状态留在 EditorLayer 再通过大量引用传回。
Script manifest/属性 Before 值、Transform/组件编辑信息、唯一 EditSession、Selection/CommandStack/Revision、
预览拖动与业务状态仍留原权威位置。原名称事务别名仍被菜单/Undo/生命周期读取，继续引用同一会话，未复制状态。

## 规模与验证

与上一已验证快照相比：EditorLayer.cpp 8426 → 8180 行，h 856 → 836 行；
直接 include cpp 74 → 74、h 75 → 76。InspectorPanel.cpp/h 为 308/93 行，测试为 215 行。
这些是包含此前未收尾实现的阶段结构指标，不是本次执行独自减少的行数，也不代表编译/运行性能收益。
SenTwinEditor Debug、SenTwinPrefabDataTests、独立头检查及六个相关命令/菜单/picker 测试目标构建成功。
最终相关 CTest **33/33 通过，30.77 秒，无失败/跳过**。包含新增 InspectorPanel、
InspectorComponentMenu/EditorPicker/InspectorModel、Active/Rename、Add/Remove、TransformInspector，
以及原 Hierarchy/Scene/命令/Revision/Session/Play/资源预览/Physics/BuildWorkflow 回归。
独立测试目标的 12 个编译/链接 tlog 中 EditorLayer.h/.cpp/.obj 命中为 0。
测试程序不需要链接 EditorLayer.cpp 才能运行 Panel。

新增 InspectorPanelTests 通过实际 headless ImGui 控件及输入队列验证：
窗口语言切换稳定 ID、无选择/Project 预览/材质/缺失资产/Play 分流、合法/失效源节点只读、
组件顺序与折叠、Name Enter/Escape/Undo、Active/Undo、事务收尾失败拒绝新操作、
Add/Remove 精确 Scope/ID 请求且面板不直接结构修改、折叠收尾、Scope/源选择变化清 picker、
目标删除、Prefab 停止绘制，以及重置不抢其他面板输入。
另用受控的公共名称会话检查折叠 Inspector 不提交 Hierarchy 改名；不把该受控会话冒充完整跨面板鼠标验收。
UI 增删请求断言与原 Add/Remove 命令的执行/Undo 测试分别覆盖，不声称完整 Editor 接线已真实鼠标验收。
原 Hierarchy 的真实 GL 窗口截图回归也在上述集合通过；它不是 Inspector 桌面截图验收。

最终构建日志：build/inspector-panel-final-verified-build-20261022.log；
补充测试目标构建：build/inspector-panel-verified-build-20261022.log；
最终测试：build/inspector-panel-related-ctest-20261022.log。
初次构建发现未收尾头缺少 GameObjectId 显式包含；清理时也误移除了仍被宿主生命周期使用的名称事务别名，
后续已补齐包含并恢复该唯一会话引用，重新完整构建与回归通过。保留失败尝试日志，不以失败构建声称成功。
本轮未触及正式 Vulkan/渲染/GPU 生命周期，不声明新增 GPU Validation 结果或性能提升。

## 人工验收（尚未执行）

1. 正式 Editor 原 Dock/中文与英文/DPI：窗口位置、Header 和组件顺序/折叠/标题菜单与以前一致。
2. Name Enter/Escape、Active 和增删组件各一次 Undo/Redo；Transform/Script 等复杂编辑的预览/失焦/取消不回归。
3. 选中模型源节点无 owner 编辑权限；Project 模型/贴图/材质、缺失资产和返回 GameObject 的路由正确。
4. 先编辑，再折叠/切 Tab/选择另一对象/切资产；应结束当前 Inspector 事务，但不打断 Hierarchy 改名。
5. Scene/Project 切换、Play/Stop、关闭；picker 不带入旧目标，用户 Session/Scene 未被自动写入。

本轮不对用户项目执行删除、Reimport 或保存，不以 headless ImGui 测试冒充真实桌面验收。
下一批继续逐个 Component Drawer，最后整理单一编辑协调；本批结束后停止等待用户反馈。

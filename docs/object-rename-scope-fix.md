# SenTwin 改名事件与命令作用域修复（2026-10-26）

## 已确认原因

原 `InspectorPanel::header` 每次绘制名称框都会调用 `HierarchyController::edit_name`，
没有区分控件事件与纯展示帧。原 Controller 先执行 `allowed(stack, context)` 和目标查找，
之后才判断是否拥有改名事务。Scope 无效、不匹配或命令被生命周期禁用时，即使对象存在且用户没有改名，
也会每帧返回同一个 `TargetMissing: Hierarchy target or scope is unavailable`，由 Panel 输出警告。
因此这条旧日志不能证明对象已删除，也不能区分 Scope 错误与暂时禁用编辑。

两个新增真实 ImGui Panel 测试还先后复现了事务问题，修复前均实际失败：

- 名称预览后将命令栈设为不可编辑，再折叠 Inspector，原通用收尾仍能提交历史。
  `EditorEditSession::commit_edit` / `record_executed` 没有经过 `execute` 的 accepting 检查。
  失败断言：`hidden name finish cannot bypass accepting_commands`（11:39:41）。
- 按正式帧顺序先画 Hierarchy 再画 Inspector，从 Inspector 名称框切到 Hierarchy 改名时，
  前一个名称框的 deactivation 会提交刚开始的新 Hierarchy 事务。
  失败断言：`Inspector deactivation cannot commit the new Hierarchy rename transaction`（11:40:14）。

没有发现需要修改生命周期权威入口的 Scope 更新错误；也没有证据确定用户当时的旧日志究竟由哪个 Scope 字段触发。
本轮没有在 Panel 设 Scope、打开 accepting_commands 或修改 Play/加载保护。

## 生命周期检查与权威来源

- `EditorLayer::command_context` 从 `current_command_scope` 生成逐调用借用的 Context。
- `synchronize_project_lifecycle` 在非 Edit 状态禁止命令并保留 authoring history；项目非 Loaded 时禁止编辑，
  Edit/Loaded 时才将有效当前 Scope 同步到原栈。
- `bind` / 项目切换先取消现有会话，再更换项目或 Scene；`begin_new_scene_generation` 更新身份/Generation，
  `reset_command_scope` 清共享会话与旧历史。
- `pump_scene_load_request` 验证请求 Generation、Project UUID/operation token，主线程取消旧编辑后加载，
  再创建新 Scene Scope、重置历史与选择。
- Play 入口在禁止命令前收尾编辑；Stop 恢复 authoring snapshot 后恢复原 command Scope 和合法的可编辑状态。
- Scene、EditorSelection、Revision、CommandStack、EditorEditSession 仍只有原来的权威实例。

## 实际修改

- `HierarchyNameEditEvent::any`：明确有效控件事件；两个 Panel 过滤纯展示调用。
  控件的 activated/deactivated/Enter/Escape/changed 都在 InputText 后、其他控件提交前采集。
- `HierarchyController::owns_name_edit`：从共享 session descriptor 验证名称事务身份。
  Controller 自身也在 Scope/对象检查前返回纯展示 `NoChange`；自有活动事务仍每帧检查失效。
- 改名校验分别返回 ProjectMismatch、SceneMismatch、命令禁用/目标冲突的 Cancelled 拒绝、TargetMissing，
  而非全部视为对象删除。诊断包含目标 ID、Context Scope、Stack Scope、事务 Scope 和 accepting 状态，
  不包含 before/candidate 文本。无操作不产生诊断；活动失效后清会话及改名状态，不靠全局限频隐藏错误。
- Scope 不匹配时，利用既有 `cancel_edit` 的 Scope 失效路径丢弃旧预览命令，不通过新 resolver 执行旧 undo。
  同时覆盖 Context 已换代，以及 Stack 已换代但调用方仍传旧 Context 两种情况。
- `prepare_name_edit` 的名称事务收尾回到同一个 `edit_name` 校验入口；Inspector 隐藏/切选择时也复用此路径。
  `cancel_name_edit` 不再取消不属于改名的其他共享事务。
- Inspector 使用已有 `observed_edit_begin_` 观察计数判断名称框是否拥有当前会话，
  拒绝旧控件对新 Hierarchy 会话的 deactivation/changed。没有新增事务、历史或 Selection。
- `EditorEditSession::commit_edit` 补 accepting 检查，防止宿主/隐藏控件等已经预览的提交绕过命令禁用。
  拒绝后保留 pending preview 给调用方按原规则取消；影响限于此前被禁止但仍可记录的提交。
  正常事务、RenameGameObjectCommand、Enter/失焦提交、Escape 恢复、无变化无历史继续沿用原实现。

生产修改仅涉及 HierarchyController.h/.cpp、HierarchyPanel.cpp、InspectorPanel.cpp、EditorTransaction.cpp。
未修改 EditorLayer、模型加载、渲染、资源生命周期或 Scene 格式；没有新增 CMake 目标。

## 自动回归

新增/扩展现有 `HierarchyControllerTests`、`InspectorPanelTests`、`EditorCommandStackTests`，
不链接 EditorLayer.cpp。覆盖：

- 有效/失效 Scope、禁止编辑下的纯展示 NoChange，连续 120 帧不输出改名警告。
- 真操作仍拒绝非法 Project、Scene identity/Generation、Stack 不匹配及禁止编辑；诊断不含输入内容。
- 连续输入一条历史、Enter、失焦、Escape、无变化、Undo/Redo，以及真实名称 buffer 同步。
- 活动期间目标删除、Project/Scene/Generation 更换、同 ID 新对象、旧 Context、隐藏窗口及选择切换。
- Inspector ↔ Hierarchy 两个真实 ImGui 窗口按正式顺序交接，唯一 session 与每手势一条历史。
- 隐藏窗口不能绕过 accepting；通用 session 提交拒绝后仍可回滚。
- 既有 ModelNode 只读、Play authoring lock、组件/Picker 失效和 UI 图像/命令联合回归继续运行。

构建环境：Visual Studio 17 2022 / MSVC x64，VS bundled CMake 3.31.6，
`build/sentwin` 的既有配置，Debug，`--parallel 6`，同目录不并发配置/构建。
最终构建与 CTest 结果见下方收尾记录；测试源码和基准图像没有通过录制新基准绕过失败。

### 最终结果

- SenTwinEditor Debug 构建成功（退出码 0）；配套 SenTwinPrefabDataTests 与相关独立命令、生命周期、
  SceneRestoreTransaction 测试目标均按当前源码构建成功。
- `SenTwinEditorHeaderChecks` 独立头检查目标成功。
- 23/23 相关 CTest 全部通过，48.10 秒，无失败、无跳过。包含 Hierarchy/Inspector 的实际 ImGui UI 回归、
  图像差异证据自检、Camera/Light/Physics/UI/Script/资源 Drawer、Transform、原命令栈及 Play/Project/Scene 恢复测试。
- 最终 CTest 日志：`build/sentwin/Testing/Temporary/LastTest.log`。
- 测试执行参数：`ctest --test-dir build/sentwin -C Debug --output-on-failure --timeout 120`，
  筛选表达式为 `^SenTwin(Hierarchy|Inspector|.*Drawer|.*CommandStack|GameObjectPropertyCommand|TransformInspectorCommand|.*PlayMode|EditorProjectLifecycle|SceneRestoreTransaction).*Tests$`。
- 工作区从本轮开始的 1043 项状态变为 1044 项：新增本文；本轮代码编辑限定于上述 5 个生产文件与 3 个现有测试文件。
  既有的大量工作区变更全部保留，未暂存、提交或清理。

## 人工验收与限制

本轮没有自动操作用户项目或真实编辑器，也没有验证用户的具体 Project/Scene。
没有发现 Release 特有分支，未将 Debug 成功描述为 Release 已更新或桌面视觉已验收。
自动恢复可编辑测试使用受控 Scope/acceptance 转换，实际 Play/Stop、异步加载及项目切换的组合仍需人工验证。

请使用本轮构建的 Debug SenTwinEditor，测试：

1. 选中普通对象静置，Console 不持续增加改名警告；只读 ModelNode 不出现 owner 改名权限。
2. Inspector 连续输入名称，Enter/点击外部提交；Undo/Redo 同步名称框；Escape 恢复，无变化不新增历史。
3. Inspector 与 Hierarchy 来回改名，折叠/隐藏 Inspector、切换选择，每次完成只形成一次历史。
4. Play 时不能修改持久名称，Stop 后再次改名；切 Scene/Project 后再改名，不出现旧名称恢复到新对象。

若真操作仍被拒绝，请提供新诊断中的 target/current/expected/edit/accepting 状态和触发步骤；无需提供输入名称。

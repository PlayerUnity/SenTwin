# EditorLayer 职责审计与拆分依据

审计与接口设计日期：2026-10-21。范围是当前工作区，不是 HEAD 的历史版本。
首次审计新增本文档；第二轮第 7 节设计接口；第三轮第 8 节提取无状态叶子；第四轮第 9 节
实施 Project Diagnostics 单一面板试点；第五轮第 10 节审查并清理试点冗余；第六轮第 11 节重新建立
Hierarchy 主体拆分基线、构建实测与状态迁移边界；第 12 节落地 Controller，第 13 节落地完整 Panel。
Scene、Renderer、Asset、Undo/Redo、Play 的权威来源
和业务行为不变；不据此声明性能或构建耗时改善。
文中代码定位为审计时的物理行号；后续迁移应以函数名重新定位。

## 1. 约束、工作区与实测规模

已读取根 `AGENTS.md`、`docs/asset-naming.md`，以及 `docs/architecture.md` 的总体分层、
Editor/ProjectContext、Hierarchy、Preview、命令/事务/Revision/Scope、Prefab、Play 和 Runtime UI 边界。
资产命名继续遵循规范；拆分不是更改资产格式、UUID 或产品 API 的理由。

开始时工作区已有大量修改：CMake/部署、工业模型导入/缓存、FrameDiagnostics、Renderer、
ProjectPanel 与相关测试/报告。没有撤回、格式化或覆盖这些修改。特别是 `EditorLayer.cpp`
已有五行新增：FrameDiagnostics include、HierarchyPrepare Scope、结束 Prepare、HierarchyDraw Scope、
结束 Draw；本审计保留这些计时边界。`EditorLayer.h` 与 `EditorUIEditorPanel.cpp` 开始时没有 Git 修改。
上一轮工业模型最终验收是另一个未结束任务，其测试失败和未执行 UI 项不属于本次拆分审计结论。

统计口径：按当前文件实际物理行（含注释/空行），include 按 `^#include`，包含平台条件分支，
不是预处理后的传递依赖数；函数按定义计数，重载分别计算，不计 lambda/隐式特殊成员。

| 文件（均位于 src/editor） | 物理行 | 直接 include | 当前角色 |
| --- | ---: | ---: | --- |
| EditorLayer.cpp | 9976 | 67 | 232 个类外成员定义（含构造函数），另有 10 个匿名命名空间辅助函数 |
| EditorLayer.h | 978 | 72 | 234 个类外实现声明、25 个内联成员定义，共 259 个显式成员签名（含构造函数） |
| EditorUIEditorPanel.cpp | 735 | 15 | `draw_ui_editor`、`cancel_ui_editor_drag` 两个 EditorLayer 成员实现 |
| EditorProjectPanel.cpp / .h | 3430 / 368 | 40 / 33 | 已独立的有状态面板与项目任务控制 |
| BuildSettingsPanel.cpp / .h | 138 / 11 | 6 / 3 | 自由绘制函数与请求枚举 |
| EditorBackgroundTasksPanel.cpp / .h | 224 / 33 | 6 / 4 | 任务值视图与回调展示 |
| EditorConsole.cpp / .h | 384 / 59 | 9 / 6 | ConsoleModel 和有状态 Console |
| EditorIconAtlas.h | 62 | 6 | inline 图集状态、类型映射与 draw helper |

EditorLayer 的两个实现文件合计 **10711 行、234 个类外成员定义**；去掉三个 const/non-const
重载的重复名字后是 231 个不同名字。cpp 与 h 有 5 个相同 include，合并去重后 134 个
include 名称，不能把 67+72 当作独立依赖数量。头文件继承 **16 个接口**：14 个编辑命令
resolver，加 `IRuntimeMutation`、`IRuntimeInputProvider`。这部分是执行桥，不只是窗口 UI。
没有显式自定义析构函数；资源收尾依赖显式生命周期入口及成员对象的析构。

最大的成员函数（从签名到闭括号，不含前置返回类型行）：

| 函数 | cpp 行区间 | 行数 |
| --- | --- | ---: |
| draw_hierarchy | 4879–5414 | 536 |
| draw_inspector | 7690–8111 | 422 |
| draw_script_component | 7331–7545 | 215 |
| draw_project | 8680–8888 | 209 |
| draw_viewport | 3917–4108 | 192 |
| draw_physics_debug_overlay | 8419–8605 | 187 |
| draw_game_object_node | 4618–4800 | 183 |
| enter_play_mode | 3578–3759 | 182 |
| draw_input_actions_editor | 9039–9212 | 174 |
| update_play_runtime | 2506–2673 | 168 |

## 2. 实际宿主关系与帧时序

`VulkanRenderer` 持有 `ImGuiLayer`，后者以值成员持有 `EditorLayer`（ImGuiLayer.h:144）。
ImGuiLayer 负责 ImGui/Vulkan 纹理注册、会话保存和调用转发，不应迁进普通 Panel。
`ImGuiLayer::draw` 的调用点在 ImGuiLayer.cpp:460；Runtime Tick 经
`VulkanRenderer.cpp:4441` → ImGuiLayer.h:54 → `update_play_runtime`，不在每个 View 各执行一次。
恢复通知经 `take_scene_restore_notification` → Renderer.cpp:1194 消费。

`EditorLayer::draw`（2411）当前顺序是：

1. 设置 Project 拖放 Scope；pump Player Build、Input Action、Preview。
2. deferred Play Restore；历史诊断；同步 Project Lifecycle；pump Scene load。
3. 再发布 Scope；reconcile 唯一 EditSession；输入路由、快捷键、脚本刷新。
4. 菜单/Scene 对话框/Dock/Toolbar → UI Editor → Scene → Game。
5. 再次输入路由 → Hierarchy → Inspector → Project → **commit 模型实例 Drop**。
6. Input Actions、Build Settings → Preview GPU ready 消费（上限 64）→ Console/Diagnostics。
7. 更新任务历史、画 Tasks 和底部脚本状态；通过回调打开 Console/源码。

以上是观察到的时序，不是建议的新调度器。`draw_*` 并非无副作用：Hierarchy 尾部执行命令，
Project 消费事件并修改 Scene，Inspector 维护事务，Toolbar 直接请求 Play/Pause/Step。
迁移时不得因命名含 draw 就提前执行、延后提交或在隐藏面板时停止 pump。

## 3. 已存在的拆分方式

| 模块与证据 | 已有模式及边界 | 应复用的部分 / 不能误认的部分 |
| --- | --- | --- |
| BuildSettingsPanel.cpp:10；EditorLayer.cpp:3120 | `draw_build_settings_panel` 返回 `BuildSettingsPanelRequest`；修改传入 WindowModel/output/open，宿主处理 AddOpenScene/Reload/Build/Run/Cancel | 适合 UI 请求与执行分离；它会改 Model（列表设置可保存），并非纯函数/完全只读 |
| BuildSettingsBuildController.cpp；EditorLayer.cpp:2981、3104 | Controller 持有真实 PlayerBuildService、Generation、cancel/run_after_build；宿主构造快照和启动进程 | 复用已有 Controller，不建立第二套 Build Job/Generation |
| EditorBackgroundTasksPanel.h:12、cpp:26 | tasks/metrics/feedback 值视图，Cancel/Locate/OpenLog 回调；没有成员业务状态 | 可作无业务所有权绘制范式；ImGui/剪贴板仍有 UI 副作用，不是纯计算 |
| EditorConsole.cpp:105、152；EditorLayer.cpp:9214 | ConsoleModel 有容量/过滤/折叠；Console 自持搜索/选择/滚动状态，消费日志并通过回调定位 | 复用 Console，不把日志缓冲搬回宿主；不是无状态绘制 |
| EditorProjectPanel.cpp:171、271、391 | 持有目录缓存、选择、导入/删除/文件操作、脚本服务接入、事件队列、Preview callbacks；隐藏前仍 poll/process | 是 UI+操作控制的混合模块，不能照搬成全局 EditorController |
| EditorIconAtlas.h:9、34、43；ImGuiLayer.cpp:142、230 | inline `texture`/entries，ComponentType 映射、绘制；ImGuiLayer 创建/注册/注销图集 | 普通 widget 只消费图集；图集是共享有生命周期资源，不是每个面板可复制的状态 |
| EditorUIEditorPanel.cpp:17、27 | 已将两个成员函数分到独立 TU，状态仍在 EditorLayer.h:918–955 | 可作低风险机械分文件先例，但不能声称已经完成封装或头文件减耦 |

## 4. 逐项职责清单

下列“目标模块”均为建议，不表示这些新类已经存在。位置默认 `src/editor/EditorLayer.cpp`；
H 表示 `EditorLayer.h`。每项分别列明状态、数据/修改、依赖、生命周期、类别及风险。

### 4.1 编辑器宿主与帧调度

- 函数：构造（421）、`set_contexts`（455）、`set_scene`（551）、`draw`（2411）、
  `set_input_backend`（2128）、`set_asset_load_progress`（2329）、`set_runtime_background_tasks`（2338）、
  `set_status_metrics`（2343）、`setup_default_dock_layout`（3329）、`draw_dockspace`（3350）。
- 状态：H:648–680 的借用 `scene_`、context 值、panel/model、Tasks/history/metrics/open；
  H:917 的 dock 标记。`scene_` 并不是 EditorLayer 拥有的第二份 Scene。
- 读/写：读取外部运行指标、Lifecycle、命令状态；安排 pump/绘制、重置跨项目状态、写面板观察状态。
- 直接依赖：ImGuiLayer、Scene、EditorProjectLifecycle、InputRouter、各 Panel、FrameDiagnostics。
- 生命周期：Project/Scene 绑定与关闭必须协调 Runtime、Physics、Preview、Input、命令、Session；有异步结果消费。
- 类别：**宿主协调**，不是“抽一个所有服务都放进去的 PanelContext”。已有可复用 ImGuiLayer 和各 controller。
- 目标：保留精简 EditorLayer 作为 Composition Root；先留调用顺序/生命周期桥。风险最高，不能第一批整体搬走。

### 4.2 菜单和主工具栏

- 函数：`draw_main_menu_bar`（3164）、`draw_toolbar`（3386）、`draw_scene_transform_toolbar`（4110）；
  `process_scene_shortcuts`（2923）是输入控制，不应随菜单视觉一起搬。
- 状态：scene_document_/Revision、play_mode_active_/paused_、窗口开关、asset_load_*，以及 Gizmo/网格/Snap 状态（H:695–754、975–977）。
- 读/写：菜单直调 New/Open/Save/Undo；Toolbar 直调 Enter/Stop，Pause/Resume 会清 UI 事件并复位 fixed clock；Step 写 runtime_step_requested_。
- 依赖：Theme/I18n、CommandStack、PlayModeController、Scene、PhysicsBridge、ProjectPanel/BuildWindowModel。
- 生命周期：本体不启动工作线程，但触发保存、退出和 Play 等生命周期操作；禁止把旧闭包存到新项目。
- 类别：展示 + **操作控制混合**。已有 BuildSettings 的 request 返回模式、icons/Theme 可复用。
- 目标：EditorMenuBar/EditorMainToolbar 接收值视图并返回动作，宿主仍执行原入口。风险中；第一批只提取按钮绘制，不提取 Play 转换。

### 4.3 Scene / Game View 与输入

- 函数：`draw_viewport`（3917）、`draw_game_view`（4317）、`refresh_input_routing`（2257）、
  `capture_runtime_input`（4376）、`set_scene_camera_matrices`（2322）、texture setters（2120/2124）；
  bounds/focus（4237/4250/4283）、Picking（8295）、Gizmo（8113/8269）、物理 overlay（8419）、view gizmo（8608）。
- 状态：H:651–656、695–754 的 texture IDs/实际图片 Rect/请求尺寸/矩阵、focus/capture/轮速/Snap；
  H:709–736 的 InputRuntime、UI pointer/keyboard/layout、generation 与统计；H:848–855 Gizmo Before/操作标记。
- 读/写：图片显示尺寸与下一帧 RT 请求不同；Scene 相机请求输出给宿主；Picking 改唯一 Selection；
  Gizmo 通过 EditSession 预览/提交 Transform。Game 输入转换到实际图片 Rect，发布带身份的输入值。
- 依赖：ViewportImageLayout、SceneViewPresentation、ScenePickingPolicy、ImGuizmo、IPlatformInputBackend、
  InputRouter/ActionRuntime、RuntimeUI events、Scene/Bounds/Physics。此处没有 Vulkan CommandBuffer 所有权。
- 生命周期：隐藏/失焦释放鼠标 capture；Scene/Play/Project 切换要清输入、Pointer 状态和旧快照；RT 由 ImGuiLayer/Renderer 管。
- 类别：面板 UI 状态 + 输入/编辑控制。已有 EditorCamera、fit_viewport_image、InputRouter、PickingPolicy 应复用。
- 目标：SceneViewportPanel/GameViewportPanel 与输入/交互 controller 分开；不得把借用纹理变成新 GPU owner。
  风险高：尺寸、Picking、capture 与本帧/下帧路由顺序必须一起验证。

### 4.4 Hierarchy

- 函数：拖动/Reveal（715/740/781）、权限/删除请求（810/819）、rename（4505）、append rows（4522/4543）、
  row draw（4564/4618）、filter（4802/4873）、`draw_hierarchy`（4879）、copy/paste（5416/5442）；
  create/menu（9522/9579/9630）、duplicate/delete（9647–9679 前）。
- 状态：H:856–917 的搜索/筛选集合、展开/源节点索引、选择锚点、范围行序、滚动/Reveal、拖动/延迟展开、
  剪贴板快照与 Scope、延迟命令/Prefab 请求、统计。HierarchyFlatRow 仅含 ID/index/depth/节点类型（H:231）。
- 读/写：读取 GameObject 树和 ModelInstance 源树；更新观察状态/唯一 Selection；尾部提交单/批量 Reparent、
  Delete、Duplicate/Paste 和 Prefab 保存。**完整展开行用于范围选择，clipper 只限制实际绘制**。
- 依赖：HierarchyPresentation/Interaction/Filter、ObjectDrag/ReparentDropPolicy/DragAssist、BatchReparent/
  HierarchyCommandGroup、CommandStack、Scene、EditorSelection、Project Model Drop。
- 生命周期：Scope/Scene generation、源节点身份、失焦/Escape、删除、加载完成、Play 恢复均需校验；自身不负责模型异步加载。
- 类别：面板 UI 状态 + 操作控制，不是纯树 widget。现有策略与命令已拆，不应重建第二套选择/对象树。
- 目标：HierarchyPanelState + 行绘制/请求；提交入口先留宿主。风险高，保留 Prepare/Draw 诊断位置；
  当前每帧调用 filter/append 构建行，不能因已有 clipper 就声称已经事件式缓存，本轮不改性能算法。

### 4.5 Inspector 与 Component Drawer

- 函数：header（5481/5540）、Add popup（5631）、提交（5724）、name/Transform（5739–6088 前）、
  model/mesh（6088/6247）、camera/light/collider（6413/6450/6536）、UI drawers（6604–6954 前）、
  Rigidbody（6954）、property session（7039）、script（7144–7547 前）、asset preview（7547/7553）、`draw_inspector`（7690）。
- 状态：H:687–694 Preview 绑定/选中版本/相机；H:798–832 各 Before/输入 buffer/单组件请求、
  ScriptInspectorManifest 项目/编译 generation、6 个 picker。事务别名全部引用同一个 edit_session_。
- 读/写：Scene 对象/组件只临时解析；普通组件通过 property/reference/structure commands；
  Project Material 分支保存资产并同步 Scene（`sync_selected_material_to_scene`，9423），不等同 Scene Undo；
  imported ModelNode 分支只读，不可误用其 owner 执行删除/改名。
- 依赖：ComponentPropertyRegistry/DescriptorRegistry、InspectorComponentMenu/EditorInspectorModel、
  各 Component、EditorPicker、AssetReferenceDropRouting、ScriptInspectorModel/ProjectPanel、Preview service。
- 生命周期：开始/结束/取消连续编辑；组件消失与选择切换清 picker；脚本编译版本刷新、Preview 可见性/隐藏取消。
- 类别：面板状态 + 操作控制；Drawer 不是单纯 `Component&` 绘制，里面有清除引用/发命令/异步请求。
- 目标：先拆无业务展示 helper，再建立 InspectorPanelState、窄 EditActions 接口，逐 Component 搬迁。
  高风险：不能复制 EditSession、在新 Drawer 缓存 Component*，或把 asset material 编辑混入 Scene command。

### 4.6 Project 集成

- 函数：`draw_project`（8680）、`assign_material_to_object`（9227）、`assign_model_to_object`（9275）、
  model Drop accept/位置/commit（9309/9333/9357）；`draw_console`（9214）也使用 Project 定位/源码回调。
- 状态：H:680 project_panel_、H:956–966 pending_model_drop_/PendingModelAssetDrop 值载荷；
  H:878–881 Prefab link 请求。Project 文件 UI/Job 自身状态已在 EditorProjectPanel，别再复制。
- 读/写：消费 processed asset events、Prefab creation results、删除模型 UUID；更新 Input 资产、Missing Script、
  Prefab Sync、Preview registry、BuildSettings 失效、Scene 文档路径；删除资产后 detach Scene 实例，刷新材质/重试 Missing Model。
- 依赖：ProjectAssetEventQueue、PersistentArtifactRegistry、Scene/AssetManager、PrefabSourceLinkService/
  PrefabInstanceSyncService、Preview registry、InputActionsEditorModel、ModelAssetDropRegistry。
- 生命周期：导入/删除/移动/Reimport 的异步结果在现有 Panel 内推进，集成层负责影响 Scene 的主线程部分。
- 类别：**宿主集成/操作控制**。已有 Panel 是真实边界，不要把 draw_project 整体叫 ProjectPanel 绘制代码。
- 目标：ProjectSceneIntegration（值事件/请求消费）与 ProjectPanel UI 分开；Model Drop 仍创建实例，
  Inspector model Drop 仍替换引用。风险高，必须保留 Artifact UUID 与 Source UUID 的区分。

### 4.7 Play Mode、Runtime Behavior 与 Physics

- 函数：preflight（3480）、finish edits（3549）、session snapshot（3556）、enter（3578）、stop（3761）、
  restore selection（3801）、deferred restore（3823）、notification（3911）、tick（2506）、runtime `apply`（1177）。
- 状态：H:755–778 的 Controller、flags、RuntimeBehaviorRegistry/World、PhysicsRuntimeSession/Bridge、
  FixedStepClock、Step 请求、PlayIdentityModel、Snapshot、RestoreNotification；输入状态也跨此边界。
- 读/写：核对当前脚本/资源/编辑事务；捕获 Authoring/Editor 快照、冻结命令、启动 Runtime；Tick 驱动
  Behavior/UI/Physics；Stop 推进 epoch 后在安全帧用 SceneRestoreTransaction 恢复，发布 Renderer 通知。
- 依赖：现有 EditorPlayModeController（纯状态机，不拥有 Scene）、PlayEnterPreflight、SceneRestoreTransaction、
  RuntimeBehaviorWorld/CSharpScriptRuntime、SceneRuntimeMutation、PhysicsSceneBridge、Project script service。
- 生命周期：最高等级；恢复失败保留当前 Scene，不能改成先 clear；Pause 不冻结资源任务/退休。
- 类别：操作控制 + 宿主协调。目标可为 EditorPlaySessionCoordinator，**复用现有 Controller**。
  最后迁移，不新建第二套 Play 状态机，不让 UI Toolbar 持有 Runtime World。

### 4.8 Prefab

- 函数：resolver restore/remove/apply（1847–1901）、instantiate（9399）、save/create（9456/9489）、
  Inspector 中 Revert/Unpack、Project 中源关联与 Sync（8680）。
- 状态：hierarchy_save_prefab_request_、pending_prefab_source_links_（H:878–881）、command scope/selection；
  Prefab baseline/实例映射由现有 Scene/Command 数据所有，不应挪进面板。
- 读/写：按稳定 ID 捕获子树；Project 发布文件后等待 Registry 事件，再关联源对象并记 external mutation；
  实例化/Revert/Unpack 走命令。磁盘发布不是 Scene Undo。
- 依赖：PrefabCreationService（经 ProjectPanel）、PrefabAssetSerializer、PrefabSourceLinkService、
  PrefabOverrideService/InstanceSyncService、InstantiatePrefabCommand/PrefabInstanceCommand。
- 生命周期：跨帧发布结果和旧 Scope 验证；文件成功不保证源关联成功，现有代码保留文件并报告。
- 类别：操作控制/集成。目标 EditorPrefabActions，不重做序列化/实例系统。风险高，不能合并文件事务与 Scene 历史。

### 4.9 Scene 文档与项目生命周期

- 函数：set contexts/scene（455/551）、session restore/capture（623/652）、fingerprint/savepoint/
  external mutation（2675/2736/2743）、remember/modified/path events（2763–2816 前）、
  request close/begin close（2816/2840）、new/open/save/dialogs（9679–9976）。
- 状态：H:833–847 Scope/SceneLoadRequestState/PendingSceneLoadValidation/借用 Lifecycle*；
  H:967–974 Document/Revision、待操作路径、未保存弹窗、close flag。
- 读/写：保存点/dirty、文件路径、Session 最近 Scene；New/Open/Save As 更新身份并清历史；
  删除或移动 Scene 文件只按现有文档规则处理，不能用路径代替稳定 Scene 身份。
- 依赖：EditorSceneDocumentState、SceneRevisionState、EditorSceneSession、EditorProjectLifecycle、
  Scene::validate_scene_file/load_from_file、原生文件对话框。
- 生命周期：open_scene 起 detached 验证线程，仅捕获 shared Pending 值；pump_scene_load_request（9926）
  校验 request generation、ProjectUuid、operation token/Loaded 后主线程真正加载。
- 类别：文档操作控制 + 宿主协调。目标 EditorSceneDocumentController；全局 Project Lifecycle 仍是唯一状态机。
  最高风险：验证线程不等于整个 Scene load 已异步，移动 future/shared 状态不能改变销毁/等待语义。

### 4.10 Build Settings

- 函数：`start_player_build`（2981）、launch（3079）、pump（3104）、draw wrapper（3120）。
- 状态：H:665–668 open、WindowModel、BuildController、output buffer。
- 读/写：复制 Asset/Artifact/script/settings/context 快照，组装正式安装目录 runtime files；
  完成后按 run_requested 启动 Player。Add Open Scene 必要时增量注册，不全盘扫描。
- 依赖：已有 BuildSettingsPanel/WindowModel/BuildController、PlayerBuildService、Project/RuntimeContext、
  Windows CreateProcessW；不从工作目录猜 runtime。
- 生命周期：controller 的 generation/poll/cancel/project_closed 保证旧项目结果不运行；工作线程校验发布。
- 类别：Panel 已拆；剩余是构建请求适配 + 宿主操作。目标 EditorPlayerBuildActions，复用 Controller。
  风险中高，先别把 launch/项目 generation 跟纯窗口绘制一起挪。

### 4.11 选择、命令与连续编辑事务

- 函数：selected_* / select（667–715）、scope/context/reset（833–989 前）、edit reconcile/preview（989–1154 前）、
  resolver 写入/校验（1154–2056 前）、undo/redo/validate selection（2070–2120 前）；
  Inspector name/Transform/property/script session 与 Gizmo commit 也属于同一编辑流程。
- 状态：H:780–832 selection_、command_stack_、唯一 edit_session_、四个引用别名、Before 值/对象 ID；
  H:833–834 scope，scene_revision_（968）。别名不是四套事务。
- 读/写：按 ID 每次解析目标，经 Scene API 修改组件/结构；CommandStack 控制一次 Undo、合并、结果分类；
  Preview 不推进保存 Revision，Commit/Undo/Redo 更新相应 StateId。
- 依赖：14 个 resolver 接口、EditorCommandStack/Context/EditSession、ComponentPropertyRegistry、
  Scene mutation/snapshot、EditorSelection、资源引用命令。Runtime apply 经 SceneRuntimeMutation，不走 Authoring Undo。
- 生命周期：对象/组件/Scope 失效、文本编辑、选择切换、弹窗、Play、关闭必须结束/取消同一会话。
- 类别：操作控制/执行适配。目标 EditorCommandTargetAdapter 与单一 AuthoringEditContext，
  不新建 CommandStack/Selection；最高风险，不用全局 ServiceLocator 或长期裸对象引用简化接口。

### 4.12 弹窗、资源选择器、图标与公共展示

- 函数：匿名 helpers（81–418）、`open_asset_picker`（5600）、`draw_add_component_popup`（5631）、
  `draw_missing_asset_warning`（6387）、new/unsaved dialogs（9679/9762）、Inspector picker reset（5593）。
- 状态：H:826–832 组件 popup/search/pickers；H:969–973 Scene modal；图集状态实际在 EditorIconAtlas，不在 Layer。
- 读/写：picker 用稳定 id/label/detail 值列表，确认后宿主重校验并发命令；原生 dialog 返回路径，
  不等于已保存文件。icon helper 画 ImGui 元素/tooltip，`rotation_quat_from_matrix` 和 ray/AABB 是计算。
- 依赖：现有 EditorPicker/PickerModel/fit_editor_popup、Theme/I18n、IconAtlas、Windows commdlg、Core Utf8Path。
- 生命周期：picker scope 校验/取消，modal 输入路由；图集注册/释放保留 ImGuiLayer。
- 类别：纯计算、无业务状态绘制、面板 UI 状态、操作控制四类并存。
- 目标：EditorWidgets/EditorSelectionMath/EditorFileDialogs（建议名称）；低至中风险，
  第一批仅搬无宿主状态 helper，保持 ImGui ID、epsilon、UTF-8、路径/文件名处理原样。

### 4.13 异步任务与结果提交

- 函数：Input request/pump（2177/2217）、Preview bind/sync（2360/2378）、Build pump（3104）、
  background_tasks（3273）、Project draw/events（8680）、Scene validation/pump（9891/9926）。
- 状态：H:659–662 tasks/history、681–694 Preview、720–728 shared loader+future 列表、
  835–846 Scene pending（atomic ready+mutex）、PlayerController、ProjectPanel 自有 jobs。
- 读/写：工作线程产生值结果；主线程只在当前 Project/asset/request 身份匹配后发布；
  Preview take_ready_for_gpu 交已有 GPU consumer，不自行销毁 GPU 资源。
- 依赖：InputActionAssetLoadService、AssetPreviewApplicationSession/Service、BuildController、ProjectPanel jobs、Lifecycle。
- 生命周期：Input future 持有 loader shared_ptr；invalidate_project 后旧结果拒绝；Scene detached worker
  不持有 this。Preview close 与 GPU consumer、脚本服务释放/Panel detach 的先后顺序均有实际责任。
- 类别：宿主协调/提交控制，不是“把后台线程统一挪到 Tasks 窗口”。Tasks Panel 仅展示。
- 目标：各领域原有 controller 保持所有权，EditorLayer 统一安全点调用；后期才抽各领域 ResultPump。
  风险高，不能把 future 移到临时 UI 对象导致意外阻塞析构，也不能以隐藏窗口停止取消/结果回收。

### 4.14 额外已存在职责：UI Editor、Input Actions、Project Diagnostics

- UI Editor：EditorUIEditorPanel.cpp:17/27，状态 H:918–955。多 Canvas workspace、预览/字体、缩放/
  拖动/resize/nudge、创建菜单/命令、Session 观察状态；依赖 UIEditorViewport/Preview/Fonts、Runtime UI
  layout/visual snapshot、EditSession。字体/Preview 有异步与关闭责任。类别是面板状态+控制；
  目标 UIEditorPanel，但现有拆 TU 不算解耦，不能复制其 edit_session_。
- Input Actions：9027/9039，状态 H:664、669–678。读取 Project 选择、编辑/保存 .input、dirty 关闭确认、
  项目移动/删除通知；依赖已有 InputActionsEditorModel。类别为资产编辑控制+UI；
  目标 InputActionsEditorPanel，风险中，必须保留 ProjectPanel file mutation guard 的构造回调。
- Project Diagnostics：8890，状态 H:663、679 和 Physics debug flags。读取 Registry 健康与数量，
  同时可请求 rebuild、确认后 clean cache、打开目录。不是纯只读面板；
  目标 DiagnosticsPanel 返回动作请求，实际文件操作留既有 ProjectPanel。风险中。

## 5. 风险排序与迁移批次（仅建议）

本节保留首次审计的由低到高风险排序；第 7 节进一步确定 Panel/Controller 接口与首个可见试点。
叶子 helper 提取与面板试点是两种不同粒度，不要求先将所有 helper 搬走才做试点。

| 顺序 | 可迁移内容 | 必须留在原位置/验证门槛 | 风险 |
| --- | --- | --- | --- |
| 1 | 匿名 helper 中的 `EditorIcon`/`draw_icon_button`、`main_toolbar_height`；MissingAssetWarning；独立计算 helper（逐个） | 保持 ImGui ID/style 栈、图集 fallback、数值边界；图集 init/shutdown、命令、picker/Scene/Play 不动 | 低 |
| 2 | 菜单/工具栏/Diagnostics 的呈现与 Input Actions 窗口呈现，显式 UI state + 返回请求 | 原执行入口、输入所有权、dirty 确认、Pause/Step 操作仍由宿主执行；先写请求映射测试 | 中 |
| 3 | Hierarchy 行/面板观察状态、Inspector 分组件绘制、UIEditorPanel 状态 | 唯一 Selection/EditSession/命令 resolver 留宿主；每迁一块执行输入路由、跨 clipper 范围、取消/一次 Undo/Scene 切换回归 | 中高 |
| 4 | Scene/Game 交互控制、Picking/Gizmo、Preview/Input/Build 适配与 ProjectSceneIntegration | 不改 GPU 所有权/RT，保留 Scope/Generation、提交时序、隐藏窗口 pump/取消；需要真实双视口和关闭检查 | 高 |
| 5 | SceneDocumentController、PrefabActions、CommandTargetAdapter | 保留 Scene 原子 API、Revision、保存点/历史、文件事务与 Scene mutation 分界；逐路径迁移，不能一刀搬 16 个接口 | 很高 |
| 6 | PlaySessionCoordinator 与最后的 lifecycle 编排收敛 | 唯一 Project Lifecycle/Play Controller 不替换；Snapshot/epoch/RestoreFailed、Runtime Tick、关闭顺序均须真实验收 | 最高 |

**第一批仅适合提取不依赖 EditorLayer 实例状态的展示/计算叶子代码。** `draw_hierarchy`、
`draw_inspector`、`draw_project`、Toolbar 的 Play 控制、set_scene/set_contexts/begin_project_close、
Scene 异步提交、Command resolver、Prefab、完整 Picker 构造均不在第一批。
即便先机械拆成 `EditorLayerHierarchy.cpp` 等文件，也只能称 TU 拆分，不等于可独立测试的 Panel；
它可能缩小单 TU，但头文件仍为 978 行、仍拉入 72 个 include，不能承诺构建时间下降。
当前 CMakeLists.txt:887 对 EditorLayer.cpp 单独启用 `/bigobj`；以后分 TU 要复查构建设置，
本轮未修改该配置。

## 6. 不可破坏的迁移边界与后续验收依据

- 一个 Scene 所有权、一个 EditorSelection、一个 CommandStack、一个 EditSession、一个 Project Lifecycle。
- Panel 长期状态只存稳定 ID、值、必要版本；不要新增 Scene/GameObject/Component/ModelInstance 裸指针缓存。
  现有宿主 scene_/lifecycle_/input_backend_ 是借用端口，不代表允许每个新 Panel 再各自持有对象树。
- 不改 Draw/LOD/Hi-Z/资源退休，不跨 Pass 推断绑定；Preview GPU 生命周期仍沿已有 bridge。
- 保留 Project UUID、Scene identity/generation、Runtime epoch/Play session、Asset/Request/Artifact generation 的职责区别。
- 保留 Scope reset、transaction cancel、Script service release 后 Panel detach、Preview close、Session capture 的先后关系。
- 第一批后应跑相关 widget/math 测试及 Debug 编译；后续按边界复用已有 HierarchyInteraction/Presentation、
  EditorSelection、Picker、InspectorModel、CommandStack/Transaction、Reparent、SceneManagement、
  PlayModeController/Preflight、ProjectLifecycle、PreviewSession、BuildSettingsBuildController 等测试。
  这些是后续迁移门槛，不是本轮已执行的新测试结果；UI/拖动/关闭必须另做真实验收。

首次审计及本轮设计均没有构建或启动编辑器；不以此前构建/CTest 结果证明将来的拆分安全。
下一步实施范围以第 7 节试点为准；本轮到设计文档交付为止。

## 7. Panel + Controller 接口设计与实施计划

### 7.1 本轮范围与架构规则

本节是**拟议接口**，代码块不是已落地 API。本轮不新建 .h/.cpp、不修改 CMake、不搬迁函数。
当前类/方法是否存在，以第 3 节及完整定义索引为准。

| 角色 | 允许承担 | 不应承担 |
| --- | --- | --- |
| Panel | ImGui 绘制；搜索/展开/滚动/弹窗等展示状态；产生类型安全意图 | 直接写 Scene/组件、执行 CommandStack、发布 Asset Job、持有对象树或 GPU 资源 |
| Controller（逻辑角色，不要求新类） | 校验操作目标/权限/Scope；调用已有命令/服务；消费并解释领域结果 | 复制 Scene、Selection、Dirty、Undo、Play 状态机；接管 Renderer/Vulkan 所有权 |
| EditorLayer | 组装小型视图、每帧顺序、安全提交点、生命周期和跨模块协调 | 继续堆所有面板控件；暴露私有成员作为公共万能 Context |
| 现有权威模块 | Scene、EditorSelection、EditorCommandStack/EditSession、SceneRevisionState、ProjectLifecycle、PlayModeController 等保持唯一来源 | 为了 UI 便捷复制另一份可修改状态或独立版本计数 |

Controller 只有在存在实际领域协调时才成立。`EditorProjectPanel`、
`BuildSettingsBuildController`、`InputActionsEditorModel`、已有 Command/Service 直接复用。
简单按钮由 EditorLayer 的局部 switch 路由即可，不创建 `FooController::forward_to_bar()`。
当前 EditorProjectPanel 是 UI/操作混合的遗留边界；先复用其操作入口，不再包一层新 ProjectPanel，
也不在首个试点顺带重构其内部任务所有权。

### 7.2 首个可见试点：Project Diagnostics

选择 `draw_project_diagnostics`（当前 8890–9025）而不是 Hierarchy/Inspector/Toolbar：

- 现有 Window 菜单可以打开，路径/数量/健康状态、Physics debug 开关和结果反馈均可直接验收。
- 没有 GameObject 选择/连续编辑事务、拖放、模型源节点、RT Resize 或 Vulkan 对象所有权。
- 只有一个 open 标志、结果文字和一个清理确认弹窗；读侧可转成小型值快照。
- 已有 `EditorProjectPanel::request_registry_rebuild`（297）和 `clean_project_cache`（302）、
  EditorLayer 的 `open_project_directory`（3310）可复用，不需要新增 DiagnosticsController。
- Registry 健康检查、Physics counters 聚合仍有依赖，不叫“完全无依赖”。当前 Rebuild/Clean 是同步
  调用，不能因方法名 request 就声称已有后台任务；试点不改成异步、不新增性能缓存、不扩大清理范围。

简短依赖关系（实线为调用；Panel 不反向持有宿主）：

```text
EditorLayer（生命周期/原 draw 顺序/小型快照）
  ├─ const DiagnosticsView ──> ProjectDiagnosticsPanel（展示状态）
  └─ <── DiagnosticsActions（值意图） ──┘
       ├─ PhysicsDebugChanged ──> 原宿主 debug flags（overlay 继续读取）
       ├─ Rebuild/Clean ───────> 现有 EditorProjectPanel 操作入口
       └─ OpenDirectory ──────> 原目录打开入口
                              ↓
                既有 Registry / 文件服务（所有权不变）
```

没有 `Panel -> EditorLayer*`、万能 services 指针、friend 或新建 Renderer。这里 Controller 职责由
已有 Project 操作入口承担；宿主保留生命周期校验与跨模块路由，不为了图上凑齐名称创建新类。

### 7.3 试点数据与接口草案

拟新增 `ProjectDiagnosticsPanel.h/.cpp`，公开头只依赖值类型/标准库，不 include EditorLayer、
Scene、GameObject、AssetManager、Registry、PhysicsWorld 或 Vulkan。类型放在 `sentwin::editor`。
这里的 Scope 是现有项目身份的**只读快照**，不是另一套生命周期 generation。

```cpp
struct DiagnosticsProjectScope {
    std::string project_uuid;
    std::uint64_t operation_token = 0; // 复制现有 ProjectLifecycle token
    bool operator==(const DiagnosticsProjectScope&) const = default;
};

struct DiagnosticsProjectInfo {
    std::string name, uuid;
    std::filesystem::path project_file, assets, library, logs, temp;
    std::filesystem::path project_settings, current_scene;
};

struct DiagnosticsRegistryInfo {
    bool asset_indices_valid = false;
    bool artifact_indices_valid = false;
    std::size_t assets = 0, artifacts = 0, persistent = 0, lifecycle_issues = 0;
    std::string asset_error, artifact_error;
}; // std::optional<...> 无值表示 no active Scene，不能伪造 Healthy

struct DiagnosticsPhysicsInfo {
    std::size_t bodies = 0, statics = 0, dynamics = 0, kinematics = 0;
    std::size_t sleeping = 0, contact_pairs = 0;
    std::uint64_t fixed_steps = 0, dropped_substeps = 0;
    double step_ms = 0;
}; // optional 无值表示未 Ready；不保存 PhysicsWorld*

struct PhysicsDebugOptions {
    bool draw = false, contacts = false, raycast = true;
}; // 单帧输入/修改意图，权威 flags 仍在原宿主

enum class DiagnosticsOperationKind {
    OpenProjectDirectory, OpenLogsDirectory, RebuildRegistry, CleanCache
};
struct DiagnosticsActions {
    DiagnosticsProjectScope scope;
    std::optional<PhysicsDebugOptions> physics_debug_changed;
    std::vector<DiagnosticsOperationKind> operations;
}; // 当次 draw 产生的有界集合，按原控件遍历顺序，消费后销毁

enum class DiagnosticsFeedbackStatus { Requested, Succeeded, Failed, Expired };
struct DiagnosticsOperationFeedback {
    DiagnosticsProjectScope scope;
    DiagnosticsOperationKind operation;
    DiagnosticsFeedbackStatus status;
    std::string message;
    std::uint64_t removed_bytes = 0;
    std::size_t removed_entries = 0;
};

struct ProjectDiagnosticsView {
    DiagnosticsProjectScope scope;
    DiagnosticsProjectInfo project;
    std::optional<DiagnosticsRegistryInfo> registry;
    std::optional<DiagnosticsPhysicsInfo> physics;
    PhysicsDebugOptions physics_debug;
    bool project_closing = false; // 本帧观察值，不是独立 lifecycle state
    std::optional<DiagnosticsOperationFeedback> feedback;
};

struct ProjectDiagnosticsHeader {
    DiagnosticsProjectScope scope;
    bool project_closing = false;
};
using DiagnosticsViewProvider = std::function<ProjectDiagnosticsView()>;

class ProjectDiagnosticsPanel {
public:
    void open();
    bool is_open() const;
    DiagnosticsActions draw(const ProjectDiagnosticsHeader& header,
                            const DiagnosticsViewProvider& visible_view);
    void reset_project();
private:
    bool open_ = false;
    std::optional<DiagnosticsProjectScope> clean_confirmation_scope_;
};
```

使用约定：

1. Panel 只在 `draw` 调用期间借用 Header 和 provider；不保留引用/string_view/span 或指向字段的地址。
   provider 产生的 View 为值，调用后释放。Panel 只复制清理确认所需的 Scope，不持久保存整份项目/Registry 数据。
2. `physics_debug` 是本帧读入值；在局部副本上画 checkbox，有变化才产生意图。宿主同帧应用到原 flags，
   下一帧从权威 flags 重建 View；没有 Panel 内另一份常驻 Physics/Play 状态。
3. 点击 Clean Cache 只打开确认。确认时 Scope 必须仍一致；取消不产生操作。切项目/关闭时
   `reset_project` 关闭确认、清失效反馈。UI 确认表示用户意图，**不替代**服务自身路径/生命周期检查。
4. Actions.scope 覆盖整个输出，含 Physics 变更；operations 只来自四个固定入口，不接受任意路径。
   保留原帧控件顺序，不建立长期队列；实现时设置小上限（四项），
   不把任意字符串当动作或以整数 opcode/type-erased payload 传参。
5. 宿主消费前再次比较当前 ProjectUuid/operation_token，并检查当前项目仍允许该操作；旧项目意图
   丢弃，不进入新项目。没有 Lifecycle 的 legacy 开发模式使用现有 context 重绑定时的
   `reset_project` 与本次 draw 同步消费，不伪造 token 或建立平行 generation。
6. Rebuild 和目录打开的现有 void 入口只可反馈 Requested（已调用），不能虚构 Succeeded/Completed；
   真实错误仍由现有入口报告。Clean 的 bool/error/bytes/entries 原样转为 Succeeded/Failed 反馈，
   不把失败当成功；成功删除零条目可以如实报告零，不据此编造清理收益。
7. 反馈值由宿主保存并按 Scope 清理，Panel 只绘制；不保留可执行回调或捕获旧项目的闭包。
   操作仍在原 Diagnostics 绘制调用之后、原宿主帧内执行，不改为下一帧排队。
   结果文字拟在下一次 draw 显示：这是明确的一帧展示延迟，实施时需验收；不改变文件/命令提交时点。
8. 不新增 Panel 自己的 Job、线程或轮询；原 Project jobs 在原 pump 点继续推进。若确认后的同步清理
   会卡 UI，应记录为现存独立问题，不在本次拆分里暗中改调度。

宿主只需要一个局部编排入口（可先保留原成员函数名），不新增 Controller：

```cpp
// EditorLayer::draw_project_diagnostics 的拟议流程，非现有实现：
if (!diagnostics_panel_.is_open()) return;
auto header = /* 只复制当前项目 Scope 与 closing */;
auto actions = diagnostics_panel_.draw(header, [this] {
    return /* 只在本次调用中读取项目、文档、Registry、Physics 并产生值快照 */;
});
// 同帧：逐项重新校验 Scope，再调用原 flags/ProjectPanel/目录入口。
// Clean/Rebuild 的实现仍在现有模块；不把 Scene 或 EditorLayer 传给 Panel。
```

Registry 校验保持原“窗口内容可见时才做”的行为。不能因为拆分，在 Panel::draw 前就组装全部 View，
导致折叠时也 validate_indices/遍历 Registry。采用 Header + 同步 provider，所有 Begin/End 由 Panel
内部配对，不向宿主暴露 ImGui 窗口会话或要求宿主配对 Begin/End。

### 7.4 试点接口收敛：可见性与有效期

`visible_view` 仅在 ImGui::Begin 返回内容可见时同步调用一次，Panel 不保存该 callable；
回调只负责读取/转换值，不能发命令、启动任务或修改 Scene。宿主可用栈上 lambda 借用当帧数据，
调用返回即失效；不需要新公共 Context 或公开私有字段。所有 ImGui Begin/End、折叠/open 状态
由 Panel 内部配对。View.scope 必须等于 Header.scope，不一致时不绘制旧项目内容或返回操作。
不添加预构造完整 View 的另一套重载，也不把 provider 存成 Panel 成员。

### 7.5 其他区域的边界合同

以下为后续接口方向，不新增对应类；每一块迁移前再写实际字段与测试，不一次创建整套空壳。

| 区域 | Panel 读取/持有 | 意图与操作承担方 | EditorLayer 仍负责 / 暂缓点 |
| --- | --- | --- | --- |
| Menu/Toolbar | document label、修改状态、可用动作/Play 状态的只读值；不常驻业务 flags | enum/variant 动作；调用原 Save/Undo/Play 入口，不建 MenuController | 主窗口布局、快捷键路由、Play 门禁与 Pause/Step 原序 |
| Hierarchy | ID/depth/type/status/可选父 ID 行值；搜索、展开、scroll、anchor、drag preview | variant 的 Select/Reveal/Rename/Create/Delete/Reparent；复用 HierarchyInteraction/DropPolicy 与命令 | 唯一 Selection/CommandStack、延迟提交、完整可见行范围、Scope 失效；不搬模型节点编辑 |
| Inspector/Drawer | 稳定对象/组件/属性 ID 与属性值；picker/search/折叠/输入 buffer | Begin/Preview/Commit/Cancel + ComponentPropertyValue/ScriptSnapshot/reference UUID；复用 EditSession/命令 | 唯一事务及 resolver；组件生命周期、Preview/Script 版本安全点；暂不新建每组件 Controller |
| Scene/Game | 实际图片 Rect/请求 extent/相机/只读 selection 值；hover/focus/观察工具状态 | Picking/Focus/Transform edit/input capture 意图；复用政策、相机、输入与命令 | RT 生命周期、同帧输入路由、Gizmo 事务、Renderer 消费；不持有 Vulkan owner |
| Project | 直接复用 EditorProjectPanel，不创建平行面板/选择模型 | 原文件/导入/删除/脚本/事件机制；后期仅提取跨 Scene 结果处理 | Source UUID/Artifact UUID 转换、Prefab/Scene/Input/Preview 事件传播的安全顺序 |
| Build Settings | 继续复用现有 Panel；未来以只读 BuildSceneRow/进度与 output UI state 代替直接写 WindowModel | 复用 BuildSettingsBuildController；Scene列表 Edit/Build/Run/Cancel 类型请求交原 WindowModel/服务 | 打包输入快照、安装路径和跨项目运行门控；本轮不改当前自动保存设置行为 |
| Tasks/Console | 保留现有面板/历史模型；借用 task/diagnostic 值仅在 draw 内有效 | 既有 Cancel/Locate/OpenSource callbacks；不新增 TasksController/ConsoleController | 汇总、生命周期、真实错误来源与跨模块定位；不让 Panel 执行文件服务 |
| Input Actions/UI Editor | 已有 Model/Viewport/Preview 继续复用，Panel 只持展示/手势状态 | 资产保存交已有 Model；UI 编辑复用同一命令/EditSession | 文本输入隔离、dirty 关闭确认、字体/预览异步及项目切换；本轮不迁移 |
| Scene/Prefab/Play | Panel 只呈现当前值/确认，不能成为状态机 | 复用 Document/Revision、Prefab services、PlayModeController/Preflight/RestoreTransaction | 身份、快照、异步提交与 Shutdown 收尾最后处理，不新建并行流程 |

操作类型应按领域拆分，例如 `std::variant<SelectObjects, RenameObject, ReparentObjects>`，
不要定义覆盖所有面板的万能 EditorAction 字符串总线。对象操作使用已有 `EditorCommandScope`
和 GameObjectId；资源操作使用 UUID 与对应现有请求版本，不拿 Diagnostics 的项目 Scope 替代 Scene Scope。
跨帧请求只能拥有值；不在 intent 中附 `GameObject*`、Component*、引用包装或调用闭包。

连续编辑不是逐帧“写值”请求：Begin/Preview/Commit/Cancel 明确区分，EditSession 仍只存在一份。
Controller 临时解析对象后立刻调用现有命令路径，不把解析结果留到下帧；文本/Gizmo 的取消、
焦点丢失、Selection 改变沿原规则处理。UI frame token 如果未来确需引入，也只用于展示借用校验，
不能取代业务 Scope 或成为全局失效 generation。

### 7.6 状态所有权与生命周期合同

| 状态 | 唯一所有者 / 拆分后的处理 |
| --- | --- |
| Scene/对象/组件/RenderProxy | 原 Scene/运行时；Panel 无长期指针，无第二份对象容器 |
| Selection | 原 EditorSelection；Panel 行值 selected 只是当帧投影，不可自行发布另一份选择 |
| Dirty/保存点 | 原 SceneRevisionState/Document；Panel 只读 `modified`，不推断 dirty |
| Undo/连续编辑 | 原 CommandStack/EditSession；Panel 仅持必要输入缓冲，不复制 Before/After 权威事务 |
| Project/Play 生命周期 | 原 ProjectLifecycle/PlayModeController；展示 enum/布尔投影无转移权 |
| Physics debug flags | 首个试点仍在宿主；Panel 仅临时值与 typed change，无新 Physics 所有权 |
| Panel open/展开/搜索/滚动/确认 Scope | 相应 Panel；项目/Scene 变化由宿主显式 reset，Session 仍走现有捕获恢复 |
| Project Task/Build/Input/Preview futures | 原服务/controller；Panel 隐藏不停止后台推进，不接管线程或 future 析构 |
| ImTexture/Vulkan/Frame-In-Flight | 原 ImGuiLayer/Renderer/Preview bridge；Panel 可借用显示身份但无销毁权，Controller 不新建 GPU owner |

生命周期入口优先使用语义明确的 `reset_project`、`reset_scene`、`cancel_interaction`；
不把整个 EditorLayer 传给通用 `on_everything_changed(Context&)`。先按当前收尾顺序调用这些入口，
再考虑收敛；不要在拆分中同时重排关闭顺序。新模块不得以 friend 获取私有成员，也不将所有
resolver/getter 改成 public；需要的新端口必须有具体领域用途和单帧/跨帧有效期说明。

### 7.7 后续实施范围、迁移顺序与验收门槛

本轮已完成：合同、试点选择、值结构/操作签名、借用/Scope/可见性规则、复用清单与风险计划。
本轮暂缓：所有生产实现、源码搬迁、Panel 成员所有权调整、CMake/构建优化、后台化/缓存算法、
Scene/Renderer/Asset/Undo/Play 行为变更。第 1–6 节审计统计未因设计代码块而改变。

下一轮建议的最小实施单元：

1. 只新增 ProjectDiagnosticsPanel 与值类型；最终使用第 7.4 节的同步可见视图提供接口，
   不创建 DiagnosticsController 或万能 Context。
2. 将现有 Diagnostics 控件/确认弹窗迁入 Panel；菜单调用 `open()`。保留窗口名/ImGui ID、
   文字、健康检查规则、Physics debug 行为；不额外优化 Registry 校验频率。
3. 原宿主入口只准备按需快照并消费意图，调用既有 ProjectPanel/目录入口；反馈保存值并清旧 Scope。
   原 `draw` 中调用位置不变；set_contexts/begin_project_close 仅加入必要 reset，不重排原清理。
4. 增加合同测试：无 Scene/无 Physics 的 unavailable，折叠不求详细 View，可见只求一次；
   Checkbox 不直接改宿主；Clean 取消无操作/确认一次；旧 Scope 意图与反馈拒绝；Open/Close/Project reset；
   真实 Rebuild 只报告 request，Clean 的失败/条目统计原样呈现。
5. Debug 构建和相关测试；独立项目实查路径/健康状态、Physics 开关、窗口折叠恢复/关闭、项目切换。
   涉及实际 Clean 时先获测试目标许可，确认不扩大删除范围；原项目不做破坏性测试。
   不以单元测试代替 UI，明确验收一帧结果提示延迟。成功后再决定菜单/工具栏或 Input Actions 试点，
   不自动继续 Hierarchy/Inspector/Play 大迁移。

更远期仍按第 5 节风险顺序推进：叶子展示 → 简单窗口 → Hierarchy/Inspector → View/Project 集成
→ 文档/命令/Prefab → Play/生命周期。已有 Build/Tasks/Console/Project 模块不是待重建清单。

## 8. 第一批无状态叶子提取（2026-10-21）

此轮按用户要求实施叶子提取，不实施第 7 节 Diagnostics 面板试点。第 1 节规模及附录 A 的行号
保留为提取前审计快照，后续代码以函数名重新定位，不能把旧行号当成最新位置。

| 提取项 | 当前归属 | 保持与限制 |
| --- | --- | --- |
| EditorIcon 枚举、draw_icon_button | 现有 EditorIconAtlas.h；新增同模块 EditorIconAtlas.cpp | 保持 InvisibleButton、IsItemClicked、Hover/Active/Selection 颜色、20×18 主题尺寸、图集与几何 fallback、Tooltip 及调用者 ID scope |
| draw_missing_asset_warning | 现有 EditorTheme.h/.cpp 的自由绘制函数 | 保持 MissingAssetWarning 子窗口 ID、Warning/WarningBackground、warning_height、UUID/空值/fallback 文案及 style push/pop |
| main_toolbar_height | 删除冗余匿名 helper；三处直接读取 EditorTheme::metrics().menu_toolbar_height | 指标来源、读取时机、布局表达式和 DPI 不变；没有第二套尺寸规则 |

EditorLayer.cpp 内用局部 using 保留原调用拼写与位置，没有新增 PushID、包装窗口或延迟调用。
EditorLayer.h 删除原 Missing Warning 私有方法声明。IconAtlas 的 texture/entries、ImGuiLayer 的
初始化/注册/释放完全不动；仅移动绘制函数，不移动资源所有权。Theme 中的 Missing 提示不访问
Scene/Registry/服务，不取得资产生命周期责任。

规模变化：EditorLayer.cpp **9976 → 9841（减少 135 行）**；EditorLayer.h **978 → 974（减少 4 行）**。
这只是 Layer 减少 139 行，不是总代码减少 139 行；新 .cpp 及公共声明增加正常模块开销。
Layer.cpp 直接 include 仍为 67，Layer.h 仍为 72；没有声称已经消除头文件耦合或修复慢构建。
EditorTheme.h 增加显式 `<string>`；新增 IconAtlas.cpp 只 include IconAtlas/Theme 和 algorithm/cmath，
二者都不反向 include EditorLayer.h。CMake 将 IconAtlas.h/.cpp 加入既有 Editor 源列表，未改其他目标语义。

原图标函数（仅去掉定义处默认参数）、Missing 提示（仅限定名改变）的规范化函数体与提取前逐字核对一致。
保留原不一致的固定像素 fallback 几何，没有趁搬迁重设 DPI 或图标视觉。
没有提取/改写 Picking 数学、TRS/负缩放、文件名规范化、命令结果转换、原生对话框、
Picker 状态、异步回调、Project/Scene/Play 控制或释放逻辑；不创建 EditorUtils。

验证结果：SenTwinEditor Debug 构建成功，新增 IconAtlas.cpp 实际编译并完成链接；五个直接相关测试
目标及五个周边回归目标均已构建。最终 CTest **10/10 通过（1.31 秒）**：EditorTheme、EditorPicker、
HierarchyPresentation、EditorInspectorModel、ScenePickingPolicy、HierarchyInteraction、EditorSelection、
EditorTaskViewModel、EditorConsole、SelectionOutline。构建日志为
`build/editor-leaf-extraction-debug-build-20261021.log`、
`build/editor-leaf-extraction-regression-build-20261021.log`，测试日志为
`build/editor-leaf-extraction-debug-ctest-20261021.log`。相关差异 whitespace 检查通过。
本轮没有新增纯函数逻辑，不新增仅检查文件组织的测试。
真实 UI 尚未检查：需手动确认 Play/Pause/Step、Hand/Move/Rotate/
Scale/Grid 的图标、选中/Hover/点击/Tooltip、不同 DPI 与窗口布局，以及 Missing Model/Material/
Texture 的 UUID 和回退提示。自动测试不等于这些画面已验收。


## 9. Project Diagnostics 单一面板试点（2026-10-21）

已执行本节；第 7 节为先前设计草案，接口差异以本节和实际头文件为准。
不同时重构 Hierarchy、Inspector、Play、Scene 文档或 ProjectPanel 内部业务。

### 9.1 实际分工与唯一执行路径

- `ProjectDiagnosticsPanel.h/.cpp`：拥有 open 与清理确认展示状态，使用值快照绘制全部原控件。
  保留 `i18n::window("Project Diagnostics")`、`Clean Project Cache?`、全部按钮/Checkbox ID、
  控件顺序、颜色、尺寸和文案；不新增窗口/快捷键，不改 Dock/Session 名称。
- Controller 角色继续由现有 `EditorProjectPanel::request_registry_rebuild/clean_project_cache`
  承担，未增加空壳 DiagnosticsController，也未复制清理或 Registry 实现。
- `EditorLayer::draw_project_diagnostics` 仅按需组值、校验当前 Scope、路由操作、保存反馈，
  Physics debug flags 保持原宿主权威。目录打开沿用原 `open_project_directory`。
  原大段 ImGui 内容已移除，不存在两条可运行的 Diagnostics UI/业务路径。
- 构造仍用值成员；菜单通过 `set_open/is_open` 控制。原 draw 调用位置不动；
  set_contexts 和 begin_project_close 仅插入 UI reset/反馈清理，既有 Script/Project/Runtime/
  Command/Asset/Renderer 关闭顺序没有搬移。Scene 切换继续按当前文档值显示，不新建 Scene 状态。

### 9.2 与草案相比的有意收紧

本轮用户要求“不改变视觉和调用时机”，因此未采用草案中下一帧显示操作结果的返回意图队列。
实际 `draw(scope, visible_view, operation, debug_options)` 使用类型安全同步回调：

- `visible_view` 只在 Begin 内容可见时调用一次；折叠或关闭时不查询 Registry/Physics。
  Header/完整 View 不同 Scope 时不绘制旧值、清理旧确认。
- Panel 在原按钮位置产生 `DiagnosticsOperation{scope, kind}`；宿主同线程、同 draw 调用
  调用原服务。返回 optional status 值，Panel 在原位置同帧显示；目录打开无反馈值时保留旧状态。
  Rebuild 仍只写“requested”，不谎报任务完成。Clean 成功/失败文字和条目数与原逻辑一致。
- Physics Checkbox 使用局部值，变化时同步回传选项写入原 flags，没有常驻第二份 Physics/Play 状态。
- 回调和 View 仅本次调用有效，Panel 不保存 lambda、this、Scene/Component/Registry/RenderData 指针。
  头文件只含标准库值类型，不反向 include EditorLayer，不添加 friend 或扩大宿主私有 API。
- 清理确认只复制 ProjectUuid/既有 operation_token；切项目、旧 token 或关闭时取消确认。
  UI reset 不调用 ImGui 或操作文件，不改变窗口 open 状态；下一可见帧关闭旧 popup。
  宿主消费前再次核对当前项目 Scope 并拒绝 Closing/Closed，legacy 无 Lifecycle 模式仍同步消费，
  不建立另一套项目 generation。反馈在项目重绑定/关闭时清除，不串到其他项目。
- 不新增线程/Job、不迁移提交阶段；既有 Rebuild/Clean 仍同步，不能宣称拆分解决其 UI 卡顿。
  操作没有进入 Scene CommandStack，保持原本“不属于 Scene Undo”的语义。

### 9.3 规模、测试与真实验收边界

EditorLayer.cpp 从上一轮 **9841 → 9785 行（减少 56 行）**；Panel 实现 155 行、公开头 79 行。
增加的是明确值协议与展示模块，不是减少总代码或消除所有 include。CMake 只增加该模块和
`SenTwinProjectDiagnosticsPanelTests`，既有用户修改和上一批提取保留。

新增无 GPU ImGui 回归覆盖：关闭/折叠不读取详细快照、可见一帧一次、被动绘制不操作、
Rebuild 稳定 Scope 意图、Physics 选项回调、Clean 打开不执行/取消不执行/确认只执行一次、
失败与 Rebuild 反馈同帧展示、Project reset/operation token 变化取消旧确认、旧 View 拒绝、
无 Scene/无 Physics 以及 Ready 值绘制。测试使用假操作回调，不删除磁盘或代替真实服务验收。

SenTwinEditor Debug 最终构建成功；新增面板测试目标构建成功。
最终相关 CTest **14/14 通过（1.31 秒）**，包括 Diagnostics、Theme/Picker、Hierarchy/Selection、
Inspector、CommandStack、ProjectLifecycle、SceneManagement、PlayModeController、BuildSettings 和 Console。
日志：`build/project-diagnostics-final-debug-build-20261021.log`、
`build/project-diagnostics-panel-test-build-20261021.log`、
`build/project-diagnostics-debug-ctest-20261021.log`。相关差异 whitespace 检查通过。
新增同帧显示断言曾因在 ImGui::LogFinish 清空捕获缓存后读取而失败，已将测试读取移到结束捕获前；
未通过修改生产反馈逻辑来绕过断言。最终上述集合已完整重跑。

真实 Editor UI 未执行，需用户手动验收：

1. View → Project Diagnostics，检查原停靠布局、路径/Registry/Physics 信息；折叠、展开和关闭再打开。
2. 开关 Physics Debug、Contacts、Last Raycast，检查 Scene overlay；选择、Scene `*` 和 Undo 历史不应因此改变。
3. 打开 Project/Logs 目录；在独立测试项目 Rebuild Registry，核对同帧 requested 提示；
   Clean Cache 先只点 Cancel，确认无清理；实际 Clean 仅在允许删除 Temp/未引用 Artifact 的副本执行。
4. Project 切换或关闭时不得遗留旧确认/反馈；检查正常 Shutdown。此项未以自动测试冒充真实通过。

完成本单一区域后停止，不继续迁移其他面板。

## 10. 本轮提取审查与迁移顺序（2026-10-21）

本节仅审查第 8、9 节及清理其直接产生的冗余；没有继续迁移任何面板。
工作区既有导入、Renderer、资源缓存、构建/安装配置等修改保留，没有用 HEAD 覆盖当前源码。
第 1 节和附录 A 是最初审计快照，第 8、9 节是各自阶段记录；**最新规模及依赖以本节为准**。

### 10.1 审查结论与本轮清理

| 检查项 | 实际结果 / 边界 |
| --- | --- |
| 反向依赖 | IconAtlas、Theme、ProjectDiagnosticsPanel 的 .h/.cpp 均不 include EditorLayer.h；已检查相关 Theme→AssetGridLayout、IconAtlas→Component 基础依赖，没有经它们回到宿主 |
| 万能 Context / friend / 公共成员 | 未引入；Diagnostics View 只有面板需要的项目路径、数量、状态值和 Scope，无服务表或宿主指针；EditorLayer 未公开私有状态来绕过边界 |
| 权威状态重复 | 未新增 Selection、Dirty/Revision、CommandStack、EditSession 或 Play 状态；Physics 选项是当帧值，回写原宿主 flags；反馈仍只在宿主保存 |
| 重复实现/废弃入口 | draw_icon_button、Missing 提示各只有一份实现；旧 Layer 私有 Missing 声明、匿名 Icon 枚举、高度 wrapper、project_diagnostics_open_ 均已移除；draw_project_diagnostics 仅为唯一编排入口，不是另一份 UI |
| Controller 真实职责 | **新增 Controller 类数量为 0**。现有 ProjectPanel 执行真实 Registry/磁盘操作，宿主负责当前 Scope、Closing/Closed 门控、反馈和目录路由；未增加转发壳。不能宣称已抽出一个独立可测试的 Diagnostics Controller |
| Panel 生命周期 | Panel 长期只持 open 和确认 Scope；不存回调、Scene/Component/RenderData 指针、future、线程或 GPU owner；View/provider/操作回调只在同步 draw 内借用 |
| 图集生命周期 | IconAtlas 的 inline texture/entries 和 ImGuiLayer 注册/释放是原有机制，未由新绘制函数接管；“无状态提取”不表示整个原图集模块没有资源状态 |
| UI ID / Session | 原窗口 i18n key、###Project Diagnostics 稳定后缀、popup 名称、控件字符串、调用者图标 ID scope 保留；没有改 Session 字段或 Dock 序列化。新增中英文切换的实际 ImGui window ID 一致性测试 |
| 时序 | 同一主线程、原 Diagnostics draw 阶段、原按钮处同步执行和同帧反馈；未新增后台提交或跨帧队列；关闭时既有资源清理调用没有被重排 |

清理了两项本轮直接引入的冗余：

1. `DiagnosticsProjectInfo::uuid` 与 `View.scope.project_uuid` 重复；显示现在直接读 Scope 的 UUID，
   宿主和测试不再构造另一份 UUID 字段。它原本是展示副本，并非第二套 Registry，现在消除同步歧义。
2. `dismiss_confirmation_` 为 true 时确认 Scope 必为空，且新确认会同时覆盖两者；
   移除该标志，统一由 `clean_confirmation_scope_` 的缺失或 Scope 不匹配关闭旧 popup。
   reset、项目 token 变化、取消和确认一次的行为测试保持通过。

本轮检查没有发现可安全删除的“因这次提取才变得不用”的 include，因此 **include 删除数为 0**。
Layer 的 cstdio/cstring/cctype、limits、quaternion 仍分别被 snprintf/memcpy/搜索、Picking、
Transform/Physics 使用；IconAtlas.cpp 的 algorithm/cmath 用于 min/abs；Theme 的 string 和
Panel 的六个标准库头均有直接用途。没有删除仅因传递 include 暂时可编译的直接依赖，
也没有清理这两轮之前遗留的无关 include。

### 10.2 当前依赖方向与仍保留的职责

```text
EditorLayer / EditorLayer.h
  ├─ ProjectDiagnosticsPanel → 标准库值类型 + ImGui + Theme/I18n
  │      └─ 仅当次 draw 的快照与操作回调 → 宿主 Scope 路由
  ├─ EditorProjectPanel → 原 Registry / 文件与任务机制（Controller 角色）
  ├─ EditorIconAtlas 绘制 → Theme / ImGui / ComponentType
  └─ Theme Missing 提示 → Theme 指标 / ImGui
ImGuiLayer → 原图集创建、注册和释放（方向与所有权不变）
```

回调构成**明确的运行时操作依赖**，不能因没有 include EditorLayer 就称“完全无耦合”。
宿主仍做 Registry 健康快照、Physics counters 汇总、Scope 校验与反馈；Diagnostics 显示/弹窗
已提取，但整套操作控制没有被迁走。其他剩余职责仍是菜单/快捷键、Hierarchy、Inspector、
Scene/Game 输入与 Gizmo/Picking、UI Editor、Project Scene 事件集成、Prefab、文档/命令 resolver、
Play/Physics 与异步提交和项目关闭协调，详见第 4 节，未用此试点顺带重写。

时序细节：详细 Physics/Registry 读取现在集中在可见时的 provider，而不是散落于控件之间。
它仍是同帧主线程读取，无 Command/Asset 写入；Physics checkbox 回调只写原 debug flags，
不影响这些 Registry/Physics counters。操作按钮服务调用位置与反馈显示位置保持，但**内部只读
查询与控件绘制不再逐行交错**；本结论不是“所有指令执行顺序字节级不变”。

### 10.3 行数与依赖数量：结构指标，不是收益指标

物理行含空行/注释；直接依赖按源码 `#include` 数量，含条件 include，不是递归编译依赖数。
“前”使用首次审计时的当前工作区（含已有五行 FrameDiagnostics 修改），不混用 HEAD 的 9971 行。

| 文件/口径 | 提取前 | 当前审查后 | 差异 |
| --- | ---: | ---: | ---: |
| EditorLayer.cpp 行数 | 9976 | 9785 | -191 |
| EditorLayer.h 行数 | 978 | 975 | -3 |
| EditorUIEditorPanel.cpp 行数 | 735 | 735 | 0 |
| Layer 两个实现 + 头文件行数 | 11689 | 11495 | -194 |
| Layer.cpp 直接 include | 67 | 67 | 0 |
| Layer.h 直接 include | 72 | 73 | +1 |
| cpp+h include 去重集合 | 134 | 135 | +1 |
| IconAtlas.h 行数 / include | 62 / 6 | 77 / 6 | +15 / 0 |
| 新增 IconAtlas.cpp 行数 / include | 0 / 0 | 110 / 4 | +110 / +4 |
| Theme.cpp 行数 / include | 235 / 4 | 261 / 4 | +26 / 0 |
| Theme.h 行数 / include | 69 / 3 | 72 / 4 | +3 / +1 |
| 新增 DiagnosticsPanel.cpp 行数 / include | 0 / 0 | 152 / 5 | +152 / +5 |
| 新增 DiagnosticsPanel.h 行数 / include | 0 / 0 | 78 / 6 | +78 / +6 |

上述九个生产文件（前期不存在者按 0）合计 **12055 → 12245 行，净增 190 行**，不含测试和文档。
新增的是值协议、模块边界与显式接口开销；没有将移动后的行排除来宣称总代码减少。
Layer include 未收缩，仍继承原 16 个 resolver/runtime 接口，本轮未解决编译头依赖或业务耦合。
行数下降只反映职责位置变化，**不证明行为正确、性能提升或构建变快**。

### 10.4 自动验证、人工结果与已知风险

- SenTwinEditor Debug 构建成功；当前 Panel、Theme、Picker 测试目标已构建。
  构建日志：`build/editor-layer-review-debug-build-20261021.log`、
  `build/editor-layer-review-test-build-20261021.log`。
- 相关 CTest **14/14 通过，1.10 秒**；结果在 `build/editor-layer-review-debug-ctest-20261021.log`。
  包括本轮清理后的确认取消/只执行一次/旧 Scope，以及新增中英文稳定窗口 ID；周边覆盖
  Selection、Hierarchy、InspectorModel、CommandStack、ProjectLifecycle、SceneManagement、PlayController、
  BuildSettings、Console。相关差异 whitespace 检查通过。
- **人工验收结果：未执行，未收到用户通过反馈**。没有新启动真实 Editor、执行磁盘清理、
  检查屏幕/DPI、Dock 保存重开或真实 Project 切换/Shutdown，不将 headless ImGui 当作桌面 UI 验收。

已知边界：

1. Rebuild Registry/Clean Cache 仍同步，且窗口展开时仍验证/遍历 Registry；未优化其耗时。
2. 当前测试以假操作回调验证 UI 意图/反馈，不验证这次真实磁盘清理或 Shell 打开目录；
   宿主真实 Closing/Scope 路由仍需要独立项目实操，不能只凭 Panel 测试宣布生命周期全部安全。
3. 图标绘制本体保留旧像素 fallback 和 DPI 行为；Missing 提示的 ID/style 也保留，视觉完整性未重新验收。
4. 项目 reset 不在 ImGui 帧外关闭 popup，旧确认在下一可见内容帧取消；Closing 还会由宿主门控操作。
   真实关闭/隐藏组合需人工复核，不擅自改原宿主调度。
5. Panel 尚无异步任务所有权；未来禁止把当前栈上回调保存下来，或用 ServiceLocator 再接回整个宿主。

人工待查：按第 9.3 节清单检查诊断面板，再按第 8 节检查工具图标/Tooltip/Missing 提示；
真实 Clean 只使用获准副本，不自动保存测试 Scene。本轮不执行这些破坏性操作。

### 10.5 按实际依赖排序的下一轮建议（不在本轮执行）

先完成当前单面板人工验收，再授权一个最小单元；下列各项不是一次性迁移任务。

| 建议顺序 | 最小迁移单元与已有依据 | 操作边界 / 风险 |
| --- | --- | --- |
| 1：Inspector Header + 简单 Drawer | 先对象/组件标题展示，再 Camera/Light 标量 Drawer；已有 EditorInspectorModel 的 DrawerData、InspectorComponentMenu、EditorPicker 可复用 | Name/Active/Remove 只产生意图，仍走原命令；编辑协调/事务留宿主。风险中，不搬整个 draw_inspector |
| 2：Hierarchy 展示与观察状态 | 已有 Presentation/Interaction/Filter/DragPolicy；先 FlatRow 值、搜索/展开/滚动与行绘制 | 共享 EditorSelection/ID，范围选择仍用完整展开行；结构命令/拖放尾部提交留现有入口。风险中高；不改变树构建/clipper 性能策略 |
| 3：Inspector 其余 Component Drawer | 按 Transform、Model/Mesh/材质引用、UI、Script 分批；复用现有 Property/Reference/ScriptSnapshot 命令 | 每批单独验证 Missing、picker Scope、资源替换和一次 Undo。之后才整理独立编辑协调，必须共用唯一 EditSession，不能每 Drawer 建 Controller/事务 |
| 4：Game → Scene View | Game 的图片布局先行；复用 fit_viewport_image/SceneViewPresentation；然后 Scene 展示，最后 Picking/Gizmo/输入协调 | 实际图片 Rect 与请求 RT extent 分离；Renderer/ImGuiLayer 继续管纹理。双 View 输入/单次 Runtime Tick、Capture 和连续编辑风险高，不一次迁走 View 和 Runtime |
| 5：Prefab 操作协调 | 依赖 Scene 文档/命令边界与 Project 事件提交；复用 Creation/SourceLink/InstanceSync/Override 服务 | 文件发布、Registry 提交、源对象关联与 Scene Undo 是不同事务；稳定 ID、Scope 与失败保留文件均需验证。风险高，不当作 Inspector Popup 整块搬 |
| 6：Play Mode 独立生命周期重构 | 以现有 PlayModeController/Preflight/SessionSnapshot/SceneRestoreTransaction 为基础 | 独立任务处理进入、Runtime epoch、固定 Tick、Stop 延迟恢复、RestoreFailed、历史冻结恢复；不是无状态 Toolbar UI。风险很高，不新建第二套 Play 状态机 |
| 7：Project 关闭独立生命周期重构 | 在各面板取消/解绑合同明确后，再审 EditorProjectLifecycle 与 ImGuiLayer/Renderer 收尾 | 独立验证 Job 取消/结果过期、脚本释放后 Panel detach、Session 捕获、GPU drain/退休、Scene/Asset/日志顺序；与 Play 分开立项，不能简单搬 begin_project_close。风险最高 |

Inspector 的最终形态是 **Header 展示 + 逐 Component Drawer + 单一编辑协调**，
并非一个新的大 InspectorController。Hierarchy 与 Inspector 使用同一稳定选择契约后再整理跨面板 Reveal。
UI Editor 的 workspace/Preview/字体与 Input Actions 的 dirty 文档也分别立项，不夹入上述 View 或 Play 迁移。
已有 Project/Build/Tasks/Console 模块继续复用；不为凑齐 Panel+Controller 命名创建重复服务。

本次审查到此结束；不按本表自动继续迁移。

## 11. Hierarchy 实质拆分基线与迁移边界（2026-10-21）

本节重新读取当前工作区，优先于前文历史行号和第 10.5 节的迁移顺序：**下一主体为
Hierarchy，不再以图标、格式化或只读诊断面板作为主要进展**。本轮只审计、设计、测构建；
没有新增 Panel/Controller 实现，没有修改 Scene、渲染、资产或命令语义，也未重构其他面板。
正式产品名继续为 SenTwin。

### 11.1 工作区与当前结构

根 AGENTS、asset-naming、architecture 的 Hierarchy/模型拖放边界、本文前轮提取记录及
hierarchy-final-acceptance 已核对。开始时 Git 有 845 条已跟踪修改/删除记录，另有未跟踪文件，
包含正式命名迁移和此前业务变更；这不是本轮改动量。未 reset、checkout、保存测试 Scene 或操作用户资产。
此前 EditorIconAtlas/Theme 叶子提取、ProjectDiagnosticsPanel 与现有 Project/Build/Tasks/Console
模块继续保留，不复制它们的实现。

| 当前实际文件 | 物理行（含空行） | 直接 `#include` |
| --- | ---: | ---: |
| `src/editor/EditorLayer.cpp` | 9785 | 67 |
| `src/editor/EditorLayer.h` | 975 | 73 |

cpp+h 的 include 拼写去重为 **135**，不是传递依赖数。测量临时注释恢复后行数不变；
本轮没有以减少行数宣称解耦或提速。前文附录 A 的行号仍是首次审计记录，以下为当前定位。

| 当前函数/位置（EditorLayer.cpp） | 实际职责、读写和主要依赖 | 拟归属 |
| --- | --- | --- |
| `start_hierarchy_object_drag` 608、`accept_hierarchy_object_drop` 633 | 从 Scene/Selection 计算有序子树根；载荷 Scope、批量位置、TRS 校验；混有 ImGui 预览/交付 | 根集合/校验/交付到 Controller，ImGui 载荷与预览到 Panel |
| `reveal_hierarchy_selection` 674、`hierarchy_selection_can_delete` 703、`request_hierarchy_delete_selection` 712 | 祖先/源树展开路径、受保护类型与源节点权限、删除子树去重 | Reveal 值请求和删除决策到 Controller；展开/定位到 Panel |
| `begin_rename_game_object` 4400 | 目标 ID 与输入框激活/文本；不是独立重命名业务实现 | Panel 输入展示 + Controller 校验 |
| `append_hierarchy_model_rows` 4417、`append_hierarchy_object_rows` 4438、`rebuild_hierarchy_filter` 4697、`hierarchy_object_visible` 4768 | 读 Scene 树、ModelInstanceNode、过滤和展开集合；构建完整逻辑行及范围顺序 | Panel 私有只读 projection（可同 TU 私有 helper），不新建 Scene 容器 |
| `draw_flat_model_node` 4459、`draw_game_object_node` 4513 | 行/箭头/重命名、选择、源节点 Tooltip；对象行还接材质、脚本、模型、Prefab Drop | 视觉/命中到 Panel，实际协调分流 Controller/共享集成入口 |
| `draw_hierarchy` 4774–5309 | 搜索、导航、clipper、Session、拖动、菜单、尾部提交和低频统计混在一起 | 必须拆出实际 Panel 与 Controller，不只换 TU/成员函数前缀 |
| `copy_selected_game_objects` 5311、`paste_game_objects_from_clipboard` 5337 | ID 去重、捕获子树值、Scope、同级/显式父级粘贴、组合命令 | Controller；供 UI Editor/菜单共用，不复制剪贴板 |
| `draw_hierarchy_create_menu` 9331、`create_hierarchy_game_object` 9388、`create_game_object_from_snapshot` 9439 | 菜单展示；验证父级/Canvas；快照及 Create 命令 | 菜单 Panel；创建/快照/提交 Controller |
| `duplicate_selected_object` 9456、`duplicate_object_with_command` 9463、`delete_selected_object` 9476；`submit_hierarchy_reparent` 1949 | 权限、Scope、现有 Duplicate/Delete/Reparent 命令提交 | Controller 的真实操作实现 |
| `instantiate_prefab_from_path` 9208、`save_hierarchy_object_as_prefab` 9265、`create_prefab_from_game_object` 9298 | 磁盘读/原生对话框/Prefab 准备、Project 发布、Registry 完成后的源关联 | 共享 Prefab 集成边界，见 11.5，不伪装成纯 Panel |
| `accept_model_instance_drop` 9118、`commit_model_instance_drop` 9166 | 当前 Artifact UUID、父级与世界位置、跨 Scene/Hierarchy 延迟创建 | 保留共享 Model Drop 提交点；Hierarchy 只生成位置/交付意图 |

还有共享入口不能漏：`validate_selection` 1985；Scene Picking/命令后选择与 Reveal；
`restore_editor_session` 516、`capture_editor_session` 545；`begin_new_scene_generation` 736、
`reset_command_scope` 828、`begin_project_close` 2733；Play Enter 的编辑收尾与 Stop 恢复。
`EditorUIEditorPanel.cpp` 115/189/698 直接使用创建/剪贴板；主菜单也复用这些操作。
这些调用应改用同一 Controller，不保留两套可运行的 Hierarchy 业务路径。

### 11.2 已存在的模块：不能将策略模块等同完整面板

| 已有模块（src/editor，除特别标注） | 已实现能力/限制 |
| --- | --- |
| `HierarchyPresentation.h/.cpp` | 行几何/状态/图标/整行 item；RowView 的 label/string_view 只在调用期间借用；不访问 Scene |
| `HierarchyInteraction.h` | Ctrl/Shift/右键与上下左右纯策略；修改传入的唯一 EditorSelection；范围来自完整展开行 |
| `EditorSelection.h/.cpp` | 唯一选择集合、primary、owner+源节点 index；不得再建另一份可写选择 |
| `EditorHierarchyFilter.h/.cpp` | 名称匹配、Model 源树匹配祖先路径、virtualize 策略；宿主仍每帧重建匹配/展开行 |
| `HierarchyObjectDrag.h` | Scope JSON 载荷、有序子树根、批量位置、650ms 展开/边缘滚动；不拥有对象 |
| `HierarchyReparentDropPolicy.h` | Above/Onto/Below/RootEnd 请求；不是 Scene/TRS 最终校验者 |
| `ReparentGameObjectCommand.h/.cpp`、`BatchReparentGameObjectsCommand.h`、`HierarchyCommandGroup.h` | 现有命令、ID/TRS 快照、批量预检/回滚、一次 Undo；继续复用 |
| `HierarchyCreatePolicy.h`、`HierarchyPrefabSavePolicy.h`、`ProjectPrefabDropPolicy.h` | Scope/目标和 Prefab 放置/保存政策，不是新对象仓库 |
| assets/prefab 下 `PrefabCreationService`；editor 下 `PrefabCreationProjectUpdater`、`PrefabSourceLinkService`、`PrefabInstanceCommand`、`InstantiatePrefabCommand`；scene 下 PrefabInstantiation/InstanceSync 服务 | 文件事务、Registry 与场景关联分别承担责任；异步完成不属于 Panel |
| `ModelAssetDrop.h`、`ModelAssetDropRegistry.h` | 有版本值载荷、位置策略、射线 fallback；通过 PersistentArtifactRegistry 解析 Model Artifact UUID，不要求 FBX 存在普通 AssetRegistry |

### 11.3 构建基线：同配置的实测，不混用全量构建

Windows x64，Ryzen 7 5800H（8 核/16 逻辑核），系统报告物理内存 34,204,610,560 字节。
VS 2022/MSVC 14.44.35207，CMake 3.31.6，生成器 Visual Studio 17 2022；
`build/sentwin`，Debug，目标 `SenTwinEditor`，`--parallel 6`，默认测试构建 OFF。
该配置未启用 PCH；vcxproj 没有启用 MultiProcessorCompilation，不能把 parallel 6 当作单项目内
六个 TU 必然并行。Editor Debug 增量链接启用；现有 managed incremental 和依赖部署步骤仍包含在总时间内。

三次使用同一条命令（在仓库目录执行）：

```powershell
cmake --build build/sentwin --config Debug --target SenTwinEditor --parallel 6
```

每组 **1 次**、顺序执行、暖文件缓存，没有 Clean 或全量重建；前置构建已就绪。
开始进程检查只有 devenv，没有其他 cl/cmake/MSBuild 构建；采样期间仅本任务启动构建，未另跑测试/编译。
IDE 保持打开，未控制 OS/杀毒/IDE 索引等系统负载；不能将本次单样本差异推广为稳定收益。

| 测量 | 墙钟秒（含命令启动、managed 检查、链接/部署） | 实际 C++ 重编译范围 | 结果 |
| --- | ---: | --- | --- |
| 无源码修改 | 9.5545 | 0 TU | exit 0 |
| `EditorHierarchyFilter.cpp` 增加一行临时注释 | 9.6643 | 仅该 TU，之后链接 Editor | exit 0 |
| `EditorLayer.h` 增加一行临时注释 | 68.7185 | VulkanApp.cpp、VulkanRenderer.cpp、EditorUIEditorPanel.cpp、ImGuiLayer.cpp、VulkanRhiRenderer.cpp、EditorLayer.cpp，共 6 TU | exit 0 |

两份 probe 文件先记 SHA256；每次测完移除临时注释，均与开始原文哈希一致。
实现文件恢复后的预热构建和最终 header 恢复构建单独记录，**不混入上述采样**。
这些注释触发的是依赖失效/重新编译，不测试实际新算法的优化器成本或 ABI/layout 改变。
0.11 秒的实现文件/无修改差值不能证明编译成本只有 0.11 秒，没有做编译器阶段独立计时。

包含关系核对：

```text
EditorLayer.h <── EditorLayer.cpp / EditorUIEditorPanel.cpp / ImGuiLayer.h
                                                      ↑
                                              ImGuiLayer.cpp
                                                      ↑
VulkanApp.cpp ──> VulkanRenderer.h ──> ImGuiLayer.h      │
VulkanRenderer.cpp ──┘                                  │
VulkanRhiRenderer.cpp ──> VulkanRhiRenderer.h ────────────┘
```

静态 quoted-include 逆图另能到达 PlayerSceneWindow.cpp/PlayerVulkanPresentation.cpp，
但 `VulkanRenderer.h:9` 的 `SENTWIN_STANDALONE_RENDERER` 条件排除 Editor 头，且它们不属于
本次 Editor 目标重编译清单，不能将静态可达文件数当作实测重编译数。
实际 6 TU 以构建日志为证；MSBuild tlog 用于辅助检查，不将单个增量 tlog 条目数量当完整依赖图。

结论是 **EditorLayer.h 有跨 UI/Renderer 的实际传递扇出**。Hierarchy 状态是其中一部分，
但本轮未证明它单独占 68.72 秒的大部分；还包含其他面板、物理、资产和 Renderer 头。
不能承诺只拆 Hierarchy 就消除全体头依赖，也不能用 include 数量直接证明解析热点。

证据：`build/hierarchy-split-baseline/` 下 no-change/implementation/header 的 `.log` 与 `.json`，
original-hashes.json、static-header-consumers.txt、restore-implementation.log、restore-header.log。

### 11.4 Panel / Controller 接口和有效期（拟议，不是现有 API）

依赖方向：

```text
EditorLayer：构造/每帧顺序/Scope 与生命周期
  ├─ HierarchyPanel ──> Presentation / Filter / DragAssist（展示）
  │       ├─ 同帧只读 Scene 投影 + Selection 观察值
  │       └─ 类型安全意图 ──> HierarchyController（实际协调，不回调 Layer）
  │                                  ├─ 唯一 EditorSelection
  │                                  ├─ Scene 查询 / 既有策略
  │                                  └─ 既有 CommandStack / EditSession / Commands
  └─ 少量跨模块结果 ──> Scene 聚焦、Inspector 显示、既有 Model/Prefab/资产集成
```

- Panel 头仅公开 ID、展示值、小型类型协议，Scene/Controller 只作前置声明；
  可用私有 Impl 隐藏 ImGui 展示容器。Controller 头不包含 Scene 完整定义、EditorProjectPanel、
  Vulkan 或 EditorLayer；不使用 friend、公开全部宿主字段或 service locator。
- Controller 常驻仅保存操作值状态（剪贴板、Scope、待提交 ID、编辑协调标识）；
  Scene/Selection/CommandStack/现有 EditSession/执行用 EditorCommandContext 逐帧明确借用。
  `begin_frame` 可返回不可复制的栈上 InteractionSession，只暴露 Hierarchy 操作方法；
  引用在本次 draw/提交结束前有效，不跨 Scene/Project/Play 切换，不保存到 Controller 成员。
  这不是包揽 Project/Renderer/Physics/所有服务的 Context。
- Panel 使用只读 `HierarchyReadView`：仅标题/Scope/输入许可、树拓扑与按行查询能力；
  const Scene 适配器只在本次主线程调用存活。行只持 ID/depth/source identity，label、
  span、ModelInstanceNode/组件引用只借到本次行绘制结束；不将整套源树复制成长期对象容器。
- InteractionSession 的 selection/drop/create/copy/delete/rename 方法**由 Controller 实现算法**，
  不是一组 `std::function` 转发回 EditorLayer。现有 `EditorCommandContext::target_resolver`
  是命令执行桥，仍可在 execute/undo 期间使用原 resolver；它不是 UI 操作回调，命令历史
  不保存指针。不得让 Controller 以 resolver 扩展出能调用宿主 draw/pump/任意服务的接口。
- 选择/源节点/右键/拖动开始需在原行交互检查点同步调用 Controller，再更新本帧观察值；
  不把全部选择动作推迟到下一帧。结构命令仍在原尾部安全提交点消费，不在 row 遍历中删对象。
  现有键盘 Duplicate、Create 菜单与资产 Drop 的提交时点要逐入口对照，不默认为“全部尾部”。
- 请求协议使用 `std::variant` 等明确类型：SelectObject/SelectSource/Clear、Navigate、
  BeginNameEdit/NameEditEvent、Create(kind/primitive/HierarchyCreateTarget)、Copy/Cut/Paste、
  Duplicate/Delete、DragBegin/DragPreview/DragDelivery。每个跨帧请求带原 EditorCommandScope，
  源节点另带 owner、source_path/当前 index 与实例身份；交付时重新解析，不依赖旧 index 自动获得 owner 权限。
- 拖动预览返回 `HierarchyDropPreview` 值（valid/reason/zone/target/changed），Panel 画线、
  游标及 Tooltip；Controller 复用 decode/batch_drop/Scene::can_reparent，交付只存值，
  最终整体校验并执行原单/批量命令。Preview 不提交，不建立第二套 TRS/Undo 算法。
- 重命名输入事件必须携带 activated/deactivated/Enter/Escape/changed/text，Panel 不调用
  process_inspector_name_item。该函数当前共享 `inspector_name_*` 与同一 EditSession，
  不能复制实现或创建第二会话。后续只针对这段共用名称编辑算法建立窄的 GameObjectNameEdit
  协调（保留原事务源、merge key、空文本/Escape/blur 语义），Hierarchy 与原 Inspector 入口复用，
  不搬整个 Inspector Header/Drawer；若尚未解决这一边界，必须标记重命名尚未迁完。
- 所有 Scene 修改通过原 CommandStack/EditSession；Revision/Dirty/命令结果政策留既有权威路径。
  Panel 不持有 GPU/任务/Scene/Component 所有权；Controller 不增加 GPU 资源所有权。

### 11.5 全部 Hierarchy 状态归属清单

以下名称去掉共同 `hierarchy_` 前缀时明确标注；当前位置 `EditorLayer.h:853–913`。
“每帧”值不进入 Session；Panel/Controller 都不得新建第二份 Selection、Scene Dirty、Revision 或 Play 状态。

| 当前状态（除特别标注，均有 hierarchy_ 前缀） | 新归属与有效期 |
| --- | --- |
| `renaming_game_object_id_`、rename_buffer_/rename_focus_requested_/rename_activated_ | Panel 名称输入展示；目标 ID 必须由 Controller 验证，切 Scope/取消/结束清除 |
| search_buffer_、component_filter_、filter_active_ | Panel 搜索/过滤展示状态；不写 Scene |
| visible_objects_、direct_matches_、visible_model_nodes_ | Panel 私有 projection 的派生 ID/index 集合；沿用当前每帧重算，不借此次引入缓存算法 |
| expanded_ids_、expanded_model_nodes_、force_open_ids_ | Panel 展开观察状态；source index 仅限当前实例，持久化用 source_path，模型变更重新解析 |
| reveal_id_/reveal_node_、restore_scroll_、restore_nodes_ | Panel 一次性定位/异步加载后的源路径恢复；Controller 只提供经过验证的 Reveal 路径值 |
| last_focus_id_、close_focus_ | Panel 双击聚焦展示历史；FocusRequest 带模式值给原 Scene 聚焦入口，不让 Scene 反向读 Panel 私有字段 |
| selection_anchor_ | Panel 范围锚点 ID，不是另一份选择；Controller 接收/返回更新后的锚点，按完整逻辑行选择 |
| pending_selection_id_、pending_ctrl_/pending_shift_ | Panel 鼠标按下/释放及拖动隔离的短期输入；Scope 变化/拖动/取消清除 |
| drawn_ids_ | Panel **完整逻辑展开对象顺序**；名称有误导但不能变成 clipper 本帧屏幕行集合；给 Controller 范围选择和导航借用 |
| context_target_、row_right_clicked_、right_click_available_、context_source_node_ | Panel popup/命中展示，target 带 Scope；Controller 执行时重验身份/权限 |
| observation_、restore_* | Panel 当前 Session 观察值/恢复值；通过现有 EditorSceneSession 输入输出，非 Scene 文件/Undo |
| close_observation_、session_closing_ | 保留宿主关闭阶段的**值快照**，关闭 live Scene 前 capture Panel；Session 写完再释放，不另存 Scene 指针 |
| flat_mode_、flat_depth_、局部 `rows`、visible_rows | Panel 绘制临时状态；可随扁平入口统一后消除，但不得本轮未验证就删旧分支 |
| drag_payload_、drag_assist_、drag_cancelled_、drag_hovered_ | Panel 拖动展示/计时/载荷字节；根 ID/Scope 由 Controller 生成验证；650ms/50ms 节流与取消语义不变 |
| drag_scene_generation_ | 当前仅 reset 写入、未见有效读取，标记遗留候选；后续迁移核实后删除，不升格为第二套 Scene generation |
| object_drop_、reparent_request_ | Controller Scope 化待提交值；后者当前仅 reset/消费、未见生产写入，先列遗留路径，迁移核实后清理 |
| duplicate_request_、delete_request_、multi_delete_requests_、paste_requested_/paste_parent_ | Controller 当帧提交状态；delete_request_ 当前仅 reset/消费未见赋有效 ID，不能假设它就是多选删除主入口 |
| clipboard_snapshots_、clipboard_scope_ | Controller 唯一对象剪贴板（子树值快照）；UI Editor/菜单共用；换 Scope 清除，无 Object/Component 裸指针 |
| save_prefab_request_ | Controller 对外 PrefabSave 意图（Scope+ID），原对话框/文件发布仍由共享 Prefab 集成消费 |
| `pending_prefab_source_links_`（无 hierarchy_ 前缀） | **不进 Panel/Hierarchy 私有任务队列**；保留 Project/Prefab 集成，按路径+Scope 值消费 Registry 完成结果 |
| cpu_samples_、stats_time_、stats_rows_/stats_drawn_、stats_rebuilds_/stats_search_rebuilds_ | Panel 私有诊断，保留 1024 样本/4 秒 Trace；Scope 变更清统计，不刷 Console |
| H:777 起 selection_/command_stack_/edit_session_/scene_revision_ 等权威；inspector_name_object_id_/before_/changed_ 与 inspector_name_transaction_ alias | 不迁成第二份。名称编辑元数据归共享 NameEdit 协调；edit_session_ 仍唯一，alias 当前实际指向它 |
| H:末尾 pending_model_drop_/pending_model_asset_drop_、模型拖入与材质/脚本/Prefab 资产请求 | 共享 Scene/Project 集成持有；Hierarchy 仅输出明确目标/Scope 的资产意图，不能把模型创建改成 Reparent 或引用替换 |

生命周期约定：构造只创建模块；set_scene/新 generation/reset scope 先结束或取消原共享编辑，再清操作与
观察 ID；Play Enter 仍在原 finish_edits 安全点结束编辑，阻止 authoring 命令；Stop/Undo 恢复后先
validate_selection 再 Reveal。Project Closing 先 capture 观察值，再取消载荷/未提交请求，最终 detach。
模型异步完成只在原主线程提交阶段改变 Scene，Panel 下次投影读取；不得把 AssetLoadJob 回调接进 Panel。

Prefab/Model/Material/Script 集成的暂缓边界是明确的：原选择/结构算法不得留在 Layer 由新 Controller
转发；但原 `create_prefab_from_game_object` 的磁盘事务、Project Registry 结果消费、材质持久化、
脚本挂载事务和 Scene/Hierarchy 共用 Model Drop 不在首个层级迁移中重写。
这些用有界的类型化结果在原宿主检查点连接；若实现时需要持续回调 Layer 的任意方法，说明边界未达标，
应先抽既有操作实现为窄共享服务，而非给 Controller 增加万能宿主接口。

### 11.6 后续具体迁移批次与完成门槛

1. **实质 Panel + 交互 Controller 垂直切片**：迁移 draw_hierarchy 的搜索/标题/child/clipper/导航/右键展示、
   append_hierarchy_object_rows/model_rows、rebuild_hierarchy_filter/hierarchy_object_visible、
   draw_flat_model_node/draw_game_object_node 和 draw_hierarchy_create_menu 的实际控件；
   同批将单/Ctrl/Shift/源节点选择、右键目标、Reveal/权限、输入路由协调移入 Controller。
   不接受只有 Panel 类名而仍调用 Layer 的 draw_game_object_node；保留 ImGui ID、选择检查点和诊断阶段。
2. **对象操作闭环**：迁移 hierarchy_selection_can_delete/request_hierarchy_delete_selection、
   copy_selected_game_objects/paste_game_objects_from_clipboard、create_hierarchy_game_object/
   create_game_object_from_snapshot、duplicate_selected_object/duplicate_object_with_command、
   delete_selected_object，以及 draw_hierarchy 尾部命令组合/错误处理。菜单与 UI Editor 改用同一 Controller；
   单次 Undo、无变化无历史、受保护对象/源节点禁用不变。名称编辑连同共用算法依赖一起解决，禁止复制事务。
3. **拖动闭环**：拆 start_hierarchy_object_drag/accept_hierarchy_object_drop 的 ImGui 展示与 Scene 决策，
   迁移 submit_hierarchy_reparent 及批量交付/世界误差 Trace；Panel 保留拖动预览/滚动/延迟展开，
   Controller 完整承担子树根、位置/Scope/TRS 预检与一次提交。既有 Project 模型载荷与延迟创建不重写。
4. **生命周期收口**：只改 set_contexts/set_scene、begin_new_scene_generation/reset_command_scope、
   restore/capture_editor_session、validate_selection、命令后选择、Play 收尾、begin_project_close 内
   与 Hierarchy 对应的调用，不搬整个 Play/项目关闭/Prefab 生命周期。移除旧字段/旧声明/旧实现，
   不保留 parallel path；头文件用前置声明/私有 Impl 降低真实依赖后再复测三组构建。

批次是后续授权单元，不是本轮自动继续执行；第一批必须形成可见主面板和真实选择控制，不能只完成叶子 helper。
每批以同样本配置对照功能/构建，行数下降仅是结构指标；构建变化需重新测量，不预填收益。

### 11.7 测试清单与已知未验收项

现有自动测试入口：SenTwinHierarchyPresentationTests（headless ImGui 行高/命中/状态/裁剪）、
HierarchyInteractionTests（单/Ctrl/Shift 跨 1000 行、右键、导航、文本/弹窗/失焦隔离）、
EditorSelectionTests、EditorHierarchyFilterTests、ReparentGameObjectCommandTests（含 Batch/负缩放/
奇异/循环/过期载荷/回滚/Undo/Assist）、ModelAssetDropTests（载荷/位置/射线）、
TransformHierarchyTests、PrefabDataTests；目标名前缀均为 SenTwin。
相关命令/生命周期回归还有 EditorCommandStack、CreateGameObjectCommand、DeleteGameObjectCommand、
DuplicateGameObjectCommand、EditorSceneManagement（含 Scene Session）、EditorProjectLifecycle、EditorPlayModeController 等，具体注册以 CMake 为准。
本轮没有迁移行为，不新建检查“文件组织”的测试，不把此前 14/21 项历史通过当本轮全量回归通过。
本轮执行的是三类构建与原文恢复后的构建，未重新构建/执行完整 Hierarchy 测试套件或真实 UI。

已知边界仍然成立：每帧重建逻辑行/搜索结果，非事件缓存；source selection 为 owner+index，Reimport
重排语义仍待验；源节点不能独立拖动/删除/改名/组件编辑。多选直接 Duplicate/改名/Save Prefab/指定父级
创建受限，Copy/Paste 另有现有支持范围；不支持多 Scene 编辑/模型解包。
历史独立小场景只真实确认单对象换父/移根/同级顺序/UndoRedo，未完成 sx1/多选长拖与全组合 UI 验收；
689 节点模型拖动未形成提交的疑点未消除。前一条用户已拒绝副本 Reimport、删除/UndoRedo/重新拖入，
本轮不执行这些操作。不得将设计文档、纯策略测试或构建成功称为真实鼠标/画面验收通过。

## 12. HierarchyController 实施（2026-10-21）

本轮按后续明确授权先落地 Controller，不同时提取 HierarchyPanel 或其他面板。
`src/editor/HierarchyController.h/.cpp` 已存在，以下为实际实现而非第 11 节接口草案。

### 实际迁移与接线

- 单/Ctrl/Shift、右键集合/主目标、源节点选择、失效目标清理，以及上下左右策略调用和 Shift 跳过源行，
  已接 Controller；范围输入仍是完整逻辑展开对象序列，不是 clipper 屏幕行。
- Controller 唯一持有范围锚点、对象剪贴板/Scope、重命名目标/Before/changed 值。
  Layer 对应旧成员已删除；UI Editor 的粘贴可用性与创建入口也复用同一个 Controller。
- copy/paste、创建及快照、单对象 Duplicate、规范化根集合删除、单/多对象移动的实际算法与提交
  已迁入 Controller。现有 Create/Delete/Duplicate/Rename/Reparent/BatchReparent/HierarchyCommandGroup
  继续执行，不新建命令替代实现，不在 UI 直接改场景后补记历史。
- start_hierarchy_object_drag 的完整顺序/根集合在 Controller::begin_drag；载荷编码仍用原策略。
  preview_drop 负责 Scope/位置/TRS 预检，submit_drop 交付时重新验证，再执行单或 Batch 命令；
  保留世界误差/对象数/Undo Trace，错误继续经原命令结果政策处理。重复删除 ID 先规范化。
- Prefab 拖入的读取/prepare/InstantiatePrefabCommand 已迁 Controller::instantiate_prefab。
  Model 的快照、父级/世界位置转换、Artifact UUID 绑定与 Create 命令已迁 place_model；
  不是 Reparent，也不替换现有模型引用。缺少 runtime 的对象仍保持 GameObject 语义，源节点只能只读选择。
- process_inspector_name_item 仅采集 ImGui 激活/失活/键盘/文本事件，调用 Controller::edit_name。
  Hierarchy 与 Inspector 共用该协调及原 edit_session_，保持原 Inspector source/merge key、
  空文本、Enter/blur、Escape 和一次 Undo 语义。没有第二套名称编辑事务。

Controller 每次调用只借用 Scene/Selection/CommandStack/EditSession/原 EditorCommandContext，
不持久保存它们的地址；头文件不 include EditorLayer，不用 friend、宿主回调或万能 Context。
命令执行用的既有 target_resolver 仍在宿主，实现现有领域命令桥；未被扩展为 Controller 的 UI/服务转发接口。
begin_new_scene_generation/reset_command_scope 调用 reset 清锚点、剪贴板和名称协调值，
宿主仍先收尾/取消唯一编辑会话。命令生命周期和实际 Scene/Project 权威没有转移。

### 仍留在 EditorLayer 的明确内容

- 实际 Hierarchy 绘制、过滤/扁平行投影、完整行/clipper、展开/滚动/Reveal、ImGui 命中、
  拖动预览绘制/计时、快捷键输入路由、当帧待提交值及原提交顺序；尚未提取 HierarchyPanel。
- 面板兼容入口（create/copy/paste/delete/duplicate/reparent/Prefab instantiate）现在是调用 Controller
  的薄接线，不再保留原业务实现。Scene 聚焦/Inspector 显示与命令后 Reveal 仍为跨面板宿主协调。
- Project Model 载荷解析、PersistentArtifactRegistry 的当前 Artifact UUID 解析、原 Scene/Hierarchy
  共享 pending_model_asset_drop_ 与 commit 时点、悬停 UI；Inspector 模型引用替换没有改成创建语义。
- Save as Prefab 的原生对话框/文件发布、Registry 后源关联、材质/脚本资产 Drop 与 Project 任务集成。
- 现有命令 resolver、Revision/Dirty、EditSession 生命周期、Session 关闭快照、Play/项目关闭流程。
  这不是完整 EditorLayer 解耦，也不宣称解决所有头文件传递依赖。

### 验证与结构记录

- EditorLayer.cpp：9785 → **9451** 行，直接 include 67 → **65**；
  EditorLayer.h：975 → **970** 行，include 73 → **74**。
  Controller.cpp/h 为 **308/84** 行。上述仅是结构指标，不代表性能或构建时间收益。
- SenTwinEditor Debug 构建通过。相关 9 项 CTest 覆盖 Selection、Interaction、Presentation、
  Filter、Reparent、ModelAssetDrop、CommandStack、PrefabData 和新增 HierarchyController。
  日志为 `build/hierarchy-controller-verified-build.log`、`build/hierarchy-controller-verified-ctest.log`。
- 新 Controller 测试使用真实 Scene 与既有命令、测试 resolver；覆盖跨行范围、右键多选、失效目标、
  源选择安全、导航、父子同时选中、批量移动/Undo/失败回滚/过期 Scope、重复删除 ID、删除 Undo/Redo、
  copy/paste/duplicate/create、名称提交/取消及 Model/Prefab 实例创建。
  内部错误注入后的危险历史阻止规则仍生效，测试显式断言后在独立用例边界清理测试历史。
- Controller 测试作为独立 CTest 入口复用 SenTwinPrefabDataTests 的 Scene 测试运行库/可执行文件
  （参数 `--hierarchy-controller`），避免为新测试再编译整套 Scene/Asset Runtime。
- **真实 UI 未执行**：没有宣称鼠标拖动、模型加载/RuntimeDetached 全生命周期、DPI、
  Scene/Project 切换和 Play/Stop 已完成桌面验收。此前 sx1/多选拖动/Reimport 源索引风险仍按第 11.7 节保留。

手动建议：独立项目检查 Ctrl/Shift/右键；F2 Enter/Escape；复制/粘贴/删除及 UndoRedo；
单/多对象换父/同级/移根与负缩放；Project Model/Prefab 拖入应新增实例；源节点不能删除/改名 owner。
涉及真实删除或 Reimport 仍需用户明确授权；本轮未执行此前被拒绝的资产操作。

## 13. 独立 HierarchyPanel 实施（2026-10-21）

`src/editor/HierarchyPanel.h/.cpp` 已落地，不再由 EditorLayer 保存展示状态再借给绘制函数。
本轮遵循现有行生成/过滤/缓存语义，没有增加树缓存、导入/加载或渲染算法；不迁移其他面板。

### 实际迁移

- 完整 `draw_hierarchy` 内容、`draw_game_object_node`、`draw_flat_model_node`、
  `append_hierarchy_object_rows/model_rows`、`rebuild_hierarchy_filter`、`hierarchy_object_visible`、
  创建/右键菜单、重命名输入、对象载荷绘制/接受、Model 放置提示均迁至 Panel。
  原 Layer 中这些绘制实现/声明、HierarchyFlatRow、筛选枚举和展示成员已删除。
- 搜索/过滤、匹配集合、逻辑行顺序、展开、源路径恢复、滚动/Reveal、聚焦历史、重命名输入缓冲、
  右键目标/命中、拖动字节/辅助计时/预览、当帧待提交值和有界统计现在由 Panel 私有持有。
  Scene 标题/窗口、child、popup、搜索/过滤/重命名控件及 object/source 的 PushID 保持原名字和作用域。
- Panel 复用 HierarchyPresentation/Interaction/Filter、Theme 和现有图标；
  Project 拖动类型字符串抽到 ProjectDragPayloads.h，EditorProjectPanel 的原常量名继续作为别名，
  字符串值不变，不引入新的载荷 ABI。
- 所有选择/名称编辑/创建/复制粘贴/删除/单批量移动/Prefab 实例创建仍调用同一 HierarchyController。
  名称编辑收尾/取消和 Model 父级放置合法性也交由 Controller，不在 Panel 直接写 Scene 或补记历史。
  Panel 不再调用 EditSession 的 commit/cancel 或 CommandStack::execute；只读取其状态用于展示。

### 借用与宿主边界

`HierarchyPanelFrame` 只含本面板需要的当前 Scene、唯一 Selection/Controller/CommandStack/EditSession、
执行用 CommandContext，以及标题路径/Dirty/输入许可/已解析 Model 载荷有效性等当帧观察值。
它不是宿主/全服务 Context，不包含 ProjectPanel、Renderer、Physics、AssetManager、任意服务回调。
Panel 的所有私有 helper 显式传入 frame；**没有 frame_ 成员或栈指针暂存**，调用结束即失效。
GameObject/Component/ModelInstanceNode、label/span 和临时 rows 均只在本次主线程绘制中借用，
Panel 常驻只保存稳定 ID、索引、字符串、Scope、计时与 Session 值；没有 Scene/组件/GPU 所有权。
Panel 不 include EditorLayer.h，没有 friend 或转发回整个宿主的回调集合。

Layer 现只组装 frame、调用 Panel 和消费少量跨模块值结果：Inspector 显示、Scene 聚焦、
UI Editor 旧拖动结束标记、材质/脚本资产请求、Save as Prefab、Model 延迟创建。
这些请求复制 Scope/ID/路径或原 ModelAssetDrag 值，不保存 payload.Data 地址。
材质/脚本和 Prefab 保存现在在 Panel 返回后、同帧 Inspector/Project 之前消费；
Model 仍提交到原 pending_model_asset_drop_，在原 draw_project 之后 commit。
这意味着共享资产处理/原生对话框不再夹在行绘制中；不是“内部指令时序字节级不变”，
同时输入多种操作及这些跨模块 Drop 的桌面组合仍待人工核对。
普通对象结构命令保持原行/键盘/尾部检查点；HierarchyStats 计时覆盖 Panel.draw，
不含返回后宿主消费的共享资产/对话框工作，不能和旧计时直接计算严格收益。

Session 仍用现有 HierarchyObservation（对象 ID、source_path、scroll_y），不改 schema 或 Scene 文件。
restore/reveal/force_open、Scene reset、Play 交互取消和项目关闭调用 Panel 的窄方法；
关闭前的观察值快照也由 Panel 保留，live Scene 清空后 Session 仍能捕获，再在新 Project 清理。
Selection、Scene Dirty/Revision、命令历史和唯一 EditSession 没有复制进 Panel。

测试发现并修正了 reset 后 ImGui 搜索输入缓存回填旧文本的边界：reset 只标记待清理，
下一次安全 draw 释放属于 Hierarchy 自己的 ActiveId/菜单及旧 InputText deactivation copy，
不在 ImGui 帧外操作 popup，不清除其他面板的文本焦点。它是 UI 状态生命周期清理，不是列表缓存算法。

### 构建、测试与剩余项

| 文件 | 本轮前行数 / include | 当前行数 / include |
| --- | --- | --- |
| EditorLayer.cpp | 9451 / 65 | 8459 / 61 |
| EditorLayer.h | 970 / 74 | 882 / 75 |
| HierarchyPanel.cpp | 不存在 | 1182 / 28 |
| HierarchyPanel.h | 不存在 | 150 / 7 |

Layer 减少 1080 行；新模块包含显式协议/生命周期接口，不能据此宣称总行数减少、构建或运行变快。
前两轮已有用户修改与正式命名迁移保留，没有 reset/checkout 或保存测试 Scene。

SenTwinEditor Debug 构建通过；相关 CTest **11/11 通过（9.20 秒）**，包括新增 HierarchyPanel、既有 Controller/Presentation/
Interaction/Selection/Filter/Reparent/ModelAssetDrop/CommandStack/PrefabData 及 BuildWorkflow。
最终日志：`build/hierarchy-panel-verified-build.log`、`build/hierarchy-panel-verified-ctest.log`。
Panel 测试作为独立 CTest 入口复用 Scene 测试程序（--hierarchy-panel），不重复编译全套 Runtime。
它实际运行完整 headless ImGui Panel：1000 个对象的可见裁剪、折叠后代排除、箭头与选择隔离、
展开 Session 恢复、关闭快照、语言切换窗口 ID、名称预览/Escape/共享事务、搜索、文本 Delete 隔离、
Scene/Project 清理及其他面板输入焦点保护；不是检查文件组织的测试。

**真实桌面 UI 未执行**：没有据 headless 测试宣布 DPI/最终视觉、长拖边缘滚动、悬停展开、
Model/Prefab/材质/脚本所有 Drop 组合或真实大型模型已验收。未执行用户此前拒绝的 Reimport/删除操作。
每帧展开行重建、搜索匹配重算及源节点 owner+index 在 Reimport 重排后的语义风险仍保留，
详见 hierarchy-final-acceptance；不把这次结构拆分说成新的性能缓存或完整 Unity Hierarchy 能力。

## 附录 A：完整类外成员定义索引

下表来自当前两个实现文件逐定义统计；重载保留重复行。L=EditorLayer.cpp，U=EditorUIEditorPanel.cpp。
行号指函数名所在行，多行返回类型可能位于其上一行。上述职责分组允许同一函数参与多个边界，不能将分组行数相加。

| 文件 | 行 | 成员函数 |
| --- | ---: | --- |
| L | 421 | `EditorLayer` |
| L | 455 | `set_contexts` |
| L | 551 | `set_scene` |
| L | 623 | `restore_editor_session` |
| L | 652 | `capture_editor_session` |
| L | 667 | `selected_game_object` |
| L | 675 | `selected_game_object` |
| L | 681 | `selected_mesh_renderer` |
| L | 689 | `selected_mesh_renderer` |
| L | 696 | `selected_model_instance` |
| L | 703 | `selected_model_instance` |
| L | 710 | `select_game_object` |
| L | 715 | `start_hierarchy_object_drag` |
| L | 740 | `accept_hierarchy_object_drop` |
| L | 781 | `reveal_hierarchy_selection` |
| L | 810 | `hierarchy_selection_can_delete` |
| L | 819 | `request_hierarchy_delete_selection` |
| L | 833 | `command_scene_id` |
| L | 837 | `current_command_scope` |
| L | 843 | `begin_new_scene_generation` |
| L | 890 | `command_context` |
| L | 900 | `scene_commands_allowed` |
| L | 907 | `authoring_edits_allowed` |
| L | 912 | `synchronize_project_lifecycle` |
| L | 935 | `reset_command_scope` |
| L | 989 | `cancel_active_component_property_transaction` |
| L | 1005 | `finish_active_edit_session_before_begin` |
| L | 1023 | `trace_editor_command_merge` |
| L | 1031 | `report_editor_command_result` |
| L | 1062 | `trace_editor_command_result_policy` |
| L | 1078 | `trace_editor_edit_session` |
| L | 1082 | `current_scene_revision_state_id` |
| L | 1086 | `record_scene_command_mutation` |
| L | 1101 | `restore_scene_command_state` |
| L | 1112 | `reconcile_active_edit_session` |
| L | 1140 | `begin_editor_edit_preview` |
| L | 1146 | `commit_editor_edit_preview` |
| L | 1150 | `cancel_editor_edit_preview` |
| L | 1154 | `apply_transform` |
| L | 1177 | `apply` |
| L | 1188 | `read_local_transform` |
| L | 1199 | `rename_game_object` |
| L | 1219 | `set_game_object_active` |
| L | 1236 | `set_game_object_layer` |
| L | 1251 | `validate_component_property` |
| L | 1277 | `write_component_property` |
| L | 1299 | `validate_script_component_snapshot` |
| L | 1322 | `write_script_component_snapshot` |
| L | 1339 | `add_component_for_command` |
| L | 1369 | `capture_component_for_command` |
| L | 1397 | `remove_component_for_command` |
| L | 1408 | `restore_component_for_command` |
| L | 1419 | `validate_material_reference` |
| L | 1454 | `write_material_reference` |
| L | 1493 | `validate_mesh_reference` |
| L | 1524 | `write_mesh_reference` |
| L | 1565 | `validate_model_reference` |
| L | 1595 | `switch_model_reference` |
| L | 1652 | `restore_game_object` |
| L | 1662 | `remove_created_game_object` |
| L | 1678 | `game_object_exists` |
| L | 1683 | `select_game_object_after_command` |
| L | 1703 | `capture_delete_subtree` |
| L | 1712 | `delete_scene_subtree` |
| L | 1723 | `restore_delete_subtree` |
| L | 1737 | `scene_game_object_exists` |
| L | 1742 | `capture_delete_selection` |
| L | 1754 | `apply_delete_selection` |
| L | 1782 | `mark_delete_scene_modified` |
| L | 1786 | `trace_delete_command` |
| L | 1800 | `capture_duplicate_source` |
| L | 1810 | `clone_duplicate_source` |
| L | 1820 | `restore_duplicate_subtree` |
| L | 1835 | `delete_duplicate_subtree` |
| L | 1847 | `restore_prefab_instance` |
| L | 1865 | `remove_prefab_instance` |
| L | 1875 | `prefab_game_object_exists` |
| L | 1879 | `select_prefab_instance` |
| L | 1883 | `apply_prefab_instance_state` |
| L | 1902 | `duplicate_game_object_exists` |
| L | 1908 | `capture_duplicate_selection` |
| L | 1920 | `apply_duplicate_selection` |
| L | 1943 | `mark_duplicate_scene_modified` |
| L | 1947 | `trace_duplicate_command` |
| L | 1962 | `query_reparent_location` |
| L | 1967 | `query_reparent_transform` |
| L | 1981 | `can_reparent_game_object` |
| L | 1987 | `reparent_game_object_for_command` |
| L | 2004 | `restore_reparent_state_for_command` |
| L | 2040 | `trace_reparent_command` |
| L | 2056 | `submit_hierarchy_reparent` |
| L | 2070 | `undo_editor_command` |
| L | 2081 | `redo_editor_command` |
| L | 2092 | `validate_selection` |
| L | 2120 | `set_scene_texture` |
| L | 2124 | `set_game_texture` |
| L | 2128 | `set_input_backend` |
| L | 2135 | `invalidate_runtime_input` |
| L | 2156 | `use_empty_runtime_input_asset` |
| L | 2177 | `request_runtime_input_asset_load` |
| L | 2198 | `select_project_runtime_input_asset` |
| L | 2217 | `pump_runtime_input_asset_loads` |
| L | 2257 | `refresh_input_routing` |
| L | 2322 | `set_scene_camera_matrices` |
| L | 2329 | `set_asset_load_progress` |
| L | 2338 | `set_runtime_background_tasks` |
| L | 2343 | `set_status_metrics` |
| L | 2348 | `set_asset_preview_bridge` |
| L | 2360 | `bind_asset_preview_session` |
| L | 2378 | `synchronize_asset_preview_session` |
| L | 2411 | `draw` |
| L | 2506 | `update_play_runtime` |
| L | 2675 | `scene_state_fingerprint` |
| L | 2736 | `mark_scene_saved` |
| L | 2743 | `record_external_scene_mutation` |
| L | 2763 | `remember_current_scene` |
| L | 2774 | `scene_modified` |
| L | 2778 | `detach_missing_current_scene_file` |
| L | 2794 | `handle_project_scene_event` |
| L | 2816 | `request_close` |
| L | 2836 | `take_close_confirmed` |
| L | 2840 | `begin_project_close` |
| L | 2923 | `process_scene_shortcuts` |
| L | 2981 | `start_player_build` |
| L | 3079 | `launch_built_player` |
| L | 3104 | `pump_player_build` |
| L | 3120 | `draw_build_settings` |
| L | 3164 | `draw_main_menu_bar` |
| L | 3273 | `background_tasks` |
| L | 3287 | `open_trace_log_directory` |
| L | 3310 | `open_project_directory` |
| L | 3329 | `setup_default_dock_layout` |
| L | 3350 | `draw_dockspace` |
| L | 3386 | `draw_toolbar` |
| L | 3480 | `play_enter_preflight_input` |
| L | 3549 | `finish_edits_for_play_enter` |
| L | 3556 | `capture_play_session_snapshot` |
| L | 3578 | `enter_play_mode` |
| L | 3761 | `begin_stop_play_mode` |
| L | 3801 | `restore_play_selection` |
| L | 3823 | `process_deferred_play_restore` |
| L | 3911 | `take_scene_restore_notification` |
| L | 3917 | `draw_viewport` |
| L | 4110 | `draw_scene_transform_toolbar` |
| L | 4237 | `scene_focus_position` |
| L | 4250 | `selected_scene_bounds` |
| L | 4283 | `active_scene_bounds` |
| L | 4310 | `take_pending_model_drop` |
| L | 4317 | `draw_game_view` |
| L | 4376 | `capture_runtime_input` |
| L | 4505 | `begin_rename_game_object` |
| L | 4522 | `append_hierarchy_model_rows` |
| L | 4543 | `append_hierarchy_object_rows` |
| L | 4564 | `draw_flat_model_node` |
| L | 4618 | `draw_game_object_node` |
| L | 4802 | `rebuild_hierarchy_filter` |
| L | 4873 | `hierarchy_object_visible` |
| L | 4879 | `draw_hierarchy` |
| L | 5416 | `copy_selected_game_objects` |
| L | 5442 | `paste_game_objects_from_clipboard` |
| L | 5481 | `draw_game_object_header` |
| L | 5540 | `draw_component_header` |
| L | 5588 | `inspector_picker_scope` |
| L | 5593 | `reset_inspector_pickers` |
| L | 5600 | `open_asset_picker` |
| L | 5631 | `draw_add_component_popup` |
| L | 5724 | `submit_inspector_component_commands` |
| L | 5739 | `set_game_object_active_with_command` |
| L | 5753 | `rename_game_object_with_command` |
| L | 5767 | `process_inspector_name_item` |
| L | 5853 | `draw_transform_component` |
| L | 5971 | `process_inspector_transform_item` |
| L | 6070 | `reset_selected_transform` |
| L | 6088 | `draw_model_component` |
| L | 6247 | `draw_mesh_renderer_component` |
| L | 6387 | `draw_missing_asset_warning` |
| L | 6413 | `draw_camera_component` |
| L | 6450 | `draw_directional_light_component` |
| L | 6536 | `draw_collider_component` |
| L | 6604 | `draw_ui_canvas_component` |
| L | 6653 | `draw_ui_rect_component` |
| L | 6694 | `draw_ui_image_component` |
| L | 6814 | `draw_ui_button_component` |
| L | 6855 | `draw_ui_text_component` |
| L | 6954 | `draw_rigidbody_component` |
| L | 7039 | `process_component_property_item` |
| L | 7144 | `execute_script_snapshot_command` |
| L | 7163 | `process_script_property_item` |
| L | 7255 | `refresh_script_inspector_manifest` |
| L | 7279 | `attach_script_type` |
| L | 7305 | `attach_script_from_path` |
| L | 7320 | `accept_script_drop` |
| L | 7331 | `draw_script_component` |
| L | 7547 | `hide_inspector_asset_preview` |
| L | 7553 | `draw_asset_inspector_preview` |
| L | 7690 | `draw_inspector` |
| L | 8113 | `draw_transform_gizmo` |
| L | 8269 | `commit_gizmo_edit_transaction` |
| L | 8295 | `select_scene_object_at` |
| L | 8419 | `draw_physics_debug_overlay` |
| L | 8608 | `draw_view_gizmo` |
| L | 8680 | `draw_project` |
| L | 8890 | `draw_project_diagnostics` |
| L | 9027 | `request_close_input_actions_editor` |
| L | 9039 | `draw_input_actions_editor` |
| L | 9214 | `draw_console` |
| L | 9227 | `assign_material_to_object` |
| L | 9275 | `assign_model_to_object` |
| L | 9309 | `accept_model_instance_drop` |
| L | 9333 | `model_drop_scene_position` |
| L | 9357 | `commit_model_instance_drop` |
| L | 9399 | `instantiate_prefab_from_path` |
| L | 9423 | `sync_selected_material_to_scene` |
| L | 9456 | `save_hierarchy_object_as_prefab` |
| L | 9489 | `create_prefab_from_game_object` |
| L | 9522 | `draw_hierarchy_create_menu` |
| L | 9579 | `create_hierarchy_game_object` |
| L | 9630 | `create_game_object_from_snapshot` |
| L | 9647 | `duplicate_selected_object` |
| L | 9654 | `duplicate_object_with_command` |
| L | 9667 | `delete_selected_object` |
| L | 9679 | `draw_new_scene_dialog` |
| L | 9705 | `request_new_scene` |
| L | 9723 | `request_scene_action_open` |
| L | 9742 | `continue_pending_scene_action` |
| L | 9762 | `draw_unsaved_scene_dialog` |
| L | 9807 | `create_named_scene` |
| L | 9822 | `save_current_scene` |
| L | 9847 | `save_scene_as` |
| L | 9884 | `open_scene_dialog` |
| L | 9891 | `open_scene` |
| L | 9926 | `pump_scene_load_request` |
| U | 17 | `cancel_ui_editor_drag` |
| U | 27 | `draw_ui_editor` |

头文件 25 个内联成员：`set_view_texture_sizes`、`scene_viewport_requested_size`、
`game_viewport_requested_size`、`set_scene_camera_speed`、`scene_viewport_size`、`game_viewport_size`、
`scene_view_render_required`、`game_view_render_required`、`ui_diagnostics_enabled`、`set_ui_diagnostics`、
`is_scene_viewport_hovered`、`is_scene_camera_input_blocked`、`is_scene_hand_tool_active`、
`hi_z_occlusion_enabled`、`scene_viewport_mouse_wheel_delta`、`scene_focus_requested`、`scene_focus_radius`、
`editor_grid_visible`、`editor_grid_base_size`、`queue_project_external_drop`、`selected_game_object_id`、
`selected_model_node_index`、`set_asset_preview_gpu_consumer`、`asset_preview_session`、`supports_scene_revision`。

匿名命名空间 10 个 helper：`component_mutation_command_result`（81）、`main_toolbar_height`（110）、
`path_from_utf8`（112）、`sanitized_scene_name`（121）、`choose_scene_file`（135）、`choose_prefab_file`（169）、
`draw_icon_button`（212）、`rotation_quat_from_matrix`（312）、`intersect_ray_aabb`（334）、
`runtime_compatibility_input_asset`（364）。`next_scene_document_identity`（79）是全 TU 原子状态，不是纯 helper。

## 14. Hierarchy 正式集成收尾（2026-10-21）

本节对照本轮开始时的工作区，不以 Git HEAD 对照：保留此前拆分、正式命名及其他用户修改。
没有迁移其他面板，没有改 Scene/Renderer/Asset 格式或异步模型提交阶段。

### 唯一入口与依赖方向

- 删除 Layer 中 11 个旧函数及声明：create_hierarchy_game_object、create_game_object_from_snapshot、
  copy_selected_game_objects、paste_game_objects_from_clipboard、duplicate_selected_object、
  duplicate_object_with_command、delete_selected_object、instantiate_prefab_from_path、
  reveal_hierarchy_selection、hierarchy_selection_can_delete、无调用的 begin_rename_game_object。
- 主菜单、Scene Prefab drop 和既有 UI Editor 操作直接调用同一 HierarchyController；
  不补一组新 Layer 转发 API。保留原 authoring、单对象复制、源节点/受保护对象和显式 UI 父级检查。
  Controller/已有命令仍是唯一操作实现，Panel 和其他入口不直接改 Scene 后补记历史。
- 移除 Layer.h 对 HierarchyObjectDrag.h、HierarchyCreatePolicy.h 的直接 include。
  它们由真正使用它们的 Hierarchy 模块依赖；不宣称这两个 include 减少等于编译瓶颈消失。
- Layer 保留 Panel/Controller 的实例与帧组装、值请求消费、Session、Selection 事件和生命周期通知。
  select_game_object / select_game_object_after_command 等原共享选择/命令 resolver 仍用于其他面板；
  Prefab 文件发布、Registry 后源关联和 Model Artifact 解析仍属跨模块宿主集成，不是第二份 Hierarchy 操作。

依赖为 Layer → Panel → Controller → 已有策略/命令/Scene；
两模块没有反向 include Layer、friend、任意宿主回调或万能服务 Context。
HierarchyPanelFrame 仅同步借用当前服务，没有跨帧 frame/节点/组件指针。
Scene、EditorSelection、CommandStack、EditSession、Revision 权威来源未复制。
Picking、Inspector 和 Hierarchy 仍读取同一个 selection_；命令 Reveal 仍展开祖先并请求一次定位。
Stop 恢复有效选择后也通知 Panel Reveal，不进行每帧抢滚动。

### 生命周期与取消

Scene Generation / Command Scope reset 清 Panel 观察状态和 Controller 临时值；
去掉 reset 前重复的 clear_anchor / clear_name_edit。
Play Enter 在原事务收尾后取消 Panel 交互，项目关闭先冻结 Session，再清交互，保留原资源关闭顺序。
cancel_interaction 现在也清右键/复制删除/粘贴/Prefab 等待处理值，
标记安全 UI 清理，并拒绝本次尚未释放的拖动重新生效。
Panel 对活动对象载荷重新验证 Scope 和源 ID：过期、源删除、Escape、失焦或非 authoring 均清拖动。
模型异步结果仍由现有 Project/Scene 生命周期提交，不归 Panel/Controller 所有。
Session restore / Reveal 只改观察值，不改 Scene Dirty/Revision 或 Undo。

### 本轮结构指标（物理行数、直接 include）

| 文件 | 开始行数 / include | 完成行数 / include |
| --- | --- | --- |
| EditorLayer.cpp | 8459 / 61 | 8388 / 61 |
| EditorLayer.h | 882 / 75 | 864 / 73 |
| EditorUIEditorPanel.cpp | 735 / 15 | 763 / 15 |
| HierarchyController.cpp / .h | 327 / 19；89 / 7 | 不变 |
| HierarchyPanel.cpp / .h | 1182 / 28；150 / 7 | 1192 / 28；150 / 7 |
| HierarchyControllerTests.cpp | 191 / 17 | 245 / 17 |
| HierarchyPanelTests.cpp | 121 / 11 | 159 / 11 |

Layer 主体合计减少 89 行，直接 include 合计 136 → 134（含 10 月 22 日补查修正）。
上述生产文件合计 11824 → 11773（-51）；两测试文件 312 → 404（+92）；
本轮 C++ 净增 41 行，没有新增生产文件，文档与日志不计入代码增量。
这些只是结构指标，不是行为正确性或运行性能收益。

### 独立性、构建与回归证据

独立 CTest 入口继续复用 SenTwinPrefabDataTests 的真实 Scene/现有命令和受控 resolver，
未引入 Layer。生成 vcxproj 有 119 个编译项，项目引用仅 ZERO_CHECK 与 SenTwinAssimpImporter；
实际 CL.read.1.tlog、link.command.1.tlog / link.read.1.tlog 中 EditorLayer.h/.cpp/.obj 命中均为 0，
Panel/Controller 实现与测试实际参与编译和链接，不是靠文件名断言独立性。

Windows、Ryzen 7 5800H（8C/16T）、31.86 GiB；VS2022/MSVC，Debug，
build/sentwin，SenTwinEditor，--parallel 6，暖缓存单次墙钟：

| 构建 | 秒 | 实际 C++ 重编译范围 |
| --- | ---: | --- |
| 本轮起点无修改 | 5.13 | 0 TU |
| 本轮 Layer.cpp/.h + UIEditor.cpp 实际改动 | 71.58 | 6 TU：EditorLayer、EditorUIEditorPanel、VulkanApp、VulkanRenderer、ImGuiLayer、VulkanRhiRenderer |
| 后续只改 HierarchyPanel.cpp 的 Editor 构建 | 15.65 | 1 TU：HierarchyPanel |
| 独立测试目标更新 | 23.57 | Panel + 两测试 TU |
| 最后仅补 Controller 测试断言 | 8.67 | ControllerTests |

构建串行执行，没有同时启动其他构建；VS IDE 保持打开，看到本构建复用的 MSBuild 节点，
未发现另一个 cl 编译任务。IDE 后台活动不可完全控制。这不是全量构建，
也不是同一改动的拆分前后 A/B，不能换算构建提速百分比。

SenTwinEditor Debug 构建成功，相关 CTest 最终 **11/11 通过，9.25 秒**。
新增真实 Controller 测试覆盖单对象换父、RootEnd、Above/Below 精确索引、同父多选顺序、
一次历史与 Undo/Redo、批量第二步失败回滚、删除中拖动失效、Project/Scene Scope、
源节点不继承 owner 删除/拖动/复制权限；复用原多选/复制/命名测试。
完整 headless Panel 新增活动 payload 的 Escape/失焦/过期 Scope/源删除清理，
以及同一 Selection Reveal 祖先且不改 Scene/history；原 Session/裁剪/焦点隔离测试继续通过。
日志：build/hierarchy-integration-baseline-build.log、hierarchy-integration-editor-build.log、
hierarchy-integration-final-editor-build.log、hierarchy-integration-tests-final-build.log、
hierarchy-integration-final-ctest.log。

### 人工验收与剩余限制

2026-10-22 补查：确认 11 个旧 Layer API 均不存在，独立测试编译/链接读取记录仍无 EditorLayer。
发现上一轮 Reveal 接在删除选择恢复，restore_play_selection 实际漏接；现已补上 Stop 恢复后的一次
reveal_selection 通知。没有新增选择状态、Scene 修改或命令历史。上表结构净值已包含这一行修正。
重新构建 SenTwinEditor Debug 成功，仅重编译 EditorLayer.cpp，墙钟 24.04 秒；
相关 CTest 再次 11/11 通过（9.82 秒）。该次构建与 CTest 部分重叠，不与上表串行样本计算性能收益。
Editor+独立测试目标的无源码修改合并构建为 13.07 秒，与单 Editor 无修改样本不是同一目标集合。
日志：build/hierarchy-integration-recheck-final-build.log、hierarchy-integration-recheck-ctest.log。
Stop 事件接线由源码检查/构建确认，Panel Reveal 的观察语义由已有独立测试覆盖；真实 Play/Stop 仍待手动验收。

本轮没有桌面 Editor 鼠标验收，没有真实项目删除/Reimport/自动保存，也没有 GPU Validation 结论。
未触及 GPU 生命周期/正式渲染路径；此次 headless ImGui 测试不是实际桌面操作证据。
继续保留原每帧投影/搜索重建和 ModelNode owner+index 身份重排风险，未扩展源节点编辑能力。

请在独立小场景验收：

1. 单选、Ctrl/Shift 跨滚动区范围、右键多选；Scene Picking / Inspector 同步，命令后定位不持续抢滚动。
2. 换父、上下边缘插入、移根、多选父子拖动；核对顺序、世界 Transform、单次 Undo/Redo。
3. 拖动时 Escape、切出窗口、源对象被删除；非法循环/负缩放不可表达时拒绝，源节点无 owner 编辑权限。
4. 创建/改名取消、复制/粘贴/删除 Undo；UI Editor 与主菜单入口无回归，文本输入时不触发对象快捷键。
5. 在测试项目保存/重开 Session，检查展开/滚动和 Dirty/历史；Play/Stop、Scene/Project 切换、关闭。
   模型拖放/异步完成与 Inspector 模型引用替换仍需真实模型组合验收，原项目不执行破坏性操作。

## 15. EditorLayer.h 编译依赖治理（2026-10-22）

本轮未继续迁移业务面板，实际边界和逐组保留理由见
[头文件依赖报告](editor-header-dependencies.md)。
EditorLayer.h 864 → 856 行，直接 include 73 → 75；
增加是显式补齐值类型依赖，不是通过隐式包含掩盖依赖。
ImGuiLayer.h 不再公开 EditorLayer 完整类型，14 个访问宿主的内联方法移入 cpp；
使用一个独占宿主指针形成编译防火墙，构造/析构位置和显式关闭阶段不变，没有共享状态副本。
两种待异步提交状态的定义、Physics/Runtime World 实现依赖移回 cpp。
时钟/Scene 恢复通知仅提取既有值定义，不改算法和格式。

同硬件、Debug、并行 6、同一条头文件注释探针：
实际重编译从 6 个生产 TU / 80.21 秒变为 3 个 / 34.24 秒；
恢复最终内容后构建 35.98 秒。暖缓存单次，不报告稳定提升百分比。
Renderer/App 后端的实际包含记录已无 EditorLayer.h，Layer 自身完整依赖成本未消失。
新的独立包含检查是 opt-in compile-only object 目标，不生成测试 exe、不依赖 PCH/unity。
本轮未做真实 UI/Play/Shutdown 验收，详细测试和剩余限制以报告最终记录为准。
最终独立包含检查通过，相关 CTest 16/16 通过（15.91 秒），包括原 Hierarchy 回归及
Runtime World、Scene Restore、预览会话和 Physics Session/Scene Bridge。

## 16. 独立 Hierarchy 的窗口 UI 回归（2026-10-22）

复用既有 Scene 测试程序、真实 Panel/Controller/命令及共用受控 resolver，增加约 400 行的专用
GLFW/ImGui 窗口夹具；没有引入通用 UI 框架或反向依赖 EditorLayer。
实际截图包含 Panel 的搜索、行、选择、改名结果、拖放目标/插入线和禁止提示；
完整行源鼠标序列已可靠提交换父/同级移动，未通过伪造 payload/直接调用 Controller 来替代鼠标。
固定临时项目、Dock、字体/DPI/主题和初始状态，不读取用户 Session、不保存测试操作。
23 个图像/几何/Scene/Selection/命令/Revision 检查点三次重复通过，超容差像素均为 0；
负向差异/证据自检正确拒绝 Hierarchy 中两像素细线，相关 CTest 18/18、Debug Editor 构建通过。
这是独立 Panel 的 ImGui 输入队列 + OpenGL 窗口回归，**不是完整 Editor Vulkan/OS 输入验收**。
运行、容差、基线更新规则和未覆盖人工项见 [UI 回归说明](hierarchy-ui-regression.md)。

## 17. Hierarchy 独立及依赖治理最终复核（2026-10-22）

本节是最新结论，前文的函数行号、测试数量和阶段指标保留为历史快照。
完整审查、固定集合净增量口径、构建日志和人工清单见
[最终复核报告](hierarchy-split-final-review.md)。

- Panel/Controller 的 106 个本地 quoted-include 闭包无 EditorLayer/ImGuiLayer，
  独立测试实际编译/链接记录无 EditorLayer；无 friend、宿主回调网或万能 Context。
  旧 11 个操作转发入口/对应状态已删除，不存在依附巨大类的 EditorLayerHierarchy.cpp。
- 操作继续走原命令/唯一 EditSession；Selection、Revision、Scene 和历史没有复制。
  PanelFrame 同步借用，宿主保留 Scope/Session/事件及共享资产生命周期协调。
- 实质拆分基线到当前：EditorLayer.cpp 9785 → 8426（-1359，13.89%），
  h 975 → 856；直接 include cpp 67 → 74、h 73 → 75。
  Panel/Controller 共 1758 行，固定八生产文件净增 316 行；这不是全项目总净增量。
  整个连续阶段缺少完整文件基线，无法可靠恢复精确总净值，不能混用当前 Git HEAD。
- 本轮生产代码无净修改，探针 SHA256 已恢复；单 Editor Debug 暖缓存串行测量：
  无修改 5.9653 s，Panel.cpp 注释 20.0589 s/1 TU，Layer.h 注释 37.6508 s/3 TU。
  原来经 ImGuiLayer.h 传播的三个 Renderer/App TU 不再重编译；不是单靠 include 数宣称收益。

本轮 Debug Editor/独立头检查/相关测试构建通过，**26/26 CTest 通过，37.31 秒，无跳过**。
真实 Panel 的 GLFW/ImGui/OpenGL 窗口截图回归 23 检查点通过；额外三次重复
18.62/18.71/18.92 秒，超容差像素均为 0；差异检测负向自检按保护阈值拒绝 600 像素细线并保留失败证据。
未改/重录基线，无遮罩。本轮查看了插入预览和非法循环 actual.png；完整 Editor Vulkan/OS 输入、
高 DPI、真实模型/跨面板拖放及 Play/切换/Shutdown 人工验收仍未完成，清单和运行号见报告。

**整个 EditorLayer 拆分尚未完成。** 当前 cpp 8426 行，未达到低于 3000 行的完成线。
剩余主体是 Inspector、Scene/Game/Gizmo/Picking、命令与文档适配、Prefab、
Play/Runtime、Project/异步提交、UI Editor/Input Actions 和关闭编排。
下一轮只按 Inspector Header → 逐 Component Drawer → 单一编辑事务协调推进；
具体函数和依赖见最终复核报告，不再以图标/只读边角提取充当主体进展。
Play 和项目关闭分别作为生命周期重构，不在本轮扩大迁移。

## 18. InspectorPanel 第一批展示边界（2026-10-22）

本轮接续未收尾实现，完成 Inspector 窗口、选择分流、GameObject Header、
组件顺序/折叠/通用标题和 Add/Remove 菜单 UI 提取；**不是整个 Inspector 拆分完成**。
名称 buffer、六个 picker、增删目标等展示状态归 Panel，原 Layer 对应状态/窗口实现已删除。
Name 复用同一个 HierarchyController/唯一 EditSession，Active/Layer 和组件增删复用现有命令。
增删返回带 Scope/稳定 ID 的值请求，宿主在 Panel 返回后的安全点重校验并消费。
只读 ModelNode 保留源身份，失效清选择、不进入 owner Header；明确 Select Owner 才切换目标。

Panel 不包含 EditorLayer，93 个本地 quoted-include 闭包和独立测试的实际编译/链接均无宿主依赖。
EditorLayer 仍保留复杂 Component Drawer、Prefab、Project 材质/预览/Script 菜单数据与共享编辑协调；
通过八个具名、仅当次有效的临时能力连接，不暴露整个宿主、不缓存回调或 Scene/组件指针。
具体能力和逐项删除条件见 [Inspector 提取记录](inspector-panel-extraction.md)。
五个资源 picker 引用访问器也是临时 Drawer 接线，随 Drawer 迁出删除，不新增通用 Context。

隐藏时原宿主事务 reconcile 继续运行；Panel 的失效校验在 Begin 前执行。
折叠/只读/资产分流会收尾自身实际拥有的 Inspector 编辑；按唯一会话 begin counter 和 ImGui 输入窗口
观察归属，不仅按 source tag 判断，避免结束 Hierarchy 共用来源的改名。观察值不是第二份事务状态机。
Session schema、窗口/控件/组件 ID、主题、DPI 和原组件排列保持；组件折叠仍在原 ImGui window storage。

上一验证快照到当前：Layer.cpp 8426 → 8180，h 856 → 836；直接 include 74/75 → 74/76。
Panel.cpp/h 308/93 行，新增测试 215 行；含前置未完成修改，不能冒充本次执行独立净差或性能收益。
Debug Editor/头检查通过，最终相关 **33/33 CTest 通过（30.77 秒）**，无跳过。
新增测试覆盖分流、只读、ID、顺序/折叠、名称/Active/Undo、增删值请求、隐藏/Scope/失效目标、
共享事务隔离和其他面板输入保护；原命令与 Hierarchy 窗口回归继续通过。
正式 Inspector 桌面/DPI/跨面板/切换关闭组合仍待用户验收，未操作用户真实项目或保存测试 Scene。
剩余主体仍是逐 Component Drawer 与编辑事务协调，不再继续边角提取或扩大本轮范围。

## 19. Camera / DirectionalLight 独立 Drawer（2026-10-22）

本批从第 18 节的 legacy.component 中真正移除 Camera/DirectionalLight 分支及 Layer 中两份旧绘制定义/声明，
由 InspectorPanel 直接调用独立 Drawer。只迁移原 3/8 项属性，标题、i18n label、ID scope、范围/速度/格式和单位保留。
Drawer 仅接值快照/稳定目标，返回固定大小的编辑操作数组，无 Scene/组件指针或宿主回调。

新增无状态 InspectorPropertyEditCoordinator，逐调用借用 Scene、原栈/唯一会话/context；
Registry 读权威值和校验，原 ComponentPropertyCommand 执行预览/提交/取消与通知。
原泛型 process_component_property_item 仅保留其他组件的 ImGui 适配，也委托同一协调器，
删除 Layer 的泛型 Before/PropertyId 缓存，不保留两份可运行事务算法。
Script Snapshot 与 Transform 专属流程仍在宿主；补齐 descriptor 目标/组件/操作判断，避免共同 Inspector source tag 导致会话误认。
名称协调也核对名称 merge key，不将旧名称缓存当作新属性会话的编辑权。

隐藏时 reconcile 仍在面板之前执行，失焦/选择变化收尾；Scope/对象/组件失效安全取消，
UI Editor drag 清理以 bool 意图返回宿主，不持有其 UI 状态。Session/Selection/Dirty/Undo 无副本。
新模块本地包含闭包 86 文件，无 EditorLayer/ImGuiLayer；三份独立首 include 检查与无宿主 Scene/命令测试验证边界。
本批 Layer.cpp/h 为 7972/826 行（起点 8180/836）；行数不是性能或正确性证明。
完整属性参数、原生 ImGui 控件与事务测试、最终构建结果和人工项见
[Drawer 边界记录](camera-light-drawer-extraction.md)。

本轮 Debug Editor/独立头检查构建成功，**36/36 相关 CTest 通过（31.25 秒）**，无跳过。
包括原 Property Registry/Property/TransformInspector 回归及新增 11 属性事务、通知/RenderData、
真实 ImGui FOV 拖动与数字输入、ColorEdit3 和分辨率 Combo 操作。独立测试编译/链接无 EditorLayer。
正式桌面/DPI/实际阴影画面和切换关闭组合未人工验收，不将 headless 控件测试冒充这些结果。

本批不是整个 Inspector 拆分完成。下一步仍应逐组件迁移，不将 Script/Prefab/预览或 Play/关闭作为无状态 UI 整块搬迁。

## 20. Transform Drawer 与唯一编辑会话（2026-10-22）

独立 TransformComponentDrawer 仅输出原九轴控件事件和 Reset；InspectorPanel 原生消费，
不再走 Layer 的 legacy.component。无状态 InspectorEditController 逐次借用原 Scene/栈/唯一会话/context，
协调 Inspector/Gizmo 的 Before、预览、提交、取消与来源/轴交接；不创建第二份事务或 Transform 状态。
Layer 删除原绘制、控件处理、Reset、Gizmo commit 和两套目标/Before/operation/changed 缓存。
原 TransformCommand、Scene 通知和 Local/World 数学复用，宿主保留 ImGuizmo 输入绘制与生命周期安全点。
隐藏面板前仍 reconcile；Scope/对象/组件失效取消，源节点只读，Gizmo取消后等待释放。

Layer.cpp/h 7972/826 → 7622/800，直接 include 75/76 → 76/76；新增 Drawer 80 行、Controller 182 行。
减少行数仅是结构指标，整体低于 3000 行的完成线仍未达到。Script Snapshot、其他复杂 Drawer、
Scene/Game/Picking、Prefab、Play/项目关闭及异步提交等仍需按实际依赖继续拆分，不扩大本批。
Debug Editor/独立头检查通过，最终 37/37 相关 CTest（30.84 s）通过。
新增测试夹具空 optional 断言已修正并重跑，未跳过；headless ImGui 与受控 Gizmo矩阵测试
不冒充正式桌面鼠标、DPI 和生命周期组合验收。范围、日志及人工项见
[Transform 提取记录](inspector-transform-extraction.md)。

## 21. Model / MeshRenderer 独立 Drawer（2026-10-22）

本批删除 Layer 两种旧 Drawer 定义/声明与 legacy 分支，Panel 原生绘制；
两个 Picker 状态仍归 Panel，删除对应宿主访问器。无状态 InspectorResourceController
借用 Scene/原栈/唯一会话及既有 Context，复用三种引用命令与 Runtime Reference 路径。
Scene 原资源替换入口也委托同一协调器，异步提交/Generation/GPU 生命周期没有转交 Drawer。
展示快照不持有组件/runtime 指针；替换后重读，ModelNode 仍只读，Picker 按 UUID/Scope 校验。
Model Artifact-only 语义与原源文件类型规则复用；无新 Mesh Picker，无新加载/渲染算法。
原内联 Material 参数迁出但保留既有非事务语义，不宣称完整材质属性协调已完成。

Layer.cpp/h 7622/800 → 7266/794，直接 include 76/76 → 75/76。
行数仅是结构指标，未达到整体低于 3000 行的完成线。
本批 Debug Editor、三个新增独立首 include 检查及相关测试构建成功；
最终 42/42 CTest（35.49 s）通过，无跳过。初次缺三个测试 EXE 已补建并完整重跑。
headless ImGui Panel 的 Picker/Enter/Clear/Undo 和失效检查通过，
正式桌面跨窗口拖放、DPI、真实模型加载与切换关闭组合仍待用户人工验收。
剩余 Script/UI/Physics Drawer、Prefab/预览/资产编辑和宿主生命周期仍按实际依赖继续，
不扩大本批。完整边界、日志、验证限制和手动清单见
[Model/Mesh 提取记录](model-mesh-drawer-extraction.md)。

## 22. Rigidbody / Collider Drawer（2026-10-22）

独立 Box/Sphere Collider 共用值快照 Drawer（各 7 项），Rigidbody Drawer（14 项）；Panel 原生调用。
扩展现有无状态 PropertyEditCoordinator 的 Registry 读取，不新增物理 Controller/事务/历史。
删除 Layer 两份旧实现及声明、三个 legacy 分支、两个废弃前置声明；Physics 可视化和生命周期仍归宿主。
Drawer 公开头不传播组件/PhysicsWorld 实现，无 Component/Body 指针或运行时所有权。
ID、单位/范围/默认值、Header Layer、只读 Sleeping、Play 锁与原命令/通知和组件约束保留。
Combo 复用既有 discrete 编辑意图，Popup 选择提交一次原命令，不新增物理能力。

Layer.cpp/h 7266/794 → 7112/788，直接 include 保持 75/76；未达到整体低于 3000 行完成线。
Debug Editor/独立头检查和相关 45/45 CTest（35.82 s）通过，无跳过；真实 Scene/物理描述、
28 属性事务、headless 控件和保存重开已自动验证，正式线框/DPI/跨面板/生命周期组合仍待人工验收。
剩余 UI/Script Drawer、Prefab/预览/资产编辑、Scene/Game/Picking 与宿主生命周期未扩大迁移。
完整范围、证据和人工步骤见 [物理 Drawer 记录](physics-drawer-extraction.md)。

## 23. Canvas / Rect / Image / Text / Button Drawer（2026-10-23）

UIComponentDrawers 独立五类类型化绘制函数，接纯 authoring 值/稳定 Scope 与 ID，输出原属性/资源意图；
不依赖 EditorLayer、组件或 GPU 实现，没有新的运行时资源/会话所有权。
Panel 自持 Texture/Font Picker，删除宿主访问器；Layer 五份旧绘制与声明/legacy 分支和通用 picker helper 已删除。
现有 PropertyEditCoordinator 增加有 Scope 校验的读取，ResourceController 复用 Texture/Font 原属性命令。
32 普通属性、资源 Missing/default、原控件/ID/范围/格式及 Play 锁保留；Font 按钮按本次要求补接原 Project 拖放，未新增控件。
UI Editor、预览字体/纹理缓存、事件/点击计数、异步提交与退休仍归原宿主/服务；不冒充已完成这些生命周期重构。

Layer.cpp/h 7112/788 → 6725/770，直接 include 75/76 → 71/76；行数仅结构指标，未达到整体低于 3000 行完成线。
Debug/独立头检查和 55/55 相关 CTest（34.95 s）通过，无跳过；真实 ImGui 控件、受控会话联动、布局命中和保存重开已自动验证。
正式 UI Editor 拖动/缩放、跨窗口资源拖放、字体/纹理实际显示与 DPI/生命周期组合待用户人工验收。
剩余 Behavior/Script Drawer、Prefab/预览/资产编辑、Scene/Game/Picking、UI Editor 与 Play/项目关闭生命周期未扩大迁移。
边界、限制与清单见 [UI Drawer 记录](ui-drawer-extraction.md)。

## 24. Script Inspector Drawer（2026-10-23）

本批删除 Layer 原 Script Drawer、process_script_property_item、execute_script_snapshot_command、
attach_script_type/accept_script_drop 实现及对应声明和仅为 Script 保留的 picker scope helper。
ScriptComponentDrawer 独立绘制十种类型字段、绑定 UI、编译/运行/诊断信息，输出拥有值的请求；
Panel 原生调用并自持 Picker，删除 legacy.script_drop 与 script_picker 宿主访问器。
ScriptInspectorController 复用 Manifest、Registry、原 ScriptSnapshot 属性命令与 AddComponentCommand；
Scene/Hierarchy 的外部 attach 入口也交同一协调器，不另建编译或模型/资源系统。

Layer 仍保留原编译服务刷新、源文件定位调用、命令 resolver/Scene 通知和生命周期安全点，
Manifest 缓存的 refresh/cancel 在宿主固定阶段执行，隐藏面板也更新；程序集发布/等待 Stop 完全由原服务决定。
缓存按已发布 Project/Compile Generation、路径与 availability 刷新；epoch/Scope 拒绝旧属性/Picker，
源文件 Registry 在操作时重验。没有万能 Context、friend、反向 Layer include、后台捕获 Drawer 或 Managed 所有权。
旧 Script Before/PropertyId/目标/changed 缓存和两个旧事务别名删除，唯一会话 descriptor 仍是编辑状态权威。

Layer.cpp/h 6725/770 → 6346/734，直接 include 保持 71/76；Panel.cpp 444 → 500。
新增 ScriptComponentDrawer cpp/h 155/35 行，ScriptInspectorController cpp/h 158/45 行。
SenTwinEditor Debug/独立头检查构建成功，最终 65/65 CTest（47.84 s）通过，无跳过。
行数仅是结构指标，整体 Layer.cpp 低于 3000 行完成线仍未达到。
独立测试目标不链接 Layer，首 include 检查排除宿主、编译服务和 Managed Runtime 实现。
自动回归和正式桌面人工结果严格区分；完整日志、限制和脚本/UI/Physics 联合人工清单见
[Script Drawer 记录](script-inspector-extraction.md)。
Behavior Drawer、Prefab/Asset Inspector/预览、Scene/Game/Picking、UI Editor、Play/项目关闭与异步生命周期仍暂留，
本批不继续扩大迁移，整个 Inspector 拆分尚未完成。

## 25. Project Asset Inspector（2026-10-23）

独立 AssetInspectorPanel 持有预览绑定/相机/路径与材质输入展示状态，不持有 Scene、Undo、GPU 或服务所有权。
InspectorPanel 只负责原窗口与 Scene/Project 选择分流；Material 编辑请求由原 Project 服务重验并保存、发 Registry 事件，
Scene 同步函数原样迁出至 AssetInspectorActions。组件资源替换仍走原命令。
原 PreviewService/应用 Session 的 CPU completion、GPU 提交和退休继续宿主运行，隐藏仅停新请求/解除可见绑定。
旧 Layer 四份资产函数、展示状态、三个 legacy 回调及旧 Frame editable_material 字段均删除。
资产/项目切换清理旧 Material 输入及 deactivation，防止同名控件跨目标提交。

Layer.cpp/h 6346/734 → 6117/719，include 71/76 → 70/75；仅结构指标，整体 3000 行完成线仍未达到。
Debug/独立头检查通过，最终 75/75 CTest（61.81 s）通过，无跳过；Texture/Model 真 GPU Validation 各 0 条验证错误。
独立头/无 Layer 链接测试及真实 GPU 夹具与正式 UI 人工项分开记录；详见
[Asset Inspector 分离记录](asset-inspector-extraction.md)。
剩余 Behavior、Prefab、Scene/Game/Picking、UI Editor 及 Play/Project 生命周期未扩大迁移。

## 26. Inspector 正式集成收尾（2026-10-23）

Behavior 十项现有控件与 Prefab 展示/命令协调独立，新增 InspectorObjectController 复用原增删/Script 命令。
最后四个 legacy 回调和 Layer 对应实现、泛型属性薄入口、Manifest/脚本绑定转发已删除。
Layer → Panel → Drawer/协调器 → 原命令/领域服务；不反向 include、无 friend/万能 Context/回调网。
Panel 持展示状态，宿主只借用绑定并协调 Project/UI Editor 等模块；共享 Selection/Revision/EditSession/CommandStack、
编译/异步结果/GPU/Play/关闭生命周期继续原权威。未将职责换成 EditorLayer 的另一个成员实现文件。

Layer.cpp/h 6117/719 → 5753/704；直接 include 70/75 → 67/74。Inspector 历史起点 8426/856，
cpp 累计减少 2673 行，仍高于全计划 3000 行完成线。当前关联模块 3300 行不是新增量；本轮精确源码/测试/CMake 净 +170 行，
更早各批完整净增缺起点快照，不能用脏工作区 HEAD 差异恢复。

Debug/首 include 独立头检查通过；无 Layer 链接的 Scene/命令测试 tlog 无 Layer.h/cpp/obj。
最终确认 77/77 相关 CTest（67.74 s）通过，无跳过；实际 ImGui/OpenGL 窗口输入、13 截图/几何/Scene/Selection/历史/Revision 联合断言通过。
这不是正式 Vulkan Editor/OS 鼠标验收；抽查截图发现原有长路径挤压右侧资源按钮，仍记录，不掩盖。
构建单样本的无修改/实现修改/头修改分别 6.888/14.325/37.133 → 5.505/15.178/59.342 s；
Panel.cpp 一 TU、Layer.h 三 TU 的范围未变，没有实测提速结论。

剩余宿主职责：Scene/Game/Gizmo、UI Editor、Scene/Project 文档协调、Play/关闭与共享服务生命周期。
完整代码量、计时条件、截图基线限制、已知风险及人工验收清单见 [Inspector 集成收尾](inspector-integration-final.md)。
正式人工结果尚未取得，本轮停止，不继续迁移 Play Mode 或关闭流程。

## 27. InspectorPanel 审计后的接线补齐（2026-10-23）

以计划第 13 节重新扫描后的工作区为起点，原 Layer 已迁 Drawer 不重复迁移。
Panel 实际保持窗口/选择分流、空态/只读态、Header、组件顺序/折叠/标题与增删菜单、跨帧展示状态。
Active/Layer 构造与提交交现有 InspectorObjectController，借稳定 Scope/ID，复用原命令；Name 不另建事务。
隐藏前按 begin counter 观察归属，清状态前验证共享会话的 Scope/目标/组件，不结束未观察的 Hierarchy 名称编辑。
Object/Prefab 失败保留取消意图，Prefab 结构替换后停止详情；独立用例通过真实 ImGui Revert 输入和 Scene/历史断言检查。

Layer.cpp/h 仍 5753/704，include 67/74；Panel.cpp/h 524/80 → 531/80，include 27/12 → 26/12。
新增的失效保护不以压缩行数规避约 500 行目标和超过 700 行复审警戒线。
Debug/独立头检查及 78/78 CTest（68.91 s，无跳过）通过；共享测试 tlog 无 Layer.h/cpp/obj。
Script 展示数据组装、资源/UI Picker 编排暂留 Panel，借现有专责协调器执行，未把编译/资源/GPU/Project 生命周期迁入 Panel。
四类宿主值意图仍属明确跨模块接线，替代归属/删除条件及正式人工未验收项见 [计划第 14 节](inspector-split-plan.md#14-inspectorpanel-当前迁移与接线补齐2026-10-23)。
这是本批 Panel 接线/回归完成，不是 Inspector 全部拆分完成；本批停止等待人工测试。

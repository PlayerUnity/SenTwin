# SenTwin Inspector 正式集成收尾

基线：2026-10-23 的集成与后续外壳复核。Inspector 展示与编辑协调已独立并接入宿主；正式 Vulkan Editor 人工验收尚未完成。这不是整个 EditorLayer 拆分完成。[EditorLayer 职责总览](editor-layer-responsibilities.md)记录宿主边界；材质内容行为以后续[材质工作流](material-workflow-integration.md)为准。

## 边界与删除清单

依赖方向：EditorLayer → InspectorPanel → 各 Drawer/领域协调器 → 原命令、Scene/Registry 与唯一 EditorEditSession。
Project Asset 编辑请求 → 原 EditorProjectPanel 保存/Registry 事件；Preview → 原应用服务。

- 删除 InspectorLegacyDrawers 及 finish_edit、prefab、component、add_items 四个宿主回调，不留另一条可运行路径。
- 删除 Layer 的 inspector_add_items、inspector_add、draw_inspector_prefab、draw_inspector_behavior、draw_inspector_component、process_component_property_item。
- 删除 refresh_script_inspector_manifest、attach_script_from_path 薄入口；Manifest refresh/cancel 留在原编译结果提交后的宿主固定阶段，隐藏 Inspector 不停处理。
- 新增无状态 InspectorObjectController，复用 Add/RemoveComponentCommand 和 ScriptInspectorController；InspectorPrefabSection 复用原 PrefabInstanceCommand；BehaviorComponentDrawer 只搬迁现有十项控件及类型化操作。
- Panel 自持 Name 输入、全部 Picker、展示失效观察与资产预览交互状态。Drawer 不持有跨帧 Component/Scene/RenderData 指针。Frame 的服务均为同步调用借用，不存储整个宿主，也无 friend 或反向 include。
- Layer 只组装当帧借用/值、调用 Panel、接线 Project 资产保存/源码定位与组件请求，协调 UI Editor drag 清理及共享生命周期。没有旧 Inspector API 逐项转发网。
- Scene/Selection/Revision/CommandStack/EditSession 仍为原权威对象；Name 复用已有通用改名协调，Gizmo 与 Inspector 继续借用同一会话。领域 resolver、编译服务、运行 UI 计数、GPU 上传/退休与关闭流程不迁入 Panel。
- 保留窗口名、控件 ID/原 ID 作用域、控件顺序、默认折叠、范围/精度、Session 与原提交阶段；ModelNode 不获得 owner 编辑权限。没有新增模型、物理、脚本或 Prefab 能力。

## 保留的接线和替换条件

同帧 Frame 仅借用领域服务；不把完整宿主、Scene/组件地址或 Frame 捕获给后台。Panel 隐藏仍做失效处理，宿主在各面板之前统一 reconcile 共享会话。对象或 Scope 失效、Script epoch 换代时只处理本会话；失效 ModelNode 不降级为 owner 编辑。
可能替换子树的 Prefab Revert 结束当前详情；Remove 返回 ID/类型请求，在安全点执行，不能一边使用组件引用一边删除。

| 接线 | 保留理由及后续收窄条件 |
| --- | --- |
| `component` | 宿主按 Scope、选择和源权限重验，再交原 ObjectController。替换入口必须保留同一执行安全点。 |
| `cancel_ui_drag` | 宿主清 UI Editor 原 drag/resize 状态，包括失败时已产生的取消。由 UI Editor 提供窄取消入口后才能迁移。 |
| `script_sources` | 原 Project 源码定位服务负责处理；Script 元数据刷新与编译结果提交仍在宿主固定阶段，隐藏 Panel 不停止。 |
| `asset_edit` | 交 Project 保存、身份重验和 Registry 通知，不改走 Scene Undo，也不由 Panel 写盘。 |
| Script 与资源/Prefab 展示编排 | Panel 组装当帧展示值和 Picker，执行算法仍在各 Controller/Section。只有独立入口具备相同 Scope/epoch、只读与重读保障后才收窄。 |

终审快照：Panel.cpp/h 为 **531/80** 行，直接 include **26/12**；Layer.cpp/h 仍为 **5753/704** 行、直接 include **67/74**。这些是当时数据，不是当前行数或性能结论。Panel 约 500 行是审查目标，超过 700 行应检查是否再分职责，不按行数人为压缩；也不为削减 include 造巨型中转头。
终审 **78/78** 相关 CTest 通过，原截图基准未重录；当时的暖缓存单样本为无修改 6.64 s、Panel.cpp 15.15 s、Panel.h 46.58 s、Layer.h 40.68 s，不能证明编译提速。证据日志前缀为 `build/inspector-panel-close-review-`。
原拆分方案、首批提取、终审逐项表与历史量测可在提交 `a31b2c3a` 的 `docs/` 中查阅。

## 结构对比

统计为物理行（含空行/注释）及直接 include 指令，不能据此证明行为或性能。

| 项目 | 本轮开始 | 本轮结束 |
| --- | ---: | ---: |
| EditorLayer.cpp 行数 | 6117 | 5753（减少 364，5.95%） |
| EditorLayer.h 行数 | 719 | 704 |
| cpp 直接 include | 70 | 67 |
| h 直接 include | 75 | 74 |
| InspectorPanel.cpp / h | 498 / 97 | 524 / 80 |

Inspector 计划起点的已记录历史快照为 Layer.cpp/h 8426/856、include 74/75；当前分别为 5753/704、67/74。
cpp 累计减少 2673 行（31.72%），但这只是历史结构对比，不是整个工作区净代码量。
仍高于整体计划 **3000 行** 完成线。剩余 Scene/Game/Gizmo、UI Editor、文档/项目协调、Play/关闭等职责不在本轮扩大迁移。

当前关联模块代码量（cpp/h；包含之前已存在的 Inspector Model/辅助模块，不将全部宣称为本轮新增）：

| 模块 | cpp / h |
| --- | ---: |
| InspectorPanel | 524 / 80 |
| InspectorEditController | 148 / 34 |
| InspectorPropertyEditCoordinator | 183 / 32 |
| InspectorPropertyEdit | 13 / 26 |
| InspectorResourceController / ResourceEdit | 215 / 28；仅 h 21 |
| InspectorObjectController | 95 / 26 |
| InspectorPrefabSection | 39 / 20 |
| InspectorComponentMenu | 57 / 26 |
| EditorInspectorModel | 86 / 53 |
| TransformComponentDrawer | 53 / 27 |
| CameraComponentDrawer | 18 / 10 |
| DirectionalLightComponentDrawer | 35 / 9 |
| ModelComponentDrawer | 49 / 15 |
| MeshRendererComponentDrawer | 46 / 15 |
| RigidbodyComponentDrawer | 42 / 18 |
| ColliderComponentDrawer | 41 / 15 |
| UIComponentDrawers | 94 / 20 |
| ScriptComponentDrawer | 155 / 35 |
| ScriptInspectorController | 158 / 45 |
| ScriptInspectorModel | 184 / 61 |
| BehaviorComponentDrawer | 110 / 9 |
| AssetInspectorPanel | 246 / 39 |
| AssetInspectorActions | 23 / 22 |

上述模块合计 **3300 行**，不是新增量。本轮以开始时文件内容/计数为基线，生产代码净 -71 行，测试净 +225 行（含共享测试 dispatch +2），CMake +16 行，源码/测试/构建合计 **净 +170 行**；文档、PNG/JSON 夹具另计。
开始时工作区已有 980 条修改记录；没有所有早期 Inspector 批次新增/修改文件的完整起点快照，**全历史批次的精确净增量无法可靠恢复**。不拿 Git HEAD 差异或现存模块总量冒充该数据。

## 构建及独立性

VS2022 x64 Debug，build/sentwin，target SenTwinEditor，parallel 6；Ryzen 7 5800H（8 核/16 线程）。没有并行运行其他编译或测试。
使用文件 mtime 触发同一实现文件/头文件增量，不是全量构建。各条件一次样本，未做统计显著性结论。

| 条件 | 收尾前 / s | 收尾后 / s | 实际生产 cpp 重编译 |
| --- | ---: | ---: | --- |
| 无修改 | 6.888 | 5.505 | 无 |
| InspectorPanel.cpp 触发 | 14.325 | 15.178 | InspectorPanel.cpp |
| EditorLayer.h 触发 | 37.133 | 59.342 | EditorUIEditorPanel.cpp、ImGuiLayer.cpp、EditorLayer.cpp |

同一条件范围未缩小，头文件样本反而更慢；目前没有数据证明编译提速。链接、代码生成、系统缓存等未分别计时，不推断唯一原因，不把 include 下降当收益。
日志：build/inspector-final-baseline-{nochange,implementation,header}.log 与 build/inspector-final-after-{nochange,implementation,header}.log。

SenTwinEditor、SenTwinPrefabDataTests、SenTwinEditorHeaderChecks Debug 构建成功，日志 build/inspector-final-build.log。
头检查禁用 PCH/Unity，新 ObjectController、Behavior、Prefab 各自首 include 独立编译；集成头检查也断言 EditorLayer 不完整。
共享 Scene/命令测试目标不链接 EditorLayer.cpp，实际 compile/read/link tlog 的 EditorLayer.h/cpp/obj 匹配为 0；源码模块无反向 include、friend 或 legacy 回调。

## 实际 ImGui 输入回归

复用已有 GLFW/OpenGL/ImGui 隐藏原生窗口设施，不新建通用自动化框架。
固定 1000×1200、Dock Inspector [320,0,680,1200]、Inter-Regular.otf 14px、DPI 1、English、EditorTheme::apply(1)，固定 ID、组件值、初始选择和展开状态。
项目位于 build/sentwin/Testing/InspectorUi/FixtureProject，只供串行测试使用；每次输出目录使用独立时间戳，IniFilename=null，不读取/保存用户 Session，不自动保存操作后的 Scene。

真实 ImGui 鼠标/键盘队列 → Panel 控件/意图 → 原协调器/命令；每帧通过 OpenGL 后端绘制，glReadPixels 保存实际窗口（不是离屏场景图）。
它是实际 ImGui 输入测试，**不是 OS SendInput，也不是正式 Vulkan Editor 桌面验收**。

13 检查点覆盖初始 Missing、Name 提交、Active、Transform 拖动、Camera FOV、连续输入 Escape 取消、Light、Material Picker UUID 绑定、Box Collider 增删、Ctrl+Z/Y 及受控属性写失败。
同时断言真实 Scene 属性、Selection、Undo/Redo 条数、Revision/next_revision/Dirty、会话状态、失败前后完全不变及 Scene 文件未被保存；快捷键经测试宿主的输入路由处理，不直接调用命令冒充鼠标成功。
失效 Scope、删除目标、只读组件请求另有控制器回归，明确不是鼠标覆盖。

截图无遮罩：每通道容差 12，全图坏像素比例 0.001，Inspector 保护区域 0.0002；几何、状态也与固定夹具比较。
失败保留 actual/diff PNG、输入序列、geometry、state、comparison/failure JSON。Evidence 测试在 Inspector 内注入两像素彩线，验证全图阈值可接受时，保护区仍拒绝并留下差异证据。
新基线经 --record 显式建立，不是改前/改后的历史像素兼容证明。初次复跑发现临时路径带时间戳造成资源路径变化，改为固定测试项目后重新建立基线，未扩大容差或添加遮罩。
首轮 Transform 测试 resolver 缺失已修正；旧 Panel 假回调的允许提交/中断断言改为真实事务和命令回归，没有绕过失败后宣称通过。

相关 CTest 首次完整通过 77/77（71.64 s）；最终头检查补齐后的确认轮 **77/77 通过，67.74 s，无跳过**，包括现有 Hierarchy 窗口回归、属性/事务、资源、Script/UI/Physics、Prefab 与预览回归。
Inspector 常规无 record 跑两次通过（直接执行与 CTest），Evidence 自检通过。
证据目录：

- build/sentwin/Testing/InspectorUi/17927257952732274：独立复跑。
- build/sentwin/Testing/InspectorUi/17927258542573494：CTest 13 检查点。
- build/sentwin/Testing/InspectorUi/17927258702777070：故障注入/差异证据自检。
- build/sentwin/Testing/InspectorUi/17927263455374654、17927263580973970：最终确认轮常规/故障注入证据。
- [Inspector 基准](../tests/editor/fixtures/inspector-ui)：13 张 PNG 与配套 JSON；只提交经审阅的基准，不提交运行生成的 actual/diff 图。见[截图归档规则](hierarchy-ui-regression.md#哪些截图应提交)。
- build/inspector-final-regression.log、build/inspector-final-confirmation.log；build/sentwin/Testing/Temporary/LastTest.log。

原 Texture/Model 真 GPU 夹具再次通过：各 0 条 Validation 错误，各 2 条 loader/environment 错误，保留环境诊断，不称所有 Vulkan 输出完全干净。这不等于正式 Inspector GPU Preview 人工通过。

## 已知限制与人工验收清单

窄 Inspector 的长资源路径与同行 Select/Clear 按钮存在原有挤压/裁剪，当前截图可见；本轮保留布局，不以此宣称视觉全部正确。基准绑定本机路径、字体和 GPU/驱动环境，迁移环境需审阅差异，不能自动覆盖基准。

以下未执行正式 Vulkan Editor 人工验收。使用独立项目副本，不自动保存测试操作；真实删除/Reimport 仍需明确目标和授权：

1. 在 Scene/Hierarchy/Project/只读 ModelNode 间切换；折叠/隐藏再打开 Inspector，检查无旧控件/Picker、源节点不能改 owner。
2. Name/Active、Position/Rotation/Scale、Camera/Light 连续拖动/数值输入，Enter/失焦提交、Escape 取消、无变化；每次一次 Undo/Redo，检查 Scene 与 Picking。
3. Gizmo 与 Inspector 交替编辑，选择变化/模态弹窗时收尾；父子、负/非均匀缩放与 Bounds/Picking 不变。
4. Model/Material/Texture/Font/Script 选择、清除、Missing、跨 Project 拖放；加载途中 Undo、快速换目标，无过期绑定。
5. 增删组件及约束、Behavior/Script/UI/Physics 属性；检查 UI Editor 联动、阴影/物理更新和历史。
6. Project Material 保存与组件资源替换区分：前者不进入 Scene Undo，后者可 Undo；预览旋转/缩放/Resize/隐藏和真实 GPU 图像。
7. 高 DPI、中文字体、不同 Dock/窄面板，检查 ID/焦点/键盘隔离与路径按钮裁剪。
8. 删除目标、Scene/Project 切换、Play/Stop、脚本程序集换代及在途资源关闭组合，检查 Trace 和资源退休；这些是验证项，不在本轮迁移生命周期实现。

到此停止，等待人工反馈，不继续 Play Mode 或关闭流程重构。

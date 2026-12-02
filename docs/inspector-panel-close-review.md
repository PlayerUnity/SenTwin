# InspectorPanel 外壳、展示状态与依赖边界最终复核

日期：2026-10-23。基线：当前未提交工作区，不是 Git HEAD。

## 结论与范围

本轮完成 **InspectorPanel 外壳、展示状态及已落地相关依赖治理的收尾审查**，不是整个 Inspector 拆分完成。
当前没有发现需要新增修复的本轮重构问题；最终审查没有修改生产源码、CMake 或测试实现，只补充文档和验证证据。
开始有 992 条工作区修改/未跟踪记录，未暂存、提交、清理或回退用户变更。

“相关依赖治理”的已落地范围是 Header 命令构造迁出后删除失用 include、模块不反向依赖宿主、公共头独立编译检查。
此前提出的进一步 EditorLayer/Inspector 公共头专项降耦，因尚未收到手动验收确认而未实施；
本轮不能将它追记为完成，也没有改前/改后 A/B 编译提速结论。本报告补全当前四组增量基线，供后续治理使用。
不通过终审名义扩大为渲染、模型加载、资源生命周期或 Play/关闭流程重构。

## 十一项审查

| 项目 | 源码证据与结论 |
| --- | --- |
| 1. 展示状态确属 Panel | InspectorPanel.h:66–78 实际保存名称 buffer/ID、Add/Remove 展示目标、六个 Picker、Scope 字符串、输入清理标志、会话 begin counter/Script epoch 观察值和 Asset 子面板。组件折叠保留原 ImGui storage，不另建第二份折叠数据库 |
| 2. 宿主无重复状态 | EditorLayer.h 未保留上述 Inspector buffer/Picker/菜单状态，只有 inspector_panel_ 等真实模块。new_scene_name_buffer_ 属于新建 Scene 弹窗，不是 Inspector 副本；共享 preview/Revision 桥也不是面板展示副本，不误删 |
| 3. 越界业务 | Panel 不调用 Manifest::load、编译发布、资产序列化保存或 GPU 分配/退休。ScriptInspectorController::refresh 仍由 Layer 固定阶段调用，版本变化时同步读 Manifest；Project Material 保存算法仍在 EditorProjectPanel；Preview/GPU pump 仍由应用/渲染桥负责。Panel 仍组装 Script 展示值、查 Registry 并编排资源动作，属于明确暂留责任，不称纯无状态视图 |
| 4. 临时接口 | Frame 是当次 Panel 专用借用，不持久保存整个 frame/Scene/组件地址；四类返回值均有明确同帧消费者和替换条件，见下表。没有逐控件宿主回调网。Frame 含多个领域借用，仍需约束扩张，不称完全无依赖 |
| 5. 非伪拆分 | Layer::draw_inspector（4283–4324）只组装视图、调用 Panel、消费跨模块值意图；具体控件/事务/命令协调在现有专责模块。没有 EditorLayerInspector.cpp 或将全部算法返调 Layer 的旧 API；共享领域 resolver 留在宿主是原命令执行桥，不是 UI 回调网 |
| 6. 700 行警戒线 | InspectorPanel.cpp 实测 531 行，未超过 700；仍复审其 Script/资源/Prefab 编排，约 500 行不是机械通过指标。EditorLayer.cpp 5753 行，未达到整个计划低于 3000 行完成线 |
| 7. 无规避措施 | 没有新增 .inl、多份 InspectorPanel 成员实现文件、巨型中转头、friend、全局服务定位器或万能 Host。已有紧凑多语句写法仍在，本轮未为降低统计行数压缩代码；531 行也不意味着所有职责已收敛 |
| 8. 原命令复用 | Name → 现有 HierarchyController::edit_name → RenameGameObjectCommand/原会话；Active/Layer → 已有 InspectorObjectController → 原 SetGameObjectActive/LayerCommand；Add/Remove → 原 Add/RemoveComponentCommand（Script 添加继续原 Script Controller），不先改 Scene 再补历史 |
| 9. 唯一事务 | EditorLayer.h:626 唯一在用 edit_session_ 传给 Hierarchy、Inspector、Gizmo/UI Editor。EditorTransaction 是兼容类型别名。名称 Controller 仍有共用名称协调缓存，但没有 Inspector 专属第二份会话/历史 |
| 10. 隐藏与失效 | Panel::draw 在 validate/reset 清观察值前判断自身观察到的会话，再调用 validate_target 校验 Scope/对象/组件，Script epoch 换代取消旧编辑；隐藏/只读/选择变化按原安全点收尾。Layer::reconcile_active_edit_session 在所有面板之前继续执行；Scene/Scope/Play reset 和 Preview 关闭前 hide 的顺序未改。自动用例通过，不据此保证所有桌面竞态已验收 |
| 11. 公共头独立性 | 现有 HeaderChecks 禁 PCH/Unity，19 个单独 TU 本轮强制重新编译成功；集成头首 include Panel 并断言 EditorLayer 不完整。共享 Scene/命令测试实际 compile/read/link tlog 中 EditorLayer.h/cpp/obj 匹配为 0，无宿主链接依赖 |

结构操作：Prefab Revert（包括已进入命令阶段后的失败）返回 stop_drawing，当前详情立即结束；其他可能改引用的命令后按 ID 重新读值。
Remove 先生成 ID/Type 请求、跳过待删组件 body，再于 Panel 返回后宿主原安全点执行；不在正在使用组件引用时删除。
无效 ModelNode 清失效身份并返回不可用分支，不能退化成可编辑 owner。

## 已迁出、暂留与服务所有权

已落地模块：InspectorPanel 的窗口/Header/菜单/展示状态；独立 Transform、Camera/DirectionalLight、Model/MeshRenderer、
Rigidbody/Box/Sphere Collider、五类 Runtime UI、Script、Behavior Drawers；InspectorEditController、
InspectorPropertyEditCoordinator、InspectorResourceController、InspectorObjectController；AssetInspectorPanel/Actions 和 InspectorPrefabSection。
这份清单包含前面各批的累积成果，不将其全部算成本次终审新增。

本次 Panel 实施批实际补齐的是：Active/Layer 命令协调移入既有 ObjectController、隐藏目标/Scope 校验、
失败分支取消标记传播、Prefab 替换安全及独立回归。终审未发现新的重构缺陷，未继续搬迁其他职责。

没有遗留在 EditorLayer 的复杂 Drawer 实现；但以下职责尚未全部收敛：

- Panel::script 仍组装 ScriptDrawerData、Runtime 状态和 Manifest/Registry choices；绑定/字段算法已在 ScriptInspectorController。
- Panel::draw 中仍有 Model/Mesh、Texture/Font Picker 的 read/action/重读展示编排，执行算法在原 ResourceController。
- Prefab read/draw/apply 在 Panel 编排，具体展示/命令在原 Prefab Section；源文件发布、关联与项目同步仍属原服务。
- MeshRenderer 内联 Material 参数仍通过 apply_material_values 直接更新现有材质值，不具备完整 Scene Undo/资产保存语义。
  这是已记录的旧行为，不是本轮引入或本轮修复；不称所有 Inspector 属性都已命令化。
- Gizmo、UI Editor、共享命令 resolver、生命周期 reconcile、Project/Scene、Play/关闭及异步结果提交仍在原权威模块。

### 窄接口与删除条件

| 当前接线 | 实际归属 / 保留理由 | 后续替换或删除门槛 |
| --- | --- | --- |
| result.component | Layer 同帧重验选择/source/Scope，调用既有 ObjectController | 已有协调器能在同一尾部安全点完整承担目标与权限验证后才收窄；不能为删除接线提前 Remove |
| result.cancel_ui_drag | Layer 清 UI Editor 原 drag/resize 展示值 | UI Editor 自身提供窄取消入口并接管原状态后替换；不能丢弃失败时已经产生的取消 |
| result.script_sources | Layer → Project 原源码定位服务 | 原定位能力可被独立借用并同步切换所有调用者后替换；不另造平台 Host |
| result.asset_edit | Layer → Project 原保存、重验与 Registry 通知 | 原保存服务具备独立窄入口和同等身份校验后替换；不能改走 Scene Undo 或 Panel 自己保存 |
| Panel::script 展示组装 | 当前帧 Scene/Manifest/Registry 值，交原 Script Drawer/Controller | 后续归现有 ScriptInspectorModel/Controller 的窄展示读取能力；实际接入并通过 epoch/Scope/只读回归后删除原组装 |
| 资源/UI Picker 编排 | 同步借用 Scene、ID、原 ResourceController，Picker 状态仍在 Panel | 按领域提取有实际职责的展示适配，接通唯一生产路径后删旧编排；不为行数创建薄转发类 |
| Asset/Script/Behavior Frame 字段 | 当帧借用或值快照；texture resolver 是原 Handle bridge | 不能机械删除真实依赖；禁止扩大为所有服务的万能 Context，不能保存跨帧指针或后台捕获 Panel/frame |

### 保留的较重头依赖

- EditorLayer.h 仍以值持有 EditorProjectPanel、HierarchyPanel、InspectorPanel、ScriptInspectorController 和共享服务状态，
  并实现原命令 resolver 接口；这些要求对应完整类型，不应仅为 include 数量破坏析构/生命周期。
- InspectorPanel.h 以值持有 AssetInspectorPanel、PickerState，Frame 按值包含原 EditorCommandContext；
  Result 的 optional/vector 还需要具体值类型。当前 12 个 include 不是“无耦合”，但也不能全部用前置声明替换。
- ScriptComponentDrawer/Controller、Preview 及 Property/Resource 公开类型仍有传递依赖；部分较重依赖可以进一步评审，
  不能以本次独立头编译通过推断最小依赖已经实现。
- 没有新建 PImpl。尚无测量证明某个局部 PImpl 能带来值得引入分配/间接访问的收益；不为每个小类加 PImpl。

## 规模及直接 include 的变化

物理行含注释/空行，include 按所有直接源码指令统计，不等于完整包含闭包或编译成本。
“Panel 批前”采用计划第 13 节及当时模块快照，“终审后”取当前文件，不采用 Git HEAD。

| 文件 | Panel 批前 行 / include | Panel 实施后及本次终审后 行 / include |
| --- | ---: | ---: |
| EditorLayer.cpp | 5753 / 67 | 5753 / 67 |
| EditorLayer.h | 704 / 74 | 704 / 74 |
| InspectorPanel.cpp | 524 / 27 | 531 / 26 |
| InspectorPanel.h | 80 / 12 | 80 / 12 |
| InspectorObjectController.cpp / h | 95 / 9；26 / 5 | 135 / 10；34 / 5 |
| InspectorEditController.cpp / h | 148 / 6；34 / 3 | 158 / 6；37 / 3 |
| InspectorPrefabSection.cpp / h | 39 / 5；20 / 5 | 47 / 5；20 / 5 |

Panel.cpp 去掉 GameObjectPropertyCommands.h，原命令依赖移入真正构造 Header 命令的 ObjectController.cpp；
没有消灭实际业务依赖，也没有将它隐藏进通用中转头。
本次终审开始/结束的上述十个生产文件 SHA-256 一致，**终审生产代码净改动为 0**；没有无关 include/声明清理。
更早整个 Inspector 多批完整净增缺起点快照，不以脏工作区 HEAD 差异伪造数据。

## 构建测量

同一机器 Ryzen 7 5800H（8 核/16 线程），Windows x64，VS2022/MSVC，build/sentwin，
SenTwinEditor Debug、parallel 6。BUILD_TESTING=ON、SENTWIN_BUILD_TESTS_BY_DEFAULT=OFF，四次只构建 Editor，不构建全部测试/安装。
多配置生成器；没有以 CMAKE_BUILD_TYPE 推断当前配置。
测量前仅发现五个 MSBuild 常驻节点，没有 cl/link/cmake 在编译；未并行运行其他编译/测试，未关闭用户 IDE，OS 背景负载未完全受控。

按顺序每条件一次：无修改；只触发 Panel.cpp；只触发 Panel.h；只触发 Layer.h。
探针仅修改指定文件 LastWriteTimeUtc，内容 SHA-256 不变，finally 在确认内容未被外部修改时恢复原时间戳；不改用户源码再做 Git 回退。
墙钟含生成器检查、managed 增量检查、原 native 编译/链接和部署。四组日志均没有 CMake 重新配置/生成。
这些是当前暖缓存增量样本，不是全量构建，不是 A/B 治理收益试验；parallel 6 也不等于每个 TU 六线程。

| 条件 | 墙钟 / s | 生产源文件实际重编译 |
| --- | ---: | --- |
| 无修改 | 6.6366 | 无 |
| InspectorPanel.cpp | 15.1469 | InspectorPanel.cpp |
| InspectorPanel.h | 46.5805 | EditorUIEditorPanel.cpp、ImGuiLayer.cpp、InspectorPanel.cpp、EditorLayer.cpp |
| EditorLayer.h | 40.6814 | EditorUIEditorPanel.cpp、ImGuiLayer.cpp、EditorLayer.cpp |

日志：build/inspector-panel-close-review-{nochange,panel-cpp,panel-header,layer-header}-20261023.log。
生产头仍有实际扇出，尚不能证明编译提速。过去三组历史样本缺同轮 Panel.h 基线且单样本波动明显，
不计算严格提升百分比，不拿 include 或行数变化代替收益。更不承诺运行时 FPS 变化。

## 自动验证与证据

- SenTwinEditor、SenTwinPrefabDataTests、SenTwinEditorHeaderChecks **Debug 构建成功**，parallel 6。
  日志 build/inspector-panel-close-review-debug-20261023.log。
- HeaderChecks 的 19 个既有首 include TU 本轮以无内容改动的时间戳触发重新编译，完成后恢复时间戳；
  UNITY_BUILD OFF、DISABLE_PRECOMPILE_HEADERS ON。不是只看旧的 up-to-date 结果。
- 本轮相关 CTest **78/78 通过，67.71 s，无跳过**，日志 build/inspector-panel-close-review-tests-20261023.log。
  覆盖 Header/Panel、各 Drawer、属性/引用命令、共享事务、Hierarchy、Scene/项目/Play/恢复相关现有回归，
  不宣称全项目 197 项或所有正式桌面交互均完成。
- 新增于 Panel 批的独立用例保留：空选择/失效、资产分流、源节点只读/失效、Play 锁、Name/Active Undo/Redo、
  组件顺序/折叠/约束、隐藏 Picker/Scope/目标失效，以及鼠标事件 Revert → 原 Prefab 命令 → 真实子树替换和本帧停止绘制。
  失败取消传播采用明确受控事务，不冒充跨面板 UI Editor 鼠标测试。
- 固定真实 ImGui/OpenGL Inspector 13 截图/几何/Scene/Selection/Revision/历史联合回归再次通过，
  build/sentwin/Testing/InspectorUi/17927400689879350；故障差异证据自检通过，17927400817858081。
  未重录基准、未加遮罩或放宽阈值。输入是 ImGui mouse/key 队列，不是正式 Vulkan Editor/OS 输入。
- 共享测试 compile/read/link tlog 中 Layer.h/cpp/obj 匹配为 0；没有为了独立测试间接链接宿主。
- 既有 Texture/Model 真 GPU 夹具本轮各 0 条 Validation 错误，各 2 条 loader/environment 诊断照实保留。
  本轮没有更改 GPU 路径；这些不是正式 Inspector Preview UI 已人工通过的证据。

## 已知限制、手动未验收与交接

未收到上一批正式手动验收通过反馈，也未在本次运行正式 Vulkan Editor 手工操作。
长资源路径挤压 Select/Clear、缺 Preview request 时资产属性提前返回、MeshRenderer 材质参数非事务路径、
已有名称协调 Before/changed 缓存、尚参与编译但未接入当前生产编辑路径的旧 EditorTransformEditTransaction，仍按旧问题保留。
不在终审中顺手修改这些产品/历史行为或删除旧测试。较大公共头依赖、Frame 借用面和 Script/资源展示编排仍是后续治理内容。

请在独立项目副本手动检查，不自动保存测试操作，不对原资产执行删除/Reimport：

1. 空选择、普通对象、Project 资产、只读/失效 ModelNode 切换；无效源节点不能出现 owner 编辑入口。
2. Name Enter/失焦/Escape、Active/Layer、组件顺序/折叠/增删约束与一次 Undo/Redo，检查 Scene/Hierarchy 同步。
3. 编辑或 Picker 打开时隐藏、换目标、切 Scene/Project；确认无旧提交、其他输入框不被清除。
4. Prefab Revert/Unpack、Undo/Redo，与 Inspector/Gizmo/UI Editor 连续编辑交替；失败不残留 drag。
5. 正式 Vulkan Editor 跨面板拖放、高 DPI/中文/Dock/窄面板、真实 GPU Preview、Play/Stop 和关闭组合。

结论限定为本批外壳/展示状态和已落地依赖边界的复核，不是整个 Inspector 拆分完成。
至此停止，不实施后续 Header 专项降耦或其他面板迁移，等待用户确认。

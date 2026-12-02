# SenTwin Inspector 实质拆分计划

更新：2026-10-23。状态：本轮审计与收尾边界基线；不实施大规模迁移，不声明拆分完成。

**当前终审以第 15 节及收尾记录为准；第 14 节记录 Panel 实施，第 13 节保留该批之前的准确审计基线。第 1–12 节保留 2026-10-22 的历史设计快照，**
其中“尚未实施”、旧行号和临时接口不是当前实现状态。不能据其重复迁移已独立模块。

2026-10-22 设计范围（历史）：

本轮只新增本文，不改变生产代码、构建配置、UI、命令、资源格式或生命周期。
目标是将 Inspector 的展示、编辑协调和资产展示从 EditorLayer 中实际分离，
保持单一 Scene、Selection、Revision、CommandStack 和 EditSession。
Hierarchy 已完成独立，本轮不重新实现它的选择、改名或结构命令。

## 1 审计依据和基线

已核对 AGENTS.md、editor-layer-responsibilities.md 的职责及最新收尾段落、
hierarchy-split-final-review.md，以及当前 Inspector、事务、Picker、脚本元数据、
Preview 和 Project 材质保存路径。旧职责文档的早期行号仅为历史快照，本文以当前文件为准。
正式名称为 SenTwin；程序和 API 使用 SenTwinEditor、SenTwinHub、SenTwinPlayer、
SenTwin.ScriptCore、sentwin 与 SENTWIN。新资产命名遵守 asset-naming.md。

开始审计时工作区有 915 条 Git porcelain 记录，包含品牌迁移和已有业务修改。
不以 Git HEAD 代替本次起点，不还原、暂存或提交这些修改。

物理行包含空行、注释；直接 include 为源码指令数，包含条件编译中的指令，
不等于传递依赖数量或编译耗时。quoted/angle 只表示语法，不将 angle 全部视为标准库。

| 文件 | 物理行 | quoted include | angle include | 直接 include 合计 |
| --- | ---: | ---: | ---: | ---: |
| src/editor/EditorLayer.cpp | 8426 | 54 | 20 | 74 |
| src/editor/EditorLayer.h | 856 | 62 | 13 | 75 |

本轮生产文件 SHA-256：

| 文件 | SHA-256 |
| --- | --- |
| EditorLayer.cpp | C1371A5C043F438991B79B7695AC302061A67F2805D1EBE09E3DA84F7BC5E84B |
| EditorLayer.h | 45A51F8AA73A315B3705F0CBC9EAA856DD5538C33755A708E1E4B4CD6E8FE4B5 |
| EditorTransaction.h | 88C6538F89DAE551EE40AE9FA47CC7B70C50D92E1068651E3C3C5DBCDB9F06ED |
| EditorTransaction.cpp | 737D7FE8D072B13ED3F6996B2A0D2045B9E6C28D8FE3692863A77DF285DE325A |
| HierarchyController.cpp | 9C904E1E74ED17A99483DC65DDEB3A85CC9518CFE84BC0DEEDC4D32BB9C72802 |
| EditorProjectPanel.cpp | 2938062189ADDB361043BA13DA66A95C2488A37718CA8F70B2CE70B97A00F55C |
| CMakeLists.txt | 1EF113F9D485218E7806C9199EC2250B2130DD09367B2D3A45846A6847803976 |

EditorLayer.cpp 4279–6815 是 Header、Drawer、属性协调、Preview 和 draw_inspector
集中的 2537 行物理区间。draw_inspector 自身为 6394–6815，共 422 行。
这些数字不是可直接删除行数：其中有共享操作、业务写入和待独立处理的 Prefab 分支。
调用方、resolver 和关闭接线也在此区间之外。整个 EditorLayer 小于 3000 行仍是总计划目标。
本轮没有重新测量构建时间；Hierarchy 报告中的测量不可算作本轮 Inspector 收益。

## 2 当前执行顺序与入口

EditorLayer::draw（2147）在同一宿主帧中执行：

1. pump Player Build、Runtime Input 资产加载、Preview Session CPU 结果。
2. Play 延迟恢复、Project 生命周期和 Scene Load 结果提交。
3. reconcile_active_edit_session、输入路由、快捷键、脚本外部刷新。
4. 菜单、文档弹窗、Dock、工具栏、UI Editor、Scene、Game。
5. 再次输入路由，Hierarchy，然后 Inspector，再 Project。
6. commit_model_instance_drop；Input/Build Settings；最多消费 64 个 Preview GPU 待提交结果。
7. Console、诊断、任务和状态栏。

Inspector 不是每帧唯一的编辑来源；Gizmo、UI Editor、Hierarchy 和菜单也提交命令。
迁移不得将结果处理放进可见性分支，或因重排 draw 改变同帧交互和事务先后关系。

draw_inspector 的实际分流顺序：

1. 在 ImGui::Begin 前校验六个 Picker 的当前 Scope/组件存在性。
2. 窗口不可见时暂停 Inspector 模型预览并结束绘制。
3. Project 资产预览优先；Model/Texture 正常预览分支返回，Material 继续向下显示编辑器。
4. 无编辑 Drawer 的 Project Asset 显示只读信息；Play 非 authoring 状态仅显示只读对象/Script。
5. Project Material 编辑与保存分支。
6. 验证 Scene 选择，无目标显示空态；有效 ModelNode 子选择显示只读源节点后返回。
7. Prefab 状态/Revert/Unpack，GameObject Header，各组件，Add 菜单，最后提交 Remove 请求。

不能把分流简化为“所有资产都有同样的大预览”，也不能将源节点选择回退为可编辑 owner。
Preview 无请求时当前函数返回 true，可能提前结束后续资产属性展示；这是现有路径边界，
不是已修复或保证应当如此的产品结论。

## 3 实际迁移函数

下表位置均为当前 EditorLayer.cpp 的定义起始行。目标模块为设计，不代表文件已创建。

| 当前函数或分支 | 起始行 | 建议归属及边界 |
| --- | ---: | --- |
| draw_inspector | 6394 | InspectorPanel 编排；分离 Asset 与 Scene 入口，不保留巨型宿主分派实现 |
| draw_game_object_header | 4279 | Panel Header；Name/Active/Layer 产生明确编辑操作 |
| draw_component_header | 4338 | 共用 Drawer 外壳；移除请求由 Controller 提交 |
| inspector_picker_scope / reset_inspector_pickers / open_asset_picker | 4386 / 4391 / 4398 | Panel Picker 状态、Controller Scope/目录数据构建，复用 EditorPicker |
| draw_add_component_popup / submit_inspector_component_commands | 4429 / 4522 | 菜单展示与增删命令协调分开，保留尾部删除安全点 |
| set_game_object_active_with_command | 4537 | Controller 使用现有 SetGameObjectActiveCommand |
| rename_game_object_with_command | 4551 | 当前检索仅定义/声明，无调用；删除前再次确认，不迁成新业务 API |
| process_inspector_name_item | 4565 | 控件事件转换交 Panel；已有 HierarchyController::edit_name 继续复用 |
| draw_transform_component / process_inspector_transform_item / reset_selected_transform | 4583 / 4701 / 4800 | Transform Drawer 与 InspectorEditController；共享原 TransformCommand |
| draw_model_component / draw_mesh_renderer_component | 4818 / 4977 | Rendering Drawers；资源操作通过原 reference commands |
| draw_camera_component / draw_directional_light_component | 5117 / 5154 | Camera/Light Drawers；复用 EditorInspectorModel 和 PropertyRegistry |
| draw_collider_component / draw_rigidbody_component | 5240 / 5658 | Physics Drawers；不持有 PhysicsWorld/Body |
| draw_ui_canvas_component / draw_ui_rect_component | 5308 / 5357 | UI Drawers；属性命令与布局通知不变 |
| draw_ui_image_component / draw_ui_button_component / draw_ui_text_component | 5398 / 5518 / 5559 | UI Drawers；Texture/Font 选择及命令协调交 Controller |
| process_component_property_item | 5743 | InspectorEditController；必须捕获刚绘完控件的激活/失焦事件 |
| execute_script_snapshot_command / process_script_property_item | 5848 / 5867 | Controller ScriptSnapshot 操作，复用 ComponentPropertyCommand |
| refresh_script_inspector_manifest | 5959 | Inspector Script 元数据状态，不拥有编译任务 |
| attach_script_type / attach_script_from_path / accept_script_drop | 5983 / 6009 / 6024 | Controller 绑定协调与 Panel 载荷接收，区分添加和替换 |
| draw_script_component | 6035 | Script Drawer；元数据引用仅在同步调用中有效 |
| hide_inspector_asset_preview / draw_asset_inspector_preview | 6251 / 6257 | Asset Inspector 展示和 Preview 可见性绑定 |
| ModelNode 只读分支 | 6527 | Panel 的只读详情；owner+node index 校验与选择 owner 请求 |
| Prefab 分支 | 6565 | 独立 Prefab Inspector 展示与现有 Prefab 命令协调，不另做 Prefab 服务 |
| Behavior 内联 Drawer | 6652 | 必须单列 Behavior Drawer，不能漏掉或以搬走外壳算整个 Inspector 完成 |
| assign_material_to_object / assign_model_to_object | 7871 / 7919 | 共享资源绑定操作；独立后复用原命令/服务，检查所有非 Inspector 调用者 |
| sync_selected_material_to_scene | 8029 | 资产变更影响 Scene 的共享集成，不由普通 Component Drawer 持有 |

共享且本轮不直接搬进 Inspector 的函数：command_context（675）、authoring_edits_allowed（692）、
reset_command_scope（720）、cancel_active_component_property_transaction（760）、
finish_active_edit_session_before_begin（776）、reconcile_active_edit_session（883）、
命令 resolver、SceneRevisionState、draw_transform_gizmo（6817）与 commit_gizmo_edit_transaction（6973）。
已有 EditorTheme::draw_missing_asset_warning 已是共用入口，不重复提取或计为新增里程碑。

## 4 每类 Drawer 的依赖和副作用

| Drawer | 当前依赖与读取 | 当前修改与需要保持的副作用 |
| --- | --- | --- |
| Header | GameObject、HierarchyController 名称编辑状态、命令 Scope | Active/Layer 立即命令；Name 经已有 Controller 和唯一 EditSession；Name buffer 同步 Undo/外部改名 |
| 通用组件标题和 Add | DescriptorRegistry、InspectorComponentMenu、RuntimeBehaviorRegistry、Script Manifest、Registry、EditorPicker | 重新检查依赖/互斥；Add 立即命令；Remove 请求在组件绘制后提交，避免引用失效 |
| Transform | Local Transform、Euler、Theme、有效快照校验 | 每轴控件 Begin/Preview/Commit/Cancel；Reset 为单个 TransformCommand；父子通知仍由原 resolver 触发 |
| Camera | CameraDrawerData | 当前仅 FOV/Near/Far，通过 ComponentPropertyCommand；没有实际 Projection/Orthographic 控件可迁 |
| DirectionalLight | DirectionalLightDrawerData | Color/Intensity、Cast Shadows、Strength/Bias/NormalBias/Distance/Resolution；PropertyRegistry 维持光照/阴影失效通知 |
| Model | ModelRef、ArtifactRegistry、模型源路径、ModelInstance 状态/覆盖率、材质贴图依赖 | Picker/Drop/Clear 用 SetModelReferenceCommand；可能销毁旧 RuntimeInstance，绑定后重新取实例；Missing 提示不创建新资源 |
| MeshRenderer | MeshRef、MaterialRef、默认/缺失回退、普通材质 Registry | MaterialRef 绑定/清除用命令；Mesh 目前只有信息/缺失展示，没有 Mesh Picker；材质参数存在直接写入，见风险节 |
| Box/Sphere Collider | ColliderComponent、物理范围与局部单位 | Enabled/Center/Trigger/Contact/Friction/Restitution/Size/Radius 经属性命令；不在 Edit 创建物理 Body |
| Rigidbody | Body authoring 数据、Collider 存在性、sleeping 只读状态 | Motion/Mass/Gravity/Damping/初速度/Freeze/Sleep/Interpolation/CollisionDetection/速度上限经属性命令；不持有 Physics Session |
| UICanvas | Canvas data | Enabled/ReferenceResolution/ScaleMode/Match/SortOrder；保留 Overlay 限制和布局通知 |
| UIRect | Rect data | Enabled/Anchor/Pivot/Position/Size/Minimum/Rotation；与 UI Editor 继续共享编辑及通知体系 |
| UIImage | Registry、TextureRef、EditorPicker、Project 载荷 | Texture UUID 绑定为 ComponentPropertyCommand，非 Vulkan 图像赋值；Enabled/Tint/Opacity/Aspect/RaycastTarget 也走属性命令 |
| UIText | 字体 Registry、FontRef、UTF-8 text 与对齐数据 | Font UUID、Text/Size/Color/Align/Wrap/Clip 走属性命令；当前文本 buffer 为调用内临时值，迁移不得静默改变输入语义 |
| UIButton | Button data、宿主运行态点击统计 | Enabled/Interactable/四态颜色走属性命令；运行统计只借只读视图，不能让 Drawer 拥有 UI 输入世界 |
| Behavior | RuntimeBehaviorRegistry、稳定 Behavior TypeId、序列化字段 | Rotator/Mover/Spawner 各现有字段经属性命令；没有通用任意类型编辑功能，不新增虚假入口 |
| Script | 编译快照、Registry、Manifest、ScriptSnapshot、诊断 | 添加/替换/清除/Enabled 和字段快照用既有命令；Open Source/Copy Error 是平台/UI 副作用，不是 Scene 修改 |
| Project Material | Project 选中 MaterialAsset、路径、Serializer | 直接编辑资产并保存，排队 Modified；名称失焦可能改磁盘文件名；不进入 Scene Undo |
| Asset Preview | 共享 Preview Service、Key、Handle resolver、元数据 | 发请求、模型可见性/Orbit/Zoom/滚轮所有者；不改变 Scene/Undo，不拥有 GPU 资源 |

MeshRef 命令 resolver 存在，不等于当前 Inspector 已有 Mesh 选择器；不得在纯重构中补造入口。
Physics/Shadow 的动态运行通知仍由原 Scene/PropertyRegistry/Renderer 消费，不向 Drawer 暴露后端对象。

## 5 状态所有权和借用期限

以下均以当前 EditorLayer.h 行号定位。新状态类名称是建议，最终按批次最小化设计。

| 当前成员 | 当前位置 | 目标所有者与期限 |
| --- | --- | --- |
| inspector_name_buffer_、inspector_name_buffer_object_id_ | 751–752 | InspectorPanelState；跨帧存文本和 ID；不能存对象地址 |
| component_picker_、model_picker_、material_picker_、texture_picker_、font_picker_、script_picker_ | 774–775 | Panel 的 PickerState；跨帧只存 PickerItem 值和 Scope，确认时重新解析 |
| inspector_remove_component_request_ | 770 | Controller 待操作；原尾部安全点消费；改为携带 Scope+ObjectId+Type 后方可跨阶段排队 |
| inspector_add_component_object_id_、inspector_add_component_popup_open_ | 771–772 | Panel/Controller 对应状态；开放状态给快捷键路由只读反馈，不复制第二份标志 |
| inspector_component_search_ | 773 | 当前仅重置、没有搜索读取；新 Picker 已自持 search；先确认无外部用途，再单独清理，不能机械迁移死状态 |
| inspector_transform_object_id_/before_/operation_/changed_ | 746–750 | InspectorEditController 的值元数据；唯一 EditSession 仍是事务权威，不另持有活动命令 |
| inspector_component_property_object_id_/component_type_/id_/before_/changed_ | 753–760 | InspectorEditController；只有活动编辑所需值，结束/取消/Scope 变化清理 |
| inspector_script_property_id_、inspector_script_property_before_ | 761–762 | InspectorEditController；不把普通 PropertyId 与 Script 字符串属性混成未校验值 |
| script_inspector_manifest_、manifest_generation_、project_uuid_、project_generation_、manifest_path_、manifest_error_ | 763–768 | Inspector Script 元数据状态；按项目/编译代际刷新，不拥有服务或 Managed 状态 |
| inspector_preview_binding_、inspector_preview_asset_path_ | 637–638 | AssetInspectorState；Key/路径为选择展示状态，资源身份仍用 UUID/Generation |
| inspector_preview_selection_generation_ | 639 | 当前只递增，未接入请求 Key；保留审计结论，不宣称已承担过期结果校验 |
| inspector_preview_settings_generation_ | 640 | AssetInspectorState；保持 Inspector 与 Project Preview Key 分离 |
| inspector_model_preview_yaw_/pitch_/zoom_/dragging_ | 641–644 | AssetInspectorState；隐藏/切换时暂停拖动；不属于 Scene Camera |
| inspector_normal_map_readable_ | 645 | 当前只被赋 false，无真实读取；待确认的无效状态，不新增功能来使它看似有用 |
| edit_session_ 与四个 transaction 引用别名 | 735–745 | 继续由宿主持有唯一实例；Inspector/Gizmo/Hierarchy/UI Editor 仅同步借用；不各建一份 |
| edit_session_preview_active_、edit_session_modified_before_ | 776–777 | 当前宿主命令预览/Revision 桥，不能当 Inspector 展示状态搬走 |
| selection_、command_stack_、SceneRevisionState、Scope、scene_ | 728–729 等 | 原宿主和原领域权威；Panel/Controller 每次调用借用，不复制 |
| gizmo_* 元数据、UI Editor drag/resize 状态 | 783 起及 UI Editor 字段 | 仍属各自交互来源；本轮不并入 InspectorEditController |
| asset_preview_session_、gpu_consumer_、texture_resolver_、project_closing_ | 632–636 | 应用/渲染桥，原宿主生命周期；面板只借请求和 Handle 解析能力 |
| script_play_block_reason_ | 769 | Play 前检查与状态栏共享状态，名称邻近不等于属于 Script Drawer，留宿主 |
| Project selected_material_/selected_asset_path_/inspector_source_ | EditorProjectPanel | 原 Project 服务保留；AssetInspector 借稳定选择视图，不建立第二份可编辑资产 |

折叠和通用窗口观察值优先继续使用原 ImGui Storage 和 Session；不为搬迁新建重复折叠数据库。
本轮未发现 Inspector 拥有独立的跨重启面板 Session schema，不宣称需要迁移不存在的数据。

所有 GameObject、Component、ModelInstance、Registry entry、ScriptInspectorType 指针、
材质引用、预览 query 内的元数据视图只在当前同步调用有效；命令执行、子树替换、
Manifest reload、Registry 更新后重新按稳定身份查找，不能仅因仍在同一帧就假定地址有效。
允许存储框架规定的值 Handle/Key，不允许在面板保存 VkImage/Descriptor 或创建新 GPU owner。

## 6 Picker Script 和 Preview 的当前生命周期

### Picker

- EditorPicker.h 中的 PickerModel 持有字符串、过滤索引和选中项；不持有组件/资产地址。
- Scope 为 ProjectUuid、SceneIdentity、SceneGeneration、GameObjectId 的组合（4386）。
- open_asset_picker 只在打开时取 Registry 快照；Model 必须查 Artifact Registry，再解析源路径。
  普通 Material/Texture/Font 从 AssetRegistry 取，不可统一改成同一数据源。
- 每帧 Inspector Begin 前 validate；组件不再存在则取消相应 Picker。
- begin_new_scene_generation（641）及进入 Play（3343）调用 reset；Scope 变化拒绝旧结果。
  Add 的 popup 活动值还被 process_scene_shortcuts（2686）用于快捷键隔离。
- 确认返回字符串身份，再查当前 Registry/类型/缺失状态；不能直接应用打开时捕获的 entry。
- 当前没有专门 Mesh Picker；添加菜单还依赖 Behavior Registry 与可挂载 Script 类型。

### Script 元数据

- 编译与源码刷新由 Project Script 服务推进，draw 的 2186 在 Inspector 之外调用 update_script_refresh。
- refresh_script_inspector_manifest（5959）比较 ProjectUuid、ProjectGeneration、CompileGeneration 和路径，
  只有变化时读取 Manifest；现有 load 为该同步路径中的文件读取，不是已在后台加载的声明。
- 编译快照项目不匹配时清类型/部分标记；可用性丢失或读取失败时清 Manifest 并保留诊断。
- available_types/find/unique_source_type 返回当前 Manifest 内指针；reload/clear 后失效。
- 一文件多类型时不猜；添加与替换继续受单 ScriptComponent 限制。
- read_only 分支显示运行状态与诊断；不会因此将 Managed 生命周期转交 Inspector。

### Preview

- synchronize_asset_preview_session（2114）在 UI 前打开/更换项目 Registry 并 begin_frame。
- Inspector 通过 Project selected_asset_preview_request 请求 128/256/512 尺寸，设置优先级 Inspector，
  Key 的 settings generation 与 Project 分离；模型携带 Orbit 相机配置。
- hide（6251）通知当前模型预览不可见并清 binding，不等于立即释放 GPU。
- 窗口隐藏、Preview 折叠、尺寸无效、选择变化、请求 Key 变化、Project close 都有停止显示路径。
- draw 尾部在 Inspector 之后消费 GPU 待处理项；帧内相机变化仍能形成新请求。
- Project close 先 hide，再 close application session（2603–2606）；后端 Handle 退休和释放顺序仍归原机制。
- Material Preview 为 CPU sphere approximation；本轮不承诺与 Scene 像素一致。

## 7 唯一事务与 Gizmo 的调用关系

现有关系：

```text
Inspector 控件即时捕获 ImGui item 事件
  ├─ Name → HierarchyController::edit_name
  ├─ Transform → process_inspector_transform_item → TransformCommand
  ├─ 普通字段 → process_component_property_item → ComponentPropertyCommand
  └─ Script 字段 → process_script_property_item → ScriptSnapshot 命令
                  ↓
         同一 EditorLayer::edit_session_
                  ↑
Scene Gizmo → draw_transform_gizmo / commit_gizmo_edit_transaction
Hierarchy 名称编辑、UI Editor Rect Drag 也借用同一实例
                  ↓
        EditorCommandStack + 原 command_context/resolver
                  ↓
        Scene 属性写入/引用解析 + 原 Revision/通知
```

四个 transaction 成员均为同一实例的引用别名，不是四份事务。
EditorTransaction.h 的 EditorEditSession 保存 Scope/ID/Source/Before、命令与预览值。
Controller 只能借用它，不复制活动命令、历史或创建 per-Drawer Session。

重要安全点：

- 控件函数后的 IsItemActivated/Deactivated/Active/Focused 必须立即捕获。
  不能先画别的控件或 Popup 再交 Controller 查询 ImGui 的“最后一项”。
- 新编辑开始通过 finish_active_edit_session_before_begin（776）收尾前一操作；
  UI Editor Rect Drag 有特殊取消规则。一般 reconcile（883）还处理失效目标、选择改变和 Popup。
  这些是共享协调，不能整体归入 Inspector 并使隐藏面板停止执行。
- Play Enter（3287）先收尾；项目关闭取消；New/Open/Save/SaveAs 与 Scope 切换继续走当前接线。
- apply_transform（925）和 write_component_property（1048）等领域 resolver 仍由原命令上下文提供。
  抽出 UI 不要求同时迁走所有 resolver；独立测试可以提供受控 resolver，不链接 EditorLayer。
- Name 已由 HierarchyController 持 name_target/before/changed；Panel 只持输入 buffer。
  初期继续借用同一 Controller 的名称能力，不能再建 InspectorNameTransaction。
  若以后要形成公共 Name 服务，须同时迁移双方调用并独立验收，本轮不重复重构 Hierarchy。

## 8 Scene 与 Project 资产的不同保存路径

### Scene 属性与引用

普通字段经 EditSession 预览，再 commit 到原 CommandStack；即时绑定/增删经现有命令执行。
目标由 Scope + GameObjectId + ComponentType/PropertyId/slot 解析。
属性 resolver 委托 Scene PropertyRegistry；引用 resolver 保留异步 Generation、Missing 与运行时解绑。
Scene Dirty/Revision 和通知由原权威路径维护，Drawer 不另调一套 mark_dirty。

### Project Material

draw_inspector 的资产分支（6453）直接修改 Project 选中的 MaterialAsset：
变化时 save_selected_material → MaterialAssetSerializer::save → Project Modified 事件；
随后 sync_selected_material_to_scene 遍历引用同 UUID 的 MeshRenderer 更新共享材质。
Name 控件失焦还可能调用 rename_selected_material_file：保存、改磁盘路径、移动目录缓存、
提交 Moved 并刷新 Scene 材质引用。这些不等同 Scene Undo，不能迁移时顺手放进 Scene 命令历史。

具体服务在 EditorProjectPanel.cpp 638/657/698。现有同步加载/保存行为应先标注并隔离，
不能在纯拆分中偷偷改成另一套异步或永久资产写入策略。

### 必须保留为已知边界的直接写入

draw_mesh_renderer_component（5073–5110）直接改 component.material() 及共享 MaterialAsset
的 BaseColor/Roughness/Metallic/TextureSlot；该分支没有调用 process_component_property_item、
save_selected_material 或显式 Scene 通知。不能宣称“所有组件可序列化属性已走命令”。
sync_selected_material_to_scene 也属于直接资产派生同步，不能仅凭函数名推断已推进 Scene Revision。
本轮只记录；后续迁移先将其封装为明确的遗留材质编辑路径，保留基线并单列纠正任务，
不得一边重构一边悄悄增加 Undo/自动保存语义，或把旁路漏掉后声明整个 Inspector 已收敛。

## 9 目标职责与依赖方向

建议组织，不要求每个小部件创建类或单独 Controller：

```text
EditorLayer（原 Composition Root、帧顺序、领域 resolver、生命周期）
  ├─ InspectorPanel（UI/状态）
  │    ├─ Header / 只读源节点 / Prefab 状态 / 共用 Component 外壳
  │    ├─ CameraLight / Transform / Rendering / Physics / UI / Behavior / Script Drawers
  │    └─ AssetInspector（Project Asset 与 Preview）
  ├─ InspectorEditController（Inspector 操作算法）
  └─ 原 Selection / CommandStack / EditSession / Project 与 Preview 服务

Panel/Drawers → 明确控件事件和值 → InspectorEditController → 原 Commands/PropertyRegistry
AssetInspector → 已有资产保存/Preview 能力 → Project 事件/原 Preview Session
```

1. InspectorPanel：持展示状态、选择分流和组件顺序；对 Edit/Play/只读源节点权限执行同样的显示约束。
2. Drawer：读取当前同步视图，输出具体属性、绑定或结构操作；实现中按需包含组件头，公共头优先值类型/前置声明。
3. InspectorEditController：持 Inspector 目标/Before 元数据，执行校验和已有命令；
   不拥有 Scene、Selection、Revision、历史、运行时对象或每个 Drawer 的独立 Controller。
4. Asset Inspector：持选中展示和预览相机状态；资产保存复用原服务，不拥有另一份可写 MaterialAsset。
5. EditorLayer：保留当前权威数据、生命周期、异步 pump、领域执行桥和跨面板协调。
   Inspector 拆分完成后不得保留原 Drawer 算法、输入 buffer 或逐项薄转发 API。

同步依赖采用明确的调用参数或按职责划分的小型视图，命令操作携带稳定身份与 Scope。
可以借用已有 EditorCommandContext；不重建一个同时包揽 UI、构建、物理、Preview 和项目的 Context。
不能通过 friend、IEditorHost、全局服务定位器或 std::function 转发网回到 EditorLayer 实现算法。
已有 ProjectPanel 暂时提供的服务是迁移输入，不应作为每个 Drawer 的完整公共依赖：
将资源目录查询/绑定、脚本元数据/源码定位、Preview 和材质保存分别按实际需要暴露窄能力。
少量真正跨模块的结果由宿主消费允许保留，但不能把所有 UI 操作转回宿主称为独立 Controller。

## 10 分批实施范围

| 批次 | 实际范围 | 验收和停止点 |
| --- | --- | --- |
| 1 Header 最小切片 | draw_game_object_header、Name buffer/ID、Name/Active/Layer 意图；复用共用改名协调 | 独立 Header 测试；原 ID、Name/Active/Layer 命令和选择正确；不同时迁 Prefab/Preview |
| 2 Panel 外壳与组件框架 | draw_inspector 分流、只读状态、组件标题/顺序、Add/Remove UI 与 Controller 请求；有界过渡接线 | Panel 不依赖 EditorLayer；Remove 尾部安全点；快照和 Picker Scope 回归 |
| 3 Camera 与 Light | 5117/5154，先验证普通 Property 事件和值接口 | 连续输入单历史、Esc/失焦、阴影设置通知，Debug 构建后检查实际 UI |
| 4 Transform 与共享事务接线 | 4583/4701/4800、Inspector 元数据；共享 finish/reconcile 先保留宿主 | 与 Gizmo/Hierarchy/UI Editor 交替编辑；选择/Scope/Popup/关闭；不复制 Session |
| 5 Model 与 MeshRenderer | 4818/4977、资源 Picker 和绑定；共享 assign 函数检查所有调用方 | Missing、替换/清除、加载中 Undo、Generation；单列直接材质写入边界，不补造 Mesh Picker |
| 6 Physics 与 Behavior | 5240/5658 和 6652 内联 Behavior | 依赖约束、属性通知、原行为类型及 Play 限制；不改变物理运行世界 |
| 7 UI | 5308–5657 的 UI Drawers、Texture/Font 绑定 | UI Editor/Runtime UI 同步、字体/纹理 Missing、保存、一次历史 |
| 8 Script | 5848–6249、Manifest 状态和挂载/替换 | 编译换代、同源多类型、字段保留、只读运行态、旧目标拒绝 |
| 9 Asset Inspector 与 Prefab 收尾 | 6251/6257、6453 材质分支、6565 Prefab 展示/命令协调；原服务保持 | 资产不进入 Scene Undo；Preview 隐藏/切换/关闭；Revert 替换后不再使用旧地址 |
| 10 宿主清理和独立回归 | 删除迁移完成的实现、字段、过渡接线；完善含真实 Panel 的 UI 夹具 | 独立编译/链接无 EditorLayer；统计结构、全批次代码净值及同条件构建；完整 Editor 人工项另列 |

批次不是必须每个新建一个文件；有共同明确职责的 Drawer 可以同一实现文件。
每批先保留可构建集成；过渡接线必须有删除清单，不允许最终留逐 Drawer 回调网。
Header 最小切片只是入口，不再用它的行数减少代替整个 Inspector 完成。

## 11 风险与验收边界

| 风险 | 当前证据 | 实施要求 |
| --- | --- | --- |
| ImGui 最后一项被其他控件覆盖 | 三类 process_* 都直接查询 Item 状态 | 事件在控件后立即值捕获，Controller 不依赖稍后的 ImGui 全局状态 |
| 跨来源事务被误取消或重复提交 | 四别名同一 Session，finish/reconcile 还处理 UI Editor | 共享协调保留权威与原安全点，按 Source/Scope 判定；隐藏 Inspector 仍能收尾 |
| 资源绑定后运行时地址失效 | Model Drawer 4874 注释并重新读取 RuntimeInstance | 所有结构/引用命令之后按 ID 重新取数据或结束本帧详情 |
| Prefab Revert 替换子树 | 6594 明确要求 End/return | 保留立即退出；Unpack 也按实际结果验证借用是否仍有效，不外推安全 |
| Picker 数据源被统一错用 | Model 用 ArtifactRegistry，普通资产用 AssetRegistry | 独立目录能力保持各自身份与路径约束，确认再校验 |
| 名称编辑建立第二份 Before | 当前已复用 HierarchyController | 只迁 Header buffer，名称会话仍共用，不反向依赖 HierarchyPanel |
| 组件移除时当前 Drawer 地址失效 | Remove 请求最后消费 | 保留安全点和活对象再解析，待请求带 Scope/ID，不能跨目标执行 |
| Manifest 类型地址被长期缓存 | available_types/find 返回内部指针 | 只借当前调用；字段事件提交重新查当前类型和编译状态，不保留指针 |
| 资产保存与 Scene 命令混用 | 6453 和 8029 的不同路径 | 分开服务/测试/状态声明，Project 磁盘操作不宣称支持 Scene Undo |
| 迁移掩盖原有命令旁路 | MeshRenderer 材质参数直接写入 | 记录并保持可观测基线，功能修复另立任务，不伪称已完成 Undo |
| 编译耦合只是转移 | 当前头 75 include；已有 resolver 基类 | 分别报告直接/传递依赖及 TU 范围，不以数量目标构造中转巨头 |
| 状态名看似有效但没有消费者 | Preview selection generation、normal flag、旧 search buffer | 先复查再删，不借清理改变 Key/格式或编造已有能力 |

重构期间不改变 Scene/Material/Model/Artifact 格式、资源生命周期、渲染算法、
控件数值规则或新增功能。发现必须修复的行为问题，应先形成独立可验证变更，
不要混入机械迁移而使回归无法定位。

## 12 测试和后续度量

复用现有测试：EditorInspectorModel、InspectorComponentMenu、EditorPicker、
TransformInspectorCommand、EditorTransformEditTransaction、GameObjectPropertyCommand、
ComponentPropertyRegistry、Add/RemoveComponentCommand、资源引用命令与 SceneRestore、
ScriptInspector/Compilation、AssetPreviewApplicationSession 和相关 UI/Physics 测试。
当前测试文件存在不等于真实 Inspector 输入已覆盖，迁移后补具体 Panel/Controller 契约。

独立测试不得链接 EditorLayer.cpp 或借宿主满足实现；采用真实 Scene/原命令和受控领域 resolver。
复用 Hierarchy 窗口夹具的方法而非复制整套框架，截图必须包含 Inspector。
固定字体、DPI、主题、Dock 和数据；截图与 Scene、Selection、Revision、命令数共同判断。
真实 Vulkan Editor、OS 输入、高 DPI、模型加载/预览与关闭竞态仍需人工验收。

后续每批保存明确的文件集合起点，报告：Layer cpp/h 行数、直接 include、
新模块行数、生产/测试/构建文档的代码净值、实际重编译 TU 和构建墙钟。
无修改、实现文件变更、头文件变更分开，同配置/并行度/目标集合比较；不拿 Git HEAD
中的品牌迁移当 Inspector 净值，不以截图像素相同证明 Undo 或生命周期正确。

本轮只完成审计和计划：没有实施 Inspector 拆分，没有构建或运行测试，
没有真实 UI/GPU 验收，也没有性能或编译提速结论。

## 13. 2026-10-23 当前收尾基线复审（本轮有效）

### 13.1 范围、证据与结论限制

本轮按当前文件重新审计：AGENTS.md、本计划第 1–12 节、职责文档（特别是第 18–26 节）、
hierarchy-split-final-review.md，及当前 Panel/Drawer/Controller、宿主帧与生命周期接线、原命令和 EditSession。
开始工作区为 **992 条 porcelain 修改/未跟踪记录**。不回退、不暂存、不以 Git HEAD 作为本轮起点；
本轮只更新本计划，构建/测试输出限现有 build/sentwin 与 build 日志，不修改生产实现或用户 Session/资产。

历史第 1–12 节中“尚未实施”、旧行号、临时 legacy 接口描述只代表 2026-10-22 设计快照。
职责文档第 26 节及上一收尾报告记录的是提取/接线与当时回归结果；
**本轮不据此声称满足下述更严格的 Panel/Controller 职责边界，更不重新声明整个拆分完成。**

当前未发现未接入的已迁 Drawer、反向 EditorLayer include、friend、逐 Drawer 宿主回调网或第二套在用的命令/事务权威。
但“独立编译/链接”不等于“Panel 只负责展示”：当前 Panel 仍直接发 Active/Layer 命令、组装 Script 元数据、
处理资源操作与协调器调用。收尾范围必须以这些真实剩余职责为准，不再只提取图标或无状态边角。

### 13.2 实际规模、直接依赖和内容指纹

口径：物理行含注释/空行；直接 include 统计所有条件分支中的源码指令，quoted/angle 仅按语法划分。
不是递归依赖数，也不据 include 数判断编译瓶颈。

| 文件 | 物理行 | quoted | angle | include 合计 |
| --- | ---: | ---: | ---: | ---: |
| src/editor/EditorLayer.cpp | 5753 | 47 | 20 | 67 |
| src/editor/EditorLayer.h | 704 | 61 | 13 | 74 |
| src/editor/InspectorPanel.cpp | 524 | 23 | 4 | 27 |
| src/editor/InspectorPanel.h | 80 | 7 | 5 | 12 |

当前内容 SHA-256（不是 HEAD 指纹）：

| 文件 | SHA-256 |
| --- | --- |
| EditorLayer.cpp | `59391DB7A5CEDEEF0487661A37DED7C084417B4E5B1CE3472D0CAE0430A7F78D` |
| EditorLayer.h | `ED6F76E5FDE9106F9048BC4A4B046DA81D6AEC89BDA350809704D5464874192E` |
| InspectorPanel.cpp | `F63B73C5E76ED7D08579D84ACAB8F6D70380917497CCEC09492FC3ED1BFA1DC2` |
| InspectorPanel.h | `07EEA5CB63058E3065C1DD87422DBAF1634207C6E69BD34E78AF6F94D8335BB4` |

四文件逐项 include 原文见本节末附表。EditorLayer.cpp 仍高于整个计划 3000 行完成线；
524 行也不是 InspectorPanel 达标证明。当前已有多处单行多语句，后续不得进一步压缩行数规避职责检查。
Panel.cpp 以 **约 500 行为治理目标，超过 700 行必须职责复审**；低于警戒线也要检查责任，
禁止 .inl、多份 InspectorPanel 实现文件、巨型公共头或以格式化数字代替实质收敛。

### 13.3 InspectorPanel 当前函数与持有状态

以下定位以 src/editor/InspectorPanel.cpp / .h 为准：

| 当前函数 / 行号 | 实际责任 | 与目标边界的关系 |
| --- | --- | --- |
| finish_edit :30 | 直接调用 InspectorEditController::finish_active，收集 UI drag 取消/错误 | 窄调用不是事务副本；编辑提交政策仍应由现有协调器负责 |
| header :36 | Active、Name、Physics Layer 控件；Name 事件采集；直接构造/提交 Active、Layer 命令 | UI 保留；Active/Layer 提交逻辑是后续收敛候选，不能宣称纯展示 |
| component_header :109 | Descriptor/删除约束检查、标题图标/折叠、ComponentTitleMenu、生成 RemoveRequest | 属于菜单展示与操作意图，不在此删除组件 |
| picker_scope :157 / component_order :162 | Scope 展示键、十五类组件顺序 | 复用；不建立另一个 Scope 权威 |
| reset :172 / validate :179 | 清六个 Picker、名称、当帧 Remove，Scope/Script epoch/目标变化校验；调用 names.validate_selection | 展示状态清理保留；Selection 校验依赖 Controller，不复制选择；校验入口公开但生产当前只由 draw 调用 |
| add_menu :207 / submit_remove :232 | 菜单 UI；component_items 取值；Script drop 直接调用原脚本 Controller；尾部输出 Scope 化组件意图 | 不是纯菜单分流，包含 Script 添加操作接线 |
| script :240 | 构造 ScriptDrawerData/choices、查 Manifest/Registry/Runtime 状态、调用 Drawer，再分派 choose/drop/apply | Script 控件已独立，但元数据展示组装/操作协调仍在通用 Panel |
| draw :280 | Begin/End、失效输入清理、空态/只读态/选择分流、Prefab read/draw/apply、Header/组件编排；资源 Picker、UI Texture/Font、各协调器操作消费 | 本轮最大混合区；不是再迁回 Layer，而应按已有领域边界逐步收敛 |

.h :66–78 的跨帧状态清单：

- name_buffer_、name_object_：名称输入展示和稳定 ID；不是权威 Name/Before。
- add_object_、remove_（RemoveRequest 的 ID/Type）：菜单目标；remove_ 每次 validate 清空，只在同一次 draw 尾部消费并补当前 Scope，不是异步操作队列。
- component_picker_、model_picker_、material_picker_、texture_picker_、font_picker_、script_picker_：六个 EditorPickerState 值；不保存组件/Registry entry 地址。
- scene_scope_：Picker 校验键；reset_ui_pending_：清本窗口 ImGui 输入的延后标志。
- observed_edit_begin_：观察共享会话 begin counter，避免隐藏 Inspector 时结束 Hierarchy 名称编辑；不是另一份 Editing/Before。
- script_epoch_：已发布 Manifest epoch 的展示观察值，不是编译 Generation 权威。
- assets_：实际持有 AssetInspectorPanel；其安全 binding key、项目 token/UUID/路径、预览 yaw/pitch/zoom/drag 和输入清理状态在该子面板内。

Frame 的 Scene/Selection/commands/edit_session/names/scripts/behaviors/Asset frame 是同步调用借用；
Project/Scene 身份、资产快照、脚本状态及按钮计数为当前帧值，不持久保存 frame。
Asset frame 的 texture_resolver 是现有 Handle→纹理 ID bridge，不是返回 EditorLayer 任意方法的回调网，
不能因字段含 std::function 就误判，也不能扩大成万能宿主接口。

### 13.4 所有返回宿主的接口、调用者与删除条件

当前 InspectorLegacyDrawers、legacy.component/prefab/finish_edit/add_items、
旧 model/material/texture/font/script Picker 访问器在生产源码均不存在。
所有 InspectorPanelResult 的生产消费者只有 EditorLayer::draw_inspector (:4283–4324)：

| 返回值 / 生产位置 | 实际消费者 | 归类 / 后续条件 |
| --- | --- | --- |
| component；add_menu :228 / submit_remove :236 | Layer :4313–4322 重验当前 Selection/source/Scope/authoring，再调 InspectorObjectController::component | 明确值意图，非旧 Drawer 回调。可保留宿主当前安全点；若收窄，须由现有协调模块承担目标/权限校验并保持 Remove 在绘制后提交，不能新增逐项转发层 |
| cancel_ui_drag；finish/property/resource/script/prefab 结果聚合 | Layer :4312 和 :4321 清 ui_editor_drag_object_/resize_handle | Inspector 与 UI Editor 共用事务的必要跨模块意图。只有 UI Editor 已有窄取消入口接管原状态时才替换；本轮不删、不迁整个生命周期 |
| script_sources；script :278 收集 Drawer 结果 | Layer :4311 → EditorProjectPanel::open_script_source | 源码定位/平台服务接线，非 Scene 编辑；可永久保留窄值意图。只有原源码定位服务已提供独立能力且所有调用者同批切换才移除宿主接线 |
| asset_edit；draw :312 | Layer :4306–4310 → EditorProjectPanel::apply_inspector_material_edit | Project 保存/事件接线，不是 Scene Undo。只有原资产保存服务可被安全同步借用并仍重验 Project/Asset 身份时才替换，不把文件事务搬进 Panel |

没有理由将这四个已类型化结果一律认作必须删除的“临时接口”。
本轮判定 **遗留逐 Drawer 临时宿主能力为 0**，保留的四类结果是明确跨模块接线，不以加转发函数伪装解耦。

宿主调用 Panel 的其他入口也已逐项检索：
reset 在 Layer :627/:710/:3324（Scene/Scope/Play 清展示状态）；
hide_asset_preview 在 :397/:2097/:2108/:2589（关闭或 Preview session 更换前）；
add_popup_open 在 :2672（快捷键隔离）；draw 在 :4305。
这些不是业务算法返调，不能为了“零宿主调用”删掉生命周期安全点。
component_header、picker_scope、component_order、validate 虽为 public，当前未发现生产外部调用；
列为后续可收窄可见性候选，不在本轮机械删除。

仍带过渡性质的是 **通用 Panel 内的业务组装和分派**：
header 的 Active/Layer 命令构造、script 的元数据/选择项组装、资源分支的 read/Picker/操作消费、
Prefab 的 read/draw/apply 编排。删除/迁出条件是：
新归属复用当前协调器并被唯一生产路径实际调用，原 ID 和操作顺序不变，
Scope/只读/同会话收尾与结构命令后重读回归通过，随后立即删除 Panel 中同一段业务实现；
不得迁为 InspectorPanel::script 等成员的另一个 .cpp，不能先复制两套再长期保留。

### 13.5 Name、Active、组件增删的真实命令路径

- **Name**：Panel::header (:76–86) 采集激活/失焦/Enter/Escape →
  同一 HierarchyController::edit_name (HierarchyController.cpp :303–326) →
  RenameGameObjectCommand + 原 EditorEditSession.begin/preview/commit/cancel →
  EditorCommandStack.record_executed。名称预览不是 UI 直接赋值后补历史。
  HierarchyController 的 name_target_/name_before_/name_changed_ 仍是现有共用名称协调缓存，
  与 session descriptor 的 Before 有语义重叠，但没有 Inspector 专属第二份名称事务；不在此新建 Name Controller。
- **Active**：Panel::header :39 先 finish_edit，随后直接 commands.execute(SetGameObjectActiveCommand)；
  **Physics Layer** :92–101 同样直接 SetGameObjectLayerCommand。
  目前正确复用原命令，但提交仍在 Panel，不应按“只产生操作请求”的目标边界描述成已完成。
- **Add**：Panel Add 菜单打开时经 InspectorObjectController::component_items 查当前描述符/Behavior/Script；
  选项确认返回 request → Layer 重验 → InspectorObjectController::component (:48–93) →
  finish_active → 原 AddComponentCommand。Behavior 使用原 Snapshot，Script 复用 choose 后的原添加命令。
- **Remove**：标题菜单仅保存 ID/Type，当前组件停止绘制；Panel 尾部 submit_remove 返回 Scope/ID/Type →
  同一宿主消费点 → ObjectController → 原 RemoveComponentCommand。没有先删组件再补记命令。
- **普通属性/Transform/资源**：Drawer 值事件 → 已有 InspectorPropertyEditCoordinator /
  InspectorEditController / InspectorResourceController → 原命令；不另建历史或 Registry。

唯一在用 EditSession 的值成员在 EditorLayer.h :626；
Layer::draw_hierarchy :4235、draw_inspector :4299、draw_transform_gizmo :4388/:4400/:4407
均传入这个 edit_session_。UI Editor 也借同一个实例。
EditorTransaction 是 EditorEditSession 类型别名，begin/update/commit/cancel 是兼容方法，不是独立事务。
Selection/CommandStack/Revision 分别仍在 Layer :618/:619 和原 scene_revision_，Panel 只有引用或观察值。

隐藏/失焦不靠 Drawer 可见性维持正确性：
Layer::draw :2162 在各面板之前 reconcile_active_edit_session (:837)，顺次调用 Transform、普通属性、
Script reconcile 和共享收尾；Script refresh 在 :2167，失效会取消旧会话。
Panel Begin 前 validate、隐藏/只读分流前也只收尾自己观察到的同一 Inspector 会话。

### 13.6 Script 和 Asset 不是同一拆分状态

**Script：已独立具体控件和字段/绑定协调，但通用 Panel 仍承担展示数据业务组装。**
ScriptComponentDrawer.cpp :28 起绘制绑定、编译/运行/Missing 状态、十种类型字段，返回值操作；
ScriptInspectorController::refresh/read/apply/choose/drop 保留 Manifest/UUID/TypeId/epoch 校验及原命令，
不拥有编译器/Managed 生命周期。Panel::script :240–278 仍查 Registry、Manifest、Runtime 状态并建 choices；
add_menu :216–221 还直接处理添加 Script 的 drop。不能称“Panel 里 Script 只有选择分流”。
Manifest refresh 会在版本变化时同步 load 文件；本轮只是记录，不能宣称元数据已完全后台准备或新增缓存优化。

**Project Asset：Panel 内基本为选择分流，实际展示/编辑在 AssetInspectorPanel。**
draw 的 project_asset 分支 :308–313 只组装/借用 Asset frame 并调用 assets_.draw；
Material 控件、输入清理和预览 orbit/zoom/binding 状态位于 AssetInspectorPanel.cpp。
保存仍经 EditorProjectPanel::apply_inspector_material_edit (:651) 重验 key/token/UUID/path →
save_selected_material / rename_selected_material_file → Registry 事件/Scene 材质显示同步；
不进入 Scene Undo。Model/Texture 当前为预览/元数据，Material 有编辑，其他资产不因此变成可编辑。
预览请求/可见性借原 PreviewService；Layer :2130 调用 synchronize_asset_preview_session，
其中 :2116 调用 AssetPreviewApplicationSession::begin_frame（其 .cpp :34–38 pump_cpu_completions）；
GPU ready 消费在 Layer :2188–2189，GPU 资源不归 Panel。

### 13.7 已有问题、未完成边界与暂缓项

| 项目 | 实际发现 / 证据 | 本轮处理与后续门槛 |
| --- | --- | --- |
| 文档“当前”与实现脱节 | 第 1–12 节仍写尚未迁移/legacy 接线；第 26 职责段已记录后续实现 | 历史明确标注，本节作为新基线；不按旧行号重复迁移 |
| Panel 责任混合 | 524 行内仍有 Name/Active/Layer 执行、Script 数据组装和多类资源分派 | 后续按现有职责小批收敛；行数达约 500 不代表完成 |
| 遗留 MeshRenderer 材质编辑旁路 | InspectorResourceController::apply_material_values (:202–214) 直接修改 component.material 与共享 MaterialAsset，不经 CommandStack/Scene Undo/显式保存 | 保留真实行为并单列功能纠正议题；不得宣称所有 Inspector 属性已命令化，也不在审计中偷偷补 Undo |
| 重复状态疑点 | Panel 仅有观察值/输入，未见第二份选择/Scene/Revision/历史；共用名称 Controller 仍有 Before/changed 缓存 | 命名协调缓存不是第二套会话；若以后消重须同时验 Hierarchy/Inspector，不复制新名称状态 |
| 取消意图的失败分支传播 | ObjectController::component 在 finish_active 后，部分 Script/Behavior 拒绝分支直接新建失败结果；Prefab capture/build 失败也新建结果，可能丢弃已有 cancelled_ui_drag 标记 | 代码可见的潜在组合风险，尚未用真实 UI Editor 拖动+失败输入复现；后续补失败分支测试确认，不在本轮擅改行为或称已修复 |
| 旧 Transform 事务辅助 | EditorTransformEditTransaction.h/.cpp 保存独立 Before/After；当前 src 调用只在自身实现，CMake :443–444 仍将它列入 Editor 源列表，另有专用旧测试 | 是仍参与编译、但未接入当前生产编辑路径的遗留代码，不是当前 Inspector/Gizmo 第二会话；是否从 Editor 源表移除或删代码/测试需后续独立决定 |
| 未用公开面 / 传递依赖 | Panel 四个辅助 public 仅内部使用；Collider/Rigidbody 函数经 PropertyEditCoordinator.h 传递可见，Model/Mesh 经 ResourceController.h 可见 | 尚未证实编译错误；后续治理显式依赖/接口，不把 headcheck 通过等同无耦合 |
| Material/预览缺省边界 | AssetInspectorPanel::draw_preview 无有效 request 时返回 true，终止后续 Material 编辑展示 | 原有行为限制，不冒称所有缺省情况下均有编辑面板；单列产品判断 |
| 资源路径布局 | 上轮图像中长路径挤压 Select/Clear；本轮未启动正式 Vulkan Editor 人工验收 | 保留未验收/已知显示限制，不能据截图测试通过声称视觉完整 |
| 独立性与生命周期证据有限 | 当前模块源码无直接反向 include/friend/旧 callback；共享测试不链接 Layer；正式桌面组合未验收 | 本轮构建/定向自动回归不代替跨面板/DPI/Preview/Play/关闭实机验证 |

未发现本轮范围内已迁 Drawer 遗留在 EditorLayer 的旧定义/声明；
Layer 仍有领域 resolver、Gizmo、共享 reconcile、资源路径 assign 和跨模块服务接线，
不因名称包含 Inspector 就全部归为废弃 Drawer。当前未发现悬空未接线的组件菜单结果或旧 Picker 访问器。
这不是“所有行为已正确”的承诺，仍按实际测试/人工边界区分。

### 13.8 当前 CMake、可用目标和本轮验证

实际配置：CMakePresets.json windows-base → Visual Studio 17 2022 / x64，build/sentwin，
vcpkg toolchain；多配置 Debug/Release/MinSizeRel/RelWithDebInfo。
BUILD_TESTING=ON，SENTWIN_BUILD_TESTS_BY_DEFAULT=OFF；
daily windows-debug build preset 只构建 SenTwinEditor、jobs=6，不是全测试或安装目标。

- SenTwinEditor：CMakeLists.txt :516–536 注册 Panel/各 Drawer/协调模块，与原 Scene/命令实现集成。
- SenTwinPrefabDataTests：:3394 起直接编译 Panel/Controller/Drawers、真实 Scene/原命令与受控 resolver，
  以 --inspector-panel / --camera-light-drawers / --physics-drawers / --ui-component-drawers /
  --script-inspector-drawer / --asset-inspector / --inspector-transform / --inspector-resource 分派。
  不链接 EditorLayer.cpp；实际 compile/read/link tlog 不含 Layer.h/cpp/obj。
- SenTwinEditorHeaderChecks：:1221 起首 include 编译，UNITY_BUILD OFF、DISABLE_PRECOMPILE_HEADERS ON；
  独立 Module/Header 与集成头检查不是运行时 UI 测试。
- 实际 ImGui 窗口 CTest：SenTwinInspectorUiTests / SenTwinInspectorUiEvidenceTests，
  --inspector-ui / --self-check-diff，RUN_SERIAL、TIMEOUT 180，无“窗口不可用就跳过”。
  固定布局/字体/DPI/主题、真实 ImGui 输入和 Scene/历史联合检查；是隐藏 GLFW/OpenGL 窗口，
  不是正式 Vulkan Editor/OS 鼠标测试。
- 独立轻量目标还有 EditorInspectorModel、ComponentProperty、EditorCommandStack、TransformInspectorCommand、
  GameObjectPropertyCommand、EditorPicker、ComponentPropertyRegistry、InspectorComponentMenu、
  Add/RemoveComponentCommand（实际全名带 SenTwin 前缀），以及旧 EditorTransformEditTransactionTests。

本轮实际执行：

1. SenTwinEditor + SenTwinPrefabDataTests + SenTwinEditorHeaderChecks **Debug 增量构建成功**，
   parallel 6，无其他并行编译；未做全量/Release/安装构建，也未测新的构建性能。
2. ctest -N 初查 21 个相关注册测试，发现 SenTwinEditorTransformEditTransactionTests.exe 原本缺失；
   补建该已有目标成功，没有新建或替换测试、没有修改 CMake。
3. 本轮定向 **21/21 CTest 通过，20.10 s，无跳过**，包括实际 Inspector UI/UIEvidence、
   八个共享 Inspector/Drawer 参数入口及属性/命令/Picker/旧 Transform 辅助测试。
   这不是全项目 197 项回归、不是上一轮 77 项全范围重跑，也没有新的 Vulkan Validation 结论。
4. 未执行正式 Vulkan Editor、高 DPI、真实跨面板资源拖放、GPU Preview 或 Play/关闭组合人工验收；
   不读写用户真实 Session，不 Reimport/删除用户资产。

日志：
build/inspector-current-baseline-build-20261023.log、
build/inspector-baseline-legacy-transform-test-build-20261023.log、
build/inspector-current-baseline-tests-20261023.log。
测试证据继续由 build/sentwin/Testing/InspectorUi 各运行独立保存，未重录基准图。

### 13.9 确认后的职责边界和后续批次（本轮不实施）

| 角色 | 确认职责 | 不能承担 |
| --- | --- | --- |
| InspectorPanel | 窗口/选择分流、空态/只读态、Header 展示、组件排列/折叠/标题、菜单与 Picker 展示状态、产生类型化操作意图 | 另一份选择/Dirty/历史；具体属性业务校验与命令构造政策；通用 Script/资源业务堆积 |
| InspectorEditController / 原协调模块 | 编辑/Scope/权限校验、唯一事务的竞争/预览/收尾/提交，复用原命令；Object/Resource/Property 协调器各守已有职责 | 第二套 EditSession、每 Drawer 一个历史、万能事务宿主或只有转发的新 Controller |
| Component Drawer | 当前真实组件控件/ID/范围，立即捕获控件事件，输出稳定 ID/PropertyId/值意图 | 跨帧组件指针、Scene/Physics/Runtime/GPU 生命周期 |
| Script Inspector | 现有 Manifest/类型化元数据与字段展示组装、绑定/字段操作协调，Script Drawer 展示；借原编译服务结果 | 编译服务/Managed/程序集所有权；通用 Panel 继续组装全部 choices |
| Asset Inspector | Project 资产展示、Material 编辑意图、原保存服务接线、预览交互/可见状态 | Scene Undo 或第二套资源缓存/上传/退休系统 |
| EditorLayer | 原生命周期与帧顺序、权威服务所有权、必要跨模块值接线/安全点 | 重新接回 Drawer 算法，万能 Context/friend/逐属性 callback |

后续按实际依赖顺序：

1. **Header 与对象操作协调收敛**：Panel::header 中 Active/Layer 命令构造、finish 决策交现有 Object/Edit 协调能力；
   Name 保持共用 HierarchyController 的现有路径。只调整这一个小切片，保持 ID/一次历史/Remove 尾部安全点。
2. **Script 展示组装收敛**：Panel::script 的 Registry/Manifest/Runtime/choices 组装与 add_menu 的 Script drop 协调
   归现有 Script Inspector 领域；不新建万能 Frame，不把编译结果 pump 放进面板可见性分支。
3. **资源组件/UI 资源接线复审**：逐域整理 draw 中 Model/Mesh、UI Texture/Font 的 Picker/动作消费；
   优先复用已有 ResourceController/Drawer，不为约 500 行制造无责任的转发类。Prefab 现有 read/draw/apply 独立边界同批核对即可，不重写 Prefab。
4. **Panel 公共面与直接依赖治理**：收窄仅内部使用的辅助成员、补明确实现依赖，并在真实生产接线中删除迁出的重复分派；
   本轮的四类宿主值意图按真实所有权保留/替换，不要求机械清零。
5. **专项行为修复与人工验收另列**：MeshRenderer 内联 Material 命令化、缺预览请求时的资产展示、路径溢出不是机械迁移；
   Scope/唯一会话/跨面板资源与正式 GPU Preview 生命周期组合分别验证。不得顺带迁移 Play Mode 或关闭流程。

本轮结束于审计与计划更新，不修改上述生产代码，不声称 Inspector 拆分完成或已经取得编译/性能收益。

### 13.10 四文件直接 include 原文清单（2026-10-23）

### src/editor/EditorLayer.cpp

```cpp
#include "EditorLayer.h"
#include "InspectorPropertyEditCoordinator.h"
#include "InspectorEditController.h"
#include "InspectorResourceController.h"
#include "PlayEnterPreflight.h"
#include "AssetReferenceDropRouting.h"
#include "../PrimitiveMeshFactory.h"
#include "../runtime/RuntimeBehaviorWorld.h"
#include "../physics/PhysicsRuntimeSession.h"
#include "../physics/PhysicsSceneBridge.h"
#include "../input/PlatformInputBackend.h"
#include "../scene/SceneRestoreTransaction.h"
#include "../assets/input/InputActionAssetLoadService.h"
#include <future>
#include <mutex>
#include "../core/FrameDiagnostics.h"
#include "ViewportImageLayout.h"
#include "SceneViewPresentation.h"
#include "../runtime/SceneRuntimeMutation.h"
#include "../scene/ColliderComponent.h"
#include "../scene/RigidbodyComponent.h"
#include "../scene/UIButtonComponent.h"
#include "../runtime/ui/SceneUILayoutSnapshot.h"
#include "../runtime/ui/SceneUIImageVisuals.h"
#include "../runtime/ui/SceneUIButtonHitRouting.h"
#include "../physics/PhysicsScriptAccess.h"
#include "../assets/prefab/PrefabAssetSerializer.h"
#include "../scene/PrefabInstanceSyncService.h"
#include "../core/Utf8Path.h"
#include "EditorProjectLifecycle.h"
#include "EditorShortcutRouting.h"
#include "EditorSceneSession.h"
#include "PrefabSourceLinkService.h"
#include "ScenePickingPolicy.h"
#include "EditorTheme.h"
#include "EditorIconAtlas.h"
#include "EditorI18n.h"
#include "BuildSettingsPanel.h"
#include "../player/PlayerRuntimeContext.h"
#include "../player/PlayerManifest.h"
#include "preview/ProjectAssetPreviewProviders.h"
#include "preview/InspectorAssetPreviewPolicy.h"
#include "../core/Log.h"
#include "../scene/Scene.h"
#include "../scene/ComponentPropertyRegistry.h"
#include "../scene/ScriptComponent.h"
#include "../runtime/CSharpScriptRuntime.h"
#include "../runtime/RotatorBehavior.h"
#include "../runtime/ValidationBehaviors.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <array>
#include <cstring>
#include <atomic>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <string_view>
#include <thread>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtc/quaternion.hpp>
#include <ImGuizmo.h>
#include <windows.h>
#include <commdlg.h>
```

### src/editor/EditorLayer.h

```cpp
#include "EditorConsole.h"
#include "EditorProjectPanel.h"
#include "InputActionsEditorModel.h"
#include "../runtime/ui/UIVisibilityDiagnostics.h"
#include "BuildSettingsWindowModel.h"
#include "BuildSettingsBuildController.h"
#include "ScriptInspectorController.h"
#include "EditorSelection.h"
#include "EditorCommandStack.h"
#include "EditorTransaction.h"
#include "SceneRevisionState.h"
#include "EditorPlayModeController.h"
#include "EditorPlaySessionSnapshot.h"
#include "SceneLoadRequestState.h"
#include "TransformCommand.h"
#include "GameObjectPropertyCommands.h"
#include "ComponentPropertyCommand.h"
#include "AddComponentCommand.h"
#include "RemoveComponentCommand.h"
#include "SetMaterialReferenceCommand.h"
#include "SetMeshReferenceCommand.h"
#include "SetModelReferenceCommand.h"
#include "CreateGameObjectCommand.h"
#include "DeleteGameObjectCommand.h"
#include "DuplicateGameObjectCommand.h"
#include "InstantiatePrefabCommand.h"
#include "PrefabInstanceCommand.h"
#include "ReparentGameObjectCommand.h"
#include "HierarchyPrefabSavePolicy.h"
#include "HierarchyController.h"
#include "HierarchyPanel.h"
#include "InspectorPanel.h"
#include "EditorBackgroundTasksPanel.h"
#include "EditorTaskViewModel.h"
#include "ProjectDiagnosticsPanel.h"
#include "preview/AssetPreviewApplicationSession.h"
#include "../assets/core/AssetBounds.h"
#include "../core/EditorRuntimeContext.h"
#include "../core/ProjectContext.h"
#include "../scene/SceneRestoreNotification.h"
#include "../runtime/RuntimeBehaviorRegistry.h"
#include "../runtime/RuntimeFixedStepClock.h"
#include "../physics/PhysicsContactEvent.h"
#include "../input/InputRouter.h"
#include "../input/InputActionRuntime.h"
#include "../scene/ComponentSnapshot.h"
#include "../scene/ComponentProperty.h"
#include "../scene/Transform.h"
#include "../scene/GameObjectId.h"
#include "../runtime/ui/UIDrawCommand.h"
#include "../runtime/ui/UITextLayout.h"
#include "../runtime/ui/RuntimeUiTypes.h"
#include "../runtime/ui/RuntimeUIPointerEventSystem.h"
#include "../runtime/ui/RuntimeUIKeyboardEventSystem.h"
#include "../runtime/ui/UIRuntimeLayoutSystem.h"
#include <glm/glm.hpp>
#include <imgui.h>
#include <ImGuizmo.h>
#include <array>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include <memory>
#include <filesystem>
#include <map>
#include <string_view>
#include <cstdint>
#include "EditorSceneDocumentState.h"
#include "EditorSceneSession.h"
#include "UIEditorPanelState.h"
#include "UIEditorPreviewFonts.h"
#include "UIEditorPreview.h"
#include "UIEditorViewport.h"
```

### src/editor/InspectorPanel.cpp

```cpp
#include "InspectorPanel.h"
#include "CameraComponentDrawer.h"
#include "DirectionalLightComponentDrawer.h"
#include "InspectorPropertyEditCoordinator.h"
#include "InspectorEditController.h"
#include "TransformComponentDrawer.h"
#include "InspectorResourceController.h"
#include "UIComponentDrawers.h"
#include "BehaviorComponentDrawer.h"
#include "InspectorPrefabSection.h"
#include "../runtime/RuntimeBehaviorRegistry.h"
#include "HierarchyController.h"
#include "EditorTransaction.h"
#include "GameObjectPropertyCommands.h"
#include "InspectorComponentMenu.h"
#include "EditorTheme.h"
#include "EditorIconAtlas.h"
#include "EditorI18n.h"
#include "../scene/Scene.h"
#include "../scene/ModelComponent.h"
#include "../scene/ScriptComponent.h"
#include "../core/Utf8Path.h"
#include "../core/Log.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <cstdio>
```

### src/editor/InspectorPanel.h

```cpp
#include "EditorPicker.h"
#include "EditorCommandStack.h"
#include "ScriptComponentDrawer.h"
#include "AssetInspectorPanel.h"
#include "InspectorObjectController.h"
#include "../scene/Component.h"
#include "../scene/GameObjectId.h"
#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>
```

## 14. InspectorPanel 当前迁移与接线补齐（2026-10-23）

### 14.1 本批实际范围

以第 13 节当前工作区为起点，不按 Git HEAD 或早期“尚未迁移”的描述重复搬迁代码。
已在 Panel 中的窗口、选择分流、空态/只读态、Header、组件顺序/标题/折叠、菜单与展示状态继续实际运行；
本批补齐协调与独立回归，不新建另一套 Panel/Controller/Selection/Undo，也不称整个 Inspector 拆分完成。

- **Header 提交收敛**：Active/Physics Layer 的命令构造、Scope/可写/目标校验、共享事务收尾移入已有
  InspectorObjectController::set_active/set_layer。借用小型 InspectorObjectTarget（Scope + GameObjectId），
  收尾后重取对象，执行原 SetGameObjectActiveCommand/SetGameObjectLayerCommand。
  Panel 仍按原 ID/顺序绘制并同步消费结果；Name 仍复用同一个 HierarchyController::edit_name。
- **失败接线补齐**：ObjectController 在 finish_active 后的组件约束/重复 Script/Behavior 拒绝分支保留取消结果，
  不再丢失 cancelled_ui_drag；收尾后也重新按 ID 获取对象。Prefab capture/build 失败同样保留已产生的取消标记，
  并在收尾后重读 Prefab 状态。没有更改命令历史或新增 Prefab 功能。
- **隐藏失效独立性**：Panel 在 validate/reset 清观察值之前捕获是否真正观察到本会话的 begin counter；
  复用 InspectorEditController::validate_target 校验 Scope、对象和组件，失效时取消同一会话。
  Script epoch 观察变化也取消本 Panel 的旧 Script 编辑。隐藏/只读/资产/选择变化按原方式收尾。
  不取消未观察归属的 Hierarchy 改名，不创建第二份事务；宿主原共享 reconcile 仍在面板前运行。
- **结构安全**：Prefab Revert 保持结束本帧详情绘制；其余结构操作后重新按 ID 读取。
  Remove 仍只在标题菜单形成请求，停止当前组件 body，最后在 Panel 返回后的原宿主安全点提交原命令。

EditorLayer.cpp/h **5753/704 行、67/74 include 未变**，本轮没有假装从 Layer 再迁出已经不存在的 Drawer。
InspectorPanel.cpp **524 → 531 行，include 27 → 26**；h 保持 **80 行、12 include**。
增加的是失效保护，未压缩代码、拆分成员实现文件、引入 .inl 或巨型公共头来凑行数；
约 500 行目标与超过 700 行职责复审规则继续有效。

### 14.2 Panel 的实际责任与状态

| 必须由 Panel 负责 | 当前实际入口 / 状态 |
| --- | --- |
| Inspector 窗口/ID 与分流 | draw；原 i18n Inspector 窗口；GameObject、只读 ModelNode、Project Asset 分支 |
| 空态、失效与 Play 不可编辑态 | validate + draw；无效源节点先记录 source 身份，再清失效选择并返回，不回退 owner Header |
| Header 展示 | header；名称 buffer/ID；Active/Layer 原控件、同步调用现有协调器 |
| 组件顺序/标题/折叠 | component_order、component_header；原十五类顺序、ImGui storage/ID 不变 |
| 增删菜单 UI 与请求 | add_menu、submit_remove；六个 Picker、add_object_、当帧 remove_，带当前 Scope 的返回请求 |
| 展示状态和输入清理 | scene_scope_、reset_ui_pending_、observed_edit_begin_、script_epoch_、名称及 Picker 值 |
| 子领域展示 | 调用原 Drawer、Script/Asset Inspector；Asset 子面板自持预览交互展示状态 |

Panel 不持久保存 Scene/GameObject/Component/Asset/Manifest entry 指针。
Frame 的 Scene、共享选择/栈/会话/名称协调、Script Controller/状态、Behavior Registry、Asset frame 是当前同步调用借用；
局部值快照不是新的权威资产。Panel::reset 只清展示值，不拥有或销毁共享服务，
宿主 Scene/Project/Play/关闭入口仍须先执行原会话生命周期，再 reset/hide，不能因 Panel 收尾而删去共享安全点。

### 14.3 暂留代码、过渡接口和删除条件

没有重新引入 InspectorLegacyDrawers、逐控件 std::function、EditorLayer*、friend、Host 或服务定位器。
所有复杂 Drawer 当前均已是独立函数，下面暂留的是**领域展示组装/调用编排**，不是旧 Layer Drawer 回调：

| 当前接口 / 暂留内容 | 仅当次借用 / 实际消费者 | 替代归属与删除条件 |
| --- | --- | --- |
| Panel::script 的 ScriptDrawerData/choices 组装 | 当前 Scene/Manifest/Registry 值视图；ScriptComponentDrawer + ScriptInspectorController | 若后续收敛，归现有 ScriptInspectorModel/Controller 的窄展示读取能力；读值、类型/epoch 校验与只读回归通过并接到唯一生产路径后删除通用 Panel 组装，不能迁回 Layer |
| Model/Mesh、UI Texture/Font Picker 的动作消费 | Scope/ID + 原 ResourceController 同步调用；命令后重读 | 后续逐域评审现有资源展示适配器；原 UUID/Artifact、Generation、ID/时序与事务回归通过才替换，不建逐控件转发网 |
| Prefab read/draw/apply 编排 | InspectorPrefabSection 的值数据/结果 | 已有专责模块；无需为降低 Panel 行数再建 Host，若以后整合到领域 Section 只许窄的同步借用，保留替换后提前结束 |
| component 返回值 | Layer 在 draw 返回后重验选择/源权限/Scope，调用现有 ObjectController | 当前明确安全点，可保留；只有现有协调器能在同一时机完整校验目标/权限时才收窄，不能提前 Remove |
| cancel_ui_drag | Layer 清原 UI Editor drag/resize 展示值 | 必要跨模块取消意图；只有 UI Editor 有独立窄取消入口并接管原状态后才替换 |
| script_sources | Layer → 原 Project 源码定位服务 | 必要平台/服务接线；只有原源码定位能力可被安全借用并同步替换全部调用者才迁出 |
| asset_edit | Layer → EditorProjectPanel 原保存/Registry 事件 | 必要 Project 资产接线；只有原保存服务具备独立窄入口和同等身份验证后才替换，不把磁盘保存或 Scene Undo 搬进 Panel |
| Script/Asset/Behavior 的 Frame 字段 | 当次有效，不捕获 frame/组件/Panel 地址；texture resolver 沿原 GPU bridge | 不机械清空必需服务借用；若新增巨大服务面须重新审查，不作为万能 Context 演化 |

Panel 不调用 Manifest::load，不推进编译服务或 Managed 生命周期；
Script refresh/发布结果仍在原宿主阶段。Asset Material 保存算法、异步资源结果提交、Preview CPU/GPU pump、
资源退休及项目生命周期保持原服务所有权。MeshRenderer 内联材质参数的既有非事务语义仍是已记录限制，
本批不擅改其保存/Undo 行为，不宣称所有资源编辑已经事务化。

### 14.4 独立 Panel 回归与验证口径

独立 SenTwinPrefabDataTests 不链接 EditorLayer.cpp；复用真实 Scene、原命令/栈/唯一会话与受控领域 resolver。
本批扩展 InspectorPanelTests，不新增通用 UI 框架，不添加只检查文件组织的“行为测试”。

| 覆盖 | 本批检查方式 |
| --- | --- |
| 空选择、失效对象 | 原空态输入回归及目标删除后选择/请求清理 |
| Project Asset / GameObject、Play | 原实际 Panel 分流、Material 与 Play 锁；不以无 Drawer 回调冒充资产展示 |
| ModelNode 只读和失效 | 源名称保留；Play 下仍显示源身份；无效源本帧无 Position/Add Component、不能升格 owner |
| Name、Active、Layer | Name Enter/Escape、Active 点击；Name/Active Undo 与 Redo；Layer 原命令和 Undo；过期/只读 Header、非法 Layer 拒绝无历史 |
| 顺序、折叠、增删约束 | 实际文字顺序 Transform→Model→Camera；Camera 折叠；真实 Transform 标题菜单禁用 Remove，真实 Add Picker 搜索已有 Camera 后 Enter 不产生请求 |
| Picker 失效和 Scope 切换 | 原隐藏 Scope 切换回归；新增打开 Picker 后删除目标并隐藏，不能保留旧请求 |
| 隐藏事务失效 | 通过 Name 鼠标/文本输入建立 Panel 所属会话；不调用宿主 reconcile，直接切 Scope 或删除目标后隐藏，断言会话结束/无新历史 |
| Prefab 替换后地址安全 | 鼠标事件点击真正 Revert 按钮 → 原 PrefabInstanceCommand → 实际删除/恢复子树；本帧无 Header/Drawer/Add，下一帧按 ID 绘制，Undo/Redo 恢复 |
| 失败取消标记 | 受控共享会话（UI drag merge key）触发重复组件拒绝和不支持组件的 Prefab capture 失败；断言 cancelled_ui_drag 保留、无新历史/部分子树替换 |
| 其他面板输入与共用会话 | 保留 Hierarchy 未被观察的名称会话、其他文本框焦点与输入不被 reset 抢走 |

Prefab/菜单新用例是真实 ImGui 输入和实际命令，不是直接调用命令冒充鼠标通过；
失败取消标记是明确的受控事务单测，**不是 UI Editor 跨面板鼠标测试**。
测试曾因夹具未启用正式 ImGuiLayer 已启用的 NavEnableKeyboard，Escape 未关闭菜单而失败；
已按正式配置修正夹具并保留禁用断言，没有修改产品快捷键或放宽截图容差。
现有固定 GLFW/OpenGL Inspector 截图回归继续比较原基准，未重录图片。

本批 SenTwinEditor、共享 Scene/命令测试及独立头检查 Debug 构建成功（parallel 6）；
最终相关 CTest **78/78 通过，68.91 s，无跳过**，包括原 Hierarchy/Inspector 窗口回归及属性/资源/事务/生命周期相关测试。
证据：build/inspector-panel-followup-final-build-20261023.log、build/inspector-panel-followup-regression-20261023.log；
Inspector 原基准图比较与故障差异自检分别在 build/sentwin/Testing/InspectorUi/17927390086402804、17927390211574843。
共享测试 compile/read/link tlog 中 EditorLayer.h/cpp/obj 匹配为 0，没有间接依靠宿主完成独立测试。
独立头检查仍禁 PCH/Unity；未启动正式 Vulkan Editor，也未将隐藏 ImGui/GL 窗口当 OS 鼠标/正式 GPU Preview 验收。

### 14.5 手动验收与停止点

使用独立项目副本，不自动保存测试操作，不对原资产执行删除/Reimport：

1. Inspector 在空选择、GameObject、Project Material/Model/Texture 和只读 ModelNode 间切换；无效/Loading/Missing 源节点不得显示 owner 编辑入口。
2. Name 输入 Enter/失焦/Escape，Active/Layer；检查一次历史、Undo/Redo、Scene/Hierarchy 同步和窗口/控件 ID。
3. 组件顺序/折叠重开、Add Picker 搜索、必需组件禁删/依赖限制、Remove 后无失效控件。
4. 名称或属性编辑中隐藏/折叠、切选择/Scene/Project，Picker 打开时目标删除，确认无旧提交或其他面板输入被清除。
5. Prefab Revert/Unpack、Undo/Redo，检查替换后下一帧正确；Inspector/Gizmo/UI Editor 交替连续编辑，失败分支不残留 drag。
6. 正式 Vulkan Editor 的跨面板资源拖放、高 DPI、真实 Preview、Play/Stop 和关闭组合仍为人工项。

到此暂停；本批完成 Panel 接线与专项回归，不宣称 Inspector 全部拆分完成，不迁移 Play Mode 或关闭流程。

## 15. InspectorPanel 外壳与依赖边界最终复核（2026-10-23）

逐项复核展示状态/宿主副本、业务与资源所有权、四类窄值意图、原命令/唯一会话、隐藏/切换/失效与独立公共头。
本次未发现新的重构缺陷，生产代码、测试实现及 CMake 未修改；仅新增收尾记录并更新本文。
Panel 保持 531/80 行、26/12 include，Layer 保持 5753/704 行、67/74 include。
相对于第 13 节，Panel.cpp 524→531、include 27→26，Header 命令依赖已移入真正构造命令的既有 ObjectController。
没有通过压缩、.inl、分散 Panel 成员实现、万能 Context 或巨型头规避边界；531 行不代表全部业务收敛，700 行仍为强制复审警戒线。

Debug Editor、共享测试和 19 个首 include 头检查重新编译通过；78/78 相关 CTest（67.71 s）通过，无跳过。
真实 ImGui/GL 窗口截图和 Scene/历史联合回归通过，原基准未重录；正式 Vulkan Editor/跨面板/DPI/Preview 和生命周期组合仍待人工。
源码/包含方向无 EditorLayer 返向依赖或旧回调桥，共享测试 compile/read/link tlog 无 Layer.h/cpp/obj。

本轮顺序测得同一 SenTwinEditor Debug、parallel 6 暖缓存增量：无修改 6.6366 s（0 TU），
Panel.cpp 15.1469 s（仅自身），Panel.h 46.5805 s（UIEditorPanel/ImGuiLayer/InspectorPanel/EditorLayer 四 TU），
Layer.h 40.6814 s（UIEditorPanel/ImGuiLayer/EditorLayer 三 TU）。探针只触发 mtime，内容及原时间戳恢复；不与全量构建比较。
这些是当前四组基线，**不是专项头治理的前后 A/B**，不支持编译提速或运行时 FPS 承诺。
上一条要求手动通过后开展的进一步 Header 降耦尚未实施，不能追记为完成；本轮依赖治理结论仅限已落地 include 清理与独立性复核。

已迁出、暂留 Drawer/Script/资源编排、窄接口替代归属与删除条件、保留的昂贵头依赖、精确结构表/构建方法、
日志、自动与人工边界见 [本轮收尾记录](inspector-panel-close-review.md)。
本轮完成的是 InspectorPanel 外壳、展示状态及已落地相关依赖治理的收尾审查，不是整个 Inspector 拆分完成。
按记录中的简短清单等待人工确认；不暂存、不提交、不清理无关工作区修改，不继续其他迁移。

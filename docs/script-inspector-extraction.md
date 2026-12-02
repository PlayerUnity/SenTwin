# Script Inspector Drawer 提取

2026-10-23。本批只迁移现有 C# Script Inspector 展示与操作协调；不修改 C# ABI、运行调度、编译发布或热重载策略。

## 边界与数据有效期

`EditorLayer 帧调度 → 原 Project/Compilation Service 更新 → 已发布 Manifest 刷新 → InspectorPanel → ScriptComponentDrawer 值意图 → ScriptInspectorController → 原命令/唯一 EditorEditSession → 原 Scene 通知`。

- ScriptComponentDrawer 只绘制类型化字段、脚本选择器、编译/运行/Missing/错误信息，返回拥有值的字段、绑定、拖放和源码定位请求。窗口、组件 Header 与折叠仍由 Panel 按原路径绘制。没有 Scene、编译服务、程序集、Managed Object、GCHandle 或 GPU 所有权，也没有异步回调。
- InspectorPanel 自持 Script Picker；不再通过访问器交给 EditorLayer。当前帧借用 ScriptInspectorController 和 ScriptInspectorStatus，draw 返回后不保存这些借用。Drawer 得到 ScriptSnapshot、可选类型定义和诊断值快照，不跨命令保存组件、Manifest 节点或 Registry entry 地址。
- ScriptInspectorController 只持有已发布 Manifest 的展示模型及缓存键，不拥有编译服务。缓存键是项目 UUID、Project Generation、Compile Generation、Manifest 路径和 available；编译失败不丢掉同一已发布 Generation 的有效类型。即时失败/编译进度/等待 Stop 来自原服务的最新反馈，而不是该缓存推测。
- 属性和绑定操作每次重新校验稳定 GameObjectId、Scene/Project Scope、命令栈可写状态和 Manifest epoch；选择器重新验证当前 Registry 中的 UUID、脚本类型和 Missing。外部 Scene/Hierarchy 脚本拖入和 Inspector 绑定共享同一协调器，不保留两套 attach 算法。
- 继续使用 ScriptSnapshot 重载的 ComponentPropertyCommand 和原 AddComponentCommand；单 ScriptComponent 约束由现有 Scene/Component Descriptor/命令校验。属性请求只改变对应稳定 PropertyId 或 Enabled，保留其他字段、未知字段及绑定身份。
- Begin/Before、preview、changed、commit/cancel 只在原 EditorEditSession 中保存。删除 Layer 的 Script Before/PropertyId/changed/目标缓存以及旧事务别名，没有第二套事务、历史或 Dirty。Inspector、Gizmo、UI Editor 通过已有 finish 路径竞争同一个会话；UI drag 取消仍返回宿主清理意图。
- 宿主每帧在原 script refresh 之后处理 Manifest 换代，不依赖 Inspector 是否可见。换代取消旧 Script 编辑；Panel validate 在 Begin 前关闭旧 Script/Add Component Picker，清理旧活动输入。Scope、目标、组件、绑定变化以及选择、Escape、失焦、模态、Play/Stop/关闭继续经过现有生命周期安全点。

## 保持与限制

保留原 Inspector 窗口/组件 Header、控件 ID 与顺序、无额外 Script PushID、类型字段顺序、Drag 速度（Int 1、Float/Vector/Quaternion 0.05）、512 字节字符串/引用输入缓冲及原 Theme/DPI。Script 选择按钮仍使用 `###SelectScriptType`，Picker 使用 `ScriptTypePicker`，Enabled/Source/Compile State/Runtime State/诊断按钮 ID 不变。

字段继续覆盖 Bool、Int、Float、String、Vector2/3、Quaternion、Color、GameObjectId、AssetUuid。属性缺省值与不兼容旧值保留/警告复用 ScriptInspectorModel，不破坏 UUID、TypeId、序列化数据。Play 中只读展示仍保留，ModelNode 不提升为 owner 编辑权。等待 Stop 使用原 ScriptCompilationFeedback 的真实状态，不触发提前程序集应用。

未迁移编译/SourceMonitor 更新、程序集发布、运行时绑定、项目关闭、后台结果消费或业务脚本调度。后台任务没有捕获 Panel/Drawer。错误定位请求由宿主当帧调用原 ProjectPanel.open_script_source，失败/IDE 行为仍是原服务范围。现有 ComponentSnapshot 公共头仍包含多个组件定义，本批未扩大为 Snapshot 头治理。

## 结构指标与验证证据

Layer.cpp 6725 → 6346 行（减少 379），h 770 → 734 行；直接 include 保持 71/76。ScriptComponentDrawer cpp/h 为 155/35 行，ScriptInspectorController cpp/h 为 158/45 行；Panel.cpp 444 → 500 行。
这些只是结构指标，不代表性能提升或整个 Inspector/EditorLayer 拆分完成，仍未达到整体 Layer.cpp 低于 3000 行完成线。

本批新增真实 Scene/原命令协调与 headless ImGui 测试，共享 SenTwinPrefabDataTests，不链接 EditorLayer.cpp。独立首 include 检查排除 EditorLayer、ScriptCompilationService、CSharpScriptRuntime 完整类型；共享测试 tlog 未发现 EditorLayer.h/cpp/obj。

SenTwinEditor Debug、SenTwinEditorHeaderChecks 和相关测试目标构建成功（parallel 6）。最终 **65/65 CTest 通过，47.84 秒，无跳过**；包括原 55 项联合回归、新 Script Drawer、编译/Source Monitor/编译集成、Managed fixture/测试、Native ABI 与脚本 Runtime 契约。测试耗时不是 Editor 性能结果。

自动覆盖：十种类型字段、一次历史/预览/Undo/Redo/nochange/Escape、Play 锁、失效目标/Scope/Manifest epoch、UUID/TypeId 绑定/清除、单组件约束、中文路径源文件拖入协调、未知/不兼容字段保留、真实 ImGui Enabled 点击/Float 拖动/Picker 确认/源码请求、隐藏换代取消 Picker、等待 Stop/失败/Missing/迁移警告展示。旧 ComponentPropertyRegistry 回归继续覆盖脚本持久化和资源改名/缺失，原编译服务/Managed/Runtime 契约及 UI/Physics 联合回归另行运行。

构建/最终回归日志：`build/script-drawer-final-debug-build-20261023.log`、`build/script-drawer-final-regression-20261023.log`。初次新增测试缺少必需 Transform 的夹具失败已修复；测试编译中的 const GetID/UUID 命名错误也已修复并重跑，未跳过失败项。前序日志保留，不将其作为成功证据。

本轮没有正式启动桌面 Editor 或执行真实 C# 编辑、跨窗口拖放、DPI、UI Editor 鼠标联动、物理画面或切换关闭组合；headless 控件和受控服务测试不冒充人工验收。

## 脚本 / UI / Physics 联合人工清单

使用独立项目副本，不保存测试操作到原项目；只使用当前真实支持的组件/属性。

1. Script：Add Component 选择编译成功的类型，检查单组件限制、UUID/TypeId、字段顺序和折叠；选择/替换/None/Project 拖入，确认名称、父级、Active、Transform 不变，Undo/Redo 恢复绑定和字段。
2. 连续输入/拖动 Script 数值、字符串、Vector、Color；检查一次 Undo、Enter/失焦提交、Escape 取消、无变化无历史。测试源字段类型变化后的保留警告、编译错误定位/复制、Missing 安全状态和保存重开。
3. 隐藏/折叠 Inspector 后从 IDE 保存 C#；检查编译仍完成，重新展开字段已刷新。打开 Picker 或编辑字段时编译换代、删除目标或切换 Scene/Project，确认旧请求不写入新目标。
4. Play 中改 C#，检查“ready after Stop”、当前会话不混程序集、Inspector 只读；Stop 后应用正确类型。检查失败/恢复、快速重新编译、项目关闭和 Editor Shutdown。
5. UI：Canvas/Rect/Image/Text/Button 修改、Texture/Font 选择/拖放/清除/Missing；UI Editor 移动/缩放与 Inspector/Script 切换，检查预览、布局/命中、实际字体/纹理、一次历史和 Escape。
6. Physics：现有 Rigidbody/Box/Sphere 属性、Layer/Trigger/质量及互斥/依赖限制；连续输入、删除组件/Undo、线框更新和 Play 只读。跨 Script/UI/Physics/Gizmo 编辑后检查没有串事务或错误目标。
7. 联合：保存重开、Play/Stop、切换 Scene/Project、加载中删除恢复和正常关闭。以上正式画面、真实外部编译与生命周期组合尚待用户验收。

Behavior Drawer、Prefab/Asset Inspector/预览、Scene/Game/Picking、UI Editor 与 Play/Project 生命周期仍在各自原职责位置；本批不继续迁移。

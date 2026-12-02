# Rigidbody / Collider Inspector Drawer 提取

2026-10-22。本批仅迁移当前 BoxCollider、SphereCollider 与 Rigidbody，未新增 Collider 形状、物理属性或运行时编辑能力。

## 边界

InspectorPanel 直接调用 ColliderComponentDrawer / RigidbodyComponentDrawer；Drawer 接收当次值快照与稳定 Scope/GameObjectId/ComponentType，返回原 InspectorPropertyEdit 值操作。两个公开头不包含 Collider/Rigidbody 实现或 PhysicsWorld/Runtime Session，不保存组件、Body 或场景地址。

复用无状态 InspectorPropertyEditCoordinator，新增两种 Registry 类型校验读取入口；唯一 EditSession、Before、预览、连续合并、提交/取消、CommandStack 和 Revision 不复制。
写入仍为 ComponentPropertyCommand → 原 resolver → ComponentPropertyRegistry.write_property → Scene.notify_component_changed。
无新增 Controller、万能 Context、异步任务或资源所有权。

移除 Layer 的两份旧 Drawer 定义/声明、三个 legacy 分支及不再使用的两个组件前置声明。Layer 仍保留物理可视化编排及其必要 cpp include：Edit 可视化读取权威 Collider/Transform，Play 可视化读取原 Session；不把这部分生命周期作为 Drawer 搬走。

## 保留的 UI 与操作

- Box/Sphere 各 7 项：Enabled、Center (m)、Is Trigger、Contact Enabled、Friction、Bounciness，以及 Size (m)/Radius (m)。中心速度 .01、范围 -100000～100000；尺寸/半径速度 .01、最小值沿用 ColliderComponent::kMinimumExtent (.001)、UI 上限 100000；摩擦/弹性 .01、0～1。
- Rigidbody 14 项：Enabled、Motion Type、Mass、Use Gravity、Linear/Angular Damping、Initial Linear/Angular Velocity、Freeze Rotation、Allow Sleep、Interpolation、Collision Detection、Max Linear/Angular Velocity。质量 .001～1000000，阻尼 0～1000，最大速度 .001～100000；浮点速度 .01，原默认格式、单位、无新增精度/范围规则。
- 原 BoxCollider/SphereCollider/Rigidbody PushID、标签、Tooltip、组件 Header、控件顺序和单位文字保持。Is Sleeping 仍只读；缺少 Collider 的提示保留。
- 三个 Combo 使用原协调器已有 discrete 事件路径，确保 Popup 选值在 opener 失活后仍提交一次原属性命令；不增加新枚举值或历史机制。
- Physics Layer 仍在 GameObject Header；旧 Collider-local Layer 继续保存兼容，但不新增独立 UI，也不替代对象 Layer。
- Edit 中只编辑 authoring 数据，不创建 PhysicsWorld；Play 继续禁用持久 Inspector 编辑。源 ModelNode 仍只读。组件依赖、Box/Sphere 互斥及删除限制继续使用原 Descriptor/Header/命令。
- 隐藏/选择变化/失焦、Escape、无变化、非法值、Scope/对象/组件失效仍走原唯一会话协调；没有另一份物理事务。

## 结构与验证

Layer.cpp 7266 → 7112 行（-154），h 794 → 788 行；直接 include 保持 75/76。新 Collider cpp/h 41/15 行，Rigidbody cpp/h 42/18 行。行数是结构指标，不证明性能或正确性；整个 EditorLayer/Inspector 拆分未完成。

SenTwinEditor Debug、共享真实 Scene 测试和两份新增独立首 include 检查构建成功（parallel 6）。公开头检查确认 ColliderComponent/RigidbodyComponent 与 PhysicsWorld 仍为不完整类型；共享测试实际 tlog 中 EditorLayer.h/cpp/obj 命中 0。

最终相关 **45/45 CTest 通过，35.82 秒，无跳过**。日志：

- `build/physics-drawer-final-verified-build-20261022.log`：Editor、共享测试、独立头检查。
- `build/physics-drawer-final-debug-build-20261022.log`：补建 Physics Foundation/Contact 测试。
- `build/physics-drawer-final-regression-20261022.log`：完整相关回归。

新增 SenTwinPhysicsDrawerTests 覆盖全部 28 个可编辑属性：Registry 读值/类型校验、预览不进入历史或 Revision、Scene 通知、一次提交、Undo/Redo、无变化、连续预览/Escape、非法质量/NaN/类型回滚、只读 Sleeping、过期 Scope、对象/组件失效、选择/失焦收尾、独立 `.scene` 保存重开及新旧 Layer 分离。

真实 headless ImGui 检查 Mass/Trigger 原 ID 与命中位置、连续 Mass 拖动、Motion Popup 选值、Radius 数字 Enter 和原单位提示；完整 InspectorPanel 测试确认物理 Drawer 不经宿主回调、Play 锁定仍生效。现有 Add/Remove/Registry 回归覆盖依赖、互斥与快照恢复。

测试专用 PhysicsSceneBridge/RuntimeSession 在完成 authoring 命令后启动，验证真实物理描述的质量、Layer、Trigger、摩擦与 Box 尺寸，以及稳定 reconcile 不重复创建 Body；物理实现头仅出现在测试/实现文件。原 Physics Foundation/Contact/RuntimeSession/SceneBridge 回归一起通过。该测试不代表允许 Play 中 Inspector 编辑。

没有改动物理后端、Scene 通知、可视化或正式渲染实现。正式 Editor 的物理线框、跨面板操作、DPI、Play/切换/关闭组合未人工验收；不将控件/描述测试称为实际画面正确。

## 手动验收建议

1. 独立 Scene 添加 Box 或 Sphere 与 Rigidbody，核对原控件/单位/默认值；互斥、依赖及 Remove/Undo 与以前一致。
2. 连续拖动质量、尺寸、中心/半径，数字 Enter、失焦、Escape，检查一次历史和 Undo/Redo；切选择、删组件不残留预览。
3. 切换 Trigger、Contact、运动模式、插值/碰撞选项、Gravity、阻尼和速度；确认 Physics Layer 仍由对象 Header 管理。
4. 开启原物理可视化并进入/退出 Play，检查形状和物理行为，Play 中不得通过 Inspector 改写持久属性；独立副本按需保存重开。

未操作或保存用户真实 Scene；测试持久化仅写临时独立项目。本批停止，等待用户验收。

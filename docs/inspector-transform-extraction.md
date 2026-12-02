# Inspector Transform Drawer 与唯一编辑会话

2026-10-22。本批迁移现有 Transform 控件及 Inspector/Gizmo 编辑协调，不表示整个 Inspector 已拆分完成。

## 边界与状态

- TransformComponentDrawer 接收当次值快照与 Scope/GameObjectId，输出固定九项轴事件和 Reset 请求。保留 Position/Rotation/Scale、原 ID/table、速度 0.01/0.1/0.01、默认精度、Euler degrees 与原旋转表示。无跨帧组件地址、Scene 或事务所有权。
- 无状态 InspectorEditController 逐次借用 Scene、原 CommandStack、唯一 EditorEditSession 和已有 EditorCommandContext；没有新增万能宿主接口。Before、目标、operation、preview、changed 仍在原会话中。
- InspectorPanel 直接消费 Drawer 操作，不再经 legacy.component 转发 Transform。写入继续原 TransformCommand → resolver.apply_transform → Scene.notify_game_object_changed。
- EditorLayer 保留唯一会话、生命周期调用和 ImGuizmo 输入绘制；Gizmo 仅保留正在使用/取消后等待释放两个输入 latch，以及原模式/Snap 展示配置。Name、Script Snapshot、UI Rect 与其他 Drawer 剩余职责未扩大迁移。

## 编辑与生命周期规则

激活先收尾旧有效会话，再读取权威 Local Before；实时预览，失活/Enter 提交，无变化不入历史，Escape 恢复 Before。descriptor 的来源/操作/轴身份避免旧控件结束新轴或 Gizmo；TransformCommand 原 merge key 与合并机制不变。无效新目标不会抢走旧会话。

Gizmo 复用同一入口；inverse(parent-world) × manipulated-world 与原 TRS 分解迁入协调器，不改变 Local/World、Quaternion/Euler、精度或 shear 表达能力。不可逆/非有限父矩阵拒绝并取消。Bounds、RenderProxy、Picking 输入、SceneRenderData 和 Revision 仍走原通知/命令路径。

宿主在所有面板之前 reconcile，隐藏 Inspector 不停止失效处理。选择、失焦、模态弹窗结束有效编辑；Escape、不可编辑、Scope/目标/组件失效取消。ModelNode 源选择不能成为 owner 编辑许可。Play、Scene/Project 切换和关闭仍在原生命周期安全点收尾，旧 Scope 不写入新 Scene。Gizmo 被结束后等待释放，防同次拖动复活。

Reset 先取消未提交 preview，再读 authored Before 执行原 Reset TransformCommand；Undo 不恢复无独立历史的中间预览。这一安全修正有专门回归。

## 结构记录

| 项目 | 本批前 | 本批后 |
| --- | ---: | ---: |
| EditorLayer.cpp 行数 | 7972 | 7622 |
| EditorLayer.h 行数 | 826 | 800 |
| cpp/h 直接 include | 75/76 | 76/76 |

删除 draw_transform_component、process_inspector_transform_item、reset_selected_transform、commit_gizmo_edit_transaction 及声明，两套目标/Before/operation/changed 和会话别名，以及未读的 gizmo_world_before。Drawer cpp/h 53/27 行，Controller cpp/h 148/34 行。cpp 减少 350 行（4.39%）仅是结构指标，不证明性能或行为正确；未达到整体低于 3000 行的完成线。

## 验证

- SenTwinEditor Debug、真实 Scene/命令共享测试、两个新增独立首 include 头检查构建成功（parallel 6）。日志 `build/transform-drawer-final-build-20261022.log`；夹具修正重建 `build/transform-drawer-test-rebuild-20261022.log`。
- 最终相关 **37/37 CTest 通过，30.84 秒，无跳过**；日志 `build/transform-drawer-regression-20261022.log`。
- 覆盖 P/R/S 预览/一次历史/Revision/UndoRedo、无变化、NaN、Escape、控件交接、Inspector/Gizmo 竞争、无效目标、Scope、对象/组件失效、选择/失焦/弹窗、Reset authored Before。
- 真实 Scene 的受控 World 矩阵覆盖旋转且负非均匀缩放父级、RenderProxy、SelectionId、Bounds/SceneRenderData 和奇异父矩阵拒绝；不是 ImGuizmo 鼠标或屏幕 Picking 测试。
- headless 真实 ImGui 覆盖九控件原 ID/命中、连续拖动、Rotation 数字 Enter、负 Scale、Escape；不是正式桌面/DPI/Vulkan 画面验收。
- 独立测试实际 tlog 中 EditorLayer.h/cpp/obj 命中 0；新公开头独立首次包含编译通过，Controller 无成员，无 friend/宿主回调网。
- 首次新增测试夹具漏加 Transform，直接解引用空 optional 导致 MSVC 断言。已补齐组件并增加有诊断的值检查，完整重跑通过；保留失败日志 `build/transform-drawer-focused-final-ctest-20261022.log`，未跳过或放松产品断言。

## 待用户人工验收

1. 独立 Scene 连续拖 P/R/S，输入 Enter/失焦提交、Escape 取消；Undo/Redo 确认一次操作一条历史。
2. Inspector → Gizmo → Inspector，拖动中 Escape、切选择、弹窗、折叠/隐藏；确认无残留预览或重复历史。
3. 旋转、负非均匀缩放父级下测试 Local/World Gizmo、Bounds/轮廓/Picking；零缩放父级安全拒绝。
4. 编辑时目标删除、组件失效，Play/Stop、Scene/Project 切换和关闭；源节点只读不能编辑 owner。
5. Reset/Undo、保存重开、高 DPI/实际字体控件位置和精度。按需保存自己的内容，不自动保存测试 Scene。

上述正式桌面/Gizmo鼠标与生命周期组合未执行；没有操作用户真实项目或真实 Reimport。

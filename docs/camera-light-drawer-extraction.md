# Camera / DirectionalLight Drawer 与编辑协调（2026-10-22）

本批只迁移原有 Camera 三项及 DirectionalLight 八项属性，不新增组件或渲染能力。
Inspector 其他 Drawer、Script Snapshot、Prefab、资源预览及项目关闭仍未整体迁移。

## 实际边界

```text
InspectorPanel → Property Registry 读取的值快照 → Camera / DirectionalLight Drawer
                  ↑                                  ↓
      InspectorPropertyEditCoordinator ← Scope/ID/PropertyId/候选值/控件事件
                  ↓
    唯一 EditorEditSession + 原 CommandStack / ComponentPropertyCommand
                  ↓
       原领域 resolver → ComponentPropertyRegistry → Scene 通知
```

- `CameraComponentDrawer.h/.cpp`、`DirectionalLightComponentDrawer.h/.cpp` 只接值快照和稳定目标，
  返回固定大小的 3/8 项值操作数组。无 Scene、Component、AssetManager 或宿主指针，无宿主回调。
- `InspectorPropertyEdit.h` 是小型值协议：原 Scope、GameObjectId、ComponentType、PropertyId、
  类型化候选值及 activated/deactivated/Enter/Escape/changed。捕获函数立即采集最后控件的 ImGui 状态。
- `InspectorPropertyEditCoordinator` 无成员，逐调用借用 Scene、原命令栈、唯一编辑会话和执行 context。
  经 Registry 读值/类型检查，按完整 Scope 和目标校验，复用原 ComponentPropertyCommand 预览/提交/取消。
  Before、目标、PropertyId、预览状态只存在原 EditSession descriptor，不建立第二份事务。
- EditorLayer 删除两个旧 Drawer、声明和泛型属性编辑的缓存 Before/PropertyId；
  其余组件的 `process_component_property_item` 暂保留为采集控件事件的窄适配，实际算法委托同一协调器。
  没有保留两份泛型事务实现，Script Snapshot 的专属 before/属性字符串逻辑仍暂留宿主。
- InspectorPanel 原 Camera/Light 通用标题、图标、排列和折叠 ID 不变，不再调用 legacy.component 的对应分支。
  操作在本组件控件绘制完后、下一组件前同步消费，不排队跨帧；这是原同帧写入时序的明确收敛，
  不是承诺逐控件内部指令执行顺序完全不变。

新模块的本地 quoted-include 闭包 86 文件，无 EditorLayer/ImGuiLayer。
原领域 resolver 仍由宿主实现，继续负责 Registry 写入和 Scene 通知；这不是反向 UI 依赖。
测试以真实 Scene/命令与受控 resolver 独立运行，不链接 EditorLayer.cpp。

## 保持的属性和 UI

所有控件 label/i18n、顺序、默认格式及原 ID scope 不变，没有新增 PushID 或包装窗口。
标题仍为 `CameraComponent` / `DirectionalLightComponent` 的原稳定键。

| 属性 | 控件 / 原参数 |
| --- | --- |
| FOV | DragFloat，速度 0.1，1–179，原默认格式（度） |
| Near / Far | 0.01、0.001–10 / 10、10–1000000，原单位与格式 |
| Color / Intensity | ColorEdit3 默认 flags / DragFloat 0.05、0–100 |
| Cast Shadows | 原 Checkbox |
| Shadow Strength | 0.01、0–1 |
| Shadow Bias / Normal Bias | 0.0001、0–0.1 / 0.001、0–1 |
| Shadow Distance | 1、0.1–100000 |
| Shadow Resolution | 原 Combo、原项目字符串，仅 1024/2048/4096 |

未使用 InspectorModel 的直接 apply_* 写组件函数绕过命令；只复用其值类型。
类型、范围、有限数和分辨率合法性仍由现有 ComponentPropertyRegistry 决定。
预览、Undo、Redo、取消均继续通过 write_property/notify_component_changed，
保留 Camera、Lighting、ShadowSettings、SceneRenderData 的通知与 Generation 更新。

## 编辑与生命周期规则

- 激活时读取当前权威 Before；连续 changed 更新原会话；释放/Enter 提交一次历史。
  返回原值/未改变取消，不创建历史；Escape 恢复 Before；非法输入取消并回滚整个当前预览。
- 分辨率 Combo 选择有明确 discrete 事件：弹出列表的选择可能晚于 opener 失活，
  此时一次选择仍完整 begin/preview/commit，不因丢失 activated 而无声忽略，也不制造额外历史。
- 窗口失焦、选择/资产/源选择变化按原收尾方式结束有效编辑。
  对象/组件失效、不可编辑或 Scope 变化取消；旧 Scope 不写入新 Scene。
  若对象/组件已经删除，无法恢复不存在的目标，取消报告失败但清除会话，不产生半条历史。
- 宿主在面板绘制前调用协调器 reconcile，Inspector 折叠时仍执行，
  Panel 上一批的隐藏收尾也保持。UI Editor drag 的取消信号通过 bool 值返回，宿主只清自己的拖动标记。
- Name、Transform 和 Script Snapshot 的原 owner 判断增加 descriptor 的目标/组件/操作身份核对。
  不能只凭共同的 Inspector source tag 或过期缓存，误认新 Camera/Light 属性会话。
  名称失效缓存不能取消属性会话已有专门回归，未新增另一套 Selection/Dirty/Undo。

## 验证与规模

新增测试复用现有 Scene 测试程序，不另编一套 Scene runtime：

- 11 项属性的连续预览、一次历史、Undo/Redo、Scene/Camera/Lighting/Shadow 通知。
- 无变化、Escape、错误类型、越界/NaN、有效预览后非法值的回滚、只读/过期 Scope 拒绝。
- 失焦/选择变化收尾、Scene 关闭/Generation 变化、组件移除、对象删除、名称与属性会话隔离。
- 真正 ImGui 控件队列驱动 FOV 拖动/数字输入 Enter、ColorEdit3 拖动及 Shadow Resolution 下拉选择，检查原控件 ID、历史和 SceneRenderData；
  不是直接调用 setter 冒充控件输入。它仍是 headless ImGui，不是正式桌面/GPU 画面验收。
- Camera/Light/协调器各自以公开头为第一个 include 的 compile-only TU，断言 EditorLayer 不完整，
  协调器为空类型；无 PCH/unity。

SenTwinEditor Debug、共享 Scene 测试程序、原 ComponentProperty/ComponentPropertyRegistry 测试目标、
三份独立 Drawer/协调器首 include 检查均构建通过。
最终相关 CTest **36/36 通过，31.25 秒，无失败或跳过**。新增 Drawer 测试 0.23 秒，
原 Registry 测试 0.17 秒；InspectorPanel、TransformInspector、命令/事务、Session、
Hierarchy 窗口截图、Play/Scene restore、Physics、预览与 BuildWorkflow 等周边回归一并通过。
共享独立测试的 12 个编译/链接 tlog 中 EditorLayer.h/.cpp/.obj 命中为 0。
未操作用户真实项目或重录图像基线。

日志：build/camera-light-drawers-final-verified-build-20261022.log（最终 Editor/共享测试/头检查），
build/camera-light-drawers-final-build-20261022.log（含原 Registry 测试首次构建），
build/camera-light-drawers-related-ctest-20261022.log（36 项完整结果）。
首次集成曾因 InspectorSelectionSource 的命名空间写错构建失败，已修正并完整重建；保留失败日志，
没有跳过失败测试来宣称完成。本轮没有新增 GPU 生命周期/渲染路径或 GPU Validation 结论。

行数只作为结构记录：
Layer.cpp 8180 → 7972，h 836 → 826；Panel.cpp 308 → 332。
两个 Drawer cpp/h 共 72 行，值操作协议 cpp/h 39 行，协调器 cpp/h 152 行，
新增行为测试 215 行。未以行数声称性能提升，整体 EditorLayer 仍远高于 3000 行完成线。

## 待人工验收

1. 正式 Editor 中连续拖动 FOV/Near/Far、颜色和强度，Enter/Escape/点击别处后核对一次 Undo/Redo。
2. 检查阴影开关、强度/偏移/距离/分辨率的真实 Scene/Game 画面与 Undo 恢复。
3. 编辑中折叠 Inspector、切对象/源节点/资产、Play/Stop、切 Scene/Project 和关闭，不残留旧会话。
4. 中文/英文、用户 Dock 与不同 DPI 的 ID、布局、命中保持；验证 Transform/Script 等暂留 Drawer 不受干扰。

未操作用户真实项目、不自动保存测试 Scene，未修改渲染算法/格式/NativeManaged ABI。
本批结束停止；完整 Inspector 的剩余 Component Drawer 与编辑协调生命周期仍需逐批处理。

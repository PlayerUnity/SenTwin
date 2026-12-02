# SenTwin World Space Canvas：指针、编辑器与输入框接线

2026-10-28 最终自动回归、性能缓存修复、发布验证与人工待验项见
[最终收尾记录](world-space-canvas-final-review.md)。本页保留本阶段33项测试的历史结果，最新为44/44；
Collider MVP 的视觉/输入遮挡差异没有因此消除。

日期：2026-10-28。接续 [数据与显示记录](world-space-canvas-implementation.md)。
本批接入 Game View/Player 的 World Pointer，以及现有二维 UI Editor 和 InputField；
不是完整视觉遮挡查询，也不是新的 UI、焦点、物理或编辑命令系统。
后续 Inspector 模式治理、插入点可见性/IME 重投影及集中验收 B 见
[编辑器与文本输入收尾](world-space-canvas-editor-input.md)。
尚未收到上一阶段真实显示手动验收 A 的结果，本文不声称视觉或系统 IME 已人工通过。

## 接入范围与所有权

```text
原输入路由的成像区域像素
  → 当前 RuntimeCameraFrame / PreparedCameraProjection
  → 一次 Screen Ray
  → 各有效 Canvas 世界平面交点
  → WorldToCanvasLocal（含祖先 Transform、单位、Pivot、Y 转换）
  → 原 UIHitTester 的 Rect/二维旋转/局部裁剪与控件顺序
  → Canvas 仲裁及既有 Physics Raycast 阻挡
  → 原 RuntimeUIPointerEventSystem → 原 Runtime UI/托管事件
```

- `UIWorldPointer.*` 是值数据/坐标查询适配，不依赖 Scene、Physics、ImGui 或 Vulkan。
  `UiPointerProjectionFrame` 只在同步处理期间借用 Canvas 数据和 prepared camera。
- `SceneUIInteractionCache.*` 持有派生布局、配置、命令与稳定对象 ID，不拥有 Scene、相机、Physics Session 或焦点。
  Scope、Scene content generation 或输出尺寸改变时才重新采集布局/控件/Collider ID；
  鼠标移动不会重新遍历全部 Scene。每帧只查已知 Canvas 及其祖先的已发布世界变换。
- Editor 与 Player 使用同一个适配器与原 Pointer/InputField 系统；没有编辑器重叠循环选择参与 Runtime 事件。
  Scene View 仍是编辑预览，不派发 Runtime 按钮事件。
- 按稳定 Button ID 更新显示状态，组件 instance identity 不序列化，复制/恢复后为新 identity。
  Pointer Capture 同时校验对象 ID、Canvas ID、组件 identity 和 Scope（含 Runtime Epoch）。

Game View 使用原路由已经换算的 Render Target 像素，以及实际 Game 相机和有效成像区域；
工具栏、Dock、Letterbox 空白不另算成 UI。Player 使用自己的输出像素和实际运行相机。
无效/不匹配输出、相机、Scope、近远裁剪或未发布 Canvas 变换拒绝 World 命中，不创建 Render Target。
本批没有增加 DPI/Y 二次翻转、GPU 等待/读回或磁盘访问。

## 坐标、正反面及排序

Canvas 逻辑域左上原点、X 向右、Y 向下；`world_size` 为逻辑单位。
直接使用世界几何快照的逆矩阵，不重新施加父 Transform、Pivot 或单位比例。
Rect 使用原二维旋转和祖先凸多边形裁剪，世界 AABB 不作为最终命中依据。
支持已验证的可逆旋转/父链/非均匀缩放/镜像；背面取变换后有向基的规则，与显示阶段一致。
平行、背向/反向、不可逆、非有限、视锥深度范围外返回无命中，不传播 NaN。

仲裁顺序与现有 UI painter 对应：

1. 有实际命中控件的 Overlay 优先于 World。
2. Canvas `sort_order` 高者优先。
3. 同排序 World Canvas 按中心的相机 view-depth，近者优先。
4. 仍相同则稳定 Canvas ID 逆序（反向 painter 顺序）。

选定 Canvas 后复用内部原 `canvas_sort_order / paint_order / control_order / stable input order` 命中；
不建立每个控件的三维几何拾取。真实射线交点距离用于 Collider 阻挡比较，不取代 Canvas painter 排序。
相交/穿插面板与透明物体仍受原透明 painter 限制；不宣称逐像素透明排序正确。

## 遮挡：显式 opt-in Collider MVP

`UiWorldPointerMode`：`Disabled=0 / ColliderBlocking=1`。
Inspector 的 **World Pointer → Collider Blocking (MVP)** 显式开启。
旧 World Canvas 默认保持 Disabled，只显示；Overlay 不受该字段影响。
Canvas v2 追加可选 `world_pointer_mode`，缺省为 Disabled，未知值拒绝；v1 不接受夹带 World 字段。
原属性 Registry/ComponentPropertyCommand/唯一 EditSession 处理配置预览、Undo/Redo、保存与恢复，未改托管 ABI 7。

现有 Scene CPU Picking/Physics 查询不能完整代表实际可见不透明 Mesh、Chunk、LOD 或材质孔洞；
GPU Picking 也不是可在当前同步输入路径直接读取的 CPU 深度服务。
因此本批**不声称“渲染上被遮挡就一定不可点击”已全面成立**，只交付以下受限模式：

- 复用既有 PhysicsWorld 已发布且受支持的 Box/Sphere Collider，LayerMask all，忽略 Trigger。
- 一帧至多一次阻挡 Raycast，多 Canvas 共用结果；不用同步 GPU 深度读回或遍历全部三角形。
- 无 Collider 的不透明 Mesh **不阻挡输入**。透明、不可见但有有效非 Trigger Collider 的对象仍可能阻挡。
  Collider 与可见形状、孔洞、LOD 不一致时，输入与显示会不一致。
- Collider source、世界变换、Body Handle 和 Session 发布状态不匹配时 fail closed；
  不把“尚未发布/查询不可用”当作“无遮挡”。Scope/content/Physics generation/fixed-step 更新重新校验。
  Scope 替换显式丢弃旧 readiness，同时保留现有 Physics Session 单调 generation 校验。
- 动态 Body 的物理步与渲染插值仍有差异。本批不改变物理 reconcile、step 或 Transform 写回时序。
- UI 查询不覆盖原脚本 Raycast 的诊断快照，不改变 Physics Raycast 默认行为。

这不是精确视觉遮挡完成线。后续若要无 Collider 不透明模型也准确阻挡，需要独立审计有预算的已发布可见几何查询；
本批未引入该系统，也未修改模型/Chunk/LOD/Meshlet/Hi-Z/GPU Cache 调度。

## Capture、焦点、输入框与编辑器

按下后原 Pointer 系统持有 gesture ownership。离开控件/Canvas 再释放会结束 Capture，不 Click；
删除、禁用、组件替换取消旧目标，不把旧 Press 转交同 ID 新组件，仍消费本次 gesture 直至释放。
焦点丢失、Scope/Epoch 改变、Scene 切换、Stop 和无效视口通过原 reset 清理。
Game View 继续遵守原焦点/Play/Pause 和输入消费策略，没有第二个全局键盘监听或焦点权威。
键盘导航/程序请求焦点仍使用原可用性和屏幕可见范围规则；本轮鼠标阻挡查询不代表
对每个键盘导航目标分别做了视觉遮挡判定，也不把键盘导航资格错误绑定到当前鼠标位置。

InputField 继续使用原 TextEditModel、字体真实 caret stops、密码策略、选区、滚动和编辑按键规则。
点击/拖选先映射到 Canvas 局部逻辑域，再执行原 Rect 逆变换/文本定位；不按固定字宽估算。
光标/选择/组合文本与文字使用同一世界变换。Game 的 World text geometry 与 Overlay 分模式发布，
Scene View 不能覆盖 Game 的运行编辑几何。跨 Canvas 的旧排版不能复用。
IME caret 经局部裁剪和世界投影回实际输出像素，再由原平台 viewport mapping 转换；
无有效 caret 时结束平台 composition/session，不把 preedit 冒充提交。
本批测试验证投影与平台接口数据，未代替真实 Windows 候选窗口/DPI 人工验收。

UI Editor 仍在二维设计域编辑 World Canvas，使用 `world_size` 而非 Overlay reference resolution。
复用原选择、循环菜单、Rect 命令及唯一 EditSession，不修改三维 Canvas Transform，子 Rect 不重复施加父位移。
尚未新增 Scene View 三维 World Rect 专用 handles/编辑拾取。
运行时输入/查询不进入 Scene Undo 或 Revision，不保存用户当前值、焦点或派生几何。

缓存接入时补齐一个必要兼容点：`SceneRuntimeMutation.cpp` 原运行字段设置直接写配置，
旧宿主逐帧采集字段时能看见，缓存后 ReadOnly/Interactable/Password 会停留在旧值。
新增回归从真实 Runtime mutation 入口复现失败后，在同一入口发布原
`notify_component_changed(UIInputField, SceneOnly)` 通知；无变化不通知。
只更新派生内容 generation，不调用编辑命令、改名/选择逻辑或模型刷新入口。

## 最小场景与已知限制

无需本步骤单独人工验收。后续集中验收可用同一个 `.scene`：

1. World Canvas：World Size 800×600、Units Per UI Unit 0.01、World Pointer=Collider Blocking (MVP)。
2. 子 Text、Image/Button、InputField 沿用 Rect 布局；透视相机位于正面，将 Canvas 旋转/缩放或放到普通 Transform 父级。
3. 在相机与 Button 之间放不透明 Cube，**必须添加受支持 BoxCollider**，再进 Play。
   移除 Collider 会展示本文明确的视觉/输入遮挡缺口，不是完整视觉查询测试。
4. 同场景增加 Overlay 和第二个 World Canvas，核查排序、局部裁剪、按下移出后释放及 Stop 清理。

完整渲染/真实 IME、系统窗口焦点及多 DPI 组合仍需集中人工验收；自动构建成功不等于上述通过。
不支持嵌套 World Canvas、Screen Space Camera、曲面 UI 或任意 Mesh 表面 UI；未增加这些模式入口。

## 自动验证与构建

最终本轮记录见下方追加结果。专项测试包含局部往返、旋转/缩放/镜像、背面/平行/深度范围、
多 Canvas/Overlay、裁剪、Capture 移出/删除/替换/禁用、Scope/Epoch、Collider 未发布/真实阻挡/删除、
布局缓存不因鼠标移动重建，以及真实字体 InputField 点击/拖选/IME caret 投影。

构建使用既有 `build/sentwin`、Visual Studio 17 2022、x64、Debug、`--parallel 6`。
PATH 中 CMake 4.4.0-rc3 与原缓存的 VS 3.31.6-msvc6 混用曾造成重新生成失败；
使用原 VS CMake 完整路径重新配置后恢复，未删除缓存或改 Preset。
首次一致版本构建还修正了测试的 GLM include 路径（`glm/ext/matrix_clip_space.hpp`）。
失败与后续日志保留在 `build/world-pointer-*-20261028.log`，未将失败计为通过。

实际文件范围：

- 数学/命中适配：`UIWorldPointer.*`、`SceneUIInteractionCache.*`、原 `RuntimeUIPointerEventSystem.*`。
- 配置与身份：`RuntimeUiTypes.h`、Canvas 序列化/属性 Registry/ID、`UIButtonComponent.h`、原命令路由辅助。
- 输入框与派生显示数据：`RuntimeUIInputFieldSystem.*`、`SceneUIInputFields.h`、`UITextEditGeometry.h`、
  `UITextLayout.cpp`、`Scene.h`；`VulkanRenderer.cpp` 仅区分运行文本几何的 World/Overlay 发布。
- 宿主：`EditorLayer.*`、`PlayerSceneSession.cpp`，接原 Runtime 相机、输入、物理和事件服务。
  `SceneRuntimeMutation.cpp` 补齐已有运行字段配置的 Scene-only 派生缓存通知。
- 物理只读适配：`PhysicsSceneBridge.*` source freshness 和 `PhysicsWorld.*` 可选诊断记录参数；
  没有修改 Raycast 后端算法、shape 创建算法或物理调度。
- 编辑器：`UIComponentDrawers.*`、`UIRectLayout.h`、`UIEditorPreview.cpp`、`EditorUIEditorPanel.cpp`。
- 回归：`UIWorldPointerTests.cpp`、`UIWorldInputFieldTests.cpp`、原 InputField 测试入口、
  `UIComponentDrawerTests.cpp`、`UIEditorPreviewTests.cpp` 和 CMake 目标/源接线。
  `PlayerSceneSessionTests.cpp` 从真实运行配置变更入口验证缓存同步与无变化操作。

首次扩大目标构建误将 CTest 名 `SenTwinUIComponentDrawerTests` 当成独立 build target，
在其他目标编译后终止；实际承载目标是 `SenTwinPrefabDataTests`。
修正目标名后重新构建成功，不涉及修改构建业务或清缓存。

最终结果（本轮修改全部落地后）：

- CTest **33/33 通过，16.80 秒**，`-C Debug -j 1 --output-on-failure`。
  包含托管、Player Scene/Managed 生命周期、Player 打包数据、坐标/视口、Pointer/Keyboard/InputField、
  World 几何/Pointer、UI Editor、Prefab/属性命令、输入路由/Action 和四项 Physics 回归。
  `SenTwinRuntimeUIRotationValidationTests` 与 `SenTwinWorldUIRenderValidationTests` 均实际通过，未跳过。
- SenTwinEditor、SenTwinPlayer、受影响原生测试目标及现有托管 Debug 构建通过；并行度6。
  `SenTwinEditorHeaderChecks` 独立翻译单元编译通过，未依赖 EditorLayer.cpp 链接。
- 最后运行字段配置回归先复现缓存失效通知缺口；修复后测试夹具还校正了断言：
  不可交互字段可以保留背景绘制命令，必须断言无有效 raycast surface，而不是断言命令数组为空。
  最终通过记录包含这两项修正，不将中间失败算作通过。
- `git diff --check` 在本轮相关受跟踪路径未发现空白错误；保留全部既有工作区修改，未暂存或提交。
- 未执行正式 Vulkan Editor/Player 真实鼠标、Windows IME 候选窗口、多 DPI 与视觉遮挡组合人工验收。

可复查日志：

- `build/world-pointer-verified-ctest-20261028.log`：最终33项 CTest。
- `build/world-pointer-runtime-config-final-build-20261028.log`：最终宿主/Player服务/托管 Debug 构建。
- `build/world-pointer-last-regression-build-20261028.log`：最终新增回归与输入测试编译。
- `build/world-pointer-header-regression-build-20261028.log`：独立头检查及坐标/编辑器数据回归编译。
- `build/world-pointer-field-cache-repro-20261028.log`：修复前真实 Runtime 设置入口的失败证据。

CTest 复跑选择表达式：

```powershell
ctest --test-dir build/sentwin -C Debug --output-on-failure -j 1 -R '(UIWorld|WorldUIRender|RuntimeUI|RuntimeUiFoundation|UIHitTester|UIRuntimeLayout|UITextLayout|UIEditor|UIComponentDrawer|Physics(Foundation|RuntimeSession|Contact|SceneBridge)|NativeManagedBridgeAbi|Player(SceneSession|ManagedLifecycle|Startup|DataBuilder)|PrefabData|Coordinate(Query|Camera)|ViewportCoordinate|ManagedTests|InputFoundation|InputActionTests)'
```

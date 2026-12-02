# SenTwin World Space Canvas：编辑器与文本输入收尾 / 手动验收 B

后续同日 [最终回归与性能收尾](world-space-canvas-final-review.md) 已完成缓存定向失效修复、
44/44相关回归、Editor/Player/托管 Debug 与发布资源验证；本页36项为本阶段历史记录。
未收到集中手动 A/B 反馈，真实 Windows IME、DPI 与独立 Player World Scene 仍待验收。

日期：2026-10-28。接续 [World Pointer 与遮挡边界](world-space-canvas-pointer.md)。
本批完善已有 Canvas 工具和 Runtime 输入接线；没有新建世界 UI 编辑器、焦点系统、控件树或 C# 点击转换管线。
此前显示验收 A 和本次集中验收 B 均未收到用户结果，不声称人工通过。

## Inspector 与编辑边界

- 保留 UICanvas 字段顺序、英文 ImGui 控件 ID、组件/属性身份，以及 Overlay/World 模式的已保存值。
  Overlay 下 World Size/Pivot/Units/Pointer 禁用；World 下 Reference Resolution/Scale Mode/Match 禁用。
  切换模式不清空另一模式配置；模式说明接入现有编辑器中英文本地化。
- 所有配置仍由 `InspectorPropertyEditCoordinator`、原属性 Registry/ComponentPropertyCommand、唯一 EditSession
  处理预览、提交、Revision、Undo/Redo 和保存。禁用控件不会制造属性操作或历史。
  每个控件的事件继续在 ImGui 控件之后立即采集。
- World Size 为局部 UI 逻辑尺寸，Units Per UI Unit 为独立世界比例；World 不消费屏幕缩放配置。
  二维 UI Editor 继续编辑同一 Canvas 的局部 Rect，标题明确显示当前模式和逻辑单位。
- 在 Hierarchy 选择 Canvas **根对象**，可通过既有 Scene View Transform/Gizmo 放置根对象。
  使用原 TransformCommand/唯一 EditSession，不把根位移额外写入子 Rect 或子 GameObject Transform。
- 本批没有增加 Scene View 世界 UI 子对象专用拾取或三维 Rect 拖动。
  原通用 GameObject Transform 不是 UI 子控件布局权威；子控件应在二维 UI Editor 中编辑 Rect。
  Inspector 与二维工具均显示此说明，不将通用 Transform Gizmo 当作已实现的三维 UI 拖动。
  原二维候选、循环选择及重叠菜单保留；Scene 的编辑选择和 Game/Player 的 Runtime 按钮事件互不混用。

## 世界 InputField：坐标、焦点与 IME

复用原 RuntimeUIInputFieldSystem/TextEditModel：点击世界字段取得唯一焦点；点击定位、拖选使用
Canvas 逆变换后的逻辑坐标和真实字体 caret stops，未增加另一套字符串编辑或固定字宽推算。
文字、占位、选区、光标、组合下划线沿用同一世界变换与局部裁剪。
Tab/Shift+Tab、Enter 提交、Escape 取消沿用原语义；组合输入拥有的确认/方向键不变成表单提交或导航。
Runtime 编辑仍不进入 Scene Undo；按原路由消费文本与编辑按键，保留系统快捷键例外。

候选位置路径：

```text
真实排版的局部 caret rect
  → 当前 CanvasLocalToWorld
  → 当前运行相机投影 / 实际输出像素
  → 原 TextInputViewport 的 fitted image 映射
  → GLFW 宿主 client 坐标
  → 现有 Windows IMM32 composition/candidate 接口
```

Editor 使用实际 Game Image 的偏移与尺寸，不包含工具栏/Dock/黑边；当前主窗口没有启用 ImGui 多平台视口。
Player 使用自己的 client 原点、窗口尺寸与 framebuffer 比例。映射只做一次，不额外乘 DPI 或翻转 Y。
未改变 GLFW、原生 subclass/message 链或系统剪贴板接口。

本批补齐两项行为：

1. 已聚焦字段仍有部分可见，但当前已排版的插入点被局部/屏幕裁剪时，在处理本帧文本前失焦、
   取消组合并释放平台会话。不接收此前排队的 IME Commit/普通字符，不触发业务 Submit；
   失效当帧的编辑输入仍被消费，不串到角色 Action。
2. 本帧输入/组合更新可能先推进 text revision，新的排版要到下一次渲染才能发布。
   候选位置可同步借用本帧开始时已验证的局部插入几何，并用**当前**相机/Canvas 投影，
   不把上次宿主屏幕坐标固定下来。下一次排版发布后立即使用新指标。
   此借用只在本次 evaluate 内存活，不跨帧保存组件指针；没有任何可信排版时暂不开启平台文本会话。

面板/Canvas 无效、禁用、背面、移出相机成像范围、对象删除、Scope/Epoch 变化、失焦和 Stop
仍走原失效清理；不会把旧焦点或组合结果转交同 ID 的新组件。
因等待新排版可能有一帧插入几何延迟；它不是精确的“新字符排版在渲染前就已完成”保证。
本批没有新增字体/GPU/贴图所有权或每帧资源创建。

密码仍不保存为 Scene/Prefab 初始值，不写入日志、Inspector 明文或普通展示快照；
Show/Hide 只改变渲染暴露，不改变真实文本/选择。未声称释放 C++/C# 字符串等同可靠擦除。

## C# 与 ABI

无需新增 Canvas raw-data ABI 或要求脚本每帧转换点击。
本批静态模式配置从 Inspector/原属性命令接入；未增加托管 Canvas 配置/局部查询接口。
需要通用世界射线/坐标查询时继续使用已有 [相机查询 API](coordinate-query-integration.md)，
Runtime 控件命中由引擎自动完成，不由业务脚本复刻。

继续使用 `RuntimeUI.Button(id)`、`RuntimeUI.InputField(id)`、
`SubscribeClick / SubscribeValueChanged / SubscribeEndEdit / SubscribeSubmit`、
`Focus / ReleaseFocus / SetReadOnly / SetInteractable / SetContentMode`。
原组件 identity、稳定对象 ID、Play Session/Runtime Epoch 校验及事件生命周期不变。
NativeManagedBridge ABI 仍为7，未改变结构布局或另开不受控的托管调用链。
事件回调不携带密码；脚本显式读 Text 才取得敏感值，不应打印该值。

## 自动验证

新增/扩展：

- 真实 ImGui 鼠标驱动 Canvas 模式 Combo、World Size 连续拖动、非适用字段禁用、无变化操作、
  原属性命令/Revision 和 Undo/Redo。不是直接调用命令冒充 Inspector 鼠标通过。
- 原 Gizmo 协调接口的 Canvas 根放置与 Undo/Redo，验证局部 Rect/子 Transform 没有重复位移。
  此项是事务/布局回归，不冒充真实 Scene View Gizmo 人工操作。
- 实际 Inter 字体的世界字段点击/拖选、组合更新加相机移动、Canvas 移动、Game 偏移/缩放、
  Player client 原点、局部插入点裁剪、相机背向及 Canvas 禁用的焦点/会话清理。
- 复跑原文本、密码、IME、UI 绘制、二维选择、坐标、物理、生命周期及 Native/Managed ABI 回归。

最终结果：**36/36 CTest 通过，34.37 秒**，Debug、`-j 1 --output-on-failure`。
包含真实 ImGui Inspector 窗口回归及新增 Canvas 控件测试；两项 Vulkan UI 验证均实际执行通过，未跳过。
SenTwinEditor、SenTwinPlayer、SenTwin.ScriptCore/ScriptHost/ScriptTests 原生与托管 Debug 构建通过；
`SenTwinEditorHeaderChecks` 独立翻译单元检查通过。既有 VS 2022/x64 构建目录 `build/sentwin`，并行度6；
使用该缓存原配套的 VS CMake 3.31.6-msvc6，未清缓存、改 Preset 或切到 PATH 的 CMake 4.4 预览版。

新增 Canvas 根事务测试第一次执行因夹具未实现 `ITransformCommandTargetResolver` 失败；
补齐测试 Scene 适配后整组重新运行通过，未为此修改生产 Gizmo 或降低断言。
`git diff --check` 在本轮相关路径通过，未暂存/提交或清理既有修改。
自动测试不代表真实系统候选窗口或视觉通过。

本轮实际生产文件为 `UIComponentDrawers.cpp`、`EditorI18n.h`、`EditorUIEditorPanel.cpp`、
`RuntimeUIInputFieldSystem.cpp`；测试扩展在 `UIComponentDrawerTests.cpp`、`UIWorldInputFieldTests.cpp`。
公共 Drawer/API、数据格式、C# ABI 与资源/渲染调度未改动。

日志：

- `build/world-canvas-editor-input-debug-20261028.log`：Editor/Player/托管及独立头 Debug 构建。
- `build/world-canvas-editor-input-regression-build-20261028.log`：最终新增测试和受影响宿主测试重新编译。
- `build/world-canvas-editor-input-ctest-20261028.log`：最终36项 CTest。
- `build/world-canvas-editor-mode-tests-20261028.log`：初次夹具缺少 Transform 接口的失败记录。

复跑：

```powershell
ctest --test-dir build/sentwin -C Debug --output-on-failure -j 1 -R '(UIWorld|WorldUIRender|RuntimeUI|RuntimeUiFoundation|UIHitTester|UIRuntimeLayout|UITextLayout|UIEditor|UIComponentDrawer|Physics(Foundation|RuntimeSession|Contact|SceneBridge)|NativeManagedBridgeAbi|Player(SceneSession|ManagedLifecycle|Startup|DataBuilder)|PrefabData|Coordinate(Query|Camera)|ViewportCoordinate|ManagedTests|InputFoundation|InputActionTests|SenTwinInspector(TransformTests|PanelTests|UiTests))'
```

## 集中手动验收 B

请在测试项目/Scene 副本中进行，不使用真实账号或密码。

1. 创建/选中 Canvas，Inspector 的 Render Mode 选 World Space；World Size=800×600、
   Units Per UI Unit=0.01、Pivot=(0.5,0.5)。确认屏幕缩放字段禁用且有说明；
   改逻辑尺寸、撤销/重做、保存重开，来回切换 Overlay，确认另一模式的值保留。
2. 在该 Canvas 下建立 Text、Button 和两个 InputField（空子对象添加 UI Rect、UI Input Field，
   不与已有 Button 混在同一对象）。在 Window → UI Editor 编辑位置、尺寸、锚点与旋转。
   选择 Canvas 根后到 Scene View 使用原 Gizmo 移动/旋转/缩放，再 Undo：子布局只随根变换一次。
   子控件三维拖动不在本次验收范围；在二维编辑器中验证重叠循环/菜单仍可用。
3. 为实际运行相机安排正面视图。例如 Canvas 在原点，透视相机位于(0,0,8)朝-Z观察；
   World Pointer 选 Collider Blocking (MVP)。加入可挡住按钮的不透明 Cube，**同时添加 BoxCollider**。
   无 Collider 的不透明物体不能代表本 MVP 的输入阻挡，完整视觉遮挡仍未实现。
4. Play 后先聚焦 Game View：点击字段、中文/英文输入、拖选、Shift 方向、Tab/Shift+Tab、Enter、Escape。
   确认按钮/字段回调仍是原事件、Enter 不重复提交，编辑时 W/A/S/D 不驱动角色，Ctrl+Z 不撤销编辑 Scene。
5. 用 Windows 实际输入法输入组合文本；在已有相机/Canvas 运行移动测试逻辑中观察候选跟随，
   并调整 Game View 偏移、缩放、Dock 和窗口大小。检查100%/125%/150% DPI；构建的 Player 重复检查。
   候选不应固定在旧窗口坐标，确认方向键/Enter 被 IME 使用时不误提交。
6. 使插入点被裁剪、面板移出相机范围或变成背面，禁用/删除字段、切换 Scene、Stop，再次 Play。
   确认组合取消、平台会话释放、没有悬空焦点或旧结果插入，也不会因失效误触发 Submit。
7. 用明显的测试密码检查掩码、Show/Hide、粘贴和提交；Stop 后保存 Scene/Prefab，检查文件和日志无测试密码。
   运行时输入、选区、焦点和按钮点击本身不增加编辑 Scene Revision/Undo。

本次完成后暂停等待 B 的实际结果；真实 GPU 显示、系统 IME 与多 DPI 不由构建通过替代。

# Runtime InputField 审计与实施方案

2026-10-25：密码策略、C# 接线及模拟业务示例的当前状态见
[模拟注册登录实施记录](runtime-ui-mock-account-demo.md)。以下“尚未完成”保留为原审计时点描述。

Windows IMM32 组合输入实施与人工验收边界见 [测试点 C](runtime-input-field-ime.md)。

实施进度：文本核心与测试点 A 已落地；通用编辑交互进入
[测试点 B](runtime-input-field-interactions.md)，等待人工验收。下文保留最初审计结论，
其中“尚未实现”仅描述审计时点；完整 IME 和 C# 输入框事件接口仍未完成。

审计日期：2026-10-23。状态：**方案，尚未实现或视觉验收**。

后续进度（2026-10-23）：已实现独立 `TextEditModel`/`UnicodeText` 基础内核，
使用 utf8proc 2.11.0 / Unicode 17.0.0，相关 Debug 编译和四项 CTest 通过。
详见 [文本编辑核心](runtime-text-edit-core.md)。仅覆盖内核本批请求，
计划 A 中的有限 Undo 尚未实现；真实 UI、输入路由、平台 IME 及其他阶段仍未接入。

后续进度：单行 Runtime UI 最小闭环已实施，见 [测试点 A 记录](runtime-input-field-mvp.md)。
以下清单仍保留为最初审计基线，不将新 MVP 误记为完整 InputField/IME 已完成。

## 1. 范围与工作区边界

本轮读取 `AGENTS.md`、`architecture.md`、`runtime-ui-mvp-architecture.md`、
`runtime-ui-font.md`、`runtime-ui-rotation.md`、`player-runtime-input.md`、
`csharp-input-api.md` 和 `asset-naming.md`，并核对下述实际实现。
审计开始时 `git status --short` 有 999 项既有修改/未跟踪项；不以 HEAD 作为重构起点，
不恢复、暂存、提交或清理这些修改。本轮只新增本文，不修改运行代码，不执行构建。

正式产品名使用 SenTwin、SenTwinEditor、SenTwinPlayer、SenTwin.ScriptCore，
命名空间使用 `sentwin`。输入控件是 Scene 组件，不引入专用资产格式；继续使用
`.scene`、`.prefab`、`.input`、`.texture`、`.project` 等规范扩展名和现有 UUID。
不实现注册、登录、密码验证、网络、凭据持久化或项目业务。

## 2. 已有能力与真实缺口

下表路径均相对于仓库根；函数名是定位依据，行号只代表本次审计位置。

| 链路 | 实际代码与已有能力 | InputField 缺口/限制 |
| --- | --- | --- |
| 窗口采集 | `src/platform/window/GlfwWindow.cpp::create/destroy` 创建 GLFW 后端，销毁窗口前释放后端；`src/input/GLFWPlatformInputBackend.cpp::attach_callbacks/handle_character/handle_key` 链接键盘、字符、鼠标、滚轮、焦点回调并继续调用旧回调；一次 poll 调用 `glfwPollEvents` | 字符回调只把 Unicode scalar 编成已提交 UTF-8；没有 preedit、组合游标、候选位置或文本会话 API。Repeat 被折叠为 key=true，不保留次数；同帧按下/释放及字符/按键顺序不完整 |
| 输入快照 | `InputDeviceState` 保存当前/上一帧按键、指针、UTF-8 `text_input_`；begin_frame 清空文本；`InputSystem` 负责 poll、发布、路由和 Action 求值 | 文本是一个合并字符串，append 未设专门上限；`without_button_edges` 不清文本，不能直接用于多个 FixedUpdate 的文本消费 |
| 路由与 Action | `src/input/InputRouter.cpp::route_frame/route_player_frame/consume_runtime_frame` 处理 Scene/Game、ImGui 编辑、捕获、Pause、输入代际及一次源帧消费；`InputActionRuntime::evaluate` 从物理状态计算 Action；`InputActionSnapshot` 有稳定 Action 身份及代际 | Editor Ctrl/Super 组合当前会屏蔽 Runtime 键盘与文本，复制/粘贴需有界例外；Action Snapshot 没有组合输入。只清除 UI Action hash 不能阻止相同物理键绑定的其他 gameplay Action |
| 指针与导航 | `src/runtime/ui/RuntimeUIPointerEventSystem.*` 按 Scope/帧管理 hover、press、click；`UIHitTester.cpp` 使用逆变换、矩形及多边形 clip；`SceneUIButtonHitRouting.h` 把图形命中归属 Button；`RuntimeUIKeyboardEventSystem.*` 在 Button 候选间导航和 Submit | 没有通用文本焦点、caret、文字选择、编辑键重复；命中来自图形绘制命令，不是通用透明交互矩形；Button 键盘选中不能直接当文本焦点 |
| UI 组件 | `RuntimeUiTypes.h`、`src/scene/UI{Canvas,Rect,Image,Text,Button}Component.h`：Canvas Screen Space Overlay，Rect 锚点/Pivot/尺寸/旋转，Image 纹理 UUID，Text UTF-8/字体 UUID/字号/对齐/换行，Button 可交互/颜色/target graphic | 没有 InputField 组件或可编辑文本模型。UIText 校验限长 65536 字节，但不是完整 Unicode 编辑与校验接口 |
| 布局与文本 | `UIRectLayout.h::canvas_layout` 使用 Reference Resolution 与宽高匹配的对数缩放；`UIRuntimeLayoutSystem.cpp::update` 输出像素矩形、旋转变换、裁剪多边形；`RuntimeFont.*` 提供字体度量、kerning 和有界 R8 atlas；`UITextLayout.cpp::build_ui_text_glyphs` 做简单逐码点布局与换行，`UITextDrawCache` 复用字形 | 没有 source byte/cluster 到行、caret、选区的映射；空格、缺字、零面积字形不能通过已绘制 quad 数反推。没有完整 shaping/bidi。当前 font_px 直接由 font_size 得出，不能假定与 Canvas Scale 自动一致 |
| GPU 与预览 | `src/VulkanRenderer.cpp::record_runtime_ui_pass` 采集 UI、准备字体/纹理并调用 `src/rhi/vulkan/ui/RuntimeUIRenderPass.*`；GPU 字体页、staging、epoch 按帧槽管理；`UIEditorPreview.cpp` 和 `EditorUIEditorPanel.cpp` 复用布局/字体展示 | 没有选区/光标/preedit 装饰；不得让控件拥有 Vulkan 资源。可见项目字体仍可能在渲染线程同步加载；不能用 Renderer 内部 atlas 作为输入系统的可变依赖 |
| C# | `managed/SenTwin.ScriptCore/RuntimeUI.cs` 提供稳定 ID/Play Session 的 Button/Text/Image 引用，Text SetText、Image SetColor、Button click 订阅；`src/runtime/NativeManagedBridge.h` 当前 ABI 5；桥接复制 mutation 内容 | 没有 InputField 值读取、值变化/结束编辑/Submit 或文本焦点 API。现有 Button Click ABI 与分发校验不能冒充文本事件 |
| 序列化与命令 | `src/scene/Scene.cpp` 约 2365 起写 Scene version 5，2543/2560 写 Text/Button，3191/3211 读取；`src/assets/prefab/PrefabAssetSerializer.cpp`、`ComponentSnapshot.cpp` 支持 UI 数据；`ComponentPropertyRegistry.*`、`src/editor/ComponentPropertyCommand.*`、`UIComponentDrawers.*` 处理属性与 Undo | 要补组件枚举、snapshot、校验、属性、描述符和菜单；不是只有新增头文件。`GameObjectSubtreeSnapshotClone.cpp::remap_node` 当前显式处理 Behavior 引用，不能假定新增文本/占位引用自动重映射；UIButton target_graphic_id 的已有重映射也不能据本文判定已正确 |
| 生命周期与宿主 | `RuntimeUiSession.*` 管理 Scope/异步身份；`EditorLayer.cpp::reset_runtime_input_state/update_play_runtime` 及 Game View 输入段负责运行态 UI；`src/player/PlayerSceneSession.cpp::tick/stop_runtime/shutdown` 自有指针/导航状态；`PlayerSceneWindow.cpp` 负责唯一 host 输入帧和窗口到 framebuffer 转换 | RuntimeUiSession 不是已有通用焦点系统。需补字段失效、组件删除、对象重建、Pause/Stop、窗口销毁的文本会话终结与旧事件拒绝 |

### 2.1 Editor、Player 与 Canvas 编辑器的真实关系

- Editor 的 Game View 输入段（`EditorLayer.cpp` 约 4110–4220）以 Game Render Target
  像素尺寸布局，先命中再消费指针/导航输入，待运行帧向 Behavior 分发。
  `update_play_runtime` 中分发点约 2269；不能假定当前 ImGui 绘制已先于 Runtime Tick。
- Player 的 `PlayerSceneSession::tick` 同样做布局、指针、导航、Action 与 Behavior 分发；
  `PlayerSceneWindow` 将窗口鼠标坐标换成 framebuffer 像素，唯一 tick 后绘制。
  `VulkanRenderer::record_game_view_pass` 复用 `record_runtime_ui_pass`，并非仅清屏。
  `player-runtime-input.md` 的早期清屏边界不能作为当前能力结论。
- UI Editor 是 Authoring 画布：选中、拖动、Resize 走现有 Selection、命令和唯一
  `EditorEditSession`；编辑态命中不等于 Runtime click。新增 InputField 在此只预览和编辑配置，
  不因点击预览就截获运行态文本。Game View Play 才启用运行态编辑。
- `InspectorEditController.h` 明确无状态，借用共享 `EditorEditSession`。
  InputField Inspector 的配置修改继续复用此体系；运行态文字 Undo 是独立的控件编辑历史，
  不是第二份 Editor CommandStack，也不能污染 Scene Dirty/Revision。

### 2.2 Windows IME 与剪贴板审计

在引擎 `src` 中未找到 `WM_IME_*`、组合字符串读取或候选位置实现，
也未找到 Runtime 可复用的 `glfwGetClipboardString/glfwSetClipboardString` 接线。
Editor 的 `ImGui::SetClipboardText` 不能供无 ImGui Player 依赖；
Hierarchy 的 subtree 剪贴板不是系统文字剪贴板。
`src/hub/HubPlatformShell.cpp` 约 50–80 有 Win32 `CF_UNICODETEXT` 写入，
但属于 Hub、没有通用读接口；只能参考错误处理，不让 Runtime 链接 Hub。
本轮没有把第三方 ImGui 后端可能拥有的 IME 功能判为 Runtime 能力。

### 2.3 Unity 与本地 Infernux 参考边界

核对 Unity 公开 API（2026-10-23）：

- [Selectable](https://docs.unity3d.com/Packages/com.unity.ugui@2.0/api/UnityEngine.UI.Selectable.html)：
  可交互、导航及视觉状态是共性职责，不等于完整文本编辑器。
- [InputField](https://docs.unity3d.com/Packages/com.unity.ugui@2.0/api/UnityEngine.UI.InputField.html)：
  文字/占位显示引用、编辑、校验和变化事件属于输入控件职责。
- [TMP_InputField](https://docs.unity3d.com/Packages/com.unity.textmeshpro@3.0/api/TMPro.TMP_InputField.html)：
  布局位置与字符串位置须区分，不能把屏幕字形序号当存储索引。

仅参考公开职责，不要求 C++ 仿造其继承层级或宣称完整兼容，不推断未公开平台实现。
本地只读检查 `E:/Dev/Infernux/Infernux`：

- `python/Infernux/ui/ui_selectable.py` 有 Normal/Highlighted/Pressed/Disabled、
  interactable、target graphic；`ui_event_system.py::UIEventProcessor.process` 有指针状态、
  拖动、双击、滚轮与 reset。它保存 Python 组件引用的方式不能照搬为 Native 裸指针。
- `cpp/infernux/platform/input/InputManager.cpp` 约 246 使用 SDL_TEXT_INPUT 追加提交文本；
  `platform/window/InxView.cpp` 转发 SDL 事件。SenTwin 当前是 GLFW，不能直接套用 SDL 后端。
- 在上述自有 python/C++ UI 与输入目录未找到 InputField、组合文本、
  SDL_EVENT_TEXT_EDITING 或 Windows IME 候选位置的完整实现；不声称它已有通用输入框。
  不复制源码、图标、品牌资源。

## 3. 类型、所有权与依赖方向（拟议）

以下是待实施类型，不代表仓库已经存在。优先小接口、值快照和稳定身份，
不创建万能 Context、服务定位器或 EditorLayer 回调网。

```text
GLFW/Windows 文本适配 -> InputSystem 有序输入帧 -> InputRouter 所有权裁决
                                                  |
                                                  v
Scene 配置 -> RuntimeUI 焦点/编辑协调 -> 纯 TextEditModel
                         |                 |
                         +-> 只读展示快照 <-+-> CPU 文本布局/命中几何
                         |          |
                         |          +-> UI RenderPass（既有 GPU 生命周期）
                         +-> 受 Scope 校验的 Runtime 事件/Mutation -> C# 稳定 ID
```

| 类型/模块 | 所有者及内容 | 不得拥有/依赖 |
| --- | --- | --- |
| `TextEditModel` | Runtime 字段实例拥有；UTF-8 值、anchor/caret、有限撤销、编辑操作结果；纯 Unicode 逻辑 | ImGui、Vulkan、EditorLayer、C#、Scene、平台窗口 |
| 平台 `PlatformTextInput` 能力接口 | 窗口/输入后端持有；开始/结束文本会话、提交与组合事件、系统剪贴板、候选位置；能力位可查询 | 组件指针、场景修改、RenderPass |
| `UIInputFieldComponent` / `UiInputFieldData` | Scene 持有配置，稳定对象/字体身份，数据校验；不保存实时组合态 | HWND、GPU、托管句柄、按键快照 |
| `RuntimeUIFocusSystem` | 当前 Runtime 实例持有唯一焦点；统一 Button 导航目标和 InputField 文本目标，焦点与 pressed/hover 分开 | EditorSelection 副本、第二个 Scene/Runtime 生命周期 |
| `RuntimeUITextEditingSystem` | Runtime 实例持有按稳定键组织的编辑模型、滚动、组合态、blink；借用当帧合法配置与布局值 | 跨帧 GameObject/Component/临时容器地址 |
| `UiTextLayoutResult` / `UiTextEditVisual` | CPU 布局结果含源索引、行/caret/选区、装饰与 clip；每帧同步借用或带代际的不可变共享结果 | Renderer 私有 atlas 的可变访问、资源退休责任 |
| C# `UIInputFieldRef` | 只持对象身份与 Session；受验证地读值、排队 mutation、订阅事件 | Native 组件地址、长期 native UTF-8 view、程序集生命周期 |

Runtime 状态键至少包含 Project UUID、SceneIdentity/AuthoringScopeGeneration、
PlaySessionGeneration、RuntimeEpoch、GameObjectId、字段组件实例代际。
对象 ID 相同但组件移除后重加也不是旧编辑目标。现有 `UIPointerScope` 未包含全部这些字段，
实施时补文本事件所需验证，不暗示既有 Scope 已覆盖 RuntimeEpoch。
平台另持 `TextInputSessionToken`/focus epoch，所有 queued event 自带来源帧、顺序号和 token。
Scene 查询只在受控 Runtime 阶段按 ID 重新解析；后台不得捕获控件或帧上下文地址。

不立即引入通用 Selectable 基类重写全部 Button。先把现有 Button 候选/命中归属扩为
类型安全交互目标（Button/InputField），使用同一焦点、排序、裁剪和 Scope 规则。
RuntimeUiSession 继续管既有身份/资源失效，不再另建第三个 UI 生命周期系统。

## 4. 焦点、输入顺序与消费规则

1. 每个 host frame 只 poll 一次；保留物理键状态供 Action，同时增加有序、有限容量的
   `KeyEditEvent`（press/release/repeat）、`TextCommit`、`CompositionStart/Update/End`。
   鼠标焦点切换与文字事件必须有可比较顺序；没有目标或焦点尚未建立的提交不回放到后来目标。
   不用 GLFW_KEY 名称生成字符，不把 composition 写入 committed buffer。
2. 路由优先处理窗口失焦、模态/ImGui 文本所有权、UI Editor 工作区/Scene 相机捕获、
   Game 可用性和 Play/Pause。只有有效 Game/Player 文本焦点可激活平台文本会话。
   ImGui 仍可收到链式回调，但 Runtime 与 Editor 不得同时编辑同一批文本。
3. 点击字段内部按逆布局变换定位 caret；Shift 延长选区，拖动保持所有权直到释放/取消。
   命中须服从 Canvas 顺序、层级 Active、enabled/interactable、clip；透明文字或空字段
   也可通过字段明确交互 Rect 命中，不能依赖必须画出一个可见 Image。
4. Tab/Shift+Tab 在有效交互目标间移动；文本焦点内箭头/Home/End/Backspace/Delete、
   Shift 扩选及 Ctrl+A/C/X/V/Z/Y 属于编辑操作；不同时触发 Button 导航和游戏移动。
   首批单行 Enter 为 Submit/结束编辑；多行后续明确 Enter 与 Ctrl+Enter 规则。
5. Editor Ctrl/Super 屏蔽只为已验证 Runtime 文本焦点增加窄例外；无焦点沿用原规则。
   编辑期间按物理来源消费键盘/鼠标，再生成 gameplay Action；不能仅删除 `UI/Submit`
   的 Action 状态而让另一个绑定 Enter 的攻击操作触发。恢复时抑制旧 held-key 边沿。
6. 平台/系统键重复与引擎重复只能选一个权威来源；Windows 首批使用平台 repeat 事件，
   不从每帧 held 状态额外重复。输入事件每源帧只应用一次，多个 FixedUpdate 不重放文字。
7. Editor 当前 tick/draw 顺序与 Player 不同：接线前先记录时序，建立共享 Runtime 阶段消费，
   Game 展示矩形可用前不把旧视口坐标判作新点击；视口 Resize/隐藏后使旧命中失效。
   不通过在渲染中再次 tick 或重复 poll 解决。
8. IME 活跃时 Enter/Space/方向/Escape 优先交给输入法；用于确认候选的 Enter 不再次 Submit，
   下一个独立 Enter 才提交表单。IME 结束与按键先后须由平台会话事件确认，不能只猜一帧标记。
9. ValueChanged 仅 committed value 真变时产生；preedit 不触发。EndEdit、Submit、Cancel
   是不同类型；同帧保持稳定顺序和受限队列。脚本回调可排队修改，不能重入使遍历引用失效。

## 5. Unicode、布局与渲染契约

- 存储为合法 UTF-8；模型内部明确类型化 `Utf8ByteOffset`、`GraphemeIndex`，
  UTF-16/码点仅为平台与桥接转换层单位，不混为 C++ char 或 C# char 索引。
  anchor/caret 落在扩展字素簇边界；删除/左右移动不拆代理对、组合音标、ZWJ emoji 或旗帜。
  首批明确 Unicode/UAX #29 版本，采用经许可审核的有界分段库或实现并跑对应测试；
  本轮未确认仓库已有可直接复用的 grapheme 库，不能拿现有 UTF-8 解码器冒充。
- 组合态保存独立 UTF-8、组合选区/属性和替换区；Windows UTF-16 code unit 索引先严格转换，
  非法/越界值拒绝或截到合法边界。提交采用一次替换，取消不进入普通 Undo。
- 显式设置 UTF-8 字节上限及用户可见字素上限；黏贴先校验、规范 CRLF 为 LF，
  单行拒绝换行/NUL，非法编码不得截在多字节中间。金额/账号等业务规则在脚本，
  引擎只提供有限通用约束。默认不偷偷 NFC/NFKC 归一化用户值。
- 扩展现有 CPU 布局输出完整源边界→行/advance/caret 映射，包含空格、空行、末尾、缺字；
  选区按行生成矩形，不按可见 glyph quad 计数。指针命中、光标、选区、preedit 下划线和文本
  必须使用同一度量/滚动/变换/clip。CPU 度量可复用字体 face，不以 GPU atlas 就绪作为输入条件。
- 当前逐码点布局没有完整 bidi/shaping；首批覆盖中文/拉丁编辑与 Unicode 安全，
  不声称阿拉伯连写、复杂脚本或双向视觉导航完整可用。字素安全不等于正确 shaping；
  这些语言的完整显示/视觉选择须独立排版阶段后验收。
- 坐标链明确为 Canvas logical → Game target pixel → 实际 Game image fit rect →
  窗口 client → 平台候选位置坐标；Player 用 window/framebuffer 比例，无 ImGui。
  不重复乘 DPI/Canvas Scale。先固定现有 Text 字号像素语义并写非 1 Scale 回归，
  InputField 不顺带改变所有 UIText 的历史字号行为。
- 渲染仅消费值：文本/占位、选区、caret、preedit 装饰和 clip。沿用既有旋转多边形裁剪、
  排序与 GPU 帧槽。现有 Pass 的图形/字形输入分离，新增装饰必须显式定义背景→选区→文字→
  caret/preedit 的局部顺序，不能简单把所有 caret 追加到其他控件上方。
  blink 使用 UI 单调时钟，不依赖 FixedUpdate；不通过创建隐藏 Scene GameObject 表示光标。

## 6. Windows IME 与其他平台范围

首批平台适配不替换 GLFW 或消息循环。`GlfwWindow.cpp` 已可取得 HWND；
拟在后端生命周期内安全挂接/撤销 Win32 消息 subclass，保留 GLFW/ImGui 原链。
在窗口线程处理 IMM32 的 START/COMPOSITION/END、结果与组合字符串、游标及属性/clauses，
转换到拥有内容的有序事件；不把窗口过程直接连到 Scene。

必须明确唯一提交来源：文本会话激活时，由平台适配统一处理 IME result 与普通字符，
消除 `WM_IME_COMPOSITION` result、后续字符消息和 GLFW char 的重复提交；
没有组合时的普通键入仍正常。仅“同时监听两条回调”不合格。
IME 正在消费的编辑键不得再次交给字段；中文标点、候选数字、候选确认和取消都要实测。

候选定位使用当前 caret client rectangle，经 HWND 的实际 DPI awareness/坐标约定调用
`ImmSetCompositionWindow/ImmSetCandidateWindow`；候选列表由系统显示。
当前 GlfwWindow 没有引擎级候选坐标契约；实施时核对实际 GLFW 版本、进程 manifest、
每监视器 DPI、Dock/视口偏移，不擅自调用会改变整个进程行为的 DPI 设置。
失焦/Stop/删除时先撤销文本 token，终结/取消组合，再移除 subclass 和销毁窗口。

验收范围为 Windows 桌面微软拼音及至少一种实际使用的第三方中文 IME，
覆盖编辑器 Game View 和独立 Player。IMM32 对现代 TSF IME 的兼容不能预设；
若组合/候选 API 无法满足，限定在同一平台接口后补 TSF 适配并另作评估，
不在首批声称全部 IME、手写、语音、辅助技术或触屏键盘支持。

系统剪贴板由平台接口读/写有上限 UTF-8，可选复用 GLFW API；Windows 也可封装
CF_UNICODETEXT，检查锁/分配/转换失败，剪贴板忙时有界失败，不阻塞重试。
macOS marked text、Linux X11/Wayland preedit/候选定位需各自适配，
未做时明确报告 capabilities 不支持，不把 char callback 称作完整 IME。

## 7. 序列化、密码与运行态策略

- 拟新增描述性组件类型 `UIInputField`、独立 data_version；保存 enabled/interactable、
  read_only、单/多行模式、输入限制、placeholder、字号/字体引用或受限文本样式绑定、
  内容 viewport/padding、颜色、密码标志与**普通字段初始值**。首批单行，后续多行有明确版本语义。
- 建议复用 UIText 子显示对象及 placeholder，保存稳定 GameObjectId；它们只提供样式和布局，
  InputField 是运行态 value 唯一权威，展示快照覆盖显示内容，不逐字符改写 UIText authoring 值。
  target 必须在当前 Scope 且满足明确归属，禁止循环/多个字段争用同一 target；
  缺失时显示配置错误且安全禁用编辑，不崩溃或绑定同名对象。
  输入源 value 与纯文本子对象初始 text 不得各有一份权威。
- 光标、选区、滚动、组合、焦点 token、撤销栈、运行态 value 不写 Scene/Prefab。
  Play 从配置初始值建立 overlay；Stop 销毁；保存不把运行中输入带回 Authoring。
  Inspector 的普通初始值/配置编辑才走现有 ComponentPropertyRegistry/Command/EditSession。
- 密码字段初始值强制为空，不保存密码，不提供“记住密码”核心能力；每字素一个掩码，
  不通过 UIText/preview/trace 暴露明文。复制/剪切默认禁用，黏贴可用；不默认最后一字明显回显。
  提交事件只传身份，项目脚本显式读取值；变化事件不携带密码明文，诊断仅记长度/结果码。
  密码本地 Undo 默认禁用，失效/Stop 清理缓冲；不能保证 std::string/托管 string/IME
  内部复制已安全清零，明确不是安全凭据保险库。
- 扩展 Scene/Prefab 写入、读取、snapshot、clone、引用校验、Runtime allowlist、打包依赖；
  旧资产缺少组件保持原样，不改 UUID。新文件含不被旧 Reader 识别的组件时，必须确定
  格式版本/最小引擎版本策略并拒绝不兼容加载，不能静默丢组件后保存。
  当前 Scene writer 为 version 5，不据此承诺无需升级；格式决策随兼容测试批准。
- 新引用在 Duplicate/Prefab 实例化时区分内部 remap 与允许的外部引用；
  补目标引用专门测试。已有 UIButton target graphic remap 风险仅记录，本阶段不顺带修复。

## 8. 生命周期与事件边界

| 边界 | 拟采用规则 |
| --- | --- |
| 正常换字段/点击外部/Tab | 取消未提交 preedit，保留已提交 value，EndEdit 一次，清拖动与文本 token，再建立新焦点；不把旧组合迁给新字段 |
| Escape | 有 preedit 时只取消组合；否则回滚本次获得焦点以来的编辑基线，Cancel/EndEdit，不触发表单 Submit |
| OS 失焦/模态/Game 隐藏 | 取消组合与捕获，结束编辑并保留 committed value；窗口恢复不补投旧文字，用户重新获取焦点 |
| Pause/Step | Pause 结束文本会话、保留 committed value，不产生新脚本文本事件；Step 不重放文本；Resume 重新获得焦点 |
| enabled/interactable 失效、对象/组件删除 | 当帧同步校验即释放焦点，先使 token 失效；不向已删除目标派发结束回调；只读可保留选择/复制但不允许写值 |
| Scene/Project/Play Session/RuntimeEpoch 改变、Stop/Shutdown | 先失效 token/待派发事件，再终结平台组合，销毁模型/订阅；不恢复旧目标；沿用现有 Behavior/Scene/Renderer 关闭顺序 |
| C# 程序集换代 | 旧订阅/调用句柄失效，native 已提交值可按既有 runtime scope 保留；新绑定显式恢复，不保留旧 Managed Object |

上述规则是待实现契约，不声称目前已存在。Runtime 事件分发前再次校验 Scope、对象、组件代际；
回调期间脚本命令进入现有 `SceneRuntimeMutation` 安全点，不允许跨线程直接写组件。

## 9. 分步范围、测试与停止点

文件名为拟议，实际实现前按当前模块微调；不得一次完成所有平台/多行/富文本。

| 步骤 | 文件范围与交付 | 验证/门槛 |
| --- | --- | --- |
| A 纯编辑内核 | 新 `src/runtime/ui/TextEditModel.*`、Unicode 边界小模块；无 Scene/平台依赖 | 新独立 tests/runtime 测试：中英、空/末尾、emoji/组合字符、替换/选择、有限 Undo、非法 UTF-8、限长黏贴、单行换行、组合提交/取消；库许可证与 Unicode 版本确认 |
| B 输入平台与路由 | `PlatformInputBackend.h`、GLFW 后端、InputDeviceState/InputSystem/InputRouter；Windows 文本适配放 `src/platform` 对应子目录 | 扩展 InputFoundationTests：有序事件、同帧 down/up、repeat、一次消费、多 FixedUpdate、Ctrl 路由、ImGui/Scene 优先、焦点 token、队列上限与安全溢出取消；真实 IME 另测 |
| C 组件与持久化 | `UIInputFieldComponent.*`、RuntimeUiTypes、ComponentType/Snapshot/PropertyRegistry、Scene.cpp、PrefabAssetSerializer、clone；Player allowlist、打包依赖 | 配置校验、旧 Scene、未知版本拒绝、保存重开、Prefab 内引用 remap、Duplicate/Delete/Undo、缺失字体/target、密码不落盘；复用 PrefabData/ComponentProperty 测试 |
| D Runtime 焦点与编辑 | 小型 RuntimeUIFocusSystem/RuntimeUITextEditingSystem；扩展现有命中/指针/键盘模块；Editor/Player 仅宿主接线 | 真实 Scene + 输入夹具：Button/字段导航、点击空字段、Shift/拖选、遮挡裁剪、取消、删除/重加、Scope 切换、Pause/Stop、无重复 Action；不链接 EditorLayer 的核心测试 |
| E 布局与展示 | 扩展 UITextLayout 源索引结果、SceneUITextVisuals 的 runtime overlay、UIEditVisual；RuntimeUIRenderPass 增加有限装饰，UIEditorPreview 预览配置 | UITextLayout/RuntimeFont/Drawing 测试；复用 RuntimeUIRotationValidationTests 的真实 GPU readback 方法，覆盖旋转/clip/选区/光标及非 1 Canvas Scale，不以离屏场景截图冒充编辑器交互 |
| F Inspector 与 Canvas | 现有 UIComponentDrawers、ComponentDescriptorRegistry、InspectorPanel 的窄分流、UI Editor 创建入口 | 连续配置输入一条历史、撤销重做、资源 Missing、结构操作重取 ID；只做本组件接线，不重构 EditorLayer 或其他 Drawer |
| G C# 与 Player | RuntimeUI.cs、SenTwinBehaviour、NativeManagedBridge 双端、ScriptRuntime/RuntimeBehaviorWorld、SceneRuntimeMutation、PlayerSceneSession | ABI 版本/结构大小/UTF-8 生命周期同步测试；读取/设值/订阅注销、旧 Session/组件代际拒绝、回调中删除、无通知设值防循环；独立打包 Player 同路径实测 |

B 的事件队列、A 的文本/撤销、黏贴与组合内容都要设可测上限；溢出不能截断 UTF-8、
留下半个组合或把旧事件交新字段。丢弃受影响会话并给限频结果诊断，测试恢复路径。
每步运行相关测试和 SenTwinEditor Debug 构建；涉及平台/渲染时补 Validation 与 Player。
平台原生文字窗口可用临时夹具先验证 B，不必等待 Inspector 完成，但不计为 Runtime InputField 成品。

现有可复用目标已在 CMake 注册：`SenTwinInputFoundationTests`、`SenTwinInputActionTests`、
`SenTwinUITextLayoutTests`、`SenTwinRuntimeFontTests`、`SenTwinUIHitTesterTests`、
`SenTwinRuntimeUIPointerEventTests`、`SenTwinRuntimeUIKeyboardEventTests`、
`SenTwinUIRuntimeLayoutSystemTests`、`SenTwinRuntimeUIDrawCommandTests`、
`SenTwinUIEditorPreviewTests`、`SenTwinUIComponentDrawerTests`、
`SenTwinRuntimeUIRotationValidationTests`。**本轮仅检查源码/注册，不代表已构建或运行通过。**

### 9.1 必须保留的人工验收

- 固定临时项目、Scene、窗口、Dock、字体、DPI、初值；不读写用户真实 Session。
  Windows 微软拼音/第三方 IME：拼音组合、候选翻页/选择、标点、取消、快速切字段、Enter 不误提交。
- Game View Resize/letterbox、100%/150%/200% DPI、跨屏、移动 Dock、Player 全窗口：
  caret 命中、候选窗位置、旋转裁剪、滚动均与实际文字一致。
- 键盘布局/Shift/死键、中文/emoji 黏贴、剪贴板忙、无字体、超长输入、密码不被复制或日志记录。
- 失焦、打开 Editor 模态、隐藏 Game、切 Scene/项目、删除与撤销、Pause/Step/Stop、关闭窗口、
  脚本换代；没有旧文本/订阅回流，没有悬空窗口回调。
- 独立 SenTwinPlayer 包：同一 UI/字体与 C# 场景，不依赖 ImGui、Editor DLL、开发机系统中文字体。
  项目脚本只做本地事件示例，不连接真实认证服务。

## 10. 当前结论与主要风险

已有可复用的输入快照/路由、稳定 UI 身份、布局/命中、CPU 字体与 GPU 绘制、命令/序列化、
Runtime Mutation 和独立 Player 路径。**尚无通用 InputField；也没有经证据确认的 Runtime 完整 IME。**
最先解决有序文本输入与纯编辑模型，再打通统一焦点和布局索引，最后做组件展示与桥接。
不可将“按键可读 + Text 可画 + Button 可点”视为输入框已经具备。

主要风险依次为 IME 重复提交/候选定位与回调生命周期、Editor/Runtime 键盘所有权、
布局索引与 Unicode 字素边界、组件重建后的旧事件、C# ABI 与密码泄漏、CPU 字体加载卡顿。
字体加载性能、完整 shaping/bidi、跨平台 IME、无障碍和移动软键盘各有独立范围，
不借 InputField 批次重写窗口/资源系统或宣称这些缺口已解决。

本阶段到此停止：仅形成实施方案；实际构建、自动测试、Windows IME 和画面验收均待后续实现。

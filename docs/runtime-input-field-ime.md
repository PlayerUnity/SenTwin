# Runtime InputField：Windows IME / 手动测试点 C

后续 C# 与模拟示例见 [实施记录](runtime-ui-mock-account-demo.md)。此文的 IME 人工验收边界未因此改变。

日期：2026-10-23。范围为 Windows 桌面 IMM32 适配，不替换 GLFW、窗口过程或消息循环。
保留现有工作区修改，不暂存、不提交、不清理无关内容。

## 接线和所有权

- `ITextEditingPlatform` 增加组合能力查询、会话、取消、有序事件、视口与光标位置窄接口。
  非 Windows 后端返回不支持；GLFW char callback 不被当作完整 IME。
- `WindowsTextInput` 随 GLFWPlatformInputBackend 创建和销毁，用 `SetWindowSubclass` /
  `RemoveWindowSubclass` 保留原 GLFW/ImGui 链。没有覆盖 WNDPROC 或增加消息循环。
  只在拥有 Runtime 文本会话时接管 IME start/composition/end/char；其他消息仍沿链处理。
  SETCONTEXT 保留系统候选 UI，仅取消重复系统组合窗口的显示标志。
- WM_IME_COMPOSITION 的 RESULTSTR 是组合结果唯一来源；消费此消息而不调用会再次生成
  WM_IME_CHAR 的默认处理，拥有会话时 WM_IME_CHAR 不再转成 GLFW 字符。
  普通 GLFW 字符进入同一个平台提交队列，不再同时写快照字符串；无 Runtime 会话时原字符路径不变。
- 队列按窗口线程顺序持有 UTF-8 值和会话 token，上限 256 事件 / 1 MiB。
  溢出丢弃本批并产生一次取消，不保留截断文本。组合游标由 UTF-16 单位严格转换为
  scalar，再映射为文本核心的字素位置；无效代理对拒绝，不拆字符。
- RuntimeUIInputFieldSystem 仍是唯一焦点与正式值权威。TextEditModel 单独持有组合文本与替换选区，
  只有 Commit 才写正式值；Cancel 不污染正式值。展示将 preedit 插在替换位置，使用同字体、
  同滚动和裁剪绘制下划线。密码的组合展示同样掩码，不传明文到 Scene 派生快照。
- 输入法拥有组合、确认/关闭当帧的编辑键，不触发 Enter Submit、Tab、方向导航或编辑重复。
  下一个独立 Enter 才提交表单。组合期键盘同样不能流入 gameplay 或 Scene Undo。

## 候选坐标

候选锚点取自 UITextLayout 真正输出的光标矩形，包括垂直对齐、字体度量、水平滚动，
再应用 Rect 旋转，用其屏幕包围矩形定位候选。旧组件、文本版本、Rect/clip/transform
不匹配时不使用旧几何，等待下一次实际排版。

Editor 提供实际 Game image fit rect 和 target 尺寸，Player 提供整个窗口客户区和 framebuffer
尺寸。纯映射为：target pixel → fitted GLFW client units。Windows GLFW 的客户区单位与
IMM32 client rectangle 使用同一窗口坐标契约；不再重复乘 Canvas Scale / DPI，不加桌面原点。
`ImmSetCompositionWindow` / `ImmSetCandidateWindow` 都接受 client 坐标，系统负责最终屏幕位置。
不修改进程 DPI awareness。跨屏/DPI 和现代 TSF IME 是否遵守 IMM 候选定位仍须实测。

## 失效与清理

更换字段先撤销旧 token 和排队文本，再用 CPS_CANCEL 结束原生组合；新焦点分配新 token。
Runtime 校验 Scope、组件身份与稳定 ID。对象删除、Scene/项目切换、Pause、Stop 释放平台会话。
窗口失焦和最小化在原生消息处理阶段立即撤销，并向旧身份发送 FocusLost；恢复窗口不会
自动恢复旧焦点/组合。原生取消的重入结果无法写到新会话。后端在销毁 GLFW 窗口前撤销 subclass。
Editor 和 Player 使用同一后端及 Runtime 编辑实现，没有 Editor 专用 IME 分支。

## 自动验证边界

- InputField 独立测试：组合展示与下划线、更新、取消、结果只插入一次、Enter/方向键隔离、
  下一次独立 Enter、旧 Scope/删除/最小化会话失效、密码组合掩码、队列溢出与坐标映射。
- UTF-16 测试：中文、Emoji、组合字符、代理对内部游标和非法代理对。
- InputFoundation 在真实 GLFW 测试窗口上发送受控 Win32 消息，验证已安装 subclass：
  START/END、WM_IME_CHAR 不回流、WM_CHAR 单次入队、失焦撤销及无会话时恢复普通 GLFW 字符。
  这不是微软拼音或第三方输入法的端到端测试，不用于宣称候选 UI 已验收。

最终相关 CTest 6/6 通过（2.33s）：RuntimeUIInputField、TextEditModel、UITextLayout、
InputFoundation、PlayerBuildPreflight、RuntimeUIRotationValidation。
Vulkan 检查记录引擎 Validation errors=0；仍有既有的 2 条 Steam layer JSON 缺失环境错误，
未修改系统配置。新增 InputField 回归也覆盖 Pause 快照去掉 preedit、删除当帧确认键不流入 gameplay。

复测命令（现有 build/sentwin，MSBuild Debug，并行 6）：

```powershell
cmake --build build/sentwin --config Debug --target SenTwinEditor SenTwinPlayer SenTwinRuntimeUIInputFieldTests SenTwinInputFoundationTests SenTwinUITextLayoutTests SenTwinRuntimeUIRotationValidationTests --parallel 6
ctest --test-dir build/sentwin -C Debug --output-on-failure -R '^SenTwin(RuntimeUIInputField|TextEditModel|UITextLayout|InputFoundation|RuntimeUIRotationValidation|PlayerBuildPreflight)Tests$'
```

最终 SenTwinEditor / SenTwinPlayer Debug 均构建成功（最后复编退出码 0）。
本轮路径的 `git diff --check` 通过。未运行真实系统输入法，也未进行独立 Player 包的人工输入验收；
上述测试不等价于真实系统 IME 或候选窗口通过。

## 手动测试点 C（必须执行）

使用测试点 B 的临时 Scene，两条输入框，先 Play 激活 Game；另在独立 SenTwinPlayer 运行相同 UI。

1. 微软拼音：输入 `zhongwen`，观察组合文本和下划线；左右/候选数字/空格/Enter 选词。
   最终中文只插入一次，用于确认候选的 Enter 不结束字段，下一次独立 Enter 才结束。
2. 组合中 Escape 取消，不改变已提交内容；在选区上组合并提交，应一次替换。
   检查中英文标点、连续选词、快速输入、切换中英文、长度限制和密码不回显明文。
3. 缩窄字段产生滚动，移动光标、Resize、letterbox、移动 Dock，候选仍跟随当前光标。
   在 100%/150%/200% DPI 与跨屏分别检查，不仅测试窗口左上角。
4. 组合中点击另一个字段、窗口外部、最小化、Pause/Stop、删除对象、切 Scene/项目；
   旧候选应关闭，恢复后不提交旧组合，不保留捕获。再检查 ImGui Inspector 文本输入正常。
5. 对当前实际使用的第三方中文输入法重复以上步骤；Editor 与独立 Player 分别记录结果。

仍有限制：完整 TSF、手写/语音/软键盘、其他平台 preedit、shaping/bidi 和 C# InputField 事件桥接
不属于本批；文本内部 Undo 仍未实现。真实输入法/候选窗口未人工通过前，状态只能记为
“Windows IME 接线已实施，测试点 C 待验收”，不能宣称所有 Windows IME 已完成支持。

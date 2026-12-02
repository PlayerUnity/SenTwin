# Runtime UI 模拟注册登录与 C# 接线

日期：2026-10-25。工作区原有修改全部保留；不暂存、不提交，不修改模型导入、加载或主渲染算法。
源码工程：`examples/MockAccount/MockAccount.project`。业务不是引擎核心的一部分。

## 实际能力与新增范围

开始检查时 C# RuntimeUI 只有 Button/Text/Image。此次补齐演示依赖的 InputField 桥接和通用
`RuntimeUI.Element(id).SetActive`，没有假定前序文字描述已代表接口完成。

- `RuntimeUI.InputField(id)` 绑定稳定 GameObjectId、PlaySession 和组件实例身份。
  `Text` / `SetText`、`SetTextWithoutNotify`、`Focus`、`ReleaseFocus`、`SetInteractable`、
  `SetReadOnly`、`SetContentMode(Standard/Password)` 使用现有回调验证和安全 Mutation 边界。
  读值是同步显式读取；写操作排队到既有安全阶段，不保证同一回调内读回尚未提交的写值。
- 引擎仍只有一个 TextEditModel / 文本焦点权威。Scene Mutation 同步借用小型
  IRuntimeTextAccess，不拥有控件，不让 Scene-only 测试链接 UI 控制器。
  Awake 阶段可从配置准备同一个模型，不创建第二份运行值。
- `SubscribeValueChanged`、`SubscribeEndEdit`、`SubscribeSubmit` 复用 SenTwinBehaviour
  的订阅生命周期、RuntimeBehaviorWorld 和现有原生/托管调用通道。事件只有身份，没有文本副本。
  同一字段同帧变化合并一次；无变化不通知；Silent Set 不通知；IME preedit 不通知正式变化。
  Enter 产生 Submit 和 EndEdit 两种事件，但示例只把 Submit 与按钮接到同一个业务入口。
  Callback 中的写入/删除继续排队，不在遍历中直接改变场景；组件重建与旧 Play 身份拒绝投递。
- 自己的 Script 禁用/卸载时清订阅；目标不可见/失活时不投递，重建组件不能继承旧订阅。
  目标仅暂时失活、随后以同一组件实例恢复时，现有订阅为休眠后恢复，不声称物理删除了该订阅。
- Native/Managed Bridge 及 ScriptApi 数字版本升为 **6**；两端布局和 ScriptSourceState
  使用同一常量验证。旧 API 5 的发布 DLL/Player 必须重新编译/打包，不允许拼接新旧二进制。
  EditorManifest 的公开 SemVer 与数字 ABI 不是同一字段。

## 密码与保存隔离

InputField 配置版本 2 增加 `allow_password_paste`，读取版本 1 时保持允许粘贴的旧行为。
只升级此组件配置，Scene 总格式不变，保留 UUID。旧引擎不能编辑并保存 v2 组件。

- 密码默认按字素显示 `*`；Runtime Show/Hide 不改真实值、选区或历史。
  命中与排版共用真实字体 advance 和字素边界，显示切换后的 scalar 索引重新映射。
- 常规 Scene 展示字符串始终掩码；仅显式的 SensitiveTextDisplay 绘制能力允许临时读取明文。
  Reveal 不经过普通字符串标签/日志接口，也不保留在通用文本绘制缓存；隐藏/失焦释放绘制能力。
  Renderer 同步借用的临时值只能在本次消费期间使用，不得另存为调试面板/预览文本。
- 即使 Reveal 也禁止复制/剪切；粘贴按配置允许，仍经过 UTF-8、单行、字素长度验证。
- Password 初始文本必须为空；Scene/Prefab/作者快照/设置保存配置，不保存运行值或 Reveal 状态。
  Inspector 不读取运行密码。普通焦点切换保留已提交值但恢复隐藏；页面失活、工作区失焦、
  删除、Scope 失效和 Stop 释放敏感值。Interactable=false 也会清密码，示例提交期间不保留密码。
- 文本内部 Undo 尚未实现，密码没有额外文本历史。变化/提交事件不广播秘密；项目脚本只有
  主动读取 Text 才拿到值。示例只在校验入口短暂读取，不缓存账号/密码，不记录输入内容。
  这是可信项目脚本的约定，不是恶意脚本沙箱或凭据保险库。
- C++/C# 字符串、托管 UTF-8 临时数组、OS 剪贴板及输入法内部数据不保证可靠擦除。
  不提供加密、哈希认证、安全内存或安全键盘声明；没有自行实现密码算法。

## 示例业务状态

`Idle → Validating → Submitting → Success / Error`，校验失败直接 Error；取消回 Idle。
MockAccountFlow 只保存页面、阶段、计时、代际和结果场景标记，不保存传入的用户名/密码。
非空用户名 `fail` / `cancel` 决定失败/取消，其他为成功；注册只校验确认密码，不建立账号数据库。
延迟由 Update 的 deltaTime 推进，Pause 没有第二条调用链。请求期间统一 guard 并禁用提交按钮。
页面 Open/Close/Cancel 使代际递增；过期 Complete 拒绝。OnDisable/OnDestroy 取消并解绑。
Scene/Play 生命周期仍由既有 Runtime 管理，运行操作不进入 Scene Undo 或编辑 Revision。

UI 是可编辑 Scene：Canvas、Rect、Image、Text、Button、InputField；脚本引用以可序列化 GameObjectId
字段暴露，不按对象名称查找。脚本宿主独立于三个页面，避免隐藏页面顺带销毁页面协调者。
Canvas 采用 1280×720 参考分辨率的既有缩放；本轮不改变字体/DPI 算法。

## IME 与非目标

Windows IMM32 已有平台适配、组合标记、提交去重和候选坐标接口；模拟事件与窗口消息链测试通过。
**本轮没有操作真实微软拼音/第三方候选窗口，不能将 Windows IME 记为人工验收通过。**
其他平台 preedit、完整 TSF、复杂脚本 shaping/bidi、跨屏/DPI 候选定位仍有未验收边界。
当前演示的英文 UI 使用随包字体；中文 fallback 与高 DPI 需单列人工验收。

此演示没有真实注册/认证、网络、HTTPS、服务端密码派生、令牌、令牌安全存储、会话恢复或真实账号保存。
成功提示明确说明未创建账号。不能将任意假输入成功的模拟器用于生产登录。

## 自动验证与构建

`SenTwinMockAccountDemoTests` 为每次运行创建短路径的独立项目副本，使用真实 C# 编译器，
通过生产 PlayerBuildService 打包真实 Debug Player、DLL、字体/着色器和所选 .NET 10 Runtime。
只复制 hostfxr 和 Microsoft.NETCore.App 选定版本及必要根文件，不复制 SDK。
然后真实加载项目程序集，使用 Runtime UI 命中路径发送按钮鼠标输入，并通过安全文本操作准备测试值。
覆盖登录成功、失败、Enter、注册确认、取消、提交中换页面、正常 Stop、过期请求拒绝和数据哈希不变。
这是原生/托管与 UI 命中状态验证，不是完整 Vulkan 窗口、IME 或实际字体点击的端到端截图验收。

独立 InputField 测试覆盖掩码/真实索引、选区保持、复制限制、粘贴策略、页面关闭和 Silent Set。
UI Drawer 测试把独特假密码放进 Reveal 能力后保存 Scene/Prefab/作者快照，检查没有该值。
Managed 测试覆盖状态机、重复订阅、回调内写值、组件换代、禁用解绑及过期 Script 身份。

2026-10-25 最终复测：VS CMake 3.31.6 / MSBuild 17.14，Debug，构建并行度 6。
SenTwinEditor、SenTwinPlayer、示例打包验证器及本轮相关原生测试目标构建成功；托管 Debug
构建成功，0 warning / 0 error。仅运行本轮相关 CTest，**13/13 通过，墙钟 16.64 秒**：
Managed、MockAccountDemo、RuntimeUIInputField、TextEditModel、UITextLayout、InputFoundation、
NativeManagedBridgeAbi、PlayerBuildPreflight、RuntimeUIRotationValidation、ScriptSourceMonitor、
PrefabData、InspectorPanel、UIComponentDrawer；不是全仓测试通过声明。

- CTest 汇总：`build/sentwin/Testing/Temporary/LastTest.log`。
- 独立夹具及编译/打包证据：`build/ui-19e3fd20/`（`compiler-result.json`、`validation.txt`）。
- `tools/PrepareMockAccountDemo.ps1 -SkipBuild` 实际执行成功：示例 C# generation 2，生产打包和
  原生/托管模拟流程通过。可直接运行的包为 `build/demo-20261025-193304/SenTwinPlayer.exe`。
  包对应日志：`build/mock-account-validation-logs/MockAccountValidation-20261025-193309.log`。
- 几何断言覆盖 960×540、1280×720、1920×1080 下登录/注册输入框边界；不等于真实像素截图验收。
- Vulkan UI rotation 测试报告 validation errors=0，environment loader errors=2，来自系统中
  SteamOverlay/Fossilize layer JSON 缺失；未改系统环境，也未隐藏这些诊断。

失败证据保留，不把中间失败省略成“全程通过”。真实 Editor/Player 窗口、候选窗口、高 DPI、
保存重开及跨页面组合行为仍按下列手动清单验收，不把构建或 headless 验证等同于视觉通过。

## 发现的构建/生命周期限制

- 构建缓存是 VS CMake 3.31。PATH 中的 4.4 曾导致模块/FetchContent 混用；使用缓存记录的
  CMAKE_COMMAND 重新配置已恢复，不清空构建目录、不改系统 PATH。
- Windows 嵌套事务暂存路径过长时，.NET 文件复制可能失败。自动夹具改用 build 下短随机路径；
  没有声称修复生产构建器的任意长路径支持。
- 同一进程完整 shutdown 后创建第二个 Player/.NET 宿主，验证中出现 hostfxr 0x80008081。
  本轮不重构 .NET 宿主生命周期。正常加载→运行→Stop 已覆盖；独立 Player 完整退出后以新进程重启。
  Editor 连续 Play/Stop、项目切换、脚本卸载组合继续列为人工项，不将第二次宿主初始化失败隐藏。
- 一个生成的 InteractionTests.obj 曾发生 MSVC LNK1163；仅移动该生成对象留证后单独重编译成功。
  未回滚源码或清理其他工作区修改。

## 手动验收

1. 运行 `tools/PrepareMockAccountDemo.ps1`，打开输出的 Editor 项目；等待 C# 状态 Ready，打开默认 Scene。
   Edit 中调整 Rect/样式、保存重开，验证引用与布局未丢；然后 Play 激活 Game。
2. 输入假用户名和唯一假密码：检查输入变化提示、Tab/Shift+Tab、Enter 与按钮、Show/Hide、粘贴。
   空值、密码不一致、`fail`、`cancel` 分别检查；连点/连续 Enter 只能有一次在途请求。
3. 提交中切页面或 Cancel，不应出现旧成功结果；成功进入欢迎页后返回登录不应恢复旧密码。
   Pause、Stop、连续两次 Play/Stop、关项目和重新打开也要检查。
4. 在打印的独立 Player 路径运行相同流程，退出后以新进程重开。检查不依赖 Editor 进程。
5. 1280×720、1920×1080、960×540，100%/150%/200% DPI，Resize / letterbox / 拖选与 IME 分别验收。
6. 使用自己新选的唯一假密码，检查 Scene、Prefab、Session、设置和日志没有该值。
   不使用真实凭据，也不要把密码打印到 Console 来验证。

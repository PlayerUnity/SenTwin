# Runtime UI 单行 InputField：测试点 A

后续通用编辑交互见 [测试点 B](runtime-input-field-interactions.md)。下文保留测试点 A 历史范围。

日期：2026-10-23。范围是单行最小闭环，**不是完整 InputField / IME 验收完成**。
本轮保留既有工作区修改，不暂存、提交或清理其他改动。

## 实施范围

- `UIInputFieldComponent` / `UiInputFieldData`：可添加组件，要求 Transform + UIRect。
  通过既有 Component Descriptor、Add/Remove Component 命令、快照、复制、Scene 和 Prefab 路径工作。
  同一对象不能再叠加 UIImage、UIText 或 UIButton；这些旧组件之间的原有组合规则不变。
  背景和文字由输入框自身生成值快照，避免同对象重复绘制或双重文字来源。
- 11 项配置均使用稳定 PropertyId、ComponentPropertyRegistry、现有 Inspector 属性协调与
  ComponentPropertyCommand；预览/提交/取消继续借用唯一 EditorEditSession。
  配置包括 Enabled、Interactable、ReadOnly、Password、Initial Text、Placeholder、
  Maximum Graphemes、Font Size、Padding、Text Color、Background Color。
- `RuntimeUIInputFieldSystem` 是每个 Runtime UI 实例的唯一文本焦点权威，持有按稳定 ID
  和组件实例身份关联的 TextEditModel；不保存跨帧 Scene/GameObject/Component 指针。
  输入不由每个组件监听 GLFW；仍使用现有 InputRouter 的 Game/Player 帧。
- 复用上一批 utf8proc 2.11.0 / Unicode 17.0.0 文本核心执行正式文本插入、长度限制、
  Left/Right、Home/End、Backspace/Delete。不另写字符串编辑算法。
- 点击字段获得焦点，本批点击一律把光标放在末尾；点击外部失焦。Enter（没有同帧提交文本时）、
  Escape、Tab 结束焦点，不分发表单事件。Tab 暂不实现下一个字段导航。
  基础光标为固定可见的 1 Game-target 像素竖线；本批不做闪烁计时。
- 消费文字/编辑键后，在生成 gameplay Action 之前 neutralize 键盘来源；Button 键盘导航
  此时不处理相同输入。不是仅清掉某一个 UI Action hash，其他同键绑定也不能同时触发。
  Editor 路由在有效文本焦点下抑制普通编辑器快捷键，Alt/Super 系统组合不因此全部屏蔽。
  未新增剪贴板、全局热键或操作系统输入钩子。

## 配置、身份与生命周期

普通 Initial Text 保存到 `.scene` / `.prefab`；实际运行值、焦点、光标、选区、组合态不保存。
新组件数据版本为 1，旧资产没有组件时保持不变、UUID 不变。
当前版本 Reader 拒绝未知 InputField data_version 和非法配置；不承诺旧版引擎识别新组件。
旧版 Reader 可能忽略未知组件，因此含 InputField 的新资产不得交给旧版引擎编辑后保存。

Password 要求 Initial Text 为空；已有普通初始文本时必须先清空，再打开 Password，
避免切模式时悄悄丢值并破坏原属性 Undo 语义。读取含密码明文默认值的配置时拒绝，
写出时再次防护为空。运行值保留在编辑模型，给 Scene/绘制层的派生快照只含 `*` 掩码。
日志/测试诊断不输出用户运行值。普通字符串内存不等于安全凭据保险库。

Enabled=false 隐藏字段并失焦；Interactable=false 保留弱化展示但不能聚焦；
ReadOnly 允许聚焦和光标移动，但核心拒绝写值。对象/组件删除会清掉对应模型；
相同 GameObjectId 上移除后重加组件使用新实例身份，不能延续旧焦点或旧输入。
暂时失焦、失活、Pause 保留正式值但释放输入所有权；Stop、Scene/Project/Play Scope
切换清理运行值。Pause/Step 不开放文本编辑。输入代际变化使焦点失效，不单独因此重置正式值。

Scene 仅保存派生的 display/caret 快照，非第二份编辑权威；它不进入保存、Prefab 或
Authoring Snapshot。关闭/Stop 仍走现有生命周期；没有新资源退休队列。

## 绘制与共享代码影响

- 复用 Canvas/Rect 布局、Game target 像素坐标、变换和 clip polygon，背景使用现有 UI Image
  命令类型；输入命中另补明确的字段 Rect，不依赖背景是否透明。
- 字段文字转成现有 UiTextVisual，使用现有默认/回退字体、度量、字形缓存和 GPU atlas。
  本批没有项目字体选择器，不能认为 Player 已随包附带中文字体。
- `UITextLayout` 增加可选 padding/caret 元数据。只有字段设置这些值，普通 UIText 保持原参数；
  长行按光标位置产生水平偏移，文字/光标共享内容裁剪与旋转变换。
- `UiTextGlyphDraw::solid` 仅表示光标等实心装饰，RuntimeUIRenderPass 将它送往**既有**实心 UI
  pipeline，不访问无效 glyph descriptor，不创建新 renderer、shader 或每字段 GPU 资源。
  背景→文字→光标沿用 Canvas/paint/control 排序，后画的其他控件仍能遮挡它。
- UI Editor 使用 Authoring 配置预览，不读取 Runtime 焦点/用户值；不在 Runtime 放 ImGui InputText。
  Inspector 的配置控件仍使用 ImGui，这是编辑器配置 UI，不是运行态输入框。
- Editor 和 Player 接线使用同一个 RuntimeUIInputFieldSystem；Player 的组件 allowlist 和
  Build Preflight 识别并校验新组件。不更改 C# ABI、脚本事件、模型加载或 GPU 上传/退休算法。
- utf8proc 已成为产品链接依赖，Editor/Player 部署与安装补充其 MIT/Unicode 许可声明。

## 自动验证

本轮新增 `SenTwinRuntimeUIInputFieldTests`，不链接 EditorLayer：
配置/JSON、密码默认值保护、焦点转移、单次源帧消费、字素长度、删除、Readonly、
Enabled/Interactable、Scope/组件身份失效、窗口所有权失效、遮挡命中和 Action 消费。

扩展既有 `SenTwinUIComponentDrawerTests`（复用 SenTwinPrefabDataTests 目标）：
全部 11 项配置的真实 Scene/属性命令预览、一次历史、Revision、Undo/Redo；
增删组件命令、组件重建身份、Scene 保存重开、Prefab roundtrip、subtree clone 和 Authoring Snapshot。
这些是命令/集成回归，不冒充真实鼠标点击运行态字段的自动 UI 验收。

扩展 `SenTwinUITextLayoutTests`：空字段光标、1 像素宽度、padding、稳定缓存、长行偏移及失焦移除。
扩展 `SenTwinRuntimeUIRotationValidationTests`：实心文字装饰经过真实 Vulkan UI Pass，
在 0/90/37 度读回并比较覆盖；不替代正式 Editor 的输入与视觉验收。
复跑文本核心、Input Foundation、组件描述符、Prefab、Inspector Panel 等相关回归。

Windows x64 / VS 2022 / Debug：本轮相关 CTest **10/10 通过**（3.31 秒）。
包括上面新增/扩展测试、InputField 核心、Input Foundation、Descriptor、Player Preflight、
Prefab 与 Inspector Panel。核心内部仍跑 766 个 Unicode 17 官方分段用例及 4000 步确定性序列。
CTest 明细保留于构建目录 `Testing/Temporary/LastTest.log`。
最终 `SenTwinEditor` Debug 增量构建已成功（VS 2022，`--parallel 6`），包含对原始
routed press 与 gameplay 左键消费顺序的修正，第三方许可已部署到 Debug 程序旁。
没有执行 Release 构建、没有替换安装包，也没有把自动结果计作测试点 A 的人工通过。

Vulkan 回读实心装饰在 0/90/37 度均为 3200 个红色像素、内部差异 0；引擎
Validation errors=0。另有本机 Vulkan Loader 的两条 Steam overlay/fossilize JSON 缺失错误，
测试按既有方式分别统计为 environment loader errors=2，不是“全部零错误”，本轮未改注册表或系统层配置。
这些 GPU 结果仅验证绘制分支，不能证明正式 Editor 输入和场景视觉已验收。

## 手动测试点 A：创建操作

1. 用最新 **Debug SenTwinEditor** 打开一个测试项目，不用旧 Release 程序验收此批。
2. 打开 **UI Editor** 面板。没有 Canvas 时点 **Create Canvas**；已有 Canvas 时选中它。
3. 在 UI Editor 的 **Create** 菜单选择 **Empty UI Object**。
4. 选中创建的对象，在 Inspector 的 **Add Component** 中添加 **UI Input Field**。
   不要选已有 Image/Text/Button 对象直接叠加本组件。
5. 将 UI Rect 的 **Size Delta** 设为约 `(360, 48)`，Anchored Position 设 `(0, 0)`。
   在 UI Input Field 中设置 Placeholder 为 `Type here`，Initial Text 留空，Maximum Graphemes 设 `12`。
6. 保存测试 Scene，进入 **Play**，打开并先激活 **Game** 面板，再在框内点击后输入文字。
   观察文字、末尾光标、裁剪与长行偏移；测试 Backspace/Delete 和左右/Home/End。
7. 点击框外，再按键；应停止输入。复制一个字段，改变其 Anchored Position，点击切换验证只有一个焦点。
8. Stop 后分别改 Read Only、Interactable、Enabled 再 Play 检查；普通初始值保存重开后保留，
   Play 输入不得写回 Scene。密码模式先清空 Initial Text，输入只显示掩码。
9. 使用项目中绑定 W/Enter 的现有 Action/角色脚本时，输入期间确认角色不动、Action 不重复触发；
   点击其他面板、切 Scene、Stop 后确认输入所有权释放。配置本身的 Ctrl+Z/Redo 在 Edit 模式验证。

人工待验收还包括：正式 Vulkan Editor 显示、不同字体/DPI、Dock/Resize、透明背景、
中文输入法产生的已提交文本、运行中删除/禁用的项目脚本组合、独立 Player 包实际运行。

## 明确暂缓

**完整 IME 尚未实现或验收**：本批只使用 GLFW 已提交字符通道，没有平台 preedit、候选窗位置、
IME 消费按键或提交去重协议；不能据简单中文输入成功就宣称完整支持。
现有快照不保留完整字符/按键事件顺序，Enter 与文本同帧时先保留提交文本，仍不是完整 IME 协议。

还不包括鼠标按文字位置定位、拖选/选区高亮、Shift 扩选、剪贴板快捷键、编辑 Undo 栈、
长按编辑键重复、表单 Submit/C# InputField API、多行、完整 shaping/bidi、移动软键盘或无障碍。
核心已有的选区/组合能力保留在模型内，但本批不开放没有对应视觉反馈的选择手势。
本轮停止在测试点 A，不继续扩展上述能力。

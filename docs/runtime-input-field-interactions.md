# Runtime InputField：通用编辑交互 / 测试点 B

后续 Windows 组合输入接线见 [测试点 C](runtime-input-field-ime.md)，真实系统输入法待人工验收。

日期：2026-10-23。延续已人工验收的 A，不改变资产格式、Scene 命令或文本核心算法。

## 行为与边界

- 点击、Shift 点击、鼠标拖选复用实际字体 advance/kerning 与绘制坐标逆变换，
  从 scalar 排版位置映射到 utf8proc 字素边界，不按固定字符宽度或 UTF-8 字节定位。
- Shift+左右、Home/End、Shift+Home/End、全选和剪贴板交互。
  `ITextEditingPlatform` 提供主修饰键与 UTF-8 剪贴板，GLFW 后端在 Windows/Linux 使用 Control，
  Apple 使用 Super；文本核心不含平台策略。剪切仅在写剪贴板成功后删除。
  密码禁止复制/剪切，只读禁止剪切/粘贴。粘贴复用合法 UTF-8、单行、最大字素数规则，
  非法 UTF-8 整次拒绝，超长内容按字素截断。
- 左右、Backspace、Delete 首次重复延迟 450ms，后续 40ms，按单调时间而非 Held 帧数。
  长暂停最多补做 64 次并丢弃更早积压。字符重复仍来自平台文本提交。
- 单行水平滚动保持光标可见，拖出边缘按时间滚动。
- Tab/Shift+Tab 按 `(Canvas sort order, hierarchy paint order, control order, stable ID)` 循环。
  顺序由现有可保存层级决定，不依赖候选容器遍历顺序；跳过隐藏、禁用、不可交互和无有效
  命中区域目标，只读字段可聚焦。
- Enter 保留值，产生 Submit、EndEdit 后失焦。目前是原生身份型逐帧事件，不携带文本/密码副本；
  本批没有 C# Submit 订阅接口。
- Escape：普通字段恢复聚焦前值并产生 Cancel、EndEdit；密码清空，不额外复制明文基线。
  若存在组合文本则先取消组合。点击外部或 Tab 保留正式值。

## 所有权与输入隔离

RuntimeUIInputFieldSystem 是唯一文本焦点和运行值权威，不持有跨帧组件指针。
Scene 只接收派生显示、事件和几何快照。定位几何须匹配组件实例、文本版本及当前
Rect/clip/transform。首帧无几何时按值暂存点击，等待实际排版，不猜测宽度。
布局变化、删除、失焦、禁用和 Scope 失效清理鼠标捕获/重复状态；Stop 清理运行值。
布局缓存校验 placeholder 状态，防止占位态与同文字真实值误用定位数据。

背景、选区、文字、光标复用现有 UI 管线和裁剪，control order 分别为 0、1、2、3。
不新增字体加载器、UI 渲染器或 GPU 资源所有权。
Runtime UI 消费键盘后屏蔽相同 gameplay 键盘来源和 Editor 快捷键，不无条件拦截所有系统组合。
运行值不进入 Scene CommandStack / Revision。**本批无文本内部 Undo/Redo**，
Ctrl/Command+Z/Y 被消费，不触发 Scene Undo。

## 验证和已知限制

RuntimeUIInputFieldTests 使用真实默认字体与 UITextDrawCache，剪贴板使用受控替身，不改用户剪贴板。
覆盖比例字体、中文、组合字符、Emoji、旋转、拖选、粘贴、剪切失败原子性、只读/密码、
Enter/Escape、导航、30/120 FPS 重复一致性、滚动和对象/布局失效。
UITextLayoutTests 覆盖占位态缓存失效，InputFieldTests 同时覆盖 Ctrl/Command 路由；
InputFoundationTests 回归 GLFW 输入采集及回调链。
Vulkan rotation validation 增加选区 solid alpha 合成读回。

尚未验收完整 Windows IME、候选位置、shaping/bidi、高 DPI/跨屏及真实 OS 剪贴板。
现有快照不是完整有序事件流：Enter 与字符同帧时保留字符而不提交表单；极快同帧按下/释放
仍受现有快照限制。不得将本批当作完整 IME。Player 接同一评估接口，独立包人工验证仍待执行。

## 手动测试点 B

1. 测试 Canvas 下准备两个 InputField，初值 `Wi中文abc`，缩窄第一个以触发滚动。
   另建禁用/不可交互字段。Play 后先激活 Game，再点击输入框。
2. 点击字符两侧、拖选、Shift+左右、Home/End；检查中文、比例字体定位。
   长按左右与 Backspace，拖出边缘，检查连续编辑、滚动和光标可见。
3. Ctrl+A/C/X/V 与外部程序往返；粘贴换行和超长内容检查规则。
   只读可选可复制不能改，密码不能复制/剪切。
4. Tab/Shift+Tab 跳过无效字段并循环；Enter 保留值并失焦；普通字段 Escape 恢复聚焦前值，密码清空。
5. Ctrl+Z 不撤销 Scene；点击外部、Pause/Stop、隐藏 Game、删除字段不残留输入捕获。
   Resize、旋转、不同 DPI 和独立 Player 另外人工验收。

### 本轮执行记录

SenTwinEditor Debug（现有 build/sentwin，MSBuild，并行 6）构建成功。
最终相关 CTest 10/10 通过（3.38s）：RuntimeUIInputField、TextEditModel、UITextLayout、
InputFoundation、PlayerBuildPreflight、RuntimeUIRotationValidation、ComponentDescriptorRegistry、
PrefabData、InspectorPanel、UIComponentDrawer。
Vulkan 记录引擎 Validation errors=0；环境另有 2 条旧 Steam layer JSON 缺失错误，未修改系统配置。
扩展 Scene/Inspector 回归已包含在上述 10 项中。构建/自动测试成功不等于手动测试点 B 通过。

复测命令（PowerShell，工作区根目录）：

```powershell
cmake --build build/sentwin --config Debug --target SenTwinEditor --parallel 6
ctest --test-dir build/sentwin -C Debug --output-on-failure -R '^SenTwin(RuntimeUIInputField|UITextLayout|InputFoundation|TextEditModel|ComponentDescriptorRegistry|RuntimeUIRotationValidation|PrefabData|UIComponentDrawer|InspectorPanel|PlayerBuildPreflight)Tests$'
```

仅检查本轮路径的 `git diff --check` 通过。全工作区另有既有 Hub 测试空白问题，未清理。

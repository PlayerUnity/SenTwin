# 独立文本编辑核心

2026-10-23。本批只实现 `TextEditModel` 与 `UnicodeText`，不接真实 UI、输入路由或平台。
原有字体解码器为显示服务且替换损坏字节，没有字素分段能力；路径 UTF-8 工具也不提供文本编辑。
因此通过小型封装使用 utf8proc，未复制或修改原有字体/输入逻辑。

## 契约

- 库：**utf8proc 2.11.0 / Unicode 17.0.0**，严格 UTF-8 解码与 UAX #29
  扩展字素簇分段。公开 API 不暴露 utf8proc 类型。未实现 shaping、bidi 视觉导航或词移动。
- `text()` 是 UTF-8；`length()`、selection anchor/caret、composition caret 和最大长度
  都以扩展字素簇计数。默认最多 65536 簇；另有 1 MiB UTF-8 输入/结果安全上限，
  该字节上限是资源保护，不是字符长度。无自动 Unicode normalization。
- `select` 索引夹到合法簇范围。Left/Right 单次走一簇；无 Shift 有选区时折叠到对应端。
  Home/End 是全文起止（单行 MVP），Shift 保留 anchor。拼接导致簇合并时 caret 向右吸附到合法边界。
- 插入、粘贴、剪切、Backspace/Delete 都替换当前选区；无选区时删除相邻完整簇。
  `copy()` 返回选中文字，`cut()` 返回待写剪贴板内容及内部编辑结果，`paste()` 接受调用者取得的文字。
  本模块不访问系统剪贴板；外部剪贴板失败与重试须由后续协调层处理，不能重复应用 cut。
- 全部输入先严格校验 UTF-8，拒绝过长编码、孤立 continuation、截断字符、代理项、超范围码点；
  NUL 拒绝。错误操作不改变正式值、选区或现有 preedit。
- 默认单行：CR、LF、CRLF、NEL、U+2028、U+2029 去除，其余内容拼接；
  可配置非单行，此时这些换行统一为 LF。Tab 不在本模块转化为焦点导航。
- 长度先检查完整替换后的实际分段，允许上限处添加组合音标或 ZWJ 合并。
  若仍超限，按“最大值减去未选中簇数”预算，截取输入自身的完整簇前缀；不删未选中后缀，
  不跳过中间字符拼凑。此溢出路径是保守前缀策略，不保证利用上下文合并后的每一个空余位置。
  `truncated` 明确报告截断，满字段可得到 NoChange + truncated。超过资源字节上限则整体拒绝，不截断。
- ReadOnly 禁止包括 `set_text` 在内的所有写入；仍可移动/选择/复制。
  设置 ReadOnly 会取消组合，不影响正式值。无需 UI 或 OS 才能强制该规则。
- `update_composition` 保存独立 preedit 和替换选区，不改变正式值、不提前应用 max_graphemes；
  组合缓冲仍受 1 MiB 上限及 UTF-8/单行规则约束。`commit_composition` 一次替换并应用正式长度限制；
  cancel 无副作用。移动/选择取消组合，其他成功编辑结束组合。没有组合时 commit 为 NoChange。
- Changed/NoChange 对每个 API 的目标状态而言：update_composition 的 Changed 是 preedit 变化，
  不是正式 ValueChanged；后续 UI 不得据此发 committed value 事件。无变化可调整选区/结束组合，
  但不应产生正式文本历史。此批未实现编辑 Undo 栈（本轮请求未包含），更未创建 Editor 历史副本。

## 文件与依赖

`src/runtime/ui/TextEditModel.{h,cpp}` → `UnicodeText.{h,cpp}` → utf8proc。
公开头各自独立包含，标准库外无类型泄漏；不依赖 Scene、GameObject、GLFW、ImGui、Vulkan、C#。
`SenTwinTextEditing` 与 `SenTwinUnicode` 为可单独构建的静态库，EXCLUDE_FROM_ALL，
未接入 Editor/Player，因此现有输入行为不变，不让日常 Editor 构建编译新测试。

`cmake/TextEditing.cmake` 首次配置获取固定 2.11.0 源归档，校验 SHA-256：
`c24379b5fa0a429a1f9a3fc23b44a75f2b141a34c09146a529a55d20a5808070`。
后续使用构建缓存；离线环境可通过 CMake 标准变量
`FETCHCONTENT_SOURCE_DIR_SENTWIN_UTF8PROC` 指向审核过的相同版本源码，不接受不明版本替代。
代码为 MIT、数据受 Unicode 数据许可约束；完整条款在下载归档 LICENSE.md。
将来随 Editor/Player 分发此库时必须把相应第三方声明加入包，本批未改变安装/打包路径。

## 验证

`SenTwinTextEditModelTests` 只链接上述静态库；不链接 EditorLayer.cpp 或窗口系统。
用显式检查而非依赖 assert 副作用，覆盖中英、反向选区、Shift、Home/End、复制/剪切/粘贴、
UTF-8 非法输入、NUL、资源上限、只读/no-change、自别名、组合取消/提交和粘贴/IME 截断。
覆盖组合音标、中文、代理对对应的 UTF-8、肤色、家庭/职业 ZWJ、旗帜、keycap、Hangul、Indic。
另运行 4000 步固定随机序列检查合法性/索引/长度不变量。

完整官方 Unicode 17.0.0 `GraphemeBreakTest`（766 例）存于
`tests/runtime/data/GraphemeBreakTest-17.0.0.txt`，保留其版权及许可链接；
来源 https://www.unicode.org/Public/17.0.0/ucd/auxiliary/GraphemeBreakTest.txt ，
SHA-256 `e2d134d2c52919bace503ebb6a551c1855fe1a1faec18478c78fff254a1793ec`。
不在 CMake 配置时在线下载测试数据，保证常规测试可重复执行。

Debug 验证命令：

```powershell
cmake --preset windows-debug
cmake --build build/sentwin --config Debug --target SenTwinTextEditModelTests SenTwinInputFoundationTests SenTwinRuntimeFontTests SenTwinUITextLayoutTests --parallel 6
ctest --test-dir build/sentwin -C Debug -R '^(SenTwinTextEditModelTests|SenTwinInputFoundationTests|SenTwinRuntimeFontTests|SenTwinUITextLayoutTests)$' --output-on-failure
```

实际结果（Windows x64、VS 2022/MSVC 19.44、Debug、并行度 6）：

- `SenTwinUnicode`、`SenTwinTextEditing` 及上述四个测试目标 Debug 编译成功。
- CTest **4/4 通过**，报告墙钟 0.28 秒；核心测试内含 **766/766 官方分段用例**
  和 4000 步确定性编辑序列，无失败。证据保留在构建目录 `Testing/Temporary/LastTest.log`。
- 生成的核心测试依赖仅两个新静态库和工具链默认系统库，无 EditorLayer、窗口或渲染目标。
- 首次验证遇到目标 C++ 标准配置及 CMake 下载测试数据的 TLS 问题，均已修复后重跑：
  核心目标显式要求 C++20；官方测试数据已随仓库固定，不关闭 TLS 验证规避下载错误。
- 没有构建完整 Editor、没有运行真实 UI/IME、没有改变或验收现有输入路由行为。

不能据纯模型测试声称中文输入法、候选窗口或真实 UI 已实现。

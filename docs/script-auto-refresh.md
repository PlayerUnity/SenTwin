# C# 自动刷新与安全生效（2026-10-16）

2026-10-25：后续 InputField 桥接已将数字 ABI 升为 6；当前版本校验引用统一常量。
下文“版本 5”描述历史批次，当前功能见 [模拟 UI 示例](runtime-ui-mock-account-demo.md)。

## 根因与行为

原来的 ScriptCompilationService 只响应项目资产事件。外部编辑器保存 `.cs` 没有产生事件，Play Enter 也没有比较源码和 DLL 的内容哈希。
实际 `UIMananger.cs` 在 09:35:18 保存了 `Debug.Log("AAA")`，但运行的仍是 09:33:33 编译的空 Update。旧 Manifest 的源文件 SHA-256 与去掉该语句后的模板精确匹配。两次 Play 的脚本更新数分别为 1372/1304，异常为 0，不是 Update 未调度或 Console 过滤问题。

现在的链路：后台发现变化 → ProjectAssetEventQueue 防抖/删除宽限 → Registry 增量提交 → ScriptCompilationService 350ms 防抖 → 后台编译与哈希验证 → Edit 安全发布或等待 Stop → Inspector 下一帧刷新。

## 分层与身份

- `ScriptSourceMonitor` 捕获 ProjectContext、快照和取消标志等值，不捕获 Scene、GameObject、EditorLayer 或组件指针。
- 当前采用单个后台轮询任务，完成后间隔约 1 秒再次检查。获得窗口焦点和首次点击 Play 会强制异步补查。**不是 OS FileSystemWatcher 实现**。遍历和 SHA-256 在后台，不在 ImGui 每帧读盘，也不调用 Registry 全量扫描。
- `ScriptSourceState` 收集 `.cs` 和已有 `.meta` 身份，使用完整内容 SHA-256，可检测同尺寸、同时间戳修改。临时保存文件不作为 `.cs` 收集。
- 文件移动使用随文件移动的 UUID，或 Windows 同卷 File ID 关联；不按文件名或相似内容猜测。跨卷且未带 `.meta` 的移动无法可靠视作原资产移动，应连同 `.meta` 移动。
- 检测结果只提交 Created/Modified/Deleted/Moved/MetaDeleted 增量事件。缺失元数据不会被检测器重新生成 UUID。
- 项目切换使监控 Scope 失效，取消旧工作；旧项目结果不能提交到新项目。关闭时工作只持有值和取消标志，不访问已销毁的窗口或脚本宿主。

## 编译、验证与发布

- Editor 编译到 `Library/ScriptAssemblies/Generations/<generation>-<token>/`。C# 编译器继续使用现有临时输出与目录事务发布；不覆盖当前 Play 正在加载的 DLL。
- 验证 Manifest 格式、Project/Generation、Script API 版本、完整源码集合、路径/UUID、源码 SHA-256、DLL/PDB/ScriptCore SHA-256。
- 继续使用已有 Script API/NativeManaged ABI 版本 5，没有新增运行时 API 或改变 ABI。
- 新请求携带上一份 Manifest 路径，继续复用已有属性保留/迁移信息。类型身份不依赖文件名。
- 源码再次变更时旧任务取消/过期，旧结果不能更新可用程序集快照或 Registry；检测器安排最新版本。失败保留旧快照并标记 latest_failed，但旧快照不能作为当前源码进入 Play。
- ScriptAssembly 仍以 `script-assembly:<ProjectUuid>` 注册，仅增量更新它在 Library 内的路径索引；不更改 Scene、模型 Artifact 或资源文件格式。
- Generation 目录目前作为 Library 中的可重建编译缓存保留；**未实现自动磁盘配额/旧版本清理策略**，不应在运行时手动删除已加载版本。

## Edit、Play 和反馈

- Edit：发布成功后 Inspector 通过 Project/编译 Generation 刷新类型与属性元数据，不清除场景绑定，不进入 Scene Undo。
- Play/Pause：后台可编译，成功后只保留待应用结果，底部状态区显示“编译完成，停止后应用”。当前会话继续使用它启动时的程序集快照。Stop 后才发布新快照；下一次 Play 通过已有宿主同步/卸载机制加载它。
- 编译失败显示 Console 摘要和 Inspector 文件/行列诊断。修复保存后自动恢复，不要求重新挂载。
- 工具栏显示检测、等待编译、编译、发布、等待 Stop、完成或失败；Background Tasks 也可查看状态。没有可靠进度百分比的阶段标记为不定进度，不用假百分比。
- 点击 Play 先请求后台源码/输出一致性核对，提示检查完成后再次点击；不自动排队启动。源码、焦点、项目或编译版本变化会使检查失效。编译/资产事件未完成、校验未通过或最新编译失败均阻止进入，不能静默使用旧 DLL。
- 轮询、检测和验证不修改 Scene Modified、Undo 历史或磁盘 Scene。

## 验证记录

SenTwinEditor Debug 构建成功。选定 CTest **10/10** 通过（含 ManagedRuntime fixture）：Managed、NativeManaged ABI、Play Enter Preflight、ProjectAssetEventQueue、ScriptSourceMonitor、ScriptCompilationService、真实 ScriptCompileJob 集成、ComponentPropertyRegistry、CSharpScriptRuntime。

新增覆盖：Unicode/空格路径、同时间戳/同尺寸修改、原子保存、原地文件改名（File ID）、带 meta 的目录改名、缺失 meta、删除、焦点/Play 强制补查、无变化不重编译、Project Scope 过期、重复保存防抖、编译中更新取消、Play 中延迟发布、Stop 应用、事件提交期间不编译、源/DLL 不一致与损坏、真实隔离目录编译及失败不覆盖旧 DLL。

真实 Editor 使用独立项目 `build/script-auto-refresh-20261016`，预置已绑定的 RefreshProbe；**外部保存由文件编辑工具模拟，并非操作 VS/Rider 的保存按钮**。观察实际 Editor 界面并通过其 Play/Stop 按钮验证：

| 检查 | 实际结果 |
| --- | --- |
| 初次运行 | 10:10:28 输出 `AAA_AUTO_REFRESH` |
| 外部保存，未手动 Refresh | 10:10:45 排队、10:10:46 自动编译完成；10:11:13 输出 `BBB_AUTO_REFRESH` |
| Play 中修改 | 10:11:27 显示等待 Stop；10:11:45 Stop 后发布；10:12:03 新会话才输出 `CCC_AFTER_STOP` |
| 语法错误 | 10:12:17 CS1002；Inspector 显示路径/行列，10:12:34 点击 Play 被拒绝 |
| 修复保存 | 10:12:37 自动成功；10:13:33 输出 `RECOVERED_AUTO_REFRESH`，无需重新挂载 |
| 绑定与历史 | 同一对象 ID、AssetUuid、ScriptTypeId 保持；日志 Undo/Redo 均为 0，Scene 标题未变脏，没有保存测试 Scene |

记录日志：`build/script-auto-refresh-20261016/Logs/SenTwinEditor-20261016-101008.log`。
原 `build/script-workflow-smoke-20261015/Assets/Scripts/UIMananger.cs` 未修改，SHA-256 仍为 `DA4EC22BADF0839350C4745143769453EC89CC17C0B007702DB2AEB379704FB3`。

未真实人工验证：VS/Rider 保存按钮和长时间高频保存、项目切换 UI、中文项目路径的完整 Editor UI 流程、全套新建/删除/移动 UI、带非空脚本属性的迁移 UI。以上由部分自动测试覆盖，不等于完整 UI 验收。本轮创建与挂载使用预置数据，没有重做创建菜单/拖拽挂载验收。

初次测试窗口安全关闭并有 GPU/项目 Shutdown 日志。最终窗口关闭时检测到用户输入，停止继续控制；最终版本窗口关闭由用户接管，未宣称本轮全部 Shutdown UI 检查完成。

## 用户验收

1. 用自己的 IDE 保存 `UIMananger.cs`，返回 Editor，观察底部统一的 C# 检测/编译状态区。顶部工具栏不再堆放编译状态文字。
2. 首次点击 Play 如提示校验，检查完成后再次点击；确认 Console 输出最新内容。
3. Stop 后更改输出，保存后再运行，确认不需要重新挂载。
4. 制造语法错误，确认 Inspector/Console 有诊断且 Play 被阻止；修复后应自动恢复。
5. Play 中保存，确认提示“停止后应用”，Stop 后下一次运行才使用新代码。

不支持：运行中热替换程序集、新 IDE 集成、自动类重构或自动排队 Play。

## 编译反馈 UI

底部左侧显示检测、排队、编译、验证/发布、停止后应用、失败和手动重试 Play 状态；忙碌指示不伪造百分比。点击状态查看耗时、诊断数量和阻止 Play 的原因。错误入口聚焦 Console 并展开 C# 编译诊断；可打开首条错误源码，Console 内也可分别打开每条诊断的文件。行/列显示在诊断中，源码使用系统文件关联打开，不承诺外部 IDE 自动定位到指定行。底部空间从 Dock 工作区明确扣除，避免被面板遮住。

不会自动排队启动 Play；等待检查或编译后必须由用户再次点击运行。此 UI 改动不修改程序集发布、Scene 或 Undo 规则。

本轮反馈 UI 验证：SenTwinEditor Debug 构建成功，相关 CTest 9/9 通过（含 ManagedRuntime fixture）。在独立测试项目的真实窗口确认底部状态可见、顶部文字移除、首次 Play 检查完成后仍未运行、错误计数按钮聚焦 Console 并展开 CS1002 诊断、源码按钮通过系统关联打开 VS Code 的 RefreshProbe.cs、修复后自动恢复成功状态。错误由文件工具临时制造，源文件已恢复，未保存测试 Scene。日志为 `build/script-auto-refresh-20261016/Logs/SenTwinEditor-20261016-104052.log`。多 DPI、不同外部 IDE 行号跳转不属于本轮已验收范围。

# Physics 前基线检查（2026-10-02）

本次只检查现有 Editor、Input、Runtime Behavior、C#、Scene 和 Component；未开始 Physics，实现代码未作功能修改。

## 工作区与构建

- 检查开始时 `git status --short` 为空；最近提交为 `4750c2b feat(scripting): 接入 C# 脚本运行时与 Input Action 系统`。先前提到的大量未提交修改在本次检查开始时并不存在。
- `cmake --build build-codex-vs --config Debug --target SenTwinEditor --parallel 4`：通过，生成 `build-codex-vs/Debug/SenTwinEditor.exe`。
- `build-codex`、`build-codex-vs` 共 2396 个生成文件此前被 Git 跟踪。本次将两目录加入 `.gitignore`，并仅从 Git 索引移除；本地文件保留。索引移除已暂存，尚未提交。

## 自动测试

相关测试命令：

```text
ctest --test-dir build-codex-vs -C Debug --output-on-failure -R "(Input|RuntimeBehavior|CSharp|Script|Scene|Component|GameObject|Transform|PlayMode|PlayEnter|Managed|DotNet|NativeManaged|EditorCommand|Prefab|CandidateScene)" --parallel 1
```

结果：46/46 通过。首次用 `--parallel 4` 运行时，`SenTwinManagedTests` 和 `SenTwinManagedRuntimeFixture` 同时写入共享的 .NET `obj/Debug` 输出，触发 CS2012 文件占用；另 3 项因 Fixture 失败未运行。串行重跑后全部通过。当前测试配置尚不能保证这些 Managed 测试安全并行，这属于已知测试基础设施问题，不能当作功能测试失败或并行测试通过。

## 编辑器手动检查

从 Debug 可执行文件打开 `C#Demo` 项目，在未命名临时场景创建 Cube 并添加内置 Mover。实际点击 Play、Pause、Step、Stop：可进入运行态，Pause 控件显示暂停状态，点击 Step 后仍处于暂停状态，Stop 后 Inspector 恢复编辑且 Cube Transform 显示初始值。退出时选择“不保存”，未写入临时 Scene。

Gameplay 按键和 Scene View 输入隔离：**未完成可靠手动验证**。自动按键注入遇到中文输入法文字组合，无法从截图确认按键是否按预期被 Game View 接收；画面大小变化也不能单独证明 Gameplay Action 的传递或隔离。需用真实键盘、英文输入法和可观察的 Input Action 测试场景复核。

## 已知问题与下一步门槛

1. Managed CTest 并行运行时共享 `obj/Debug` 输出会争用；基线采用串行运行。
2. Gameplay Input / Scene View 隔离的真实 UI 手动验收仍待完成。Physics 前应完成该项，且确认没有新失败。
3. 本次没有更改模型加载、VulkanRenderer、Chunk、LOD、Meshlet、Hi-Z 或 Asset Preview。

建议分开提交：先提交生成目录 Git 索引清理及 `.gitignore`；功能代码如有后续变更，再按 Input/C# 与 Physics 各自独立提交。不要把生成文件删除误读为本地构建文件被删除。

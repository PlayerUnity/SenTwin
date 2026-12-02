# SenTwin 场景切换示例

集中手验请启动正式包。`SceneSwitch.project` 是可审阅的隔离示例源码，不以 Editor Play 作为切换验收入口。
A 使用青色标题/材质、青色环境及相机 A，B 使用琥珀色标题/材质、琥珀色环境及相机 B。
左侧立方体复用 Shared 材质和 Cube Mesh，右侧分别使用 Cyan/Amber 独立材质。
右侧刚体分别从高度 3/4 下落到共用地面，底部显示实际物理 Y；返回 A 会重新初始化其物理。
所有按钮和流程均由本项目的 `Assets/Scripts/SceneSwitchPage.cs` 实现。

- Switch：按包内稳定 Scene UUID 请求另一个场景。
- Request unpublished UUID：在当前场景显示 `InvalidTarget`；准备忙时显示 `Busy`。
- Test request + cancel：空闲时在一次按钮回调内发起并取消，留在当前场景；有进行中请求时按钮改为 Cancel before commit。
- Request current Scene：显示 `NoChange`。

状态显示实际 `Queued/Reading/Validating/AwaitingCommit` 等阶段，没有百分比或人为加载延迟。
小场景可能很快完成，普通切换的取消机会取决于真实准备和帧边界时机；空闲时使用 Test request + cancel 可重复验证取消，不需要人为延时。提交成功后旧实例不接收完成回调；
新场景从自己的 Awake/Enable/Start 进入，查询得到真实活动 UUID。Committed 不代表最高质量资源全部驻留。

Editor Play 尚不支持切换，会返回 `NotSupported`，不会改写作者 Scene。
本示例需要 ABI/API 9；正式包必须使用同一版 SenTwinPlayer、ScriptCore、ScriptHost 和重新编译的项目程序集。

在已配置的 Windows 开发环境执行：

```powershell
./tools/PrepareSceneSwitchDemo.ps1
```

该工具只复制示例到独立构建目录，生成两份小型 HDR 并复用现有环境预计算/序列化和原依赖元数据，
再调用现有项目脚本编译器和正式 `PlayerBuildService`，
再隐藏隔离作者副本、移动发布包，自动验证真实 C# Runtime UI 的 A→B→A。
故障注入运行在独立包副本，交付包另做只读路径/内容/时间戳验证。
源项目不生成 Library、不改写 Scene。成功后输出可运行的 `SenTwinPlayer.exe` 路径，
并记录于 `build/sentwin/scene-switch-demo-latest.txt`。发布目录已有时不会覆盖。

最终验收准备入口：

```powershell
./tools/PrepareSceneSwitchAcceptance.ps1
```

它另外发布健康 `NormalPlayer` 和专用 `FaultPlayer`，把两份作者工程及 Library 放到 `AuthorsOffline`。
健康包用于一次集中用户手验；故障包只用于提交后异常的自动窗口验证，不能当作交付包使用。
路径记录于 `build/sentwin/scene-final-acceptance-latest.txt`。开发缓存不需要清理，源示例不生成 Library。
只发布健康手验包可加 `-NormalOnly`；空间不足时可用 `-OutputParent <已有目录>`，每次仍生成独立子目录。
发布后可用 `tools/MeasureSceneSwitchPlayer.ps1 -AcceptanceRoot <生成目录> -NormalSmokeSeconds 8`
在包外启动并正常关闭健康包，检查首次呈现、Validation 和运行前后文件指纹；这不代替用户点按钮。

开发用的独立窗口自动验收另用 `-ScriptedProbeOnly` 发布到新目录，随后以
`tools/MeasureSceneSwitchPlayer.ps1 -ScriptedProbe -AcceptanceRoot <生成目录>` 运行。
它从 C# Update 驱动真实 Player，不注入鼠标，也不会把探针放入供用户手验的 NormalPlayer。

自动回归、独立进程窗口结果、诊断口径和**唯一一份集中用户手验步骤**见
[最终验收记录](../../docs/runtime-scene-switch-acceptance.md)。用户手验在收到反馈之前保持“待验”。
当前不支持叠加场景、常驻对象、转场动画或 Editor Play 内切换。

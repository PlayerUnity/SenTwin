# 模型显示后完整帧诊断

2026-11-16：[CPU/任务采集扩展](cpu-diagnostics-capture.md)复用本文原Scope权威，增加包含时间、有界只读快照与按需JSON导出。
当前代码日志窗口为1024样本；下文256及早期实测为历史记录。新历史HostSpan/Interval与旧报告成本carry口径明确分开。

2026-10-31：新增缓存/纹理/Preview 维护访问计数、独占阶段和 Registry 同步启动插桩；
准确计数口径、显式详细扫描与最终 17 项回归见 [删除后维护基线](model-resource-maintenance-baseline.md)。以下实测保留历史时点。

## 开关与输出

本步仅增加计时和计数，不修改资源维护、可见性、LOD、批次、Bounds 或上传算法。
默认关闭。PowerShell 启动示例：

```powershell
$env:SENTWIN_FRAME_DIAGNOSTICS = '1'
& 'E:\Dev\SenTwin\build\Debug\SenTwinEditor.exe' --project 'D:\pro\Demo\Demo.project'
Remove-Item Env:SENTWIN_FRAME_DIAGNOSTICS
```

启动时读取开关；关闭诊断时各 Scope 不读取时钟、不生成字符串或报告。
该开关是开发诊断，不写入 Scene、ProjectSettings 或 Undo。开启诊断有测量开销，
不能把 Debug 加计时的结果当作 Release 性能目标。

Trace 中每 5 秒输出 `FRAME_PROFILE`、`FRAME_STAGE` 和 `FRAME_COUNTER`。
不使用用户 Console。每个 Context 保存最近最多 256 帧的固定环形采样；
P50/P95 为最近样本的 nearest-rank 分位数，Max 也是最近样本最大值。
Frames 和计数器覆盖本报告时间窗全部帧，RollingSamples 为分位数样本量。
样本少于 20 时 P95 仅供定位，不能作稳定统计结论。

Context = Views 位 + ViewProjectionChanged 位 4 + ModelReferenced 位 8。
Views：0 隐藏、1 Scene、2 Game、3 双视口。相机矩阵/投影改变含 Resize，不能
自动等同于用户手动移动；ModelReferenced 也不保证模型已加载完。
只将 `ModelReadyFrames == Frames` 且实测已显示的窗口用于稳定模型分析。
场景内容、窗口尺寸、相机操作仍需要测试记录证明，Context 本身不能证明。

## 时间口径

宿主帧覆盖 BeginInputFrame、窗口事件处理、Renderer、EndInputFrame。
计时使用嵌套扣除：子阶段从父阶段中减去，同一帧的阶段和残差组成 Total。
不能把各阶段的 P95 相加得到 Total P95；必须比较原始同帧或 Total 列。

阶段覆盖 Events、CPU Fence/Acquire 等待、资源回收、纹理维护、Asset 提交、
上传维护、Chunk Demand/LOD、Scene 更新、Transform/Bounds、Scene 提取、
Editor UI、资源引用（含 InFlight）、Command Record、阴影准备/记录、可见性、
批次准备、实例计算/复制、Submit/Present、Renderer Tail 和未归属时间。
CommandRecordExclusive 不包含已单列的子阶段；SceneUpdate 同理。
BatchPreparation 包含分组时的部分动态检查，InstanceUpdate 单列实际实例矩阵
计算及实例缓冲复制，并非原有重叠统计的直接替代。

GpuWaitCPU/SubmitPresentCPU 是主线程墙钟等待/调用耗时，**不是 GPU 执行时间**。
上传函数内部等待归入上传维护。未加子计时的 Renderer 工作显示为 Tail 或
CommandRecordExclusive，其他宿主操作显示为 Unattributed；不能隐去这些时间。
报告自身格式化/日志写入发生在帧计时结束后，不计入本次样本。

缓存计数包括 Scene 提取 Hit/Rebuild、可见性 Hit/Miss、需求 Hit/Miss、
批次 Hit/Miss、实例复用/更新次数；双视口可以每帧各产生一次。

## 实测步骤

1. 打开保存了 sx1 的场景，等待完整模型显示和后台任务稳定。
2. 保持模型与相机静止 30 秒，记录视口尺寸、可见面板及时间区间。
3. 连续移动相机 30 秒，不修改模型，记录区间。
4. 分别测试 Scene/Game 同时显示和仅 Scene 显示，各保持 30 秒。
5. 从 Hierarchy 删除实例（不删除 Project 资产），区分清理期间和清理完成后，
   再采集 30 秒。删除需要用户确认；不保存测试改动，Undo 恢复。
6. 按 Total 和每阶段 P50/P95/Max 排序，标记混合加载/Resize窗口，不能将
   101 ms 引用维护或某一阶段的累计值直接当作完整约 900 ms 的根因。

自动测试只验证统计、限频、嵌套扣除、开关和热路径分配，不证明 sx1 的性能。
实际执行范围与结果以 editor-progress 的本次记录为准。

## 2026-10-14 实际 sx1 记录

使用 Debug Editor、RTX 3060 Laptop GPU，VK_LAYER_KHRONOS_validation 开启。
真实加载 Demo 的 `Assets/scenes/New Scene.scene`，确认 sx1 为 Render Ready，
Scene 完整取景显示模型，Game 显示同一场景的近距离部分。
日志：`D:/pro/Demo/Logs/SenTwinEditor-20261014-102900.log`。
旧 LargeModelPerformanceBaseline 的 scene 标签仍是固定的 performance-baseline.scene，
本次实际打开文件以启动 Scene 日志及窗口为准，不用该旧标签判断测试内容。

静止双视口 10:31:48 报告窗口（5 个真实帧，短窗口 P95 等于最大值；不代表
稳定的长时间 P95）。窗口内 ModelReadyFrames=5，模型未修改。

| 独占阶段 | P50 ms | P95 ms | Max ms |
| --- | ---: | ---: | ---: |
| 完整宿主帧 | 1129.991 | 1155.413 | 1155.413 |
| Chunk Demand/LOD | 478.498 | 486.937 | 486.937 |
| 资源引用（含 InFlight） | 258.452 | 270.559 | 270.559 |
| Command Record 其余工作 | 251.984 | 259.299 | 259.299 |
| 可见性 | 77.242 | 80.329 | 80.329 |
| Renderer Tail | 39.078 | 43.772 | 43.772 |
| 批次准备 | 10.764 | 11.372 | 11.372 |
| Editor UI | 6.684 | 7.310 | 7.310 |
| Transform/Bounds | 3.374 | 3.661 | 3.661 |
| 阴影准备与记录 | 2.450 | 2.743 | 2.743 |
| Submit/Present CPU | 0.880 | 0.971 | 0.971 |
| 资源回收 | 0.732 | 0.831 | 0.831 |
| 上传维护（不含 Demand） | 0.321 | 0.396 | 0.396 |
| 事件处理 | 0.254 | 0.318 | 0.318 |
| 纹理维护 | 0.157 | 0.163 | 0.163 |
| Scene 更新（不含子阶段） | 0.123 | 0.136 | 0.136 |
| CPU Fence/Acquire 等待 | 0.104 | 0.112 | 0.112 |
| Asset 提交 | 0.007 | 0.008 | 0.008 |
| Scene 数据提取 | 0.006 | 0.007 | 0.007 |
| 实例计算与复制 | 0.000 | 0.000 | 0.000 |
| 未归属 | 0.005 | 0.006 | 0.006 |

同一窗口缓存计数：Extract Hit=70/Rebuild=0；Visibility Hit=10/Miss=0；
Demand Hit=5/Miss=0；Batch Hit=10/Miss=0；Instance Reuse=10/Update=0。
因此不能把静止卡顿解释为“每帧全部缓存 Miss”或“全部 Bounds 重算”。

源码对应的后续定位顺序（本步未改算法）：

1. VulkanVisibilitySystem::update 即使候选缓存命中，仍复制历史/候选，排序、
   构造预算、检查 Chunk Range 和应用 residency；约 478 ms 是整段，不是
   某一个检查函数已被证明单独耗时 478 ms。
2. Instance/Pending/InFlight 仍构造资源 Key 集合；set_owner 的相等快速返回
   之前已完成 std::set 去重；引用计时包含 InFlight，不等于旧 101 ms 指标。
3. Command Record 剩余约 252 ms 包含模型 execute 后续间接绘制准备/校验、
   命令记录及其他 Pass；不能把整段归给某一 VkCmd 或认定为 GPU 执行时间。
4. 可见性缓存命中之前仍构造完整 key，遍历节点、Chunk、材质及 UV 状态。
5. Tail 约 39 ms 尚须继续拆分，不能当作已经精确归到函数的开销。

其他实际对照：

- Frame All 取景动画产生移动矩阵帧，10:30:51 的 3 帧 P50=1503.179 ms、
  P95/Max=2123.812 ms。仅是取景动画短样本，不代替连续手动导航回归。
- 10:36:24 经用户确认删除 sx1 场景实例；删除事件所在帧约 2063 ms。
  分帧清理于 10:37:03 完成，释放 Chunk GPU 字节 254,968,114。
  清理完成后的 10:37:45 窗口 256 样本 P50=13.033 ms、P95=14.841 ms、
  Max=16.561 ms；仍有 Camera/Light，没有模型，不是完全删除整个 Scene。
- 10:38:08 Undo 成功，原 GameObjectId 保持，未保存测试修改。
  Game 折叠后 Views=1；加载中数据不能作为单视口模型已显示的性能结果。
- Undo 的 GPU Chunk 恢复直到 10:44:03 才重新发布实例，恢复仍慢，不属于本步
  已修复功能。10:45:02 单 Scene 就绪窗口 5 帧 P50=1129.625 ms，P95/Max=
  1146.749 ms。Demand=497.329 ms、引用=260.930 ms、Command Record 剩余=
  255.624 ms、Visibility=40.982 ms；Extract Rebuild/Visibility Miss/Batch Miss
  均为 0，Instance Update=0。折叠后 Scene 变宽，因此不是等尺寸严格 A/B。
- 连续自由导航未完成稳定统计，仅实测取景动画；不宣称鼠标导航已验收。

# Nexus 大模型性能测试基线

## 目的

本基线用于比较同一模型、同一场景、同一相机和同一 Scene View
分辨率下的 Debug/Release 性能。基线模式只固定测试条件并采集指标，
不改变 Artifact 加载、缓存、GPU 上传、Chunk、LOD、Meshlet 或绘制策略。

## 固定条件

- Scene：`assets/scenes/performance-baseline.nscene`
- Scene View：1280 × 720
- 编辑器相机位置：`(0, 2, 8)`
- 相机 Yaw：`0`
- 相机 Pitch：`-0.15` 弧度
- 测试过程中相机输入关闭
- 每个配置使用相同模型 Artifact 和 Scene 文件

测试模型应放置在世界原点附近，并确保从固定相机可以看到。先在 Debug
编辑器中建立测试场景，只保留待测模型、固定灯光和相机，然后保存为
`build/Debug/assets/scenes/performance-baseline.nscene`。Debug 和 Release
都从 `build/Debug` 作为工作目录运行，以共享完全相同的 assets、Library
和 Scene，不能分别使用两套运行目录。

## 运行方法

Debug：

```powershell
cmake --build build --config Debug --target NexusEditor
Push-Location .\build\Debug
$env:NEXUS_PERF_BASELINE = "1"
.\NexusEditor.exe
Pop-Location
```

Release：

```powershell
cmake --build build --config Release --target NexusEditor
Push-Location .\build\Debug
$env:NEXUS_PERF_BASELINE = "1"
..\Release\NexusEditor.exe
Pop-Location
```

测试完成后可清除当前 PowerShell 会话中的开关：

```powershell
Remove-Item Env:NEXUS_PERF_BASELINE
```

临时验证其他固定 Scene 时可设置
`NEXUS_PERF_SCENE=assets/scenes/xxx.nscene`；正式对比应始终使用默认的
`performance-baseline.nscene`。

## 冷启动与缓存启动

每个配置至少执行三次，分别记录：

1. 冷进程启动：关闭编辑器后重新启动，不删除 Artifact。
2. 缓存命中：在同一次编辑器进程中再次创建同一模型实例。
3. 重复启动：重新启动编辑器，评估操作系统文件缓存影响。

不要使用 `Clean Unused Artifacts` 制造冷启动。该命令会删除磁盘产物，
不属于 CPU/GPU 内存缓存测试。

## 日志格式

基线日志使用单行 JSON，前缀固定为：

```text
NEXUS_PERF_JSON
```

配置记录的 `event` 为 `PerformanceBaselineConfig`，结果记录的 `event`
为 `LargeModelPerformanceBaseline`。结果包含：

- Artifact 文件读取与 Metadata 解析时间
- Model、Mesh、Chunk、LOD、Meshlet 反序列化时间
- Bounds 与 Model Instance 构建时间
- GPU Buffer 分配、Staging Copy、Command Record、Queue Submit 和等待时间
- GPU 上传与端到端首帧时间
- CPU/GPU Resident Bytes
- Buffer、Allocation、Queue Submit 和复制字节数
- Scene View Draw Call
- 可见 Chunk、总 Chunk、LOD 和 Meshlet 数量
- Model UUID、Artifact 路径、构建配置和缓存命中状态

可用以下命令从日志中筛选记录：

```powershell
Get-ChildItem -Recurse -Filter *.log |
    Select-String "NEXUS_PERF_JSON"
```

## 结果记录模板

| 配置 | Cache Hit | CPU Load ms | GPU Upload ms | First Frame ms | CPU Resident MB | GPU Resident MB | Buffer | Allocation | Submit | Draw Call | Visible/Total Chunk |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Debug |  |  |  |  |  |  |  |  |  |  |  |
| Release |  |  |  |  |  |  |  |  |  |  |  |

比较数据时必须同时保留 `modelUuid`、`artifactPath`、Scene 文件哈希、
显卡驱动版本和 Nexus Git 提交号，避免将不同输入误认为性能变化。

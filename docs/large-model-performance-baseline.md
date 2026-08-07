# Nexus 大模型性能基线

## 固定测试条件

- Scene：`assets/scenes/performance-baseline.nscene`
- 模型：`LXJ2` 与 `TW_5_RX_0_00m`
- Scene View：1280 × 720
- 编辑器相机位置：`(0, 2, 8)`
- Camera Yaw：`0`
- Camera Pitch：`-0.15` 弧度
- 基线运行期间关闭编辑器相机输入
- Debug 和 Release 使用同一份 Scene、assets 和 Library

正式基线Scene同时包含两个模型、固定主相机和固定方向光。模型源文件和
Artifact属于本地测试数据，不提交到Git；Scene中的ModelRef保持稳定。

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

完成后可执行：

```powershell
Remove-Item Env:NEXUS_PERF_BASELINE
```

## 输出指标

日志使用单行JSON，固定前缀为`NEXUS_PERF_JSON`。

`ModelComplexityBaseline`记录：

- Node、Mesh、Material、Chunk、LOD和Meshlet数量
- Vertex、Index、Triangle数量
- Artifact文件数量和实际文件打开次数
- 平均每个Mesh的三角形数
- 是否属于高碎片模型

当Mesh超过500或Node超过2000时，输出`High Fragmentation Model`警告。

`LargeModelPerformanceBaseline`记录：

- Artifact FileRead、Deserialize和CPU Load
- GPU上传、提交、等待及复制量
- 首次完整轮廓和完整LOD完成时间
- CPU/GPU Resident Bytes
- Draw Call与可见Chunk
- 两个模型全部完整加载后的5秒稳定FPS、帧时间和平均Draw Call

稳定性能字段的`stableSampleScope`为`combined-baseline-scene`，表示LXJ2与TW
同时显示时的整场景数据，不应解释为单个模型的独立帧率。

筛选结果：

```powershell
Get-ChildItem logs -Recurse -Filter *.log |
    Select-String "NEXUS_PERF_JSON|High Fragmentation Model"
```

## 对比要求

每次对比必须记录构建配置、模型UUID、Artifact路径、Scene、分辨率和相机配置。
建议分别执行一次冷进程启动和一次操作系统文件缓存启动。不要使用
`Clean Unused Artifacts`模拟冷启动，因为该功能会删除磁盘Artifact。

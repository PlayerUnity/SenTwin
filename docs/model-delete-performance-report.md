# Nexus Model 删除性能对比报告

## 测试状态

删除性能结构化日志已经接入。数值对比必须使用同一台设备上的固定
50 万面、100 万面模型分别运行“优化前”和“优化后”版本，不能用不同
模型或 Debug/Release 混合结果代替。仓库当前没有可识别的优化前固定模型
日志，因此下表保留为实测填写项，不虚构基线数据。

## 固定测试条件

- 构建配置：Release（Debug 只用于功能验证）
- Scene View 分辨率、相机 Transform、模型 Transform 保持一致
- 每个模型冷启动编辑器后测试 3 次，报告中位数
- 点击 Project 删除确认后，不操作相机和其他面板
- 等待 `MODEL_DELETE_PERF_JSON` 输出后结束该轮测试
- 优化前、优化后必须使用相同模型源文件、Scene 和硬件

## 指标定义

| 指标 | 定义 |
|---|---|
| DeleteClickToRuntimeDetach | 点击确认删除到 Scene 开始移除运行时实例 |
| RuntimeDetachToSceneClean | Scene 移除实例、GameObject 和渲染提取引用的主线程耗时 |
| FileDeleteJobMs | 后台移动/删除源文件、Meta、依赖目录及 Artifact 的耗时 |
| RegistryCommitMs | 持久化 Registry 增量删除并保存的耗时 |
| CleanupQueuedBytes | RuntimeDetach 后进入延迟释放队列的 GPU Chunk 字节数 |
| GpuResourceReleasedPerFrame | 每帧实际释放的 GPU/CPU 资源数量与字节数 |
| ChunkCandidateAfterDelete | 删除后该帧 Chunk Candidate 数；删除最后实例时应为 0 |
| FrameTimeDuringDelete | RuntimeDetach 到 Chunk Candidate/延迟 Chunk 清理稳定期间的平均与最大帧时间 |
| FrameTimeAfterDelete | 清理稳定后连续 120 帧的平均与最大帧时间 |

## 50 万面模型

| 指标 | 优化前 | 优化后 | 变化 |
|---|---:|---:|---:|
| UI 最大卡顿时间（ms） | 待采集 | 待采集 | 待计算 |
| Scene FPS（删除期间） | 待采集 | 待采集 | 待计算 |
| Scene FPS（删除后） | 待采集 | 待采集 | 待计算 |
| DeleteClickToRuntimeDetach（ms） | 待采集 | 待采集 | 待计算 |
| RuntimeDetachToSceneClean（ms） | 待采集 | 待采集 | 待计算 |
| FileDeleteJobMs（ms） | 待采集 | 待采集 | 待计算 |
| RegistryCommitMs（ms） | 待采集 | 待采集 | 待计算 |
| CleanupQueuedBytes | 待采集 | 待采集 | 待计算 |
| ChunkCandidateAfterDelete | 待采集 | 待采集 | 应为 0 |

## 100 万面模型

| 指标 | 优化前 | 优化后 | 变化 |
|---|---:|---:|---:|
| UI 最大卡顿时间（ms） | 待采集 | 待采集 | 待计算 |
| Scene FPS（删除期间） | 待采集 | 待采集 | 待计算 |
| Scene FPS（删除后） | 待采集 | 待采集 | 待计算 |
| DeleteClickToRuntimeDetach（ms） | 待采集 | 待采集 | 待计算 |
| RuntimeDetachToSceneClean（ms） | 待采集 | 待采集 | 待计算 |
| FileDeleteJobMs（ms） | 待采集 | 待采集 | 待计算 |
| RegistryCommitMs（ms） | 待采集 | 待采集 | 待计算 |
| CleanupQueuedBytes | 待采集 | 待采集 | 待计算 |
| ChunkCandidateAfterDelete | 待采集 | 待采集 | 应为 0 |

## 日志提取

完整日志位于 `logs/`。每次测试后可使用：

```powershell
Get-ChildItem logs -Filter *.log |
    Select-String "MODEL_DELETE_PERF|MODEL_DELETE_PERF_JSON"
```

关键输出：

- `MODEL_DELETE_PERF DeleteClickToRuntimeDetach=...`
- `MODEL_DELETE_PERF GpuResourceReleasedPerFrame: ...`
- `MODEL_DELETE_PERF phase=RuntimeClean ...`
- `MODEL_DELETE_PERF_JSON {...}`

`MODEL_DELETE_PERF_JSON` 是一轮测试的最终结构化结果，可用于生成 CSV 或
填写以上对比表。Trace 级逐帧释放记录只写入文件日志，不增加控制台刷屏。

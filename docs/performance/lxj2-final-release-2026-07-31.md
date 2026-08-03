# LXJ2 大模型最终性能复测

日期：2026-07-31

## 固定条件

- 构建：Release
- GPU：NVIDIA GeForce RTX 3060 Laptop GPU
- Vulkan：1.4.341
- Scene：`assets/scenes/performance-baseline.nscene`
- Scene View：1280 × 720
- 编辑器相机位置：`(0, 2, 8)`
- Yaw：`0`
- Pitch：`-0.15`
- 模型：LXJ2
- Model UUID：`f2a61c97-fa70-557a-8883-9e10874d3fd0`
- Mesh：11
- Chunk：69
- LOD：222
- Meshlet：42,643

## 加载结果

| 指标 | Release 结果 |
|---|---:|
| Artifact File Open | 11 |
| Artifact Read Call | 11 |
| Artifact Read Bytes | 205.78 MiB |
| Artifact File Read | 469.36 ms |
| Deserialize | 30.54 ms |
| CPU Load Total | 1,403.88 ms |
| GPU Upload Bytes | 130.07 MiB |
| GPU Upload | 795.61 ms |
| First Complete Outline | 797.12 ms |
| Full LOD Ready / First Frame | 1,141.29 ms |
| Queue Submit | 26 |
| Copy To Upload Ratio | 1.239 |

## 稳态渲染结果

| 指标 | Release 结果 |
|---|---:|
| FPS | 174.60 |
| Frame Time | 5.728 ms |
| Vulkan Draw Call | 70 / frame |
| Meshlet Indirect Draw | 69 / frame |
| Primitive Draw | 1 / frame |
| Fallback Draw | 0 |
| Visible Chunk | 69 / 69 |
| DrawBatch Cache Hit | 100% |
| DrawBatch Build | 0.012–0.014 ms |
| CPU Visibility | 约 1.14–1.30 ms |
| Hi-Z Total Cost | 约 1.70–1.84 ms |
| Hi-Z Occlusion Ratio | 7.6% |

## 内存结果

| 指标 | Release 结果 |
|---|---:|
| CPU Mesh Resident | 102.52 MiB |
| GPU Mesh Resident | 60.93 MiB |
| GPU Page Used | 161.16 MiB |
| GPU Page Allocated | 224 MiB |
| Staging Resident | 32.00 MiB |
| Buffer Page Count | 4 |

## 结论

- LXJ2 已能在固定 Release 基线下完整显示，69 个 Chunk 全部驻留，没有
  Fallback Draw 或模型误消失。
- 首次完整低 LOD 轮廓为 797.12 ms，达到约 1 秒首显目标。
- 完整 LOD Ready 为 1.14 秒，较之前约 5.6 秒有明显改善。
- 稳态为约 174.6 FPS，Draw Call 收敛为 70 次/帧。
- Artifact 反序列化仅 30.54 ms；当前 CPU Load 的主要剩余耗时不在 JSON
  解析，而在 Mesh 依赖装载、Range 数据准备和 CPU 资源构建。
- Hi-Z 遮挡率只有 7.6%，但成本约 1.7–1.84 ms。当前固定视角下遮挡收益偏低，
  自适应策略仍应更积极地在低收益场景关闭 Hi-Z。
- 编辑器进入基线 Scene 前仍执行两次 Artifact Registry 全量扫描。3446 个
  Artifact 的扫描明显延长启动时间，应合并重复扫描并优先使用持久化 Registry
  的增量校验路径。

原始日志：
`build/Debug/logs/NexusEditor-20260731-165340.log`

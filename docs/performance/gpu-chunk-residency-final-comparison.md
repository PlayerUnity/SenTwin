# Nexus GPU 分页 Chunk Residency 最终性能验收

## 验收状态

当前状态：**测试条件未齐备，不能形成有效的三方性能结论。**

本报告不会用估算值替代实测值，也不会把不同场景、不同相机或 Debug
数据与 Release 数据直接比较。

## 固定测试条件

| 项目 | 要求 | 当前状态 |
|---|---|---|
| 模型 A | 固定整车模型，保存文件 SHA-256 | 待确认具体文件；`CJLXJ.fbx`、`LXJ.fbx`、`MKL2.fbx` 均可能是候选 |
| 模型 B | `zj.fbx`，保存文件 SHA-256 | 已找到：`C:/Users/HongMilo/Desktop/zj.fbx` |
| Scene | 每个模型一个固定 `.nscene` | 缺少 `assets/scenes/performance-baseline.nscene` |
| 分辨率 | Scene View 1280 × 720，缩放 100% | 已定义，待实测 |
| 相机 | 固定 Transform 和相机路径 | 固定静态相机已定义；动态路径尚未录制 |
| 构建 | 三组均使用 Release | 优化后 Nexus Release 可用 |
| 硬件 | 相同 CPU、GPU、驱动、电源模式 | 待记录；本次 WMI 查询因系统页面文件不足失败 |
| 优化前 Nexus | 独立可执行文件及对应 Artifact | 缺少 |
| 优化后 Nexus | 当前工作区 Release | 可用，HEAD 基线为 `b9f9d31` 加未提交修改 |
| Infernux | 可加载相同模型的 Release Editor | 缺少；当前只有 Hub/Launcher，没有可测编辑器 |

## 正式结果表

下表中的 `—` 表示尚未在统一条件下采集，不表示 0。

| 模型 | 引擎 | 冷启动 ms | 缓存启动 ms | CPU Load ms | GPU Upload ms | 首帧完整轮廓 ms | 首帧 LOD0 ms | 峰值 CPU MB | 峰值 GPU MB | 稳定 Resident MB | Buffer | Allocation | Queue Submit | Draw Call | 平均 FPS | 1% Low FPS | Chunk Reload | 误消失 |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 整车 | Nexus 优化前 | — | — | — | — | — | — | — | — | — | — | — | — | — | — | — | — | — |
| 整车 | Nexus 优化后 | — | — | — | — | — | — | — | — | — | — | — | — | — | — | — | — | — |
| 整车 | Infernux | — | — | — | — | — | — | — | — | — | — | — | — | — | — | — | — | — |
| zj | Nexus 优化前 | — | — | — | — | — | — | — | — | — | — | — | — | — | — | — | — | — |
| zj | Nexus 优化后 | — | — | — | — | — | — | — | — | — | — | — | — | — | — | — | — | — |
| zj | Infernux | — | — | — | — | — | — | — | — | — | — | — | — | — | — | — | — | — |

## 已有历史数据（仅供定位，不纳入正式对比）

这些数据来自之前的人工日志汇总，采集提交、相机、分辨率、冷/热缓存条件和
峰值内存均不完整，因此不能填入上面的最终验收表。

| 指标 | 整车历史值 | zj 历史值 |
|---|---:|---:|
| 顶点 | 770,514 | 930,880 |
| Index | 4,347,252 | 1,065,666 |
| Mesh | 1 | 78 |
| Chunk | 89 | 88 |
| LOD | 356 | 142 |
| Meshlet | 31,510 | 28,216 |
| GPU 数据量 | 约 54 MB | 约 46.7 MB |
| CPU Load | 188.2 s | 21.1 s |
| GPU Upload | 7.07 s | 2.81 s |
| 首帧提交 | 82.6 ms | 28.8 ms |

历史数据已经暴露出整车 CPU Load 严重异常，但在补齐阶段拆分日志前，不能判断
瓶颈属于 Artifact 文件读取、反序列化、Bounds、Chunk/LOD/Meshlet 恢复还是重复加载。

## 正式采集步骤

1. 明确整车源文件，并记录两个 FBX 的 SHA-256。
2. 为整车和 zj 各建立一个只包含目标模型、固定灯光和相机的 `.nscene`。
3. 录制同一条 60 秒相机路径；静止预热 10 秒后再统计。
4. 固定 Windows 电源模式、GPU 驱动、1280 × 720 分辨率和 Release 构建。
5. 每个“模型 × 引擎”组合执行 5 次冷启动和 5 次缓存启动，报告中位数。
6. 冷启动只清理进程内 CPU/GPU Cache，不删除正式 Artifact；需要测首次导入时另列 Import 指标。
7. FPS 使用逐帧 CPU frame time；平均 FPS 使用总帧数/总时间，1% Low 使用最慢 1% 帧的平均帧时间换算。
8. 相机路径结束后保持 10 秒静止，记录稳定 Resident Bytes。
9. 路径中安排一次拉远、拉近、快速旋转和遮挡物移除，统计 Chunk Reload 与误消失。
10. 三组数据必须带模型哈希、Scene 哈希、Git 提交、驱动版本和原始日志路径。

## 判定规则

- 任意误消失次数大于 0：本轮 Chunk/LOD/Hi-Z 验收失败。
- 首帧完整轮廓必须早于首帧 LOD0，且加载期间不能显示破碎局部模型。
- 缓存启动不得重复反序列化或重复上传同一 Mesh。
- 多实例不得线性增加 CPU Asset、GpuMesh、Buffer 或 Allocation 数量。
- 稳定 Resident Bytes 超预算且无卸载行为：Residency 验收失败。
- Queue Submit 应接近每帧批次数，不应接近 Buffer/Chunk 数量。

## 当前可以确认的性能差距

1. Nexus 的历史整车 CPU Load（188.2 s）远高于 zj（21.1 s），说明单大 Mesh
   路径仍可能存在串行恢复或重复数据处理。
2. Nexus 纹理 Artifact 已后台读取，但 Vulkan Image 上传仍使用 Fence 等待路径；
   大纹理场景仍可能产生渲染线程停顿。
3. 当前 FPS 统计尚未形成固定相机路径下的统一 1% Low 结果。
4. Infernux 当前目录没有可运行的同模型 Release Editor，也没有这些指标的结构化
   输出，因此尚不能量化其领先或落后幅度。
5. “优化前 Nexus”需要冻结到独立 worktree 并重新生成与该版本兼容的 Artifact，
   不能直接读取当前新版 `.nmesh` 后得出结论。

## 完成验收仍需补齐

- 确认整车文件名。
- 提供或构建可测的 Infernux Release Editor。
- 确认优化前 Nexus 的目标提交。
- 在 Nexus 和 Infernux 中使用同一相机路径并导出结构化指标。


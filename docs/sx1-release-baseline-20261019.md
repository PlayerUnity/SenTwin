# sx1 工业模型 Release 性能基线

日期：2026-10-19，Windows x64。解锁后已完成四组真实 Release 测量；本轮补齐测量，不实施新优化算法。

## 状态与历史无效运行

| 项目 | 状态 |
| --- | --- |
| 复用/补齐 FrameDiagnostics、CPU 加载与 GPU Timestamp | 已实现 |
| SenTwinEditor Debug / Release 构建 | 已完成，最终构建成功 |
| 相关 CTest | Debug 9/9，Release 3/3；另有 Python 分析器 2 项测试通过 |
| 独立项目 / 用户 Session | 已建立，不改原 Demo |
| Debug 小模型 GPU 检查 | 日志启用 KHRONOS Validation；无 VUID/error，正常关闭；早期同渲染路径已实际看到 AK117 材质画面 |
| sx1 Release 首次导入 | 3 个真实新进程/临时输出均成功，数据见下 |
| Release 正式安装布局 | 已通过现有 CMake Editor component 安装及 layout verify |
| Release 空场景、小模型、sx1 静止、sx1 移动 | 每组 3 个连续 ≥60 秒有效窗口；30 秒预热；无丢样 |
| 真实显示 | 已观察空场景、AK117、sx1 全景与确定路线移动；单 Scene View，模型层级折叠 |
| 稳定查看瓶颈 | 静止以 Residency 为首；移动以 Visibility 候选处理为首，详见下表 |
| 正常关闭 | 四组均正常退出；GPU barrier Result=0，无 error/VUID 日志 |

22:09 的窗口采集显示 Windows 锁屏，不能验证实际可见 Editor。按规则停止 UI 操作并请求解锁；22:10 停止当时采样调度。该测试 Editor 于 22:12:30 正常退出。用户确认解锁后，22:50～23:11 重新测量以下四组，未采用锁屏数据。原项目和用户程序未关闭或改动。

失败/无效运行保留，不伪装成功：

- `Release-empty-20261019-220453`：生成目录 exe 缺少部署的 Editor resources，启动校验失败，未打开项目；该目录可能含采集器复制的前次 Debug trace，已用 invalid-run.json 明确禁止采用。
- `Release-empty-20261019-220844`：正式安装目录能运行，但发生锁屏，已用 invalid-run.json 禁止作为基线；调度停止，资源采集未正常收尾，不补造 resources.json。

## 隔离与条件

- 原模型只读来源：`D:/pro/Demo/Assets/models/sx1.fbx`；测量使用复制件。
- 独立项目：[Measurement.project](/E:/Dev/SenTwin/build/model-measurement-20261019/Measurement.project)，ProjectUuid `8d660cb1-89d7-4cef-b345-8ed6c4d7d4e5`。
- 独立用户数据：`build/model-measurement-20261019-userdata`，在 ProjectRoot 之外。
- sx1：UUID `486a4f97-fa57-5ffe-adf4-52ef19cdaf6c`，13,625 nodes、7,161 Mesh、7,193 Chunk；现有容器约 234.8 MB。
- CPU：AMD Ryzen 7 5800H，8 核 16 线程；GPU 实际选中 NVIDIA GeForce RTX 3060 Laptop GPU。完整驱动/后台进程信息保存在各次 conditions.json。
- 基线目标：Release、1280×720 Scene RT、单 Scene View、相机 `[7,750,2100,0,-0.32]`；小模型相机 `[0,2,8,0,-0.15]`，为其自身合理取景，不与 sx1 当作相同几何压力直接比较。
- 复制的项目设置为 MSAA1、Automatic LOD、Meshlet、Hi-Z 和方向光阴影开启。Swapchain 现有实现优先 MAILBOX，再退 FIFO；不能仅凭设置文件 `vsync=true` 声称锁定 60 FPS。
- 测试桌面有 Unity 等其他程序，未擅自关闭。即使解锁后测成，也应标为本机记录条件，不声称完全隔离或 Unity 同条件对照。
- 正式 Release 运行位置：`build/measurement-release-runtime/Editors/0.1.0/SenTwinEditor.exe`，由现有 CMake `--install --config Release --component Editor` 部署，日志确认 layout verified。部署期间未运行有效性能采样。
- 最终 exe SHA256：`260CE9112ED424D2CD64F46F04649D3360184C4446B3F59CB2F15BE10C52B657`。四组一致，采样期间无并行编译。Release 使用 NDEBUG 的不请求 Validation 路径，Debug Validation 正确性检查另列。
- 窗口截图为 1920×1080 桌面；实际 Scene 显示区域约 673×378，离屏 RT 固定 1280×720，二者不可混称。工作区有第三方悬浮工具条，局部遮挡预览；只确认所见全景，未逐个检查所有构件/材质，也未模拟近距离或遮挡验收。
- sx1 规模：1,844,511 triangles、2,452,841 vertices、8,247 LOD records、72,597 meshlets、1,738 materials。方向光及项目材质沿用副本设置。移动为 20 秒周期 X±40、yaw±0.04rad 的远景路线，不代表任意快速漫游或近景压力。

## Release 稳定查看结果

单位为 ms；每行均是该窗口的原始帧统计，不是对多次百分位再取平均。实际 FPS = 样本数 / 完整宿主耗时，包含事件、UI、提交与诊断成本，不等于显示器实际刷新率。每个 CPU 窗口都有同数 GPU 关联样本。

| 组 / 窗口 | CPU/GPU N | Host P50 | P95 | Max | 实际 FPS | GPU P50 / P95 / Max |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| empty 1 | 54,302 | 1.042 | 1.563 | 65.906 | 905.03 | 0.194 / 0.198 / 1.409 |
| empty 2 | 54,471 | 1.041 | 1.564 | 60.913 | 907.84 | 0.194 / 0.197 / 1.139 |
| empty 3 | 54,391 | 1.039 | 1.590 | 7.953 | 906.51 | 0.194 / 0.197 / 3.589 |
| small 1 | 37,591 | 1.500 | 2.247 | 66.495 | 626.51 | 0.426 / 0.497 / 1.461 |
| small 2 | 37,553 | 1.502 | 2.257 | 58.006 | 625.87 | 0.427 / 0.498 / 1.619 |
| small 3 | 37,482 | 1.509 | 2.262 | 25.331 | 624.68 | 0.427 / 0.499 / 1.447 |
| sx1 静止 1 | 868 | 68.357 | 75.424 | 95.073 | 14.46 | 1.369 / 3.151 / 3.607 |
| sx1 静止 2 | 864 | 68.686 | 74.909 | 123.432 | 14.39 | 1.373 / 3.241 / 3.995 |
| sx1 静止 3 | 863 | 68.637 | 74.799 | 126.675 | 14.38 | 1.371 / 3.086 / 3.838 |
| sx1 移动 1 | 562 | 105.551 | 117.495 | 171.885 | 9.36 | 1.305 / 3.079 / 3.423 |
| sx1 移动 2 | 559 | 105.858 | 116.170 | 167.982 | 9.30 | 1.312 / 3.247 / 3.902 |
| sx1 移动 3 | 565 | 105.400 | 111.629 | 167.588 | 9.40 | 1.315 / 3.058 / 3.500 |

四组全过程 CPU/GPU frame identity 数分别为 199239/199238、140235/140234、18193/18192、15878/15877；正常关闭最后一个 query 未回读，不能补造。Loading 帧依次 0、1416、15030、13822；每组都有 1 个启动 Resize 帧，均不进入稳定窗口。加载期间能以很高 UI 帧率刷新，加载帧数量不代表加载秒数。未主动触发额外 Resize，本轮不声称覆盖 Resize 性能。

### sx1 阶段拆分

以下为第一窗口的 P50 / P95 / Max（ms），其他窗口所有阶段均保存在各 summary.json。括号明确包含关系：CommandRecordTotal 包含 Visibility；DemandTotal 包含 Residency、Budget 和 Priority；不能把这些父子组再次相加。

| 阶段 | 静止 | 移动 |
| --- | --- | --- |
| DemandTotal（含子阶段） | 42.814 / 45.307 / 53.483 | 46.178 / 49.316 / 62.137 |
| ResidencyTotal（Demand 子组） | 27.609 / 29.140 / 34.528 | 27.818 / 29.425 / 34.989 |
| DemandPriority（独占） | 8.163 / 9.022 / 11.127 | 10.666 / 11.749 / 15.883 |
| CommandRecordTotal（含子阶段） | 22.021 / 24.434 / 45.537 | 55.634 / 58.873 / 79.439 |
| VisibilityTotal（Record 子组） | 3.140 / 3.39 / 6.14 | 36.279 / 38.25 / 51.86 |
| VisibilityCandidates（独占） | 0 / 0 / 0 | 33.415 / 35.254 / 48.699 |
| VisibilityKey（独占） | 2.863 / 3.071 / 5.621 | 2.870 / 3.082 / 4.067 |
| DrawTraversal（独占） | 7.003 / 7.796 / 12.411 | 7.020 / 7.657 / 9.378 |
| ReferencesTotal | 0.0134 / 0.0155 / 0.0925 | 0.0136 / 0.0160 / 0.0254 |
| TransformBounds | 0.416 / 0.524 / 0.838 | 0.418 / 0.529 / 0.904 |
| HierarchyPrepare | 0.0241 / 0.0289 / 0.1827 | 0.0240 / 0.0286 / 0.0466 |
| HierarchyDraw | 0.0079 / 0.0097 / 0.1456 | 0.0079 / 0.0093 / 0.0731 |
| InstanceUpdate 维护 | 0.582 / 0.641 / 0.875 | 0.590 / 0.641 / 1.126 |
| StaticBatchBuild | 0 / 0 / 0 | 0 / 0 / 0 |
| CPU Frame Fence 等待 | 0.0156 / 0.0203 / 0.0500 | 0.0156 / 0.0204 / 0.0417 |

GPU 约 1.3ms 而完整帧 68～106ms，且 Frame Fence 等待很低，支持“当前受测路线主要为 CPU 限制”的结论；不等价于整个引擎在任何相机位置都不受 GPU 限制。细粒度计时本身有成本，本轮没有关闭全部诊断做等条件 A/B，不把带诊断 FPS 当作零测量开销的生产性能。

### 三个实际热点与下一轮依据（未实施优化）

- 静止：ResidencyTotal 27.61ms → DemandPriority 独占 8.16ms → DrawTraversal 7.00ms。它们互不包含；不能同时把 DemandTotal 再加入排名相加。
- 移动：Visibility 候选处理独占 33.41ms → ResidencyTotal 27.82ms → DemandPriority 独占 10.67ms。VisibilityTotal 36.28ms 的大头在 Candidates，不是仅约 2.87ms 的 Key。
- Residency 每帧 7,193 Chunk 检查、35,965 Range/Page probes，StateChanges/Missing/Stale/Mismatch 均 0；安全检查能否进一步减少仍需确认可靠失效通知，不能凭本报告直接删检查。
- 静止 PriorityEvaluate=0，但 DemandPriority 仍耗时；每帧 DemandSourceVisit=7161、SortItems=7193、OrderReuse=0。需要沿真实循环区分不变维护、预算排序与必要逐帧工作，不把所有耗时笼统归为 LOD 重新计算。
- DrawTraversal 每帧仍触及 7,193 batch；DescriptorHit=7193、Miss/Update=0。是命中后的遍历成本，不是 Descriptor 每帧重新创建。

### 关键工作量与复用

从完整落入第一稳定窗口的 Trace 统计块计算每帧均值（静止覆盖 802 帧、移动覆盖 522 帧；边界块不分摊伪造）。

| 计数 | 静止 | 移动 |
| --- | ---: | ---: |
| References 重建 / 复用 | 0 / 2 | 0 / 2 |
| SceneExtract Hit / Rebuild | 11 / 0 | 11 / 0 |
| Demand 成员候选复制 | 0 | 0 |
| Geometry Hit / Miss | 1 / 0 | 0 / 1（CameraMiss=1） |
| PriorityEvaluate | 0 | 7193 |
| Visibility Hit / Miss | 1 / 0 | 0 / 1 |
| Batch Hit / Miss，实例复用 / 更新计数 | 1 / 0，1 / 0 | 1 / 0，1 / 0 |
| World / Bounds / Proxy 重算 | 0 / 0 / 0 | 0 / 0 / 0 |
| ModelTransformVisit | 13625 | 13625 |
| Restore 调用 | 0 | 0 |
| 模型 Draw API 调用 / Indirect commands | 1990 / 7193 | 1990 / 7193 |
| Pipeline / Descriptor / Vertex / Index Bind | 85 / 1797 / 9 / 6 | 85 / 1797 / 9 / 6 |
| 跳过的冗余绑定 | 18354 | 18354 |

整个 Scene 的现有 Draw 统计为 1991（不与仅模型的 1990 混用）。InstanceUpdate 计时非零不代表实例内容重写，计数明确内容更新为 0。Hierarchy 实际仅 2 个顶层行，Prepare/Draw 很低；现有 HierarchyStats 仍报每帧 ListRebuild、ListReuse=0，不能声称层级列表已完全按变化复用。未展开 13625 模型源节点，所以不推断其展开后的性能。

### 资源峰值

覆盖整个进程含加载，不是只取稳定窗口；RAM/VRAM 单位 MiB。CPU 利用率按 16 逻辑线程归一化，是进程峰值，不是主线程占用率。

| 组 | CPU 峰值 % | Working Set 系统峰值 | Private 采样峰值 | 进程 Dedicated VRAM | 板卡 VRAM |
| --- | ---: | ---: | ---: | ---: | ---: |
| empty | 6.11 | 437.26 | 505.49 | 140.24 | 1230 |
| small | 10.88 | 955.17 | 1248.07 | 441.46 | 1563 |
| sx1 静止 | 12.04 | 3121.38 | 4576.98 | 1440.08 | 2578 |
| sx1 移动 | 11.98 | 3121.32 | 4477.40 | 1440.08 | 2580 |

VRAM 为 WDDM/NVIDIA 周期采样，不是精确瞬时峰值，板卡含其他进程。部分旧引擎日志字段 cpuResidentBytes/bufferCount 为 0，不能拿它们证明无内存使用；上表使用 OS 进程统计。

### 已有 Artifact 新进程加载（不是磁盘冷缓存）

两个真实 sx1 启动事件各 1 次，不计算虚假的 N=3 尾延迟。下面为静止进程 / 移动进程，单位 ms：

| 阶段 | 静止进程 | 移动进程 |
| --- | ---: | ---: |
| Queue wait | 0.035 | 0.032 |
| CPU LoadInclusive | 18320.509 | 16867.055 |
| Artifact Read（CPU Load 子项） | 3582.022 | 2301.071 |
| Model+Mesh Deserialize（子项） | 185.624 | 198.610 |
| Metadata Parse（子项） | 451.814 | 446.331 |
| Dependency Decode/Verify（子项） | 9581.774 | 9469.621 |
| ReadyToCommit wait | 19.064 | 18.795 |
| 主线程 commit 调用 | 1372.644 | 1365.112 |
| FirstCompleteOutline 排队起总计 | 20840.356 | 19253.99 |

各子项不能覆盖 CPU Load 全部工作，不将剩余成本强行归入 Deserialize。静止进程 CPU Load 中这些子项之外约 4519ms，仍需更细查分。已有 GPU Upload Ticket 墙钟约 2338ms（非纯 DMA），含 40 次 submit、254,968,114 上传字节；StagingCopy CPU 累计约 118.46ms、Record 117.84ms、Submit 2.69ms。模型构建/主线程提交与上传推进存在包含或重叠，不把上述全部直接相加。旧 5 秒 LargeModelPerformanceBaseline 会混入早期帧，其约 6.92 FPS 不替代本报告的长窗口结果。

### 原始证据

各目录均有 conditions.json、trace.log、resources.json、summary.json、stdout/stderr；summary 包含全部独占阶段和组的 P50/P95/Max、逐窗口计数及载入事件：

- [empty 摘要](/E:/Dev/SenTwin/build/model-measurement-20261019/Measurements/Release-empty-20261019-225008/summary.json)
- [small 摘要](/E:/Dev/SenTwin/build/model-measurement-20261019/Measurements/Release-small-20261019-225820/summary.json)
- [sx1 静止摘要](/E:/Dev/SenTwin/build/model-measurement-20261019/Measurements/Release-sx1-20261019-230230/summary.json)
- [sx1 移动摘要](/E:/Dev/SenTwin/build/model-measurement-20261019/Measurements/Release-sx1-moving-20261019-230703/summary.json)

## sx1 真实导入结果

复用 `SenTwinModelArtifactTests --import-service`，每次新进程、新临时输出，源为独立副本，使用当前默认 MeshImportSettings。它执行真实 Assimp、转换、事务写入、读回验证、Registry 发布，不是模拟工作量，也不是鼠标操作 Editor 导入按钮。未主动清 OS 文件缓存，不能称磁盘冷缓存基准。

单位：秒。N=3；nearest-rank P95 在三个样本下等于 Max，不能据此推断长期尾延迟。

| 阶段 | P50 | P95 / Max |
| --- | ---: | ---: |
| FBX Parse | 2.909 | 2.933 |
| CPU Convert | 20.629 | 20.946 |
| Import Service（包含 Parse/Convert/复制等） | 25.199 | 25.478 |
| Artifact Write | 18.592 | 18.720 |
| Artifact Verify（真实读回/解包校验） | 17.464 | 17.529 |
| Artifact Publish | 4.367 | 4.375 |
| Registry | 0.042 | 0.043 |
| Transaction（包含 Write/Verify/Publish 等） | 49.023 | 49.089 |

三个进程墙钟均约 76 秒（包括临时输出清理及采样轮询）。Service + Transaction 的逐次和约 74.1～74.3 秒；不能相加表中各自 P95 得出端到端 P95。导入过程采样记录的 Working Set 峰值最高约 **2207 MiB**、Private Bytes 峰值最高约 **2380 MiB**；轮询可能漏掉更短尖峰。该 CLI 不执行 GPU 上传，不给它编造 GPU Execute、FPS 或 VRAM 数据。

当前能够确认的**导入阶段前三耗时项**是 CPU Convert、Artifact Write、Artifact Verify。它们不是稳定查看的前三帧瓶颈。本轮只补测量，没有对导入算法做优化；也没有与过去的约 185 秒做等条件 A/B，因此不宣称本轮获得了相应提速。

原始证据：

- [三轮原始导入输出](/E:/Dev/SenTwin/build/measurement-import-runs.log)
- [原始 run-1.log](/E:/Dev/SenTwin/build/model-measurement-20261019/Measurements/Release-import-20261019-220039/run-1.log)（run-2、run-3 同目录）
- [从原始 stdout 重建的分位数摘要](/E:/Dev/SenTwin/build/model-measurement-20261019/Measurements/Release-import-20261019-220039/import-summary.json)
- 同目录 imports.json 保留进程内存与退出码。首次采集脚本的正则转义缺陷使其 timings 对象为空；已修复脚本，摘要从保留的真实 stdout 重建，没有重写原始证据或制造数据。

## 测量实现与正确性

详细口径见 [model-measurement-guide.md](/E:/Dev/SenTwin/docs/model-measurement-guide.md)。主要修改：

- FrameDiagnostics 保持嵌套独占 CPU 归属，补 flags、HostFrameId、真实 FPS、完整窗口累计 Max 与原始样本；每 context 最多 1024 条，满则提前导出，避免高速空场景覆盖。导出开销计入 DiagnosticsOutput。
- Hierarchy 的准备与 clipper 可见行绘制分列；StaticBatchBuild 仅在 Miss 构建段计时，复用原 InstanceUpdate，不相加原先重叠的静态/动态日志。
- AssetLoadJob 补 queue wait、容器 Model/Mesh deserialize、ready timestamp、ReadyToCommit 等待与主线程提交。
- 复用 ArtifactFileScope，补统计容器独立 metadata I/O，以及 Material/Texture 读取；依赖解码/校验扣除文件读取和 metadata 子阶段。CPU LoadInclusive 与子项不能重复相加。
- 完整 graphics CommandBuffer 增加一对 Timestamp，复用原 frame fence 完成点延迟读取，检查 availability，无 WAIT_BIT、无新增逐帧 idle。按 graphics queue 有效位处理回绕，结果关联原 HostFrameId；GPU 时间不加到 CPU 总时间。
- 原有上传 Ticket、首次完整轮廓、Demand/Residency/Budget/Visibility 子阶段、引用与绘制计数继续复用。没改资源引用、LOD/剔除、模型加载结果或延迟退休决策。

最终验证记录：

- [Debug 构建](/E:/Dev/SenTwin/build/measurement-debug-final.log)、[Release 构建](/E:/Dev/SenTwin/build/measurement-release-final.log)
- [Debug 9/9 CTest](/E:/Dev/SenTwin/build/measurement-debug-final-ctest.log)、[Release 3/3 CTest](/E:/Dev/SenTwin/build/measurement-release-final-ctest.log)
- Python 分析器单测包含合成数据，只检验百分位、标签排除、GPU HostFrameId 合并、工作计数归属和丢样拒绝，不是性能样本。
- 最终 Debug 小模型日志：`Measurements/Debug-small-20261019-215954`，启用 KHRONOS Validation，正常关闭、无 VUID/error。短测不满足 60 秒稳定窗口，不当作 Release 对照。

## 结论与限制

本轮测量闭环已完成：四组各三个长窗口、三次真实导入、Debug/Release 构建、相关测试、真实显示和正常退出。sx1 当前远景静止约 14.4 FPS、轻微移动约 9.4 FPS，只适合有限功能展示，不能称为流畅交互。不要用空场景的高 FPS 代替工业场景表现。

未覆盖：三次独立启动的每组长测、OS 磁盘冷缓存、CPU/GPU 缓存命中加载的独立端到端 A/B、近景快速路线、深层 Hierarchy 展开、额外 Resize、全部模型构件/遮挡完整性、换电脑验证。Debug Validation 仅为小模型正确性短测，没有声称本轮又做了完整 sx1 Debug Validation 长测。无专属上传 CommandBuffer GPU Timestamp 时，上传 Ticket 仍只是墙钟，不冒充 DMA 时间。

CPU/GPU 内存采样、后台程序和悬浮条限制如前述。本轮不关闭安全检查、不新增渲染算法，也没有把这份新 Release 基线与历史 Debug+Validation 数字冒充等条件收益。测试 Editor 已正常退出，等待后续确认，不自动进入下一阶段。

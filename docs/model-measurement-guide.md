# 工业模型测量约定

## 开关与已有设施

沿用 `FrameDiagnostics` 的独占嵌套 Scope、现有导入 Baseline、上传 Ticket/统计与 Meshlet/Hi-Z GPU Timestamp，不建立另一套渲染或资源缓存。

批次原因复核见 `batch-split-audit-20261020.md`：FrameDiagnostics 开启时，
`BATCH_SPLIT_*` 仅向 Trace 输出现有批次的非互斥相邻差异，不参与合批决定。
分析器增加 `IndexedSubmitAndBind`（IndexedCommandRecord + PipelineBufferBind，
原始逐帧求和后取分位数），它包含准备/统计，不是纯 vkCmdDraw API 耗时。

- `SENTWIN_FRAME_DIAGNOSTICS=1`：CPU 阶段、工作计数、完整图形 CommandBuffer GPU Timestamp。
- `SENTWIN_FRAME_SAMPLES=1`：在 Trace 导出逐帧原始样本，供整段窗口计算分位数。不要取多次 P95 的平均值。
- `SENTWIN_RENDER_STATISTICS=1`：按 120 帧输出视口和绘制分类汇总。此开关独立于帧采样，默认关闭。
- CPU 每种 context 最多 1024 帧；最长五秒或容量满时导出并清空，不覆盖测量证据。GPU 延迟结果缓冲最多 128 条。关闭诊断不创建新增 GPU QueryPool，不格式化原始样本。
- 高频记录为 Trace，不进入用户 Console。CPU 导出耗时归到下一宿主帧的 DiagnosticsOutput，并计入其完整时间，避免把采集成本隐藏掉。
- `FrameFlags` 为位集合：1=Loading，2=Resize；可同时存在。Context 低两位是实际绘制视口，4=相机矩阵变化，8=引用模型。Flags=0 也不自动表示稳定，分析器仍需要预热和连续采样窗口。

## 计时包含关系

所有 CPU Frame Stage 都是独占时间：子 Scope 的实际经过时间从父 Scope 扣除。HostFrame 为整个 main loop 迭代（事件、更新、UI、资源维护、提交/Present 等），包含诊断输出成本。Unknown/Unattributed 保留，不能归零后声称工作都已解释。

DemandTotal、ResidencyTotal、BudgetTotal、VisibilityTotal、ReferencesTotal 等分组是**逐帧相加独占列后**取 P50/P95/Max。父子分组不能再互相相加。GPU Execute 与 CPU 时间线并行，不能加进 CPU 阶段总和。

| 请求项 | 采集位置 / 解释 |
| --- | --- |
| FBX Parse、CPU Convert | 已有 Assimp/ImportConverter 计时与 `Model Import Baseline [CPU]`；已有 Artifact 基线没有重导入，未执行时标未测，不填零 |
| Artifact Write/Verify | 已有事务 Write、Verify、Publish、Registry；Verify 实际包含读回及几何验证，不因日志名 Lightweight 就当作头部检查 |
| 排队 | start_model 入队时间到后台 run_model 开始；与 ReadyToCommit 等待分开 |
| Artifact Read | 文件快照读取，补入容器独立 metadata 读取和 Material/Texture 的已有 FileScope；是应用读取时间/字节，不是硬盘物理 I/O 时间 |
| Deserialize | 分别测容器 Model/Mesh 解包；metadata JSON/index 解析独立。材质/纹理解码、CRC、复制与验证的剩余时间为 DependencyDecodeVerify，扣除其文件读取和已有 metadata 子计时 |
| 主线程提交 | `MODEL_LOAD_TIMING`：ReadyToCommit 等待和 commit_artifact_model 调用墙钟时间；完整 AssetCommit 还包括轮询、当前身份验证等外围工作 |
| GPU Upload | 沿用上传队列 allocation、staging copy、record、submit、timeline/fence 查询等 CPU 统计，以及 Ticket 从提交准备到 GPU ready 的墙钟延迟；**不是纯 DMA 执行时间** |
| 首次完整轮廓 | 沿用初始覆盖门禁与 successful present 后 FirstCompleteOutline；它是提交/显示排队证据，不是显示器扫描输出时间 |
| Demand/Residency/Budget/Visibility | 沿用现有阶段、局部子计时与数量；可见性 Key 单列，不能只看缓存命中率 |
| Static Batch Build | 仅批次 Miss 时的构建段，子 InstanceUpdate/材质/Descriptor 等计时被扣除；BatchPreparation 仍保留外围和命中维护 |
| Dynamic Instance Update | 现有 InstanceUpdate，包含实际矩阵/实例数据更新与上传写入；不用原来相互重叠的 StaticBuildMs/DynamicInstanceUpdateMs 日志相加 |
| Command Record | CommandRecordExclusive 加它的独占子阶段得到包含时间；不是 GPU 执行时间 |
| GPU Execute | graphics CommandBuffer TOP_OF_PIPE 到 BOTTOM_OF_PIPE，包含视口、阴影、UI 等其内工作，不含独立上传 CommandBuffer、Present/display latency。可能包含提交依赖等待，不是逐 shader busy time |
| GPU Wait | CPU 已有 Frame Fence 等待、Acquire 等；不把 GPU Timestamp 当作该列 |
| Hierarchy | Prepare 为 clipper 绘制前的过滤、FlatRows、选择/导航和面板头准备；Draw 为可见行实际 ImGui 绘制。另沿用 HierarchyStats 行数/重建/复用记录 |

## GPU 延迟与资源安全

使用当前 InFlight frame slot 的两个额外 query。只在原有 Frame Fence 完成后读取该 slot 上次提交的 Timestamp，使用 availability、没有 `WAIT_BIT`，不新增每帧 Queue/Device idle。读不到则记录 unavailable，不回填旧值。有效位与 timestampPeriod 来自 graphics queue/device，处理计数器回绕。

结果携带提交时的 HostFrameId/context/flags，不把上帧 GPU 时间贴到当前 CPU 帧。一个宿主帧中的刷新回调可能额外提交，分析器对相同 HostFrameId 的多个 CommandBuffer 时长相加。正常关闭仍可能缺少最后少量尚未读取的 GPU query；CPU/GPU 样本数分别报告。

QueryPool 只在现有 shutdown GPU completion 后销毁。未改正常资源上传、LOD/剔除、引用和延迟退休语义。

## 独立测试与复现

使用 `tools/NewModelMeasurementFixture.ps1` 创建新的 `build` 子目录；复制 sx1、小模型、所需 Artifact，保留资产 UUID、生成新 ProjectUuid。Editor 用户数据使用项目目录外的 sibling，不能塞到 ProjectRoot 内。原始 Demo、源 FBX、场景和用户 Session 不改。

`tools/MeasureModelBaseline.ps1` 分别运行 empty、small、sx1、sx1-moving；拒绝已有 Editor 或 C++ 编译进程。记录构建二进制 hash、硬件/驱动、后台程序、场景/相机/分辨率，以及 CPU 利用率/内存/显存的周期采样。不得在采样中并行构建。

Release 先用现有 CMake `--install build --config Release --component Editor --prefix <独立运行根>` 部署完整资源，再通过脚本 `-Executable <安装根>/Editors/0.1.0/SenTwinEditor.exe` 测量。只构建生成目录里的 exe 不保证该目录具备正式资源布局；启动校验失败的运行不得算入基线。

导入另用 `tools/MeasureImportBaseline.ps1`，复用现有 Release `SenTwinModelArtifactTests --import-service` 入口，对复制的 sx1 创建三份全新临时输出，记录已有 Parse/Convert/Write/Verify/Publish/Registry 时间及内存。每次是新的 CLI 进程和临时输出，不是自动化操作 Editor 的导入按钮，也不是重新导入正式用户项目。默认导入设置与现有 Artifact 的历史设置不能直接假定完全相同，必须核对节点/Mesh/Chunk 规模。

已有 `SENTWIN_PERF_BASELINE` 固定观察状态扩展：

- `SENTWIN_PERF_SCENE` 必须在当前项目 Assets 内。
- `SENTWIN_PERF_CAMERA=[x,y,z,yaw,pitch]` 固定相机，不写 Scene。
- `SENTWIN_PERF_MOTION=1` 用确定路线平移 X 并小幅旋转，20 秒周期；这是脚本相机路径，不是假装真实手动鼠标输入。
- `SENTWIN_PERF_EXIT_SECONDS` 在资源 ready 后自动正常关闭测试窗口，范围不超过一小时；默认不开启，不改变日常 Editor 退出行为。
- 场景 RT 固定 1280×720。测试场景无 Game Camera，且 Session 使用 Scene/Game 同一 tab 区域；仍以实际 Views=1 验证单视口。

分析：`python tools/analyze_model_baseline.py <measurement-folder>`。整段原始数据上计算 nearest-rank P50/P95/Max、实际 FPS=`样本数/总宿主时间`、GPU 样本量、关键计数与资源峰值。拒绝样本覆盖和带有 invalid-run.json 的运行，不用模拟性能数字补缺。分析器最多 300000 个 CPU/GPU frame identity，超限失败。导入阶段可用 `tools/analyze_model_import.py` 从原始 CLI stdout 生成分位数摘要。

每组默认一次进程启动，预热后取三个连续不少于 60 秒的子窗口；这是三个窗口，不是三次独立冷启动。进程冷加载也不等于 OS 文件缓存冷，未主动清系统或用户缓存。

资源峰值覆盖整个进程（含加载），CPU 为按逻辑处理器数归一化利用率；RAM 使用进程 Working Set/Private Bytes。WDDM 进程 DedicatedUsage 与板卡 nvidia-smi 显存分别标记；板卡统计包含其他程序，不冒充引擎独占显存。约一秒 CPU/RAM、约五秒显存的周期采样会漏掉更短尖峰，应与系统记录的 PeakWorkingSet 区分。

## 验证与限制

`SenTwinFrameDiagnosticsTests` 检查分位数、嵌套独占、容量、flags/id、FPS、GPU timestamp 有效位/回绕和关闭诊断行为；AssetLoadJob/ModelArtifact 测试检查排队、ready、读取/解包统计。`tests/core/ModelBaselineAnalysisTests.py` 的合成数据只验证分析算法，绝不是 sx1 性能证据。

Debug+Validation 只做正确性；Release 不请求 Validation 的运行日志和实际配置单独检查。真实画面必须另看；测试通过不证明模型完整、遮挡正确或视口正确。若背景程序、窗口/DPI、显示模式等不能完全控制，在基线报告中记录，不宣称严格隔离。

## Chunk Budget 同程序 A/B

`MeasureModelBaseline.ps1` 可加 `-DisableBudgetCache`：仅测量模式强制每帧重排、重建预算计划及应用desired。默认开启缓存；conditions.json记录开关和程序SHA256。该开关不禁用Residency Range、优先级历史、上传或退休，输入向量复用在两组中均保留，所以A/B隔离的是计划/排序复用收益，不是第一阶段到现在的全部累计优化。测试前完成所有构建，开/关组均使用同一正式Release安装目录，不混用Debug或Validation条件。

预算输入更新在原ResidencyHistory阶段计时，BudgetTotal只含DemandBudget与BudgetSort。判断收益必须同时看DemandTotal、ResidencyTotal与完整宿主帧，不能只看预算缓存命中率。详细依赖与本轮结果见 `chunk-budget-stable-path-20261020.md`。

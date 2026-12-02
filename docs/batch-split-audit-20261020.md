# Draw 提交与批次拆分复核（2026-10-20）

## 决策：不改批处理算法

最新有效 Release 数据不支持把未选中 sx1 的主要 CPU 瓶颈归于实际 Draw 提交或
状态切换。历史干净窗口中，IndexedCommandRecord P50 约 1.028～1.090 ms，
PipelineBufferBind 约 0.159～0.161 ms；完整帧约 44～85 ms。
按原始每帧独占列相加再计算，`IndexedSubmitAndBind` P50 为静止 1.1896、1.1897，
移动 1.2522 ms。**它包含命令准备/比较/统计，不是纯驱动 API 耗时**。
初始 Pass 绑定、Render Pass 切换还有其他 Record scope，不能说所有录制只花这点时间。
同样不能把 DrawTraversal 约 4 ms 的去重、校验、收集全部称为 vkCmdDraw 成本。

因此本轮仅增加只读、可关闭的拆分诊断与分析分组；不放宽兼容条件，不改变合批、
排序、实例映射、Indirect Buffer、Barrier、生命周期、选择或 Picking。
这不是“提交永远不值得优化”，而是目前优先级低于 Residency / 移动 Visibility。

## 代码里的两层分组

| 维度 | 同几何 Instancing | 不同几何 Indexed MDI |
| --- | --- | --- |
| 实现 | VulkanModelDrawPass.h 的 ChunkGeometryInstanceBatchKey；execute 收集实例 | ChunkIndexedBatchKey；queue_indexed_fallback / IndexedCommandPreparation |
| Mesh / Chunk | 当前 Key 明确要求相同 | 不要求相同；每条命令有独立几何范围，不能伪装成同 Mesh 的 instanceCount |
| Pipeline | 相同 | 相同 |
| Shader / Variant | 当前 mesh.vert / mesh.frag；四种 Alpha Blend × Cull Pipeline，无独立 keyword key | 同左；RasterVariant 仅观察 Alpha/Cull flags，不能冒称完整 Shader Variant 系统 |
| Material UUID | 当前 Key 包含 | 当前保守 Key 包含，不是 Vulkan 硬性状态要求 |
| Texture / Descriptor | 六个 Texture UUID 在 Key 中；材质解析得到 Descriptor | Descriptor 句柄在 Key 中；UV buffer/纹理绑定由现有 Descriptor 管理 |
| Vertex / Index Page | 通过相同 Mesh/Chunk 确定 | 当前 Key 包含两类 Page；实际页 Buffer 必须匹配 |
| LOD | 当前 Key 包含 | 当前保守 Key 包含；不同 LOD 的索引范围本可由命令表示，但放宽前需验证其他依赖 |
| Alpha Mode | 当前 Key 包含 | 当前 Key 包含，原有顺序不能为了更少状态切换擅自重排 |
| 其他 | 每 Draw Item 仍保留 GameObjectId / ModelNode / SelectionId | 同 Pass、Pipeline Layout、相机 Descriptor、Vertex 格式/拓扑、UINT32 Index Type、实例 Buffer 绑定；firstIndex / vertexOffset / firstInstance 各自正确 |

主要位置：

- `src/rhi/vulkan/VulkanModelDrawPass.h`：两个实际分组 Key、Draw Item 身份。
- `src/rhi/vulkan/VulkanModelDrawPass.cpp::execute`：同几何实例收集、MDI 分组、
  每帧范围与容量校验、去重、提交及绑定；`submit_indirect_batch` 保留 MDI / Count /
  KHR / 单命令兼容分支。
- `src/VulkanRenderer.cpp::create_graphics_pipeline`：共用 mesh.vert/mesh.frag，
  BACK/NONE Cull、Blend 开关、Depth Write 等实际 Pipeline 状态。
- `src/rhi/vulkan/ModelDrawBindingState.h`：当前录制路径内的页 Buffer 绑定去重。
- `src/rhi/vulkan/VulkanSelectionOutline.cpp::record`：独立轮廓 mask/composite Pass。

GameObjectId 不在几何 Instancing Key 中，所以同 Mesh 的多个对象可以走既有实例化；
但 ID、ModelNode、业务节点、Active、Selection 与 Picking 映射仍在原 Draw Item / Scene
路径保存。不同工业对象没有被离线合并，也没有拆改 Scene 层级或源资产。

## 新统计的含义与边界

新增 `BatchSplitDiagnostics.h` 及纯 CPU 测试。`execute` 只在 FrameDiagnostics 开启时
观察现有批次；同一静态布局复用 snapshot，实际 MDI 成员/顺序变化后更新对应 snapshot。
详细统计仅用 SENTWIN_TRACE，按现有视口缓存每 300 个录制帧限频，不写用户 Console。
诊断关闭时不执行原因遍历、Texture UUID 复制或日志格式化；新增 UUID 副本是诊断 CPU
数据，不持有 GPU/Scene 对象。晚开启且缺失 Texture 元数据时报告 Unknown，不臆造相等。

- `BATCH_SPLIT_SUMMARY`：几何批次、实际 MDI 组、输入数、相邻边界数、实例化批次数、
  最大实例数、UnknownTexturePairs。
- `BATCH_SPLIT_FIELD`：相邻**已经生成**批次的字段差异；Pipeline、RasterVariant、
  Material、TextureSources、Descriptor、Page、Buffer、Mesh、Chunk、LOD、Alpha。
- `BATCH_SPLIT_FALLBACK`：报告当次队列拒绝的资源/容量、Range/Alignment、Offset
  Overflow、Duplicate 原因及设备 MDI 开关；不是整段运行的拒绝次数总和。

原因**非互斥**，不能相加当作批次数，也不能理解为删掉某个 Key 就能节省这么多 Draw。
它们不是全局最小合批解或“放宽一个条件后的收益预测”。Indexed MDI 阶段不把 Mesh、
Chunk、Texture Source UUID 差异当作合并禁令；纹理实际绑定看 Descriptor。
所有诊断结果都不参与接受/拒绝、排序、合并或提交决定。

sx1 静止实测稳定 snapshot：

| 相邻差异（可重叠） | Instancing（7192 个边界） | Indexed MDI（1989 个边界） |
| --- | ---: | ---: |
| Pipeline / RasterVariant | 2200 / 2200 | 82 / 82 |
| Material | 5617 | 1980 |
| TextureSources | 5353 | 非该层独立约束 |
| Descriptor | 5353 | 1793 |
| Vertex Page / Buffer | 9 / 9 | 5 / 5 |
| Index Page / Buffer | 15 / 15 | 5 / 5 |
| Mesh / Chunk | 7160 / 54 | 非该层独立约束 |
| LOD | 925 | 449 |
| Alpha Mode | 2200 | 82 |

输入 7193、几何批次 7193、InstancedBatches=0、MaxInstances=1、UnknownTexturePairs=0。
当前是一个 sx1 模型实例及大量不同几何，没有凭空产生同 Mesh 多实例机会。
7193 条几何间接命令已经通过 MDI 变成 1990 次模型 API 调用（约 3.61 命令/调用），
不是 7193 次独立 API Draw。加网格共 1991；既有 Draw Guard 与预算决策未修改。

## 验证与 Release 复核

Debug 构建及相关 CTest 12/12，通过日志 `build/batch-split-debug-build.log`、
`build/batch-split-debug-ctest.log`（1.23 s）；Release 构建与相关 CTest 4/4，
`build/batch-split-release-build.log`、`build/batch-split-release-ctest.log`（0.11 s）。
Python 分析器测试 2/2，通过；新增 IndexedSubmitAndBind 从原始帧相加后求分位数，
不是相加 P50/P95。

测试覆盖相等字段、所有差异字段、原因重叠、MDI 不误限制不同 Mesh/Chunk、
Unknown Texture、只读不修改输入；保留既有 Instancing / Indirect、设备能力、
提交去重、帧槽、Picking、资源引用、Residency 和 Shutdown 回归。

Release 安装组件布局验证通过，安装与构建 exe SHA256 相同：
`D26620FBADA660F24D2189B1CF66E77EF05C01BF8A26DE86EBC4DAE4F4B27503`。
复用独立 fixture、Release/无请求 Validation、Scene 单 View、1280×720 RT、
相机 `[7,750,2100,0,-0.32]`、相同 sx1/材质/预算缓存与受控移动路线，不并行编译。
本轮各运行 125 秒（ready 后正常自动退出），分析每组一个至少 60 秒的干净窗口，
不是三次独立冷启动，也不是三窗口重复结果。用户项目和 Scene 未修改/保存。

静止 `Measurements/Release-sx1-20261020-161033`：
1316 帧，21.92 FPS；HostFrame 44.907 / 48.786 / 102.549 ms，
IndexedSubmitAndBind 1.173 / 1.350 / 2.251 ms（P50/P95/Max）。
IndexedCommandRecord P50 1.014、PipelineBufferBind 0.157、DrawTraversal 4.090、
CommandRecordTotal 11.722、Residency 23.374、Visibility 3.147 ms。
GPU Execute P50 5.687 ms，CPU Fence Wait 0.014 ms。
与前版静止 44.097～44.561 / 21.99～22.04 FPS、IndexedSubmitAndBind 1.190 ms
相比，差异很小，不声称有可重复性能提升：本轮本来就没有改批处理算法。

移动 `Measurements/Release-sx1-moving-20261020-161426`：
643 帧，10.70 FPS；HostFrame 91.877 / 103.191 / 143.352 ms，
IndexedSubmitAndBind 1.266 / 1.645 / 2.473 ms（P50/P95/Max）。
IndexedCommandRecord P50 1.100、PipelineBufferBind 0.167、DrawTraversal 4.435、
CommandRecordTotal 47.777、Visibility 37.267、Residency 24.801、Budget 6.122 ms。
GPU Execute P50 7.945 ms，CPU Fence Wait 0.0165 ms。
StaticBatchBuild P50/P95/Max 均 0；InstanceUpdate 0.217 / 0.265 / 0.451 ms。
实际模型 Draw 1990、间接命令 7193；MDI 拆分字段计数与静止相同。

| 单位 ms（P50） | 前版干净窗口 | 本轮静止 | 本轮移动 |
| --- | --- | ---: | ---: |
| HostFrame | 静止 44.097～44.561；移动 84.925 | 44.907 | 91.877 |
| IndexedSubmitAndBind | 静止约 1.190；移动 1.252 | 1.173 | 1.266 |
| PipelineBufferBind | 静止约 0.159～0.160；移动 0.161 | 0.157 | 0.167 |
| 模型 API Draw 次数 | 1990（均不含轮廓） | 1990 | 1990 |

提交准备加已计时的绑定只约占帧 P50 的 2.6%（静止）/ 1.4%（移动）；这是两个
P50 的量级比，不是逐帧占比分位数。该阶段还包含准备/比较/统计，不是纯 API 时间。
GPU 总执行也小于完整 CPU 帧、Fence Wait 很低；不支持当前主要受 GPU 提交吞吐限制。

**本轮没有可重复性能提升，也不宣称“无性能回归”。** 移动完整帧较前版约慢 8.2%，
主要时间差出现在未修改的 Visibility（34.523→37.267）、Residency（23.256→24.801）
等阶段；GPU Execute 也从 2.600→7.945 ms。不能据此直接证明原因是后台环境，也不能
把全部变化归于只读诊断。新旧 conditions 的 Chrome 进程数为 21 对 14，后台调度及
频率未隔离；本轮各只有一个干净窗口，既不是严格单变量 A/B，也不足以定位这项波动。
完整原始日志和条件均保留，不通过挑选“最快的窗口”隐藏它。

两组均退出 0，stdout/stderr 未发现错误/VUID 或 SelectionHighlightDraw 非零；
GPU Shutdown barrier Result=0、UndoCount/RedoCount=0。Release 不请求 Validation，
因此“没有 VUID”不等于本轮重新完成了 Debug Validation。没有运行中的编译任务，
测试进程均已正常结束。原始报告位于相应 summary.json / conditions.json / trace.log。

结论保持：不实施进一步分组/批处理改动，不以 1990 这个数字本身认定瓶颈；
当前主要 CPU 成本仍在 Residency 和相机变化相关 Visibility。

## 正确性与未验收项

未改 Pipeline、Alpha / 镜像绕序、透明顺序、Instancing、普通 Indexed 回退、
Frame-In-Flight、Barrier / 退休或身份映射。本轮没有触及 GPU 算法/生命周期；
未重新宣称完成 Debug GPU Validation 或所有真实 UI 操作。

历史选中轮廓状态确有额外约 7194 次 Draw、RecordExclusive 约 14 ms 等显著开销，
但它属于独立 SelectionOutline 路径，不是普通 MDI 组太碎的证据。本轮只检查其来源，
不把轮廓与普通模型合并，也不擅自关闭高亮。

仍需手动验收：选中与取消、多个相同 Mesh 实例、透明/镜像对象、Active、Picking、
Scene/Game、多视口及设备兼容回退。不能把原因计数或测试通过当作这些画面已验收。

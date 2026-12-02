# sx1 Demand/LOD 缓存命中后重复工作优化

## 范围与根因

本轮只优化已有 Demand 工作集。没有改导入器、材质缓存、Transform/Bounds算法、
LOD/Frustum/Meshlet/Hi-Z决策、阴影、IndexedFallback提交或引用lease。

原来的 DemandHit 仅复用拓扑：每帧复制候选/UUID offsets/历史集合，重新生成来源
Key和需求集合，逐Chunk重建视锥及投影，清理历史并搬移整个Candidate排序，随后在
预算和Restore两次调用chunk_resident（每次检查GPU Range Generation），最后对已
驻留且仍需要的Chunk调用无变化set_chunk_resident。

VisibilityHit也不表示零遍历：每视口仍构建全资源Key，含Chunk Range Generation与
材质/纹理/UV哈希。实测约75ms就在这个命中判定里。本轮只补诊断，没有贸然删除它，
也没有引入材质解析缓存。

## 修改与失效规则

- VulkanVisibilitySystem：已有缓存原地复用Candidate/offsets/历史身份，GpuMesh改
  weak_ptr，不新增永久GPU所有权；Frame输入仍负责真实所有权。
- ChunkDemandSet::reuse_frame：复用不变成员和Source统计，更新Warm数量；拓扑变化
  仍走begin_frame重建。实例独立resource_binding_version、成员/Active/失效弱引用
  参与失效，不用Scene总Generation。
- ChunkPriorityCalculator：准备一次Frustum；分离calculate_geometry与apply_history。
  相机、视口、Bounds/Transform与LOD元数据不变时复用几何数值，但Selection、近期
  可见性和加载年龄每帧计算；保留原浮点公式运算顺序。
- ChunkPriorityGeometryCache是现有工作集的纯数值部分；无Scene/Component/ModelInstance
  裸指针，无资源所有权。相机和视口变化不清空候选成员。最终Key补齐节点Range顺序、
  LOD表边界、Margin参数与独立Viewport字段。
- 按索引排序，保持canonical输入与原优先级/距离比较规则，不搬移资源/字符串。
  数值完全不变才复用顺序；历史权重变化仍可能排序，并没有冻结优先级。
- 每帧预算阶段仍进行一次有效性/上传完成/Range Generation检查；同轮Restore使用
  这个快照。只有validated_resident && desired才跳过无变化调用；卸载、Pending、
  Uploading、失败与恢复预算继续推进。plan_budget和GPU退休不变。

当前对象变化仍使整个几何工作集重算，尚未实现按单对象局部几何更新；没有为此
另建Scene通知系统。删除/项目reset清理工作集，Undo/实例替换以新绑定版本重新构建。

## 诊断口径

默认关闭，沿用SENTWIN_FRAME_DIAGNOSTICS=1、固定容量、5秒Trace。新增独占子计时：
DemandSources、DemandCandidates、DemandPriority、DemandHistorySort、DemandResidency、
DemandBudget、DemandRestore、PriorityFrustum/Projection/History、VisibilityKey/Candidates。
原DemandLod/Visibility在细分后只是剩余独占时间，不能直接与旧父时间比较。

FRAME_DEMAND_TOTAL与FRAME_VISIBILITY_TOTAL先将每个原始帧的相关独占列相加，
再计算P50/P95/Max，不把多个阶段的分位数相加。FrameDiagnosticsTests检查此口径。
候选复制、几何求值/复用、排序、Residency检查、Restore调用及依赖Miss都记录次数。
最终版本额外分开DemandCameraMiss和DemandViewportMiss；此前实测版本将视口变化
合并在Camera类别中。无高频Console日志。

## 静止真实 A/B

RTX3060 Laptop、Debug、VK_LAYER_KHRONOS_validation、Demo项目、sx1模型UUID
486a4f97-fa57-5ffe-adf4-52ef19cdaf6c。最大化1920×1032，Scene约572×600、Game约645×563，
诊断UI关闭，沿用同一观察相机，不修改/保存Scene。实际画面检查一致，但未导出
跨进程相机矩阵哈希、控制系统其他进程或测Release，不称为完全隔离基准。

第一轮细分诊断：SenTwinEditor-20261014-221717.log。
补齐总耗时汇总后基线：D:/pro/Demo/Logs/SenTwinEditor-20261014-222412.log。
优化：D:/pro/Demo/Logs/SenTwinEditor-20261014-223859.log。

代表稳定窗口：基线22:34:49（8帧），优化22:41:31（14帧）。这些是5秒短窗口，
P95等于Max，不当作长时间尾延迟结论。

| CPU独占/总耗时 ms | 基线P50 | P95/Max | 优化P50 | P95/Max |
| --- | ---: | ---: | ---: | ---: |
| Demand总耗时 | 443.652 | 451.845 | 179.545 | 182.650 |
| Sources/Key | 5.938 | 6.326 | 5.292 | 6.143 |
| 候选工作集 | 18.943 | 19.592 | 0.065 | 0.081 |
| 优先级剩余（扣除下面几何/历史） | 81.946 | 83.332 | 22.047 | 23.450 |
| 视锥 | 20.201 | 20.540 | 0 | 0 |
| 投影/几何LOD | 19.143 | 19.461 | 0 | 0 |
| 历史权重 | 0.251 | 0.262 | 0.333 | 0.360 |
| 历史清理/排序 | 50.916 | 52.352 | 1.947 | 2.345 |
| Residency快照/预算输入 | 100.932 | 103.200 | 103.865 | 107.421 |
| Budget Plan/决策查询 | 34.984 | 36.385 | 37.007 | 38.793 |
| Restore推进 | 89.088 | 95.765 | 0.238 | 0.349 |
| Demand剩余 | 20.255 | 23.449 | 7.646 | 8.298 |
| Visibility总耗时 | 75.194 | 78.147 | 76.293 | 83.426 |
| VisibilityKey | 74.210 | 77.205 | 75.088 | 82.198 |
| PipelineBufferBind | 2.779 | 2.993 | 2.813 | 3.378 |
| References含InFlight | 0.0865 | 0.2295 | 0.0767 | 0.0861 |
| 完整帧 | 630.332 | 745.720 | 363.907 | 385.129 |

Demand P50减少264.1ms（59.5%）；完整帧减少266.4ms（42.3%）。Visibility没有优化收益。
这不是计时重分类或降低绘制数量换来的收益，也仍只有约2.7FPS。

| 每宿主帧计数（合并两视口） | 基线 | 优化 |
| --- | ---: | ---: |
| Demand来源访问 | 7161 | 7161 |
| 候选复制 | 7193 | 0 |
| 几何优先级求值 | 7193 | 0 |
| 几何值复用 | 0 | 7193 |
| Frustum重建 | 14386 | 0 |
| 排序项 | 7193 | 7193 |
| Residency有效性查询 | 14386 | 7193 |
| Restore调用 | 7193 | 0 |
| 模型Draw调用/间接命令 | 1716/5917 | 1716/5917 |
| Pipeline/Descriptor绑定 | 72/1568 | 72/1568 |
| Vertex/Index绑定 | 14/6 | 14/6 |

引用重建0/复用2，批次命中2/重建0。新的工作集/几何各命中1，成员、Camera、
Transform及LOD元数据Miss均0。排序仍发生：加载年龄权重每帧变化，不能为减少
排序次数冻结它。每帧仍检查所有7193个活跃Chunk，未宣称静止零遍历/零堆分配。

## 用户移动相机与窗口变化

用户确认在Scene移动镜头。22:44:16–22:45:04采集到Context=15；期间窗口/视口
也改变，最后窗口约1282×752，因此不能与静止A/B相加算性能收益，也不是固定轨迹对照。
代表22:44:21的4个变更帧：

| 阶段 ms | P50 | P95/Max |
| --- | ---: | ---: |
| Demand总耗时 | 221.404 | 249.404 |
| Visibility总耗时 | 438.655 | 443.686 |
| References含InFlight | 0.0990 | 0.1109 |
| 完整帧 | 805.411 | 938.467 |

该窗口候选复制0，工作集命中4/未命中0，Camera/几何Miss4，几何求值每帧7193；
引用重建0/复用8。视口Miss在本次实测版本属于Camera复合类别，最终版已单独记录。
其他移动窗口完整帧最高约1455ms，Visibility最高约580ms；部分帧批次失效仍触发
已有材质/批次准备。移动仍卡顿，未在本轮优化这些真实重建路径。

## 删除、Undo与安全收尾

经用户当次确认，22:54:25通过Hierarchy对象菜单执行Delete sx1（键盘Delete未命中，
没有把它当作删除成功）；未删除Project文件。需求成员与Candidate降到0，退休按原
预算推进。22:55:32空场景最新256样本P50=8.182ms/P95=9.272ms/Max=13.850ms，
Demand总P50=1.868ms；Warm缓存仍可存在，但没有进入ActiveDemand。

22:56:45 Undo成功，TargetId仍为35b84877-5f31-732b-6ddf-8503d3b46c7c。先通过
PendingUpload需求恢复7193个Chunk，再切回SceneInstance。22:59:04完整轮廓恢复，
实际画面检查与删除前一致。恢复端到端仍约139.6秒，不能宣称Undo资源恢复已优化；
无等条件旧版Undo对照，不能凭这一数据认定收益或回归。

删除/Undo测试完成至最终启动前，Scene磁盘长度3428、修改时间2026-10-13 17:20:14
未变，自动测试操作没有保存。最终关闭前用户于23:10:59保存Scene，日志记录保存成功，
修改时间因此改变；保留用户保存，不回滚，也不声称最终文件从未写入。用户的观察
相机/窗口变化由已有Editor Session管理，不写进Scene。

## 测试与未验证边界

Debug构建和10项相关CTest通过：FrameDiagnostics、ChunkPriorityCalculator、
ChunkDemandSet、ChunkResidencyManager、LodResidencyController、MeshletVisibility、
ViewRenderPolicy、HiZOcclusionController、ModelRuntimeResourceReference、ModelInstance。
新增覆盖几何复用仍推进历史/Selection、五类Key依赖、reset/不完整结果、需求集合
复用/删除以及驻留快照只跳过无变化调用。原LOD边界、近距离、遮挡及资源版本测试保留。
这些策略单测不等同完整Editor Reimport/替换/项目切换人工验证。

本轮真实GPU覆盖加载、相机/窗口变化、删除、Undo恢复与关闭；前三轮日志均未发现
error/VUID，删除/Undo运行23:01:28正常关闭，Timeline=833 drain完成、wait=368.379ms，
Preview barrier Result=0。

更保守Key字段和独立Viewport Miss的最终Debug构建与10/10相关CTest再次通过。
最终GPU复核日志D:/pro/Demo/Logs/SenTwinEditor-20261014-230625.log：实际sx1 Render Ready，
Validation启用，没有error/VUID。用户观察相机已改变且窗口重新最大化，不作为原
A/B的性能收益；23:08:52短窗口Demand=171.602ms、Visibility=74.858ms、完整帧289.543ms，
候选复制/Restore调用0，几何复用7193，引用重建0。新的Camera与Viewport Miss分别记录。
尝试正常关闭时检测到用户输入，已停止自动操作并请求用户自行关闭。最终日志确认
23:11:01正常关闭：停止新请求，Pending Asset/Model/Texture Upload均为0；
Timeline=41上传drain完成、wait=55.712ms，Preview barrier Result=0，资源在
ImGui/Device释放前收尾。最终日志未发现error/VUID，进程已退出。
未执行真实Reimport/资源替换、单对象/父级Transform编辑、项目切换或所有LOD边界
专项人工测试，也未做Release/关闭Validation和同轨迹移动A/B。

剩余瓶颈按静止耗时：每帧Range验证/Residency约104ms，Visibility Key约75ms，
Budget Plan约37ms、提交遍历约37ms；移动时另有真正的Visibility/LOD与材质准备。
本轮到此停止，不扩展下一阶段或删除这些安全检查。

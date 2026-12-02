# 第六步：镜头与对象变化的CPU工作

## 已确认的瓶颈，不预设Transform问题

第五步真实sx1日志`D:/pro/Demo/Logs/SenTwinEditor-20261015-090444.log`，
09:16:25双视口移动窗口只有2帧，P50/P95/Max完整帧1049.332/1151.026/1151.026ms。
对应独占阶段：Transform/Bounds 3.684/3.919ms、候选构建276.254/337.122ms、
材料准备282.485/286.194ms、批次准备158.356/161.324ms、实例更新25.718/26.093ms。
短窗口只用于定位，不当长时间P95；其他移动窗口模型离开视野后可显著变快，
不能把不同可见数量的帧当作相同工作量对照。

结论：Transform/Bounds已有变更追踪，约3.7ms，不是这次主要瓶颈。
ModelInstance仅重算dirty根及其子树，祖先只汇总Hierarchy Bounds；RenderProxy
按last_updated_nodes更新动态值，World版本未变不更新Chunk Bounds。
仍会扫描ModelNode发现直接修改的local_transform（兼容当前可变访问接口），
没有伪称已实现静止零遍历，也没有为节省几毫秒另建一套Dirty系统。

## 最小修改

Visibility候选路径先chunk_resident验证一次，随后每个LOD又通过lod_resident重复
验证同一Chunk的全部GPU Range，lod_failed也重复轮询上传状态。
本轮使用GpuMeshChunkLodState短期值快照：当前Chunk立即轮询和校验一次，
同一候选计算中填LOD数组时复用。没有跨帧有效性缓存、GPU资源所有权或Scene指针。
新的候选计算仍重新校验，销毁、释放、上传完成、Generation过期及时反映。
不修改Frustum、屏幕误差、LOD滞回/选择、可见去重、Hi-Z或绘制顺序。
材料和批次准备没有同时优化。

## 计数与测试

新增低频Trace计数：ModelTransformVisit、ModelWorldRecompute、ModelBoundsRecompute、
ProxyNodeUpdate、ProxyChunkBoundsRecompute、VisibilityLodStateReuse。
这些是模型节点计数，不冒充普通GameObject全部更新数量。
诊断关闭时沿用原关闭路径，不格式化逐帧Console日志。

新增静止World/Bounds零重算、父节点修改不影响兄弟子树、负缩放Bounds测试；
LOD快照与旧API逐项一致、无效LOD/Chunk、销毁、过期Range测试。
Debug完整构建成功。相关16项CTest通过：TransformHierarchy、ScenePickingPolicy、
PlayModeIdentity、EditorPlayModeController、ModelInstance、ChunkPriorityCalculator、
ChunkDemandSet、FrameDiagnostics、ModelRuntimeResourceReference、GpuPageAllocator、
ChunkResidencyManager、GpuMeshResidency、MeshletVisibility、HiZOcclusionController、
VulkanBufferPagePool、SceneRestoreTransaction。
原Reparent、删除/Undo、Play生命周期与Picking策略测试保留，不代替实际UI验收。

## 真实验证状态

新版本日志`D:/pro/Demo/Logs/SenTwinEditor-20261015-092948.log`。
测试Scene保持原SHA256 `7F07867E653C9E74F34E5B9D4C9FFCE993DFB5D8CDE50D8D909AC6CFE2807D81`。
用户上次将Scene/Game改为同组标签，初始仅Scene可见；旧双视口移动数据不是本轮
等条件A/B。用户完成镜头移动/缩放并确认“移动完成”。运行中窗口从1920×1032
变为1282×752，视口随之缩小；不把此变化或可见Chunk减少归为代码优化收益。

以下是真实Trace的两个短窗口，单位ms，P95样本不足20帧，不能代表长期尾延迟：

| 项目 | 静止09:35:08，17帧 P50/P95/Max | 移动09:34:53，10帧 P50/P95/Max |
| --- | --- | --- |
| 完整帧 | 299.216/317.515/317.515 | 535.077/545.875/545.875 |
| Transform/Bounds | 5.144/6.549/6.549 | 3.770/3.919/3.919 |
| Visibility候选 | 0/0/0 | 124.586/130.540/130.540 |
| Visibility总计 | 6.589/7.389/7.389 | 129.055/134.969/134.969 |
| Demand总计 | 206.205/229.485/229.485 | 163.260/169.436/169.436 |
| References总计 | 0.123/0.174/0.174 | 0.101/0.127/0.127 |
| 材质准备 | 静止缓存命中 | 108.206/112.615/112.615 |
| 批次准备 | 静止缓存命中 | 61.639/65.778/65.778 |

两个窗口World/Bounds重算、ProxyNode更新、ProxyChunkBounds重算均为0。
移动窗口仍扫描13625节点/帧，但不进行对象World/Bounds重算；引用重建0，
Demand候选复制0，成员缓存命中，只有相机几何失效。
移动窗口LOD状态复用平均3129.3次/帧，实际Draw平均650.8次/帧，
Indirect Command平均2687.9条/帧；静止对应634.35/3655.24。
候选数量与历史双视口不同，不按276→125ms计算收益百分比。
实际代码消除了每个LOD重复验证，但等条件旧/新移动路线A/B尚未验证。

画面已确认sx1 Render Ready，全景建筑/道路/管线可见；用户完成近距离/缩放检查。
Validation开启，本轮完整日志未发现error、VUID或Validation Error。
09:37:17正常关闭：PendingAssetLoads/ModelUploads/TextureUploads均为0，
Timeline=41，GPU drain wait=76.769ms，Preview barrier Result=0，资源在
ImGui/Device前释放。用户关闭时保存Scene，文件SHA256仍与运行前相同。

## 尚未验证与下一步

- 自动UI尝试编辑根位置未实际改变数值，UndoCount=0；不冒充单对象/父级Transform实测。
- 父子局部更新、负缩放、Reparent、删除/Undo、Play生命周期和Picking有自动测试覆盖；
  本轮未完成对应真实UI矩阵，双视口与仅Scene等条件对照也未完成。
- 当前移动主要开销仍为Demand、Visibility候选、材质和批次准备；静止Demand仍显著。
  本轮没有修改这些算法，也没有宣称1 FPS问题整体解决或已达到30/60 FPS。
- 后续可单独诊断相机变化导致的材质/批次准备失效，不能在本步混入新优化。

手动验收：移动镜头和近距离查看；点击选择与Picking；修改一个物体并Undo；
修改父级确认只影响子树；删除sx1再Undo；分别显示Scene/Game和仅Scene比较。
不保存临时实验，确认画面/材质/层级正确后再决定下一轮。

上一轮最终关闭已确认：09:24:42 Timeline=807，drain wait=260.859ms，Preview
barrier=0，资源在ImGui/Device前收尾。没有将这一记录冒充第六步最终关闭。

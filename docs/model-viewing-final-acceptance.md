# 模型显示后查看性能：最终验收（2026-10-15）

本轮只验收与记录，不新增渲染、LOD、可见性或导入算法。尚未执行的项目不判通过。

## 测试隔离与环境

- CPU：AMD Ryzen 7 5800H，8核16线程；内存34204610560 bytes。
- GPU：NVIDIA RTX 3060 Laptop，Windows驱动32.0.16.1074。
- 生成器：VS2022，Windows x64。Debug启用KHRONOS Validation；Release依源码
  NDEBUG分支不请求该Layer，仍以实际启动日志核验。
- 独立副本：`build/model-final-acceptance-20261015/Acceptance.project`，新ProjectUuid
  `d38954b7-2c1e-40ef-bfea-626b523e5451`。复制Assets与必要Artifact，不复制原项目
  Logs/Temp/删除事务，不保存测试操作到原Demo；资源UUID保留。
- sx1：13625节点、7161 Mesh、7193 Chunk、8247 LOD、约184万三角形；模型UUID
  `486a4f97-fa57-5ffe-adf4-52ef19cdaf6c`。
- 项目设置：VSync/MSAA1、AutomaticLOD、Meshlet、Hi-Z均保持开启。
- Trace分位数来自现有固定256帧窗口；各阶段采用独占计时，总计先逐帧相加再取分位数，
  不相加P95。FPS优先引用实际Benchmark样本，不把1000/P50冒充平均FPS。
- 编译期间的数据不进入稳定性能对照；不同配置、视口、相机及可见数量分开报告。

## 各轮修改复核

| 部分 | 实际修改与正确性边界 | 已有实测证据 |
| --- | --- | --- |
| 引用 | 实例绑定版本、Pending版本、Warm拓扑版本；身份集合不拥有GPU对象；Preview沿用事件路径 | 历史References P50 258.452→0.088ms，非严格相机A/B |
| IndexedFallback | 纯收集不提前绑定；真实提交完整绑定；CommandBuffer内状态，不跨Pass假定有效 | 历史PipelineBufferBind 98.179→2.871ms；Draw1716、Indirect5917均不变 |
| Demand | 原工作集复用成员、几何值与索引排序；历史权重、预算、上传每帧推进 | 历史Demand443.652→179.545ms；候选复制及静止几何求值归零 |
| Residency | 单次实时分配查询与完整Range身份比较，PageId数值索引 | 页面探测229002→35965/帧；不缓存上一帧有效性 |
| Visibility | 材料签名按绑定版本；成员作用域、相机/视口、World/Bounds、Range/LOD与Hi-Z独立依赖 | 历史Key约75→9ms；对象几何改变仍可能全工作集求值 |
| Transform/Proxy | 沿用dirty子树和last_updated_nodes；新增重算计数；候选内LOD共享短期驻留值 | 真实镜头移动World/Bounds/Proxy重算0；仍扫描13625节点 |
| InFlight/退休 | 每提交建立帧槽lease，Fence完成仅释放对应槽；退休前查实时引用，按epoch/预算释放 | 历史删除、Undo恢复、正常关闭记录；本轮组合矩阵另记 |

历史收益详见model-reference-maintenance、model-command-record-diagnostics、
model-demand-lod-optimization、model-step-five-acceptance、model-motion-local-update。
这些是不同轮次的局部实测，不能将百分比连乘，也不能把历史数据当本轮Release结果。

## 本轮执行状态

- SenTwinEditor Debug构建成功。
- 相关CTest 18/18通过（2.00秒）：TransformHierarchy、ScenePickingPolicy、PlayModeIdentity、
  EditorPlayModeController、ModelInstance、ChunkPriorityCalculator、ChunkDemandSet、
  FrameDiagnostics、ModelRuntimeResourceReference、GpuPageAllocator、ChunkResidencyManager、
  GpuMeshResidency、MeshletVisibility、ViewRenderPolicy、HiZOcclusionController、
  VulkanBufferPagePool、ModelDeleteLifecycle、SceneRestoreTransaction。
- Release构建及本轮真实操作记录待补充；构建期间不下性能结论。
- 补充CTest 4/4通过（15.57秒）：GameObjectSubtreeSnapshotClone、LodResidencyController、
  AssetRegistry、ModelArtifact，合计本轮22/22。测试没有代替真实资源替换/Reimport。

## 已知独立问题与未覆盖边界

- sx1导入/加载、Undo后的GPU重新上传仍可能耗时几十秒到数分钟，不属于静止查看优化已解决项。
- Project模型Preview曾显示Failed，与场景Render Ready分开记录。
- 材质/批次准备在移动镜头时仍可能显著；对象变化的Demand几何尚非逐对象局部更新。
- 静止ModelNode dirty扫描仍存在，不宣称零遍历或完整热路径零分配。
- MeshletIndirect、DirectFallback容量溢出、Legacy以及透明/负缩放组合，不能仅由
  sx1主要IndexedFallback路径或策略单测宣称真实GPU全覆盖。

## 手动验收顺序

1. 加载完成后保持模型和镜头静止，确认Render Ready与完整画面，不将加载帧计入。
2. 连续移动/旋转，靠近与远离LOD边界；绕建筑检查遮挡恢复，不得把空天空帧作为收益。
3. 对比双视口与仅Scene，Resize、隐藏再恢复，确认画面没有拉伸残留或丢失。
4. 在副本中修改Transform、父级、Active，再Undo/Redo，确认选择/Picking与Bounds一致。
5. 获许可后删除sx1实例，确认候选归零；Undo恢复稳定ID与完整画面，再Redo/Undo。
6. 获许可后替换资源和Reimport副本模型，确认旧Generation不会提交，素材UUID保持正确。
7. Play/Stop、Scene/Project切换并关闭，检查Runtime恢复及GPU退休日志，不保存临时操作。
8. Debug + Validation与Release无Validation分别执行、记录，不把单测替代上述真实UI检查。

# sx1 命令记录诊断（2026-10-14，仅测量）

## 范围和口径

本步只增加可关闭的计时与计数，没有修改导入、资源引用缓存、Chunk/LOD、
可见性、绘制决策或 GPU 退休规则。继续使用 `SENTWIN_FRAME_DIAGNOSTICS=1`，
Trace 每5秒报告，不新增逐帧Console消息。关闭时不读计时时钟、不格式化报告。
各 Scope 是独占时间；子阶段从父阶段扣除。完整帧所有阶段和残差相加，测试检查
不丢失/重复时间、热路径零堆分配、计数数量和5秒报告限制。

**新增分区后 CommandRecordExclusive 只剩约3ms，不是把原244ms优化成了3ms。**
原时间现在主要分布在 PipelineBufferBind、DrawTraversal、IndexedCommandRecord、
DrawGuardPreparation 和 Scene/Game ModelRecordExclusive。不能直接相加各阶段P95；
P50之和也不是整个命令记录的P50。

新增阶段：

- MaterialBinding：材质纹理需求、居民资源解析、UV和Descriptor key准备；
- DescriptorLookup：完整句柄缓存查找，以及轻量touch_descriptor查找；
- DescriptorCreate：分配Descriptor、UV Buffer/Memory、写入和GPU Descriptor更新；
- DrawGuardPreparation：每帧估算和临时Indexed Key集合；
- CullCommandRecord：剔除候选准备、Barrier、Compute命令记录；
- DrawTraversal：提交检查/去重、Indexed Fallback收集、PushConstant、直接/间接提交；
- IndexedCommandRecord：Fallback命令展平、拷贝、间接命令提交；
- PipelineBufferBind：批次Pipeline/Texture Descriptor/Vertex/Index绑定，包含Vulkan
  API、驱动和Validation CPU开销，不是GPU执行时长；
- LegacyCommandRecord：非Chunk模型的Submesh直接路径；
- SceneModelRecordExclusive/GameModelRecordExclusive：execute中未分类的工作，包括
  临时容器析构；不是该视口整个Pass的包含式总时间。

实例矩阵计算和实例数据复制仍计入 InstanceUpdate；最终版本还补计了Cull准备中
每帧发生的实例拷贝。Counter InstanceReuse/InstanceUpdate表示批次的矩阵复用/更新，
**InstanceReuse不能证明本帧没有Buffer复制**。各阶段并非只来自同一个父级：
移动时MaterialBinding发生在原BatchPreparation内部；轻量DescriptorTouch也在该父级。
它们不是静止时原244ms的额外组成部分。

计数报告 `FRAME_RECORD_COUNTER` 包括两视口execute次数、布局验证、可见Chunk、
缓存批次touch、Guard/Cull/提交批次、Indexed批次、Legacy Submesh、材质查询、
Descriptor命中/未命中/GPU更新。轻量touch只更新CPU使用帧，不做GPU Descriptor更新。

## 第一轮真实 sx1

日志 `D:/pro/Demo/Logs/SenTwinEditor-20261014-172656.log`。
Demo/New Scene.scene，模型UUID `486a4f97-fa57-5ffe-adf4-52ef19cdaf6c`，13625 Node，
7161 Mesh；RTX 3060 Laptop，Debug，VK_LAYER_KHRONOS_validation。
真实窗口已确认Render Ready。1920×1032窗口，Scene约572×600，Game645×506。
相机矩阵与上一阶段不完全相同，不能据此认定完整帧性能改进。

### 静止双视口，17:30:54，7个真实帧

| 阶段（独占ms） | P50 | P95 | Max |
| --- | ---: | ---: | ---: |
| Pipeline/Buffer绑定 | 126.143 | 135.418 | 135.418 |
| 提交遍历/分组/命令记录 | 64.398 | 70.065 | 70.065 |
| Indexed命令展平与提交 | 18.226 | 18.760 | 18.760 |
| Draw Guard准备 | 17.327 | 18.898 | 18.898 |
| Scene模型剩余 | 9.935 | 11.122 | 11.122 |
| CommandRecord剩余 | 2.944 | 3.250 | 3.250 |
| Game模型剩余 | 0.801 | 0.838 | 0.838 |
| Cull命令准备 | 0.739 | 0.939 | 0.939 |
| Legacy | 0.0013 | 0.0017 | 0.0017 |
| 完整帧 | 809.554 | 834.080 | 834.080 |
| References（含InFlight） | 0.0834 | 0.0919 | 0.0919 |

此版本完整材质句柄解析/缓存查找/创建/更新为0；轻量touch尚包含在BatchPreparation
10.192/10.921/10.921ms中。最终版本分离该查询，不能把旧表0读作没有任何Descriptor查询。
批次命中14/未命中0，引用重建0/复用14，ModelReadyFrames=7。
每帧Scene/Game各execute一次；DrawLayoutCheck、VisibleChunkVisit、CachedBatchTouch、
GuardBatchVisit、CullBatchVisit、SubmitBatchVisit均7495；IndexedBatchVisit=2075；
LegacySubmeshVisit=0。上述是多次遍历计数，不能相加当作唯一资产数。

### 用户移动镜头，17:36:08，2个变更帧

用户响应请求在Scene移动镜头；此窗口不是仅凭Context=15推断的Resize窗口。
采样少，只能诊断，不能当作稳定长时P95或标准相机轨迹基准。

| 阶段（独占ms） | P50 | P95 / Max |
| --- | ---: | ---: |
| 材质纹理需求/句柄Key解析 | 211.405 | 224.948 |
| 批次准备（扣除新增子计时） | 122.616 | 129.931 |
| Pipeline/Buffer绑定 | 98.808 | 108.317 |
| 提交遍历/分组 | 51.480 | 60.106 |
| Scene模型剩余 | 22.291 | 23.492 |
| 实例更新 | 18.277 | 19.373 |
| Indexed命令记录 | 15.821 | 17.940 |
| Draw Guard准备 | 14.083 | 15.574 |
| 完整句柄Descriptor查找 | 5.405 | 5.617 |
| Descriptor创建 | 0 | 0.647 |
| 完整帧 | 1402.790 | 1436.776 |
| References含InFlight | 0.0862 | 0.0976 |

Scene/Game每帧各1次，批次每帧命中1/未命中1，引用重建0/复用2。
可见Chunk/Guard/Cull/提交批次每帧5691，材质查询5123，句柄Descriptor命中5122、
未命中1、GPU更新1。Game仍复用批次；Scene可见列表变化使布局缓存失效。
外围Visibility约354ms、Demand/LOD约441ms，保持现有算法，没有在本步处理。

## 根据代码和实测的最小后续方案（诊断阶段未实施）

1. 静止路径首先验证并消除IndexedFallback收集阶段的无实际Draw绑定。
   当前第一轮batch遍历先绑定Pipeline、Descriptor、Chunk Buffer并写PushConstant，
   然后收集Indexed命令，之后Indexed批次再绑定一次才提交。按实际提交路径延后绑定，
   不重写LOD/Hi-Z/可见性；必须验证Meshlet和直接fallback仍有正确实例绑定与材质。
2. 移动路径复用已有材质解析/Descriptor体系。把不变材质的纹理需求、UV和已解析句柄
   按材质/纹理绑定Generation复用，而不是因可见列表顺序变化重新为数千条目生成Key。
   每帧使用touch、纹理版本变化和延迟退休继续推进，不增加持有GPU资源的新永久缓存。
3. 然后考虑按既有布局版本复用DrawGuard Key集合、Fallback静态分组，并保留每帧
   submission去重、实例/命令Range更新和容量检查。不能先删除安全检查求速度。

Debug+Validation可能放大Vulkan调用成本。Release或关闭Validation的对照未执行，
不能把126ms当作所有发布配置的固定成本，也不能承诺减少绑定后获得相同收益。
只测量，不宣称流畅目标完成。本步没有修改Scene、导入器或正式绘制算法。

## 最终计时边界复核

日志 `D:/pro/Demo/Logs/SenTwinEditor-20261014-213324.log`，21:35:22静止双视口7帧。
沿用用户移动后的观察相机；Game诊断UI关闭（画面约645×563），可见集合不同，
不能与第一轮7495条目的数字比较成优化收益。

| 阶段（独占ms） | P50 | P95 / Max |
| --- | ---: | ---: |
| PipelineBufferBind | 96.628 | 98.463 |
| DrawTraversal | 48.787 | 49.660 |
| IndexedCommandRecord | 14.173 | 14.383 |
| DrawGuardPreparation | 13.874 | 14.018 |
| SceneModelRecordExclusive | 7.746 | 8.392 |
| DescriptorLookup（含touch） | 4.805 | 4.912 |
| BatchPreparation | 4.016 | 4.152 |
| CommandRecordExclusive剩余 | 2.522 | 2.611 |
| GameModelRecordExclusive | 0.735 | 0.815 |
| CullCommandRecord（扣除复制） | 0.711 | 1.288 |
| InstanceUpdate（含Cull复制） | 0.594 | 0.837 |
| MaterialBinding / DescriptorCreate | 0 | 0 |
| 完整帧 | 725.457 | 733.536 |
| References含InFlight | 0.0729 | 0.0815 |

每帧布局验证、可见Chunk、缓存touch、Guard/Cull/提交遍历均5917，Indexed批次1716。
DescriptorHit=5917、Miss=0、GPU Update=0。两视口各execute一次，批次命中2/未命中0，
引用重建0/复用2。真实窗口已确认sx1 Render Ready，未编辑或保存Scene。

两次Debug构建成功；最终6/6相关CTest通过（FrameDiagnostics、ModelInstance、
ModelRuntimeResourceReference、ChunkResidencyManager、GpuMeshResidency、TextureResidencyManager）。
测试不能替代GPU运行；两轮真实日志均启用Validation。用户移动样本来自第一轮，
最终版本只复核静止和补充计时边界，没有重复同一相机轨迹。

最终版本21:38:15正常关闭，GPU Upload drain完成（Timeline=41），GPU barrier Result=0，
进程已退出；两轮日志均未发现error/VUID。源Scene文件长度3428、修改时间
2026-10-13 17:20:14保持不变，没有Git提交。用户观察相机由原有Editor Session保存，
没有写入Scene。完整性能优化、固定相机轨迹长时间统计和Release对照仍未完成。

## 2026-10-14 IndexedFallback 绑定延后与页绑定复用

本节只实施上述方案第1项，不实现材质缓存、Transform/Bounds、分组缓存或
Demand/LOD/Visibility/Hi-Z 优化。引用维护未改动。

### 路径核对与状态规则

| 路径 | 收集/提交行为 |
| --- | --- |
| IndexedFallback 收集 | 仅生成命令和分组，保留原有去重、Range、容量检查与实例写入；不记录图形绑定和 PushConstant |
| ChunkIndexedIndirect 提交 | 绑定所需 Pipeline/Descriptor 与页 Buffer；显式设置实例模式 PushConstant，再提交原命令 |
| MeshletIndirect | submission 成功后绑定原 Chunk Buffer、材质和 Pipeline，显式设置实例模式后 Draw；不删除绑定 |
| DirectFallback（实例/溢出） | submission 成功后绑定完整 Chunk 状态；实例路径使用实例模式，溢出路径使用原对象 PushConstant |
| Legacy Submesh | 保留原网格绑定、材质/Pipeline、对象 PushConstant 和 Draw，只有诊断计数变化 |

Instance Buffer Binding 1 有效性检查、兼容实例和 Compute → Graphics 恢复均保留。
Pipeline/Descriptor 的已有本地状态只用于本次 execute 的同一 Layout；返回 Graphics
Pass 时仍显式绑定 Pipeline、两套 Descriptor 和实例 Buffer。新增 ModelDrawBindingState
仅在最后连续 Indexed 提交区间内保存 Buffer/Offset/IndexType 值，开始时未知，绝不跨
CommandBuffer/RenderPass/Layout 继承 Chunk offset 或资源所有权。

修改涉及 VulkanModelDrawPass.cpp、GpuMesh.cpp、FrameDiagnostics.h、新的纯值
ModelDrawBindingState.h 及 MeshletVisibilityTests。未修改 VulkanRenderer 引用缓存、
提交分组/去重规则、索引地址、LOD 决策或退休机制。

### 真实 sx1 Debug + Validation A/B

同一天、同一 RTX 3060 Laptop、Demo 项目、sx1 UUID
`486a4f97-fa57-5ffe-adf4-52ef19cdaf6c`。两次均最大化 1920×1032、Scene 约572×600、
Game 约645×563，诊断 UI 关闭，静止双视口；没有操作相机、修改或保存 Scene。
沿用同一 Editor Session，画面位置经实际截图检查一致；未额外导出跨进程相机矩阵
哈希，也未控制其他系统进程，因此不能称为严格硬件隔离基准。

基线先增加相同实际调用计数再构建，未先优化；日志为
`D:/pro/Demo/Logs/SenTwinEditor-20261014-215043.log`。
优化日志为 `D:/pro/Demo/Logs/SenTwinEditor-20261014-215451.log`。
两次日志均明确启用 `VK_LAYER_KHRONOS_validation`。

代表窗口：基线21:53:06，7帧；优化21:58:03，8帧。低 FPS 下每个5秒窗口样本少，
P95 等于 Max，不当作长时间 P95。后续稳定窗口仍保持相同绑定/Draw 计数。

| 独占 CPU 阶段 ms | 基线 P50 | P95 / Max | 优化 P50 | P95 / Max |
| --- | ---: | ---: | ---: | ---: |
| PipelineBufferBind | 98.179 | 108.272 | 2.871 | 2.968 |
| DrawTraversal | 49.982 | 56.876 | 36.518 | 38.467 |
| IndexedCommandRecord（扣除绑定） | 15.059 | 16.005 | 16.535 | 17.420 |
| References（含 InFlight） | 0.0748 | 0.0887 | 0.0837 | 0.1244 |
| 完整帧 | 725.428 | 772.910 | 632.634 | 769.566 |

绑定 P50 减少约95.3ms；完整帧 P50 减少约92.8ms（约12.8%），不是计时重分类。
PushConstant 在两版均不算入 PipelineBufferBind，Indexed 的实例模式恢复在实际
提交阶段执行，其开销仍计入 IndexedCommandRecord。优化窗口 Events Max 125ms、
Demand/LOD Max 498ms，完整帧尾部仍波动，不能宣称 P95 稳定改善或已解决流畅性。

| 实际记录的调用/命令（每宿主帧，合并两视口） | 基线 | 优化 |
| --- | ---: | ---: |
| Pipeline Bind | 1796 | 72 |
| Descriptor Bind | 6132 | 1568 |
| Vertex Buffer Bind | 7639 | 14 |
| Index Buffer Bind | 7633 | 6 |
| 模型 Draw API 调用 | 1716 | 1716 |
| 间接命令条数 | 5917 | 5917 |
| 纯收集批次 | 0 | 5917 |
| SkippedBindingCalls | 0 | 15252 |

计数紧贴 ModelDrawPass/GpuMesh 实际 vkCmd 调用，含其兼容实例、Compute/Graphics
恢复，不代表整个 Renderer 的所有绑定。间接命令是提交的命令记录数，不是 GPU
执行后的三角形/Primitive 数。SkippedBindingCalls 保守统计取消的两个收集 Buffer
绑定和提交页 Buffer 复用；不把未执行的 Pipeline/Descriptor 分支猜算为跳过数。
实际调用差值合计每帧减少21540次绑定，其中15252次为 Buffer 绑定。

两视口 execute 各1次；可见/提交批次5917、最终 Indexed 批次1716；材质解析0，
Descriptor touch 5917、Miss/Update=0。批次命中2/重建0，引用重建0/复用2；
所以没有用减少可见对象、Draw 数或引用回归换取收益。

### 正确性与未验证边界

Debug 构建成功，8/8相关 CTest（MeshletVisibility、FrameDiagnostics、ModelInstance、
ModelRuntimeResourceReference、ChunkResidencyManager、ViewRenderPolicy、
HiZOcclusionController、VulkanBufferPagePool）通过。新增测试覆盖 collection emitter
不触发、实际提交 emitter、Buffer/Offset/IndexType 复用与 reset、独立命令缓冲状态、
负缩放/双面 Pipeline 分组身份以及 Draw 地址/数量；原 Meshlet 双面与 Range 测试保留。
这些是纯策略/值状态测试，不冒充实际 Vulkan 全路径集成测试。

真实运行已检查 Scene/Game 中 sx1 Render Ready 和相同可见建筑/纹理。两次完整日志
未发现 error/VUID；两次正常关闭完成 Timeline=41 drain，优化 wait=49.307ms，
Preview GPU barrier Result=0，进程退出。Scene 长度3428、修改时间
2026-10-13 17:20:14不变。

此 sx1 稳定配置实际主要走 IndexedFallback；未在真实 GPU 中专项强制覆盖
MeshletIndirect、容量溢出 DirectFallback、Legacy、透明/负缩放全组合。
它们只完成代码核对和相关策略/值测试，不宣称真实全路径验证完成。
未执行 Release 或关闭 Validation 对照、移动相机 A/B、删除/Undo 本轮专项复测。

剩余静止主要瓶颈：Demand/LOD约444ms、Visibility约77ms、提交遍历约37ms，
仍约1.6 FPS。材质解析在相机变化时的历史瓶颈仍未处理。本步到此停止。

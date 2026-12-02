# 材质与间接命令准备优化（2026-10-20）

## 真实路径与范围

`VulkanModelDrawPass::execute` 的 Chunk 静态批次命中后，本来就不再调用
`ModelInstance::material` / `VulkanTextureSystem::request_material`。
重复成本来自每批次 `touch_descriptor`、Draw Guard 中的字符串分组集合、
IndexedFallback 的临时分组 Map、命令 Vector 及再次展平/全量 memcpy。

本轮没有新建材质、Residency 或 Renderer 系统。Legacy Submesh 仍保留原有
逐 Submesh 材质解析/请求路径；它不属于 sx1 当前的 Chunk 命中路径，未在本轮
建立第二套 Legacy 材质缓存。不能宣称所有材质路径都已零解析。

## 修改与失效边界

- `DrawBatchLayoutCache` 保存现有 `ChunkIndexedBatchKey` 对应的分组编号、
  提交元数据和唯一 Descriptor 列表。Guard 与收集阶段复用整数分组，不再每帧
  构建字符串键和分组 Map。分组等价关系不变。
- 静态布局仍依据既有材质/资源/可见 Draw Item 签名及 Texture Binding Generation
  失效；额外纳入四种 Pipeline 句柄和 Pipeline Layout。纹理完成上传/替换、Range
  Generation、LOD 和绕序变化继续使用现有通知与签名。
- Descriptor 每帧仍推进使用记录，但每个视口对同一 Descriptor 只 touch 一次。
  `collect_descriptors` 实际回收描述符时补充 Binding Generation 递增，防止隐藏
  视口恢复后继续使用已被回收的句柄；原有 cooldown/资源回收规则未更改。
- `IndexedCommandPreparation` 仅维护 CPU 命令及整数映射。稳定输入复用展平布局；
  indexCount、instanceCount、firstIndex、vertexOffset 或 firstInstance 改变时更新
  对应命令；Fallback 成员/组顺序改变时重排。保留首次实际入队的组顺序及组内顺序，
  不是按静态分组编号重新排序 Draw。
- `MappedIndirectCommandUpdates` 按交换链 image slot 和绝对命令 offset 维护 CPU
  shadow。槽的 Fence 已完成后才能写；只复制不同或未知的命令范围。Scene/Game 的
  命令偏移移动或覆盖会按实际内容处理，不能直接套用另一个视口的结果。
- Compute 会写共享 Indirect Buffer。每次记录 Meshlet Compute 输出时，精确使该槽
  对应命令范围的 CPU shadow 失效；后续主机写入不能信任 GPU 写入前的 shadow。
  Buffer 重建清空全部 shadow。没有新增 GPU 所有权，也没有跳过退休或完成检查。
- 保留已有 Compute→Indirect Barrier。HOST_COHERENT 的主机写在 QueueSubmit 前
  完成并使用提交时 host→device domain operation；不在活动 Render Pass 中插入
  非法 HOST-stage Barrier，也不增加同步等待。
- 每次绘制调用/Pass 初始绑定及 Compute→Graphics 恢复保持原样。
  Pipeline/Descriptor 和页 Buffer 状态只在当前录制路径内复用，不跨 Pass。
  MultiDrawIndirect、DrawIndirectCount、KHR 分支及兼容循环的能力检查未改。
  Draw Item 重复提交检查、Range/容量检查和 DirectFallback 未删减。

## 诊断与成本

沿用 FrameDiagnostics 独占阶段及原始样本：StaticBatchBuild、InstanceUpdate、
CommandRecordExclusive / CommandRecordTotal、HostFrame、MaterialLookup、
DescriptorHit/Miss/Update、ModelDrawCalls、ModelIndirectCommands 和绑定次数。

新增低频 Trace 计数：IndirectLayoutBuild、IndirectLayoutReuse、
IndirectCommandChanged、IndirectUploadBytes。布局命中仍需访问实际入队命令并比较
五个字段；不是零遍历。CPU shadow 增加内存，其上限由现有命令容量决定；不把
上传字节下降等同于显存下降，也不把缓存命中率代替完整帧收益。

## 验证说明

`SenTwinIndexedCommandPreparationTests` 覆盖稳定容量/布局复用、五字段变化、
混合路径成员变化、空结果、实际首次组顺序、三帧槽隔离、GPU 写入失效、视口偏移、
重建，以及 200 帧变化输入与非缓存参考结果逐命令比较。
既有 MeshletVisibility 测试继续覆盖设备能力、提交去重及绑定状态策略。

### 构建与正确性

- Debug Editor 构建完成：`build/indirect-preparation-debug-build.log`、
  `build/indirect-preparation-debug-final.log`。相关 CTest **11/11**，1.29 s：
  `build/indirect-preparation-debug-ctest.log`。
- Release Editor 及相关目标构建完成：`build/indirect-preparation-release-build.log`。
  Release 相关 CTest **4/4**，0.18 s：`build/indirect-preparation-release-ctest.log`。
- Release Editor component 安装布局校验通过：
  `build/indirect-preparation-release-install.log`；安装目录与构建目录 exe 的
  SHA256 相同：`40DCD1DE872883E9C2FFF85419581AB8BC42C0A3BC19603278471230AD9FC98D`。
- 实际 Debug GPU 检查：独立 fixture 的
  `Measurements/Debug-small-20261020-153005`。Validation layer 已开启；
  MultiDrawIndirect 和 Vulkan 1.2 DrawIndirectCount supported/enabled 均为 true。
  小模型执行中出现 Meshlet、IndirectCount 和 Chunk IndexedFallback；退出码 0，
  stdout/stderr/Trace 未发现错误/VUID，GPU Shutdown barrier Result=0。
  稳定窗口 CPU 命令布局复用约 98.4%，其余路径变化仍重建；间接上传并非假定恒为零，
  后续几个 Trace 块约 12.38～12.57 bytes/frame，覆盖成员变化/Compute 污染后的恢复。
- 无 MDI 硬件、KHR Count 分支、纯 Direct 容量溢出只保留代码与已有策略测试覆盖，
  没有声称本轮逐一在真实设备上触发。

### Release 测量约定

沿用独立 `Measurement.project`、Release 正式安装目录、Scene 单视口、固定
1280×720 RT、相机 `[7,750,2100,0,-0.32]`、同一 sx1/材质/设置、预算缓存开启。
静止/既有受控移动路线分开；构建结束后采样，不并行编译。每组进程内预热后取三个
连续至少 60 秒窗口，不冒称三次独立冷启动。Release 不请求 Validation。

第一次 `Release-sx1-20261020-153116` 中出现 SelectionHighlightDraw（15:33:18～
15:33:29），已保留原始证据并添加 invalid-run.json，禁止分析器将其作为等条件对照。
重新采样的数据另列。背景程序、时段和 CPU/GPU 调度仍可能不同；历史 13:27/13:35
基线早于上轮动态实例优化，因此历史差值包含累计改动，不是本轮单独归因的 A/B。

自动测试及日志正常不证明真实画面完整；未执行的多视口/隐藏恢复/材质更换、回退硬件
及鼠标交互仍需手动验收。

### 实测结果与条件筛选

数据目录位于 `build/model-measurement-20261019/Measurements/`：

- 静止重测 `Release-sx1-20261020-153929`：自动聚合三窗口；采用窗口 1、2，
  第 3 窗口末尾又出现少量高亮绘制，排除。`qualification.json` 记录筛选依据。
- 移动 `Release-sx1-moving-20261020-154643`：启动时模型处于选中状态，产生
  7194 个轮廓 Draw，导致总 Draw 达到 9185/frame。通过 computer-use 技能只在
  独立 Editor 的 Hierarchy 空白处清除选择，未修改/保存 Scene 或资产，鼠标留在
  Hierarchy。清除前及过渡的窗口 1、2 排除，只采用窗口 3。
- 自动分析器的 `summary.json` 中 `valid_windows=3` 仅表示原始样本结构/时长
  有效，不代表上述交互条件验收通过；必须连同 qualification.json 阅读。
  **最终采用静止两个窗口、移动一个窗口，不声称取得了每组三个干净窗口。**
- UI 截图直接确认当前安装版的 sx1 全景在选中/清除选择后均有显示，未发生整模型
  消失；这是远景基本显示检查，不等于每个 Mesh、近景/遮挡和所有 Pass 的画面验收。
  可见 Scene 区域约 673×378，应用截图 1920×1080，RT 固定 1280×720。

下表单位 ms，单元格为 **P50 / P95 / Max**，各阶段是独占/逐帧合计后再求分位数。
CommandRecordTotal 包含 Visibility 等子阶段；不能再把这些分位数相加。

| 采用窗口 | 样本 / 实际 FPS | HostFrame | StaticBatchBuild | Dynamic（InstanceUpdate） | CommandRecordTotal | CommandRecordExclusive |
| --- | --- | --- | --- | --- | --- | --- |
| 静止 1 | 1323 / 22.04 | 44.561 / 50.147 / 90.888 | 0 / 0 / 0 | 0.212 / 0.248 / 0.554 | 11.524 / 13.953 / 58.748 | 0.755 / 0.960 / 47.747 |
| 静止 2 | 1320 / 21.99 | 44.097 / 52.409 / 88.832 | 0 / 0 / 0 | 0.213 / 0.260 / 0.503 | 11.320 / 14.119 / 36.152 | 0.771 / 0.968 / 24.938 |
| 移动 3 | 698 / 11.63 | 84.925 / 92.367 / 118.764 | 0 / 0 / 0 | 0.207 / 0.242 / 0.317 | 43.985 / 46.945 / 70.183 | 0.787 / 0.930 / 24.978 |

采用窗口的工作量：

| 项目（每宿主帧） | 静止 / 移动 |
| --- | --- |
| 模型实际 Vulkan Draw API 次数 | 1990 / 1990 |
| 分类总 Draw（含网格，不含高亮） | 1991 / 1991 |
| Indexed 间接命令数 / CPU 实例数 | 7193 / 7193 |
| 布局复用 / 重建 / 命令变化 | 1 / 0 / 0 |
| 材质解析 / Descriptor 更新 | 0 / 0 |
| Descriptor 使用查询 | 360 / 360（历史为 7193） |
| Instance / Indirect 上传字节 | 0 / 0 |

静止绑定计数为 Pipeline 85、Descriptor 1797、Vertex Buffer 9、Index Buffer 6
次/frame。唯一 Descriptor 只有 360 不代表可以只绑定 360 次：保留原有 Draw 顺序
后，材质往返切换仍需要绑定。本轮不通过改变透明排序或跨 Pass 假定状态来减少它。

历史 13:27 静止 HostFrame P50 为 60.839～63.408、CommandRecordTotal 为
24.772～26.033、InstanceUpdate 为 0.613～0.630、FPS 15.35～16.02；
历史 13:35 移动为 102.606～102.914、58.236～58.792、0.587～0.590、FPS 9.57～9.59。
本次现状更快，但历史早于动态实例优化，且后台从 Chrome 18 / Unity 3 / Crossfire 1
变为主要 Chrome 14，不能将累计差值全部归给本轮，也没有同一 exe 的关闭缓存 A/B。

进程峰值（包含加载，非稳定缓存自身占用）：静止 Private 4544.39 MiB、Peak WS
3081.02 MiB、进程 VRAM 1440.08 MiB；移动分别 4520.61、3120.82、1440.05 MiB。
不宣称显存下降或无内存回归；shadow 与映射表确有 CPU 内存成本。

两组均正常退出 0，日志未发现错误/VUID；Release 没有请求 Validation。
关闭时上传队列 drain 完成、GPU Shutdown barrier Result=0。采样期间没有并行编译。

## 剩余瓶颈与手动验收

- Residency P50 仍约 23.0～23.3 ms；移动 Visibility 约 34.5 ms、Budget 约
  5.55 ms。静止 IndexedCommandRecord 约 1.03 ms、DrawTraversal 约 3.90 ms，
  仍包含必要的提交/去重和字段比较，不是零工作。
- 选中整模型额外产生约 7194 个轮廓 Draw，是独立的额外成本，本轮没有优化该路径。
- 约 22 FPS 静止、11.6 FPS 移动仍不属于 30/60 FPS 流畅查看。移动样本只有一个
  干净窗口，结论置信度低于三窗口重复采样。
- 未真实验收：多视口/Pass 组合、隐藏超过 Descriptor cooldown 后恢复、材质/纹理
  替换、Reimport、Resize/最小化、纯 Direct 溢出、无 MDI/KHR 回退设备。

手动清单：

1. 打开 sx1，静止、移动和近距离查看，检查完整性、透明面与负缩放对象。
2. 选中/清除选择，对比轮廓、Picking 与实际 Draw；不把选中和未选中 FPS 混比。
3. 切换 Scene/Game、隐藏后等待再恢复、Resize/最小化，确认材质和模型不丢失。
4. 在测试副本更换材质/纹理，检查上传完成后的生效及失败回退；按需测试 Reimport。
5. 正常关闭，检查 Validation 与 GPU Shutdown；第二台/无 MDI 设备另行验收。

本轮停止，不继续优化轮廓、LOD、Visibility 或其他算法。

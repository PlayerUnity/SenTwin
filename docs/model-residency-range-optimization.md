# Residency / GPU Range 检查优化

## 2026-10-15收尾进展

最终Editor Debug构建和相关12项CTest通过，实际sx1加载、删除、Undo与GPU收尾
已补做。驻留检查约80ms、每帧页面探测35965（原229002），仍实时验证范围。
历史与新Scene内容不同，不作严格完整帧收益归因。下文为前次进行中记录，最新
数据和未验证项以[第五步收尾](model-step-five-acceptance.md)为准。

## 范围和当前状态

只优化 GPU Range 身份解析与校验的重复查询；不更改导入、LOD、预算、可见性、
Hi-Z、材质、Transform/Bounds、绘制决策或 GPU 退休规则。
诊断版 SenTwinEditor Debug 构建通过，并真实加载 sx1 采集了后台 Trace。
优化代码及无窗口测试已实现；优化后的最终 Editor 构建、真实画面和性能 A/B
尚未完成。桌面锁屏且诊断版 Editor 仍运行，已请求用户解锁、关闭，未强制关闭。

## 本次诊断基线

日志：`D:/pro/Demo/Logs/SenTwinEditor-20261014-233328.log`。
Debug、Vulkan Validation，Demo 项目保存的 sx1，双视口 Context=11。
未通过当前截图确认画面：截图返回锁屏，已按操作规则停止 UI 自动化。
因此以下是实际后台渲染 Trace，不冒充已验收的可见画面或严格受控性能对照。

23:39:30 的 16 帧窗口（P95=Max，短样本不代表稳定长尾）：

| 阶段 | P50 ms | P95 / Max ms |
| --- | ---: | ---: |
| 完整帧 | 326.871 | 334.604 |
| Demand 总计 | 213.774 | 222.000 |
| Residency 总计 | 142.838 | 145.104 |
| 页面查找 | 28.397 | 28.926 |
| 分配记录校验 | 50.077 | 50.719 |
| Pool 锁获取 | 3.156 | 3.295 |
| Allocator 锁获取 | 3.151 | 3.307 |
| Range 包装与比较残差 | 36.750 | 37.200 |
| 历史查询与预算需求构造 | 13.960 | 14.185 |
| 状态读取/上传状态推进 | 1.301 | 1.543 |
| Residency 其余残差 | 6.002 | 6.061 |
| Visibility 总计 | 74.144 | 75.961 |
| References（含 InFlight） | 0.070 | 0.082 |

总计按同一原始帧的独占分区求和后取分位数，不相加各列分位数。
锁计时是获取锁的墙钟成本，包含无争用获取开销，不等同纯竞争等待。
每帧检查7193个Chunk、35965个Range、229002次页面探测，状态变化0。
新增细分 Scope 会增加大量时钟读取，不能将此处142.838ms直接与历史约104ms比较。
优化版必须用同一套计时复测，不能因分区变化宣称收益。

## 根因与最小修改

原每个Range先Pool.resolve(handle)，再Pool.validate_range(range)：重复获取Pool及
Allocator锁、重复按PageId线性搜索页面，并重复查询分配记录。GpuPage.resolve
原先contains后再map.at，同一记录查找两次。

- `VulkanBufferPagePool::validate_allocation`：一次受锁保护的实时resolve，并比较
  page/buffer/offset/size/generation，替代同一Range的两次查询。
- `GpuPage::resolve`：单次查找当前分配记录，同时验证边界、状态、尺寸与Generation。
- `GpuPageAllocator`：PageId到数值下标索引；页面增加时插入，删除压缩后更新，
  clear时清空。没有缓存资源有效性结论，也不保存额外资源指针或shared_ptr。
- 只为DemandResidency区域开启细分归属，其他调用仍归到其原父阶段。
  新增FRAME_RESIDENCY_TOTAL与范围数、页面探测、状态变化计数；最终版另外区分
  PageMissing、AllocationStale、RangeMismatch。不存在有效性缓存，故不伪造其Hit/Miss。

上传状态仍由chunk_resident每次推进，释放后立即验证失败；同offset重新分配的新
Generation不会复活旧Handle。PendingUpload与GPU使用计数、Fence/Timeline及延迟
退休完全沿用原路径。相机和普通Transform不改变这些规则。

## 验证边界与后续收尾

新增测试覆盖重复实时验证、错误Range/Buffer/Page、过期Generation、释放及offset
复用、页面删除压缩、clear后旧身份、PendingUpload/InFlight期间页不提前释放、
Shutdown后拒绝旧身份。FrameDiagnostics测试覆盖嵌套细分不泄漏、独占计时及零堆分配。
最终测试目标Debug构建通过，10/10相关CTest通过（1.17秒）：FrameDiagnostics、
GpuPageAllocator、VulkanBufferPagePool、ChunkResidencyManager、ChunkDemandSet、
ChunkPriorityCalculator、ModelRuntimeResourceReference、MeshletVisibility、
LodResidencyController、HiZOcclusionController。不以策略单测替代真实GPU或UI验证。

优化后静止/移动/删除与Undo、资源替换/Reimport、项目切换、GPU Shutdown及最终
Validation均待验证。优化前日志暂未发现error/VUID，不代表优化后已通过。
最终构建及性能收益待用户解锁并关闭当前Editor后继续，不能宣称本轮任务全部完成。
用户Project资产和Scene未由本轮自动操作删除或保存。Hub图标不在本轮范围。

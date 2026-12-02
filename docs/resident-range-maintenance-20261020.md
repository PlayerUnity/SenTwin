# Resident Range 每帧维护优化

日期：2026-10-20。只优化现有 Range 校验的锁和 Page 查询粒度，不修改导入、LOD、预算、可见性、Draw、Fence/Timeline 或退休算法。

## 正确性职责与实际路径

- `VulkanVisibilitySystem::update` 的 DemandResidency 逐候选调用 `GpuMesh::chunk_resident`。成员/几何命中不意味着 GPU 分配仍有效，因此这里仍做当次检查。
- `GpuMesh::update_chunk_upload_state` 原来就只处理 Uploading；稳定 Resident/Failed/Unloaded 不遍历上传票据。Pending 完成后结算 Page pending 计数并转为 Resident/Failed，不伪造上传完成。
- `GpuMesh::validate_chunk_ranges` 检查 Vertex、Index、Meshlet、Remap、Primitive 的实际分配。`GpuPage::resolve` 检查 Page、分配状态、offset/size、Generation 和容量；返回结果再与期望 Buffer/Range 精确比较。
- `ChunkResidencyManager` 的状态由 register/request/complete/fail/eviction/clear 等入口改变，不是每帧重建一个状态容器。本轮复用这些入口，没有增加平行 Resident 或 Pending 集合。
- `GpuMesh::release_chunk_ranges` 保留未完成上传，完成后才能释放；LOD 升级的 retired_slots、InFlight Page 引用、上传队列 drain、Fence/Timeline 继续使用原路径。Retired slot 不是有效 Resident Range，也没有被改造成新状态。

## 修改

1. `GpuMesh::validate_chunk_ranges` 用固定五项栈数组收集值查询，无堆分配；一次调用 `VulkanBufferPagePool::validate_allocations`，保留具体出错 Range 标签。
2. Pool 一次加锁，再由 `GpuPageAllocator::validate_allocations` 一次加锁。仍按 pool → allocator 原锁顺序，不持锁等 GPU，不跨 Chunk/帧持锁。
3. 锁内复用连续相同 Page 的查询，以及连续相同 handle（完整身份含 Generation）的 resolve。即使 handle 命中，每个期望 Range 仍比较 Buffer、Page、offset、size、generation，并检查 range.valid。正常五个分配不同，不声称它们是可删掉的重复分配检查。
4. 查询结束后所有临时结果/指针失效，不保存到 GpuMesh 或下一帧。release、offset 复用、Page trim/clear/rebuild、Reimport、资源替换后，下次调用必读当前分配记录；因此无需新增一个容易遗漏通知的跨帧有效性版本。
5. 部分 Chunk 只有 Vertex/Index 时只提交两项；无分配却有有效 Range 时明确拒绝。Failed/Unloaded 不进入 Resident Range 遍历，Pending 仍检查现有上传完成状态。

## Trace 口径

沿用有容量上限的 FrameDiagnostics 和独占子计时；仅 DemandResidency 的 ResidencyDetails 范围记详细统计，不向 Console 逐帧输出。

- `ResidencyRangeChecks`：本次实际检查的逻辑 Range 数，不因批量化把五次虚记为一次。
- `ResidencyPageProbes`：实际 Page 身份查找次数。
- `ResidencyLockCount`：批量 Range 验证取得 pool/allocator 锁的次数；不是全引擎锁计数，也不包括其他上传/退休路径的锁。
- `ResidencyAllocationReuse`：锁内连续重复 handle 省略 resolve 的次数；正常 sx1 五类 Range 不同，允许为 0。
- `ResidencyResidentVisit/PendingVisit/FailedVisit/UnloadedVisit`：调用前观察到的状态数。不是工作集成员改变次数；状态变化另看 `ResidencyStateChanges`。
- 既有 ResidencyPoolLock/AllocatorLock/PageLookup/AllocationCheck/Range/State/History 加 DemandResidency 按同一帧求和得 ResidencyTotal，不能相加各列 P50 代替整体 P50。

## 边界

仍遍历当前需求中的 Chunk 并重新验证分配。没有把整个 Residency 变成 O(delta)，也没有冻结 GPU 状态。若下一轮仍发现分配记录 resolve 或历史/预算耗时，需独立诊断；本轮不删除检查来追求目标 FPS。

真实 UI 删除/Undo、Reimport、项目切换与人工画面确认不能由 CPU 测试后端代替。自动化覆盖和真实 GPU 运行情况在最终结果中分别记录。

## 构建与自动测试

- SenTwinEditor Debug 构建成功：`build/resident-maintenance-build.log`。测试源码最后调整后再增量构建：`build/resident-maintenance-final-build.log`。
- 14 项相关 CTest 通过（9.23 秒）：`build/resident-maintenance-ctest.log`，覆盖 WorkingSet、DemandSet、Priority、ModelInstance、InitialCoverage、ResidencyManager、FrameDiagnostics、资源引用、GpuMeshResidency、LOD、Meshlet、PageAllocator、PagePool、UploadQueueShutdown。
- 本轮增加的 GpuMeshResidencyTests：100 次稳定检查应为 Range=500、锁=200、PageLookup=300、ResidentVisit=100、PendingVisit=0、状态变化=0；另测 Pending 不假报 Resident、上传取消/完成/恢复、销毁后同 UUID 重建、失败恢复不遍历 Resident Range。
- 本轮增加的 PagePoolTests：批量锁/查询合并计数、相同 handle 的不同期望 Range 必须重新比较、无效 alignment、空批次、release 后再次批量检查、Page 退休/复用及 shutdown 后旧批次拒绝。
- 这些是 CPU 测试后端与生命周期集成测试，不等于实际执行 Editor 菜单 Reimport 或鼠标 Delete/Undo。本轮未做这些人工操作。

## 实测条件

独立 `build/model-measurement-20261019/Measurement.project`，原 Demo 未改；sx1 7161 Mesh / 7193 Chunk / 约184万三角形。AMD Ryzen 7 5800H、RTX 3060 Laptop，Debug + VK_LAYER_KHRONOS_validation，单 Scene View 1280×720，相机 `[7,750,2100,0,-0.32]`。

使用 `MeasureModelBaseline.ps1 -Configuration Debug -Group sx1 -Seconds 20`，加载/Resize 标记帧不纳入稳定窗口。后台有多个 Unity 与 Chrome，未擅自关闭。短测不是第一阶段 Release 基线，也不是 60 秒×3 的正式性能验收；不能据此承诺 Release FPS 或“查看已流畅”。

## 本轮修改前后结果

两次均排除 Loading/Resize 后预热3秒，取首个约10秒窗口。CPU 样本修改前36帧、修改后35帧；窗口内完整计数报告分别覆盖19、18帧（不把窗口外计数混入）。

| 项目 | 修改前 | 修改后 |
| --- | ---: | ---: |
| Range Check / 宿主帧 | 35,965 | 35,965 |
| Page Lookup / 宿主帧 | 35,965 | 21,579（-40%） |
| 验证锁 / 宿主帧 | 71,930（源码推导，旧版未单列计数） | 14,386（实测） |
| Demand Residency Chunk Visit / 帧 | 7,193 | 7,193 |
| Resident Visit / Pending Visit | 旧版未单列 | 7,193 / 0 |
| Failed / Unloaded Visit | 旧版未单列 | 0 / 0 |
| 状态变化 / 过期 / Range mismatch | 0 / 0 / 0 | 0 / 0 / 0 |
| 资源引用重建 / Demand源遍历 / 几何求值 | 0 / 0 / 0 | 0 / 0 / 0 |
| 模型 Draw API 调用 / 帧 | 1,990 | 1,990 |

旧版每个 Range 各取得一次 pool 和 allocator 锁，故旧锁数为 35,965×2；不能写成旧版已经实测了 LockCount。新版这两个锁每 Chunk 各一次。正常五类分配不同，因此 `ResidencyAllocationReuse=0`，不能把 Page 查询复用说成省略了分配校验。

| CPU 耗时 ms（P50 / P95 / Max） | 修改前 | 修改后 |
| --- | ---: | ---: |
| Range 验证总计 | 58.81 / 79.29 / 89.96 | 50.14 / 57.18 / 57.24 |
| ResidencyTotal（含历史与外围维护） | 86.68 / 116.15 / 132.36 | 81.69 / 92.77 / 93.25 |
| DemandTotal | 138.78 / 171.05 / 188.68 | 138.82 / 154.83 / 155.85 |
| 完整宿主帧 | 276.08 / 305.30 / 331.29 | 287.01 / 307.05 / 308.18 |
| 实际窗口 FPS | 3.56 | 3.48 |

Range 验证总计是每帧 ResidencyRange+PoolLock+AllocatorLock+PageLookup+AllocationCheck 求和后计算分位数，不是把各列分位数相加。批量后部分精确比较移入 AllocationCheck，因此不使用这个单独分区的变化宣称收益。

结论：Range 验证总计 P50 短测下降约14.7%，包含历史维护的 ResidencyTotal P50 下降约5.8%。但 DemandTotal 基本不变，完整帧没有改善；**不能宣称整体 FPS 提升或查看已经流畅**。后台负载、短窗口和 Debug 诊断限制了性能结论强度。

原始证据：

- 修改前：`build/model-measurement-20261019/Measurements/Debug-sx1-20261020-123830/{conditions.json,trace.log,resources.json}`，exe SHA256 `3528356D8F41764F4D5920A9FDF95C6EF078A8000E071C0AF1BE35A56BFE28EA`。
- 修改后：`build/model-measurement-20261019/Measurements/Debug-sx1-20261020-124921/{conditions.json,trace.log,resources.json}`，exe SHA256 `7EE82113C729DF15DDA8140572A3CFAAE695ACE0EB6C4BF3A9B91706E002BCD7`。
- 两次实际启动真实 sx1，启用 KHRONOS Validation；trace 未见 error/VUID，正常进程退出。新版上传 drain timeline=41，Shutdown GPU barrier Result=0、待处理 Preview ticket/owner=0。没有新增 GPU 同步等待。

## 剩余瓶颈与未验证项

新版短测仍有 DrawTraversal P50 50.33ms、分配记录/精确比较 AllocationCheck 26.12ms、BudgetTotal 27.00ms、ResidencyHistory 20.50ms；这些并非都属于可直接删除的冗余。本轮没有继续改这些算法，也没有减少35965个必要逻辑 Range 检查。

没有新增长期 shared_ptr 或跨帧裸指针，没有修改 Scene、原始资产、导入器或 Chunk/LOD 决策。稳定状态未创建新工作集；现有转换、Pending 轮询及退休容器继续按原生命周期推进，仍保留逐候选查询，并非完全消除了状态遍历。

本轮未做 Release 性能测量、移动镜头的真实对照，或人工菜单 Delete/Undo/Reimport/项目切换及最终画面完整性验收。资源层取消/恢复/替换/关闭已由自动测试覆盖，不能把它们写成这些真实 UI 操作均已验收。测试 Editor 已正常关闭。

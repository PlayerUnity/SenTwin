# 模型资源引用按变化维护（2026-10-14）

2026-10-31 接续：[删除后维护与工程启动基线](model-resource-maintenance-baseline.md)。
当前引用集合复用不代表缓存统计/预算/纹理维护已增量化；已确认空场景历史缓存扫描及 Pending 指标误读，尚未实施性能修复。

2026-10-29接续：[ModelInstance/GPU边界迁移](model-gpu-boundary.md)。
实例现在只拥有CPU metadata；UUID/Chunk引用身份集合仍不拥有GPU，
新增Renderer解析后的RenderProxy缓存才持有GPU leases，资源权威仍是原GpuMeshCache。
下文历史测量与Instance/Pending/InFlight引用集合规则保持原时点记录，不将身份集合误认为GPU对象所有权。

本步仅修改资源引用维护；没有修改导入器、Chunk/LOD、可见性、绘制或上传决策。

## 失效和所有权

- ModelInstance 的 `resource_binding_version` 是进程内单调身份版本。构造、clone/Undo
  替换、显式 `mark_resource_bindings_changed()` 获得新版本；Transform、名称、Active
  不修改该版本。当前 Mesh/Texture 成员在实例构造时确定，现有 Reimport 通过实例
  替换生效。未来原地修改成员必须调用该通知，不得用 Scene 总 Generation 替代。
- Renderer 按 GameObjectId 缓存版本和不可变资源身份集合。缓存不拥有 ModelInstance、
  GpuMesh、Texture 或 ProjectContext，也不保存它们的裸指针。集合只包含 UUID/ChunkIndex。
- PendingUpload 成员在入队前准备完整，此后不改变；使用独立单调版本标识任务，
  不再用任务地址字符串标识引用 owner。失败、取消和删除清除 owner，逐帧同步清除缓存。
- Warm Mesh 复用已有 GpuMeshCache topology_generation；Warm Texture 复用已有
  VulkanTextureSystem binding_generation，未变化不收集居民 UUID。Preview 本来在发布/
  退休事件中维护引用，保持原路径，没有新增队列或缓存。
- InFlight 共享当前已准备的不可变身份集合，仍为每次提交建立帧槽 lease。完成当前
  Fence 后仅释放该槽；旧版本即使不再是 Instance，仍由其他未完成帧槽保护。
  find/snapshot 将活动 lease 计入引用计数。集合共享本身不代表 GPU 本帧已完成。
- active/render_ready 的变化只更新提交集合，不使实例资源集合因相机或 Transform 失效。
  删除及时清除实例缓存；Scene 切换下一次同步删除旧 owner；Renderer shutdown 在原有
  GPU 收尾后 clear 跟踪器与身份缓存。既有 GPU 缓存版本退休机制不变。

## 诊断口径

沿用 `SENTWIN_FRAME_DIAGNOSTICS=1`。新增 ReferenceRebuild/ReferenceReuse 计数
（Instance、Pending、提交集合），并独立报告 InFlightReferences（Fence 后 lease
释放及提交 lease）。`FRAME_REFERENCES` 对每个原始帧先相加 References 与
InFlightReferences 再计算分位数，不能直接相加两个 P95。完整帧阶段保持独占、不重复计时。
计数不包含已经事件驱动的 Preview；Warm 的变化仍使用 WarmRebuilt/Generation Trace。

## 实际验证

Debug 构建成功，6/6 相关 CTest 通过：ModelInstance、ModelRuntimeResourceReference、
FrameDiagnostics、ModelDeleteLifecycle、ChunkResidencyManager、GpuMeshResidency。
测试覆盖 Transform/name/Active 不改变绑定版本、clone/显式绑定变化、新旧帧槽集合并存、
重复提交不累积计数、Fence 完成释放旧集合、取消 Pending、删除/Undo 和 clear。
它们不能代替实际场景的删除/Undo、Reimport、项目切换 GPU 回归。

真实 sx1 加载 Demo（13625 Node、7161 Mesh、7193 Chunk），RTX 3060 Laptop，
VK_LAYER_KHRONOS_validation 开启。日志：
`D:/pro/Demo/Logs/SenTwinEditor-20261014-110228.log`。
稳定取样之前停止编译负载，1920×1032 窗口；双视口 Scene 572×600、Game 645×506。
静止期间 Batch/Visibility/Demand 命中，ModelReadyFrames 等于全部帧。

| 指标（ms） | 旧 10:31:48 / 5 帧 | 新 11:07:13 / 7 帧 |
| --- | ---: | ---: |
| References P50 | 258.452 | 0.0882 |
| References P95 / Max | 270.559 / 270.559 | 0.0953 / 0.0953 |
| 完整帧 P50 | 1129.991 | 826.368 |
| 完整帧 P95 / Max | 1155.413 / 1155.413 | 837.314 / 837.314 |
| 集合重建 / 复用 | 旧版没有此计数 | 0 / 14 |

新 11:07:13 窗口的 InFlight P50/P95/Max=0.0418/0.0509/0.0509ms。
旧版没有独立 InFlight 计时，不能捏造其前值。新版 References 额外计入 Fence 后的
lease 释放，旧版该位置未独立计入 References。P95 样本不足 20，只是定位窗口。

新旧窗口尺寸、视口尺寸、模型/设备/配置相同，但上轮未保存相机矩阵，不能保证
取景完全一致；完整帧数字是历史实测对照，不是严格相机轨迹的 A/B 基准。
相机滚轮变化的 11:06:18 Context=15：1 个实际帧，References=0.0867ms、完整帧
1194.566ms、重建0/复用2；证实一次相机变化没有重建，不能当成30秒连续导航结果。

剩余主要瓶颈仍是 Demand/LOD（约480ms）、Command Record 其余工作（约250ms）和
可见性（约77ms）。当前仍约1.2FPS，禁止据引用耗时降低宣称完整查看已流畅。
加载/纹理更新的混合帧未纳入上述稳定对照。Project 的 sx1 Preview 显示 Failed 是
本次观察到的独立问题，没有在此引用维护步骤修复。

经用户确认，11:10:46 临时删除 sx1 场景实例，不删除 Project 文件、不保存。
11:11:14 删除统计确认 GPU Chunk 释放254,968,114 bytes、ChunkCandidateAfterDelete=0。
清理后 11:11:22 双视口空场景256个滚动样本：完整帧P50/P95/Max=
7.5019/8.4857/9.6432ms，References=0.0400/0.0497/0.1772ms。
上一轮删除后完整帧P50/P95/Max=13.0332/14.8412/16.5611ms。
上一轮同一空场景窗口References P50/P95/Max=4.2166/5.0764/6.3974ms。
11:11:36 Undo 成功，恢复原 GameObjectId `35b84877-5f31-732b-6ddf-8503d3b46c7c`，
Scene revision 恢复且开始异步恢复模型。11:16:08 全部样本 Render Ready，UI 也确认
两个视口重新显示 sx1。该窗口References P50/P95/Max=0.0791/0.1157/0.1157ms，
完整帧=838.9697/863.0287/863.0287ms，重建0/复用12（6帧）。
旧轮 Undo 后 10:44:11 单 Scene 窗口References=266.4803/275.7654/275.7654ms、
完整帧=1142.9954/1192.1403/1192.1403ms；视口状态不同，不能作为严格的Undo A/B。
恢复仍花费约4分钟，主要来自既有Chunk重传预算；本步没有修改该算法。
源 `.scene` 文件的长度3428和修改时间2026-10-13 17:20:14未改变。

尚未真实执行：连续30秒相机轨迹的前后对照、Transform编辑的GPU回归、Reimport UI
回归、项目切换和加载中取消UI回归。这些项目不能只凭6个测试通过宣称已验收。

11:16:45 通过窗口关闭按钮正常退出，11:16:46 GPU Upload drain 完成（Timeline=811），
GPU barrier Result=0，进程已退出。整个真实加载、删除、Undo恢复和Shutdown日志中
未发现 `[error]` 或 VUID。Validation验证仅覆盖本次实际操作，不等价于所有生命周期
组合已经验证。测试未保存场景、未删除资产，也没有Git提交。

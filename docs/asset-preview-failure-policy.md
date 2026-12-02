# SenTwin Asset Preview 失败、等待与主动重试

后续[最终验收](model-preview-final-acceptance.md)已构建Release并完成六组实测。下文“本轮未重建Release”等为失败修复阶段的历史范围，不替代最新结果；原FPS问题仍未关闭。

2026-11-02。沿用原AssetPreviewService、原CPU队列、GPU桥和延迟退休；不重新导入用户模型、不写用户Scene，不暂存、不提交。

## 审计结论

上一阶段已让仍在cache中的Failed保持稳定，query并不直接重置Failed。
实际缺口是：条目数压力仍可驱逐零字节失败记录；下一次可见查询失去失败历史，被当成新请求。仅保护字节压力不足以覆盖此路径。
此前CPU保留容量不足也统一标成BudgetExceeded，混淆了永久单请求硬限制与暂时占用；Provider的Loading还会显示为Cancelled。
现在明确以下规则，不增加第二套重试队列或资产权威。

## 状态与恢复条件

后续[消费者生命周期](asset-preview-demand-lifecycle.md)补充：无消费者取消与用户/生命周期取消不同；宽限内恢复复用工作，宽限后新的有效需求可恢复一次。
无消费者取消不算确定性Failed，也不计入失败驱逐冷却；下文失败稳定、显式重试及预算规则仍适用。

| 情况 | 状态 / 错误 | 恢复条件 |
| --- | --- | --- |
| 无效请求/数据、缺失资源/Artifact、单请求硬超限 | Failed / InvalidRequest、DecodeFailed、AssetMissing、ArtifactMissing、BudgetExceeded | 保留同Key失败；真实内容/依赖失效，或主动重试 |
| 明确可恢复的临时错误 | Failed / TemporaryUnavailable | 主动重试，不根据异常文本猜测可重试性；不自动轮询 |
| Provider等待资源 | Waiting / ResourcePending | 资源变化事件或主动重试；不再伪装用户取消 |
| CPU输出容量被其他消费者占用 | Waiting / CapacityUnavailable | 释放容量后主动重试；仅容量波动不重新准备。准备结果按原预算安全丢弃，不另建无限等待缓冲 |
| CPU队列槽/描述符总额度不足 | Waiting / CapacityUnavailable | begin_frame在原队列有空间时调度，保留未启动请求的代际；query不反复调度 |
| 单个请求描述符本身超硬上限 | Failed / BudgetExceeded | 调整请求或服务配置，或主动重试；不是正常排队 |
| 已有GPU请求未完成或暂时缺预算 | Waiting / ResourcePending或CapacityUnavailable | 原Ticket/Fence/有界延期自动推进；保留已验证CPU结果，不重新准备，也不提供在途重启按钮 |
| GPU延期120帧仍无法满足 | Failed / TemporaryUnavailable | 明确结束本次尝试，主动重试可创建新代际；单请求几何硬超限仍为BudgetExceeded |
| 用户/生命周期取消 | Cancelled / Cancelled | 可用服务中的用户取消须主动重试；Project关闭/旧Scope拒绝重试和迟到提交 |
| 被新内容Key取代 | Stale / GenerationExpired | 从当前资源/依赖构建请求；旧Key不能重启并覆盖当前请求 |

错误记录包含type、原原因/诊断和`AssetPreviewRecovery`恢复条件。Unknown/InternalError不自动当作临时错误。
本轮**不启用失败自动重试**，因此没有用每帧余量或字符串错误猜测触发的重试循环。
只有未启动队列等待与已有GPU请求正常推进是自动路径，不通过Failed→Queued表达。

预算配置在一个服务实例中不可变。需要改变配置时由原Project/service生命周期重建；旧实例的失败不会因另一个实例配置变大而重启。
CPU容量恢复本身也不重启等待/失败。对已有失败主动重试前仍须实际满足原硬上限，不存在无限超预算特例。

## 主动重试与身份

`retry(request, observed_generation)`先验证Project UUID、操作token、当前Key和观察代际。
同一失败被多个单元格/一次UI帧重复提交，仅第一份意图可启动；后续观察代际已旧，返回false。
重试取消原CPU控制标志、移除该Key未消费队列项，使用服务内单调请求Generation创建新工作，不复用旧任务。
Worker完成、CPU结果泵送、GPU当前请求与Ready发布仍检查Key/Generation/service session；旧失败、成功或旧GPU Ticket不能覆盖重试。
内容或依赖Key变化也取消旧工作，并标记旧Key为superseded；不同尺寸但相同内容的Inspector与Project预览仍可共存。
正常query只查询/合并未完成请求或按原首次/真实失效规则调度，不清空Failed，不模拟用户重试。

## 有界失败记录与驱逐抑制

- 默认最多128份终结/暂停记录（Failed、Cancelled、需主动恢复的Waiting），并受原512条cache上限约束；不保留无限历史。
- 字节压力不为腾空间驱逐零字节失败；容量/失败记录上限确需驱逐时，记录原服务内一个Project级准入冷却时间，默认30秒。
- 冷却期间未缓存Key查询返回Waiting/AdmissionSuppressed，generation=0，不分配cache条目、不提交CPU任务、不恢复已丢弃的失败原因。
- 现有记录/已排队工作不受阻；主动重试可绕过冷却。仍有同资产已知旧代际记录时，新内容/依赖Key可直接准入。
- 无历史证据的新Key也可能受保守的Project级冷却影响，最多等待本轮冷却或由用户主动重试。这是有界内存与不保留逐资产墓碑的明确取舍。
- 冷却到期只允许后续查询走普通准入，不主动扫描磁盘或重建失败；再次驱逐失败记录会重新触发冷却。仍保留的确定性Failed即使过了30秒也不重试。
- Project切换清除冷却，旧任务仍由原session/token拒绝。生产使用steady_clock；自动测试注入准入时钟，精确测试边界，不修改worker/debounce计时。

这只是原服务内的一个有界准入门控，不是独立重试队列；没有第二份待执行资源列表或不受服务生命周期管理的后台任务。

## UI与日志

Inspector原Asset Preview区域和Project资产原上下文菜单提供“Retry Preview / 重试预览”。
按钮复用上述compare-and-retry API，不产生Scene命令、资产保存或模型Reimport。
Missing、Failed、Waiting、Preparing、Cancelled、Outdated准确区分；分类原因和恢复提示进入EditorI18n。
原始路径、UUID、异常诊断只在诊断/Tooltip中按原文显示，不把它们作为翻译key。
正常GPU在途不作为失败提供重启按钮；CPU容量等待和终结失败可主动恢复。
Console没有新增逐帧报警；现有Trace只记录单元格状态变化/限频汇总，服务stats提供failed_record_evictions和suppressed_admissions。

## 验证

- SenTwinEditor Debug及相关测试目标构建成功，最终构建退出码0，见`build/sentwin/preview-failure-delivery-verified-build.log`。
- 最终相关CTest **12/12通过、0跳过**，15.85秒：Registry、Service、ApplicationSession、ModelArtifact、Model/Material/Texture Provider、Texture GPU Bridge、AssetInspectorPanel、Vulkan Preview Renderer及真实Model/Texture Validation。见`build/sentwin/preview-failure-final-ctest.log`。
- Service、Inspector和Texture GPU Bridge各连续重复5次全部通过，19.53秒，见`build/sentwin/preview-failure-repeat-ctest.log`。覆盖6类终结/等待结果各5000次查询、显式重试去重、依赖代际变化、迟到结果拒绝、驱逐抑制、冷却99/100ms边界、队列公平推进和容量恢复不自动重新准备。
- Inspector测试通过无窗口ImGui实际点击原预览区域的重试按钮，验证只启动一个新代际且不产生资产编辑/Scene历史；这不是桌面鼠标或工业工程验收。
- 真实Vulkan单独verbose重跑2/2通过：Model实际indexed draws=2、红/绿像素各506、完整Ready和有效采样Descriptor；Texture提交中删除/关闭没有发布，资源保留至drain。两夹具各自Validation errors=0，见`build/sentwin/preview-failure-vulkan-ctest.log`。
- 每个Vulkan夹具仍有2条既有Steam Layer JSON缺失的loader环境错误，单列而不计作Validation通过项；未修改系统Layer配置。

本轮未重建Release、未做工业工程Release FPS A/B或长期压力测量；当前修复已进入Debug产物，不能把旧Release视为已更新，也不宣称空Scene降帧问题已全部解决。
未修改用户Scene、重新导入模型、改变主场景LOD/Chunk/Mesh缓存策略；不暂存、不提交，本阶段无需手动验收。

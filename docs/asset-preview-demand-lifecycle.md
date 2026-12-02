# SenTwin Project / Inspector Preview 需求生命周期

后续[最终验收](model-preview-final-acceptance.md)已完成Release及六组测量，包含逐Key准备/验证/重试原因与阶段CPU耗时；仍有已测EditorUi残余。下文Release未重建为消费者修复阶段的历史边界。

2026-11-02。本轮只治理原AssetPreviewService、Model Provider/Source及原GPU桥的需求生命周期；不改用户Scene、不Reimport、不改LOD、Chunk Demand、Mesh Cache或主场景材质/绘制算法。

## 审计与边界

Project虚拟网格原本只查询可见单元格；但query结束没有消费者租约，滚出视口后Queued/Preparing/ReadyForGpu仍可一直推进。
Inspector原hide只设置某个Model Key的全局可见标记，无法表达同Key多消费者，也未释放原服务中的CPU工作和排队结果。
Scene/Project不共用需求所有权：Project预览服务由Project UUID及operation token创建/关闭；同项目Scene替换只刷新不可变Provider解析快照，不新建Renderer或关闭全部预览。

## 注册、续期、释放

- 完整Key仍是Project/Asset UUID、Artifact/内容/依赖Generation、尺寸、preview settings；相同Key合并为同一任务。不同尺寸/设置为独立结果，不将Inspector旋转相机误用于Project静态图。
- `consumer_id=1`为Project可见单元格，`2`为Inspector（含可见材质贴图槽）。首次合法query注册租约；后续实际绘制query续期，同消费者同Key只有一个到期节点。`peek_cached`不注册、不续期。
- Project网格仅在原裁剪后的单元格查询并设置Project优先级；滚出、目录切换、面板隐藏后没有查询，旧租约自然到期。Inspector在选择、尺寸切换和隐藏时调用原Panel hide释放意图，停止原需求续期；不再对整个Key施加全局不可见，从而不取消其他消费者。
- 默认可见需求宽限期750ms。重复hide不延长旧需求；宽限内重新查询只更新原租约，不重准备、不换任务代际。
- `consumer_id=0`保留旧调用/显式一次请求的有界短期保留，默认2000ms；不是永久后台需求，也不新增预取器。可见Panel路径使用明确owner，而不是每帧冒充Warm请求。
- 默认全服务最多1536个租约，且条目仍受原512条缓存预算约束；达到租约上限时新消费者返回Waiting/CapacityUnavailable，不提交任务，既有消费者仍可续期。
- 原Service内按到期时间维护一个可删除/更新节点的multimap。每帧最多处理128个到期租约，最早到期优先、公平跨帧推进；续期只访问当前Key的少量消费者，不扫描历史cache。到期积压期间worker开始昂贵准备前仍验证有效租约。
- 原队列满等待用派生Key集合推进，不逐帧扫描历史cache找Waiting；内部推进不注册/续期消费者。相同Key的最高有效需求优先，沿用原Inspector优先及每8次给低优先级一次的公平策略。

## 最后一个消费者消失

| 阶段 | 行为 |
| --- | --- |
| Queued / 等待队列槽 | 直接撤销原队列项和等待索引，释放请求描述符预算 |
| Preparing | 设置原取消标志、失效发布Generation；Provider/Source在索引、LOD、Mesh/Chunk、节点复制等安全阶段退出，完整几何校验每个draw及每4096项检查一次，不要求逐顶点原子检查 |
| CPU完成队列 / ReadyForGpu | 同时移除完成/上传队列和cache payload/lease，不保留隐藏CPU强引用 |
| Renderer等待GPU容量 | 失效原Key/Generation；原宿主下一次pump/record丢弃延期结果，不再校验或提交；外部payload仍通过同一lease计费至释放 |
| GPU已提交 | 只失效发布权限；原Ticket/Fence保活，完成后拒绝发布，沿原延迟退休，绝不因取消提前销毁或新增DeviceWaitIdle |
| 已完成Ready | 不再产生工作，允许原CPU/GPU有界缓存保留；租约消失不强制清空热缓存 |

取消时失效代际、撤队、清理payload在同一Service锁内协调；真实worker准备预留只在安全退出后释放，不虚报已退出。
无消费者取消有明确标记；新的真实可见需求可以恢复一次并获得新代际，连续query只合并工作。它不计入失败记录配额或失败驱逐冷却，不影响上一阶段确定性Failed的稳定性。
用户/生命周期取消、资源Missing、硬预算失败仍沿[失败策略](asset-preview-failure-policy.md)；不是用Cancelled→Queued替代失败重试。
Reimport/依赖变化/删除会撤掉旧队列及准备结果并拒绝旧GPU发布；Project关闭/切换取消并join原workers，再按原GPU关闭顺序drain/退休。
同项目Scene切换不更换Project UUID/token，不清有效Project需求。

## 按需诊断与口径

`stats()`提供有效租约/Key、deadline节点/访问数、Queued/Preparing/Waiting/GPU工作数、各阶段字节、取消阶段与原因、过期结果丢弃、准备与完整校验/重复次数。
重复计数指同一仍保留Key再次开始准备/校验，合法主动重试和宽限后恢复也计入，不能单凭非零认定bug；驱逐后的无限历史不保留。
Queued字节为描述符估算，Preparing字节为真实worker预留，completion字节为已产生输出，Waiting字节为该状态cache持有CPU输出；GPU工作字节为已交给桥/宿主的CPU输出估算，**不是实际显存**。
总retained CPU仍来自共享lease，取消后若外部在途owner未释放，数值不会伪装归零。
GPU工作账本只存Key/Generation/字节，没有第二份payload所有权；桥在结束或拒绝结果时通知原Service结束记录。
当前服务关闭后，GPU资源继续由原桥/Renderer退休，不能把服务账本清零解释为所有显存已释放。
`no_consumer_workers`和`no_consumer_gpu_work`如实显示安全退出/在途等待窗口，不将取消标志当作已释放证明。新代际的消费者不能被计为旧代际任务的消费者。

完整stats仍为有界的按需cache快照，不新增逐帧Console；原120帧Trace汇总附带需求、阶段、取消与重复计数。
空pump及缓存命中续期不重新执行全缓存预算扫描；预算检查仍在实际插入、完成、发布、失效等变更点执行。

## 验证与限制

- SenTwinEditor / SenTwinPlayer Debug及受影响测试目标构建成功，退出码0；见`build/sentwin/preview-demand-delivery-build.log`、`preview-demand-verified-build.log`及`preview-demand-artifact-build.log`。随Editor依赖的原托管增量构建也成功；本轮未改脚本API/ABI。
- 最终相关CTest **17/17通过、0跳过，15.75秒**，见`build/sentwin/preview-demand-delivery-ctest.log`：覆盖Service/Registry/ApplicationSession、ModelArtifact真实文件Source、三类Provider、Texture GPU Bridge、Inspector无窗口ImGui、Project状态、Vulkan Preview Renderer、真实Model/Texture Vulkan，以及Player SceneSession/Startup/Help/Version。
- Service、ApplicationSession、Texture GPU Bridge、Inspector和真实Model Validation各重复5次全部通过，28.54秒，见`build/sentwin/preview-demand-delivery-repeat-ctest.log`。
- 新增用例断言：两个owner/5000次同Key查询只有两个deadline和一次准备；Project到期不取消Inspector；宽限99/100ms边界；每帧只处理配置的2个到期项；1000个空维护帧不增加deadline访问；20页撤销不触发失败冷却；内部队列晋升不续期；租约总量限制；CPU安全取消及预算归还；上传等待/提交后取消与旧结果拒绝；新代际不接管旧任务统计；不同尺寸/设置隔离；同Project session/provider替换保留有效预览。
- 原生产GPU退休机制经真实提交检查：Model提交后租约消失，旧结果拒绝发布，目标保持至Fence完成；有效Model仍有2次indexed draws，红/绿各506像素。Texture真实提交期间删除/关闭仍保活至drain；取消提交的桥测试另外验证没有新Descriptor发布和提前释放。
- 最终Model/Texture真实Vulkan verbose重跑2/2通过，1.01秒；两夹具Validation errors均为0。每个夹具仍有2条既有Steam Layer JSON缺失的loader环境错误，单列而不宣称机器环境无警告；见`build/sentwin/preview-demand-delivery-vulkan-ctest.log`。
- Player工程编译项中Editor preview Service/Provider为0，Player共享生命周期回归通过；未为Player加入编辑器预览模块。

自动测试使用受控租约时钟及真实线程/原GPU桥；不将无窗口夹具称为桌面滚动、鼠标或工业工程交互验收。
本轮不永久禁用大型模型预览；上一阶段明确的完整请求预算/不支持规模仍有效，不提高上限来掩盖问题。
Release未重建；未做工业工程Release FPS A/B、长时间滚动压力或OS冷缓存测量；不宣称这解释了所有空Scene帧时间。
Player只构建和验证共享代码边界，不接入Editor预览服务。本阶段无需手动验收，不暂存、不提交。

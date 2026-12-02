# SenTwin Model Preview 预算准入修复

后续[最终验收（2026-11-02）](model-preview-final-acceptance.md)已完成Debug/托管/Release构建和六组实测；预览失败稳定但原空Scene问题仍有已测UI阶段残余，未宣称完全解决。本文保留预算修复批次的原始证据。

后续失败驱逐、等待分类、主动重试与UI恢复策略已收敛，见[失败策略（2026-11-02）](asset-preview-failure-policy.md)。下文保留预算批次的原始验证口径。

2026-11-01。只治理现有 AssetPreviewService / Model Preview；不重新导入模型、不操作用户 Scene，不改主场景材质、LOD、Chunk Demand、Mesh Cache 或绘制策略。不暂存、不提交。

## 复核与选择

修复前源码确有三种不同语义：Source 的64 MiB累计读取/最终几何检查、Service 的32 MiB CPU缓存预算、Renderer 的8 MiB单帧上传预算。
64 MiB并非完整准备峰值限制；队列/未泵送结果/Renderer持有的CPU几何也没有统一计费。
此外，Source 的 `read_index` 原来调用全文件 Snapshot；“只取索引”也会读整个 Model Payload，与旧预览文档的有界描述不符。
Renderer在完整几何校验之后才检查8 MiB；永久无法满足预算的请求返回临时BudgetExceeded，被宿主无限延期。LRU字节压力还可能移除失败记录，产生同Key重准备。
用户17:39:57日志显示空Scene需求归零后仍有预览任务、失败后重新排队与清理工作；这些证据不能用于断言预览解释全部帧时间。

选择 **B：明确拒绝现有完整上传路径不能支持的请求**。当前Renderer为完整预览创建host-visible/coherent几何缓冲，并在原graphics command buffer中一次记录；没有分帧上传状态机。
本轮不为预览重写上传系统，不截掉Chunk、不换LOD、不发布半个模型，也不提高上限来掩盖问题。

## 六类预算（默认配置，不是同一个数）

| 语义 | 当前限制 / 计费位置 |
| --- | --- |
| 单请求准备工作集 | 64 MiB预留；Source使用metadata、LOD header、几何/映射/节点复制的保守预估，读取与分配前拒绝；读取量另受64 MiB上限 |
| 总CPU缓存 | 32 MiB；实际几何字节与容器capacity/元数据计费，单结果不能超过该上限。旧combined ceiling若配置非零，取更小值 |
| 排队/在途 | 请求描述符最多256项、合计2 MiB；所有worker共享64 MiB准备预留；结果队列、ReadyForGpu、Renderer及Inspector持有的输出共享上述32 MiB保留额度，不因尚未进入cache而免计费 |
| 单帧GPU上传 | 8 MiB，最多4次offscreen render；Service计入Model几何而非只计RGBA，Renderer仍独立检查实际帧余量 |
| GPU驻留 | RenderTarget原128 MiB图像预算保持；新增64 MiB几何缓冲payload预算，含在途/延迟退休几何，完成Fence退休才扣减。固定UBO/Descriptor/Pipeline有界于目标数量，不混称为实际驱动显存 |
| 单请求几何规模 | 完整顶点+索引不超过8 MiB，最多16384个完整绘制项，还必须通过准备工作集与32 MiB保留额度检查。没有超预算特例 |

metadata预读限制为准备预留/128，默认512 KiB，给JSON DOM、索引、映射等展开留保守空间。较大metadata即使最低LOD很小也可能不支持预览；这是明确限制，不表示Model损坏或不能在Scene绘制。
只读检查此次已知5个大型`.model`固定头，metadata为1,627,548–13,824,908 bytes（容器62–416 MB）；默认策略将对它们明确返回预算失败，而不是读取整个容器反复尝试。没有以此声称这些模型已能生成缩略图，也未重导入它们。
LOD header预估可能保守拒绝大量重复索引等几何；不承诺所有几何小于8 MiB的模型都必然通过准备预算。
这些是应用可见payload/capacity及预留口径，不是进程RSS硬限制；现有Project Registry/Provider不可变解析表、第三方allocator/驱动开销不伪装成几何字节。
本轮准备限额由Model Source落实；其他Provider沿用其已有解码边界，结果保留额度统一计费，不宣称本轮重写了Texture解码工作集。

## 准备、队列与失败

1. 原Artifact identity读取增加可选metadata上限及输出；新增 `read_metadata_only` 复用同一Model索引解析/验证，不取全文件Snapshot。主场景原入口不改变。
2. 从既有节点/mesh/chunk索引取得完整出现次数/最低规模，再只读取小LOD headers，跳过Meshlet数组；确认索引下限和工作集可行后才读取最低完整LOD顶点/索引。
3. 输出完成后按实际顶点/索引规模、vector容量、绘制/字符串元数据复核。超限为结构化 `AssetPreviewErrorType::BudgetExceeded`，没有Ready Handle。
4. Worker开始前持准备预留；完成结果在入结果队列前取得保留额度。超总额度时可淘汰已完成且不高于请求优先级的CPU缓存；仍被外部持有的别名继续计费，不强行清除或等待GPU。额度不足明确失败，不无界等待。
5. CPU payload的aliasing ownership携带同一typed内存lease，cache、结果队列、GPU桥和Inspector共享一次计费。RGBA容量也保守计费；其cache计费可保留至条目释放，不宣称等于精确RSS。
6. 字节压力不驱逐零字节失败记录；单结果大于缓存不再“准备→驱逐→下一帧准备”。失败同Key不自动重试；原失效/内容代际变化才可重试。512条元数据LRU仍有界，失败记录不是无限历史数据库。
7. 原Project token、service session、Key、单调请求Generation防止旧结果复活；取消标志在Source各次范围读取前检查。关闭仍join真实worker，原GPU drain/Fence顺序不变。

当前CPU额度暂时占用返回Waiting/CapacityUnavailable，而单请求本身超过额度仍Failed/BudgetExceeded；容量恢复不会自动重准备。显式重试复用原Inspector/Project入口，不新增独立窗口或重试队列，详见后续失败策略。

## 一次校验、公平性与GPU发布

ModelProvider对可准入输出做一次完整几何校验，移动到不可复制的 `PreparedModelPreviewPayload` 后仅以const方式发布。证书绑定Project/Asset/Artifact/内容/依赖/设置Key及准备Generation，不以指针地址命中。
宿主仍逐次校验当前service session和精确请求Generation；相机重绘保持内容Key，可复用原几何证书。切片为可编辑base会失去证书，原直接Renderer调用保留安全校验路径。
GPU临时余量不足只保留有界的已校验输出，不再逐帧遍历所有顶点/索引/绘制项。Renderer在几何分配前区分硬超限 `RequestTooLarge` 与临时 `BudgetExceeded`。
宿主最多延期120个实际记录帧，仍不满足则终结为预算失败；无帧时不产生重试工作。没有DeviceWaitIdle或同步读回来做准入。
CPU/GPU dispatch通常Inspector优先；每8次正常dispatch提供一次最早等待的低优先级请求轮次，队内FIFO。GPU选择跳过本帧放不下的条目，不让它挡住能放下的小请求。
宿主已有延期队列保持FIFO推进，逐项检查，不以队头失败中断后续请求。所有工作最终完成、取消或明确失败，不保证内存紧张时所有请求都有缩略图。
Model的Service Ready发布要求`upload_complete`；正式Renderer仍在完整命令提交及对应Fence完成后发布，删除/旧代际/关闭只退休，不提前释放GPU资源。

## 验证与边界

SenTwinEditor Debug最终构建成功，相关11/11 CTest通过（14.50秒、0跳过）：
AssetPreview Registry/Service/ApplicationSession、Model/Material/Texture Provider、Texture GPU Bridge、Vulkan Preview Renderer、ModelArtifact，以及真实Model/Texture Vulkan Validation。

新增/扩展覆盖：

- 小请求、缩放测试预算及真实8 MiB恰好相等/超过边界；索引硬拒绝时不调用几何准备；metadata在分配/全文件Snapshot之前拒绝。
- 4 worker共享准备预留、多请求结果在未pump时即计入额度、CPU总额度与描述符队列拒绝、单结果大于缓存、失败记录在字节压力下不重准备。
- Renderer/Inspector alias在Project关闭后仍计费，最后一个CPU消费者释放才扣减；共享Source值冻结后不能再改变证书，切片为可编辑base丢失证书。
- 200帧临时GPU余量不足时额外完整几何校验为0；Key/Artifact/准备Generation不匹配拒绝；延期120次后持续返回终止（另1000次调用无回绕），公平推进与无队头阻塞。
- Model未确认完整上传不能Ready；真实GPU提交、Fence前拒绝发布、过期发布拒绝、几何在最后使用Fence前保持计费，完成退休扣减、Shutdown归零。

Service、Provider、Renderer关键用例连续5轮通过（12.05秒）；新增延期上限/GPU退休计数检查后再完成最终全组回归。
最终真实Vulkan verbose重跑3/3通过（1.01秒）。Model实际2个indexed draws/2个三角形，红/绿各506像素；Model/Texture同步Validation错误均0。
每个真实GPU夹具仍分别报告2条缺失Steam layer JSON的loader/environment错误，单列，不伪称系统无任何错误。
一次中间构建使用了不存在的ContainerHeader字段，已修正；一次中间公平性断言未区分两项低优先级FIFO轮次，明确规则后重跑通过；中间结果不计最终通过。

证据（workspace相对路径）：

- `build/sentwin/model-preview-budget-delivery-verified-build.log`（最终Editor/测试目标）
- `build/sentwin/model-preview-budget-delivery-ctest.log`（11项）
- `build/sentwin/model-preview-budget-repeat-ctest.log`（关键用例5轮）
- `build/sentwin/model-preview-budget-delivery-vulkan-ctest.log`（真实GPU、延期/退休回归详细输出）

只使用原测试的临时模型/工程与真实Vulkan无窗口夹具；不改用户Scene、源UUID或现有导入Artifact。
本轮不测量工业工程Release FPS收益；全局Artifact代际造成的宽粒度预览失效仍是既有边界，不顺带重写依赖索引。
未执行：工业大模型实际Editor图像/交互及Release A/B、真实OOM/磁盘故障、其他GPU平台。没有将明确拒绝视作完整大模型预览已支持；本阶段无需手动验收。

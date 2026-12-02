# SenTwin 资源主线程提交预算

2026-11-19接续：[最终回归](profiler-final-regression.md)补CPU Cache/Preview有证据的无变化帧维护修复与诊断开销测量；
本轮共享提交账本、原子完整发布、Fairness、反压、Ticket/Fence规则不替换。

2026-11-18。接续[后台准入](resource-work-admission.md)与[Profiler 方案](profiler-resource-scheduling-plan.md)。
不改用户 Scene/资产，不删除 `.meta`、不清 Library，不暂存、不提交。本阶段不需要单独人工验收；此前 Profiler 人工 A 仍待反馈。

## 根因与范围

原先后台并发/结果保留已有限制，但执行结束不等于主线程提交完成。
Texture 的 ready 批次、Model CPU handoff 和 Preview 完成泵各自按固定数量推进，没有共用实际 CPU 耗时账本；
Model 准备和上传另有软预算。几条合法服务同帧都推进时，局部预算不能代表合计提交成本。
这是源码确认的准入缺口，**不是新实测的全部 Editor 卡顿/FPS 根因**。

选择在原队列消费边界加计费，不建立 Executor、第二份提交队列、模型缓存、TextureManager 或 Profiler 计时权威。
`ResourceCommitBudget` 是 Renderer 所有的主线程值型 ledger，组合原 `FrameWorkBudget`。
`CommitFrameBinding` 的 TLS 只是栈生命周期内的非拥有路由：Worker 无该上下文；初始化/关闭 drain 不受普通帧准入阻挡。
默认纹理初始化显式临时解除帧准入，结束恢复原上下文，避免在一个已耗尽预算的宿主调用里启动时形成自我等待。
实际段耗时使用 `steady_clock`，沿原 FrameDiagnostics 输出，不把泵之间的输入/UI/等待时间算成提交。

## 预算契约

| 账本/Owner | 额度 | 与共享上限的关系 |
| --- | --- | --- |
| 选定 CPU 提交合计 | 18ms、512 个原子步骤/Renderer 帧 | 一份余额；不是每服务 18ms，不是整帧 SLA |
| 轻量完成泵合计 | 2ms、32 步 | Texture 接收/注册/Resident 发布、Model handoff、Preview 接收共同消费；也扣上面 18ms |
| 原 Model 准备 | 16ms、128 ops、16MiB | 保留原 Owner；Mesh/纹理/释放/实例构造同时消耗共享实际 CPU 余额 |
| 原 GPU 上传录制 | 4ms CPU、256 copies、原配置 16/32/64MiB | CPU 使用 `min(4ms,共享剩余)`；完整已录制命令必须安全结束/提交 |
| 原 Preview | 每泵默认 8 完成；8MiB/帧、4 次 offscreen；原准备/输出/GPU/退休限制 | CPU 完成接收扣共享预算；GPU 图像/几何字节和实际绘制时间不是 CPU 毫秒 |
| 原 Model 上游 | 加载+待发布计划合计 2；上传保活 128MiB/2048 requests 水位 | 保留反压；上游 Scene 意图描述符列表仍未改为完整字节硬限 |

18ms 是保留历史 Model 16ms 加轻量 2ms 的**选定路径软 envelope**。上传 CPU 也吃同一 18ms，
因此这些局部额度不保证同帧全部耗尽，更不能把 16+4+2 宣称为共享 2ms。
16ms 沿用[原准备实测依据](model-commit-upload-budget-20261020.md)，没有把旧 Debug 数据当成本轮性能收益。

不可抢占的单 Mesh 转换/Vulkan 分配/实例构造可以超过准入预算。
空帧允许一个大原子步骤；**共享总账只给一次首项推进，不由每服务各自额外放行**。
记录 actual CPU、步骤数、最大单步、超预算次数与预注册原因；不承诺硬实时。
取消/失效结果清理不因普通发布额度耗尽而延迟，但真实清理段仍计费，可造成明确超限。
原 GPU Fence/退休维护不被普通发布预算阻断，不增加同步读回、逐帧 idle 或额外 Present。

## 推进、所有权与生命周期

- 前帧被共享预算挡住的类别按 Texture/Model/Preview/Upload 轮转，下一帧保护一个首步。
  保护步完成即释放；无工作 Owner 可主动让出。隐藏/已关闭 Owner 不调用时保护只活一帧，随后其他受阻类别轮转，不能永久封锁。
  此策略不抢占当前原子步骤；每个活跃、持续受阻类别在有限轮次得到一个可执行安全步。
- Model 两个准备计划逐帧轮换；单个大 Mesh 不会始终占据唯一首项。每帧仍最多 finalize 一个完整实例。
  CPU handoff、分帧 GPU 准备、完整几何就绪、最终 `create_model_instance` 是不同阶段；没有半个实例/半轮廓提前可见。
- 预算不足不 `take_result`、不变 Failed/Missing、不重做几何校验，不进入自动重试循环。
  Model ticket 保留原工作预留至 handoff；移交后由原计划/cache/upload Owner 保留，不凭 CPU 结束就删除账目。
- Texture 一次只在准入后取一个 ready 结果，防止批量 dequeue 后未处理的 `ready_taken` 永久搁置。
  队内按进入 ready 的时间 FIFO，不按 UUID 字典顺序饿死旧结果；Artifact 身份/Entry generation 在注册前复验。
  原 GPU Ticket 完成后的 Resident 发布也受轻量预算；失效/失败可继续 drain。
- Preview 沿原 `result_queue_` 与 output lease。泵接收后是 ReadyForGpu，不是假装 GPU Ready；完整 GPU 发布协议不变。
  同 Key 的新世代、最后消费者、Project token、session 检查与稳定失败/显式重试策略保持不变。
- Model 在每次 continuation 复验 Project/Scene lifetime、Registry、对象/组件、runtime/resource identity；
  在这些复验中刚变为 Cancelled 的 CPU 结果直接排空，不走旧 Missing 发布分支。
- ledger 不含锁、回调、领域指针、任务结果。实际操作不持全局调度锁；Preview 只保留原服务保护锁，
  Texture/Model/Vulkan 操作仍在原主线程/帧槽安全点，不搬到 Worker。

## 完成队列与反压

Texture：ready + Uploading 到 16 项，或待注册 ready 数据达到 64MiB 后，原 Queued Entry 暂停启动解码。
运行中的最多两份任务仍可结束；原准入 working 估算和 outstanding 限制继续持有至 Resident/失败/取消。
水位不是解码实际 RAM 硬上限，原子大结果及已运行工作可超水位；没有声称所有 Texture decode 峰值可精确由文件大小推导。

Preview：完成队列默认 64 条或 16MiB 水位后，原 Worker 在调用 provider 之前等待原 CV；取消/泵出/关闭唤醒。
只检查未接收完成队列，不因为整个 resident output 已满就永久暂停 LRU 换入。
已有 running Worker 最多各完成一份，原 32MiB output lease 仍是共享 CPU 输出硬界，别名只收一次。

Model：原两槽加上传水位已经把等待提交计划反压至加载准入；本轮不再造第二份 permit。
Profiler 的 Model 回压数是保留的 deferred Scene 需求数，表示尚未启动，不把它冒充每项全由 CPU 时间预算阻塞。

所有水位是停止**新增生产**，不是强杀线程或丢弃共享消费者。停止准入→协作取消→原 future/Worker drain→GPU Fence/资源退休规则不变。

## Profiler 与字节语义

原 FrameDiagnostics 每个宿主样本增加 `ResourceCommitMicroseconds/Steps/Overruns`。
资源区新增共享提交及四类行；显示**上一份已完整结束的 Renderer 维护帧**，携带 `source_render_frame`，
不把 UI 较晚执行的 Preview 漏算成完整当前帧。仍按原低频快照与单次 schema v3 导出，可选附加字段不破坏既有字段。
显示实际 ms/18ms、AwaitingCommit 数量/字节、最老等待微秒、最大步骤微秒、原因、延期及回压需求数。
子行没有独立可耗尽的 18ms 配额：轻量共同 2ms，Model/上传原 Owner 行仍显示其原预算。

- Model Worker 一次生成 payload scalar 与 ready 时间。Mesh/Model 复用 CpuAssetCache 原 payload 计量，Texture 用 `data.capacity()`；
  不在延期帧重遍历完整几何。它是**共享 payload 别名覆盖量**，与 CPU cache/上传保活有重叠，包含的材质/容器元数据不是整进程 allocator 精确值。
  待发布计划保留该 payload 覆盖量直到发布/取消，不因部分 CPU owner 释放便虚称物理 RAM 已归零。
- Texture ready 字节与时间索引增量维护；未接收 future 的字节/时间由 Worker control 原子发布，
  观察只查看准入有界的当前 loading 集合，不扫描历史 Texture entries。
  原 64 项 Ticket 轮询观察到 GPU 完成后，等待 Resident 发布的数量/CPU payload 与年龄也增量计费，
  未被原轮询观察的 GPU 完成不伪装已被 CPU 接收。可选年龄索引分配失败时年龄为 N/A，不令诊断失败中断正常发布。
- Preview 完成字节增量维护，取消/泵出/关闭都回收；output lease 是真实共享持有账，不再复制一份物理内存计数。
  Profiler 的 Running 为原 active preparations 数，AwaitingCommit 为完成队列数，不把已结束 Worker 仍计为运行。
  资产查询的 Preparing 图标仍表示 CPU 结果尚未由主线程接收；TaskTrace/Profiler 展示其真实 AwaitingCommit 阶段。
- Upload 行不为 UI 每帧扫描/去重全部 pending/in-flight payload；这两项未发布的独立字节/最老等待显示 N/A，
  不是零。原 Upload bytes、缓存、GPU 在途和退休仍由原 Owner 统计，不能与上述 alias coverage 相加当总 RAM。
- CPU 提交毫秒不能加 GPU Timestamp 当总帧；设备传输量不是 CPU 工作集，估算预留也不是实测驻留。

## 验证与未完成边界

新增/扩展确定性测试：共享时间/数量、原子超限原因、跨帧轮转/大步骤公平、无帧上下文、
Preview 完成拥塞→暂停 provider→泵出恢复/不重准备/不完整结果不可见、关闭后外部 alias 保持收费，
Texture 水位、受控 reader、未接收 future 计费、取消/旧 generation、FIFO/单项取出，
Model ReadyToCommit 等待保留 lease/一次 payload 统计、原提交身份回归，
上传跨帧原字节切片/Shutdown 绕过普通预算，以及 Profiler 完整帧身份/导出字段。
新增排序测试使用 ledger 显式时长、latch/受控任务，不用 sleep 碰运气；原测试已有 sleep 未机械重写。

最终源码版本已重建相关测试与 SenTwinEditor/SenTwinPlayer Debug（VS bundled CMake/CTest 3.31.6-msvc6，`--parallel 6`）；
依赖 Managed Debug 增量构建成功，0 warning/0 error。无 Native/Managed ABI 变更。
首次夹具编译曾遗漏显式头文件依赖，补齐后重新构建并运行最终版本，未跳过测试/放宽断言。

- **24/24 相关 CTest 通过，25.45 秒，0 跳过/NotRun**。覆盖提交预算、准入、Model load/delete/references/Scene restore、
  Texture/Preview 原 Owner、上传/Chunk Scheduler、FrameDiagnostics、Profiler 及三项真实 Vulkan fixture。
- ResourceCommitBudget、AssetLoadJob、TextureResidencyManager、AssetPreviewService、GpuUploadQueueShutdown、ProfilerModel
  **各连续 5 次通过，合计 30 次，34.41 秒**。新增 40 个 Preview 完成结果同一积压批次必须跨帧推进，
  Running=0 与 AwaitingCommit=40 可区分；FIFO 不按 UUID 排序、取消/别名收费、初始化/Shutdown 绕过普通帧预算均有断言。
- 真实 Vulkan fixture 另以 verbose 复跑 **3/3 通过，2.69 秒**：

```text
TextureMaintenance: Cache=256 Checks<=64 SharedCommitBudget=1 ValidationErrors=0 LoaderEnvironmentErrors=2
TexturePreview: submitted delete/close rejects publication; retained through drain; validation errors=0
ModelPreview: demand expiry rejects publication; retained through Fence; indexed draws=2 triangles=2
  red=506 green=506; GPU output=Ready; Validation errors=0
```

纹理维护 fixture 包含**真实 Vulkan 上传门控、已耗尽宿主预算中初始化默认纹理、完整 Resident 发布及退休**，不是只编译 Shader。
每个 Vulkan 进程均另报两条既有 Steam Loader 缺失 JSON 环境消息（Overlay/Fossilize），与 Khronos Validation 错误分列，
没有删除系统 Layer 或修改注册表来隐藏它们。没有声称覆盖其他 GPU/驱动。

日志位于 `build/sentwin/resource-commit-final-build-debug.log`、`resource-commit-final-ctest.log`、
`resource-commit-final-repeat.log` 与 `resource-commit-final-vulkan.log`。
本轮修改范围 whitespace 检查按仓库既有 CRLF 语义执行；不顺手修无关工作区改动。
仍沿用既有 `src/math -> src/input/math` 兼容 junction，没有删除/重建该目录。

未接共享 CPU envelope：Registry 原分片发布、Environment 导入磁盘事务/运行时完整环境注册、
Chunk 恢复/需求计算、GPU Preview 实际 command record、普通缓存/退休维护、其他编辑器导入/构建提交。
这些仍沿原 Owner/预算，不是全引擎硬 18ms。特别是 Environment 主线程文件发布和不可拆 ModelInstance/驱动分配仍可能产生尖峰。
没有本轮 Release 性能或用户项目实测，不承诺 FPS；原空 Scene 残余与此前人工验收状态不改变。

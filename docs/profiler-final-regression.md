# SenTwin Profiler、调度与无变化帧最终回归

2026-11-19。此轮承接主线程提交预算和无变化帧维护检查，不新增阴影/LOD算法、Executor或Job System。
保留用户修改，不暂存/提交，不改用户Scene，不删除`.meta`、清Library或全量Reimport。
**本轮相关自动回归与当前配置测量完成；人工集中验收B待执行/反馈，尚未标记通过。**

## 已确认并处理的维护缺口

- 原GPU Mesh与Texture统计已经增量化；原Pending索引、64项轮转、Ticket/Fence/延迟退休继续使用，不重复重写。
- 修复前CPU Asset Cache的`statistics()`遍历Model/Mesh求字节及引用；`collect_unused()`在预算内也遍历所有Mesh，超预算还收集/排序全体候选。
  现字节在插入、同UUID内容替换、失效、回收与clear时增量更新；普通统计不扫描条目，引用数未采样明确为N/A。
  显式`detailed_statistics()`与`debug_validate()`保留全量对照，不放进正常帧。超预算每次最多检查64项，游标公平前进，
  释放前重验引用及冷却；非零字节额度允许首个不可拆大资源推进，零额度不释放。原CPU Mesh预算与300帧冷却不变。
- 修复前Preview `stats()`每次扫描cache及消费者；预算检查即使预算内也多次遍历cache计失败/字节。
  现原CacheEntry按状态转移维护摘要，队列元数据字节增量计数，统计不扫描历史cache。
  仍检查真实active worker/GPU work的消费者权限；这些活跃工作访问另计，不把它们藏成零工作。
  消费者总数是上次有界到期泵后的注册租约数，`demand_expiration_pending`说明尚有过期项；
  Worker/GPU发布仍按当前时钟验证，不能因为摘要暂未扣除就授权旧任务。
  缓存压力检查共享每帧64项额度，含Worker输出准入寻找可释放CPU owner；轮转索引不成为第二缓存权威。
  新Key在条目容量仍满时返回Waiting，不启动provider；普通命中不重新准备/验证，不解除Failed锁存。
- Registry发布/快照复制、ShadowCaster收集及PendingChunk清理增加实际访问计数。Registry无变化仍沿30秒核对与32项分片，
  不因诊断触发强制Refresh。阴影收集仍按实际灯/面执行：Point六面不能按一次Spot成本报告；未重写阴影算法或复杂缓存。
- Project显示列表继续按目录Generation/搜索Key复用，单元格仍裁剪后才发Preview请求；没有按猜测重写Project或Inspector。

以上是源码确认的工作路径变化，不是可靠的旧二进制同条件性能A/B；不计算提升百分比。

## 采样可信性修正

实跑发现旧`Window::record()`把最后一个阶段当作未归因时间；追加阶段后会覆盖`ShadowCasterCollect`。
现在按`Stage::Unattributed`的明确索引计算残余，遍历其余全部独占阶段，原阶段索引不移动。
回归用尾部阶段3ms、Events2ms、总10ms验证尾部仍为3ms、未归因为5ms；已派生残余不再作为工作量重复相加。
首轮Debug驱动及中断样本不作为最终性能证据。PowerShell驱动明确删除未启用环境变量，避免`getenv()`读到空字符串；
截断/无最终结果日志明确失败，不静默忽略。

## 已接入的线程、队列与预算

| 路径 | 执行/Owner | 后台并发/队列 | 提交与维护 |
| --- | --- | --- | --- |
| Model Artifact Read | Scene需求由Renderer提交；原AssetLoadJob async；Renderer拥有发布权限 | 类别最多2，原加载+发布两槽；gate最多16 token/32MiB描述符/1GiB工作估算 | 完整handoff/逐Mesh准备/完整ModelInstance；原16ms/128步骤/16MiB，并扣共享CPU账 |
| Texture Artifact Decode | 原ResidencyManager async/工作索引 | 最多2，gate最多256 token/8MiB描述符/2GiB工作估算；未知工作64MiB | CPU接收、GPU注册、Resident发布扣轻量共享账；ready+uploading16项或ready64MiB反压新生产 |
| Preview Prepare | Inspector/Project消费者提交；原Preview Worker与同一cache/结果队列 | 默认1；原256请求/2MiB元数据，准备64MiB、输出32MiB；完成64项/16MiB水位；gate16 token/2MiB描述符/128MiB估算 | 完成接收扣轻量账；原8MiB/4离屏预算、失败/取消/代际规则保留；缓存检查每帧64项 |
| GPU Upload | 原Renderer/GPU安全点、BatchSlot/Ticket/Fence | 不移到任意Worker | 原4ms录制CPU/256 copy/16或32或64MiB；CPU同时扣共享余额，原安全退休不被普通发布预算挡住 |
| 共享准入 | 值型ResourceWorkAdmission，不是Executor | `T=min(4,max(1,H-2))`，CPU/I/O各`min(2,T)`；混合任务同时占两类，因此本机最多2个此类执行 | 估算预留不是实际RAM；前台优先，原8次burst公平性与RAII/取消保留 |
| 共享提交 | Renderer所有ResourceCommitBudget，无任务/Scene所有权 | 后台完成与AwaitingCommit分别计费 | 所选路径共同18ms/512原子步骤软envelope；Texture/Model handoff/Preview接收共同2ms/32步，不是每服务各拿2/18ms |
| CPU/GPU cache、纹理与Chunk清理 | 原Owner | 不新增任务池 | 预算内CPU/GPU cache检查0；CPU/GPU压力及退休分别最多64检查，Texture各阶段原上限保留 |

准入共享描述符48MiB/工作估算4GiB；未知描述符按64KiB、未知Model按256MiB、Texture/Preview按64MiB保守计费，非实际分配承诺。
普通Worker只做合法I/O/解码/CPU准备；Scene/Registry/完整实例发布仍在主线程，Vulkan上传/Descriptor/退休仍沿已有Renderer安全点。
Permit只拥有值型请求，取消点、共享消费者、Scope/Generation及future/Worker drain继续由原Owner决定；不让Profiler/准入拥有领域对象。

未迁移：Registry save/verify、环境预计算及运行时环境、Model Import/Delete、外部编译、目录/脚本/字体辅助future、
Scene验证/Input异步、一般缓存/退休、Chunk恢复/需求计算、GPU Preview实际录制等仍沿原Owner和预算。
上游Scene Model意图队列与所有异步实际RAM不是本轮硬封顶；不是全引擎Job System或全部主线程18ms硬实时保证。

## 测量协议

`tests/editor/RunProfilerAcceptance.ps1`只复制build下带标记的既有安全夹具，保留Assets、Library、source/meta/Scene哈希与UUID。
每次新目录/新进程，不覆盖旧证据；运行配置和二进制由命令指定。无需操作用户原项目。

| 组 | 原采集开关 | 面板 |
| --- | --- | --- |
| A off | CPU/GPU详细采集关闭，legacy逐帧日志关闭 | 隐藏 |
| B light | 原轻量采集开启，细粒度Scope/任务事件关闭 | 隐藏 |
| C detail | 原详细CPU/任务/GPU采集开启 | 隐藏 |
| D panel | 同C | 显示，沿原250ms只读快照 |

同一安全Scene/相机/成像尺寸、DPI与原Mailbox优先/FIFO回退策略；不改VSync、LOD、阴影或相机来制造低计数。
每组稳态至少3秒预热，再固定10秒采样；另按真实Job、ModelPlan、Chunk需求、Ticket、Pending清理和退休资格判稳态，
Project Preview独立等待，不把删除后的前120帧当清理完成。
预热门槛通过后，周期性Registry/Preview维护仍计入固定窗口，不因为其开始工作而筛掉较慢帧或无限拉长窗口；resize另计跳过。
包含新空Scene、Project大模型目录、四种资源同时加载、实际Model draw后批量删除、另一空Scene、Undo/Redo/共享实例、上传中切Scene。
新进程upload-close另覆盖后台工作/真实票据存在时关闭；真实跨Project窗口操作由集中手验与既有生命周期自动测试分别报告。

所有组使用相同测试驱动帧末间隔Stopwatch和标量峰值观察；这是有测试观察开销的当前样本，不宣称无插桩引擎基线。
A组没有偷偷开启Profiler来取分项：只报告帧末到帧末间隔，Host scope/CPU分项/GPU均N/A。
B/C/D额外读取原完整Host样本，Host span与上述interval分开。统计最多保留最近1024个数值样本，
报告实际总帧、统计n与窗口；不称1024点一定覆盖全部10秒。GPU快照128帧，按提交/完成/视图/灯/面分别分析，不相加inclusive区间。
任务最后4096事件、Dropped/producer overflow/覆盖分列；缺失起点或细节关闭的时间为N/A。
gate执行峰值仅指三条已接路径，不等于全部Worker/外部进程线程数。准备/待提交/驻留alias字节不相加当RSS。
运行峰值为同一驱动在帧边界观察到的高水位，不能保证捕捉全部亚帧瞬时峰值；并发硬上限另外由受控屏障测试验证。
`nonwaiting_host_wall_ms`是同一帧Host span减去独占等待、Present及主动限帧的墙钟余项，不是操作系统CPU活跃时间；
分位数从各帧结果计算，不能将几个P95相加。未执行主动限帧为N/A，而不是测得0ms。
取消至首次Scene归静单独计时；CPU任务Cancelled终态、GPU Fence完成、Warm cache保留不是同一时刻。

Player仍使用原宿主`FrameDiagnostics::Frame`、Renderer阶段与QueryPool。补充显式
`SENTWIN_CPU_CAPTURE_EXPORT`包外绝对目标时，沿原`CaptureExporter`在运行13秒后异步导出一次。
默认不启用，不增加Pass、GPU等待、资源任务或持续写盘。`TestLocalLightPlayer.ps1 -Profiler detail -Seconds 30`
同时验证正常退出、包SHA256不变与schema3导出；离线分析最多取最近10秒且受1024/128帧容量限制，公开真实窗口。
独立Player没有Project预览/Profiler面板；这些项是Editor专用，不在Player伪造对应任务或GPU Pass。

## 构建、测试与当前样本

正确性不设置FPS阈值；Debug时间不当Release性能。

- Editor/Player/托管Debug及本轮相关原生目标构建成功；Release Editor、Player、Query测量目标与托管发布依赖构建成功。
  最终宿主构建：`build/sentwin/profiler-final-debug-host-final.log`、`profiler-final-release-host-final.log`。
- 相关CTest 38/38（84.98秒）加发布3/3（31.04秒），0失败/0跳过，共41个不同测试。
  覆盖CPU/GPU诊断、准入/提交、缓存、Registry、Scene恢复/删除、Chunk/LOD、Managed生命周期、PBR/颜色/法线、局部阴影及正式发布。
  日志：`profiler-final-related-ctest.log`、`profiler-final-publication-ctest.log`。
- 六项核心各重复5次：30次全部通过（40.55秒），日志`profiler-final-repeat-ctest.log`。
- 真实Vulkan显式复跑4/4（3.98秒）：Query两槽重用/取消/溢出/Scene-resize身份、Texture256项维护/共享提交、
  Preview真实indexed/HDR/PBR像素及Fence退休、Directional/Spot/Point混合/多视图/1000空帧。
  每项Validation errors=0；每进程另有两条已存在的Steam隐式层JSON缺失Loader消息，未改注册表屏蔽。
  日志`profiler-final-vulkan-validation.log`；这些是GPU正确性夹具，不是CPU模拟或独立Player烟测。
- Debug隔离Editor full驱动通过9个采样阶段（538.95秒，含初始化、核对与预热门槛），上传中关闭驱动通过（122.85秒）；
  各16个受保护source/meta/Scene哈希不变。目录`resource-acceptance-profiler-debug-final-20261119-r3`及`debug-close-20261119-r1`。
  非性能样本，前者取消归静还含当时Registry门槛，最终Release驱动已单独排除无关Registry等待。
- 新Debug正式包`build/local-shadow-acceptance-592b7a24/Player`：独立进程30秒、正常关闭exit0、包SHA256不变，
  导出1024帧/实际6.277秒有界窗口。证据`player-smoke-20261119-131110`，不等同人工视觉验收或Release性能。
- Release正式包由匹配的Release发布验证器生成于`build/profiler-player-release-20261119-r2/Player`。
  早期错误地用Debug验证器选择Release输入的r1被正确拒绝（要求Debug native依赖），失败日志/目录保留，未混入Debug DLL凑成功。
- 修正测试驱动N/A汇总后，Editor/Player/Managed Debug及Editor/Player Release再次构建成功：
  `profiler-final-debug-observer-build.log`、`profiler-final-release-observer-build.log`。12项最终定向CTest再次全部通过，11.95秒，
  `profiler-final-observer-ctest.log`；它们属于上述41个不同测试，不能再加成53个不同测试。

实测设备：Windows 11 10.0.28000，AMD Ryzen 7 5800H（8核16线程），可见RAM约31.85GiB，
RTX3060 Laptop 6144MiB，NVIDIA610.74（Vulkan driver=2559737856）。系统含GameViewer虚拟显示适配器，实际Vulkan选择RTX3060。
不锁GPU频率或声称实验室隔离；采样期间不并发构建、CTest或其他本轮GPU夹具。

独立Query开销夹具（Release，Validation关闭）：6 compute dispatch×256组×64线程×128整数循环，64KiB输出，无窗口/Present。
40帧预热、每块200样本，off/on/on/off/on/off，开关各600样本；queue0、64有效位、period=1ns。

| Query采集 | CPU录制 P50/P95 ms | 安全点读取 P50/P95 ms | 独立参考GPU区间 P50/P95 ms |
| --- | --- | --- | --- |
| off | 0.0089 / 0.0162 | 0.0004 / 0.0011 | 0.042880 / 0.044448 |
| on | 0.0104 / 0.0175 | 0.0012 / 0.0021 | 0.049120 / 0.053024 |

日志`profiler-final-release-query-overhead.log`。off也保留夹具自身参考Query以观测相同工作，不是完全无Query引擎；
这些非零成本只适用于这个微型负载，不外推整个Editor、复杂模型或“Profiler零成本”。这轮未启用Validation，不能用其Validation计数0代替上面的真实Validation运行。

### Release Editor四组当前样本

四组各新进程，实际顺序A→C→B→D；每组9阶段均正常exit0、16个保护文件哈希不变。
目录为`build/sentwin/resource-acceptance-profiler-release-{off,detail,light,panel}-20261119-r1`，
各有`profiler-summary.json`、原日志及B/C/D的逐阶段schema3快照。
本组Editor SHA256：`B58B32A285E34A62C76FA5395F21A8AB38B475F4EAE0A11D9CA138C4FC025F42`。
以实际采样layout为准：framebuffer/Game为800×529，Scene为1280×720，DPI1，focused=true、iconified=false，
相机`[0,2,8,0,-0.15]`。四组所有阶段一致，不能把桌面尺寸冒充实际framebuffer。

下表均为同一驱动的**帧末interval P50/P95/Max ms；n**。A不启用Recorder来补CPU/GPU分项。

| 阶段 | A off | B light隐藏 | C detail隐藏 | D detail显示 |
| --- | --- | --- | --- | --- |
| 新空Scene | 14.44/16.34/62.09;719 | 9.41/11.14/62.55;1020 | 9.45/11.17/36.95;1020 | 9.61/11.65/33.97;1004 |
| Project大型模型请求 | 15.28/17.16/38.20;682 | 9.29/11.13/38.57;1024 | 10.08/12.34/34.84;953 | 9.95/12.08/33.63;967 |
| 释放Preview需求 | 15.13/17.55/40.45;672 | 9.24/11.22/33.51;1024 | 9.83/12.35/34.44;974 | 9.69/12.19/72.61;988 |
| 四模型实际加载绘制 | 18.04/20.76/47.91;569 | 11.27/13.26/57.36;855 | 11.78/13.70/36.11;830 | 11.47/13.84/59.62;845 |
| 删除后归静 | 15.27/18.03/34.78;695 | 10.16/11.89/43.68;945 | 10.68/12.70/65.11;904 | 10.41/12.88/45.66;920 |
| 切到另一空Scene | 11.21/15.86/34.75;846 | 10.71/12.77/81.41;893 | 10.69/13.23/34.24;904 | 10.38/12.66/34.03;924 |
| Redo后 | 11.70/13.62/37.16;830 | 10.80/12.58/34.51;897 | 11.57/16.19/36.16;822 | 10.95/13.31/36.93;875 |
| Undo/Redo共享实例后 | 11.69/13.94/52.95;826 | 10.83/13.63/35.00;887 | 11.49/14.47/37.55;842 | 11.13/13.30/33.80;874 |
| 上传中切Scene归静 | 12.40/14.40/36.76;785 | 11.33/13.32/35.65;863 | 11.65/13.69/36.16;834 | 11.55/13.84/48.25;837 |

每阶段固定10秒墙钟；超过1024帧时表内只覆盖最后1024点，`total_frames`与`measurement_wall_ms`另列于JSON。
这些是当前配置的一次有序观测，不是交错重复实验：A比B/C/D慢不能解释为“Profiler提高性能”。
系统负载/频率和不同进程缓存状态未被严格隔离，不能由表计算可靠诊断开销百分比或修复收益。
同工作Query微负载的非零开销独立列于上节；C/D面板样本也不能证明面板零成本。

同一原Host样本的分项举例（各自P50/P95/Max ms，不能将分位数相加）：

| 组/阶段 | Host span | 非等待墙钟余项 | GPU等待CPU | Present CPU |
| --- | --- | --- | --- | --- |
| B新空Scene | 9.4084/11.1387/62.5434 | 8.7401/10.1769/62.1475 | 0.2859/1.4882/2.0585 | 0.2137/0.3213/0.7497 |
| C新空Scene | 9.4409/11.1586/33.2359 | 8.9130/10.4057/32.7949 | 0.1837/0.9769/2.4672 | 0.2272/0.3721/1.0919 |

全部B/C/D阶段均提供`host_span_ms`、`nonwaiting_host_wall_ms`、`gpu_wait_cpu_ms`和`present_cpu_ms`；
本轮没有主动限帧，`intentional_throttle_ms=null`为未执行，不是实测0。

**大型预览的真实结果是预算拒绝，不是渲染成功。** 两份既有`large/sx1.fbx`、`large/FQ_6_RX_0_00m.fbx`请求均最终Failed，
`BudgetRejected=2`，稳定不自动重试；释放后消费者到期，没有遗留GPU工作。这只验证拒绝/归静成本。
实际Preview GPU绘制、颜色/HDR/PBR、取消与Fence退休由单独真实Vulkan ModelPreview夹具覆盖，
不将这两份工业模型成功预览或其FPS标通过。四份场景资源`Triangle.obj/woman.fbx/AK117.fbx/pk.fbx`
实际达到4个绑定Model、31个Mesh cache条目、115 Draw；它们是已有隔离夹具输入，不作为新发布示例资产。

### 稳态、提交尖峰与内存口径

A/B/C/D分别观察到混合准入Running峰值2、工作集估算预留峰值512MiB；这不是整个引擎线程/RSS上限。
四组帧边界Upload请求峰值172/172/168/168，ledger等待项峰值144/124/130/169（含Upload lane，不全是CPU AwaitingCommit）。
原子单步峰值678.108/442.830/505.877/428.667ms、同帧提交峰值679.535/446.934/508.137/429.875ms，
每帧超限最高2/2/2/1次，观察到的最老等待最高912.782/770.378/814.607/526.546ms。
这些包括稳态采样前的加载阶段，不能用表内稳态帧Max掩盖；18ms不是抢占式硬实时保证。
没有因此放宽预算断言或把大任务永久拒绝；归静/实际绘制证明本样本能推进。

首轮r1驱动错误地把Upload未发布字节的`UINT64_MAX`与其他lane相加，故其
`process_peaks_so_far.awaiting_alias_bytes`**无效，按N/A报告，绝不是18EiB实占**。
修正仅在测试驱动：按lane独立记录已知alias覆盖峰值和unknown标记，禁止跨Owner相加；总字段固定null。
资源Owner、原UI的N/A及实际调度不变。修正后的补测另列，不覆盖旧证据或混入四组时间表。
Preview准备/完成/retained峰值0是这两次预算拒绝样本的帧边界观测，不是所有Preview零工作集。
CPU cache当前统计只覆盖被查询的AssetManager Owner；0不代表所有AssetLoadJob结果、待发布别名或进程RSS都为0。

补测`resource-acceptance-profiler-release-detail-20261119-r2`9阶段通过、exit0、16文件哈希不变，
Editor SHA256=`DA916AD55D4288929C68F3C9163DC31000F5557FE634F1D54EFDE4C49A38E74D`。
逐lane帧边界高水位：Model等待1项/alias覆盖166,137,466字节（158.441MiB），Texture与Preview等待0项/已知覆盖0，
Upload等待168项，字节unknown=true（曾观察到的known-only=0不能解释为实际上传内存0），总alias字段null。
准入描述符9,464,626字节（9.026MiB）、工作估算512MiB、Running2，帧边界Queued/Granted峰值0；
任务事件的排队等待非零，不能用帧边界未观察到Queued推断从未排队。
最大单步439.629ms，真实lane=`model`、原因=`Atomic Mesh preparation`；同帧提交441.041ms/最高26步，最老等待534.971ms，
单帧最高超限1次、回压需求2。归静580.512ms，真实上传中切Scene归静44.156ms；Dropped/overflow/fault均0。
没有以此修改原子资源完整发布或偷偷提高预算，尖峰是保留的限制。

C组新空→删除后→另一空Scene的实际每帧**最高访问数量**：
CPU统计/CPU预算、GPU Mesh统计/预算/退休、Texture统计/预算/退休、Preview统计/压力/活跃工作、
PendingChunk清理均为0/0/0；Registry snapshot为0/0/32（切Scene后有正常周期分片核对），change均0。
Directional Collector调用1/1/1，但Model/Chunk访问0：保留每帧合法性检查，未以停更换低计数。
新空Mesh cache条目0，删除后及另一空Scene均31；warm owners为11→111→111，
而Scene Model、Chunk引用、pending/in-flight owner、退休条目均归零。
这区分了正常Project warm cache与GPU在途退休；没有强制清cache来证明清理。
CPU192条目/Preview128条目各2048轮测试另外验证非空历史下的O(1)摘要与压力最多64检查，不以空cache证明复杂度。

原空Scene的EditorUi残余仍存在。C组沿真实`draw_inspector/draw_project/draw_hierarchy`调用边界的独占P50/P95 ms：

| 阶段 | 新空Scene | 删除归静 | 另一空Scene |
| --- | --- | --- | --- |
| Inspector | 7.5020/8.7259 | 8.7047/10.4405 | 8.7163/11.0090 |
| Project | 0.7028/0.8758 | 0.7199/0.9435 | 0.7066/0.9624 |
| Hierarchy Prepare | 0.0330/0.0408 | 0.0337/0.0555 | 0.0359/0.0565 |
| Hierarchy Draw | 0.0060/0.0077 | 0.0064/0.0100 | 0.0065/0.0100 |
| Preview Statistics | 0.0016/0.0023 | 0.0016/0.0024 | 0.0016/0.0023 |
| CPU Cache Statistics | 0.0002/0.0004 | 0.0002/0.0004 | 0.0002/0.0004 |
| Registry Maintenance | 0.0005/0.0008 | 0.0005/0.0008 | 0.0013/0.1358 |

Inspector边界是本样本主要CPU成本，**内部具体根因待定位**，不推断成某个控件/资源扫描已经解决。
Preview Query在这些稳态没有执行为N/A，不填0；EditorUi父阶段的exclusive余项不包含上述子阶段，不能拿它冒充整个UI成本。
没有为了追求FPS扩展Inspector重写、冻结相机或更改阴影/LOD算法。

### 任务与GPU分项证据

C组最终快照每TaskId只取最近事件，不跨9份快照重复计同一任务。
以下为queue wait/execution/awaiting commit/commit的P50/P95 ms（n见列；不是OS线程CPU时间）：

| 类型 | n | Queue | Execution | Awaiting Commit | Commit |
| --- | --- | --- | --- | --- | --- |
| ModelLoad | 9 | 24.1530/134.6317 | 2.9127/3151.3172 | 9.9018/498.4772 | 0.7851/23.6468 |
| PreviewCpu | 2 | 0.0320/0.5628 | 0.5234/0.6727 | 1.5417/2.0733 | 0.0001/0.0005 |
| RegistryVerify | 4 | 0.0353/0.0376 | 17560.6419/20886.3774 | 6.0610/25.9806 | 0.3414/0.4584 |

Registry时间是原分片/后台核对任务生命周期，不是每帧主线程冻结17秒；此服务未迁移到共享准入。
ModelLoad Task的Commit是其发布边界，不能代表整个跨帧Mesh/GPU准备账本；长原子步骤见前节。
Texture真实decode由独立Player detail观察1个：queue0.0428、execution1.1051、await1.1753、commit0.0045ms；
不是将已缓存Model材质绑定伪报为新decode任务。
这些导出没有完整的cancel-request→Cancelled终态配对时该项N/A，不能以Scene归静时间代替。
受控取消/旧Generation/Permit释放由独立确定性测试覆盖。
四组所有逐阶段导出Dropped/producer overflow/recorder faults为0；C/D task覆盖丢失为0。
关闭详细事件的B/A不能据此宣称记录了完整任务历史。

C组4模型实际绘制末尾GPU快照（queue0，period1ns/64有效位；每个实例独立P50/P95/Max ms）：

| Pass/view | n | GPU时间 |
| --- | --- | --- |
| Frame/Shared | 128 | 1.123136/1.965024/2.246976 |
| DirectionalShadow/Shared，单灯面0 | 128 | 0.014848/0.015616/0.016096 |
| SceneModel/Scene | 128 | 0.188416/1.113088/1.562624 |
| SceneDisplay/Scene | 128 | 0.018432/0.019456/0.020480 |
| SceneHiZ/Scene | 10 | 0.072704/0.074208/0.074208 |
| SceneCull/Scene | 10 | 0.903168/1.352704/1.352704 |
| Presentation | 128 | 0.056320/0.059392/0.061440 |

这些区间可包含/重叠，不求和当GPU帧时间；Compute只有实际执行的10份样本。
本Editor夹具没有启用Spot/Point深度Pass或World UI，不能伪造0ms；局部光共存/六面、多视图和UI/PBR像素正确性由独立GPU回归覆盖。
提交/完成/视图/owner/face/generation身份及延迟在原schema3 GPU帧内，汇总不把最新GPU贴到错误CPU帧。

取消/清理到首次Scene归静（ms；保留Project warm cache，不等待无关Registry verifier）：

| 组 | 批量删除后 | 真实上传票据中切Scene后 |
| --- | --- | --- |
| A | 837.029 | 51.066 |
| B | 562.126 | 56.491 |
| C | 606.127 | 61.890 |
| D | 566.210 | 59.541 |

这包括需求/jobs/plans/chunks、票据和退休的帧边界归静，不是某个Worker收到cancel到终态的精确延迟。
切Scene时实际存在105–210个Mesh ticket、1个Model上传计划和69–73个pending请求（D为48），不是空队列切换伪测试。

### Release Player独立运行

匹配Release正式包`build/profiler-player-release-20261119-r2/Player`分别light/detail新进程运行30秒，
两次均进入真实Scene Renderer、正常WM_CLOSE、exit0、包文件SHA256不变。
证据目录为该包父目录的`player-smoke-20261119-133300`和`player-smoke-20261119-133331`。
包带导入Model/Chunk、Alpha Mask和局部光；这是正式运行时资源路径，不是与Editor四模型夹具完全相同的场景，不能互比FPS。

| 模式 | CPU n/真实窗口秒 | Host span P50/P95/Max ms | 非等待余项 P50/P95/Max ms | GPU等待CPU P50/P95/Max ms |
| --- | --- | --- | --- | --- |
| light | 1024/0.591883 | 0.5039/0.8567/1.6219 | 0.2927/0.4089/0.8196 | 0.0620/0.3887/1.0677 |
| detail | 1024/0.600967 | 0.4899/1.0126/1.3226 | 0.3003/0.4031/0.7929 | 0.0544/0.5747/0.8644 |

Present P50/P95/Max为light 0.1138/0.1810/0.5168ms、detail 0.1171/0.1909/0.4865ms；主动限帧未执行。
13秒导出门槛时1024帧只保留约0.6秒：这是短稳态尾窗，**不是完整30秒性能/峰值记录**。
GPU最近128帧按实际实例导出；未重绘的Point面不伪造计时。没有Editor面板/Project预览是正确的未执行状态。
进程烟测、上述Recorder样本和包Shader GPU像素验证分开报告，均不能代替用户视觉验收。
Release包Player SHA256=`BF038461F9DEB0DB1A276833E330304C1D1801697FDC55415838B83C3E31CEBD`，
与最终Release runtime构建输出一致；Editor测试驱动的后续修正不改变这个Player二进制。

包Shader另交由三个Debug Vulkan验证进程读取**包内**`Data/Shaders`：正式PBR/颜色/法线/HDR/Alpha与导入Chunk绘制、
`--local-shadows`混合预算/多视图/1000空帧、`--point-lighting`六面/12边/8角及其他光/IBL/Emissive隔离均通过。
三进程各Validation errors=0、各2条既有Steam Loader缺JSON消息，日志`build/sentwin/profiler-final-release-package-gpu.log`。
它是Release Artifact的真实GPU像素/生命周期验证，不是Release性能测量，也不是在Player窗口里执行的像素断言。
没有新增诊断逐帧`DeviceWaitIdle`、Query WAIT_BIT、同步读回或额外Present；原Player Shutdown的一次设备安全等待保留。

### 覆盖与仍待验证项

| 项目 | 自动证据 | 边界/未执行 |
| --- | --- | --- |
| 并发/分类/公平、队列/字节、异常/取消/Permit、嵌套等待 | ResourceWorkAdmission/CommitBudget/原Owner受控屏障测试及重复运行 | 不是所有async纳入额度；帧边界peak可能漏掉亚帧峰值 |
| 删除、Undo/Redo/共享实例、上传中切Scene | 四组真实Editor驱动、Scene/Chunk/AssetLoad测试 | UI快捷键/拖动手感待B |
| Project/Scene代际、加载中关闭、Shutdown | 原生命周期CPU/GPU测试及Debug真实upload-close | 同一Editor窗口后台任务中跨Project操作待B，未冒充已实跑 |
| PBR/颜色/HDR/法线、方向/局部阴影、LOD/Chunk、GPU cache | 相关CTest、真实Vulkan像素/Query/维护及发布 | 不增加新算法，不代表所有工业输入已验证 |
| 发布包独立Player | Debug/Release正式打包、正常运行/退出、包哈希、独立包Shader像素 | Player窗口人工视觉、其他GPU/驱动待B/设备验证 |
| Profiler快照/容量/历史/导出、面板显示与隐藏 | 独立Model/Panel测试、四组真实运行 | DPI/Dock/交互可读性及不可写目标提示待B |

没有可靠旧版本同条件前测，不计算收益百分比。现状仍有长原子提交、Inspector主要CPU成本、两份大型预览预算拒绝、
未迁移服务/上游意图字节边界；不得以自动回归通过把这些限制或原工业模型FPS问题关闭。

## 集中手动验收B（自动回归后一次反馈）

1. 在**Editor的隔离工程/完整项目副本**操作，不是在Player里测试编辑命令。Hub指向本轮`build/sentwin/Debug/SenTwinEditor.exe`（正确性）或`Release/SenTwinEditor.exe`（单独记录性能）；不要混报。记录GPU、DPI、Scene/Game尺寸及VSync，去掉legacy诊断日志环境开关；保留Assets/Library/`.meta`和UUID，不改原Scene。
2. View→Profiler：light与detail各采样，检查Host/GPU身份、等待/Present/限帧、N/A原因；显示/隐藏面板不应创建资源任务。
3. 同时请求数个已有模型/纹理及大型Project预览：检查Queued/Running/AwaitingCommit、实际提交ms、积压/最老等待与回压；前台响应且后台最终推进。
4. 模型实际可绘制后删除，等待真实加载/上传/退休归静；再切另一个空Scene。Warm缓存可留，但Scene/Chunk Demand/旧任务权限不得残留；Undo/Redo及共享实例正常。
5. 上传中切Scene、后台任务存在时切Project/关闭，重开；检查无旧结果覆盖、无限重试/延期、卡死或崩溃，不清Library证明清理。
6. 暂停Profiler显示、选尖峰、清诊断历史、导出一次；引擎继续运行且资源缓存不被清空。然后单独运行`build/profiler-player-release-20261119-r2/Player/SenTwinPlayer.exe`验证显示和关闭；自己的脚本/交互须在自己的安全测试项目发布包另验，自动夹具包不冒充覆盖任意用户脚本。
7. 集中反馈步骤、首个异常、日志/导出路径及必要截图。未执行项标未执行；收到反馈前人工B和原工业模型FPS问题均不标通过/解决。

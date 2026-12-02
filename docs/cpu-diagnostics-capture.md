# SenTwin CPU 与后台任务采集

后续[Profiler面板](profiler-panel.md)复用原快照/导出，schema升至v3，默认文件为`profiler-capture-*.json`；以下保留CPU批次的历史验证，不代表新面板手验通过。

2026-11-16～17。本批扩展原 `FrameDiagnostics`；不是第二套计时/资源调度权威，不改变资源预算、LOD、材质、阴影和模型发布规则。
本批没有用采集功能证明原空Scene/FPS问题已经解决，也没有进行新的Release性能测量。

## 使用与数据边界

Editor既有View菜单新增“CPU性能采集”“细粒度CPU与任务事件”“导出CPU采样”，均走原主题和本地化。
菜单开关在下一个宿主帧边界生效，不写Scene、Project或Undo。默认关闭。
Editor/Player也可在启动前设置 `SENTWIN_CPU_CAPTURE=1`，存在 `SENTWIN_CPU_CAPTURE_DETAILS` 时开启细节；移除这些变量恢复默认。
原 `SENTWIN_FRAME_DIAGNOSTICS` / `SENTWIN_FRAME_SAMPLES` 日志接口保留，新采集本身不逐帧写Console或磁盘；关闭新菜单不会覆盖显式开启的legacy基础计时。

`freeze_capture()`只由宿主线程调用，复制有界数值并返回 `shared_ptr<const CaptureSnapshot>`；UI/导出线程可以安全读取该不可变值。
非宿主冻结被拒绝并计fault，不会抢走worker队列或读取可变Scene。冻结可以在UI帧中请求，只包含此前完整结束的CPU帧和当时可见的任务事件。
它不等待worker、Fence或资源完成，也不调用全量资源统计。暂无新的完整Profiler窗口或Chrome Trace适配器；版本化结构化JSON是本批的导出格式。

## 时间语义

- 唯一时钟为原 `steady_clock`。新增包含时间由同一个Scope的起止推导；flat列仍使用exclusive，不能把inclusive父项与子项相加。
- 新历史的 `host_span_ms` 是实际宿主scope墙钟；`host_interval_ms` 是相邻host begin间隔，包含两帧之间的输出/调度间隙。新采集代际首帧interval为N/A。
- 原Trace窗口仍兼容历史的“报告成本计入下一帧”口径；新快照不平移该成本。新旧同名表不能不加说明地混算。
- CPU墙钟不是OS线程实际CPU占用；GPU等待、FrameFence、ImageFence、Acquire、QueueSubmit与Present各有真实调用边界。
  GpuWait/SubmitPresent父项只剩独占余项，包含值可看全段；Present CPU调用不等于可独立测出的VSync/显示扫描时间。
- Player补上输入→Runtime tick→Renderer→输入end→最小化sleep的宿主scope；主动sleep单列IntentionalThrottle。
  Editor当前没有新加主动限帧器，不用0ms声称该阶段已执行。
- Script覆盖Behavior启动/停止、BeginFrame/FixedUpdate/Update/LateUpdate/EndFrame与UI/物理事件分发，包含这些入口的调度/Mutation工作，不冒充纯C#指令CPU占用；Physics覆盖既有advance_fixed_step。仍是同一宿主树，未增加另一套Runtime tick。
- EditorUi的可选子scope按实际draw调用分Hierarchy、Inspector、Project、UI Editor、Viewports、Console、BackgroundTasks与其他主要面板。
  原HierarchyPrepare/Draw、PreviewQuery/维护等子scope继续单列，共享提取/预览查询不会重复加到两个exclusive总量中。

每个stage有recorded标记。未测、关闭细节、无有效样本为N/A/JSON null，不用0填充。
Scope栈超限、非LIFO结束、跨帧悬挂均计fault；坏帧不进入新统计。旧scope不能扣减新帧栈。
P50/P95为有效样本nearest-rank，按原始同帧值求分位数，不相加分项P95；summary只统计该快照当前采集代际。
CPU和GPU时间不能相加当总帧；CPU本批未更改GPU身份，后续[GPU Timestamp采集](gpu-timestamp-capture.md)已单独接续，导出升级schema v2，保留原CPU/task字段。

## 有界存储与发布

- 全局宿主历史1024帧，覆盖最旧帧有独立overwritten计数；原16 context日志窗口继续复用。
- 大窗口与历史改为单份宿主存储，worker TLS仅保存小Scope状态，不为每个async线程复制16份窗口。
- 任务生产者最多32个注册槽，每槽256个SPSC事件；单调read/write索引用release/acquire发布，worker之间没有共享大锁。
  线程退出释放注册资格，未消费槽不能被覆盖；注册不足/队列满直接丢诊断事件，分别计producer_overflow/dropped，不影响生产工作。
- 宿主每帧至多消费固定8192个槽事件，保留最近4096个任务事件。任务历史覆盖与生产丢失分别记录。
- 固定存储加两份快照的sizeof有32MiB编译期上限断言；UI导出器最多保留一个冻结快照/一个后台writer。
  外部调用者自行长期保留多份freeze结果的内存不属于内部ring，不能无界缓存这些共享快照。
- 详细关闭后不记录逐任务事件、不取逐事件时间；必要轻量状态计数继续维护，终态计数为累计、非终态为当前gauge。
  多个原子gauge在并发状态切换瞬间是近似快照，不能当作全任务事务或新调度权威。
  dropped、producer_overflow和fault为进程累计值，本次捕获的增量须比较边界值；不能把上一次丢失当作本次新增。

## 任务身份、状态与内存

`TaskTrace`附着在原ticket/control，事件只保存值：单调TaskId、固定类型、Project UUID诊断hash、Scene/operation/request代际、时间与字节。
它不保存Scene/Component/Asset、结果payload、字符串错误、源路径、用户输入、密码或脚本值；UUID hash只用于诊断，绝不用于资源权限判断。
TaskId饱和时拒绝再分配并计fault，不回绕重用。复用job control须在原future已消费后创建新TaskId，旧事件仍保留原身份。

真实阶段为Queued、Running、AwaitingCommit、Committing、Waiting和Completed/Failed/Cancelled。
取消请求只发CancelRequested，不把仍在执行的任务提前计为Cancelled；CPU安全退出后才终结。
正常等待预算可保留Waiting，不改原Failed稳定/显式重试规则；原因使用固定枚举，敏感原错误文本不进入采样。
执行可以有多段，execution_ms为实际执行段累计，不把两段之间的等待当执行；queue_wait、awaiting_commit、commit分别保留。
采集中途开关导致缺少起点的任务，其时间明确为N/A；缓冲丢失意味着捕获不完整，不能凭缺失Terminal断言任务仍在运行。

当前接入范围与完成边界：

| 任务 | 完成/提交含义 |
| --- | --- |
| ModelLoad / ChunkRead | 原Artifact CPU Job与结果交接；ModelLoad沿原commit_artifact_model handoff计时，不代表GPU上传或ModelInstance已经显示 |
| ModelImport / ModelDelete | 原worker导入/磁盘事务与future结果交接；不把ProjectPanel之后的全部Asset更新或GPU清理等同于这个CPU Job |
| PreviewCpu | 原有界准备、CPU结果队列、service完成泵；不是GPU Ready。Queued撤销、CPU中取消、旧结果拒绝和临时Waiting分别记录 |
| TextureDecode | 原Artifact解码与主线程ready状态接收；不是GPU驻留完成。Project共享身份来自TextureSystem，Scene=0，不制造Scene消费者 |
| RegistryVerify | 首轮核对、必要的prepare子段、主线程分片/通知；原后台save/旧容器退休仍由原维护状态报告，不冒充此Task的GPU/文件保存完成 |
| EnvironmentPrepare | 原后台预计算与真实publish入口；失败/旧发布权限有明确终态；不增加每帧预计算 |
| SceneValidate | 原安全异步验证及主线程Scene加载提交；旧请求只撤权限，仍不强行中断现有JSON/IO调用 |
| ScriptCompile | 原编译worker与结果交接；不是后续托管程序集应用/Play启动成功承诺 |

未伪造尚未提供的Project操作token、工作集或结果字节：0身份字段为该owner不适用/未提供；未知内存字段为null。
Preview记录原准备预留及CPU输出capacity，Texture记录解码data capacity/size；其他Job没有可靠总量时不把文件大小当解码峰值。
这些是事件时刻的payload/估计，不是唯一物理内存总计；同一输出跨cache/队列/桥共享时不能重复相加，也不代表RSS或显存。
Hub、字体/Input辅助、独立发布服务等尚未全部接任务事件；它们的现有预算/取消不改，不能宣称全进程所有任务已覆盖。

## 一次导出

导出目标为Project Logs下唯一 `cpu-capture-<monotonic>.json`。
schema为 `sentwin.cpu-capture` version 1，包含时钟/单位、采集代际、阶段名、每帧exclusive/inclusive/counters、任务事件、缺失标志与丢样本/覆盖/fault计数。
writer只接冻结快照，序列化不持历史/worker锁；数量/数字字段给出小于64MiB的保守导出上限。
未知/非有限数字输出null。后台写完临时文件再发布，失败不当成功汇报；不覆盖已存在capture，不删除用户源资产/Library。
UI只非阻塞poll，一次导出只发一次完成/失败日志；writer仅在宿主销毁时沿future原等待规则结束，不为采集加入GPU等待。

## 本轮验证

测试覆盖嵌套包含/独占、nearest-rank、无效样本、历史覆盖、任务跨线程关联、生产队列/注册槽溢出、开关、Scope失效、异常隔离、冻结快照与JSON完整性/失败。

最终Windows x64 / Debug相关CTest **14/14通过，0失败/0跳过，24.04秒**，包含13项指定回归与自动加入的 `SenTwinManagedRuntimeFixture`。
集合为FrameDiagnostics、FrameDiagnosticsCapture、AssetLoadJob、AssetPreviewService、RegistryStartup、TextureResidencyManager、
ModelDeleteLifecycle、ScriptCompileJobIntegration、Environment、RuntimeBehaviorWorld、PhysicsSceneBridge、PlayerSceneSession、EditorSceneManagement。
两项采集核心测试各连续5次通过，9.13秒；不是全仓库全测试通过声明。

最终Editor/Player及上述native测试目标Debug构建退出0，构建依赖中的Managed Debug增量构建同样成功，未变更C#/Native ABI。
最终可执行文件时间均晚于最后一次源修改；测试使用最终构建，不将第一轮中间二进制计作交付。
CPU批次当时核心测试给出的结构sizeof：固定历史/生产队列 **15,853,104 B**，每份快照 **3,186,848 B**；这是历史固定结构载荷，不是进程RSS，也不包括后续GPU历史增量。
没有从Debug测试时间推导Release开销或FPS。

证据均在 `build/sentwin`：`cpu-diagnostics-delivery-build.log`、`cpu-diagnostics-delivery-ctest.log`、
`cpu-diagnostics-verified-core.log`、`cpu-diagnostics-repeat-ctest.log`。
保留早期构建失败记录：PATH CMake混用、临时兼容路径建立前的旧数学目录缺失、一次测试target名称错误；这些不计为通过，最终完整指定集合已重建并通过。
新文件/文档校验另行执行；工作区 `VulkanApp.cpp` 原有第124行尾空白仍由git diff --check报告，本轮未顺带格式化该既有行。

构建环境注意：工作区原数学模块位于 `src/input/math`，现有CMake/源引用仍使用 `src/math`。
本轮不修改这部分既有迁移，验证期间临时建立junction兼容路径；收尾时工具策略两次拒绝删除该链接，**当前 `src/math` junction仍保留**。
已只读核对它准确指向 `src/input/math`（13个数学源文件），没有删除/移动/改写目标文件；没有尝试绕过删除策略。
该链接是本轮临时产物，不应作为资产或复制源码提交。后续需由有权限的操作清理链接或明确保留兼容方案；不能把该配置称为原工作区零兼容措施的干净构建。
使用原缓存对应VS CMake 3.31.6，避免PATH中的CMake 4.4与旧缓存混用。

未执行：用户Scene操作、GUI手工验收、Release性能/开销实测或新的真实Vulkan设备验证。本阶段无需手动验收。

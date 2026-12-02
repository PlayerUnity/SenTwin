# SenTwin Profiler 面板使用与集中验收

2026-11-19接续：[最终回归/集中验收B](profiler-final-regression.md)统一测量诊断开销与生命周期。
CPU Cache/Preview轻量摘要已改为增量维护；下文有关Preview正常统计仍扫cache的描述为面板原批次历史，不再代表当前路径。
新增CpuCacheStatistics、CpuCacheMaintenance、RegistryMaintenance、ShadowCasterCollect阶段及实际访问量沿原FrameDiagnostics导出，
不在面板重测。消费者摘要以最近有界到期泵为准，Worker/提交仍按当前时钟校验权限；未采样引用/阶段为N/A。
人工A未收到通过反馈，最终B也不能预先标通过；不是全引擎调度统一或工业FPS修复完成。
本轮相关CTest41/41及Debug宿主/托管通过，四组Release Editor实际显示/隐藏采样完成；样本、限制和一次集中B以最终记录为准。
界面交互/Dock/DPI与用户跨Project操作仍需手验，不以自动绘制面板替代。

独立Player可显式设置`SENTWIN_CPU_CAPTURE=1`、可选`SENTWIN_CPU_CAPTURE_DETAILS=1`和
`SENTWIN_CPU_CAPTURE_EXPORT=<包外绝对文件路径>`。沿原Recorder在运行13秒后异步导出一次schema3有界快照，
后续不重复导出；不开启时不冻结/序列化快照，不改变Pass或新增GPU等待。
该控制时钟只是一次导出门槛，不是第二帧计时权威。CPU最多1024帧、GPU128帧，实际时间窗口由文件时间戳决定，不能冒充完整13秒或进程峰值。
`tools/TestLocalLightPlayer.ps1 -Profiler light|detail -Seconds 30`在新证据目录请求导出并正常关闭，包文件SHA256必须保持不变；
进程烟测、诊断样本、Debug正确性和Release性能仍分别报告。

2026-11-18接续：[资源主线程提交](resource-commit-budget.md)增加上一完整Renderer帧的实际CPU/步骤、等待提交覆盖量与年龄、
最大步骤/原因、延期和回压观察；原FrameDiagnostics每帧有提交计数，不在面板绘制时重新测量。未知上传独立量仍N/A，原人工A未改为通过。

后续调度批次已按用户新要求接续：[资源有界准入](resource-work-admission.md)。面板现在还低频观察进程/分类的
Granted、Running、描述符与工作集**估算**；不把 token 上限当作 Model 上游意图队列上限，不将估算当作实际 RAM。
下文“不进入调度修改”为面板原批次范围；人工 A 仍未标记通过。

2026-11-17。范围：消费已有CPU/任务/GPU诊断，建立可用面板；不进入调度修改，不改变LOD、渲染、导入、预览需求或资源缓存策略。
保留工作区，不暂存/提交，不操作用户Scene、`.meta`或Library。**人工验收A待用户反馈，不能标记通过。**

## 入口与职责

审计未找到已有性能窗口。原Project Diagnostics是项目/Registry/物理信息及维护入口，不宜改造成采集权威。
因此新增ProfilerPanel：**视图（View）→ 性能分析（Profiler）**，复用ImGui Dock、EditorTheme、DPI和`###Profiler`稳定窗口身份。
不替代Console或Background Tasks，不解析日志，也不按条目消失推断Completed。

依赖方向：原Recorder/Worker/Fence发布数据 → ProfilerSession宿主泵冻结 → ProfilerModel有界投影 → ProfilerPanel绘制。
Renderer在ImGui NewFrame前复用已有cache/status统计值，按需投影预算；EditorLayer/ImGuiLayer只拥有/转发入口，不拥有采集、调度或资源策略。
UI draw不读取Query或资源全表。最多每250ms刷新一次；排序/分位数只在接受新快照时进行，TaskId详情只在刷新或选择时计算。

隐藏/关闭/非活动Dock Tab在被观察到不可见后停止自动冻结和预算查询。可见状态来自上一帧Begin结果，切换边界最多多一次到期刷新。
暂停查看只固定显示，原引擎和采样可继续；停止交互采样请求原recorder在下一宿主边界切换，并保留现有显示。
`SENTWIN_FRAME_DIAGNOSTICS=1`是独立遗留诊断开关，面板明确提示它仍可能运行，不能把停止交互采样说成关闭这个环境开关。

## 时间与身份

- 曲线纵轴ms，横轴为捕获帧顺序，不是假等时间轴。CPU线是Host span，Host interval另列；辅助FPS取有效interval倒数。
- CPU/GPU分别提供有效样本数、nearest-rank P50/P95/Max。CPU窗口按宿主边界，GPU窗口按提交的CPU单调时间；不混算窗口。
- 等待为已标注exclusive GpuWait/Fence/Acquire/Present CPU之和，主动限帧单列。非等待墙钟余项不是OS CPU占用，未标注停顿仍可能在其中；Present CPU不等于实测VSync。
- CPU包含/独占两列，缺失/可选未开启为N/A。选定帧AssetCommit exclusive和ModelPreparationOverrun是真实记录；16ms仅是原模型准备预算，不是全部AssetCommit的统一预算。
- GPU只按capture+host_frame关联；多提交分实例查看，不把最新GPU贴到旧CPU帧，也不相加。GPU历史128帧，较老CPU帧可能已无对应数据。
- GPU显示render/submission/completion、host、slot、queue及有效延迟，无效延迟N/A。Pass按view、owner hash、generation、face、extent列出，可筛Scene/Game/Preview/Shared。
- 各GPU实例独立显示状态；没有实例的类型单列原因，不用首实例概括所有同类灯/面。包含/重叠区间不求和，不跨队列拼绝对时间轴。
- Task类型Queued/Running/AwaitingCommit来自原TaskTrace转移的**进程范围**轻量原子计数，不是全任务事务快照。额度是当前资源Owner范围，UI显示scope；不同Owner并存时不能拿进程计数直接和单Owner额度比较。
- Completed/Failed/Cancelled及PublicationRejected为已覆盖TaskTrace的进程累计计数；清历史不重置运行任务或累计计数。未接入TaskTrace的任务仍看Background Tasks。
- TaskId详情保留Project/Scene/operation/generation、真实阶段和取消原因。未记录起点、跨capture或尚未结束Commit的时间为N/A；丢事件不等于任务仍运行。

## 预算与字节

额度只读，不新增Worker、队列、重试或准入规则。Preview额度来自`AssetPreviewService::configuration()`的已校验实例值，不在UI硬编码默认配置。
当前Preview额度来自原Owner；已接Model/Texture/Preview的共享准入另发布总/分类token、描述符及工作集估算。
共享提交行显示上一完整Renderer帧的实际ms/步骤/超限原因/等待与回压；不是选中旧CPU帧时的资源历史快照。
未接路径没有统一额度时仍显示N/A，不借此宣称全局任务都受限。

| Owner | 已发布含义 | 不是 |
| --- | --- | --- |
| CPU Mesh Cache | mesh_resident_bytes与同基准budget_bytes，不混入Model元数据 | 整个RSS或所有CPU资产总上限 |
| GPU Mesh Cache | active/retired admitted payload estimates与cache budget | 物理Vulkan分配、reserved page容量 |
| Texture Cache | residency resident/budget、cleanup bytes、当前失败条目、取消结果 | 全GPU内存或所有失败的累计数 |
| Preview CPU | 准备预留、请求队列元数据、completion队列payload、cache payload、worker/queue、单请求准备硬限、总准备限、几何限和cache限 | malloc峰值、全部工作集；ReadyForGpu不等于TaskTrace AwaitingCommit |
| Preview GPU | gpu_work持有payload（等待或在途）、cache图像估算、单帧上传额度 | 已提交Vulkan staging或全部GPU几何内存 |
| Upload Queue | pending请求数、每帧字节额度、原frame CPU时间/overrun、image cancel count | 未发布的分阶段持有字节或全局queue硬上限（这些为N/A） |
| Model Preparation | 原FrameWorkBudget同一次计时、time limit、逐帧/累计overrun | 所有资源发布的统一16ms预算 |
| Resource Work Admission | 已接三路径进程/分类Granted、Running、队列token/描述符及预留估算，附Owner范围 | 所有async线程数、所有Scene意图队列或实际RSS硬上限 |
| Resource Commit | 四lane共享18ms/512步软envelope，轻量共同2ms/32步；实际CPU、等待覆盖字节/年龄、超限/回压 | 每个服务各获18ms、GPU耗时或所有主线程工作的硬实时保证 |

准备、完成队列、GPU工作和cache可能共享payload，不跨阶段/Owner相加。Preview退休字节等原接口未发布的值为N/A。
预算是该快照的最新Owner观测，有observed_ns/host/project/operation；选旧CPU帧不代表预算也回溯到该帧。
Producer复用原status统计；当前CPU/GPU cache和Preview摘要不扫描历史条目，活跃Preview工作仍按真实数量检查并单列计数。
至多4Hz冻结/显示投影；CPU引用明细仍只显式采样，未采样为N/A。无变化帧统计修复见最终记录，未宣称空Scene降帧已解决。

## 容量与安全

- 原CPU历史1024帧、GPU128帧、Task事件4096条；曲线1024点，任务投影最多512个不同TaskId，选中TaskId最多64条最新事件。
- CPU/GPU/任务大表用ImGuiListClipper；Owner行按固定ResourceKind容量，超限计Dropped，不覆盖已有行；非法容量/枚举在消费前拒绝。
- 不持有领域裸指针、源路径、任务结果payload或动态事件字符串；只保存值和`shared_ptr<const CaptureSnapshot>`。
- UI固定投影有256KiB编译期界，详情vector最多64事件。显示、导出与短暂的新冻结最多3份snapshot；原固定诊断结构加3快照有32MiB编译期界，不是RSS/ImGui或Driver分配总量。
- 清空请求延后至下一宿主边界：清诊断历史、重置选择并推进capture代际，旧在途GPU样本不混入新显示。**不清缓存/Library、不取消领域任务。**
- 导出沿原单writer后台CaptureExporter，非阻塞poll；Requested/Writing/Saved/IoError/InvalidSnapshot/NoDestination结构化反馈。菜单导出会打开面板供查看结果，不逐帧刷Console。
- Provider/快照异常保留可用显示并提示可能过期，失败刷新同样限4Hz，不形成逐帧重试。

## 格式与自动验证

诊断JSON仍名`sentwin.cpu-capture`，本批升为**version 3**，保留v1 CPU/task和v2 GPU字段，添加task_type_names、task_type_states、publication_rejections及资源Owner/额度/观测身份。
默认输出`Logs/profiler-capture-<单调时间>.json`；不是资产、Registry或新数据库。旧文件不被重写；本面板不提供旧JSON导入，外部reader须检查版本。

最终结果：SenTwinEditor Debug及所有本轮测试目标构建成功；相关CTest **10/10，0跳过，3.24秒**。
包括ProfilerModel、ProfilerPanel、FrameDiagnostics、FrameDiagnosticsCapture、GpuTimestampDiagnostics、GpuTimestampValidation、EditorTheme、ProjectDiagnosticsPanel、EditorTaskViewModel、EditorConsole。
两项Profiler测试各重复5次通过（3.70秒）；真实GPU Query回归同步Validation错误0，另有2条既有Steam隐式层JSON缺失的Loader消息，独立计数。
日志：`build/sentwin/profiler-panel-delivery-final-build.log`、`profiler-panel-final-link.log`、`profiler-panel-delivery-ctest.log`、`profiler-panel-repeat-ctest.log`、`profiler-panel-gpu-regression.log`。
独立Model/Panel测试不链接Scene、AssetManager或Renderer，不会操作用户Scene或缓存。
覆盖快照/分位数、GPU精确配对与多提交不求和、容量/环覆盖、TaskId与64事件、隐藏/折叠/暂停、开关、宿主边界清空、异常/导出成功失败、locale稳定Dock ID和DPI。
构建使用VS CMake3.31.6，仍沿用此前数学目录迁移兼容junction `src/math -> src/input/math`，未触碰目标文件，不是干净迁移已完成声明。
以上是面板原批次结果；最新Release当前实测和后续局部准入见最终记录，不把原批次状态冒充当前未实施。
仍不声称真实设备人工交互/原FPS残余已通过。

## 集中手动验收 A（一次完成后反馈）

1. 关闭旧Editor，只打开隔离工程/安全副本，使用本轮`build/sentwin/Debug/SenTwinEditor.exe`或Hub指向该构建。不改原Scene、不清Library、不重导全部资源。建议去掉`SENTWIN_FRAME_DIAGNOSTICS=1`再启动，以便单独测试交互开始/停止；保留时应看到独立环境采集提示。
2. **View → Profiler**，点“开始采样”，勾选“细粒度阶段与任务事件”，等2–3秒。应出现毫秒曲线、CPU/GPU各自n/P50/P95/Max/窗口；初始GPU允许N/A，随后按Fence完成出现，不应伪造0。
3. 在安全Scene移动相机、切换已有Scene/Game视图，触发一次尚未缓存的已有模型/材质预览，或正常切换测试Scene，无需保存。点曲线/“选择尖峰帧”：显示暂停，引擎和采样继续。CPU/GPU分项应有包含/独占、原提交/完成身份、延迟与view/灯/面实例。旧帧GPU被覆盖可N/A，不能贴最新GPU到旧帧，不累加CPU/GPU或父子时间。
4. 任务与预算页检查状态、Preview实际worker/queue与不同预算。点TaskId看事件及已测排队/执行/提交；极快任务可能已终结但事件仍在。关闭细粒度后新细节可N/A，轻量状态不冒充全事件；缺少额度的类型显示N/A，不是0个线程。
5. 暂停查看后继续操作工程：快照/选择固定，引擎继续工作；“继续查看/跟随最新帧”恢复。切走Dock Tab/关闭再打开Profiler，不应因隐藏发起资源任务。切语言、拖Dock、调整DPI/尺寸检查窗口身份与布局，无需保存Scene。
6. 清空诊断历史：下一宿主边界重新积累，旧GPU代际不能混回；不得清空/重建场景或缓存，正常资源维护自身仍可变化。导出一次采样应生成项目Logs中的version3 JSON；不可写时应有结构化失败提示，Editor继续响应。
7. 停止交互采样后显示可保留，恢复可得新代际；没有逐帧Console刷错、崩溃或卡死。集中反馈数据可信性、交互/布局、N/A原因及导出结果。**收到反馈前A不标通过，也不继续调度修改。**

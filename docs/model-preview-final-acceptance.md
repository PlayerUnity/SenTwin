# SenTwin 模型预览最终验收

2026-11-02。本轮只验收Preview预算、失败重试和消费者取消，不预设它们解释全部空Scene降帧；原工业工程FPS问题不据此关闭。

## 已确认根因与本轮修改边界

原预算并非同一语义：64 MiB读取/准备、32 MiB CPU保留和8 MiB单帧完整上传不能相互替代。旧路径可能先准备不可准入输出，再每帧完整校验/无限延期。
Failed仍在cache时query已稳定，但零字节失败被条目压力驱逐后会丢失失败历史；另有Loading误归Cancelled、CPU占用等待与硬超限混淆。
可见单元格原已裁剪，却没有需求租约，滚走/隐藏不能完整撤销原队列和CPU输出；Inspector的全Key可见开关也不能表达共享消费者。
相应修复分别见[预算准入](model-preview-budget.md)、[失败策略](asset-preview-failure-policy.md)、[消费者生命周期](asset-preview-demand-lifecycle.md)。

本轮不再改变算法。仅补原Service/Provider的累计耗时与有界逐Key诊断、原FrameDiagnostics的Preview Query/Maintenance/Dispatch/GpuSubmit计时，以及原隔离验收驱动的A/B/C/D分组。
逐Key快照只在显式诊断时读取，不建立新资产/缓存/重试权威；worker准备时间是Provider墙钟耗时（包括其文件读取和调度影响），完整校验时间是其子集，不能二者相加或冒充纯线程CPU用量。

## 预算、状态与需求规则

默认准备预留64 MiB（全worker共享、单请求亦受限），队列最多256任务/2 MiB描述符，CPU输出/别名共32 MiB，cache目标512项。
完整几何请求最多8 MiB/16384绘制项，每帧最多8 MiB及4次离屏绘制，GPU图像128 MiB/几何64 MiB含在途退休；这些payload口径不是进程RSS或驱动显存。
metadata预读上限512 KiB；当前没有分帧上传，无法完整准入的请求明确稳定失败，不截断Chunk或扩大预算。
已验证的不可变几何按完整Key/Generation复用，GPU延期最多120次；余量波动不触发CPU重准备。

Failed同Key/代际稳定；内容/依赖变化或主动compare-and-retry才恢复，主动重试新代际拒绝迟到结果。终结记录128项，必要驱逐后Project准入冷却30秒。
Waiting区分原队列槽、CPU容量、资源及已有GPU请求；只有原队列/在途工作自动推进，不用Failed→Queued表达等待。
Cancelled区分正常需求消失与用户/生命周期取消。Project/Inspector租约750ms宽限，一次请求2000ms保留，总租约1536、每帧128到期项。
最后需求消失撤队/协作取消CPU并撤销发布权限；GPU已提交资源仍由原Fence保活/退休。需求取消不计为确定性失败，不污染失败冷却。
同项目Scene切换不等于Project关闭；可见Project需求保留。关闭取消/join原CPU任务，再由原GPU生命周期drain。

## 隔离项目与采样方法

项目为`build/sentwin/resource-acceptance-preview-final-20261102/Acceptance.project`，由已有安全31 Mesh/4模型夹具复制Assets/Library，未调用Importer。
另外复制已有测试副本的`sx1.fbx`与`FQ_6_RX_0_00m.fbx`、原`.meta`及对应完整`.model`；UUID不变，Artifact约234,773,088与170,771,142 bytes。
原源/Artifact不写入；不删除`.meta`、不清Library、不在用户Scene做删除/保存。运行脚本核对隔离副本的Scene/source/meta前后SHA256，用户配置写入也重定向隔离UserData。

使用`tests/editor/RunPreviewAcceptance.ps1`驱动真实Editor，分组：

| 组 | 固定空Scene中的Project / Inspector需求 |
| --- | --- |
| A | Project空目录、Inspector无资产选择 |
| B | Project两份大型模型可见、Inspector无资产选择 |
| C | Project空目录、Inspector选择大型模型 |
| D_A/D_B/D_C | 原31 Mesh/四种模型经真实创建/可绘制/删除与清理，切空Scene后重复A/B/C |

每组相同相机`[0,2,8,0,-0.15]`、布局、视口/DPI与原Present策略（Mailbox优先、否则FIFO），不改阴影/Hi-Z/Meshlet/LOD。
预热至少3秒，另要求真实加载/上传/Chunk状态/退休队列与Registry核对安静；不是删除后前120帧。
合格帧连续采样10秒。Scene/后台任务/Resize/窗口状态打断时丢弃整段并重新预热，不拼接不同条件的片段；丢弃数量保留。Preview状态单列，明确的稳定Failed不伪装Ready。
结束后额外4个不计样本的正常帧只用于读取已有GPU timestamp槽，不增加GPU同步等待。
CPU/GPU按frame ID关联，GPU不可用明确缺失；离线分析要求6组布局一致且CPU/GPU样本完整。
调参、日志与夹具检查的开销包含于插桩结果；这些不是无插桩工业工程FPS，缓存热度/后台任务影响如实记录。

## 构建、自动回归与实测结果

### 构建、回归与真实GPU

- Editor Debug、Release及托管Distribution构建成功。本轮最后一次仅更改验收门槛的构建见`build/sentwin/preview-final-{debug,release}-gate-build.log`；原全目标及托管构建见`preview-final-debug-build.log`、`preview-final-debug-delivery-build.log`。未改Native/Managed ABI或脚本API。
- 最终相关CTest **13/13通过、0跳过，16.79秒**：Registry/Service/ApplicationSession、ModelArtifact真实文件Source、Model/Material/Texture Provider、GPU桥、Inspector、Vulkan Renderer、FrameDiagnostics及真实Model/Texture Validation。见`preview-final-delivery-ctest.log`。
- Service、GPU Bridge、Inspector、Vulkan Renderer各重复5次全部通过，21.07秒；见`preview-final-delivery-repeat-ctest.log`。
- 覆盖单请求/总准备与队列/缓存/上传边界、合法完整结果、稳定预算/缺失失败、数千次Failed查询、显式重试去重及迟到结果拒绝、延期不增加完整校验、公平队列、宽限取消/共享消费者/CPU预算归还，以及提交后取消和完整Chunk/LOD覆盖。
- 最终真实Model/Texture Vulkan verbose **2/2通过**，1.18秒，Validation errors均0。Model有实际indexed draws=2、红/绿各506像素，提交后需求到期不发布、目标保持至Fence；Texture提交中删除/关闭保持至drain。每夹具另有2条既有Steam Layer JSON缺失loader环境错误，单列而不伪称环境无警告。见`preview-final-delivery-vulkan-ctest.log`。
- 真实Debug Editor六组逻辑流程也完成，日志`resource-acceptance-preview-final-20261102/logs/SenTwinEditor-20261102-162335.log`明确启用Khronos Validation、无VUID。此Debug轮背景核对打断了一个采样区间，**只计正确性/生命周期，不作为性能对照**。之后验收夹具改为连续区间重采；没有改生产算法。

### 正式Release六组结果

有效轮次为`SenTwinEditor-20261102-165059.log`及`summary-Release-final4.json`（均在隔离工程logs/或根目录）。Editor退出码0，离线`passed=true`、`fixed_layout=true`，无Error/VUID；所有CPU/GPU样本缺失为0。
NVIDIA GeForce RTX 3060 Laptop GPU；framebuffer=2560×1494、DPI=1.5、Scene=1280×720，Game缓存目标2560×1494；实际视图context固定为SceneOnly，不冒充双视图性能。
六组均非最小化且前台，窗口通过computer-use在预热阶段核对/置前；同一进程、相同相机及原Mailbox策略（设备支持Mailbox），未改VSync/阴影/LOD等设置。
编译/CTest完成后才测量；原系统后台应用仍存在，不能声称OS调度、频率/热状态完全受控。源文件哈希与此前读取已预热OS缓存，这是热缓存的新进程，不是OS冷启动。
每组连续10秒，结束后的4个正常GPU槽读回帧不计样本；3次中断共1489帧丢弃重采。无有效样本内待清理任务，不能用被丢弃片段声称稳态通过。

单位ms，CPU为含等待/诊断的宿主墙钟帧，不是线程CPU占用：

| 组 | 合格帧 | Host CPU p50 / p95 | GPU p50 / p95 | EditorUi p50 |
| --- | ---: | ---: | ---: | ---: |
| A 空目录 | 1134 | 8.7303 / 9.9079 | 0.5169 / 0.5544 | 7.4805 |
| B 大模型目录 | 1098 | 9.0398 / 10.1696 | 0.5731 / 0.5795 | 7.7192 |
| C 大模型Inspector | 989 | 10.0559 / 11.1609 | 0.6133 / 0.6205 | 8.6568 |
| D_A 删除后空目录 | 1028 | 9.6315 / 10.9037 | 0.5909 / 0.5978 | 8.3410 |
| D_B 删除后大模型目录 | 983 | 10.0958 / 11.2077 | 0.6055 / 0.6125 | 8.7657 |
| D_C 删除后大模型Inspector | 844 | 11.8068 / 13.1477 | 0.6570 / 0.6646 | 10.0454 |

可见需求的稳态服务查询不等于worker准备，分项CPU p50如下；微秒级数值受插桩精度影响：

| 组 | Query | Maintenance | GPU Dispatch | GPU提交/记录CPU |
| --- | ---: | ---: | ---: | ---: |
| A | 0.0000 | 0.0012 | 0.0007 | 0.0002 |
| B | 0.0057 | 0.0012 | 0.0002 | 0.0002 |
| C | 0.0051 | 0.0014 | 0.0006 | 0.0002 |
| D_A | 0.0000 | 0.0011 | 0.0007 | 0.0002 |
| D_B | 0.0065 | 0.0012 | 0.0002 | 0.0002 |
| D_C | 0.0054 | 0.0014 | 0.0006 | 0.0002 |

两个真实大模型的metadata分别18,954,428、1,627,500 bytes，均超过当前512 KiB预读硬准入。结果是**明确BudgetExceeded稳定失败，而不是Ready缩略图**：

- Project FQ Key（128×128/settings=1）：准备1次，0.4750ms；Project sx1 Key：1次，0.3012ms；Inspector sx1 Key（512×512/settings=2）：1次，0.5220ms。
- 全轮总准备3次/累计1.2982ms；都是首次准入，主动retry=0、重复prepare=0、完整几何validation=0。零校验是因为索引硬拒绝发生在几何之前，不是跳过合法几何校验。
- 每组采样前后准备/校验计数完全相同；D_B/D_C复用同代际失败，没有Failed→Queued或新GPU提交。
- A消费者0；B为2；C为1；D_A/D_B/D_C分别0/2/1。失败记录0→2→3后保持3。
- 所有合格稳态的Queued/Preparing/Waiting/ReadyForGpu/GPU work数量和相应队列、准备预留、保留CPU、GPU work字节均0；Preview GPU几何/图像/退休也为0。这里是稳态/边界快照，**未测这些短暂失败准备的sub-frame内存峰值**；硬预算由压力回归另行验证。
- GPU Preview空pass p50固定约0.000160ms（时间戳/空pass噪声），不能冒充大型几何上传或绘制吞吐。

合法完整预览的CPU/GPU发布及在途取消由上述真实Artifact/Shader/GPU夹具覆盖；此Release大资源组没有测到完整大模型Ready路径，不宣称所有大模型现在都有缩略图。

### Scene清理、Shutdown与剩余差异

四个实际模型经过可绘制后删除，共31 Mesh。所有六组Scene模型、绑定模型、Instance/Pending owner、Chunk Demand、ModelDrawCalls均0；总DrawCalls仍1（原背景/网格），不删除主渲染效果来凑零。
PendingChunk的queued/read/ready/upload、真实加载/上传计划、票据和清理队列均0，Mesh/Texture退休0；模型缓存可从0保留至31，但Mesh历史统计/Chunk上传轮询访问仍0。
Texture维护p50约0.0025–0.0027ms，Upload维护0.0032–0.0034ms，ResourceCleanup各组0.0013ms；这些并未解释剩余约毫秒级CPU差异。
最终Project close沿原上传队列drain（timeline=61，wait=12.644ms）；Shutdown barrier Result=0，ModelTickets/QueuedModelRequests/PreviewOwners均0，资源在ImGui/Device销毁前释放。
16个Scene/source/meta文件前后SHA256未变，原两份大型源与`.meta`、复制的Artifact SHA256也与复制前一致；无Reimport或用户Scene保存。

本轮保留的未通过尝试：UserData放入ProjectRoot被启动安全检查拒绝；PowerShell空环境变量导致测试参数`stod`启动失败（脚本已改为真实移除空选项，未改引擎解析）；首轮Release因前后台不一致被离线拒绝；后续需求前提不符/等待窗口状态超时也未计通过。其日志与summary均保留，不删除Library或失败证据。

## 原空Scene问题的状态

**仍有已测残余，原问题不关闭。** A→D_A宿主CPU p50增加0.9012ms，EditorUi p50增加0.8605ms；GPU p50增加约0.0740ms，分布在Presentation（0.3287→0.3758ms）、SceneBackground/Grid等pass，Preview空pass不变、Model pass为0。
这些是已测阶段，不是具体原因已定位：EditorUi尚未细分到具体面板/函数；GPU差异也未排除时序、频率/热状态和系统后台影响。单次顺序采样不能证明“删除导致”该差异，不能据此猜测或改LOD。
可以确认本轮稳态差异不是无休止预览重准备/完整校验：计数在全部测量区间不变，且D_A没有预览消费者。查询/状态展示仍有自身成本，不能用这点把全部UI成本排除为无关。
未执行：工业工程17935 Mesh重放、长期滚动/多Project压力、不同GPU/分辨率/DPI组合、OS冷缓存、完整大模型Ready的Release吞吐、前后版本收益对照；不将本夹具结果外推为原工业工程已解决。

## 一次集中手动验收

自动验收已完成，暂停等待以下**一次集中反馈**，不进入新的算法修复：

1. 正常启动本轮`build/sentwin/Release/SenTwinEditor.exe --project <上述隔离工程/Acceptance.project>`。使用全新终端，不沿用`SENTWIN_RESOURCE_ACCEPTANCE`、`SENTWIN_PERF_*`和FRAME_SAMPLES自动测量环境；打开`assets/EmptyA.scene`。
2. 保持窗口、DPI、布局、相机不变：Project进入`empty`且Inspector无选择（A）；进入`large`且清除选择（B）；选择sx1，再把Project切回empty但保留Inspector选择（C）。本批两个模型预期显示预算失败，不应无休止闪烁Loading。
3. 到`models`将Triangle/woman/AK117/pk依次放入，等实际可绘制后删除；等加载/上传/Chunk与退休收敛，切`EmptyB.scene`，再做一次A/B/C。保留Warm缓存不是泄漏判据。
4. 一并检查快速滚动/切目录、Inspector切换/隐藏、Project原菜单一次“重试预览”。预算不变时重试仍失败是预期，但只应产生一个新代际，不应进入每帧重试。不要点击Reimport。
5. 用可准入的小模型检查实际缩略图/Inspector图，再检查加载中切Scene和关闭。脏Scene选**不保存**。不在用户原Scene测试，不删除`.meta`或清Library。
6. 一次反馈首个异常分组、日志路径、模型/Key、准备次数或任务/字节与必要截图即可；未做项标未执行，不要求每个小步骤反复测试。

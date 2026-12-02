# SenTwin GPU Timestamp 采集

2026-11-17。范围：修正原诊断的查询复用、身份和 Pass 边界；不增加阴影算法、渲染调度或资源数据库。
后续[Profiler面板](profiler-panel.md)复用这些数据，导出升至schema v3并保留v2字段；以下是GPU批次验证，不是面板手验结论。
保留既有工作区，不暂存/提交，不操作用户 Scene、`.meta`、Library 或导入数据。

## 审计结果与实现

原 `VulkanRenderer` 已有一份帧 Timestamp QueryPool，并在原 frame-slot Fence 后读结果，不能称为之前没有 GPU 计时。
缺口是每类型固定两个 Query：重复实例会覆盖，预览/Runtime UI 即使没执行也包空区间；记录时就标 pending，缺少成功提交身份。
方向、Spot、Point 混在 Shadow 总区间，没有灯/面的独立关联；HDR 输出与 World UI 也缺少独立边界。

现在仍由 Renderer 拥有原池和 Fence，`GpuTimestampRecorder` 只是非拥有适配器；不创建第二份生产帧池。
纯 `GpuFrameLedger` 负责 Idle → Recording → Recorded → Submitted → Idle，Recorded 取消成为 NotSubmitted。
仅成功 `vkQueueSubmit` 后确认 submission serial；提交时间取调用前的单调 CPU 时间，避免低有效位设备的回绕安全界少算提交调用时间。
记录异常和录制后/提交前异常都撤销标签，不能把旧池内容当作新提交。

查询数量为 **2 frame slots × 96 instances × 2 queries = 384**，与 swapchain image 数分离。
每帧 reset 所属 slot 的固定范围；只有原 Fence 等待完成后才可复用。Query 超限丢诊断实例、计 dropped，不改变渲染或越界写池。
Token 使用跨 slot/Renderer 唯一 recording 序号，不按地址复用。一个 Scope 只允许结束一次。
开启捕获才记录/reset；关闭后仍在原安全点收齐已提交的样本。池只初始化一次，不随开关/曝光/每帧重建。

## 实际边界

| 实例 | 实际录制点与身份 |
| --- | --- |
| Frame | 原主 command buffer 的 TOP → BOTTOM，整个区间，非分项加和 |
| DirectionalShadow | 既有 depth execute；方向灯 hash、灯/阴影配置代际、分辨率。空地图实际 clear 也属于执行 |
| SpotShadow | 每次 depth execute，灯 hash、槽位 generation、内容代际、face=0、实际分辨率 |
| PointShadow | 仅真实更新的六面分别记录，灯 hash、槽位 generation、内容代际、face=0…5；静态 depth reuse 不伪造 0ms 六面 |
| SceneView / GameView | 对应实际视图；Game 无相机仍有真实 clear/display/Overlay，不能视为整视图未执行 |
| Scene/Game HiZ | 原 build 的真实执行结果；缺少上一帧深度或合法 image 索引返回 NotExecuted |
| Scene/Game Model | 包含原 Cull/Occlusion/Compact/Geometry；有 Compute 但零 Draw 仍属于真实工作 |
| Cull / Occlusion / Compact / Geometry | 既有模型命令边界；Geometry 零 Draw 不冒充绘制成功样本 |
| Scene/Game Background | 历史名称，包含目标 clear、Sky 和普通 Mesh，不是纯背景计时 |
| SceneDisplay / GameDisplay | 真实 HDR 曝光/色调映射/显示输出 draw |
| WorldUI / RuntimeUI | 真实 UI record，Scene/Game、尺寸分开，零 Draw 标 NotExecuted；RuntimeUI 指 Game Overlay |
| Grid / SelectionMask / SelectionComposite | 只经过实际绘制分支时出现，保留原顺序 |
| Preview | 每个实际 offscreen record，Key 诊断 hash、request generation、session 和尺寸；不含预算等待或每帧 query 空区间 |
| Presentation | 原 Editor ImGui 或 Player fullscreen present pass；不是 CPU Present/VSync 时长 |

未运行的 Pass 在 `pass_states` 中为 NotExecuted，未运行不是测得 0ms。
重复类型的完整数据在 `instances`；`pass_states` 只给首实例状态/无实例原因，不是实例总时长，不能替代实例列表。
Preview 是实际离屏绘制（包含其原有目标/显示工作），不是纹理解码、CPU 准备或 GPU 上传的独立区间。
本轮没有虚构不存在的额外 Compute/Queue 或读取上传队列的绝对时间。

## 时间、支持与 N/A

读取**实际选用队列 family** 的 timestampValidBits，以及设备 timestampPeriod。
`ms = ((end - begin) & validBitMask) × timestampPeriod / 1e6`，64 位避免移位 64；拒绝 bits=0/>64、非有限或非正 period。
低有效位在提交到完成的 CPU 上界达到一个完整回绕周期时标 WrapAmbiguous，不猜跨越几次回绕。
帧池只用 TOP/BOTTOM 边界；原 HiZ/Model 策略池还有中间 Compute/Graphics stage，额外检查 timestampComputeAndGraphics。
策略池无有效计时则跳过成本反馈，不拿 0ms 喂自适应决策；Compute 本身不因此关闭，且不随 Profiler 开关停用策略池。

结果读取集中在原 frame Fence 完成点，一次 bulk `64_BIT | WITH_AVAILABILITY`，无 WAIT_BIT。
resize/Shutdown 沿原有成功的 GPU 完成安全点收齐尾部样本，再按原资源生命周期处理；没有新增 Idle、读回或 Present。
未支持队列、无池、非法 period、未就绪、读错、未提交、未闭合区间、超限、回绕不确定都保留显式原因。
没有实例/有效样本的消费者必须显示 `N/A + 原因`，JSON 时长为 null，不使用 0。

Frame tag 保留 Renderer incarnation、host/render frame、capture、Project hash、操作 token、Scene scope/lifetime/revision、
swapchain generation、slot、queue family/index、submission serial、提交/完成时间、完成 host/render frame。
Player 的 Editor Project 操作 token 为 0（不适用）。Pass tag 包含 view、owner hash、generation、view revision、face 和 extent。
Editor 查看相机与作者相机不等价；当前视图顶层 camera generation 是作者配置代际，精确相机矩阵仍见原诊断，不把它当作 EditorCamera 内容 hash。
采样延迟由完成与提交 render frame 计算；回调不在宿主 Frame 中时 host_frame=0，不贴到相邻宿主帧。
CPU 历史已覆盖时保留 GPU 的原身份，不按 ring 下标配对。

所有区间是包含性 GPU 时间，可能重叠或包含依赖/空泡，不相加当总 GPU 时间，不与 CPU 工作/等待时间相加。
仅同一个队列的原始 tick 可比较；未用校准时间戳把不同队列/CPU 放到同一绝对时间轴。

## 有界快照与导出

沿原 FrameDiagnostics 宿主发布固定 **128 GPU 帧**历史，覆盖最旧帧计 overwritten。
每帧至多 96 行；读取/发布/导出不遍历历史资源，不保活 Scene/Asset/GPU 对象，不保存路径或原始 UUID。
延续 `freeze_capture()` / 单次后台 `CaptureExporter`，JSON `sentwin.cpu-capture` 升级为 **version 2**：
保留 v1 CPU/task 字段，追加 gpu_frames、实例、状态、完整提交/完成身份及 queue-local 声明。
快照冻结不等待 GPU；尚未完成的提交留到以后在原 Fence 安全点读取，不把未来结果补写进已发布快照。
仅显式环境开关保留原日志，菜单捕获不逐帧输出详细GPU日志。原日志只输出唯一的类型实例；重复类型不求和，详细实例以结构化快照为准。

## 验证与开销

本轮不能用 Debug FPS 或仅 Shader 编译宣布零成本。最终结果：

- Editor/Player Debug、受影响测试目标、CompileShaders 成功；沿用 VS CMake 3.31.6 和现有数学目录兼容链接，不是干净源码迁移已完成的声明。
- 定向 CTest **13/13，0 跳过**：FrameDiagnostics、FrameDiagnosticsCapture、GpuTimestampDiagnostics、GpuTimestampValidation、HiZOcclusionController、ViewDisplayValidation、EnvironmentSessionValidation、PointShadowGenerationValidation、PointShadowLightingValidation、PointShadowFallbackValidation、PointLightValidation、LocalShadowAcceptance、ModelPreviewValidation。
- 两项新 CPU/Vulkan Timestamp 测试各重复5次通过；正式 Query/Spot/Point 三项另以 verbose 再跑通过，Validation 错误均为0。
- `spirv-val --target-env vulkan1.0` 检查正式产物及测试 Compute，共 **30 个 SPIR-V，0 失败**。
- NVIDIA GeForce RTX 3060 Laptop GPU，driver raw=2559737856，graphics family=0，64 valid bits，timestampPeriod=1ns；Vulkan fixture 启用同步 Validation。
- Validation 运行各有2条 Steam 隐式层 JSON 缺失的 Loader 消息，独立计数，不当作 Validation 错误，也不隐去。首次新增 Spot 断言误以为预算测试只有一盏灯，已改为逐灯/槽位代际校验后重跑；失败路径的测试提前退出曾产生对象泄漏报告，最终正常完成及销毁的验证为0错误。

日志位于 `build/sentwin/`：`gpu-timestamp-delivery-build.log`、`gpu-timestamp-final-debug-build.log`、
`gpu-timestamp-shadow-identity-build.log`、`gpu-timestamp-core-final-build.log`、`gpu-timestamp-delivery-ctest.log`、
`gpu-timestamp-formal-validation.log`、`gpu-timestamp-repeat-ctest.log`、`gpu-timestamp-spirv-check.log`、
`gpu-timestamp-release-build.log`、`gpu-timestamp-overhead-release-{1,2,3}.log`。失败尝试日志保留，不以它们冒充最终结果。

CPU 测试覆盖 period/有效位/回绕、未就绪、无执行、未提交、取消、跨 slot Token、旧代际、重复实例、溢出和 schema v2 的 null/原因。
另验证128 GPU帧环覆盖、冻结后不可变及 clear 不影响已发布快照、读取错误不伪造时间。
独立 Vulkan fixture 使用真实原双 slot Fence、同一个 QueryPool、真实 Compute 写入、availability 和同步 Validation，测试复用及尾部 drain。
既有正式 Spot/Point fixture 复用自己的池及原 Fence，额外断言真实灯/面实例，静态 Point 不出现深度计时。
这和完整 Editor resize/用户设备交互验收不同；不把 fixture 中模拟标签切换称为实际窗口 resize 验收。

Release overhead fixture 固定六次 Compute Dispatch，每次 256×64 线程、128 次整数迭代、64KiB 输出；无窗口、无 Present、无像素回读。
同池保留 reference TOP/BOTTOM 对，开/关均写入；每块预热40/采样200，顺序 off/on/on/off/on/off，各600有效样本。
CPU record、安全点读取分别量，排除 fixture Fence 等待；GPU reference 为实际 workload span，包含采集注入影响。
它不含完整 Editor 面板、场景/阴影/大型模型负载或快照导出开销，不能外推整机 FPS；进程/驱动/OS 缓存并非冷缓存实验。

三次独立 Release 进程（MSVC 优化构建，Validation 关闭；测试保留显式检查），每进程开/关各600样本。单位均为 **ms，P50 / P95**：

| 进程 | 捕获 | CPU record | 结果读取CPU | 同池reference GPU span |
| --- | --- | --- | --- | --- |
| 1 | 关 | 0.0097 / 0.0206 | 0.0004 / 0.0012 | 0.042080 / 0.043424 |
| 1 | 开 | 0.0114 / 0.0247 | 0.0014 / 0.0027 | 0.048544 / 0.050208 |
| 2 | 关 | 0.0091 / 0.0168 | 0.0004 / 0.0011 | 0.037152 / 0.043616 |
| 2 | 开 | 0.0109 / 0.0212 | 0.0013 / 0.0025 | 0.048768 / 0.050080 |
| 3 | 关 | 0.0091 / 0.0194 | 0.0004 / 0.0012 | 0.032896 / 0.033472 |
| 3 | 开 | 0.0108 / 0.0214 | 0.0012 / 0.0025 | 0.037824 / 0.038912 |

各进程 P50 开减关：CPU record +0.0017…0.0018ms、读取 +0.0008…0.0010ms、GPU +0.004928…0.011616ms。
**非零成本**；微小负载上相对比例不小，不能说“免费”。CPU/GPU增量不相加。
无 Editor/Player 运行、无编译或其他GPU测试并跑；后台应用未全部关闭、功耗/温度/时钟未锁定。
三轮 reference 基线有漂移，保留原数值，不把差异全部归因于采集；没有进行 OS 冷缓存实验。
开模式每个提交记录 Frame+6个实例，共14个额外 Query；开关都另有2个 reference Query。
CPU读取测量含 reference 读取，开模式另含采集解析/值复制；不含宿主历史push、UI、freeze、导出或日志成本。

固定CPU结构载荷（非RSS）：含GPU历史后的原固定历史/任务队列 **17,055,304 B**，每份冻结快照 **4,389,048 B**，
适配器的8份ledger存储 **75,264 B**（不是VkQueryPool实际分配）；编译期固定存储+两快照小于32MiB。
Driver内部 QueryPool 分配不能从Query数量推断为这些CPU字节，也不冒充已测显存。

复现核心验证（使用支持本项目配置的CMake版本）：

```powershell
cmake --build build/sentwin --config Debug --target SenTwinGpuTimestampDiagnosticsTests SenTwinGpuTimestampValidationTests --parallel 4
ctest --test-dir build/sentwin -C Debug --output-on-failure -R '^SenTwinGpuTimestamp(Diagnostics|Validation)Tests$'
cmake --build build/sentwin --config Release --target SenTwinGpuTimestampValidationTests --parallel 2
& build/sentwin/Release/SenTwinGpuTimestampValidationTests.exe --measure
```

未执行/不宣称：完整Editor窗口的交互resize、最小化/refresh callback实际捕获、用户项目多视图手验；
低有效位/不支持Timestamp或独立多队列设备的真机覆盖；真实设备丢失/提交失败注入；完整Editor/工业模型性能和采集导出开销。
这些边界有CPU状态测试、模拟标签切换及源码安全点核对，但不能据此称实际窗口/其他设备验收通过。

## 使用与边界

原 View 菜单捕获开关与单次导出入口继续使用，或以 `SENTWIN_FRAME_DIAGNOSTICS=1` 启动。
不要求本阶段手动验收。原空 Scene FPS 残余、PBR/阴影人工验收状态不因这些计时测试变为通过。
本轮沿用工作区之前数学目录迁移的兼容 junction `src/math -> src/input/math`；没有删除/移动其源文件。

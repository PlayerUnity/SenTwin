# SenTwin 运行时单场景替换最终验收

验收对象为 Windows x64 Debug 的正式包、两个已启用场景、单个活动 Scene 的替换。
下文保留 2026-12-01 基线；交付请使用 [2026-12-02 本轮复核](#2026-12-02-本轮复核) 的新健康包。
本页分别记录自动验证、独立进程窗口验证和用户手验，不能互相替代。**用户手验待反馈**。
不支持叠加场景、常驻对象、转场动画或 Editor Play 内切换；没有工业场景无卡顿或跨驱动性能承诺。

## 工程与发布边界

使用 `examples/SceneSwitch` 的独立副本，复用脚本编译器、原环境 HDR 预计算和 `PlayerBuildService` 正式 staging/验证/原子发布。
A/B 有不同相机、环境和 UI 标题；共用材质/Mesh，各自有独立材质、环境及四份烘焙纹理。
刚体、地面碰撞和物理状态文本用于观察每代重新初始化。
作者副本（含 Library）移到 `AuthorsOffline`，原项目路径不存在；运行内容由包内 Manifest/UUID 索引解析。
示例源目录不写 Library，不修改用户原 Scene，不执行 git add、stash 或 commit。

健康包单独核对路径、文件数、大小和 SHA-256；脚本驱动包的测量还核对 last-write timestamp。正常日志/诊断/用户数据都位于包外。
提交前损坏/缺失测试只修改一次性包副本；提交后故障使用单独正式发布的 FaultPlayer。
故障工程在 A.OnDisable 已发生之后移走自己的脚本 Manifest，精确触发 B 初始化失败；它不属于健康示例脚本。

## 自动验证（2026-12-01 基线）

SenTwinEditor、SenTwinPlayer、SenTwin.ScriptCore、ScriptHost、ScriptCompiler 和托管测试 Debug 构建通过。最终 CTest **14/14** 通过（`build/sentwin/scene-switch-framing-ctest.log`），覆盖包括：

- C# Runtime UI 的 A→B→A、NoChange、同目标复用、Busy、无效目标和有界 RequestId；
  新 B 查询真实活动 UUID，旧 A.Destroy 后不再收到状态/更新回调。
- 受控准备屏障中的取消、重复取消失败和加载中关闭，准备时 A 继续 Tick；关闭后的迟到结果释放预算，不接回当前 Player。NoChange/Busy 不清掉示例跟踪的原请求，已公布的失败不能被取消覆盖。
- 提交前损坏/缺失保留 A，退出后的初始化异常清空 B、报告 FailedAfterCommit，不伪装恢复。
- 真正 Vulkan Renderer 的 20 次替换、相机/环境更换、共享 GPU 资源上传复用、原 Fence 退休，
  预热后检查缓存、引用、任务及资源字节；另外覆盖 GPU 存活时提交前/后故障和设备销毁 Validation。
- 发布包移动、作者与 Library 离线后的真实私有 CLR 调用；健康包运行前后只读。新增 A/B 相机视锥断言，避免手写场景把角度误填进弧度字段后漏掉共享和独有物体。
- ABI 布局、旧 ABI 拒绝和无场景切换能力的宿主回归通过。Editor Play 返回 NotSupported，不触发作者 Scene 替换。

## 独立窗口验证（2026-12-01 基线）

最终健康包为 `build/sf-672d68a1/NormalPlayer`（无探针）；Manifest 253 个文件通过正式包校验。该版独立启动 6 秒后正常关闭，退出码 0、包内容哈希不变（`build/sentwin/scene-switch-framing-normal-window.log`）。早先的 computer-use 尝试两次无法激活窗口（`failed to activate captured window`）；未执行鼠标操作或用户视觉确认。

另用正式构建服务发布 `build/sf-679d13cf/ProbePlayer`；这一个包额外包含测试专用 C# 脚本，不作为手验包。其可见 Player 窗口从系统临时目录启动，作者工程和 Library 离线；探针通过公开 `SceneManager` 在真实 Runtime Update 发起请求，而非注入窗口输入。无效 UUID 和同回调提交前取消均保留 A，随后完成 **三轮 A→B→A（6 次提交）**。7 个 `scene_ready` 记录的相机、环境、Physics/UI/Behavior 身份与呈现 scope 均匹配；最终日志记录 2036 帧 / 6108 次主场景 Draw（非 FPS 基线）。正常关闭退出码 0，267 个包文件的路径、字节、哈希和修改时间不变；Vulkan Validation 错误 0。

证据位于 `build/sf-679d13cf/Evidence/`（`Probe-actions.txt`、`Probe-stdout.txt`、`Probe-diagnostics.jsonl`、`Probe-process-summary.json`、文件指纹及 OS 采样）。加载中关闭及精确的退出前/后故障边界仍以受控 CTest 为证；未对本轮 FaultPlayer 执行鼠标或独立进程故障注入。

## 指标口径与资源边界

准备的 QueueMs 与 WorkerReadValidateMs 分开；CPU 候选构造、不可逆主线程 commit、
commit 结束到新 scope 首个有效相机 present 分开记录。首个有效 present 不是最高 LOD、全部纹理驻留或显示器扫描完成。
`scene_ready` 另核对 Behavior/Physics/UI 活动 UUID、代际、相机、呈现场景 scope 和实际环境 UUID一致，且物理已前进一步。

`SENTWIN_SCENE_DIAGNOSTICS` 仅在显式设置包外绝对路径时启用。每帧读取原 owner 的便宜 gauge 以记录峰值，
每秒/新场景就绪时写值记录，最多 256 条；它不发请求、不切换场景、不持有资源引用。
Worker 只写自己的计时邮箱，主线程接收后记录，关闭后的迟到 Worker 不访问宿主日志。

资源分开看：在途 Asset jobs/Model plans/上传、待清理项、帧在途 owner、合法 cache-warm owner、
CPU payload、GPU Mesh 估算 payload、Texture payload、Buffer Page 实际保留容量、Staging。
不同字节域可能重叠，不能相加为 RSS/总显存；Primitive、UI、固定 RenderTarget/UBO 等没有完整逐项总计，未知保持 N/A。
另用 Windows GPU Process Memory 的 Dedicated/Shared counters 与进程 RSS/private bytes 采样，
报告采样观测峰值及前后稳态，不把它们冒充精确 Vulkan 总分配量。
缓存不要求归零；累计上传/任务完成次数增长不是泄漏，在途与保留字节持续增长才需调查。

基线 ProbePlayer 的六次成功请求（Debug，诊断开启）：Queue **0.32–0.42 ms**，Worker 读取/校验 **37.54–70.95 ms**，
CPU 候选构造 **29.24–64.20 ms**，Commit **15.87–46.87 ms**，Commit 后首个有效呈现 **13.83–41.74 ms**。
另有一次取消任务；关闭记录中的 admission outstanding/running 均为 0，资源记账有效。
该样例的 Texture payload 峰值 **5,008 B / 15 项**，Staging **4,096 B**；有合法纹理缓存保留，未包含完整 Vulkan 分配。
18 个 OS 样本的 RSS / Private 峰值约 **304.3 / 377.0 MiB**；有数据的 Dedicated / Shared 峰值约 **117.9 / 156.0 MiB**，不相加解释为精确 VRAM。
轻量 Profiler 采集 1024 个有界 CPU 帧、128 个 GPU 帧，Dropped 0；逐任务时间用上述 Native 准备/提交日志，不把关闭细粒度时的空事件列表当零耗时。

## 2026-12-02 本轮复核

- **接口与自动回归**：复用既有 ScriptCore API、Native/Managed ABI 9、已发布场景名单和 Session。
  不把过长、含 NUL 或不可编码的 UUID 截断成另一个合法目标，也不在托管层伪造失去活动身份的结果。
  空闲 Player 由宿主返回 InvalidTarget/RequestId/活动 UUID，Editor 仍明确 NotSupported。SenTwinEditor、SenTwinPlayer 与托管 Debug
  构建通过；CTest **14/14**，覆盖 ABI 布局和旧版拒绝、真实托管生命周期、正式包、Busy/NoChange、取消、同 ID 与加载中关闭。
  正式 CTest 的健康包验证路径、内容和时间戳；故障注入只操作独立副本。
- **正式发布**：健康包 `C:/Temp/sf-6b416026/NormalPlayer`；探针包 `C:/Temp/sf-605d31bb/ProbePlayer`。
  两者由同一正式构建服务发布，通过 253 项 Manifest 文件校验；各 267 个包文件的路径、大小、SHA-256 和修改时间在运行前后完全一致。
  两个包的 Player、ScriptCore、ScriptHost 相同；作者工程和 Library 在启动前均移到隔离目录的 AuthorsOffline，工作目录在包外。
- **真实窗口**：NormalPlayer 跑过 8 秒启动/关闭烟雾，未注入任何场景请求。ProbePlayer 由测试脚本在真实 Update
  使用公开 API 检查未发布及畸形目标、同回调提交前取消，然后完成 **3 轮 A→B→A / 6 次有效首帧**。
  7 条 scene_ready 的相机、环境、活动 Runtime 与呈现 scope 一致。两个进程均正常关窗退出 0；
  启用 Vulkan 同步 Validation，错误为 0。这不是鼠标或用户视觉验收。
- **本机 Debug 样本**：六次成功请求的排队 **0.32–0.43 ms**、后台读取/校验 **37.79–40.85 ms**、
  候选构造 **30.26–33.03 ms**、提交 **16.23–26.96 ms**、提交后首个有效 Present **14.10–16.37 ms**。
  关闭时准入 outstanding/running 均为 0；Texture payload 峰值 5,008 B / 15 项，Staging 4,096 B，资源记账有效。
  有界轻量 Profiler 为 1024 个 CPU 帧、128 个 GPU 帧，Dropped 0。该夹具不代表工业场景性能，payload 不是总显存。

工程外证据位于两份验收根的 `Evidence/`；构建与 CTest 为 `build/sentwin/scene-api-final-build.log`、
`scene-api-ctest.log`，发布与窗口脚本日志为 `scene-api-{normal,probe}-{publish,window}.log`。
本轮未改用户 Scene，未暂存、未提交；手验仍待反馈。

## 一次集中用户手验（待执行）

仅使用本轮健康包 `C:/Temp/sf-6b416026/NormalPlayer/SenTwinPlayer.exe`，一次完成下面流程并集中反馈：

1. 启动包内 SenTwinPlayer，确认 A/CYAN、青色环境和相机画面；观察右侧刚体下落及底部物理 Y。
2. 点击无效 UUID 按钮：错误留在 A，画面与物理继续。点击当前场景按钮应显示 NoChange。
3. 单击切到 B，确认 B/AMBER、不同相机与琥珀环境、刚体从新高度重新下落；再单击返回 A。
   等待画面/状态后重复两轮，检查没有叠加画面、幽灵点击或旧场景状态覆盖。
4. 当前无切换请求时点 **Test request + cancel**，确认场景不变、显示 Cancelled。
   普通切换很快时不必抢点；该按钮在同一个回调内请求并取消，没有添加加载延迟。
5. 正常关闭窗口，集中反馈通过/失败、异常步骤，以及需要时的一张截图。

不要运行 FaultPlayer 作为用户验收；提交后故障与加载竞争边界已有专用自动/窗口证据。
收到反馈前，不把本页用户手验改成通过，也不再发起分散的额外手验请求。

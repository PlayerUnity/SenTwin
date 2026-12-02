# SenTwin Registry 启动与核对

2026-11-14：[材质错误恢复接续](integration-acceptance-inspector-20261114.md)让显式/worker核对使用现有已验证Material身份，
覆盖近期事件未落持久索引的窗口，并拒绝旧磁盘索引复活已删除身份；不改变v2格式、快启预算或Player只读边界。

后续真实模型夹具关闭重开、Release启动分项及最终回归见[最终集成验收](resource-maintenance-final-acceptance.md)；下文旧/新Debug对照仍单列，不与不同夹具混算收益。

2026-11-01。此记录只覆盖启动身份发现与依赖索引，不修改导入格式、UUID、Chunk/LOD 或 GPU Residency。

## 基线与边界

旧 AssetManager 的顺序为源资产发现 → Artifact 身份扫描 → 加载持久 Registry → 再扫源 `.meta` 和 Artifact 身份修复依赖 → 无条件保存。
Registry v1 只有 Artifact UUID/类型/相对路径/来源/依赖/格式/生命周期状态，**不是完整源身份索引，也不是完整 Artifact 文件指纹缓存**。
旧 `repair_from_disk` 依赖缓存可以跳过部分 Payload 解码，不能消除身份扫描。旧原子保存先删除目标，存在丢失上一份有效文件的窗口。

现在仍只有 `Library/ArtifactRegistry.registry` 一份持久 Registry。v2 保留原依赖字段，在可选 `startup_index` schema 1 中加入：

- Project UUID、Assets/Artifacts 根路径、平台 file_clock 标记、完整标记。
- 源身份表：UUID、类型、相对路径、尺寸、修改时间、Missing。
- Artifact 身份表：相同基本字段；依赖表仍独立保存，不把依赖有效等同于身份完整。
- 文件指纹：源文件及其 sidecar 的尺寸/时间；模型 `.meta` 的来源 UUID 与 Artifact 所有权；Artifact UUID/格式/内容 hash；身份文档变化提示。

v1、缺失、损坏、不完整、不同 Project/根路径/平台时走明确恢复。v1 和历史 `.nregistry` 仍可读，保存统一写规范 `.registry`，不改资产 UUID。
索引加载验证版本、字段、枚举、相对路径边界、身份冲突和内部索引。路径越界或损坏不能当作快速启动依据。

## 时序与所有权

有效工程先加载索引，不先扫描 Artifact，不预加载全部 `.mat`，不无变化重写 Registry。材质保持原 UUID 按需加载与校验。
首个成功可交互呈现后，原 AssetManager 维护入口启动 RegistryVerificationJob，复用 AssetLoadTicket / async / cancel / ready 协议。
Worker 只拥有私有值，不能并发写活跃 Registry、Scene 或 Editor，也不能创建源 `.meta`。
主线程核对 Project 操作令牌、Project UUID、源 Registry Generation、Artifact Generation 与 Registry 文件版本后发布。
缺失 sidecar 由主线程经过这些验证后分批创建，沿用原源身份写入规则；旧项目任务不能在新项目创建元数据。
已有缓存源记录丢失 sidecar 时恢复原 UUID，不重新分配身份。损坏的现有 sidecar 不擅自覆盖；报告问题并等待原修复/Reimport 流程。
编译会话拥有的 ScriptAssembly 条目以 Library 为根，不属于 Artifact 目录发现权威，核对/显式刷新必须保留，不能将其登记为普通持久 Artifact 身份。
完整修复保留 API `request_registry_verification(true)`，已有失败恢复的 Rebuild Registry 入口提交此任务；启动恢复通过原启动进度报告。

后台每 30 秒逐文件核对，不使用目录 mtime 推断整棵树。每个 worker slice 至多 32 项或约 4ms，之后让出 2ms；单个文件系统/解析调用不能被硬抢占。
主线程准备两份身份表的不可变基线，每帧最多 32 行/约 2ms；发布至多 32 个变化/约 2ms，缺失 sidecar 每帧最多 4 个。计时为软预算，不是单次 IO 的硬超时。
成功结果以容器交换发布，旧容器在保存/退休 worker 中释放；取消和关闭仍沿原 drain。Preview 消费者每批只刷新一次解析快照，不对每个 Mesh/Texture 再全扫模型所有权。
尺寸/时间未变可复用身份/依赖；每次周期核对轮转审计 32 个缓存身份文档，覆盖同尺寸同时间损坏，不能保证外部变化即时被发现。
新增/删除/移动、缺失或损坏 `.meta`、中断写入的 Artifact 可在核对中发现；不删除任何源资产、残留临时文件或 Library。
不完整枚举（如权限错误）拒绝发布，避免将看不到的文件误删为 Missing。

索引只是路径提示，**不是文件存在、UUID 相符、格式、Payload/Range/校验和正确的证明**。原 Model/Texture/Material 读取继续校验。
核对时资源请求仍可按缓存路径尝试读取并安全失败；恢复的 Artifact 通知触发原 Missing Model 重试。变化仅失效相应 CPU/GPU 缓存与预览。
Project 关闭取消并 drain；切换/代际变化拒绝旧结果。正常 Scene 切换不重新启动工程扫描。
Hub 的启动协议与职责保持不变。Player 使用发布快照，只读初始化不扫描、不修复、不创建 `.meta`、不保存 Registry。

## 保存与诊断

变化或失败重试才保存，主线程不序列化/写 Registry。相同目录唯一临时文件写完关闭后，Windows 使用 MoveFileExW 替换，POSIX 使用 rename。
失败和取消删除本次临时文件，保留上一份有效 Registry。导入仍通过原事务更新同一 Registry；文件版本与取消校验拒绝过期核对的保存。
同进程最终版本检查与原子替换串行化，防止导入提交插入检查与 rename 的间隙；JSON 组装/写临时文件不占此锁，也不锁活跃 Registry。
原 `RegistryDiagnostics` 记录 Load/Scan/Repair/Save 的耗时、目录项访问、身份解析、依赖解码和文件 open 次数；这些不是物理磁盘读写数。
`registry_maintenance_status()` 提供核对计数、主线程提交数、快照准备时间、错误及阶段结果；后台任务面板显示进度，不每帧刷 Console。
`REGISTRY_INTERACTIVE` 记录 AssetManager begin_init 到实际首个可交互呈现的间隔，不等于进程创建到交互的完整启动时间。

## 验证记录

新增 `SenTwinRegistryStartupTests`，覆盖有效索引零身份解析/零保存/零 Generation 抖动、新增/删除/移动、v1/缺失/损坏恢复、取消原子发布、只读目标旧文件保留、同尺寸同时间损坏审计、中断 Artifact、请求期间文件丢失、Project 切换/旧代际拒绝、中文与空格路径、元数据每帧上限/丢失恢复原 UUID、编译会话条目保留、Player 只读。
旧资源维护夹具保留旧 helper 的双发现计数作为 before，并新增当前 AssetManager 再启动零身份读取/零保存断言。无窗口逻辑 gate 不作为真实交互帧。

最终相关 Debug CTest **9/9 通过，48.10 秒，0 跳过/NotRun**：RegistryStartup、ResourceMaintenanceBaseline、AssetRegistry、ModelArtifact、AssetLoadJob、EditorProjectLifecycle、PlayerSceneSession、PlayerBuildService、MaterialPlayerPublication。
新增启动夹具另连续 **3 次通过（19.44 秒）**，未出现 CRT 栈/断言错误。SenTwinEditor、SenTwinPlayer Debug 构建成功，Editor 构建所需托管增量目标亦成功；无 Native/Managed ABI 改动。
构建证据 `build/sentwin/registry-startup-final-coherent-build.log`，测试证据 `registry-startup-delivery-ctest.log`、`registry-startup-repeat-ctest.log`。
保留全部已有工作区修改；未暂存、未提交、未清理用户 Library 或删除源资产。测试只创建专用临时工程与 `build/sentwin` 下的测量副本。

### 实测（Windows x64 / Debug，512 个小 Artifact，两个源资产，空 Scene）

专用工程位于 `build/sentwin/registry-startup-runs/Project`；从测试生成的 v1 依赖索引与 v2 完整索引分别开始。
旧二进制为修改前保留的 `Debug/SenTwinEditor-registry-before.exe`，新二进制为本轮 `Debug/SenTwinEditor.exe`。
分别为独立新进程，旧版先运行、新版后运行；资源由夹具刚生成/复制，**OS 文件缓存未清理，不是物理冷盘测试**。单对样本无统计显著性或工业模型收益保证。

| 项目 | 旧启动主线程 | 新启动主线程 | 新首帧后 worker |
| --- | ---: | ---: | ---: |
| Registry 文件加载 | 36.56 ms | 129.25 ms | 150.05 ms 再读同一索引 |
| Artifact 身份扫描 | 383.93 ms | 未执行 | 身份解析 0 次 |
| 源 `.meta`/Artifact 修复阶段 | 462.35 ms | 未执行 | 源文件核对 13.95 ms + Artifact 核对阶段 258.08 ms |
| 依赖解码 | 0 次（旧依赖缓存命中） | 0 次 | 0 次 |
| Registry 保存 | 40.87 ms、1 次写入 | 未执行 | 未执行，SaveRequested=false |
| 外部 Stopwatch → Hub Ready | 2186.46 ms | 1200.09 ms | 不适用 |

新索引更大：v1 120329 bytes → v2 453752 bytes，因此 JSON 加载反而增加；收益来自避开启动磁盘发现/重复身份读取和保存，不宣称所有分项都更快。
旧启动 Artifact 扫描/修复合计访问 1024 次 Artifact、身份读取 1024 次、Artifact ReadCalls=2048、读 155648 bytes，另有 Registry 1 次 open、模型 `.meta` 尝试 1 次。
新启动只读 Registry 1 次，无源/Artifact 身份解析、无保存。首帧后核对 Checked=520（包含目录和忽略文件，不等同于资产数量），Source/Meta/IdentityParsed=0，DependenciesRebuilt=0。
新快照复制 CPU 累计 13.76 ms，分片跨帧；Artifact 核对阶段包含逐文件 stat、对账和主动让出，不是 258ms 主线程停顿或纯依赖解码成本。
Registry 修改时间在新进程退出前后不变；AssetManager begin_init → 实际可交互呈现为 407.20 ms，不与进程创建计时混称。

另用原中文+空格临时工程，在关闭 PERF_BASELINE 的正常启动下 Ready=1081.58 ms，正常请求关闭，退出码 0；首帧后零解析、无保存。
旧性能工具在中文绝对路径的 `SENTWIN_PERF_BASELINE=1` JSON 输出中发生 invalid UTF-8（旧 `.generic_string()`），该尝试未计成功；A/B 改用 ASCII 工程根路径，未顺带重构性能工具。
三次成功的真实 Editor 运行均启用 Vulkan Validation；日志没有 `[error]` 或 VUID，仅证明空 Scene 启动/核对/关闭路径，不代替工业模型/多 Project 长期压力验证。

证据：`registry-startup-measurement.log`（无窗口旧 helper/new 分项，不与真实进程数据混用）、
`registry-startup-runs/Project/logs/SenTwinEditor-20261101-100443.log`（旧）、`SenTwinEditor-20261101-100501.log`（新）；
中文日志 `C:/Temp/SenTwin Registry 中文 space 17810596-0e12-cd92-8c3d-c328592b113c/logs/SenTwinEditor-20261101-100558.log`。

未执行：OS 冷缓存/Release/工业工程统计、多进程同时编辑同一 Project、真实断电/磁盘写满/NTFS ACL 拒绝专项。
readonly 文件和临发布取消自动测试不冒充这些故障。周期审计可延迟发现；损坏内容只修索引/报告并沿原 Reimport，不自动重造用户资产。
源 Registry 与 `.meta` 同时丢失时无法凭文件名还原未知 UUID。源图片/Artifact Payload 完整验证仍归原实际读取器，不把身份核对宣传成全数据审计。

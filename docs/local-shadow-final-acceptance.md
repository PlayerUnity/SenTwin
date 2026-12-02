# SenTwin 聚光与点光阴影交付回归

## 2026-12-01：Caster 收集与 Alpha Mask 集中回归（当前）

**自动正确性、当前正式发布验证与独立 SenTwinPlayer 启停已通过；用户窗口视觉验收仍待反馈。** 本节是唯一当前手验入口；下文历史版本的手验清单不另执行。本轮是回归和交付记录，不更改生产算法、RenderGraph、模型调度或作者场景，不暂存、不提交。

### 实际修复与自动正确性

- 方向光 Opaque 保留顶点专用路径；Mask 经实际对象槽材质、Base Color Alpha、UV0/UV1、UV Transform、Cutoff 和当前合法纹理进入同一 Alpha 求值。与 Spot/Point 共用语义，Blend 仍不投影；未知 Alpha 用既定无影回退，不使用过期图或把未知贴图当不透明。
- 三灯借用同轮候选快照，不使用主相机可见列表。静态 Point 在六面精筛前核对当前依赖；命中仍有 CPU 依赖工作。最新索引路径去掉局部每面的拥有式 Caster 清单和复合键查询，仍走原视锥、材质、驻留和深度判定。没有新增跨帧缓存或改变预算。
- 真实 GPU 夹具检验有序 Caster 和实际 Draw 输入，并将同一材质的方向、Spot、Point 分别绑定到正式 PBR 接收 Shader，逐灯得到孔/实心直接光透过率 **1 / 0**。UV1/UV Transform、镜像和实际对象槽覆盖能正确改变分布。实际普通 Mesh、导入 indexed/分页 Chunk、Cutoff、双面、Blend、Missing、损坏 Artifact 与同 UUID 待上传/换代均按约定验证。变化帧的灯/Caster 移动、LOD/Chunk 变化、删光 Caster、槽位重用或切 Scene 不沿用旧影。
- SenTwinEditor / SenTwinPlayer Debug、相关测试及 Release 测量目标均已重建。Debug **17/17 CTest 通过、0 跳过，26.16 秒**，包含真实 Vulkan、CPU 视图/资源/Collector 和正式发布；开发 Shader 的九个及包内 Shader 的六个 GPU 进程均报告 **Validation 0 错误**。每进程另有两条既有 Steam layer JSON Loader 说明，和应用 Validation 分开。不是全仓库全部测试通过声明。

### 真实发布、包内像素与独立进程

本轮新生成隔离夹具：[LocalLighting.project](../build/local-shadow-acceptance-d5914606/Project/LocalLighting.project)、[SenTwinPlayer.exe](../build/local-shadow-acceptance-d5914606/Player/SenTwinPlayer.exe)。配有 `Assets/LocalLighting.scene`、`Empty.scene`、不透明/镂空/Blend 卡片和实际导入 Model，资源是项目自有棋盘及数学几何；许可进入包。这个工程与下方 Release 离屏样本不是同一场景。

- 发布使用正式 PlayerBuildService。核验 245 项 Manifest 数据文件、全包 252 文件与运行依赖布局。包内的 `shadow_depth.vert.spv`、`spot_shadow_depth.vert.spv`、`spot_shadow_depth.frag.spv`、`mesh.vert.spv`、`mesh.frag.spv`、`mesh_point_shadow.frag.spv` 均列入 Manifest，SHA256 与本轮 Player 构建一致。包内像素测试通过显式 `--shader-root .../Player/Data/Shaders` 加载这些文件，不回落开发 Shader。
- **独立进程**：仅将该自动生成工程的作者 Assets、Library 临时移为 `.offline`，从包外工作目录启动包内 SenTwinPlayer。观察 15 秒后由原脚本正常关闭，退出 0，252 文件/哈希不变；作者目录已恢复。包内 `SenTwinPlayer.exe` 与当前 Debug 产物 SHA256 相同：`1442020F6D92E001EC402281231319DB3B19B6A4F083CDE3C5A709F543BBBB3C`。
- 运行日志确认 Khronos Validation 启用并实际加载包内 `Data/Assets/Scene/0.scene`（12 对象），完成 **2,479** 帧，出现正式 Chunk Indexed 和原备用绘制，无 VUID/Validation Error；退出时待处理 Asset、Model、Texture 上传均为 0，GPU mesh 退休 0、外部引用 0。该数字仅证明 Debug 进程渲染与退出，不是 Release 性能或人工视觉结论。

证据：[Debug 构建](../build/sentwin/shadow-final-20261201-debug-build.log)、[Release 构建](../build/sentwin/shadow-final-20261201-release-build.log)、[17 项 CTest／包内像素](../build/sentwin/shadow-final-20261201-ctest.log)、[Manifest 核验](../build/sentwin/shadow-final-20261201-package-verify.log)、[独立进程检查](../build/sentwin/shadow-final-20261201-player-runtime.log)、[Player 运行 trace](../build/local-shadow-acceptance-d5914606/player-smoke-20261201-213838/player-trace.log)。

### 同条件 Release：小场景与代表性 Model/Chunk

下面旧路径是**当前同一二进制内的旧拥有列表／复合键实现**，不是不同 Git 状态或上次方向光缺陷版本；新路径是默认索引实现。最新测量 EXE SHA256 `0C044F797E923FDC9021D1E0DE34C29FB35F2BF5AC6EE14F3038CF29073B18AC`。两臂同一组源输入、固定运动序列和同一 Vulkan 队列，每臂 24 次预热／120 帧采样，详细诊断开启、Validation 关闭。RTX 3060 Laptop，驱动 raw 2559737856、时间戳 64 有效位／1 ns，离屏 512×512／MSAA1，方向 1024、局部 512；不含 UI、Present、接收 Pass、测试 Fence 等待。混合为 1 Directional + 4 Spot + 1 Point。相机只动组固定当前就绪几何，不引入 LOD 调度变化。上一批 [反序复测与索引说明](shadow-caster-indexed-reuse.md) 独立保留，不拿跨批波动算倍率或 FPS。

表中计数是每组采样内逐帧最大值，旧、新一致的只写一次。**访问**列依次为「灯／面精筛候选访问、Point 影响范围候选访问、构造的 Point 依赖项」；变动时最后一项包含前置检查与六面的精确依赖，不是逐字段比较次数。**面 / Draw** 的面数是 D/S/P，明确排除 Directional 无影时仍执行的 clear-only。CPU 是收集独占阶段合计及包含快照释放的录制总量；GPU 是这一提交的实际阴影包络，包含上述 clear，不将区间相加。时间单位均为 **P50 / P95 ms**。独立灯／面 GPU Query（Point 静态为未执行，不作 0 ms）见原始日志。

24 个自有 Cube，完整对照：

| 灯光 / 动作 | 访问（旧 = 新） | 面 D/S/P / Draw（旧 = 新） | CPU 收集：旧 → 新 | CPU 总录制：旧 → 新 | GPU 阴影包络：旧 → 新 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 无影对照 / 静止 | 0 / 0 / 0 | 0/0/0 / 0 | N/A → N/A | 0.012 / 0.021 → 0.011 / 0.018 | 0.006 / 0.007 → 0.007 / 0.007 |
| Directional / 静止 | 24 / 0 / 0 | 1/0/0 / 1 | 0.059 / 0.100 → 0.085 / 0.094 | 0.105 / 0.167 → 0.145 / 0.154 | 0.011 / 0.012 → 0.011 / 0.012 |
| Directional / 只动相机 | 24 / 0 / 0 | 1/0/0 / 1 | 0.046 / 0.081 → 0.047 / 0.083 | 0.083 / 0.142 → 0.081 / 0.149 | 0.011 / 0.012 → 0.011 / 0.012 |
| Directional / 动灯 | 24 / 0 / 0 | 1/0/0 / 1 | 0.046 / 0.079 → 0.082 / 0.091 | 0.081 / 0.134 → 0.141 / 0.153 | 0.012 / 0.012 → 0.012 / 0.012 |
| Directional / 动 Caster | 24 / 0 / 0 | 1/0/0 / 1 | 0.083 / 0.089 → 0.082 / 0.091 | 0.145 / 0.161 → 0.142 / 0.155 | 0.011 / 0.012 → 0.011 / 0.012 |
| Spot / 静止 | 24 / 0 / 0 | 0/1/0 / 1 | 0.024 / 0.042 → 0.027 / 0.043 | 0.059 / 0.105 → 0.066 / 0.109 | 0.013 / 0.014 → 0.013 / 0.014 |
| Spot / 只动相机 | 24 / 0 / 0 | 0/1/0 / 1 | 0.029 / 0.037 → 0.028 / 0.052 | 0.071 / 0.086 → 0.069 / 0.120 | 0.013 / 0.014 → 0.013 / 0.014 |
| Spot / 动灯 | 24 / 0 / 0 | 0/1/0 / 1 | 0.043 / 0.054 → 0.026 / 0.040 | 0.106 / 0.132 → 0.064 / 0.095 | 0.013 / 0.013 → 0.013 / 0.014 |
| Spot / 动 Caster | 24 / 0 / 0 | 0/1/0 / 1 | 0.030 / 0.041 → 0.025 / 0.041 | 0.075 / 0.101 → 0.061 / 0.104 | 0.013 / 0.014 → 0.013 / 0.014 |
| Point / 静止 | 0 / 24 / 24 | 0/0/0 / 0 | 0.042 / 0.068 → 0.039 / 0.057 | 0.152 / 0.240 → 0.140 / 0.217 | 0.006 / 0.007 → 0.006 / 0.007 |
| Point / 只动相机 | 0 / 24 / 24 | 0/0/0 / 0 | 0.049 / 0.080 → 0.073 / 0.078 | 0.180 / 0.281 → 0.258 / 0.268 | 0.006 / 0.007 → 0.006 / 0.007 |
| Point / 动灯 | 144 / 24 / 48 | 0/0/6 / 6 | 0.107 / 0.115 → 0.050 / 0.092 | 0.351 / 0.387 → 0.180 / 0.324 | 0.049 / 0.050 → 0.049 / 0.050 |
| Point / 动 Caster | 144 / 24 / 48 | 0/0/6 / 6 | 0.070 / 0.114 → 0.093 / 0.107 | 0.232 / 0.365 → 0.333 / 0.359 | 0.049 / 0.051 → 0.049 / 0.050 |
| 混合 / 静止 | 120 / 24 / 24 | 1/4/0 / 5 | 0.070 / 0.094 → 0.107 / 0.129 | 0.213 / 0.287 → 0.352 / 0.390 | 0.035 / 0.036 → 0.035 / 0.035 |
| 混合 / 只动相机 | 120 / 24 / 24 | 1/4/0 / 5 | 0.090 / 0.154 → 0.063 / 0.095 | 0.270 / 0.446 → 0.205 / 0.294 | 0.035 / 0.036 → 0.035 / 0.036 |
| 混合 / 动灯 | 264 / 24 / 48 | 1/4/6 / 11 | 0.100 / 0.149 → 0.085 / 0.130 | 0.277 / 0.405 → 0.261 / 0.415 | 0.078 / 0.079 → 0.079 / 0.080 |
| 混合 / 动 Caster | 264 / 24 / 48 | 1/4/6 / 11 | 0.134 / 0.221 → 0.133 / 0.184 | 0.324 / 0.492 → 0.318 / 0.413 | 0.078 / 0.079 → 0.078 / 0.079 |

代表性 FBX `dixing1029.fbx`：3,158 mesh/range、7,729 节点、1,127,458 源三角形及 **3,179 个真实就绪 Chunk**。经过生产 Assimp、ModelInstance、RenderProxy 和分页上传后固定驻留；归一化模型以控制投影视野，不含生产纹理/动画负载。Point/混合全矩阵，其余补静止和动 Caster（无影动 Caster 对照另见原始日志）：

| 灯光 / 动作 | 访问（旧 = 新） | 面 D/S/P / Draw（旧 = 新） | CPU 收集：旧 → 新 | CPU 总录制：旧 → 新 | GPU 阴影包络：旧 → 新 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 无影对照 / 静止 | 0 / 0 / 0 | 0/0/0 / 0 | N/A → N/A | 0.016 / 0.022 → 0.017 / 0.022 | 0.007 / 0.007 → 0.007 / 0.007 |
| Directional / 静止 | 3179 / 0 / 0 | 1/0/0 / 3179 | 38.913 / 42.829 → 25.108 / 27.412 | 56.871 / 63.162 → 35.174 / 39.646 | 0.382 / 0.398 → 0.382 / 0.408 |
| Directional / 动 Caster | 3179 / 0 / 0 | 1/0/0 / 3179 | 24.583 / 28.180 → 24.943 / 29.941 | 35.170 / 39.309 → 34.946 / 41.168 | 0.383 / 0.397 → 0.383 / 0.397 |
| Spot / 静止 | 3179 / 0 / 0 | 0/1/0 / 3179 | 26.045 / 28.792 → 24.895 / 29.235 | 43.281 / 46.336 → 42.120 / 47.960 | 0.516 / 0.553 → 0.515 / 0.540 |
| Spot / 动 Caster | 3179 / 0 / 0 | 0/1/0 / 3179 | 26.122 / 28.881 → 24.903 / 28.379 | 43.446 / 46.999 → 41.838 / 46.846 | 0.515 / 0.526 → 0.516 / 0.553 |
| Point / 静止 | 0 / 3179 / 3179 | 0/0/0 / 0 | 23.502 / 26.494 → 23.826 / 27.548 | 38.413 / 41.861 → 38.390 / 42.783 | 0.006 / 0.007 → 0.006 / 0.007 |
| Point / 只动相机 | 0 / 3179 / 3179 | 0/0/0 / 0 | 24.349 / 30.631 → 26.703 / 33.556 | 39.321 / 47.932 → 41.661 / 51.800 | 0.007 / 0.007 → 0.007 / 0.007 |
| Point / 动灯 | 19074 / 3179 / 6363 | 0/0/6 / 3184 | 31.812 / 41.394 → 29.643 / 35.179 | 51.737 / 67.941 → 49.169 / 58.183 | 0.555 / 0.990 → 0.558 / 0.991 |
| Point / 动 Caster | 19074 / 3179 / 6361 | 0/0/6 / 3182 | 32.080 / 35.563 → 28.400 / 31.937 | 52.260 / 58.260 → 47.127 / 51.012 | 0.543 / 0.931 → 0.544 / 0.972 |
| 混合 / 静止 | 15895 / 3179 / 3179 | 1/4/0 / 15895 | 54.781 / 59.536 → 40.394 / 44.608 | 87.427 / 94.731 → 71.903 / 80.024 | 2.422 / 4.109 → 2.422 / 3.885 |
| 混合 / 只动相机 | 15895 / 3179 / 3179 | 1/4/0 / 15895 | 54.516 / 58.728 → 40.621 / 48.476 | 87.191 / 93.672 → 71.971 / 83.802 | 2.419 / 4.141 → 2.421 / 3.985 |
| 混合 / 动灯 | 34969 / 3179 / 6363 | 1/4/6 / 19079 | 59.232 / 64.351 → 42.423 / 49.565 | 96.108 / 103.539 → 78.311 / 86.642 | 2.958 / 4.543 → 2.961 / 4.798 |
| 混合 / 动 Caster | 34969 / 3179 / 6361 | 1/4/6 / 19077 | 58.998 / 64.875 → 44.699 / 54.022 | 95.570 / 102.604 → 81.883 / 96.679 | 2.949 / 3.640 → 2.950 / 4.024 |

本轮 34 对 A/B 样本逐项核对：除拥有式复制和复合键查找外，所有记录的阴影工作计数、灯型 Draw、Point 复用/面数、地图分配数和 Query 样本数一致。有效组每轮只构建一次共享源快照；Cube 源访问 24 Mesh，FBX 1 Model/3,158 准备 Range/3,179 Chunk 驻留观察，两臂相同。所有组的采样内地图新增分配为 0。

- **静止少做的事**：FBX 混合逐面拥有式复制 **15,895 → 3,179**，复合键查询 **19,074 → 0**；Cube 混合分别 **40 → 24**、**64 → 0**。Point 静止／只动相机本来就 **0 面、0 Draw、0 次 Point 精筛**，但仍访问 3,179 个依赖候选；本次没有省掉这轮核对，单 Point 的收集 P95 在当前运行略升，前两次也未证实静态稳定收益。Cube 耗时有涨有跌，不作为 FPS 结论。
- **变化时没有少画**：FBX 混合动灯仍为 **34,969** 精筛访问、**3,179** 前置依赖访问、**6,363** 构造项，录制方向 1 / Spot 4 / Point 6 面和 **19,079 Draw**。动 Caster 同样完整六面；少的是复制和查找（动灯 **19,079 → 3,179** 次复制、**22,258 → 0** 次复合键查询）。真实 GPU 断言还验证移动与内容换代后像素确实更新，而非只看计数。
- FBX 混合四种状态的 CPU 收集和包含释放的总 P95 均低于本轮旧路径，和上一批两种顺序一致。GPU 工作未刻意削减，包络中位数相近、P95 有波动，不声称 GPU 性能提升或工厂工程 FPS 收益。

复现：在 Release 构建 `SenTwinEnvironmentSessionValidationTests`，分别执行 `--shadow-audit-ab` 和 `--shadow-audit-industrial-ab build/sentwin/resource-acceptance-profiler-release-detail-20261119-r2/assets/dixing1029.fbx`。保留 [Cube 完整日志](../build/sentwin/shadow-final-20261201-cubes-release.log)、[代表性模型完整日志](../build/sentwin/shadow-final-20261201-industrial-release.log)，含每一灯／面的 GPU Query 和详细计数；不使用窗口 Debug 运行结果替代。


### 能力边界与未执行项

保留全局 Directional、Spot 固定二维 PCF、Point 有界方向域跨面采样及完整六面发布；Spot 仍按选中面更新。4 Spot + 1 Point／10 局部面，256/512/1024，当前/候选地图 64 MiB、含退休 128 MiB/32 图，超限仅关阴影。只采用已就绪的驻留几何；不为阴影强制 LOD0，不提供透明彩影、GI 或工业大模型性能承诺。真实低能力硬件未测；同机强制 16 sampler 验证只保留 Directional/Spot、Point N/A。未对专业现场工程做动态 LOD 的全工作流采样，本轮没有用户视觉反馈或桌面人工操作，也没有实跑包内多 Scene 切换。

### 本轮唯一一次集中手动验收（待用户）

只用本轮新生成的隔离工程；不用生产场景。若需保存编辑，先另存为 `ReviewCopy.scene`；验证 Cutoff 时不保存原示例材质。原 `Player` 包不会自动包含临时改动。

```powershell
& 'E:/Dev/NexusEngine/build/sentwin/Debug/SenTwinEditor.exe' --project 'E:/Dev/NexusEngine/build/local-shadow-acceptance-d5914606/Project/LocalLighting.project'
```

1. 打开 `Assets/LocalLighting.scene`，等贴图和导入模型就绪，同时看 Scene/Game。依次只保留 Directional Shadow、Spot Shadow、Point Shadow 中一盏 Active；观察 `Mask Card` 和 `Imported Plane 0/1` 的孔能透光、实心部分遮光。不同灯的形状可以不同，`Opaque Card` 应遮光、`Blend Card` 不应投影。设备若显示 Point 不受支持，记为设备回退，不把它当已验通过。
2. 恢复混合灯。移动灯和 Caster，改一次 Mask Cutoff、切负缩放或双面，再删除其中一项并 Undo；影子应及时更新。把 Caster 移出主相机但保留在灯范围，另一可见视图不应因主相机裁剪丢影。切 `Empty.scene` 再切回，不能有上一 Scene 的残影。
3. 关闭 Editor，运行 [本轮独立 SenTwinPlayer](../build/local-shadow-acceptance-d5914606/Player/SenTwinPlayer.exe)。对照原 `LocalLighting.scene` 的 Game 画面并正常关闭。只反馈一次：通过，或失败步骤、灯型/对象及截图或日志。

## 2026-11-22 最终自动验收与交付

**方向Mask与Caster CPU优化的自动正确性、构建及正式发布运行验证已完成；用户集中视觉验收仍待反馈。**
本节保留为历史证据；只执行上方 2026-12-01 新夹具的集中手验。
本轮只完善验收夹具/发布样例与记录，没有新增阴影算法、RenderGraph、空间索引、GI或工业大模型性能专项。
不操作用户生产Scene、不自动保存生产场景、不清Library/缓存、不全量Reimport、不暂存/提交。

### 独立工程与实际文件

保留的自有样例根：`E:/Dev/NexusEngine/build/local-shadow-acceptance-20261122-final/`。

- Editor工程：`Project/LocalLighting.project`；作者Scene：`Project/Assets/LocalLighting.scene`，另有`Empty.scene`供Editor切换。
- 正式构建服务发布：`Player/SenTwinPlayer.exe`、`Player/PlayerManifest.json`、`Player/Data/`。
- Scene有12个对象：Camera、Directional Shadow、Spot Shadow、Point Shadow、Ground/Cube、Mirrored Cube、
  Imported Plane 0/1、Mask Card、Blend Card、Opaque Card。导入Model与普通Mask Card共用同一自有4×4 checker Alpha。
- 三灯默认开阴影；此交互样例方向2048、Spot1024、Point512，曝光0EV/FilmicFit。**它不是下面512离屏性能夹具，不混用配置。**
- 数学几何/棋盘贴图许可为自有CC0，`Project/SHADOW-FIXTURE-LICENSE.txt`及包内`Data/Licenses/SHADOW-FIXTURE-LICENSE.txt`保留来源说明。
  无来源不明Unity/Infernux资源。Missing行为在隔离GPU测试验证，不将缺依赖资产伪装为可成功发布的包。

本轮文件范围：

| 文件 | 本轮作用 |
| --- | --- |
| `tests/rhi/DirectionalShadowMaskValidation.inl` | 加入同一Mask的方向/Spot/Point联合深度像素对照，复用正式候选/几何/材质和帧槽 |
| `tests/build/PlayerBuildServiceTests.cpp` | 自有发布样例增加Opaque Card，导入Model使用同一Mask，方向光可独立观察；不改变生产发布服务 |
| `tests/build/RunLocalLightPublication.cmake` | 正式包Shader验证增加方向Mask、16 sampler降级和收集前复用入口 |
| `docs/shadow-correctness-cpu-audit.md`、本文件及架构/进度 | 历史前测、当前后测、证据/限制及一次手验入口 |

### 正确性与真实GPU

扩展的`--directional-mask`在同一次合法Scene发布里创建一个共享候选快照，调用三个正式深度系统；
同一Material/Alpha图、对象槽覆盖及当前几何不分别手工制造Caster列表。
读回只属于测试，不进入Renderer热路径。

同一导入带孔平面的实测深度（左孔/右实心）：

| 灯型 | 深度像素 | 判定 |
| --- | --- | --- |
| Directional | 1 / .463521 | 孔透明、右侧写深度 |
| Spot | 1 / .988235 | 同一孔/实心分布，按其透视投影深度 |
| Point | 1 / .988235 | 同一分布，仍为对应面ZO投影深度，不是径向深度 |

正式材质Shader的同UV Alpha对照仍为红色0 / .10368。三灯不比较不同投影的深度数值相等，而比较同一Alpha覆盖是否一致。
Opaque对照两处都写深度；Blend对照均为1、不投影；Missing通过清图/无有效采样回退为1，不采旧Alpha。
普通Mesh同一图的固定UV孔/实心、真实导入整体indexed/Chunk及分页buffer、双面/负缩放与镜像孔位置翻转均通过。
新增联合步骤验证灯移动、投影物Transform/Bounds改变、材质模式/贴图、删光Caster集合、scope切换后无旧影。
原Cutoff/UV0/UV1/对象覆盖、纹理同UUID换代、LOD/Chunk就绪、两帧槽、替代图serial退休、六面边界、
多view接收索引与方向/局部直接光贡献隔离继续执行，Scene/Game不共享错误灯数组索引。

最终33项相关CTest **33/33通过、0跳过，48.23秒**（首轮29项亦通过，45.91秒）：SceneSession/Authoring、Managed灯光Mutation、资源/驻留/上传、Profiler/Capture、
方向/Spot/Point视图、Mask/六面生成/正式接收/降级、共享收集、预算、两种正式发布、原PBR及四项Player构建/依赖/数据/Preflight测试。
不是全仓库所有测试全绿或所有Editor鼠标操作通过声明。

设备NVIDIA RTX3060 Laptop、Vulkan1.4.341、driver raw=2559737856。
联合正常/16 sampler像素两项均Validation errors=0；后者明确不分配/采样Point，显示N/A而不是冒称最低能力也支持Point。
实际包`Data/Shaders`另执行原正式PBR/Spot测试和`--local-shadows / --point-lighting / --directional-mask / --directional-mask-fallback / --shadow-reuse`，
各进程Validation errors=0。GPU测试各有2条既有Steam隐式层JSON缺失Loader消息，单独计数、未屏蔽。

证据均在`build/sentwin/`：

- `shadow-final-20261122-debug-build.log`：Editor/Player Debug、正式GPU与发布目标构建退出0。
- `shadow-final-20261122-release-build.log`：Release测量目标退出0。
- `shadow-final-20261122-ctest.log`：29项CTest，含真正构建包并调用包内Shader的发布回归。
- `shadow-final-20261122-package-tests-build.log`、`shadow-final-20261122-ctest-expanded.log`：补充发布负向/依赖测试重建，最终合计33项通过。
- `shadow-final-20261122-three-light-r1.log`：同一Mask三灯/降级逐点深度，Validation错误0。
- `shadow-final-20261122-packaged-gpu.log`：明确`--shader-root .../Player/Data/Shaders`的GPU结果。

### 正式Player：构建/包像素/真实进程分开

`shadow-final-20261122-publication.log`使用原PlayerBuildService生成上述新目录，已存在目录拒绝覆盖；包内SceneSession加载12对象和作者灯配置成功。
`shadow-final-20261122-package-verification.log`由原`cmake/VerifyPlayerPackage.cmake`验证245个Manifest数据文件哈希与依赖布局。
包共252文件（包括原生顶层），保留私有Runtime/许可，不含Editor/源码/Library目录。

下列Shader存在于正式包、列入Manifest、与本次构建的Player Shader SHA256一致：

| `Player/Data/Shaders/` | 字节数 | SHA256 |
| --- | ---: | --- |
| `shadow_depth.vert.spv` | 1992 | `325b5d9e9e0e54d9cb1571e63ec76d48c7d028648d439fd9bc3e6bec72f6dd63` |
| `spot_shadow_depth.vert.spv` | 2312 | `e24c06c478a4b44d5bd612a2b0f985e09a49844fcaf00f57380e571d97888d53` |
| `spot_shadow_depth.frag.spv` | 3688 | `759df60eba40e1aed705b337611b2d7e1818ffa18511486101fb4ab7413bc6f0` |
| `mesh_point_shadow.frag.spv` | 58680 | `e37fb4f2f44b6d94b60bb779c5db760d8ba02774f14516aad157919deb789863` |

真实独立Player运行使用已有`tools/TestLocalShadowAcceptance.ps1`及`TestLocalLightPlayer.ps1`，
仅对已验证位于workspace/build、带自有许可声明的fixture，将作者Assets/Library临时移为`.offline`；finally均已恢复，没有删除文件。
从包外工作目录启动包内exe，观察15秒、WM_CLOSE正常关闭、退出0，包内全部文件数/哈希未变；没有强杀线程/进程。
证据：`build/sentwin/shadow-final-20261122-player-runtime.log`及样例根`player-smoke-20261122-111025/{stdout.log,stderr.log,player-trace.log}`。
Player启用了真实Khronos Validation，无VUID/Validation Error；加载的是`Player/Data/Assets/Scene/0.scene`与包内Model Artifact。
记录2619渲染帧、12对象，实际Model/Chunk Indexed及既有fallback绘制，2 Chunk驻留；退出时PendingAssetLoads/ModelUploads/TextureUploads均0、Retired=0、ExternalReferences=0。
Warm缓存owner仍可存在，随后原GPU drain清理；不以强制清缓存证明正确。此Debug启动/渲染/Shutdown记录**不是Release性能，也不是用户视觉通过**。
包内exe SHA256=`ccc677994e5918e55533da3a27fffb1a767e01b12309031797fac9f65244a51f`，与本次Player Debug构建一致。

### 性能：同条件实际前测与最终后测

使用10:32的真实优化前日志`shadow-collect-20261122-baseline-release.log`，不是HEAD推测/Collector重放。
该前测发生在方向Mask修复之后、A/B优化之前；原二进制没有另存，保留构建与运行日志，不冒称本轮重新执行了旧二进制。
最终后测`shadow-final-20261122-release-r1.log / -r2.log`在前述Editor/Player/Release构建、29项CTest及Player退出后分别新进程运行；采样期间无并发编译/测试/Player。
其后补充的四项发布测试单独记录，不改变测量代码或场景。
与前测相同Release/O2、详细诊断开、24自有Cube、同一相机/Range/灯数，方向1024/局部512、512×512 RGBA32F、MSAA1、无UI/Present/VSync，
每组40次预热/200个有效样本，资源已就绪，采样新增地图分配=0。
没有锁频/完全隔离后台，计时存在功耗/调度波动；不计算确定提升比例、不外推工业大模型FPS。
本轮Release测量exe SHA256=`39d0bee9428f6153b50e667720e494b061a669c14446e48eaebdd7932dbaf862`。

访问计数和实际重绘分开，前→后，静态命中不假称CPU零工作：

| 配置/动作 | 源枚举轮数/源Mesh访问 | 按灯/面筛选访问 | 后测额外当前依赖访问 | Point重绘面 | 总深度Draw |
| --- | --- | --- | ---: | ---: | ---: |
| Point静止/只动相机 | 6/144 → 1/24 | 144 → 0 | 24 | 0 → 0 | 0 → 0 |
| Point动灯/动Caster | 6/144 → 1/24 | 144 → 144 | 24 | 6 → 6 | 6 → 6 |
| 混合静止/只动相机 | 11/264 → 1/24 | 264 → 120 | 24 | 0 → 0 | 5 → 5 |
| 混合动灯/动Caster | 11/264 → 1/24 | 264 → 264 | 24 | 6 → 6 | 11 → 11 |

混合为方向+4Spot+1Point。单Point组还沿原实现有一次方向clear-only（无Caster Draw），不是额外Point面。
变化帧每次都核对完整六面更新，非冻结灯/减Caster；Scene相机移动不误使Point失效，实际驻留改变仍由当前依赖判定。

CPU收集阶段`ShadowCasterCollect`是prepare/filter实际独占时间；总record还包含材质解析、依赖、投影/命令录制，不能称前者已经解释全部CPU。
下面每格均 **P50/P95 ms，n=200**，GPU列为仅阴影提交Frame包络，不是完整场景GPU帧：

| 配置/动作 | 收集CPU前→后r1 | 总record CPU前→后r1 | 后测独立r2总record | GPU包络前→后r1 |
| --- | --- | --- | --- | --- |
| 无影静止 | N/A→N/A | .0081/.0156 → .0118/.0171 | .0105/.0173 | .0065/.0070 → .0066/.0071 |
| 方向静止 | .0225/.0286 → .0230/.0305 | .0926/.1156 → .0804/.1069 | .0805/.1088 | .0114/.0120 → .0094/.0103 |
| Spot静止 | .0062/.0079 → .0174/.0280 | .0706/.0881 → .0637/.0982 | .0593/.0884 | .0131/.0137 → .0112/.0123 |
| Point静止 | .0197/.0258 → .0141/.0189 | .2241/.2819 → .1406/.1821 | .1405/.1842 | .0060/.0066 → .0047/.0054 |
| Point只动相机 | .0124/.0258 → .0146/.0195 | .1410/.2408 → .1428/.1883 | .1402/.1818 | .0061/.0065 → .0047/.0052 |
| Point动灯 | .0123/.0227 → .0234/.0299 | .1562/.2687 → .1923/.2439 | .1991/.2728 | .0498/.0507 → .0388/.0407 |
| Point动Caster | .0123/.0232 → .0233/.0326 | .1550/.2835 → .1896/.2523 | .1936/.2688 | .0500/.0507 → .0387/.0403 |
| 混合静止 | .0357/.0621 → .0265/.0370 | .3026/.5322 → .2155/.2826 | .2176/.2819 | .0357/.0366 → .0267/.0276 |
| 混合只动相机 | .0464/.0697 → .0286/.0402 | .3652/.6266 → .2265/.3010 | .2141/.2767 | .0358/.0365 → .0269/.0279 |
| 混合动灯 | .0333/.0490 → .0365/.0485 | .2985/.4207 → .2636/.3598 | .2599/.3545 | .0811/.0819 → .0603/.0619 |
| 混合动Caster | .0335/.0679 → .0373/.0512 | .2997/.6223 → .2685/.3915 | .2620/.3399 | .0806/.0814 → .0603/.0617 |

收集计时边界没有把材质/依赖藏进总量：Point静态的`ShadowDrawResolve`前.0467/.0591→后.0178/.0229，
另有PointCompare后.0052/.0070；混合静态Resolve前.0624/.1152→后.0226/.0297。
Point静态的公共候选准备仍计入收集，故不是0ms。Stage的独占分项、总record和全部20组Max/重复进程GPU实例均在JSON行日志；**不相加分位数**。
静态Point GPU Pass未执行，显示N/A，不写0ms。混合动灯后测r1的单个实际Pass P50/P95：方向.009120/.009888，
四Spot分别.005120/.005120、.005120/.005120、.004096/.005120、.005120/.005120，六Point面各.005120/.006144。
不将这些区间与包含它们的GPU包络相加，也不与CPU时间相加；相同Shader/Draw下的GPU计时差异不归因成新增GPU算法收益。

结论边界：源重复枚举和静态Point逐面访问确实减少；混合静态/Point静态本样本总量下降，
但只动相机的Point P50基本不变，单Spot收集项上升，动态Point总record P50高于前测；A/B分步结果还显示B对混合静态无稳定额外收益。
保留这些回退/额外检查成本，不声称所有帧都更快或工业性能问题已解决。

### 资源与仍未执行项

- 4 Spot+1 Point/10局部面，256/512/1024，整个局部资源池当前/候选64MiB，含退休128MiB/32图，按真实requirements准入；只无影回退，不关灯光。
- 方向Opaque vertex-only快速路径、工业FBX保守CullNone、Mask共用原Shader/材质set；局部镜像/双面规则、16 sampler降级均保留。
- 方向/Spot/Point满profile双帧arena合计理论30MiB（各10MiB），不称其为实际总Vk分配；低能力Point不初始化其arena。
  性能夹具D32地图理论14.25MiB含fallback，不当驱动实测；本轮没有采集整卡显存/RSS或环境预计算峰值。
- 候选快照仅在本次命令录制内借用当前Scene，不跨帧保活Component/Model；Point保留有界值依赖和一次当前候选访问，不是O(1)空间索引。
  当前LOD/Chunk驻留限制不变，不同步加载/请求全模型LOD0，无新增逐帧GPU图像/Pipeline/Descriptor分配、读回或全局等待。
- 旧图/Descriptor仍按原Fence/serial退休；资源退休测试与空Scene1000帧、Shader代际及上传中删除继续通过。
- 自动化覆盖的Scene/Game UBO/view身份与Scene scope隔离，不等于桌面Editor所有鼠标操作已验。
  本轮实际Player只运行包内startup Scene；`Empty.scene`仅在Editor工程，不宣称包内运行时多Scene切换已实跑。
- 仍未执行：用户视觉验收、真实最低规格GPU/跨驱动、桌面双view完整交互自动化、工业模型性能、全仓库全部CTest。
  已有基础IBL/局部阴影/透明限制不扩展为GI/透明彩影/Unity完整等价能力。

### 历史 11-22 集中手动验收（不另执行）

只使用这个独立工程，先关闭旧Editor/Player。需要保存/Undo试验时先把测试Scene另存为`ReviewCopy.scene`；不要在生产工程操作。

```powershell
& 'E:/Dev/NexusEngine/build/sentwin/Debug/SenTwinEditor.exe' --project 'E:/Dev/NexusEngine/build/local-shadow-acceptance-20261122-final/Project/LocalLighting.project'
```

1. 在Project打开`Assets/LocalLighting.scene`，等2个导入Chunk/纹理就绪，同时显示Scene/Game；确认12对象、三灯阴影配置和预算状态，未就绪状态应明确。
2. 分别只启用Directional Shadow、Spot Shadow、Point Shadow，其余灯临时设为Inactive：对照同一Mask Card与Imported Plane 0/1孔洞、Opaque Card实心投影、Blend Card不投影。
   再同时启用三灯；切对应Cast Shadows只应改变对应直接光的遮挡，不整体乘暗其他光。Missing策略已自动负测，不需手工破坏包/删贴图。
3. 移动/旋转Spot、移动Point与Caster；改变Mask Cutoff/UV、切双面，并将Mask的X缩放取负，观察孔/阴影一致、镜像不失影。
   沿Point面边界移动，检查明显白缝/翻面；让Caster离开Scene主相机但仍在灯范围，Game中的投影不应因Scene可见性突然消失。
4. 删除/Undo/Redo遮挡物、禁用父级；切`Assets/Empty.scene`再回ReviewCopy，检查无残影/上一Scene图。按需观察一次Profiler：静止Point无重绘面，变动后六面更新；不要要求所有CPU项为0。
5. 关闭Editor，运行下列**原始已发布包**，对照未改动LocalLighting的Game效果并正常关闭；刚才编辑的ReviewCopy不会自动进入既有包，需要另行发布才改变Player。

```powershell
& 'E:/Dev/NexusEngine/build/local-shadow-acceptance-20261122-final/Player/SenTwinPlayer.exe'
```

集中反馈一次：通过/失败、步骤号、灯型/对象、截图或日志。收到反馈前不标“用户视觉通过”或“全部验收完成”；本轮完成后暂停，不继续扩展算法。

CPU后续（2026-11-22）：[候选共享与Point收集前复用](shadow-correctness-cpu-audit.md)已分A/B自动回归/测量。
下文“Point静态仍收集六面”为11-13历史状态；当前静态Point先检查精确依赖，命中跳过六面列表，Spot仍每帧更新。
混合静态B相对A未见稳定额外耗时收益、动态帧有额外检查成本，实测如实保留；人工B仍待反馈，不改记全部验收通过。

方向正确性后续（2026-11-21）：[方向Alpha Mask与驻留Chunk接线](directional-shadow-alpha-mask.md)已完成自动GPU验证。
下文11-13的方向Mask限制与手验步骤3的隔离说明为历史状态，当前无需为该旧缺口关闭方向阴影；人工集中B仍不改记通过。

2026-11-21接续：[阴影正确性与CPU收集审计](shadow-correctness-cpu-audit.md)重新核对当前方向Mask/Chunk缺口及静态Point六面CPU工作，
补按需分项与独立基线；未修复阴影算法，本文旧Release数值不是新测量，也不改变人工B状态。

2026-11-13。**本阶段自动验证完成，集中人工验收B待反馈；不是全部验收通过。**
本轮只补回归、测量、隔离示例/正式发布和文档；未新增阴影算法、GI、Contact Shadows、光追、透明彩影或 Unity 管线等价承诺。
保留用户工作区，不修改用户 Scene、不清 Library、不重导用户资源、不暂存/提交。

## 当前能力与明确边界

- Directional 保留既有阴影；Spot 固定3×3 PCF；Point 固定9方向域tap，逐tap跨面重新选面/投影，非物理软影。
- 默认 Cast Shadows=false；Point/Spot 组件v2读取与旧v1兼容，旧合法数据仍无局部阴影，不迁移UUID或静默改强度。
- 4 Spot + 1 Point，共享地图预算，最大10个局部深度面/Pass。超额按稳定对象ID/种类仲裁，组件identity/Scope/slot generation独立；只关闭阴影，不关闭灯光。
- 每面256/512/1024；当前/候选地图64MiB、含退休128MiB/32图，按真实image requirements准入，不等于完整Renderer显存限额。
- 完整22 sampler profile支持Point；最低16路径保留Spot和无影Point，Inspector说明能力不足。尚无真实低限设备验证，强制fallback测试不是跨设备证明。
- Spot每帧更新选中面；Point精确深度依赖不变时复用完整结果，但**仍每帧收集六面当前驻留Caster并比较**；变化时同帧完整六面才Ready，不拼接旧灯/旧代际的面。
- 仅当前已就绪驻留几何；不为阴影请求全模型/全部LOD0。不支持透明彩影，Blend不投影；Mask共用alpha/UV/cutoff，缺图时对应灯无影。
- 双面、镜像沿原三条深度Pipeline；原方向深度仍没有完整Mask材质过滤，本轮未修改其画面/算法，不能把局部Mask通过推广为方向Mask通过。
- 已测六面边/角通过不等于任意设备/复杂内容绝对无接缝。未实现PCSS/面积光源、局部环境遮挡/GI或完整Unity渲染等价能力。

作者配置、C#/ABI及GPU接口详见[局部阴影接口](local-shadow-interface.md)；历史设计/实现见[方案](local-shadow-plan.md)、[Spot](spot-shadow-implementation.md)、[Point](point-shadow-lighting.md)。

## Debug正确性与生命周期

最终 **37/37相关CTest通过，0失败、0跳过，58.34秒**（包含Managed fixture）。不是全仓库所有测试全绿声明。
`build/sentwin/local-shadow-final-acceptance-ctest.log`保留完整命令、测试名及负向用例输出。

| 验证层 | 本轮覆盖及证据边界 |
| --- | --- |
| 正式GPU混合 | 新LocalShadowAcceptance：无/Spot/Point/混合，256/512/1024，4+1仲裁与10面上限；Directional/Spot/Point同时采样的贡献隔离、双view、Active/顺序/移动；1000空Scene帧 |
| Point正式GPU | 六方向、12边两侧/8角、六壁闭室、近灯/Range外、真实IBL/Emissive隔离、Bias/Strength、颜色/光强不重绘、预算/换槽/Scene拒旧 |
| 几何/Alpha | 原正式GPU：实际Assimp Model完整indexed与分页Chunk、共享实例、当前驻留LOD、Alpha纹理/Mask、Blend排除、双面/镜像；实际Model上传中删除，完成后不复活 |
| 回退/联合渲染 | CPU Collector验证子网格/驻留回退与裁剪；正式材质indexed/instanced/indirect、PBR/IBL/HDR/方向阴影联合像素。缺失/未就绪几何不伪造Caster |
| 作者与脚本 | LocalLightData/Prefab/快照/属性事务：创建/删除/复制/Undo/Redo、父Active、保存加载、旧Scene、Prefab覆盖；真实Native/Managed五字段/旧句柄/Stop/换Scene |
| Play与资源 | 控制器Play/Pause/Step/Stop；SceneAuthoring恢复；Texture上传中Shutdown/drain；资源/Chunk维护基线。不是完整桌面UI自动操作 |
| 发布GPU | 新LocalShadowPlayerPublication用真实构建服务发布，包内Shader分别运行正式PBR/Spot、混合局部阴影及有效Point接收像素 |

实测设备NVIDIA GeForce RTX3060 Laptop，driver raw=2559737856、Vulkan1.4.341。
上述GPU正确性夹具启用Khronos Validation及同步校验，相关Validation错误均0。
GPU进程另有两条既存Steam Overlay/Fossilize layer JSON缺失loader消息，独立计数/保留，不屏蔽、不当作应用Validation成功证据。
混合Directional测试使用受控深度图/矩阵以隔离贡献，原方向生产深度另有回归；不声称一条测试端到端操作了所有Editor按钮。

构建证据（均退出0）：

- `local-shadow-final-debug-build.log`：Editor/Player/ManagedDistribution及本轮主要GPU、发布、Prefab/Play目标Debug。
- `local-shadow-final-regression-build.log`：最终夹具和资源/纹理/Chunk/Authoring回归目标重建。
- `local-shadow-final-release-build.log`及`local-shadow-final-release-rebuild.log`：Release测量目标/生产依赖。

以上日志均在`build/sentwin`；没有将Debug Player日志中的FPS当成Release测量。

## Release性能与资源样本

原始两次测量：`build/sentwin/local-shadow-release-measurement.log`、`local-shadow-release-measurement-repeat.log`。
在构建、CTest及Player smoke全部结束后执行，Release/O2，Validation关闭；同一RTX3060/driver，固定512×512 RGBA32F、MSAA1、无窗口/UI/VSync。
固定透视相机、24个项目自有Cube Caster、同一共享Mesh，7盏直接光（2 Point+5 Spot），方向光固定、此性能夹具不生成方向阴影。
所有局部图固定512。每组40次预热/200次采样，同进程按固定顺序运行；另启进程重复一次，均非OS冷缓存试验。
动态组每次仅将同一Caster移动0/.01世界单位，强制真实Point整组更新；静态组无变化。几何/灯/相机其余相同。
这是小型离屏阴影/接收Pass样本，**不是完整Scene帧、窗口FPS、工业模型性能或跨设备承诺**。

首次样本p50（ms）；CPU“收集重放”是同一生产Collector独立测试探针，不与实际记录CPU相加：

| 组 | 收集重放CPU | 记录CPU（含实际收集） | Spot深度GPU | Point深度GPU | 接收Shader GPU | Spot/Point Draw |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 无局部阴影 | .0003 | .0017 | <.0002 | <.0002 | .0623 | 0/0 |
| 一Spot | .0300 | .0348 | .00582 | 无Pass | .0543 | 1/0 |
| 一Point动态 | .1368 | .1634 | <.0002 | .03043 | .0700 | 0/6 |
| 上限4Spot+1Point动态 | .2161 | .2580 | .02058 | .02970 | .0935 | 4/6 |
| 一Point静态 | .1402 | .1377 | <.0002 | 无Pass | .0685 | 0/0 |
| 上限静态 | .2202 | .2454 | .01958 | 无Pass | .0949 | 4/0 |

Point动态六面不是一次Spot：本样本6个面/6个实例批次Draw；静态0面/0 Draw，不再绘制六面。
第一次动态Point CPU/GPU p95=.2866/.03162ms；上限记录CPU p95=.4491ms。
重复进程的Point动态记录CPU p50=.2030、p95=.3357ms，GPU p50=.03056、p95=.03238ms；
上限CPU p50=.3017、p95=.4753ms，Spot/Point GPU p50=.02061/.02970ms。
CPU受调度/功耗/温度影响可见波动；没有锁频/隔离全部桌面后台应用。不能取单个最好样本或反推FPS。
无影接收GPU两次p50=.0623/.0496ms的进程间差异也保留，不据此声称开Spot令Shader更快。
timestamp间无绘制的几十ns为查询/依赖底噪，不能称为真实深度绘制成本；读回/Fence等待只存在测试夹具，均在所报CPU/GPU区间之外。

资源与维护：

| 组 | 当前地图实际requirements（含256 fallback） | 图数量 | 收集调用/输入Mesh每次 |
| --- | ---: | ---: | ---: |
| 无局部阴影 | 262,144 B / .25MiB | 1 | 0 / 24 |
| 一Spot512 | 1,310,720 B / 1.25MiB | 2 | 1 / 24 |
| 一Point512 | 6,553,600 B / 6.25MiB | 7 | 6 / 24 |
| 4Spot512+1Point512 | 10,747,904 B / 10.25MiB | 11 | 10 / 24 |

所有200次采样内地图新增分配=0、纹理缓存7项/材质Descriptor1项保持稳定，退休字节=0。
图表是实际map requirements；另有两个系统各自65536×80B×2帧实例arena，总理论payload20MiB（即便无局部影仍预建），
两view×3image接收UBO理论payload5664B；**后两者不是测得VkMemoryRequirements或驱动总显存**，不含其他Renderer RT/mesh/descriptor/driver开销。
地图D32理论最大10×1024²×4B=40MiB，另fallback=.25MiB；实际格式/对齐以设备requirements准入，不由该公式替代实际预算。

空Scene前/后实际记录CPU首次p50均.0008ms（p95=.0012/.0016）；重复进程=.0009/.0011ms（p95均.0017）。
清理不是等待固定帧数：逐次使用已经完成的提交serial，断言selected=0、退休图/字节=0、真实uploads idle、0收集/Draw/Point面。
GPU共享Mesh仍保留，fallback仍1张；不以强制销毁缓存制造清理成功。GPU正确性额外连续1000空帧无新增图分配。
此结果仅证明本阴影维护路径恢复基线，不将原空Scene降帧问题标为完全解决。

### 重复扫描审计与剩余风险

确实存在按Spot面/Point面重复执行`collect_spot_shadow_geometry`：每次重建当前Model驻留状态、调用CasterCollector并建立当前对象查找表。
上限每帧10次；Point静态仍6次（这也是本样本静态CPU未归零的来源），不是遍历历史GPU Cache条目。
当前发布Scene为空时不调用Collector，固定5槽及最多32图的退休集合不随过去模型数量增长。
这些重复准备有后续共享候选/精确内容代际优化空间；本轮遵守“不扩展算法”，**未把它改成共享静态缓存，也不宣称已经消除全部不必要Scene扫描**。
工业大场景收集成本、实际所有引擎历史缓存维护仍需专项测量，不能由24Cube样本覆盖。

Pipeline/sampler/receiver buffer仅初始化/原重建安全点创建；地图仅资格/档位变化准入；正常帧更新Descriptor内容，不逐帧分配Descriptor。
Spot按需调试ticket原上限32、原Fence退休；无新增GPU等待/读回，未使用DeviceWaitIdle修复逐帧路径。
固定槽没有无界等待任务队列；分配失败稳定，其他槽继续；退休集合按真实完成serial逐项释放。
稳定ID仲裁不保证所有超预算灯轮流获影（有意避免闪烁），这不同于退休资源无法释放的“饥饿”。

## 真实Player与发布（与像素测试分开）

保留的隔离示例：`build/local-shadow-acceptance-20261113-b/{Project,Player}`。
11对象含Directional阴影、Spot Shadow、Point Shadow、Ground/Cube、镜像Cube、两共享导入Plane、双面Mask/Blend Card。
数学checker/几何资源为项目自有，CC0夹具声明进入包；未复制Unity/Infernux或来源不明资产。
正式构建服务生成包并由只读PlayerSceneSession加载；两个局部灯Cast Shadows=true保留。
另有Editor用`Assets/Empty.scene`；该空Scene未加入Player BuildSettings，不冒称包内多Scene实机切换通过。

- `local-shadow-final-publication.log`：专用示例真实发布/包内Scene加载。
- `local-shadow-final-packaged-gpu.log`：直接使用此包Data/Shaders，混合局部阴影像素/三档分辨率Validation错误0。
- CTest专用发布另生成`build/local-shadow-acceptance-945b5af3`：包内正式PBR/Spot、混合与有效Point接收像素均Validation错误0。
- `local-shadow-final-player-smoke.log`及示例根下`player-smoke-20261113-232213`：真实独立Player，包外工作目录，正常运行12秒、1125渲染帧、Model/Chunk加载完成、PendingTextureUploads=0，WM_CLOSE退出0。
  **Debug/Validation开启，仅生命周期smoke**，不是Release性能或用户视觉通过。stderr无VUID/Validation Error；整包SHA256/文件数不变。
  运行期间仅自建fixture的作者Assets/Library被临时改名为.offline（finally已恢复）；日志实际模型来自包Data/Artifacts/Model/0.model。
  包不依赖作者资源目录、Library或源码Shader；未删除源资产/.meta。工具只允许本仓库build下有自有声明的`local-shadow-acceptance-*`目录。

本轮未运行桌面Editor的全套鼠标操作、项目中途关闭/每个UI按钮的端到端GPU流程、真实低限GPU/跨驱动或工业模型性能。
自动控制器/Native/资源生命周期覆盖不冒充这些人工验证；用户反馈前全部保留待验。

## 历史11-13集中手动验收B（保留记录，不另行执行）

只打开上述隔离副本，不在用户原工程执行批量删除或保存。

```powershell
& 'E:/Dev/NexusEngine/build/sentwin/Debug/SenTwinEditor.exe' --project 'E:/Dev/NexusEngine/build/local-shadow-acceptance-20261113-b/Project/LocalLighting.project'
```

1. 打开`Assets/LocalLighting.scene`，等模型/纹理可用，同时显示Scene/Game。选`Spot Shadow`及`Point Shadow`核对生效、实际分辨率/原因；分别切Cast Shadows，确认只改变对应直接光的遮挡，方向光仍独立。
2. 移动/旋转Spot、移动Point与Cube/Imported Plane，观察地面和物体影子；让Caster离开Scene相机但留在灯范围，Game中不应因此突然失影。沿Point六面边界缓慢移动灯/遮挡物，记录白缝/翻面等异常。
3. 对照`Mirrored Cube`、`Mask Card`、`Blend Card`。先关闭Directional投影隔离其已知Mask限制：Mask孔应透光，Blend按MVP不投影；再恢复方向阴影。调Strength=0/.5/1、Bias=0/.001/.005、Normal Bias=0/.02/.1及256/512/1024，不应残留旧面/黑框/崩溃；一次拖动对应一次Undo/Redo。
4. 在副本中复制到5盏Spot/2盏Point并开阴影：最多4 Spot+1 Point获得影子，其他灯仍照明且显示原因；禁用灯/父级、删除/Undo/Redo后应正确换槽，不采样前灯旧影。若要保存/Prefab试验，请先把主Scene另存为`ReviewCopy.scene`，只在该副本创建Prefab、保存重开并检查配置恢复。
5. Play→Pause→Step→Stop，确认状态切换及Stop恢复作者值；C#真实Mutation已自动覆盖，无需另写脚本。切`Assets/Empty.scene`再返回，不能残留旧影；开始模型加载时切Scene/关闭隔离Project，再打开，检查无旧结果/崩溃。此处人工确认不以“删后120帧”代替真实Pending/退休完成状态。
6. 运行`build/local-shadow-acceptance-20261113-b/Player/SenTwinPlayer.exe`，对照**未改动原始示例**的Game画面并正常关闭；包不会自动包含刚才临时编辑，需要重新发布才更新。最后可关闭Inspector深度调试、关闭Project/Editor，确认退出正常。

只需集中反馈：通过/失败、对应步骤与截图/日志。收到反馈前不标记B或全部验收通过；本轮完成后暂停，不继续扩展阴影算法。

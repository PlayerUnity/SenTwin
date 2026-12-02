# SenTwin 阴影 Caster：同一录制内按索引复用

2026-12-01，接续[阴影 CPU 审计](shadow-caster-audit-20261201.md)。只试验 A：复用同一录制内已有候选和解析结果。不尝试 B 的新增粗筛或 C 的跨帧代际复用。上一轮工业 FBX 的 Point 影响范围覆盖了全部 3,179 个候选；主要 CPU 项是候选准备、几何/材质与逐面列表，不是六矩阵比较。

## 改动边界

- 候选仍来自完整 Scene 发布和当前合法驻留几何，不用相机可见集。按灯/面还走同一 Bounds 有效性和保守视锥谓词，成员、顺序和各面独立性不变。Directional 仍保留拥有完整 Caster 列表的原深度批次接口；本次去掉的是 Spot/Point 对该列表和每面实例集合的不必要复制。
- 以共享候选数组的位置定位本轮解析项。首次实际使用时仍查询当前 Mesh/Model/Chunk、对象材质覆盖和合法纹理绑定；其余使用复用同一项。索引仅在本次命令录制内有效；昂贵的解析记录按实际访问懒创建。没有新增跨帧指针、几何所有权或 GPU 资源。
- 没有绕过 Point 当前依赖检查。其灯投影、成员/Active、Transform、Bounds、几何资源身份/内容/范围、驻留 LOD、Mask/Cutoff/UV/贴图代际、Scene/槽/资源条件和整组六面发布保持不变。接收端颜色/光强/Strength/Bias 仍不进入 Point 深度键；没有把 Spot 的既有逐帧绘制变成静态复用。原 4 Spot + 1 Point、分辨率、LOD 策略、资源退休和无影回退不变。

## 复现与判据

使用同一个 Release 二进制按场景交替执行旧拥有列表/复合键路径与新索引路径；第二次进程反转每对执行顺序。每臂 24 帧预热和 120 帧采样，详细诊断开；固定前一轮的相机、动作幅度、灯光预算、方向 1024 和局部 512、资源就绪条件。Cube 全矩阵；工业样本重点覆盖 Point 和混合的四种动作，并补无影、单方向、单 Spot 的静止/动 Caster。GPU 等待只在测试夹具且不计入 CPU 录制。CPU 判据分别看收集独占分项合计和包含快照析构的总 CPU 录制，不将清单复制的下降当 P95 改善。

```powershell
cmake --build build/sentwin --config Release --target SenTwinEnvironmentSessionValidationTests --parallel 4
$exe = './build/sentwin/Release/SenTwinEnvironmentSessionValidationTests.exe'
$source = 'build/sentwin/resource-acceptance-profiler-release-detail-20261119-r2/assets/dixing1029.fbx'
& $exe --shadow-audit-ab
& $exe --shadow-audit-ab --indexed-first
& $exe --shadow-audit-industrial-ab $source
& $exe --shadow-audit-industrial-ab $source --indexed-first
```

新诊断项 `ShadowOwningCasterCopy` 统计逐面拥有列表的实际复制，`ShadowKeyedResolveLookup` 统计旧路径的解析复合键查询。候选访问、视锥测试、实际材质和驻留首次查询、Point 依赖验证、面、Draw 都继续独立记录。验收要求 Caster/Draw 等价且重资源样本的 P95 在两次顺序中有改善，动态帧不能有可重复的明显退化。此时才选作默认。

## 正确性验证

`ShadowGeometryEquivalence.inl` 对旧列表和新索引路径逐项对照 Caster 的顺序、身份、Bounds、Transform、材质、LOD/索引范围，以及最终实际绘制的资源身份、Alpha 状态与 Descriptor。对照在测试内独立运行，不在生产帧重复收集。

- 混合复用夹具验证静态提前命中、仅相机/接收参数变化、灯和物移动、Active、换材质引用、Mask/Missing、删除最后一项、换槽、切 Scene。检查优化路径未复制局部光 Caster 清单，也未走旧复合键缓存查找。
- 真实 Point 深度夹具扩展为六面都做等价对照，并继续用真实像素验证 12 条边及 8 个角、Mask 同 UUID 纹理换代、Model 对象槽覆盖、分页 Chunk 未就绪/恢复及 LOD 替换；不把“Bounds 一致”当作资源一致。
- 方向 Mask、Spot/Point 混合、相机外 Caster 和 16 sampler 回退继续用原集成回归。只有测试读取 GPU 像素；生产不增加等待或读回。

Debug CTest **8/8 通过，0 跳过，6.63 秒**；可执行的七项真实 Vulkan 测试均为 **Validation errors=0**，每进程另有两条既有 Steam layer Loader 消息。[CTest 日志](../build/sentwin/shadow-indexed-ctest.log)。

`cmake --build build/sentwin --config Debug --target SenTwinEditor --parallel 6` 退出 0，新产物 `build/sentwin/Debug/SenTwinEditor.exe`。[Editor 构建日志](../build/sentwin/shadow-indexed-editor-debug-build.log)、[Release 测量构建](../build/sentwin/shadow-indexed-release-build.log)。没有打开/保存生产 Scene，不做手动视觉确认、不暂存、不提交。

## 同条件结果与默认选择

Release 测量 EXE SHA256：`CC81422BE8B45BF58875ED54193F5C1682B1D0F118DE8C5B8D258423AC6A4A4A`。AMD Ryzen 7 5800H、RTX 3060 Laptop、驱动 raw `2559737856`；离屏 512×512/MSAA1，无 UI、Present、接收 Pass，未锁频。采用前一轮同一隔离 FBX（3,179 个已就绪真实 Chunk）；采样期间不推进 LOD/驻留，不把纯相机位移当作流式性能结果。

工业样本 P95（ms），各格均为 **旧 → 新**，两次分别让旧路径、新路径先跑。收集按原独占阶段逐帧合成；总录制额外含深度命令、协调和快照释放，不含 GPU 等待。

| 配置 | 收集：旧先 | 收集：新先 | 总录制：旧先 | 总录制：新先 |
| --- | ---: | ---: | ---: | ---: |
| Point 静止 | 27.02 → 27.00 | 26.41 → 26.79 | 42.96 → 41.95 | 42.17 → 41.57 |
| Point 仅动相机 | 27.40 → 27.78 | 27.36 → 26.65 | 43.13 → 42.51 | 43.36 → 42.02 |
| Point 动灯 | 32.72 → 31.36 | 32.81 → 29.96 | 52.17 → 51.33 | 55.05 → 49.22 |
| Point 动 Caster | 33.84 → 29.77 | 33.83 → 29.45 | 54.97 → 49.43 | 56.07 → 48.50 |
| 混合静止 | 56.78 → 45.26 | 56.52 → 42.44 | 91.23 → 78.85 | 92.37 → 75.19 |
| 混合仅动相机 | 56.73 → 43.11 | 55.86 → 42.39 | 91.71 → 76.97 | 88.78 → 76.85 |
| 混合动灯 | 65.15 → 51.64 | 63.34 → 44.15 | 106.34 → 90.54 | 100.83 → 81.92 |
| 混合动 Caster | 62.63 → 49.91 | 62.06 → 45.11 | 101.62 → 89.95 | 100.41 → 81.68 |

默认保留索引路径。工业混合四种状态在两种顺序中均改善；动灯、动 Caster 不存在可重复的明显退化。仅静态 Point 的收集 P95 基本持平，仍核对 3,179 项当前依赖，不声称省掉这部分。工业单 Spot 也有小幅改善；单 Directional 和 24 Cube 的微小波动不是启用依据。Cube 混合动灯有一次总 P95 0.386 → 0.409 ms、另一次 0.374 → 0.332 ms，不把它解释为稳定回归或收益。

- 工业混合静止：拥有式 Caster 复制 **15,895 → 3,179**（剩余均为方向接口），解析复合键查询 **19,074 → 0**。面筛选仍访问 15,895 个候选，Point 依赖访问仍 3,179；重绘为方向 1 / Spot 4 / Point 0，**15,895 Draw 不变**。
- 工业混合动灯：拥有式复制 **19,079 → 3,179**，复合键查找 **22,258 → 0**；筛选访问仍 34,969，重绘 1 / 4 / 6，**19,079 Draw 不变**。没有减少投影物。选中后的局部 Draw 数据仍按现行格式交给深度 Pass，本轮未改批次算法。
- 两种执行顺序合计 68 对，除两个新指标外，所有记录的阴影工作计数峰值、每灯型 Draw、Point 复用状态、面数及贴图分配次数均一致。正确性以逐项断言/像素为准，不把同 Draw 数当作同 Caster 集合的证明。
- 额外 CPU 存储为当前候选数的一个索引槽/项（本工业样本约 25 KiB），只在首次解析时分配；解析值只为实际触达的候选创建，限于本次快照寿命。未新增 GPU 分配、动态 LOD 策略或跨帧缓存。

原始日志：[工业旧先](../build/sentwin/shadow-indexed-industrial-ab.log)、[工业新先](../build/sentwin/shadow-indexed-industrial-ba.log)、[Cube 旧先](../build/sentwin/shadow-indexed-cubes-ab.log)、[Cube 新先](../build/sentwin/shadow-indexed-cubes-ba.log)。它们保留各组 P50/P95/Max、计数、各灯/面 GPU Query 与包络。对照用于定位 CPU 收集，不由离屏详细诊断结果外推发行 FPS。

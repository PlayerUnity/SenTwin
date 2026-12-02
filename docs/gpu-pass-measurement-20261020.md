# sx1 GPU Pass 测量（2026-10-20）

## 测量口径

本轮扩展现有 `VulkanRenderer` Frame Timestamp Query Pool，不建立第二套 GPU
统计系统。每个 Frame-In-Flight 槽有固定查询范围；只读取该槽本次实际写入的
Pass。沿用已有 Frame Fence 完成点，读取 availability，不使用 WAIT_BIT、
Queue/Device Idle 或额外 Fence。支持队列 timestampValidBits 回绕。
结果绑定提交时的 Host Frame Id、Context、Loading/Resize 标记，128 份结果后
批量写 Trace；分析器按原始帧对齐，不把延迟结果当作当前 CPU 帧。

- `Frame`：整个 Command Buffer 的 GPU 时间区间，不包含 CPU Frame Fence 等待。
- `SceneModel/GameModel`：包含 Cull 和 Geometry 的父区间，不与子区间相加。
- `SceneCull/GameCull`：结束/恢复 Render Pass、清零、候选准备对应的 GPU 命令，
  包含实际发生的 Occlusion/Compact；空候选不产生这两个 Dispatch 的样本。
- `SceneGeometry/GameGeometry`：模型实际 Draw 区间（含依赖/流水线停顿），不是
  纯 shader ALU 成本。
- `SceneHiZ/GameHiZ`：实际执行的深度金字塔构建；深度写入仍在 Geometry 中，
  没有虚构独立 Depth Prepass。
- 其余：Preview、Shadow、Background（清屏/天空/普通 Mesh）、Grid、选中
  Mask/Composite、RuntimeUI、Presentation（Editor 为 ImGui，Player 为 Present）。

细分边界使用 Bottom-of-pipe Timestamp，可能影响流水线重叠，数值包含依赖气泡。
所有 A/B 必须使用相同计时配置；不能当作 RenderDoc/Nsight 的逐 shader 分析。
GPU 父子区间与各阶段 P50 都不能直接相加得到 Frame P50。未执行为缺失样本，
不是“执行但耗时 0”。没有 GPU 样本的 Runtime UI 不能宣称通过 Runtime UI GPU 验收。

## 独立开关

仅独立测量进程启用 `SENTWIN_PERF_BASELINE=1` 后生效，不保存 Scene 或用户设置。
`tools/MeasureModelBaseline.ps1` 记录开关、相机、EXE SHA256 和硬件，并恢复父进程环境。

- `-NoHiZ`：关闭该测试进程的 Hi-Z 请求，Indexed/LOD 安全回退不关闭。
- `-NoMeshlet`：关闭 Meshlet compute 资源路径，沿用 Indexed 回退；不强制突破
  Draw Guard。如果正常组已全部 Indexed，此对照测到的是空 Cull 路径差异，
  不是证明“Meshlet 算法比 Indexed 慢”。
- `-NoShadow`：禁用阴影视图/主 Pass 阴影 uniform；保留空图清理和必要 Layout
  初始化，避免静态 Descriptor 引用未初始化图像。画质不同，只做成本诊断。
- `-Selection`：只在渲染测试中请求可见 sx1 的全对象轮廓，不改变 EditorSelection、
  Scene、Undo 或业务选择。画面多了轮廓，不作为同质量性能提升对照。
- `-Camera '[x,y,z,yaw,pitch]'`：固定独立相机；近景、远景分开报告。
- `-KeepEmptyCull`：保留优化前的空 Cull 准备，用同一个可执行文件做 A/B。
  它不强制切换 Draw 路径，不绕过 Draw Guard，不增加候选或修改 LOD。

真实 UI 画面检查与日志路径、结果和限制见下方最终记录。自动测试不代替画面检查。

## 当前诊断事实

首轮未选中全景确认模型完整显示。7193 个 Chunk 命令由 1990 次 Indexed MDI
提交，另有 1 次 Grid。现有 Draw Guard 将 Meshlet 批次切换为 Indexed；
Occlusion/Compact 实际 Dispatch 为 0，但仍记录 Cull 清零和 Render Pass 切换。
Hi-Z 在 Renderer 层已执行，不能依据旧的分类日志 `DepthPyramidBuildMs=0`
推断其没有成本；新帧对齐 Timestamp 观测到实际 SceneHiZ 区间。

首轮 NoMeshlet 对照期间发生源节点选中，额外出现 7194 次轮廓 Draw，已通过
`invalid-run.json` 排除，不用于验收收益。分析器也会拒绝非 Selection 实验中
包含 SelectionMask 样本的稳定窗口，避免把选择差异当作优化。

## 唯一生产行为修改：空 Cull 准备门禁

`VulkanModelDrawPass::execute` 复用 Draw Guard 已计算的 Meshlet 批次数。
资源不可用、无批次、无 Meshlet 候选或 Guard 强制所有批次 Indexed 时，
不再结束/恢复 Render Pass、清零 Count/Mask、绑定 Compute 或做空候选循环。
实例数据仍由实际提交路径按原帧槽和 revision 写入。真正有候选时保留原路径；
晚发生的 Range 校验失败仍使用原保守流程，不通过新门禁省掉安全校验。

没有改 LOD 选择、Frustum/Hi-Z 判定、Draw Item 去重、FirstInstance、材质、
分辨率、GPU Range、Fence、资源持有及延迟退休。CPU 侧增加 Executed/Skipped、
实际 Occlusion Candidate/Dispatch 和 Compact Dispatch 低频窗口计数。
本修改只消除已观测的空工作，不承诺解决主要 Geometry GPU 成本或 CPU 帧率。

## 初始定位数据（不是最终 A/B 收益）

固定 Release、关闭 Validation、RT 1280×720、单 Scene View、相机
`[7,750,2100,0,-0.32]`；1920×1030 Editor 窗口，Scene 图像显示约673×378。
AMD Ryzen 7 5800H（8C16T）、RTX 3060 Laptop、驱动32.0.16.1074。
未关闭用户 Chrome/Unity 等后台进程，不能假定独占 GPU；条件文件记录进程。
每进程资源 ready 后125秒，剔除加载/Resize及30秒稳定预热，取一个完整60秒窗口。

| 初始组（Measurement目录后缀） | 样本 | Host P50/P95/Max ms | GPU Frame P50/P95/Max ms |
| --- | ---: | --- | --- |
| 正常 163457 | 1330 | 43.2489 / 54.9936 / 115.4754 | 5.828352 / 12.451616 / 23.924992 |
| NoHiZ 164043 | 1318 | 44.9108 / 49.4372 / 89.2713 | 2.058368 / 4.328160 / 4.979616 |
| NoMeshlet重测 164505 | 1285 | 45.3521 / 52.6206 / 119.5627 | 1.960672 / 3.682112 / 4.706496 |

正常组 GPU P50：Geometry4.701184、Cull0.345088、HiZ0.195584、
Background0.161792、Grid0.079872、Shadow0.033504、Presentation0.268288。
NoMeshlet 组没有 Cull/Occlusion/Compact 样本，实际模型Draw仍1990，
7193条Indexed命令。Cull CPU录制P50由0.2572降到0.0002ms。

**不能把GPU5.828→1.961ms整体归因于关Meshlet**：Shadow/Background/Grid等
未修改的区间也明显变化，存在跨组GPU状态/并发负载波动。NoHiZ同样不能声称
节省3.77ms；初始正常组实际HiZ区间只有约0.196ms。最终以同EXE的
KeepEmptyCull对照为主，且必须报告波动与没有整帧收益的可能。

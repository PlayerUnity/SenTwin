# SenTwin 局部实时照明最终回归

2026-10-29。接续 [聚光/编辑入口](spot-lighting-implementation.md) 与
[C# Runtime 接线](local-lighting-script.md)。本轮补回归、测量和交付记录，并消除源预算内的多余堆维护；
未重写方向阴影、材质或模型调度。工作区原有修改保留，不暂存、不提交。
用户尚未提供集中验收 A/B 结果，不能声称人工视觉验收通过。

## 当前功能与边界

- 方向光及其既有实时阴影保留；Point/Spot 提供无阴影实时直接照明。
- Color 为线性 RGB [0,1]；Intensity [0,10000] 为非物理相对强度；
  Range [0.001,100000] 为世界单位，不随 Transform Scale 改变。
- Spot 从已发布完整世界矩阵的局部 -Z 轴归一化得到方向；
  Inner/Outer 是度/全锥角，0≤Inner≤Outer，0.1≤Outer≤175；相等为硬边。
  父链/非均匀/镜像采用既有变换轴（负 Z 可翻转方向），非法或奇异变换不贡献光。
- 距离窗 `(max(1-(d/range)^4,0))^2/(1+d*d)` 在 Range 外归零；
  零距离不伪造方向。Spot 用预计算余弦和 cubic smoothstep，不逐片元 acos。
- 每视图有效源选择上限 1024、候选 256、Point+Spot 合计上传 32；
  发布数组仍包含全部组件，源选择需要扫描该数组，**不是任意灯数 O(1)**。
  超源限取稳定 `(GameObjectId,kind)`；候选按量化亮度/距离分数、稳定 key 排序，
  最终上传按 key 排序。容器重排不会随机换灯；相机跨分数档时仍可能换灯，尚无滞回。
- 支持现有 mesh 材质的 base color、metallic/roughness 简化高光、normal/AO/emissive、
  alpha mask/blend 和双面分支；不是 GGX/完整 PBR，也不是已验证的物理单位。
  原环境项固定为 baseColor×0.18×AO；LDR 饱和及既有最终色彩路径不在本轮修改。
- 编辑、唯一属性事务/Undo、Scene/Prefab、C# ABI8、原 Runtime Mutation 与 Player 路径已接入。
  Runtime 修改不写回作者文件/Undo，Pause 无 Update、Step 一步、Stop 恢复作者数据。
- Grid、Sky、选择描边及 Runtime UI/World Space Canvas 不读局部光项；
  当前没有可宣称已验证的通用 Unlit 材质开关，不新增假开关。

尚不支持 Point/Spot 阴影、烘焙/Mixed/GI、IES/Cookie、体积光、面光源、
未经验证的物理灯具单位或完整 Unity 渲染能力。无阴影局部光照到遮挡物后方是预期限制。

## 实际绘制链审计

以当前函数而非历史行号定位：

1. `Scene::extract_render_data` 发布值数组；局部属性走 LocalLighting patch，
   不调用模型导入、GPU Cache 或 RenderProxy 重建。静态提取返回原缓存。
2. `VulkanRenderer::update_camera_uniform_buffers` 分别从 Scene 相机和实际 Game 相机
   构建 LocalLightView；Player 使用 Game 槽。相机失效发布零灯，不借上一视图矩阵。
3. `create_camera_descriptor_sets` 为原 set0 binding3 绑定对应 view×acquired-image Buffer。
   `draw_frame` 已等待当前 fence 与 acquired image 的 images_in_flight fence，之后才更新。
4. `record_scene_objects_pass` 普通 MeshRenderer 绑定 graphics_pipeline 与该 camera set；
   同一个 descriptor 和 opaque/double-sided/blend pipeline 传入 `VulkanModelDrawPass::execute`。
5. ModelDrawPass 的 Chunk/已选 LOD、indexed MDI、instanced、meshlet/回退、legacy submesh
   共享上述 mesh pipeline；材质切换只换 set1。Cull 恢复 render pass 后重新绑定原 set0。
   没有按灯重绘场景，也没有把灯数组放入每物体 PushConstant。
6. `mesh.frag` 仅局部直接光循环 `min(count,32)`；原 ambient/emissive 只计算一次，
   原方向阴影只影响方向项，不乘局部项。
7. `VulkanLocalLightSystem` 初始化时创建 2×imageCount 个持久 coherent 映射 UBO；
   每块 2064 字节（3 image 时总载荷 12384 字节，不含驱动分配开销）。
   upload 比较字节后 memcpy，不分配 Descriptor/Buffer、读盘、读回或增加全局等待。
   清理/交换链替换沿用原 fence/生命周期，不将既有 Shutdown/Resize 等待误报为逐灯等待。

静态灯的 builder cache 和同槽 unchanged upload 均有运行断言。
相机改变只重选当前视图灯，不触发模型重建；局部配置通知也不推进方向阴影或 mesh generation。
并非对整个引擎作“每帧零分配”承诺：选灯失效时复制稳定字符串等仍可分配 CPU 内存。

## 本轮测试与测量入口

新增/扩展范围：

- `src/scene/LocalLightViewBuilder.cpp`：在有效源数真正超过1024时才建截断堆，
  预算内直接收集指针，后续裁剪/评分/稳定排序不变；未修改源选择或候选/上传预算。
  新增1024源正反顺序与1025源截断结果逐字节对照。

- `tests/rhi/PointLightValidationTests.cpp`：33 灯超预算实际像素及重排后确定性；
  `--shader-root` 可直接验证包内正式 Shader；`--benchmark` 提供独立 GPU timestamp/上传计时。
- `tests/scene/LocalLightDataTests.cpp`、`PrefabDataTests.cpp`：
  `--local-lights-performance` 固定 Scene、相机、16 个 Cube 与 32 个 Point/Spot 组件，
  以强度切换 0/1/8/32 个贡献者，分开报告完整提取、静态缓存与选灯成本。
- `tests/build/PlayerBuildServiceTests.cpp`：`--local-lights <workspace> <new-root>`
  使用正式 BuildService、真实运行文件、共享 `Neutral.mat` 和 Scene，
  留下可编辑项目及独立包，不覆盖已有输出。
- `tests/build/RunLocalLightPublication.cmake`：Debug CTest发布并执行包内Shader；
  `tools/TestLocalLightPlayer.ps1`：另行显式运行的独立进程启停及包内文件哈希检查。
- CMake：只增加测试配置标签与测试夹具运行时路径，不改变生产依赖/调度策略。

GPU 正确性夹具运行正式 mesh.vert/mesh.frag，验证手工 Mesh 与生产 Assimp 导入生成的
2 个 Chunk 的 indexed/instanced/indirect 像素；覆盖距离、锥缘、相等角、宽角、非法/零距、
Point/Spot 混合、方向阴影独立、多视图×image 隔离、删除/新 Scope 清空、静态不重复上传。
它不等于在夹具内运行整个 VulkanModelDrawPass 流式调度；实际各绘制分支共享绑定还由上述源码审计佐证。

Release 测量只使用 Release 原生目标及关闭 Validation 的 benchmark 模式，不能和 Debug FPS 混用。
GPU 夹具固定 512×512 RGBA32F、MSAA1、同一个导入平面/两 Chunk、共享材质、固定相机，
灯数为 0/1/8/32（奇数索引 Spot，其余 Point）。20 次预热、100 个 GPU 样本；CPU 每项 200 个样本。
GPU timestamp 覆盖 render pass/clear/geometry，排除后续像素读回、CPU 录制和 fence wait。
测试为获取结果使用同步 fence/readback，**只在测试，不进入生产帧**。
changed upload 强制改未被 Shader 读取的 header.y，测 2064 字节 memcpy，包含零灯固定大小块；
不是零灯稳定帧也会上传。unchanged 单独测比较/跳过。
Scene 强制提取包含全部场景快照，不冒充独立 local-light collect 时间；正常静态/相机移动使用缓存。
这些是有边界的微基准，不是工业场景全帧、完整 Player GPU 成本或性能收益承诺。

可复跑：

```powershell
& E:/Dev/NexusEngine/build/sentwin/Release/SenTwinPrefabDataTests.exe --local-lights-performance
& E:/Dev/NexusEngine/build/sentwin/Release/SenTwinPointLightValidationTests.exe --benchmark
& E:/Dev/NexusEngine/build/sentwin/Release/SenTwinLocalLightViewBuilderTests.exe
```

## 集中手动验收 B（待执行）

使用本轮 Debug 程序，不从 Hub 启动旧安装版。不覆盖工作项目。
发布夹具创建的项目/包路径及最终自动结果见本页接续验证记录。

1. 打开测试项目的 `LocalLighting.scene`。已有 Plane `(0,-0.5,0)` / Scale `(12,1,12)`、
   Cube、Camera `(0,3,8)` / X旋转 -15°、低强度方向光0.05、
   共享 `Neutral.mat`（灰0.25、Roughness0.7）、红 Point `(-2,2,1)` / Intensity6 / Range7，蓝 Spot `(2,3,2)` / X=-60° /
   Intensity12 / Range8 / Inner25° / Outer50°。
   没有环境强度控件；不关闭/改写全局环境或色彩系统。
2. 导入并放置一个常用模型到 `(2,0,0)` 附近，按实际尺寸调整；保留原材质，
   再复制一个共享材质实例作对照。Cube 历史顶点色仍会参与着色，判断纯光色优先看 Plane/中性模型。
   若饱和，降低测试灯强度，不改全局曝光；观察普通 Mesh 与导入模型都受光。
3. 将两灯 Intensity 设0，再逐个恢复，再 Duplicate 到8及33盏（两类合计）。
   移动相机后静置，不能按随机容器次序闪光；超过32时允许有文档化预算淘汰。
   调试器查看 `VulkanRenderer::local_light_statistics(0/1)` 的 uploaded/dropped/selected_ids，
   不以“所有33盏都必须同时贡献”为预期。
4. 移动灯/相机，旋转 Spot，建立父对象后移动/旋转/非均匀缩放/镜像；Range不随Scale放大。
   Inner=Outer应为硬边，Outer175°应有限。零缩放应不贡献而不是保留旧位置或爆亮。
   恢复到默认测试角度后检查内锥、半影、外锥与背向。
5. 连续拖动 Range/Intensity/角度，松手一次 Undo/Redo；再检查
   Active、Add/Remove、Duplicate、Reparent、Delete/Undo；保存、重开 Scene，
   将灯做 Prefab 后实例化并保存重开。切换 Scene/Project 不残留旧灯。
6. Scene/Game 双视图使用不同相机同时观察；进入Play，在灯上挂载
   [示例](../examples/LocalLighting/README.md) 的 PointLightMotion / SpotLightPulse。
   Play变化、Pause停止、Step一次、Stop恢复；重复Play/Stop、切Scene与关闭编辑器。
   重新编译项目脚本以匹配 ABI8，不混用旧程序集。
7. 用当前 Build Settings 正式生成一个**新目录**的 Player，离开编辑器后启动包内
   `SenTwinPlayer.exe`；检查模型/两种灯/材质、原方向阴影和脚本运行。
   关闭后再启动，确认包内 Scene/配置没有被运行期写回。首次生成的静态验证包没有挂脚本，
   不把该包窗口启动当作脚本运动或完整工业模型验收。
8. 检查 Console/Player日志及 Validation。方向光原阴影应保留，
   **Point/Spot 本轮不投阴影，物体后方仍可受局部光照亮**。
   提供 Scene、模型、灯数/配置、Scene或Game/Player、截图/视频和异常步骤。

到此暂停，等待反馈，再决定是否进入局部光阴影阶段。

## 最终自动验证记录

最终 **45/45 Debug CTest通过，69.77秒，0跳过**；另 **3/3 Release CTest通过，0.67秒**
（LocalLightData / LocalLightViewBuilder / PointLightValidation）。
Debug包含Managed setup fixture、真实CLR Native/Managed灯桥、队列/no-change/旧身份拒绝、
Player托管生命周期/文件只读、Scene/Project隔离、Play/Pause/Step/Stop、命令/Prefab/保存恢复、
Reparent/变换/Active、Scene/Game独立裁剪、实际Shader像素、原方向阴影与UI/World UI回归，
以及InstanceBuffer/IndexedCommand/Selection等相关不变行为。
各测试所覆盖的机制不是对所有工业模型/贴图组合或每一个GUI流程的人工验收。

构建通过：SenTwinEditor Debug、SenTwinPlayer Debug、SenTwinManaged/ManagedDistribution Debug、
EditorHeaderChecks与相关测试目标；Release构建本轮三项测量所需目标
SenTwinPrefabDataTests、SenTwinPointLightValidationTests、SenTwinLocalLightViewBuilderTests。
使用VS2022 x64、缓存配套VS CMake 3.31.6-msvc6、build/sentwin、并行6，未清缓存。
Release测试沿用原 `/UNDEBUG` 策略，出现既有D9025提示；编译优化仍为MaxSpeed，
性能夹具明确关闭Validation，不以NDEBUG猜配置。未宣称完整Editor/Player Release构建/性能验收。

真实GPU：NVIDIA GeForce RTX 3060 Laptop GPU，驱动32.0.16.1074；CPU AMD Ryzen 7 5800H（8C16T）。
Debug/Release正确性夹具启用Khronos同步Validation，生产Point/Spot Shader及包内Shader像素均执行，
**Validation错误0**；两项UI Vulkan回归同样为0。两条既有SteamOverlay/Fossilize JSON缺失
单独记为loader环境消息，不关闭Validation或把跳过算通过。

正式BuildService交付并保留：

- 编辑器项目：`E:/Dev/NexusEngine/build/ll-4c699662/Project/LocalLighting.project`。
- Scene：该项目 `assets/LocalLighting.scene`；共享材质 `assets/Neutral.mat`。
- 独立包：`E:/Dev/NexusEngine/build/ll-4c699662/Player/SenTwinPlayer.exe`。
- 发布证据：同根 `publication-result.txt`、`published-shader-validation.txt`。

包内mesh.frag.spv与正式Shader源构建产物SHA256相同：
`301ACC49430C6F3CB2F0BC375A81CB352FA981C1562FAB69AC79FA0909F307C7`。
包内ScriptCore与正式ManagedDistribution的SHA256相同：
`236417306B6B0A8CE30DD57E1B4AFA8E4397EC679AE30A77D1D3C21B02ACA1F3`，API/ABI保持8。

最后对这个新包实际启动独立Vulkan窗口，观察12秒后发送正常窗口关闭，**exit0，包内所有文件SHA256不变**。
日志见同根 `player-smoke-20261029-115644`。Player确实进入独立SceneRenderer，
不是只跑SceneSession；它启用了Debug Validation，stderr无VUID/Validation Error，正常完成GPU清理。
这是启停/资源/文件隔离smoke，不是人工观感、脚本运动或独立Player性能验收。
测试没有强杀进程；原Windows Known LocalAppData下该新项目UUID的日志/用户数据保留，未删用户数据。

精确启动命令（选择其中一个，勿同时测性能）：

```powershell
& E:/Dev/NexusEngine/build/sentwin/Debug/SenTwinEditor.exe --project E:/Dev/NexusEngine/build/ll-4c699662/Project/LocalLighting.project
& E:/Dev/NexusEngine/build/ll-4c699662/Player/SenTwinPlayer.exe
```

## Release实际性能记录

每项三次独立运行；下表为三个运行各自P50/P95的最小–最大范围，**不是把三个P50合成一个分位数**。
所有数值为毫秒，测量时无cl/链接/其它测试或Editor/Player运行；MSBuild nodeReuse工作进程为空闲。
没有清空系统后台负载或固定GPU时钟，不声称实验室独占。无Debug/Release FPS比较。

固定GPU夹具（同一导入平面、相机、材质、RT；仅灯数变化）：

| 灯数 | CPU裁剪/打包 P50 / P95 | GPU render pass P50 / P95 |
| --- | --- | --- |
| 0 | 0.0008–0.0011 / 0.0009–0.0015 | 0.021856–0.029408 / 0.022912–0.030432 |
| 1 | 0.0011–0.0020 / 0.0014–0.0026 | 0.023648–0.030016 / 0.025600–0.030784 |
| 8 | 0.0029–0.0041 / 0.0030–0.0050 | 0.041536–0.042048 / 0.042464–0.056128 |
| 32 | 0.0083–0.0115 / 0.0103–0.0140 | 0.109536–0.109664 / 0.110560–0.111104 |

各灯数组下2064字节changed upload调用CPU P50均约0.0001ms，P95范围0.0001–0.0008ms；
unchanged调用P50为0–0.0001ms、P95约0.0001ms。这里包含比较/CPU历史副本维护及映射内存写，
不是GPU传输命令或PCIe端到端时间；接近计时粒度，0表示低于可分辨范围，**不等于零成本**。

另一个固定Scene夹具（同一16 Cube+32灯组件，只有贡献强度开关变化），全部源收集并在完整Scene提取中计时：

| 贡献灯数 | 强制完整Scene提取 P50 / P95 | 已发布数组裁剪/打包 P50 / P95 |
| --- | --- | --- |
| 0 | 0.0285–0.0293 / 0.0289–0.0309 | 0.0010 / 0.0010–0.0011 |
| 1 | 0.0280–0.0286 / 0.0293–0.0312 | 0.0012 / 0.0013–0.0014 |
| 8 | 0.0280–0.0287 / 0.0301–0.0308 | 0.0028–0.0029 / 0.0030–0.0031 |
| 32 | 0.0286–0.0293 / 0.0290–0.0326 | 0.0083 / 0.0084–0.0087 |

该Scene静态extract P50低于0.0001ms分辨率；静态选灯cache hit约0.0001ms，P95也约0.0001ms。
完整Scene提取含几何列表/光源收集，不把它冒充纯灯收集；两类夹具不相加成某个真实Player帧时。
未单独隔离光源收集内部子区间、未测完整工业场景Scene/Game双视图GPU帧、透明overdraw最坏情况，均为未测。

### 有证据支持的小范围优化及仍未达标项

旧代码对每个有效源执行push_heap，即使没有超过1024源也维护稳定ID截断堆。
本轮只把建堆推迟到首次真正溢出；源上限、量化评分、候选/上传数及最终稳定排序未改。
1024源正反顺序与1025源输出逐字节测试通过；所有原预算边界及超预算像素继续通过。

相同Release 1024源CPU夹具（10预热+200样本，每次强制generation变化）：

- 修改前，三次P50：0.3393 / 0.3380 / 0.3398；P95：0.3621 / 0.3487 / 0.4270。
- 修改后，三次P50：0.2562 / 0.2559 / 0.2560；P95：0.2771 / 0.2654 / 0.2619。

仅此夹具的CPU选灯成本下降，**未证明完整帧率收益或GPU加速**；Shader未改。
方案建议的≤0.25ms/view目标仍未达到，不能写“性能全面验收通过”。
后续若真实场景出现该瓶颈，再针对测量决定优化，不在此升级Clustered或更改模型调度。

Release最终测量二进制SHA256：

- LocalLightViewBuilderTests：`AEBFA4E1321BD31CED840B80287AF3DF8CAFF584C23556226700535C6E48390F`。
- PointLightValidationTests：`A8A6B514FDB5AA5AC06AFC5006D6B514A54C21247D676AF8B28AD1931F0A6421`。
- PrefabDataTests：`42CD23C2134F09D51C5F3B22AF05D8B37182733134161A46309E3B8B063CD393`。

## 日志、失败记录与未完成验收

本轮build目录保留（下列组合写法仅缩短列表，实际各文件独立存在）：

- `local-light-final-debug-build-20261029.log`、`local-light-final-completion-build-20261029.log`：Editor/Player/托管/测量夹具及补构建。
- `local-light-final-bounded-source-debug-20261029.log`、`local-light-final-package-refresh-20261029.log`：最后源码和正式材质夹具构建。
- `local-light-final-release-build-20261029.log`、`local-light-final-release-completion-20261029.log`、
  `local-light-final-bounded-source-release-20261029.log`：Release目标构建及最后源码刷新。
- **`local-light-final-delivery-ctest-20261029.log`**：最终45/45；
  `local-light-final-release-ctest-20261029.log`：最终3/3。
- `local-light-final-delivery-{cpu,gpu,budget}-20261029-{1,2,3}.log`（花括号各取一项展开）：最终三轮测量。
- `local-light-final-measured-*-20261029-*.log`：源堆优化前的三轮基线。
- `local-light-final-delivery-player-20261029.log`：最后独立Player启动/关闭结果。

中间未成功情况没有抹掉：首次44项回归中2项因未构建Not Run，补构建后最终45项全通过；
发布夹具首次缺Hub根，补齐正式服务参数；benchmark首次关闭Validation却仍请求该层扩展，
改成不请求VK_EXT_validation_features后重跑成功。错误来源是新增测试夹具，不修改生产窗口或Validation策略。
历史Inspector/Scene负向测试的受控错误与两条loader环境消息不等于本轮Vulkan Validation失败。

仍需人工B：真实导入工业模型的流式/LOD/实际Meshlet运行分支观感、多种真实贴图与透明/双面资产、
完整GUI编辑工作流、多视图及项目切换/长期运行。源码共享绑定审计及独立小平面像素不是这些项目的实跑替代品。
其它已知边界包括LDR饱和、32灯预算边界换灯、无局部阴影，以及
[原Host连续失败初始化限制](local-lighting-script.md)。不得将未验证项写成完成。

# SenTwin 点光阴影正式照明接入

2026-11-22 CPU接续：[候选共享与收集前复用](shadow-correctness-cpu-audit.md)已在原精确六面依赖比较之前加入当前值影响范围核对。
静态命中不再先生成六面列表；下文逐面比较描述保留为未命中时的后备精确检查，Shader/完整六面发布契约不变。

后续交付：本日已补[聚光/点光完整回归、Release测量及真实Player运行](local-shadow-final-acceptance.md)，人工验收B仍待反馈。
以下保留本接入批的原证据与未执行边界，不能用其历史“未运行Player”覆盖后续实测。

2026-11-13。接续[六面生成](point-shadow-generation.md)，本轮接通正式 Mesh/Model 材质、Inspector 和既有 C# 配置路径。
不改变主场景材质/PBR、LOD/Chunk Demand 或 Mesh Cache 策略，不把本轮结果当成原空 Scene FPS 问题已解决。
用户仅反馈聚光“能看到影子”；其余集中视觉验收仍未确认。本阶段不单独要求手验，最终发布阶段统一验收。

## 正式接收与过滤契约

- `mesh_point_shadow.frag` 仅开启共享 `material_surface.glsl` 中的 Point 接收分支，GGX/Spot/方向光/IBL/Emissive 的求值仍共享原实现。
- `ray = receiverPosition - lightPosition`；Normal Bias 先沿世界法线偏移接收点，再计算查询方向。接收点在球形 Range 外、灯中心、投影 near 内或无有效槽时 visibility=1。
- 六张 2D 图的面序、Up、RH ZO、Y 翻转与生成契约一致。保存的是透视投影深度，**不是径向距离/Range**。
- 固定 9 tap：以查询方向构造 Frisvad 正交基，角域步长 `2/resolution`，逐 tap 归一化、重新选主轴面、计算 UV 与比较深度。
  不在同一面的二维 UV 上机械偏移/clamp 伪装跨面过滤；精确面边缘仅 clamp 浮点舍入对应的 texel。
- 每 tap 令 `axis = receiverRadius * max(abs(tapDirection))`，比较
  `far/(far-near) * (1-near/axis) - depthBias <= storedDepth`。
  Depth Bias 仍是无量纲 ZO 接收深度偏移 `[0,.05]`；Normal Bias 是世界单位 `[0,1]`，不是同一偏移。
- `visibility = mix(1, mean9Comparisons, strength)`，Strength `[0,1]`。分辨率决定角足迹，未实现物理软阴影/光源面积。
- 只乘当前对应 Point 的直接光贡献，不乘其他灯、方向阴影、间接光或 Emissive。Shader 再核对当前 view 的灯索引与 position/Range。

## 设备能力与有界资源

完整 profile 是材质 6 + 方向 2 + 环境 4 + Spot 4 + Point 6 = **22 fragment sampler**。
创建 layout/pipeline 前同时检查 per-stage/set sampler、sampled-image、UBO 和 stage-resource 限制，不依赖 descriptor indexing。
能力不足使用原 16 sampler Shader/layout：四 Spot 保持原行为，Point 仍照明但不生成/分配六面和 Point arena，Inspector 显示原因。
强制 fallback 回归可验证旧 Shader 路径，但不是实际低限设备的覆盖证明。

Renderer 拥有原局部池：最多四 Spot + 一个 Point；256/512/1024 档、稳定 ID/组件 identity 仲裁。
当前/候选地图 64 MiB、含退休 128 MiB、32 图硬限，按真实 image memory requirements 准入；Point 必须完整六面才替换。
六面更新最多 6 Pass，与 Spot 合计最多 10 Pass，不按“一 Point = 一 Spot”计成本。
Scene/Game 共用同一发布 Scene 的灯视角深度图，但 receiver UBO/Descriptor 是每 view/image 独立；Player 使用相同 Renderer/Shader。
无预算/能力不足/分配失败只关闭对应阴影，不关闭点光。没有新增同步 GPU 读回或逐帧 DeviceWaitIdle。

## 深度失效与生命周期

Point 不是每次 Scene/灯光 broad revision 都重绘：每面比较精确值依赖，不仅凭地址或 GPU handle 判断有效。

| 依赖 | 深度行为 |
| --- | --- |
| 灯世界位置、Range、分辨率/资源替换、slot owner、Scene scope/lifetime | 失效；完整六面更新或安全无阴影 |
| 实际 Caster 集合、世界矩阵、稳定几何 identity/content version、buffer/range、当前驻留 LOD | 失效 |
| Mask opacity/cutoff、BaseColor alpha 贴图 UUID/驻留 generation、对应 UV set/transform、双面 | 失效 |
| 普通颜色/光强、Strength、Depth/Normal Bias、Opaque RGB/roughness/emission | 不重绘，receiver 配置即时更新 |
| 无变化/无 Caster | 复用原完整结果或空图；实际记录面数/Draw 为 0 |

Cast Shadows=true 时光强/Strength=0不释放再重建六面；Cast Shadows=false、禁用或删除退出资格。
复用仍每帧收集当前六面合法驻留 Caster 并精确比较，**不是 CPU 零扫描的静态阴影缓存**；Spot 保持原逐帧更新策略。
缓存只存值，不持有 Mesh/Asset/Component 强引用；几何 incarnation、内容版本和纹理自身 generation 参与验证。
重绘前废弃旧缓存，全部六面成功后才 mask63 Ready；未就绪/Alpha 缺图/容量不足不发布半组。
旧 token 含 pool incarnation、scope/lifetime、slot generation/content generation；切 Scene、槽交换、删除/恢复不能发布到新身份。
已提交资源按原 Fence/serial 退休，不同步销毁在途图像。Shutdown 在既有 drain 顺序后释放 UBO、sampler、arena 和地图。

## Inspector、保存与 C#

复用原五字段、Property Registry、单次连续编辑事务、命令历史、Scene/快照/Prefab；没有新增 GPU 状态持久化。
Inspector 只读显示真实状态、预算/能力/失败原因、实际分辨率、near/far、本帧更新面数/Draw 与深度复用。
用户文案进入既有本地化；无无效 Softness 控件。
C# 继续通过已有 ABI8 的五字段 opcode 和 Runtime Mutation，Native/Managed 共用校验，没有新 ABI 布局。
Runtime 编辑只作用运行场景，不写编辑 Scene/Undo；删除、Stop、Scene 切换后旧句柄由原 scope/epoch 验证拒绝。

## 自动验证与证据

本轮最终 **28/28 CTest 通过，0 失败、0 跳过，总计 41.81 秒**（含 Managed fixture）。
SenTwinEditor、SenTwinPlayer、SenTwinManagedDistribution 和相关测试目标 Debug 构建成功，Shader 编译成功；测试夹具修正后另行重建并运行最终整组。

- 构建日志：`build/sentwin/point-shadow-integration-debug-build.log`。
- CTest 日志：`build/sentwin/point-shadow-integration-ctest.log`。
- 夹具最终重建日志：`build/sentwin/point-shadow-integration-test-rebuild.log`。
- 正式像素：六方向、12 边两侧/8 三面角、六壁封闭空间、多个 Caster/局部光、方向光/真实浮点 IBL/Emissive 隔离、near/Range、Bias/Strength、Scene/Game 身份。
- 深度/生命周期：真实 Assimp Model indexed/分页 Chunk/共享实例、上传中删除不复活、Mask 贴图/Blend/镜像/双面、移动/Range、整组失败、预算交换/Scene scope。
- 原 CPU/Native/Managed 测试负责真实命令 Undo/Redo、快照/Prefab、脚本旧句柄/Stop/Scene 切换；GPU 发布数据清除/恢复不冒充完整 Editor UI 操作。
- 专项开发中 receiver fixture 曾误把 `camera_position.w=1`（正交视线）当成透视位置标志，造成无直接光；已修测试为 w=0，未修改 BRDF 或放宽阈值。
- 补充真实 IBL 用例时，夹具临时修改光强未递增内容代际，选灯缓存合法复用旧值；已按正式发布契约递增代际，保留首次失败日志 `point-shadow-integration-gpu-ctest.log`，不以修改正式算法或降低阈值绕过。

实测设备 NVIDIA GeForce RTX 3060 Laptop GPU，64×64 离屏正式 Shader/浮点像素夹具，启用 Vulkan Validation/同步校验。
Point 六方向相同样本线性红通道：无遮挡约 `0.159520`，遮挡 `0.034560`（保留间接项）。
Point 正式接收、六面生成、强制 fallback、完整 PBR/IBL/Spot 回归均为 Validation errors=0。
每个 GPU 进程另有两条既存 Steam Overlay/Fossilize layer JSON 缺失 loader 消息，单独计数，未屏蔽或混入 Validation 成功。
实际地图 requirements 样本：Point512 六面 + Spot1024 + fallback256 = 10,747,904 B；
Point1024 替换含旧图退休时 35,913,728 B/14 图。这不是全 Renderer 显存或性能成本承诺。

隔离发布夹具 `build/ll-7401354d` 完成资产/依赖/Shader 发布及包内正式 Shader 像素回归，Validation errors=0。
包内包含 `mesh_point_shadow.frag.spv`（58,680 B）和原共用 Spot 深度 vertex/fragment Shader。
发布 GPU 回归运行完整正式 Shader/PBR/Spot 路径；Point 有效六面接收像素由专用 `--point-lighting` 测试验证，
不把包内 Point 零状态回归冒称桌面 Player 点光场景视觉通过。

## 限制与待验证

仅一个全局选中 Point 阴影；只有当前合法就绪的驻留几何，不强制所有 Chunk/LOD0；Blend 不投影透明彩影。
Mask 缺图时整组安全无阴影。原方向深度材质过滤限制仍见局部阴影方案，不因本轮联合回归被抹去。
固定 9 tap 在已测边角没有白缝，不保证任意内容/设备无全部纹理接缝，也不是物理软阴影。
未执行本轮独立桌面 Player 点光场景运行/集中视觉验收、工业大模型性能、Release 成本、跨 GPU 厂商/实际低限硬件验证。
发布清单/包内 Shader 回归与最终用户视觉验收分开记录；本轮不要求用户逐步反复测试。

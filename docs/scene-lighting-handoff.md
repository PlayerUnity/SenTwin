# SenTwin 主场景与光照、阴影的交接

本轮收敛现有接线，不改变阴影 Shader、Caster/LOD 策略、预算或资源所有权。接续 [Renderer 审计](renderer-pass-resource-boundary.md) 和 [局部阴影交付](local-shadow-final-acceptance.md)。

## 录制与消费

1. 宿主等本帧槽和取得的 image 的既有 Fence。Editor 先走原 Runtime Tick、Inspector/Scene 操作；独立 SenTwinPlayer 仍由宿主在 Renderer 外 Tick。命令录制取一次最终、已绑定可用几何的 `SceneRenderData`，阴影和主场景同步借用这同一份发布。不再先上传旧接收数据，再仅凭局部光代际决定是否补刷；只改 Game 相机或 Directional 也会用最终数据。
2. Renderer 按原顺序调度 Directional、局部资源准入及初始化、Spot、Point。方向光仍用现有视图覆盖规则（Editor 可合并 Scene/Game，Player 只用 Game）；Spot 和 Point 的共享深度与主相机可见列表无关。三类深度借用同一轮的 Caster 候选快照，各自筛选。帧槽交给深度 Pass 和 GPU Timestamp，Scene scope/lifetime、灯身份、代际和面号沿用既有发布逻辑。
3. [SceneLightingViewBinding](../src/rhi/vulkan/VulkanSceneLightingBindings.h) 仅携带视图身份、已安全取得的 image index 和接收 Descriptor Set。Scene 和 Game 分别上传相机与局部光；`VulkanLocalLightSystem` 返回刚上传的实际灯光顺序，Spot/Point 用该顺序映射 ID 和灯型到当前有效的池 token。主场景的普通 Mesh 与 Model/Chunk 使用写入的同一接收 set；不可用 Game 相机发布空局部列表，不借 Scene 的结果。没有新 owner 或长期保存这份交接对象。

## 后备与生命周期

- Directional 的采样参数只在当前共享深度成功录制且投影有效时启用，贴图尺寸取实际绑定资源；关闭或不就绪沿用无阴影照明及已有初始化的后备。既有 clear-only 深度仍是合法输出，例如 Alpha 未知、可选 Mask 能力不可用或无 Caster。
- Spot 只有本视图已选灯匹配、token 仍属于当前池代际且 Ready 时才填槽并绑定深度。Point 继续要求六面整组 Ready；低能力 profile 不写 Point 阴影绑定。缺预算、旧 Scene、槽位取消、无效投影或缺失深度均不降低本灯的直接照明。无影槽保留原后备深度。
- 共享的是深度图与 Directional 投影，不共享 Scene/Game 的光列表、槽映射、UBO 或 Descriptor。Caster 遍历和静态 Point 提前复用未变；保留 Alpha Mask 镂空投影和 Blend 不投影的规则。局部预算仍是 4 Spot + 1 Point、最多 10 个绘制面，256/512/1024 档、池 32 图、64 MiB 当前 / 128 MiB 含退休上限。资源仍由各生产系统和池持有，按既有完成序号退休；无新 GPU 等待、UI 或 Swapchain 依赖。

## 验证

- SenTwinEditor、SenTwinPlayer Debug 构建通过。相关 CTest **24/24** 通过，含三种灯的正式 Shader 像素对照、强制低能力 profile、槽位/预算/六面完整发布、候选复用、GPU Timestamp、World/Overlay UI 和包内 Shader。
- 新增真实 GPU 接收端对照使用不同的 Scene/Game image 索引和不同的已选灯列表顺序：两者保留同样的有效阴影。撤销 Spot pool readiness 后，仅 Spot 恢复无阴影照明；无效 Game 相机不更改 Scene 接收端。RTX 3060 Laptop GPU 上 Vulkan Validation 错误为 0。实际 Player Renderer 的 A→B→A 反复切换、加载中关闭与故障路径同样无 Validation 错误。
- 独立 Debug SenTwinPlayer 从生成的隔离包运行 12 秒。作者 `Assets` 和 `Library` 暂时离线，Validation 层已启用，正常关闭、退出码 0、包哈希不变，日志无 VUID。此项是运行/生命周期 smoke，不是桌面视觉验收。低能力条件以强制 profile 验证，未在另一块低规格 GPU 上运行。

日志：`build/sentwin/scene-lighting-handoff-build.log`、`scene-lighting-handoff-integration-build.log`、`scene-lighting-handoff-ctest.log`、`scene-lighting-handoff-player-smoke.log`（均在 `build/sentwin`）。

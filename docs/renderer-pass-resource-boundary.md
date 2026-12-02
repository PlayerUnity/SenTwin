# SenTwin Renderer：Pass、资源所有权和同步边界

这是最终职责、资源读写及同步表。独立实现记录见 [视图目标事务](view-target-resource-transaction.md) 和 [主场景光照/阴影交接](scene-lighting-handoff.md)。下文迁移前后的测量保留为历史对照，不代替最终回归。

## 主场景编排迁移

[MainViewPassSequence](../src/rhi/vulkan/MainViewPassSequence.h) 是 Scene View、Game View、独立 Player 的同一条每视图编排。它同步借用同代 HDR、Display 及显示源绑定，准备结果只活到本次调用结束。Scene 配置网格/选择和原曝光覆盖；Game/Player 配置与相机无关的 Screen Overlay。World UI 只在有相机的正常路径执行。隐藏视图不录制，也不发布本帧新结果。

- 有相机：准备可见性 → 可选 Hi-Z → HDR CLEAR / Sky / 普通 Mesh → Model → 结束 HDR / 发布深度历史 → Display → 可选网格 / World UI / 完成可见性 / 可选描边 → 可选 Screen Overlay。
- 无相机：HDR CLEAR → 结束 HDR / 使深度历史失效 → Display → 可选 Screen Overlay。保留已有清屏值，不把 clear-only 标记为有相机的主场景深度。
- R2 的消费条件改为本轮 Hi-Z 确实构建；拒绝或跳过时沿用现有 Model 后备，不把合法布局当有效内容。不增加 Hi-Z 支持的 image 槽数。R3 的无相机清除路径不再保留旧深度标记；隐藏不覆盖附件，已有历史仍由原可见性条件检查。

现有所有者和 Vulkan 同步不迁移：ModelDrawPass 自己决定是否结束 HDR、录制 Compute 并用同一附件 LOAD 恢复，最终由编排结束；各 RenderPass/Hi-Z/Model 保留原 Layout 和 Barrier，无第二份转换。共享阴影、资产预览、可见性/LOD 算法、UI/Swapchain 所有权与 GPU Timestamp 名称不在编排里。

迁移分两步：先让 Game（与 Player 同一路径）通过真实 Vulkan 对照，再接 Scene 并删除临时的旧调用顺序。隔离 SenTwinPlayer 场景的同配置 256×256 Display 证据（像素 hash 为 RGBA8 全缓冲 FNV-1a；Draw 为原主场景计数，不含 Sky/UI，阴影单列）：

| 场景 | 主场景 Draw 前→后 | Directional + 局部面数 前→后 | 阴影 Draw 前→后 | Display hash 前后相同 |
| --- | ---: | ---: | ---: | ---: |
| A 静止 | 2→2 | 1+1→1+1 | 4→4 | 4027034896547657561 |
| A 移动 Point | 2→2 | 1+7→1+7 | 6→6 | 6438296027996838465 |
| B 静止（相机、IBL、曝光不同） | 2→2 | 1+1→1+1 | 4→4 | 13047475081233131269 |

原编排、Game 检查点和最终编排的代表像素、全图 hash 与计数可用 `build/sentwin/main-view-{baseline,game,final}.log` 中的 `MAIN_VIEW` JSON 行逐项对照。对照测试专用 GPU readback，不进入正式帧循环，也不作为帧耗时样本。

SenTwinEditor、SenTwinPlayer Debug 构建通过，相关 CTest 21/21 通过。顺序测试覆盖隐藏、无相机、Hi-Z 成功/失败、有无 Model 分段，以及 Scene 和 Game 各自的叠加项。RTX 3060 Laptop GPU 上真实 Player 的移除/恢复相机、切换场景与关闭通过，Vulkan Validation 错误为 0；独立的 HDR/Display 夹具也通过同步 Validation。新打包的 SenTwinPlayer 启用 Validation、在生成工程的作者 Assets/Library 离线时运行 12 秒并正常退出，包文件哈希未变（`build/sentwin/main-view-package-smoke.log`）。未进行 Editor 窗口视觉验收；上述前后像素取自 Player 的 Game 路径。

2026-12-02 最终核对。参照 [架构](architecture.md)、[HDR 显示](hdr-display-pipeline.md)、[阴影交付](local-shadow-final-acceptance.md)、[GPU Timestamp](gpu-timestamp-capture.md)、[Profiler](profiler-panel.md)、[Player Scene 生命周期](player-scene-lifecycle.md) 与 [发布服务](player-build-service.md)；若阶段文档和源码不一致，以源码为准。本轮不修改生产渲染、Shader、资源格式或调度。

## 实际调用链

- **Editor**：[VulkanApp](../src/VulkanApp.cpp) 输入、窗口事件 → [VulkanRhiRenderer](../src/rhi/vulkan/VulkanRhiRenderer.cpp) → `VulkanRenderer::draw_frame`。窗口 refresh callback 也可调用 draw，不必然有对应常规宿主帧。Editor 的 Play/Scene 更新由现有路径执行，ImGui CPU 构造在录制前；它不是最终 ImGui GPU Pass。Scene/Game 各自要求窗口可见、有效纹理 ID 和尺寸大于 1（[EditorLayer](../src/editor/EditorLayer.h)）；不是只看面板是否打开。
- **Player**：[PlayerSceneWindow](../src/player/PlayerSceneWindow.cpp) 解析发布资源路径、持有 Context/Swapchain，`PlayerSceneSession::tick` 在 Renderer 外执行一次；有非零 framebuffer 才 draw。复用 `VulkanRenderer` 的 `SENTWIN_STANDALONE_RENDERER` 路径，只录 Game，不录 Scene、ImGui 或资产预览；Scene-side 预分配不等于执行。运行时从包内 Shader/Artifact 启动，不运行 Editor 导入或环境卷积。正常 draw 末尾调用已有 Scene 切换边界；呈现确认与运行 Scene 身份独立，不以“录了空 Game 图”报告相机输出已呈现。
- **共同入口**：[draw_frame](../src/VulkanRenderer.cpp#L984) 等本帧槽 Fence、取原 Query 结果、退休已完成资源引用 → 有界 Registry/Texture/Model/Upload 维护 → 尺寸处理 → acquire → 等取得图像的上次提交 Fence → 重置当前 slot Fence 和该 image 命令缓冲 → Editor Scene/Play 更新、面板与预览泵（Player 已在宿主 tick）→ 同步运行时资源引用 → 录制，其中从最后一份 `SceneRenderData` 写当前 image 的相机和接收集 → 保留 in-flight 资源引用 → graphics submit → present。交换链重建的 early return 没有这次主帧 GPU 提交；CPU 维护不等于 Pass 已执行。不再在 UI 前写旧局部灯再条件补刷。

同一个 graphics command buffer 内的顺序（[record_command_buffer](../src/VulkanRenderer.cpp#L5229)、[光照交接](../src/VulkanRenderer.cpp#L5356)、[视图录制](../src/VulkanRenderer.cpp#L5759)）：

```text
Editor: 本帧批准的 Model／材质预览 draw（各自 target）
共同:  Directional depth → 局部预算/初始化图 → Spot → Point
       → 写 Scene/Game 各自接收映射（同一套共享阴影资源）
Editor Scene（可跳过）:
       上次有效 Scene depth → 可选 Hi-Z → HDR clear / Sky / 普通 Mesh
       → 可选结束 pass、Cull/Compact、LOAD 恢复 → Model/Chunk
       → 标记深度历史 → HDR Display → Grid（可选）→ World UI（可选）
       → Selection mask / composite（可选）
Editor Game（可跳过）或 Player Game:
       有相机：同一场景管线，使用 Game 历史/相机，无 Grid/描边
       无相机：HDR 颜色/深度 clear → HDR Display（无 Sky/Model/World UI）
       → Screen Overlay UI（可选，独立于相机）
Editor: ImGui（包括工具/视图/缩略图）→ swapchain image
Player: fullscreen 采样 Game Display → swapchain image
```

纹理预览上传由原 UploadQueue 单独批量提交，不在该 graphics 命令缓冲中作为离屏 draw；全屏 Sky、普通 Mesh 和模型也不保证各自都是 VkRenderPass。Profiler 的 Background/Model/View 等区间是观测边界，不可据这些名称拆 attachment 或相加当 GPU 总时间。

## Pass 读写表

记号：`C` 为 COLOR，`D` 为 DEPTH；除注明外均 mip0/layer0、1× MSAA，未使用 stencil 的 load/store 为 DONT_CARE（候选深度格式可能带 stencil）。`SR` = SHADER_READ_ONLY_OPTIMAL，`DR` = DEPTH_STENCIL_READ_ONLY_OPTIMAL，`CA/DA` = 对应 attachment optimal。下表的 layout 为资源实际使用/退出状态；`UNDEFINED` 的内容不可沿用，不表示可跳过前次在途访问的同步。常规采样资源（材质、字体、环境）读其合法 image view，不写。

| Pass／条件 | 逻辑读写及 load/store | Layout、同步与下一消费者 |
| --- | --- | --- |
| 资产预览 draw，Editor 有当前请求并取得目标/预算才执行 | Model 缩略图用专属 RGBA8_UNORM，材质球先用专属 RGBA16F/32F + D；C clear/store，D clear/don't care。材质球读固定预览 IBL 和当前材质，不读主视图 IBL/深度。 | [Preview backend](../src/rhi/vulkan/preview/VulkanAssetPreviewRenderer.cpp) 的 CLEAR render pass：C UNDEFINED→CA→SR，D UNDEFINED→DA→DA；外部 fragment sample→附件写、C 写→fragment sample。材质球马上用原 `VulkanViewDisplaySystem::record_source` 读预览 HDR，再写预览池 **RGBA8_UNORM** 输出（自己的 D 同样 clear/don't care）；复用显示 Shader，不等同主视图 RGBA8_SRGB 存储。Model 简化路径不经过这一步。完成后才发布给 ImGui。 |
| 纹理预览上传，Editor 有就绪 CPU 像素和预算 | staging → 独立 GpuTexture，RGBA8 sRGB/UNORM，C mip0/layer0；无 render pass/loadOp。 | [UploadQueue](../src/rhi/vulkan/GpuUploadQueue.cpp) UNDEFINED→TRANSFER_DST、copy→SR；队列的 upload ticket 完成后桥接注册 ImGui descriptor。失败/过期不能发布，已提交的上传保留到原完成信号。 |
| Directional depth，两视图至少一方需要且系统 enabled | 共享 D，clear=1/store；当前合法 Mesh/Model/Chunk，Opaque 顶点专用；Mask 读当前材质 Alpha/UV。Cast Shadows 关、无候选或部分不可用情形允许 clear-only；接收另看有效矩阵/资源。 | [Depth Pass](../src/rhi/vulkan/VulkanDirectionalShadowDepthPass.cpp) / [资源后端](../src/rhi/vulkan/VulkanDirectionalShadowSystem.cpp)：UNDEFINED→DA→DR，外部 fragment 读↔early/late D 写依赖。双视图共用一次阴影覆盖（Scene/有效 Game 相机合并，Player 用 Game）；receiver compare 或 raw 手动比较。Blend 不投影。 |
| 局部图初始化 + Spot | Spot coordinator 即使灯 draw 关闭也先使 fallback/新图初始化；每个选中 Spot 有自己的 D 面，clear=1/store；Mask 读当前材质。 | [LocalResources](../src/rhi/vulkan/VulkanLocalShadowResources.cpp) 和 [SpotSystem](../src/rhi/vulkan/VulkanSpotShadowSystem.cpp) 复用同一深度后端/DR，未知 Alpha/失败/空/超预算时不发布可采样的旧影；可能仍录 clear 或 draw，并不代表接收 ready。 |
| Point，支持完整 profile 且取得有效 slot/token | 不是单个六 layer image：六张独立 D mip0/layer0，动态每面 clear=1/store，整组 6 面成功才发布。精确依赖命中可零 Pass；命中前仍做本轮依赖判断。 | [PointSystem](../src/rhi/vulkan/VulkanPointShadowSystem.cpp) 同一深度 transition/dependency；按 owner/scope/lifetime/slot generation/投影和当前几何材料依赖判断。视图各自依据实际选灯数组写接收索引，不能复用另一视图的索引。无 ready 或 16 sampler 路径时仍正常照明。 |
| Hi-Z prepare/build，按 Scene/Game | prepare 只建立 layout，不产生有效深度。build 读同视图上一有效主场景 D mip0；写 R32F C 全 mip 链（约 1+floor(log2(max extent))），每层 mip view 写，后续从前一 mip 取样；单 layer。 | [Hi-Z](../src/rhi/vulkan/VulkanHiZPyramid.cpp)：D 在 DR；prepare 全 mip UNDEFINED→GENERAL，后续 GENERAL→GENERAL compute read→write；逐 dispatch compute 写→compute 读/写。读取前一次主 HDR pass 的 D→shader 可见性由主目标外部依赖提供。GPU Occlusion shader 消费；首次、变化、低收益、能力/资源拒绝时不得因 descriptor 在 GENERAL 就认为内容有效。 |
| HDR 主场景起始，Scene 或有相机的 Game；无相机 Game 仅 clear | HDR C clear/store（背景 0.34/0.36/0.38/1），主 D clear=1/store。Sky 先写 C，不写深度；普通 Mesh 随后，Masked 片元丢弃、Blend 混合且实际不写深度；读摄像机、环境/材质及有效阴影。 | [OffscreenRenderTarget](../src/VulkanOffscreenRenderTarget.cpp) CLEAR：C UNDEFINED→CA→SR，D UNDEFINED→DA→DR；外部上次 shader/附件访问→附件读写，结束附件写→fragment/compute 读及附件读写。Render pass 默认持续到 Model 结束，若 Compute 分段才提前退出。 |
| Cull 准备 → GPU Occlusion/Compact，视图/能力/批次决定 | D 不写。按条件读本视图 Hi-Z C 多 mip、候选/instance/history buffers；transfer fill 清该 view 的 count/mask（不清共享整条 indirect），compute 写确认、mask、count、indirect。没有候选可只有准备或完全跳过，Hi-Z off 不等于 meshlet compute 不执行。 | [ModelDrawPass](../src/rhi/vulkan/VulkanModelDrawPass.cpp) 在 render pass 外：DRAW_INDIRECT→TRANSFER，TRANSFER/HOST→COMPUTE，Occlusion→Compact compute barrier，COMPUTE/HOST→DRAW_INDIRECT。确认 reset 对应 view buffer 区段，fill→compute；无 GPU compute 可走 CPU/合法 fallback，不依赖旧 count。 |
| Model/Chunk 绘制、按可用表示降级 | 写同一 HDR C/主 D，读材质、有效阴影和当前驻留绑定；chunk indexed/meshlet indirect/legacy 等按能力、预算及 draw guard。 | 未分段时继续原 pass；Compute 后对同一 C/D 恢复 LOAD（初始 SR/DR，子通道 CA/DA，store 并返回 SR/DR，CLEAR/LOAD 相容依赖）。Renderer 最终 EndRenderPass 后才 mark depth history。无可画模型不应因此清掉 Sky/普通 Mesh。 |
| HDR Display，实际绘制的 Scene/Game（包括无相机 Game） | 读本视图 HDR C，写 RGBA8_SRGB Display C clear/store；借用该视图主 D，attachment LOAD/store，Pipeline 不测试/写 D。曝光/FilmicFit 或 legacy clamp，Scene 可选 Editor 观察覆盖。 | [ViewDisplay](../src/rhi/vulkan/VulkanViewDisplaySystem.cpp) 读 SR，Display C UNDEFINED→CA→SR，借用 D DR→DA→DR；不是把显示 framebuffer 当第二个深度 owner。后续显示叠加和 ImGui/Player 采样；sRGB encode/decode，不额外手工 Gamma。 |
| Grid，Scene 且开关/Pipeline 有效 | Display C LOAD/store alpha 混合；借用主 D LOAD/store 做深度测试，不写 D。 | 同一 Display LOAD render pass，SR/DR→CA/DA→SR/DR；颜色不重曝光，World UI/描边继承。关闭无空 Grid Pass。 |
| World UI，Scene/有相机 Game；Overlay UI，仅 Game（可无相机） | 合法 UI/Canvas/布局/材质才绘制，均 Display C LOAD/store；World 读对应视图 D 做深度测试不写 D；Overlay 禁用深度测试/写，但同样绑定借用 D 的 LOAD/store pass。绑定视图矩阵/文字/图像，色值不是 HDR 辐亮度。 | [RuntimeUIRenderPass](../src/rhi/vulkan/ui/RuntimeUIRenderPass.cpp) 先更新需要的 glyph page C mip0/layer0：UNDEFINED/SR→TRANSFER_DST→SR，fragment read→transfer→fragment barrier，再 SR/DR→CA/DA→SR/DR 绘制。空、无效、背面 World Canvas 等可早退；零 draw 也可能已进入 LOAD pass，旧显示内容只是被保留。 |
| Selection mask，Scene 有匹配且可用选择几何 | 读已结束主场景 D（texelFetch）和选中色材质 Alpha/UV，写私有 mask C clear/store（正常路径 R=可见，G=通过 Alpha 测试的投影覆盖）与私有 D clear/store。 | [SelectionOutline](../src/rhi/vulkan/VulkanSelectionOutline.cpp) 私有 Offscreen CLEAR C/D→SR/DR，场景 D 此时 DR 且不是 mask 的附件。主 pass 与后续借用 pass 的外部依赖给 fragment 读可见性。没有选择/匹配则两个 Pass 均跳过。 |
| Selection composite，有有效 mask Draw 后 | 只采样新 mask C mip0（[fragment Shader](../shaders/selection_outline.frag) 仅 set2 binding0）；邻域 R 产生描边，只允许写到 G 之外，避免沿未选中的遮挡物画边。Display C LOAD/store，借用主 D LOAD/store 但不测试/写。 | SR/DR→CA/DA→SR/DR。共享 set2 的 binding1 是 mask Pass 才实际采样的场景 D；不能按 descriptor 列表反推当前合成同时采样和写同一 D。mask clear 后无 Draw 则不消费旧 mask。 |
| Editor ImGui / Player fullscreen Present，一次 swapchain render pass | 读可用 Display C mip0（Editor 也采样已发布缩略图等，Player 只 Game）。写本 image 的 sRGB C clear/store；所有 swapchain framebuffer 共用的 swap D clear/don't care，非主场景 D，无消费者。 | [Swapchain](../src/VulkanSwapchain.cpp) C UNDEFINED→CA→PRESENT_SRC，D UNDEFINED→DA→DA；共享 D 外部 early/late→early 深度写依赖。Display 写→fragment 可见性来自 Offscreen 外部依赖。acquire 等在 COLOR_ATTACHMENT_OUTPUT，submit 信号 `render_finished[image]`，present 等它。graphics/present 不同族时 swapchain 用 CONCURRENT，普通 offscreen 都是 graphics queue。 |

IBL/材质/canvas 外部输入：纹理及 LUT 使用其已完成上传的 C aspect、合法 view/mip；静态 Cubemap 生产上六 layer，预过滤镜面 view 覆盖 mip 链。天空是否画环境和 IBL 就绪是不同输入；`VulkanEnvironmentSystem` 写当前视图/image 的绑定，完成 bundle 或明确 fallback，不能把发布前 CPU 预计算当作每帧 Pass。

## 索引、所有权与完成信号

| 作用域 | 当前 Owner | 创建／修改、绑定与退休 |
| --- | --- | --- |
| GPU frame slot `current_frame_`（双槽） | Renderer 的 Fence、image-available semaphore、in-flight refs、Query 范围；阴影实例 arena、Runtime UI glyph page/staging 按 slot | 等原 slot Fence 才覆写/释放；Runtime UI World 分 Scene/Game 两个 pass 实例，Overlay 是另一实例，不能共用同 slot 的 staging 清理。GPU 诊断在原 Fence 后 availability 读取、无 WAIT_BIT；提交/完成身份不按 image 下标拼历史。 |
| 交换链 `image_index` | Swapchain C view/framebuffer；Renderer 的 command buffer、`render_finished`、`images_in_flight`；每视图 camera UBO/descriptor、局部灯与阴影接收 UBO、环境 slot；ModelDrawPass 数据 | acquire 后等 image 的旧 Fence 才写 UBO/descriptor/reset command；再把该 image 关联当前 slot Fence。模型 instance/indirect/candidate/count/mask 与 occlusion descriptor 用 image index；部分数据按 view 划分区间，共享 arena 的游标跨 Scene/Game 保留。确认历史有自己的 view 区段，不是一个 view 供另一 view。image 轮转数和 slot 没有固定映射。 |
| shared swap D | `VulkanSwapchain` 一份 D，所有 image framebuffer 借用 | 不被 acquire/image Fence 单独隔离；靠同 graphics queue 和 render-pass 深度依赖。Swapchain resize 事件级 GPU idle 后一起重建。 |
| 每视图主 HDR C+D / Display C | 每视图一份 [VulkanViewTargets](../src/rhi/vulkan/VulkanViewTargets.h)，内部独占 HDR、Display 及 `VulkanViewDisplaySystem`；Display framebuffer **借用同代** HDR D。 | 不是 frame/image 多份。稳态由 graphics queue 与原附件依赖复用。viewport debounce 后准备一整代目标、显示源和相关消费绑定，沿原全槽 Fence 完成点验证发布；失败保留有效旧代。完成换代后先解绑/释放旧消费对象，再释放旧 Display framebuffer，最后释放旧 HDR 深度与颜色。 |
| Hi-Z / Selection 私有目标 | 两个 `VulkanHiZPyramid`；Editor `VulkanSelectionOutline` | Hi-Z 只借用对应 D view，own 各 mip views/descriptor、查询；resize 后重建资源并更新 ModelDrawPass sets。选择 own mask C+D、pipeline/set，重绑同 Scene 的 mask 与 D view；viewport resize 更新原对象，swapchain recreate 经 graphics pipeline cleanup/create 重建。 |
| Directional／局部资源 | `VulkanDirectionalShadowSystem` own 当前/候选/退休图和 depth pass；`VulkanLocalShadowResources` own fallback/slot/bundles；Spot/Point 系统 own 各自深度与接收对象 | 分辨率先创建完整替换；局部依据 `preview_completed_frame_`（完成 slot 的提交 epoch 高水位）及 `last_use`/token 退休；引用了图或 Inspector preview 要 mark used。方向记录 `frame_last_use_serial`，当前 Renderer 传 `gpu_cache_epoch_ - kMaxFramesInFlight` 收退休（见风险），不是 Query 完成回调。两个视图共享图，不共享各自接收 UBO。 |
| 预览／离屏资产 | Editor PreviewService owns request/generation；GPU target、pipeline/几何及 HDR 中间图归 `VulkanAssetPreviewRenderer`，Texture upload 归 `TexturePreviewGpuBridge`/GpuTexture/原 UploadQueue；ImGui 注册采样 descriptor | Model/材质 ticket 记录同 graphics submit epoch，经原 Fence 完成并核对 Session/Key 后发布；中间 HDR 用完可释放，输出按 `max(submission,last_use)` 完成后撤 descriptor/回收目标。Texture ticket 不是 graphics frame slot；UploadQueue timeline（或 batch Fence）完成以前不得发布；旧显示可由明确的 PreviewKey 规则保留，不跨 Project/Generation 偷用。Player 不拥有这些 Editor 对象。 |
| 发布资源、材质纹理/几何 | `VulkanTextureSystem`、`GpuMeshCache`、PagePool、UploadQueue、`VulkanEnvironmentSystem` 及 Scene/Project 工作流 | pass 委托并借用当前合法绑定，不能另当 Creator 或缓存 authority。主材质 descriptor 的复用/代际及已提交上传按原 ticket/持有者退休。Scene 切换不清全局 GPU cache；Player frame boundary 撤旧 Scene 发布权限与需求、使两 Hi-Z/UI 历史失效，其他 slot 的在途引用继续持有到各自 Fence。 |
| GPU 观测 | `GpuTimestampRecorder` + `FrameDiagnostics` | 原 slot query pool、实际 submit/complete、queue/view/scene/swapchain tag；跳过 Pass N/A、不阻塞 UI。Hi-Z/Model cull 尚有 image-index 本地旧性能 Query 用于统计/保护；不要拿它替代原帧记录器或推导 GPU 资源权限。 |

整体 swapchain recreate：[`recreate_swapchain`](../src/VulkanRenderer.cpp#L3478) 按原事件级 `vkDeviceWaitIdle` 停旧用户，释放 Player present、Runtime UI、图像描述符/常量、graphics/model pipelines；Editor 退休 Scene/Game 纹理 ID，重建后由 `ImGuiLayer::on_swapchain_recreated` 用新的 render pass 重建主合成 pipeline，不重启整个 ImGui。重建 swapchain 和实际变尺寸目标，重建 Hi-Z 及 image-sized 资源，恢复输出绑定、清 `images_in_flight`，重置 slot cursor。Scene/Game viewport resize 只等现有 view 用户 Fence，不等于 swapchain recreate；平常不能为便利引入 Idle。项目 close 和 shutdown 沿原 drain；不是帧间任意退出现有对象。RGBA16F 不满足条件可用 RGBA32F；两者均不支持则明确失败。交换链要求 sRGB 附件 + SRGB_NONLINEAR，无通用 UNORM 后备。

## 跳过、合法复用、后备与风险

- **合法复用**：Point 的六面可重用必须满足当前有效 token 和精确依赖；Hi-Z 历史只来自同视图，控制器还检查 extent、Scene/render 内容签名、运动、加载、低收益/成本及候选量。Mesh/Texture 缓存可跨 Scene 保留，但不能变成旧 Scene 的发布授权。没有单个当前 active 阶段就把上一帧输出命名为“新写入”。
- **合法后备**：空 Game clear + Display + 有效 Overlay；本视图隐藏则没有新 HDR/Display，不应给它凭空建立本帧 producer。当前视图 Image 由现有 UI gating 控制；缩略图上一次合法图的“stale/加载”展示另有身份规则。无有效阴影时用无阴影参数/初始化 fallback，而非采任意历史图；不支持 Point profile 不关闭 Point 照明。Scene 收集不以主相机可见集替代 Caster。
- **R1 — Editor SUBOPTIMAL acquire（源码可证的分支，未触发复现）**：`vkAcquireNextImageKHR` 返回 SUBOPTIMAL 可已递交 acquire semaphore 的 signal。Editor 分支直接重建返回；`recreate_swapchain` 重建 render-finished semaphores，却沿用原 slot 的 image-available semaphores。Device idle 不等于消费 signal；Player 分支则明确提交消费该信号。应对照 resize/强制 SUBOPTIMAL + Validation，独立处理，不在编排迁移中顺手改。
- **R2 — Hi-Z 拒绝并非新产出（已收敛）**：编排把本轮 build 的成功结果作为 Model 消费门槛，失败或跳过走原后备。未增加旧 Hi-Z 记录的 8 个 image slot；真机 3-image 测试没有覆盖超过 8 的 WSI 情况。
- **R3 — 无相机 clear 与隐藏的历史（已分开）**：无相机 clear 明确撤销深度历史，Player Vulkan 恢复用例验证新深度；隐藏不录制、不清既有附件，也不发布本帧结果。再次显示时仍需视图和原可见性判定通过；Editor 真实 Dock 操作留给集中手验。
- **R4 — 退休和失败路径的默认假设（审计关注，不是已复现释放错误）**：方向退休在 Renderer 用 epoch 差，局部图/预览用完成高水位。当前两槽顺序提交和 resize 安全点是前者成立的前提；不可将 epoch 当通用 Fence。Hi-Z / fallback init 的某些标志在录制时更新，Timestamp 的 cancel 只取消诊断；录制/提交失败现在走异常退出，而非支持无损续帧。若要新增可恢复提交，需验证未提交状态、资源生命周期和 slot Fence 一并恢复，不只改诊断。

无“描边 feedback loop”结论：合成 Shader 不采样主 D；不能仅从布局上绑定了该 descriptor 就报错。同样未发现 swapchain image count 改变后仍沿用旧局部光接收 UBO：`cleanup_uniform_buffers` / `create_uniform_buffers` 实际清并按新 image count 初始化它们；选择也通过 graphics pipeline 重建重绑。这些现有边界应保留。

## 是否继续迁移

保留显式编排：生产路径只保留一份每视图顺序和每附件 Owner，未发现反复的依赖漏接、可选 Pass 组合错误或重复 Barrier；本轮未测量新增 Pass 的开发成本。R1 是交换链 binary semaphore 的既有风险，R4 是完成条件与异常语义约束，均不是引入资源图即可解决的问题。先独立复现/处理它们；若未来持续出现读写依赖漏接，可先试点声明少量 Pass 的读写并校验，不接管全 Renderer，不同时引入别名或多队列。

## 最终回归：2026-12-02

范围：Windows、RTX 3060 Laptop GPU、同一份当前工作区。仅补 Win32 WSI 回归和文档；无生产 Renderer、Shader、预算或作者场景改动。

| 证据 | 本轮结果及边界 |
| --- | --- |
| Debug 构建与 CTest | SenTwinEditor / SenTwinPlayer 和相关测试目标构建成功。相关 CTest **28/28**，无跳过。顺序测试覆盖无视图/无相机、Scene/Grid/Selection、Game/Overlay、Hi-Z 成功/拒绝和 Model 分段。不等于对所有可选功能在实际 Editor Dock 中逐项点击。 |
| 同输入前后对照 | 当前 renderer-final-switch.log 与 main-view-baseline.log 的三条完整 MAIN_VIEW JSON 逐条相同：同 256×256 下的两个取样像素、整图 hash、主 Draw、Directional/局部面数、阴影 Draw 均一致；数值见上表。这是 Player Game 小场景，未实测 Editor 全画面前后逐像素或 Release FPS。 |
| 自动 GPU 像素与资源生命周期 | HDR 高亮/曝光、sRGB/混合、World UI 深度遮挡、Overlay 不随曝光、不同尺寸双视图、失败回退、真实在途 Fence 拒绝附件换代、阴影 Mask/低 sampler 能力、预算及资源寿命通过。局部回归覆盖无/Spot/Point/混合与 256/512/1024 分辨率、4 Spot + 1 Point 槽及 10 面上限。相关 Khronos Validation 错误为 0；另计同机两个缺失的 Steam Vulkan Layer JSON 消息。 |
| 测试程序拥有的真实 WSI 窗口 | SenTwinPlayerSceneSwitchValidationTests：连续两次 WSI Resize；Win32 最小化实测 framebuffer 0×0，走 Player 的不提交分支；恢复后确认新 present、当前 Scene/显示代际和有效像素。A/B 20 次替换、无相机清屏/Overlay/恢复、加载中关闭与提交故障注入均通过，Validation 错误为 0。不是人工视觉通过。 |
| 正式发布与独立窗口 | 正式构建服务产出 Debug 验收包，包内 SPIR-V 做真 GPU 检查。独立 SenTwinPlayer 在生成作者 Assets/Library 离线、工作目录在包外时运行 12 秒，正常关窗、退出 0，包内 SHA-256 不变，无 VUID。另有正式 SceneSwitch 包的只读运行时验证，不把运行时测试程序算作直接启动包内 exe。 |
| Editor 关闭 | 真正的 SenTwinEditor 进程仅打开生成的隔离工程；在 168 个排队上传、168 张 Mesh ticket、1 个 Model upload 时请求原关闭流程，记录到 GPU drain 完成、退出 0，无 Validation 错误，受保护的 .scene/.meta 哈希未变。关闭由测试驱动，不是用户点击跨 Project 或确认弹窗。旧夹具缺模型 .meta、Profiler 样本焦点变化的两次尝试不计入通过。 |
| Profiler | 真实 Query 测试覆盖双槽复用、取消、resize/Scene 身份、重复实例及溢出。独立包额外运行 25 秒，冻结历史含 1024 CPU 帧、128 GPU 帧；128/128 按提交的 host frame ID 找到同次 CPU 采集，slot 0/1、完成延迟 2 个 Render 帧、Dropped 为 0。Game、Presentation 与 Shared 阴影区分；样本有 Directional/Spot，稳态 Point 未重绘，显示 NotExecuted。Point 六面身份由另一个真实 GPU 回归验证。这不是 FPS 前后对照。 |

证据位置：`build/sentwin/renderer-final-{build,ctest,switch}.log`；Editor 完整 trace 为 `build/sentwin/resource-acceptance-profiler-debug-close-20261119-r1/logs/SenTwinEditor-20261202-100530.log`；正式包运行和 Profiler 在 `build/local-shadow-acceptance-442a3ede/player-smoke-20261202-100314/` 与 `player-smoke-20261202-100327/`。独立包启用了 Validation 同步检查；Loader 额外提示该环境开关的旧写法已弃用。

### 一次集中用户手验（待反馈）

1. 用本轮 Debug SenTwinEditor 打开隔离工程 `build/local-shadow-acceptance-442a3ede/Project/LocalLighting.project`，打开 `LocalLighting.scene`。并排显示 Scene 和 Game 并拖成不同尺寸；在 Scene 选择 Cube，确认 Grid/描边不串到 Game，孔洞仍能透光。连续拖动 Dock 尺寸、隐藏再恢复一侧、最小化再恢复 Editor，检查无黑帧残留、串图或崩溃。
2. 切到 `Empty.scene` 再切回 `LocalLighting.scene`，确认无旧图或残影；关闭隔离工程，若有保存提示选“不保存”。这一步不改生产资产。
3. 直接启动 `build/local-shadow-acceptance-442a3ede/Player/SenTwinPlayer.exe`，验证画面、Resize、最小化恢复和正常关窗。同一轮可运行 `build/scene-f60d66f3/Relocated/Player/SenTwinPlayer.exe`，点击 UI 从 A 切到 B 再返回 A。若发现异常，记录首次触发操作、视图及尺寸。

不把上述自动化结果标记为用户验收通过。其余未覆盖项包括强制 Editor acquire SUBOPTIMAL、多驱动/交换链图像数、真实桌面跨 Project 交互，以及未测量的性能变化。

# SenTwin 视图 HDR、主深度和显示附件事务

2026-12-01，接续 [Renderer 资源审计](renderer-pass-resource-boundary.md)。首批只迁移 Scene / Game（独立 SenTwinPlayer 复用 Game）的 HDR 颜色、主深度、显示输出和同代显示源绑定；不替换通用 Render Target、Swapchain、共享 GPU 缓存、阴影或模型调度。本批不修复审计中独立的 WSI acquire / Hi-Z 生产者判定问题。

## 所有权与索引

- [VulkanViewTargets](../src/rhi/vulkan/VulkanViewTargets.h) 是每视图唯一的当前附件 owner。每代由两份既有 `VulkanOffscreenRenderTarget` 和一份既有 `VulkanViewDisplaySystem` 组成；Display 拥有自己的颜色，并借用同代 HDR 的深度。销毁顺序是显示源 descriptor/pipeline → Display framebuffer → HDR 深度/颜色。对象地址稳定，换代移动独占指针，不移动或复制被借用的深度 owner。
- `RenderView::Scene / Game` 与附件 generation 是视图身份；帧槽 Fence、交换链 image index 及其命令缓冲/UBO/descriptor 不纳入附件 owner。Renderer 对 Pass 只提供一次同步只读借用；主绘制从同一视图选择 HDR、Display 与 image-indexed 接收 set。Exposure、Sky、UI、阴影、剔除、选择及 present 的顺序不变。
- Hi-Z、选择、ImGui 和 Player present 继续由原对象拥有自己的资源；它们不拥有 HDR/display 附件。Resize 时准备的候选绑定不是第二个可独立录制的视图 owner。没有新 Layout tracker、缓存、逐帧 View Target 或帧槽 × image 数量的目标副本。

## 替换与失败规则

1. 宿主仍决定何时请求尺寸：原 Scene/Game 可见条件、viewport debounce、最小化与 swapchain restore 边界保留。零尺寸和不变尺寸不创建候选。
2. 准备完整的 HDR、借深度的显示目标及其不可变显示源 descriptor。同步准备同代 Hi-Z 输入，以及路径所需的 Selection/ImGui 或 Player present 绑定。不接触当前图、旧 descriptor 或旧代际；准备失败释放未提交候选，继续用旧目标/旧绑定。首次初始化没有旧目标时继续用原启动失败规则。
3. Editor viewport Resize 仍使用原先批准 Resize 时的全槽 Fence 等待，并以实际 Fence 状态验证发布；没有改成等 N 帧。Swapchain 仍由原事件级 device drain 保护，先确认完成，再进入替换。在完成边界发布当前代际，更新 ModelDrawPass 的 Hi-Z descriptor、视图可见性历史和视图输出绑定，然后释放旧从属绑定及旧附件。关闭也先释放采样/从属资源，后释放附件。
4. Swapchain 本身重建所需的管线/资源仍由原路径管理：例如 Editor 的 ImGui 主 pipeline 与 View 选择 pipeline 随原 swapchain/graphics rebuild。个别视图候选失败，可在新 swapchain 上用有效旧分辨率输出；不将旧尺寸伪报为新相机输出已就绪。不可恢复的设备/交换链初始化错误不是视图候选失败后备的覆盖范围。

保持原格式（HDR RGBA16F 或原 RGBA32F 后备、Display RGBA8_SRGB）、1× MSAA、深度格式、CLEAR/LOAD、曝光和混合。为实现可回滚，Resize 准备期会短暂共存本视图新旧附件和从属对象；其分配、绑定和 pipeline 准备仅发生在尺寸事件，不增加稳态每帧分配、CPU/GPU readback 或 DeviceWaitIdle。没有扩大到异步或全局资源图。

## 自动验证

`SenTwinViewDisplayValidationTests` 使用真正 Vulkan + 同步 Validation，验证 Scene/Game 身份与 stale generation、零尺寸及同尺寸无操作、显示 Shader 不存在导致候选准备失败后旧目标可运行、独立 Scene Resize 及两个视图最终像素、关闭后拒绝未发布候选。支持 Vulkan 1.2 timeline semaphore 的设备上，真实提交挂在未满足的 timeline 值，确认在途 Fence 未完成时拒绝发布；随后 Host signal、等待 Fence、发布并销毁旧代。老设备只测未完成 Fence 拒绝和后续真实提交，不因此抬高生产 Vulkan 能力。

- 最终 `SenTwinEditor`、`SenTwinPlayer` Debug 构建通过。相关 CTest 11/11 通过，包含 HDR/曝光合成、World/Overlay UI、IBL、阴影、Player 包内 Shader；另补跑尺寸防抖/视图需求和 Hi-Z 控制器测试，2/2 通过。证据见 `build/sentwin/view-target-transaction-delivery-{build,ctest}.log` 与 `build/sentwin/view-target-transaction-policy-ctest.log`。
- 真实 GPU 为 NVIDIA GeForce RTX 3060 Laptop GPU。附件测试走了 timeline 阻塞真实提交分支，Vulkan Validation 错误为 0；另计 2 条 Loader 消息，不合并进 Validation 错误数。
- 用发布测试生成的隔离包执行 `tools/TestLocalShadowAcceptance.ps1`：生成工程的作者 `Assets` 和 `Library` 暂时离线后，Debug `SenTwinPlayer` 启用 `VK_LAYER_KHRONOS_validation`，从包加载场景并运行 12 秒，正常关闭、退出码 0，包内文件 SHA-256 不变，日志无 VUID。该次记录见 `build/sentwin/view-target-transaction-player-smoke.log` 与 `build/local-shadow-acceptance-ba4ab33d/player-smoke-20261201-222032/`。这验证实际发布包的启动、渲染和关闭，不是视觉或性能验收。

未执行：桌面窗口拖拽 Resize、最小化/恢复、隐藏面板的交互验收，以及不支持 timeline semaphore 的真实设备验证。离屏 GPU Resize 与尺寸策略测试不替代这些检查。

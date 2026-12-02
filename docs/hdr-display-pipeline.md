# SenTwin HDR 线性目标、手动曝光与 SDR 显示

## 当前交接边界

主场景在同一视图最后一个 HDR RenderPass 结束时交付线性 HDR 颜色和已完成深度；Model Compute 若分段，仍由原 ModelDrawPass 恢复同代 HDR LOAD。以下是现行显示顺序（含 [主场景编排](renderer-pass-resource-boundary.md#主场景编排迁移)）：

| 阶段 | 读写与颜色约定 |
| --- | --- |
| HDR 场景 | Sky、Mesh、Model/Chunk、透明混合写浮点 HDR。透明仍在 tone mapping 前混合。 |
| HDR → Display | `VulkanViewDisplaySystem` 只接收同代附件、tone mapping 和 EV。Shader 先应用 `2^EV`，再做 LegacyClamp 或 FilmicFit，输出 display-linear；`RGBA8_SRGB` 附件写入时编码一次。 |
| Grid → World UI | 写 Display 颜色，深度测试读取同代主深度、不写深度。颜色不再过场景曝光。 |
| Scene 选择 / Game Overlay | 选择 mask 读取场景深度；描边合成只采样 mask 并叠加 Display。Game Overlay 只叠加 Display，不测试场景深度；无相机仍走清屏 → 显示 → Overlay。 |
| Editor ImGui / Player fullscreen | 各自只采样已合成的显示图；sRGB 采样自动解码，sRGB swapchain 写入自动编码。Player 正式 Shader 不再套曝光、tone mapping 或手工 gamma。Editor 的其它界面元素只参与最终叠加。 |

### 视图身份、跳过和 Resize

- [ViewDisplayBinding](../src/rhi/vulkan/ViewDisplayBinding.h) 区分已创建的采样源与本轮实际录制的输出。只有 Display 和该视图所有适用叠加录制结束，才向最终呈现交付输出；隐藏/跳过不产生输出。本轮证据是实际 command buffer 录制结果，不是 GPU Fence 已完成的生产者通知。
- Editor 仍拥有各自的 ImGui descriptor，但句柄和显示尺寸在同一视图、同一代际一起更新。UI CPU 先排队图像，GPU 合成时才消费；极窄 fitted image 与 GPU 使用同一可采样门槛，Resize 仍按面板请求尺寸推进。某个未排队的视图可跳过，不影响另一视图。若排队图像与实际录制输出不匹配，拒绝该次 ImGui 合成并保留窗口清屏，避免采样未写入或已退休的图像。
- Player 只采样和本轮 Game 输出匹配的已绑定 Set；缺少匹配输出时只清交换链，不发送已呈现回调。已合成的无相机 Game 仍可呈现 Overlay，但不报告有相机输出。附件/Descriptor 替换继续走 [原视图事务与 Fence](view-target-resource-transaction.md)，没有每帧重绑、读回或新等待。资产预览、UI 输入、渲染格式与图层顺序不变。

### 本轮验证

- SenTwinEditor / SenTwinPlayer Debug 构建通过；相关 CTest **16/16** 通过，包含独立 Player、发布与包内 Shader、预览、World/Overlay UI 和显示配置。
- RTX 3060 Laptop GPU 同步 Validation：浮点 HDR 高亮及透明混合、不同 EV 下 Overlay 固定色、World UI 深度遮挡、实际 Player 呈现 SPIR-V 的 sRGB 往返；Scene/Game 不同尺寸、六次交替替换、跳过及拒绝已退休来源。Vulkan Validation 错误为 0；另计两条 Steam Layer JSON Loader 消息。
- 实际 Player Renderer 在隔离隐藏窗口上连续执行两次 WSI Resize；下一次成功 Present 确认 Game 新代际。移除/恢复相机与原三组 256×256 Display 像素哈希、Draw 和阴影面数对照通过。未做 Editor 窗口视觉验收；双视图和退休验证来自真实离屏 GPU 夹具。
- 实际打包运行 12 秒，作者 Assets/Library 离线，Validation 层启用，正常退出且包哈希不变、日志无 VUID；包内 `view_display.frag.spv` 和 `player_present.{vert,frag}.spv` SHA-256 均与编译产物一致。证据：`build/sentwin/display-composition-{build,ctest,player-validation}.log` 与 `build/local-shadow-acceptance-40f7d656/player-smoke-20261201-230834/`。

历史记录如下；本节是当前代码的交接说明。

2026-11-08完整颜色/HDR契约、正式Mesh Alpha Blend像素、Release显示Pass耗时及实际HDR allocation requirements见
[最终自动收尾](pbr-final-acceptance.md)；不是完整Editor帧时间或HDR显示器输出。用户集中人工验收仍待反馈。

2026-11-04 IBL 接续见[正式渲染记录](ibl-rendering.md)：环境照明/背景沿原 HDR 与曝光顺序，UI 边界未改；
GPU 材质球也共用 IBL/显示，Model 缩略图和 CPU fallback 仍简化。下面未交付 IBL 的说明属于 HDR 基础批历史边界。

2026-11-03后续：[PBR直接光](pbr-direct-lighting.md)已将材质球接到同一显示Pipeline的原目标/Descriptor入口，HDR预览资源归原Preview预算和Fence退休；以下仍记录HDR基础批的交付时点。

2026-11-03。本批沿原 Forward/Render Target/Pass 编排接线，不改 BRDF、灯光相对强度、Chunk/LOD/Hi-Z、资产 UUID 或用户 Scene。
这不是标准 GGX/IBL、自动曝光或 HDR 显示器输出。

## 数据与兼容

Scene 是唯一作者权威：`ViewDisplaySettings { tone_mapping, exposure_ev }`。Scene v6 写入根 `display_settings` v1；
v4/v5 缺字段读取 `LegacyClamp, 0 EV`，不改灯色/强度，不自动保存。新建空 Scene 显式选 `FilmicFit, 0 EV`。
未知显示版本/算子、非有限或超出 [-16,+16] EV 拒绝读取；在替换 Scene 对象前验证。
Player Preflight、依赖收集、DataBuilder 和 Session 同步接受 Scene v6；旧 Player 原有版本上限会拒绝它，不静默猜测新字段。
材质和 Artifact 格式不变，不需要 Reimport、删 `.meta` 或清 Library。

Scene 工具栏的“显示”弹窗编辑 Game/Player 作者配置，走已有命令栈和唯一 EditSession：
拖动实时预览，结束一次 Undo，Escape/失焦取消，弹窗关闭提交，无变化不加历史；生命周期切换沿原取消规则。
显示配置不触发几何提取、模型重载、材质失效或逐帧保存。Ctrl+S 沿原 Scene 保存路径。
作者快照/候选 Scene/Play Stop 恢复和失败 rollback 携带该配置。
“Scene 视图曝光覆盖（不保存）”仅改变编辑器观察 EV，默认关闭，切 Scene 重置；不写 Game/Player 作者值。
本轮不引入第二份全局设置、环境配置或假 PBR 开关。

## 顺序、格式及编码

1. 原方向阴影深度。
2. 各自独立的 Scene/Game HDR 图：Sky、普通 Mesh、导入 Model/Chunk、原透明混合。
3. 全视图一次曝光和色调映射，写 display-linear RGB 到 sRGB 显示附件。
4. Grid（只读原深度）、World Space Canvas（Unlit，保留深度遮挡、不写深度）。
5. Scene 选择 mask/描边；Game Overlay UI（无相机时也正常初始化 HDR/display 并绘制）。
6. Editor ImGui/Overlay 或 Player fullscreen present，最终 sRGB 附件编码。

`VulkanOffscreenRenderTarget::supported_hdr_format` 依次检查 RGBA16F、RGBA32F 的 color attachment、blend、sampled、linear filter 能力。
不能满足则明确失败，不能降成 LDR 仍宣称 HDR。正式场景输出有限 [0,65504]，不在 1 处截断；alpha 仍为原线性 coverage。
目前 1x MSAA；原方向阴影和主深度格式、Hi-Z 历史不变。原透明 straight alpha 在 HDR 内混合；未解决既有统一透明排序/相交限制。

显示图为 RGBA8_SRGB。`VulkanViewDisplaySystem` Shader 输出 display-linear，不手工 gamma；
写附件硬件 encode，后续 ImGui/Player 采样硬件 decode，最终 sRGB 交换链再 encode。这是存储往返，不是重复 Gamma。
Grid/UI/选中色保持既有 display-reference 线性值，不参与曝光；字体 atlas/深度/alpha 不做 RGB 解码。
Sky 参与曝光，保留既有 Scene 编辑器中性天空与 Game 天空差异，不冒充环境 IBL。

交换链接受 BGRA8_SRGB 或 RGBA8_SRGB + SRGB_NONLINEAR（含表面允许任意格式的情况）。
无 sRGB 附件的设备本批明确报 Unsupported，不静默使用首个 UNORM 格式；
后备支持需要整页 UI 先线性合成再最终编码，本轮没有实施该额外窗口资源链。

## 算子与安全值

EV 是手动曝光补偿：倍率 `2^EV`，0=1，+1=2。不是 EV100 相机测光，不换算 lux/lumen。
`FilmicFit v1` 使用 Krzysztof Narkowicz (2016) [ACES Filmic Tone Mapping Curve](https://knarkowicz.wordpress.com/2016/01/06/aces-filmic-tone-mapping-curve/)：

`T(x) = clamp(x*(2.51*x+.03) / (x*(2.43*x+.59)+.14), 0, 1)`，逐 RGB。

这是 ACES 近似，不是 ACEScg、完整 RRT/ODT 或颜色管理；饱和色相偏移仍是已知限制。
当 x>1 用除以 x² 的等价有理式避免平方溢出。负辐射值置0，NaN/Infinity 置0，有限 HDR 上限65504；
GPU 另防御非法 EV 归0、有限极端 EV clamp 到[-16,16]。作者校验不接受这些非法 EV。
LegacyClamp 不套曲线，曝光后 clamp 到 SDR [0,1]；HDR 中间量仍保留，不宣称与旧 RGBA8 中间量化逐像素完全一致。

## 资源所有权与同步

Renderer 每视图持有原 HDR 目标和一个 display 目标；后者只借用 HDR 深度的 Image/View，不拥有或复制深度。
借用对象和深度 owner 在 Renderer 中有明确成员生命周期，不是全局资源表；display framebuffer 必须先于深度 owner 释放。
各视图一份 display pass/source descriptor。EV/mode 为命令局部8字节 push data，不跨视图覆盖 UBO，不分配 Buffer/Pipeline。
曝光不改尺寸或格式，不重建目标。显示 pass 无 DeviceWaitIdle、GPU 读回或主线程读盘。

HDR 写→fragment sample、显示写→UI/present sample、共享深度 attachment load/read 均有 render pass 外部依赖；
LOAD 与 CLEAR 兼容 pass 保持一致依赖，Model 中途恢复 pass 不改变原策略。
沿原 graphics queue 顺序复用视图目标，并显式覆盖上一帧采样、当前附件读写的 stage/access。
本批没有把 UBO 帧槽误当成 RT 帧槽隔离，也未新增每帧全局等待。

Viewport resize 沿原 debounce 和 frame fence 安全点：退休 ImGui descriptor→等待既有帧用户→释放借用 framebuffer→
重建真正变化的 HDR/display→安全更新 source descriptor 和 ImGui handle。旧句柄不在途销毁。
Swapchain recreate/shutdown 沿原全局安全点；仅保留这些原有事件级等待，不把它们宣传为完整异步 RT 退休。
Player present 采样 display 图，Shader 进入 CMake 编译、staging、Editor 发布列表、包校验和启动必需检查。
Preview 服务未改为第二套 HDR 引擎；材质球/Model 缩略图的显示统一留待后续共享 PBR 预览批次，不能当本批 Scene/Game 截图等价物。

## 验证记录

- `build/sentwin/hdr-final-build.log`：SenTwinEditor、SenTwinPlayer Debug、CompileShaders 及相关回归目标成功。
  原 Editor 构建依赖的 ScriptCore/ScriptHost/ScriptCompiler/ScriptTests Debug 构建成功，0 警告/错误；公开脚本 ABI 不变。
  随后的 `hdr-noop-resize-build.log` / `hdr-last-build.log` 是“不变尺寸不重建显示图、无Grid不提交空pass”的收尾原生重建记录。
- `hdr-final-ctest.log`：10/10 相关 CTest 通过，9.95 秒，0 跳过：ViewDisplaySettings、ViewDisplayValidation、
  PlayerDataBuilder、PlayerBuildService、PlayerStartup、PlayerBuildPreflight、SceneRestoreTransaction、PointLightValidation、
  RuntimeUIRotationValidation、WorldUIRenderValidation。不是全仓库测试通过声明；历史 Inspector 回归不借本批改基线。
- `hdr-format-ctest.log`：另2/2通过（ModelDeleteLifecycle、PlayerDependencyCollector），0.68秒；
  Scene v6没有破坏保存层级/删除Undo或真实依赖收集，累计12项相关测试。
- 最终合并运行 `hdr-all-last-ctest.log`：**12/12通过，9.51秒，0跳过**，含Unicode Scene文件名修正后的配置测试。
  `hdr-settings-last-build.log` 是该测试最后一次增量构建记录；最终原生为 `hdr-last-build.log`，退出码0。
- `hdr-repeat-ctest.log`：显示配置和显示 GPU 两项各重复5轮通过，3.79 秒；不是10个不同测试。
- `hdr-gpu-final-ctest.log`：真实 RTX 3060 Laptop，选择 VkFormat 97（RGBA16F），display RGBA8_SRGB。
  HDR 清屏 (2,8,16)，透明 (8,4,2,.5) 在浮点附件实际混合读回 (5,6,9)，证明不是先截断再 tone map。
  测试使用原 RuntimeUIRenderPass 作为受控透明几何夹具；生产 World/Overlay UI 本身仍只在曝光后绘制。
  EV0/-4 双视图、Game固定+1、sRGB encode→sample decode→encode、Overlay 固定色、World UI 原深度遮挡、
  32×32→48×24 resize、三份连续提交无中间 CPU wait、NaN/Infinity/负值/±16EV均通过像素或同步断言。
  GPU fixture 的 synchronization Validation 错误0；另有2条既有 Steam Layer JSON 缺失的 loader 环境报错，未屏蔽。
  这些是正式显示 Shader/RT/UI 测试；identity present 边界对照不冒充独立 Player Shader 的逐像素 readback。
- `ViewDisplaySettingsTests` 还验证单次拖动历史、Undo/Redo、取消/无变化、过期 Scope 拒绝、Scene v5兼容/v6保存重开、
  坏显示配置不替换当前值；真实 Play restore transaction 覆盖作者配置恢复和 runtime rollback。
- `PlayerDataBuilderTests` 采用 Scene v6/FilmicFit/+2.5EV，正式收集、复制、Manifest 完整性、迁移发布目录后 Player Session 加载保留配置。
  新 Shader 在构建输出、Player staging 与实际发布包 SHA256 一致：
  `49DF8FA9E57DB07CD41B062514B1E84000BC617632E2491DEAC42756B35BD3F6`。

### 实际独立 Player 和保留项

通过已有 PlayerBuildService 测试驱动新增 `--hdr-display` 隔离夹具，不使用用户 Scene/模型：

```powershell
build/sentwin/Debug/SenTwinPlayerBuildServiceTests.exe --hdr-display E:/Dev/NexusEngine E:/Dev/NexusEngine/build/hdr-a1
```

该目录必须不存在；夹具生成源 OBJ，经生产导入器生成2个Chunk并由两个实例共享，还含普通 Mesh、共享 `.mat`、红点光/蓝聚光。
作者 Scene v6 为 FilmicFit/+1.5EV；正式发布服务/包内 Shader/.NET 完成，Session 校验该配置。
包在 `build/hdr-a1/Player`，构建记录 `hdr-package-short-path.log`。
最后两个编排收尾改动后再次由正式服务发布 `build/hdr-a2/Player`，`hdr-final-package-build.log` 成功；
Scene v6/曝光及真实包加载检查仍通过。a2 的 SenTwinPlayer.exe 与最终 Debug 输出 SHA256 同为
`7F2F28EE291ED802F38B42D54714A777D1F558EAEBC3EF4F075D7B65647AF574`；a2 未再次启动桌面窗口。
通过 computer-use 直接启动其中 SenTwinPlayer.exe，截图观察到真实受光地面、Cube 和两个导入实例。
实际 runtime trace：`C:/Users/HongMilo/AppData/Local/SenTwinPlayer/6c1a7469-4767-7793-2b7d-5955c8961ef9/Logs/SenTwinPlayer-20261103-100350.log`，
启动路径为包内 `Data/Assets/Scene/0.scene`；有 PrimitiveDraw=2、ChunkIndexedDraw=1、两Model/ResidentChunk=2、PendingChunk=0的记录。
其 Debug Validation layer 已启用，但没有独立捕获该窗口的完整 stderr，不能把离屏fixture的“Validation 0”移记给整个 Player 窗口。

窗口 resize/正常关闭的自动输入被 computer-use 的用户输入保护两次拒绝，因此停止自动输入、当时保留窗口供用户继续操作。
收尾只读检查确认进程已退出；日志在228206个呈现帧后记录 RuntimeBehaviorWorld stopped、PendingTextureUploads=0、
Project close 与 GPU cleanup（ExternalReferences=0），可确认实际走到了正常清理阶段。
未捕获桌面进程退出码，也未完成受控自动 resize/关闭操作，不能将这些未执行操作写成通过；resize/在途/释放由独立 GPU fixture 验证。
桌面运行在上述两个编排收尾改动之前；最终源码另完成重新构建，未强行操作用户正在使用的窗口来冒充最终桌面复测。
截图不是计量截图，不以窗口日志 FPS 声称 Release 性能收益，更不因此宣告旧空 Scene FPS 问题解决。

另一次较长输出根 `build/sentwin/hdr-display-acceptance-20261103` 发布返回 `Package copy failed`，没有发布半成品 Player；
原记录 `hdr-package-build.log` 和生成的隔离 Project 保留。改短路径成功，但未定位为具体 Win32 路径上限原因，
也未在本批顺带修改通用打包复制器；**长输出路径发布仍是已发现、待定位的限制**。

未执行：完整 Editor 桌面 Scene/Game 同时显示与控件自动化、全部工业透明/描边像素矩阵、多驱动、无sRGB表面的后备路径、Release性能。
本批按用户要求无需单独手验，直接光PBR完成后集中测试。GGX、IBL、自动曝光、Bloom、HDR显示器输出和预览统一均未宣称实现。

# SenTwin PBR 工作流收尾与集中手动验收 B

2026-11-30 更新：[基础 PBR 工作流](pbr-foundation-workflow.md)补齐 Normal/AO Strength、环境状态和新版独立验证工程。以下 11-04 / 11-08 为历史测试与功能边界。

2026-11-08自动收尾、33项定向CTest、真实GPU Validation、Release局部Pass/预计算峰值及剩余验收见[最终记录](pbr-final-acceptance.md)。
本次新隔离项目为`build/pbr-b63c2555/Project/PbrLab.project`，包为同根`Player/SenTwinPlayer.exe`；
下文11-04包与桌面观察保留为历史证据。**用户手验A/B尚未反馈，不能自动标记通过**。
扩大Inspector回归另有3项历史失败仍复现（合计36/39通过），不是整个工作流自动验收全绿，具体阻碍见最终记录。

2026-11-04。复用原材质Inspector、Asset/Registry、预览服务、Scene命令与正式Player发布。
未修改用户原项目/Scene，未清理Library/删除.meta/全量Reimport，未暂存、未提交。
这不是工业模型性能验收，不宣告原空Scene FPS问题已经解决。

## 当前交付

| 控件/输入 | 正式作用与范围 |
| --- | --- |
| Base Color / Opacity | 场景线性RGB因子；Alpha为覆盖率，不执行sRGB解码；Mask/Blend规则保留 |
| Metallic | 0..1；介电F0=.04到金属BaseColor镜面，金属漫反射随模型减少 |
| Roughness | 作者0..1保留；正式求值最低.04，GGX alpha=r²；不回写旧0值 |
| Normal | 线性数据，绿色+Y，独立UV0/1和Transform；缺失平坦法线；不新增无效果Strength |
| AO | 仅间接漫反射；不压暗直接光、镜面、自发光；Strength仍固定1 |
| Emissive Color / Intensity | 线性HDR颜色×非负线性倍率×可选sRGB贴图；无贴图因子1，强度0关闭；乘积≤65504 |
| Alpha/Double Sided/UV | 原真实支持范围不变，MR取B/G，分离标量取R，不猜通道或改共享导入配置 |
| 环境与显示 | Scene保存环境UUID/gain/yaw/背景；EV和FilmicFit/LegacyClamp单独分组，沿原Undo/Redo |

Emissive大于1的辐射值保留到HDR显示变换。它不受AO/直接光阴影影响，**不代表Bloom、照亮邻物或GI**。
原独立资产现在写`.mat` v3，兼容v1/v2；旧无贴图发光默认为0，旧有Emissive图为白色/强度1，原UUID不变。
只有显式内容提交才保存，不批量升级旧文件。格式细则见[材质格式](material-format.md)。

已有导入`.material`的emissive因子经`ModelInstanceMaterial`和原材质descriptor UBO接通；二进制格式、Push/Instance布局和脚本ABI未改。
此前被忽略的导入因子开始生效，不是灯光单位/衰减迁移，不强制用户重导入或重调全部旧材质。
只读材质显式复制现在也能保留该因子；新副本获得新UUID，不自动改原对象绑定。

原编辑协调器处理激活Before、实时草稿、结束提交、Escape取消、无变化不保存和保存失败重试。
材质内容发布影响全部共享引用，不推进Scene作者命令历史；对象绑定和环境/显示设置才走原Scene命令。
**材质资产内容Undo仍未实现**，不能把Ctrl+Z绑定Undo冒充资产编辑Undo。

## 环境选择、导入和失败恢复

原Display弹窗复用EditorPicker选择已登记Environment Artifact，提供清除、注册HDR源选择、导入状态/错误、显式重试。
UUID文本入口仍保留；选择器重新校验当前Project Registry，不将路径作为资源身份。
导入源限本Project已登记的`.hdr` Radiance RGBE；其他HDR/EXR变体、普通源图缩略图是否可显示，不等于环境导入能力。

`EnvironmentImportCoordinator`只拥有一个显式Project操作：UI排队，原Project泵启动已有EnvironmentImportJob；昂贵解码/预计算在worker。
原Registry后台保存未完成时，提交保持Publishing并轮询，不等待GPU、不并发修改非线程安全Registry。
完成后沿原多文件原子发布和回滚，再在主线程接收根+四图的窄索引通知，不扫描全Project或Reimport模型。
失败保持稳定，面板可见/每帧pump不会重试；只有明确重试启动新代际。Project token/Generation过期或关闭则取消/drain，不发布旧结果。

导入不自动修改Scene绑定；新环境需点“使用已导入环境”或Picker选择。
已有环境同源重新预计算仍保留根UUID，因此所有已引用该根的Scene会自然收到内容代际变化，这是共享资源更新，不是隐式改绑定。
环境导入/预计算磁盘操作不进入Scene Undo；环境UUID、gain/yaw/背景、曝光和显示算子的修改才进入原命令。

显示GPU Loading/Resolved/Failed及技术原因；“重试环境绑定”只重读/验证/上传已有产物，不运行预计算。
该请求带Scene runtime scope和UUID，Renderer核验后推进单调请求代际；旧CPU结果不能被新请求接收。
确定性失败不自动循环，Missing UUID不清空。同Scene切换等待时保留旧完整环境，终态失败用原简单回退；跨Scene不沿用错误环境。
静态全局IBL不感知墙壁，AO不是GI，也未增加局部镜面遮蔽/反射探针。

## Preview、预算和GPU生命周期

正式GPU材质球仍使用固定中性常量环境C=.18、固定灯/独立相机、0EV/FilmicFit；共享正式颜色、HDR、GGX和IBL函数。
Inspector明确标注其并非当前Scene光照；Scene任意灯/阴影变化不要求预览逐像素一致。
Model缩略图仍是简化独立Shader，CPU材质fallback仍近似，不冒充正式IBL输出。

固定环境生成器与Preview Key共用`PreviewEnvironmentProfile`版本；`MaterialPreviewProfile`把环境版本、显示算子/EV、渲染配方
折入已有`preview_settings_generation`，原content_generation和相关贴图dependency_generation仍独立生效。
结果仍须匹配完整Key、请求代际与Project token；Inspector切换目标/Cancel的旧结果不能覆盖新状态。
没有新建独立TextureManager、预览引擎、GPU缓存或隐式材质实例。

原单请求/准备/队列/CPU缓存/GPU上传/驻留预算、Inspector优先、稳定Failed、显式重试、消费者宽限和取消规则保留。
自发光因子是原材质UV UBO的附加值，进入同一不可变descriptor key；相同参数复用，不创建新pipeline/image或重载模型。
拖动时可产生原机制下的短期UBO/descriptor，旧值沿原300帧冷却+在途窗口退休，每次最多检查64项/释放16项。
这不是“完全零分配”承诺；回归检查连续1000个不同值下条目数<400，冷却后只剩1个永久默认descriptor。
GPU环境/预览图片继续由原TextureSystem/UploadQueue/帧槽pins与Handle退休管理，不增加逐帧DeviceWaitIdle或回读。

## 示例项目和实际发布

最终保留的专用项目：

```text
E:/Dev/NexusEngine/build/pbr-00a1c8cf/Project/PbrLab.project
E:/Dev/NexusEngine/build/pbr-00a1c8cf/Project/assets/PbrSample.scene
E:/Dev/NexusEngine/build/pbr-00a1c8cf/Player/SenTwinPlayer.exe
```

内容：3行金属度0/.5/1 × 5列粗糙度.04/.28/.52/.76/1球阵列，中性灰与RGB参照，平坦/倾斜法线，HDR Emissive，
方向/点/聚光各一盏，非对称自有RGBE静态环境，Overlay/World UI对照；另含共享灰材质Cube和两个共享导入Model实例。
导入平面后移，避免遮挡前排球阵列。每次生成新隔离目录/新UUID；不会向用户项目添加示例或复用用户Scene。

生成器为`PlayerBuildServiceTests --pbr <workspace> <不存在的输出目录>`，通过正式Preflight/DataBuilder/BuildService发布。
CTest `SenTwinPbrPlayerPublicationTests`创建短路径隔离夹具，保留输出，并用包内SPIR-V运行正式Mesh GPU像素回归。
包内资源：24个材质（含导入材质）、1个Model、3个Builtin Mesh、6个Texture、1个Environment、1个Scene。
6个Texture是4个环境产物（含LUT）和2个法线对照；无`.hdr`/`.meta`或Editor专用环境预览资源。
源HDR、法线像素与primitive均是项目自有数学测试数据，`PBR-RESOURCE-LICENSE.txt`在项目和`Data/Licenses`记录来源；
没有Unity/Infernux/来源不明第三方资产。固定预览资源来源见[授权记录](third-party-assets.md)。

Player通过Scene环境UUID收集真实闭包，只使用包内Artifact/LUT/SPIR-V和配置，不访问作者HDR绝对路径，不运行Editor导入或预计算。
夹具发布后临时移开**该隔离项目**Assets/Library，PlayerSceneSession仍能加载并验证环境四图；随后恢复，留作手验。
这不是清用户Library，也不是以fallback掩盖漏包。

实际发布发现并修复两处旧缺陷：

1. Preflight将全部UI数据版本限制为1，误拒绝已有World Canvas v2；现在复用Scene的Canvas读取/校验，仍拒绝非法参数和未来版本。
2. 双层staging的长目录名使.NET的`System.Runtime.InteropServices.RuntimeInformation.dll`复制路径超限。
   只缩短内层临时basename，仍在原同目录/同文件系统，排他创建/原子rename/回滚和包内路径不变；碰撞安全失败、不覆盖已有目录。
   正式发布回归已覆盖实际.NET长文件名。**不承诺任意长的最终用户路径都已支持**，未扩展为全仓库长路径重构。

## 自动证据和未测项

- `build/sentwin/pbr-workflow-final-ctest.log`：**28/28通过，48.95秒，0跳过**，不是全仓库测试声明。
  覆盖材质v3/旧格式、真实文件失败保旧值、编辑协调/共享Preview/Cancel、环境导入/稳定失败/显式重试/token取消、
  ModelInstance、Scene显示保存/Undo、Player收集/预检/发布/离开源目录加载、原预览预算/消费者/旧代际、UI、托管与ABI。
- 正式RTX3060 Laptop GPU：HDR自发光(4,2,1)，带/不带贴图、AO隔离，金属/非金属、GGX粗糙度Mip模糊、环境旋转，
  indexed/instanced/indirect、材质球相机/HDR显示、缺失真实环境文件后2000次轮询不重试、显式重试恢复、旧代际和帧槽退休。
  GPU夹具均Validation错误0；每个进程另有2条既有Steam Layer JSON缺失loader消息，未屏蔽或算作通过的Validation。
- 自发光1000次值变化的真实descriptor/UBO创建、缓存复用、≤64检查和冷却回收由TextureMaintenanceValidation覆盖；
  原Preview预算/失败抑制/取消回归未放宽。不是工业模型性能或Release测量。
- Editor/Player/Shader和原ScriptCore/Host/Compiler/Tests Debug构建成功；公开Native/Managed ABI未变，ABI和托管生命周期测试通过。
  构建日志：`pbr-workflow-delivery-build.log`、`pbr-workflow-staging-build.log`、`pbr-workflow-last-build.log`、
  `pbr-workflow-fixture-last-build.log`，最后UI文本增量构建`pbr-workflow-i18n-build.log`。
- 发布路径、闭包和包内Shader像素记录位于`build/pbr-00a1c8cf/{publication-result,published-shader-validation}.txt`。
  最终包与构建输出Player SHA256一致：`D770D2C0E8F01B82E73E71ED372F0921BE40257AC8202A2F6231EBA16FB04121`；
  mesh.frag.spv一致：`3B929F9CC29BA8BE06597376A285EEAAAEE3575E277A7214716FFA18F5ABE9DC`。

已用computer-use实际启动`build/pbr-1cb82b28/Player/SenTwinPlayer.exe`，截图观察球阵列、颜色/法线、自发光、环境背景与两类UI，
实际Trace有24个Primitive draw、2个Model/2个Resident Chunk、PendingChunk=0、Texture pending=0/failed=0。
运行日志：`C:/Users/HongMilo/AppData/Local/SenTwinPlayer/dea10125-4f99-77dc-e1e6-298abd4f47e0/Logs/`。
该包Player/Shader与最终输出hash一致；最终示例仅将导入平面后移，未再次操作桌面窗口复测该布局。
正常关闭输入被computer-use用户输入保护拦截，因而停止自动输入、保留窗口供用户接管；未确认桌面退出码/完整关闭。
桌面Debug启用了Validation layer，但未单独捕获其完整stderr，**不移用离屏夹具的Validation 0给整段桌面运行**。

早期`pbr-workflow-publication*.log`保留UI版本、长路径等失败证据，不当成最终通过；最后合并CTest和保留包记录为准。
未执行：完整Editor新控件鼠标回归、最终布局桌面复看、跨驱动/平台、长期压力和Release性能；这些不能从离屏测试推断通过。
仍未支持：材质资产内容Undo、Normal/AO可编辑Strength、Model真实材质缩略图、完整MikkTSpace、局部探针/几何遮蔽/GI、
自动曝光/Bloom/HDR显示器输出、高级材质、Shader编辑器/Shader Graph。

## 一次集中手动验收 B

只在上述隔离Project操作，或先复制该Project；不要改用户原Scene、删.meta、清Library或全量Reimport。
如旧测试Player窗口仍打开，可由用户正常关闭；不需要反复逐步反馈。

1. 用最新SenTwinEditor打开`PbrLab.project`，在Project打开`PbrSample.scene`。观察Game相机与Scene视图，球阵列按列越来越粗糙，
   上行更金属；前排含中性灰、平坦/倾斜法线、RGB和自发光，绿色World/Overlay UI应清楚可读。
2. 选择独立`.mat`，连续调Metallic/Roughness、BaseColor、Emissive Color/Intensity（例如0→8）。拖动即时更新、结束保存；
   拖动中Escape应恢复Before；无变化不产生额外保存。材质球是固定中性IBL/0EV，不要求与当前Scene光照相同。
3. 编辑`Neutral Gray.mat`应同时改变灰球与`Shared Gray Instance`。用Inspector Picker/拖入替换**单个对象的绑定**，
   Ctrl+Z/Redo仅恢复绑定，不撤销材质文件编辑、不创建/删除隐藏副本。导入Model保持源产物只读，显式可编辑复制获得新UUID。
4. Display中选择/清除环境，调gain和Y旋转；选择Environment背景时天空和反射方向应一致。临时输入不存在UUID应保留身份并稳定回退，
   不逐帧重试。恢复Picker选择后可恢复；“重试绑定”不执行预计算。导入`Environments/Studio.hdr`检查状态/原因，需显式“使用已导入环境”；
   同源根UUID不变，已引用该根的内容更新会自然生效。
5. 调EV -2..+2及显示算子，World/Overlay UI、Grid和描边不应被曝光。分别Undo/Redo环境/显示手势；
   打开Scene View查看EV覆盖，不应修改Game/Player作者EV。
6. 保存Scene（材质结束编辑已自动保存），关闭重开隔离Project，确认材质UUID、绑定、HDR自发光、环境与EV保留。
   资产内容Undo未实现，不把该限制误判为绑定Undo失败。关闭项目/切换另一Project时不应再显示旧环境或旧预览结果。
7. 用既有Build Settings发布到一个**新的空输出目录**，或直接运行保留的`Player/SenTwinPlayer.exe`。可把整个包复制到源码树外运行，
   检查相同场景/资源与UI，再正常关闭；不要只复制exe。最后一次性反馈画面、步骤和相关Console/Trace异常。

完成后暂停等待这一次验收B，不自动扩大到下一批渲染功能。

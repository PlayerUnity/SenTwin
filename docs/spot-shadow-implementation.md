# SenTwin 聚光阴影与集中手动验收 A

当前接续（2026-11-13）：Point已接生成/正式采样；[混合回归、Release测量、独立Player及集中手验B](local-shadow-final-acceptance.md)已补。
以下是11-11聚光批的历史范围，不代表当前“没有点光阴影”；用户人工B仍待反馈。

2026-11-11。只接聚光，点光没有进入深度绘制或正式阴影采样。
保留原工作区，不暂存、不提交，不修改用户Scene、不清Library、不重新导入用户模型。
本文区分自动GPU回归和用户人工验收，收到反馈前后者始终为待验收。

## 实际路径与所有权

- `SpotShadowView`复用既有光源世界-Z约定、完整祖先变换及非法Transform校验。
  RH透视、设备ZO常规深度、投影Y翻转一次，FOV为Outer全角、aspect=1、far=Range。
  near=max(0.0001,min(0.05,Range*0.01))且必须小于far；非有限/奇异输入不发布有效阴影。
- `VulkanSpotShadowSystem`是Renderer拥有的窄协调层，复用`VulkanLocalShadowResources`固定四Spot槽、身份及Fence退休，
  不创建模型/纹理权威。每个渲染帧在方向阴影后、Scene/Game HDR前最多更新四个Spot深度Pass；不节流旧矩阵。
  两视图共享灯视图/深度图，各有独立acquired-image UBO与当前选灯映射。
- `SpotShadowGeometry`从已解析的完整SceneRenderData收集，不从主相机VisibleDrawList收集。
  复用`ShadowCasterCollector`按光视锥保守裁剪；key包含对象、Mesh、Chunk、node、submesh、mesh binding，避免共享Mesh不同节点漏投影。
  同一binding的Chunk bounds只挂在首个submesh range；后续空bounds range不能再次当整体Mesh重复投影。
  普通Mesh用原VulkanMesh，Model用原实例材质覆盖、原GpuMesh；Chunk用实际page buffer/offset/range。
  不加载模型、不产生Chunk Demand、不强制LOD0、不轮询全部上传状态。
  分页几何只用cached Resident Chunk的最粗有效已驻留表示；完整indexed回退按已就绪整体绑定判定，不能用分页Chunk状态误拒绝整体上传。
- `VulkanSpotShadowDepthPass`复用原资源后端/RenderPass、原52B Vertex；80B实例数据包含model及Alpha参数。
  普通CCW、镜像CW、作者DoubleSided no-cull三条预建Pipeline，不全局关闭剔除。
  65536实例为四灯合计的单帧上限，超限清图且关闭受影响灯阴影；不发布半份Caster集合。
  每原frame-fence槽持久mapped实例Buffer约5MiB（80×65536），双帧约10MiB；不是逐次调参分配。
- 原深度后端依赖扩展到early/late depth写与fragment读，覆盖初始化clear、再次绘制及跨帧采样；没有新增全局等待。

## 材质与正式采样

`material_alpha.glsl`共用正式BaseColor的UV0/UV1、mat3 UV变换、opacity×alpha和Mask cutoff。
Mask只请求已有TextureSystem的BaseColor，不加载无关Normal/MR贴图；alpha未就绪/缺失时整盏灯阴影失效，
不将白色回退当成实心挡板。Blend首版不投影，不支持半透明或彩色阴影。

正式`material_surface.glsl`只在对应Spot的直接贡献中乘visibility：

```text
clip = worldToShadow * (worldPosition + geometricNormal * normalBias, 1)
receiver = clip.xyz / clip.w
visibility = mix(1, average_3x3(receiver.z - depthBias <= sampledDepth), strength)
spotDirect = existingBRDF * existingDistanceWindow * existingCone * visibility
```

Depth Bias为接收端投影ZO偏移[0,0.05]；Normal Bias为世界单位[0,1]；Strength为[0,1]。
不是光源功率、法线贴图强度或raster slope bias。固定3×3手动PCF，nearest/raw深度texelFetch，
接收点视锥外、w近零/非有限、无映射/失效槽位均全亮；越界tap算全亮，不clamp暗边形成黑框。
方向光、其他Spot/Point、IBL和Emissive不乘此visibility，灯原强度单位/距离窗/锥形及BRDF不变。

Camera set0追加binding9的512B UBO及10..13四张2D图，静态分支，不依赖descriptor indexing。
原正式材质6图+方向2图+环境4图+Spot4图=16 fragment sampler/image；初始化核对设备限制。
无阴影记录也绑定有效fallback与零映射；深度Pass不可用时保留照明。必需UBO/sampler分配失败走原初始化异常处理，
不能继续绘制未写入的静态descriptor。图分配失败仍由原池保旧/关闭，稳定失败不逐帧重分配。

## 生命周期、编辑器与C#

四个Spot资源槽仍按稳定对象/组件身份排序仲裁；超预算只关闭阴影，不关闭灯照明。
资源池owner、Scene scope/lifetime、slot generation、内容代际分别校验；每帧先清ready，再发布完整当前深度。
无Caster、非法灯、alpha缺失或超实例预算不沿用旧影子。分辨率分配失败可继续使用旧完整尺寸，Inspector显示实际尺寸与回退说明。
GPU图及Descriptor按真实已完成Fence epoch退休，不用经过帧数猜测，也不增加逐帧DeviceWaitIdle/读回。

Renderer的准入使用Runtime/Inspector修改后的最终快照，而非帧开始的旧资格。
若UI在原camera上传后更改灯光代际，仅此时补发camera/灯UBO，不重复Runtime Tick；正常无变化帧不重复上传。
协调器另拒绝不匹配scope/lifetime/content generation的准入token，防止旧矩阵/旧组件资格用于当前直接光。
GPU的原Shadow计时组包含方向及Spot深度，而非只计方向后遗漏新增Pass；未将计时能力冒称实测性能。

Spot Inspector沿原Property Registry/连续编辑事务/快照/Scene/Prefab保存；新增状态是只读值，不保存GPU句柄进Scene。
显示生效/预算不足/失败/无就绪Caster/缺Mask等原因、实际尺寸、Near/Far、Caster/Draw计数。
“查看聚光深度图”只在该面板可见时注册/续用GPU图Descriptor，最多32个含退休ticket；关闭后Fence完成即可回收。
红通道是投影深度，不是线性距离/灰度距离；无逐帧GPU读回。
窗口重建先在原GPU安全点释放debug Descriptor再重建采样器；关闭时先清回调与ticket，再释放资源。

C#继续使用已有`SpotLight.CastShadows/ShadowStrength/ShadowBias/ShadowNormalBias/ShadowResolution`和ABI8追加操作，
本轮不改ABI版本或布局。Runtime Mutation校验Scene/Play/epoch/组件identity；旧句柄在删除、Stop及换Scene后拒绝，
运行参数不写回编辑Scene或Undo。
材质球/Project缩略图不引入Scene局部阴影；原固定材质预览策略保持不变。

## 自动验证与边界

测试覆盖投影near/far/Y与非有限/镜像/小Range，光视锥/跨节点子网格身份、旧内容驻留拒绝；
真实Vulkan使用正式深度和正式mesh接收Shader，覆盖Cube/平面、移动/旋转、CCW/CW/双面、UV0/UV1/偏移Alpha纹理、
Mask cutoff/缺图、Blend排除、Depth/Normal Bias、Strength、视锥外/w零、多灯隔离、双视图与空图。
生产协调器测试包括真实Assimp两Chunk、共享实例、完整indexed与分页range、Chunk释放后不重请求、四槽/五灯仲裁、Scene拒旧。
保留原方向阴影、PBR/IBL/HDR像素和配置/脚本/发布回归，不以Shader编译成功代替像素验证。

最终证据（2026-11-11）：

- `build/sentwin/spot-shadow-last-ctest.log`：24/24通过，34.41秒，0跳过，包含Managed fixture。
  包含Scene/Prefab配置与命令、真实C#旧句柄/Stop/换Scene、Player启动/构建/预检/包内Shader、PBR、方向阴影和本轮Spot CPU/GPU回归。
  前轮`spot-shadow-final-ctest.log`亦24/24、34.53秒；追加多submesh去重后重新跑整组，而非借用旧结果。
- `spot-shadow-final-source-build.log`：Editor/Player Debug、正式ManagedDistribution及环境/发布目标退出0，托管0警告/0错误。
  `spot-shadow-last-caster-build.log`：最后Caster修复后Editor/Player、生产GPU夹具、Collector/Prefab及发布目标重建退出0。
  `spot-shadow-fixture-build.log`记录专用示例发布夹具构建成功。所有新Shader已编译并进入正式打包清单。
- RTX3060 Laptop：生产深度/接收像素、生产协调器/真实Model两Chunk/分页range及包内Shader的Validation errors均为0。
  两条既存Steam Overlay/Fossilize JSON缺失loader消息单独保留；不是应用Vulkan Validation错误，也没有屏蔽。
  `spot-shadow-packaged-gpu-final.log`直接使用最终Spot包的`Data/Shaders`，不是回落源码Shader目录。
- 最终隔离项目/包：`build/spot-shadow-acceptance-20261111-c/{Project,Player}`。
  11个GameObject，含开启阴影的Spot、Point、原方向光、Ground、Cube/镜像Cube、两个共享导入Plane、Mask Card/Blend Card。
  checker为项目自有数学图案；`.texture`、材质、模型Artifact、两份Spot SPIR-V及CC0夹具资源声明均在Manifest闭包内。
  `spot-shadow-acceptance-publication-final.log`记录真实构建服务发布、包内SceneSession加载及共享材质/HDR配置检查，退出0。
- `spot-shadow-player-smoke-final.log`：最终独立Player从包外工作目录运行12秒，原生Vulkan/Validation开启，无ImGui；
  正常WM_CLOSE、退出0，包内全部文件SHA256不变。证据为上述根目录`player-smoke-20261111-232952`的stdout/stderr/trace。
  这是进程/渲染/关闭生命周期smoke，**不是用户视觉验收或性能样本**。

专用示例第一次发布被安全路径检查拦截：夹具先追加License根、后续又覆盖根列表。
仅修正夹具的显式输入白名单顺序，没有放宽生产路径校验；失败输出`spot-shadow-acceptance-publication.log`和首次目录保留。
先前11-08的17项不能作为本轮结果。
中间失败日志保留：首轮错误include、编译时接口切换导致的旧obj链接失败，以及新增夹具的UV矩阵列/亮度样本问题，
修正后必须重跑；异常退出测试中的未显式shutdown资源消息不作为生产生命周期通过证据。

限制：仅当前驻留几何，没有阴影专属预加载/完整模型覆盖保证；Blend不投影，Mask缺图时整灯关闭阴影；
固定PCF，没有PCSS/面积软影/静态阴影缓存；原方向深度仍无完整Mask过滤，不声称本轮顺带修好方向Mask。
点光阴影未实现；没有工业大模型、Release性能、跨驱动或用户桌面视觉通过声明。

## 集中手动验收 A（一次，待用户反馈）

使用`E:/Dev/NexusEngine/build/spot-shadow-acceptance-20261111-c`下的隔离Spot示例和对应Player包，不打开/修改用户原Scene。

```powershell
& 'E:/Dev/NexusEngine/build/sentwin/Debug/SenTwinEditor.exe' --project 'E:/Dev/NexusEngine/build/spot-shadow-acceptance-20261111-c/Project/LocalLighting.project'
```

1. 用本轮Debug Editor打开隔离`Project/LocalLighting.project`及`Assets/LocalLighting.scene`；等模型加载完成。
   同时显示Scene/Game。选`Spot Shadow`，确认“投射阴影”打开、实际分辨率1024及“聚光阴影生效”。
   地面应有Cube遮挡；关闭/开启该灯阴影时，仅该灯贡献的遮挡变化，原红色Point和方向照明仍在。
2. 移动Cube/两个Imported Plane、旋转/移动Spot，确认影子随之变化。让Caster移出Scene相机但仍位于灯锥内、观察Game中的地面；
   阴影不应因仅主相机看不到Caster而消失。模型仅驻留部分Chunk时按上述边界判断，不要求自动加载完整模型。
3. 调Depth Bias（例如0、0.001、0.005）、Normal Bias（0、0.02、0.1）、Strength（0、0.5、1）及256/512/1024。
   查看深度图后关闭；不应留下旧图、大片边缘黑框或崩溃。拖动一次后Undo/Redo应一次恢复；GPU状态不写入Scene。
4. 复制Spot成五盏并打开阴影，选中各灯检查：最多四盏获得阴影预算，被淘汰灯仍照明；禁用/删除一盏后槽位可复用。
   示例已有`Mirrored Cube`、双面`Mask Card`和`Blend Card`：对照正常投影，棋盘Mask应按孔投影、Blend不投影。
   对照Mask时先关闭方向光投影，隔离其原有Mask限制；再恢复方向阴影确认两灯贡献独立。
5. Play/Stop检查作者配置恢复；切空Scene不能残留旧影，返回后恢复。C#运行调参和旧句柄已自动回归，不要求为手验另写脚本。
   临时试验不保存原始示例；保存恢复如需人工确认，请在隔离项目另存副本。重开原始`LocalLighting.scene`恢复初始状态。
6. 启动`E:/Dev/NexusEngine/build/spot-shadow-acceptance-20261111-c/Player/SenTwinPlayer.exe`，对照**原始示例**的Game画面；
   随附包不会自动包含刚做的临时编辑，需重新发布才会更新。最后正常关闭。反馈任一异常及对应步骤即可，
   不需要每步单独反复提交反馈。本轮暂停，收到反馈前不推进点光。

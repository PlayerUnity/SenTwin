# SenTwin 方向光 Alpha Mask 阴影

## 2026-12-01：相同材质、三灯隔离接收像素

在既有 `DirectionalShadowMaskValidation.inl` 补测试，未修改生产 Shader、阴影管线或设备门槛。隔离工程使用自有不透明对照、同一 2×1 孔洞 Alpha（左 64、右 192）及真实 Assimp 导入卡片，分别验证普通 Mesh、导入整体 indexed 回退和两个实际分页 Chunk。导入几何使用同一可编辑 Mask 材质，正式 Shader 对照从 ModelInstance 当前槽位解析材质。

- 同一孔/实心区域在 RTX 3060 Laptop 上的实际深度：Directional **1 / 0.463521**，Spot **1 / 0.988235**，Point **1 / 0.988235**。正式材质红通道 **0 / 0.10368**（孔丢弃，实心保留）。
- 不只读取深度图：用生产 `mesh.vert` 和 `mesh_point_shadow.frag`（低能力使用 `mesh.frag`）绘制实际接收板，绑定三套原生产深度/接收接口，每次只启用一个直接光。以每个像素的关闭阴影及仅环境对照归一化，三种灯均测得直接光透过率 **1 / 0**。UV1、翻转 UV Transform 和负缩放时可按约定反转为 **0 / 1**；Cutoff、对象槽覆盖、双面和分页 Chunk 回归均通过。
- Opaque 测得 **0 / 0**，方向顶点专用路径不为 Opaque 增加材质 Descriptor；Blend 测得 **1 / 1**（不投影）。Missing、存在但头损坏的 `.texture` Artifact、以及同 UUID 代际作废与新上传待提交均为 **1 / 1**：方向清图，局部光 `AlphaUnavailable` 回退无影，直射仍在。真实上传完成且新代际有效后，实心替代图三灯均变为 **0 / 0**。原提交中的旧 Descriptor 仍按原规则退休，仅测试使用 Fence/像素回读。
- 同机强制 16 sampler 路径仍验证方向光/Spot，Point N/A；另外原方向 Mask Pipeline 禁用负测仍保留 Opaque。未用独立最低规格实体设备、桌面 Editor/Player 或作者导入 UI 做人工验收。损坏负例为 Artifact 读取阶段，不是注入 GPU 驱动上传故障。

Debug 构建含原 `CompileShaders` 依赖，相关 CTest **10/10 通过，0 跳过，7.84 秒**；九个真实 Vulkan 用例均 **Validation 0 错误**，每进程另有两条既有 Steam layer JSON Loader 消息。复现：

```powershell
cmake --build build/sentwin --config Debug --target SenTwinEnvironmentSessionValidationTests SenTwinPointLightValidationTests --parallel 4
ctest --test-dir build/sentwin -C Debug -V -R '^(SenTwinDirectionalShadowMask(Fallback)?ValidationTests|SenTwinPointShadow(Generation|Lighting|Fallback)ValidationTests|SenTwinPointLightValidationTests|SenTwinEnvironmentSessionValidationTests|SenTwinShadowCandidateReuseValidationTests|SenTwinLocalShadowAcceptanceTests|SenTwinShadowCasterCollectorTests)$'
```

[构建日志](../build/sentwin/shadow-mask-isolated-final-build.log) · [Validation 与逐灯像素日志](../build/sentwin/shadow-mask-isolated-final-ctest.log)。

2026-11-22最终接续：[三灯联合/正式Player及一次手验](local-shadow-final-acceptance.md)已补同一图/材质在三灯的像素、普通Mesh/导入Model/分页Chunk、
实际包Shader验证、33项CTest及作者Assets/Library离线时的真实Player运行。本文11-21的Player未执行边界是该实现批次历史，用户视觉验收仍未确认。

2026-11-21。接续[阴影正确性与CPU基线](shadow-correctness-cpu-audit.md)。本批补方向光深度材质接线，不修改PBR、PCF、曝光/显示或Scene格式。
保留用户工作区、UUID和引用，不清Library/`.meta`、不要求重导入、不暂存/提交，本批无需单独人工验收。

## 实现与规则

- Renderer通过`record_directional_shadow_geometry`复用原`collect_spot_shadow_geometry`的驻留几何、当前材质、对象槽覆盖与Alpha纹理解析。
  方向、Spot、Point不再各有一套材质判定；没有新增阴影材质资产、TextureManager、Mesh缓存或Chunk需求。
- **Opaque快速路径保留**：原`shadow_depth.vert`、无fragment、无材质Descriptor绑定、64B矩阵实例及几何批次合并。
  Opaque即使opacity为0也继续按Opaque投影，不为其Alpha纹理创建阴影采样需求。
- **Mask复用原Spot/Point Shader**：`spot_shadow_depth.vert/frag`及`material_alpha.glsl`，52B原顶点中的UV0/UV1、现有MaterialUv UBO。
  alpha=`clamp(当前BaseColor alpha × BaseColor贴图alpha,0,1)`；严格`alpha < cutoff`丢弃。无贴图时采样alpha=1。
  RGB的sRGB格式解码不作用于Alpha，不在深度Shader新增Gamma/pow或另一份PBR求值。
- 普通Mesh读取当前`MaterialRef`；Model通过`material(node,mesh,submesh,fallback)`读取实际对象槽覆盖，随后才用来源材质回退。
  该解析每帧获取当前值，Cutoff、Opacity、UV、贴图、对象覆盖变化不沿用导入时旧材质。
- 已补原方向光缺少的Chunk驻留输入和分页buffer/offset/range接线，整体indexed回退保留submesh base vertex和明确的node/binding/submesh身份。
  仍只画已经就绪的合法驻留几何，按原局部策略选择可用LOD，不因阴影同步加载或请求所有LOD0。
- 方向Opaque/Mask均保留方向光原有的保守`CullNone`及raster bias，兼容工业FBX、双面、镜像和负缩放。
  不改变正式Model/Spot/Point的CCW/CW/双面规则，不以全局关闭主渲染剔除掩盖镜像问题。

## 明确的画面兼容变化

1. **Blend统一为MVP不投影**，与Spot/Point一致。旧方向光把Blend作为实心几何的阴影会消失；不提供透明彩影或按alpha比例透射。
2. 此前因方向Chunk驻留接线缺失而漏投影的Model/Chunk，现在会产生实际驻留几何的阴影。
3. Mask孔洞现在透光；这不是修改旧材质参数或静默重调灯光强度。普通Opaque原有深度/剔除/bias/采样行为保留。

## 未知 Alpha 与失效策略

与局部光安全策略一致：若当前光视锥内Mask需要的BaseColor贴图尚未上传、Missing/格式不兼容，或受控几何容量溢出，
本帧清方向图为1并回退无方向阴影。不会把白色Missing回退画成实心挡板，不显示上一帧旧Mask影。
没有贴图引用的合法Mask仍以作者opacity/cutoff求值，不被当作Missing。

纹理请求、失败锁存、显式重试/重导入、generation和缓存仍由原Texture系统负责。
`invalidate`立即移除旧GPU cache对象；旧Image/Descriptor沿原帧安全规则退休，新完整上传可用后才恢复采样。
同UUID重导入不复用旧颜色空间/UV/内容代际Descriptor；UV UBO按原不可变内容Key复用或新建，不覆盖在途旧UBO。
深度路径不增加同步解码、GPU读回或等待；纹理自身错误仍由原Texture日志给出UUID/失败原因。
Renderer按scope记录fallback原因，仅状态变化时告警/恢复提示，不逐帧刷Console，不把运行状态存进Scene。

## Vulkan 与资源所有权

- 方向深度仍一次clear/绘制RenderPass，Opaque与Mask在同一附件顺序绘制；Mask不再次clear掉Opaque。
- Mask Pipeline创建在Texture系统layout就绪之后，使用现有材质set的6个sampler与1个UBO（实际Shader只读BaseColor和UV），
  不新增主场景binding，不改变16 sampler安全路径或22 sampler Point profile，不需要descriptor indexing/Geometry Shader扩展。
  初始化检查现有profile额度；可选Mask Pipeline不可用时保留Opaque Pipeline，遇Mask则清图并报告明确fallback。
- 共用一个原帧槽instance arena：Opaque区64B/实例，Mask区80B/实例，总实例65536。
  支持Mask时最多5MiB/槽、双槽10MiB，比原方向实例arena双槽8MiB增加2MiB；不是新增第二份满容量实例缓存。
  Mask当前逐Caster indexed提交，有界65536，不承诺大批Mask的专项性能；Opaque仍原合批快速路径。
- 图像格式、附件、Layout、early/late-depth→fragment依赖、方向raw/compare sampler、分辨率替换及serial退休沿原后端。
  不新增地图、额外Present、逐帧Pipeline/instance buffer分配或DeviceWaitIdle。
  instance写入仍使用已有Fence完成后复用的原frame slot；清图fallback也标记实际资源使用。
- Scene/Game仍共用同一方向图/光矩阵覆盖；接收Descriptor/UBO各按原view/image所有，Player沿同一Renderer实现。
  没有Native/Managed ABI、材质/Scene/Artifact版本或保存/命令接口变化。

## 自动验证

新入口`SenTwinEnvironmentSessionValidationTests --directional-mask`及`--directional-mask-fallback`均运行真实生产解析器、深度Pipeline和正式材质Shader。
覆盖Opaque、Mask孔洞与正式材质的逐点可见性、Blend、混合Opaque+Mask arena布局、Opacity/Cutoff/UV0/UV1/Transform即时更新、
普通Mesh、导入Model整体indexed回退/2个实际分页Chunk、对象槽覆盖、镜像/双面、Missing、真实未提交上传、同UUID重导入和两帧槽。
旧Mask Descriptor已提交但尚未由测试等待Fence时执行invalidate，确认旧Image进入退休而非提前销毁；另验证1024→2048方向图完整替换、
完成serial之前不能回收旧图、完成后正常释放，新图继续正确绘制Mask。
还验证无Mask Pipeline的安全回退及纯Opaque仍可绘制；不是用Shader编译成功代替像素断言。
16 sampler分支为本机强制旧profile测试，不冒称实测了另一台最低规格GPU。

最终相关CTest **16/16通过、0跳过，11.87秒**，包括两条新Mask GPU、Spot/Point生成/接收/降级/混合、方向资源/视图/材质、
Collector、Texture维护/驻留、ProfilerModel和CPU Capture；不是全仓库所有测试通过声明。
日志：`build/sentwin/directional-mask-20261121-delivery-ctest.log`。

两条新GPU另以verbose执行 **2/2通过，1.23秒**：正常22 sampler profile与强制16 sampler profile各Validation errors=0，
每进程另有2条既有Steam隐式层JSON缺失Loader消息，分开记录，未通过修改注册表屏蔽。
实际孔洞像素：方向深度left/right=`1 / 0.463521`，正式材质红色left/right=`0 / 0.10368`；孔洞透光、实心部分保留阴影。
测试覆盖的是生产几何/材质解析及真实Shader/Descriptor，不是CPU模拟。
日志：`directional-mask-20261121-delivery-validation.log`。

`shadow_depth.vert`及共享`spot_shadow_depth.vert/frag`已用Vulkan SDK glslang显式编译，验证产物在
`build/sentwin/Testing/directional-mask-shaders-20261121`；原CompileShaders目标同时通过，没有改PBR/显示Shader。
SenTwinEditor Debug构建成功：`directional-mask-20261121-editor-build.log`。
最终测试目标重建见`directional-mask-20261121-retirement-build.log`；早期夹具缺少source_materials及头文件/测试依赖等失败日志保留，修正后全组重跑。

设备NVIDIA RTX3060 Laptop GPU、driver raw=2559737856。本轮未独立执行正式Player窗口/发布或真实最低规格设备；
Player沿共享Renderer代码接线，但不把GPU夹具当成Player进程实跑或用户视觉验收。
此前审计的缺陷像素和性能原始日志保留，不覆盖为新结果。
本批不继续优化静态Point的六面CPU收集，不将材质正确性修复描述为全部阴影CPU优化或完整工业项目验收。

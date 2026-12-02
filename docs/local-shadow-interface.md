# SenTwin 局部光阴影配置与 Shader 接口

2026-11-13。当前 Spot/Point 正式采样契约；[交付回归及验收B](local-shadow-final-acceptance.md)记录实际证据与未验项。

2026-11-22 CPU接续：同一次最终Scene发布共享帧内候选，Point在逐面筛选之前检查保守影响范围内的精确当前依赖；命中不重建六面列表，
未命中仍逐面裁剪、完整六面发布。Scope/slot/resource generation、Bounds/Transform、驻留LOD及Mask材质/贴图就绪纳入核对；相机本身、颜色/强度/接收Bias不纳入。
Spot及方向更新规则和本文所有GPU/Shader/ABI契约不变，详见[当前CPU记录](shadow-correctness-cpu-audit.md)。

## 作者与脚本配置

| Inspector / C# | 保存值与校验 | 作用 |
| --- | --- | --- |
| Cast Shadows / CastShadows | bool，默认 false | 原组件/祖先有效 Active 后再参加阴影仲裁 |
| Shadow Strength / ShadowStrength | 有限 float [0,1] | 直接光 visibility 与 1 的线性插值 |
| Shadow Bias / ShadowBias | 有限 float [0,.05] | 接收端 Vulkan ZO 投影深度偏移，非世界距离/径向深度 |
| Shadow Normal Bias / ShadowNormalBias | 有限 float [0,1] | 世界单位；偏移几何法线位置后投影 |
| Shadow Resolution / ShadowResolution | uint32，256/512/1024 | 每面尺寸；Point 六面同尺寸，默认512；Spot默认1024 |

Spot/Point当前Shader均沿世界几何法线直接偏移`normal * normalBias`；不额外乘`(1-NdotL)`，两者过滤足迹仍不同。
光强仍为 [0,10000] 非物理相对单位，Color 为线性 RGB；本轮不改距离窗/锥形/灯光单位或旧场景强度。
组件 data_version=2；v1/缺旧字段的合法旧数据默认无局部阴影，v2 必需字段缺失/非法值拒绝。
GPU 状态、槽号、矩阵和 Descriptor 不保存进 Scene/Prefab。原 Property Registry/连续手势单历史、快照、Prefab 覆盖复用。
C# 继续 ABI8 的 ShadowRead/opcode8 与五项写入9..13，不变更结构/布局；原 Native 校验、Runtime Mutation/身份令牌负责提交。
Runtime 调参不写作者 Scene/Undo；Stop/删除/重建组件/换 Scene 后旧身份拒绝，Pause/Step 沿原控制器规则。

## Shader layout 与深度

完整 profile 使用 `mesh_point_shadow.frag` 包含共享 `material_surface.glsl`；低额度 profile 使用原 `mesh.frag`。

| set0 binding | 类型/尺寸 | 内容 |
| --- | --- | --- |
| 3 | LocalLightUniform / 2064 B | 当前 view/image 最多32个 Point+Spot 直接光记录 |
| 9 | SpotShadowUniform / 512 B | 4个矩阵/参数/状态 + 32灯到槽号映射（0无影，1..4有影） |
| 10..13 | 4×sampler2D | Spot raw ZO 深度，固定3×3 PCF |
| 14 | PointShadowUniform / 432 B | 6矩阵、position/Range、strength/bias/normalBias/1res、near/far/valid/灯索引+1 |
| 15..20 | 6×sampler2D | Point +X/-X/+Y/-Y/+Z/-Z 深度 |

材质集6 + 方向2 + IBL4 + Spot4 = 16 sampler；再加 Point6 = 22。
创建 layout/pipeline 前检查 per-stage/set sampled-image/sampler、6 UBO 和28 stage-resource 额度。
不足22时保留原16路径与 Spot，不分配 Point 六面/arena，不关闭无阴影 Point 照明；Inspector 显示能力原因。
receiver 绑定按 Scene/Game 与 swapchain image 独立；生成图按同一 Scene scope/lifetime 共享，不能凭灯索引跨视图复用身份。

Spot 使用世界 -Z、RH 透视、Outer 全锥角、aspect1；Point 六张独立90°透视2D图，无 Geometry Shader 扩展要求。
二者 near=`max(.0001,min(.05,Range*.01))`、far=Range、Vulkan ZO常规深度、Y翻转一次、clear1、LESS_OR_EQUAL。
Point 非径向编码：`axis=max(abs(receiver-light))`，`z=far/(far-near)*(1-near/axis)`。
Point 9 tap 在方向正交基上偏移，步长2/res，逐tap重新选面/投影；不是Spot二维UV核，也不是物理软阴影。
无有效token/视锥外/near内/Range外/非有限/零方向安全返回visibility1；Spot越界tap全亮，Point按方向跨面后仅clamp舍入误差texel。
对应 visibility 只乘该灯 GGX 直接项，方向光、其他局部光、IBL/AO和Emissive不混乘。

## 资源、更新与限制

Renderer 原局部池最多4 Spot+1 Point；稳定(GameObjectId,kind)及组件identity仲裁，无相机距离随机换槽。
超限仅关闭阴影，不关闭照明。Map当前/候选64MiB、含退休128MiB、最多32图，按真实image requirements准入。
Spot每帧更新选中面；Point发生真实深度依赖变化时整组六面同帧更新，完整mask63才发布，无跨帧拼旧面。
Point颜色/光强/Bias/Strength不失效深度；仍收集六面当前驻留Caster并精确比较值身份，不宣称CPU零扫描缓存。
分辨率替代完整后切换，失败保旧或无影；旧token拒绝，原Fence epoch退休，不新增逐帧等待/同步读回。
Mask共用BaseColor alpha、UV和cutoff，缺图时该灯安全无影；Blend不投影，无透明彩影。
双面/镜像沿原CCW/CW/DoubleSided路径。仅当前已就绪驻留几何，不为阴影请求所有Chunk/LOD0。
2026-11-21方向深度已补[Mask与当前材质/Chunk接线](directional-shadow-alpha-mask.md)，Opaque保留原快速路径；
方向Blend也改为MVP不投影，未知Alpha本帧清图回退。上述接收端布局、PCF和灯光隔离不变，原11-13限制是历史状态。

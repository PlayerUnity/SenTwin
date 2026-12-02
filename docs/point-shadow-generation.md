# SenTwin 点光阴影六面生成

当前状态（2026-11-13）：正式 Point 接收采样、Inspector 状态和深度依赖复用已接通，见[点光照明接入](point-shadow-lighting.md)。
以下“仅生成/尚无采样”均为 11-12 历史批次边界，非当前能力。

2026-11-12。本批只生成深度，**没有接入正式点光直接光采样，不代表点光可见阴影已经完成**。
用户已确认聚光能看到影子，但其余集中手验A没有完整通过反馈；这些项目仍保留为未确认，不补写通过。
本批不要求独立手验，采样接通后统一验收。保留用户工作区，不暂存/提交，不修改用户Scene、不清Library、不重导用户模型。

## 路线与六面契约

沿原方案采用六张独立2D深度图，不是IBL的`samplerCube`资源；复用原局部池的一个Point槽及完整六面分配/替代。
不依赖Geometry Shader、multiview或layered扩展，每面普通indexed/instanced图形Pass。
灯位置来自发布世界矩阵，Point旋转/负缩放/非均匀缩放不旋转六面、不缩放Range。

| 面序 | 朝向 | Up（翻转投影前） |
| --- | --- | --- |
| 0 / +X | (1,0,0) | (0,-1,0) |
| 1 / -X | (-1,0,0) | (0,-1,0) |
| 2 / +Y | (0,1,0) | (0,0,1) |
| 3 / -Y | (0,-1,0) | (0,0,-1) |
| 4 / +Z | (0,0,1) | (0,-1,0) |
| 5 / -Z | (0,0,-1) | (0,-1,0) |

统一RH、aspect=1、精确90°透视、Vulkan ZO常规深度，投影Y翻转一次。
near=max(0.0001,min(0.05,Range×0.01))，far=Range，所有面相同。
clear=1，深度写入LESS_OR_EQUAL。非有限/非法Range/奇异Transform拒绝，不发布有效结果。

给定`ray=receiver-lightPosition`，以最大绝对分量选面；相等按X→Y→Z，符号决定正负面。
`PointShadowView.h`集中定义方向、Up、选面、投影、UV与CPU参考；矩阵不使用大坐标`position+direction`来构造look-at。
写入的是**投影深度，不是径向距离/Range**：

```text
axisDistance = max(abs(ray.x), abs(ray.y), abs(ray.z))
depth = far/(far-near) * (1 - near/axisDistance)
uvDepth = (worldToShadow[face] * vec4(receiver,1)).xyz / w
```

现有Depth Bias继续为接收端ZO深度偏移[0,0.05]；未来比较应为`receiverDepth-depthBias <= storedDepth`。
Normal Bias仍是世界单位[0,1]，应先偏移世界接收点，再选面/投影；不得当成径向深度偏移或raster slope bias。
当前没有点光接收Shader，Bias/Strength不可能改变点光照明，本批Inspector明确显示“仅生成深度、尚未采样”。
`point_shadow_address`拒绝零射线、球形Range外及near内/非有限坐标，UV/ZO与生成矩阵一致。

## Caster、裁剪与更新

`VulkanPointShadowSystem`是Renderer拥有的独立小协调层，不把方向/聚光/点光塞成巨型类。
复用`collect_spot_shadow_geometry`和`VulkanSpotShadowDepthPass`实现（历史命名），没有复制几何/Alpha算法。
每个面的Collector输入光视锥不同，取完整SceneRenderData而不是主相机可见集；不把所有对象无条件提交六次。
仅裁剪矩阵扩为90.02°、near减半及极小far余量，防止浮点边缘AABB过紧被拒绝；实际光栅化/UV仍精确90°。
范围盒包含球形Range角落，允许保守误纳入球外Caster；它不会挡住更近的球内接收点，也不改变实际光照的球形距离窗。

复用当前已就绪Mesh、Model材质覆盖、实际Chunk page buffer/offset、当前驻留LOD和CCW/CW/DoubleSided三条Pipeline。
不请求Chunk/LOD0、不创建另一套GpuMeshCache、不让Warm/Undo/Preview成为Scene需求。
Mask复用BaseColor alpha、UV0/UV1/变换及cutoff；缺图/上传未就绪时整组不发布。
Blend不投影，无透明彩色阴影；仅当前驻留几何，不承诺完整模型全部Chunk的遮挡。

第一版**同帧整组更新，不跨帧更新六面**：

1. 撤销上一组Ready，验证pool owner/Scene scope/lifetime/content generation与当前最终发布值。
2. 收集并准入全部六面。Alpha、面数或实例预算失败时，在任何几何Pass前退出；释放临时准备结果。
3. 连续记录全部六面，空面也清远深度。六面完成mask必须为63，才允许原池发布Ready。
4. 全部无Caster时清图但不发布Ready；部分面无Caster是合法的远深度面。

同一调用持有同一帧快照，无异步/跨帧准备队列；统计保留源Caster generation和submission serial。
灯移动、Range变化、组件替换、Scene切换和取消不能继承旧Ready；旧token无法完成新内容。
已提交命令不强制销毁：`cancel`只撤销Ready，实际地图继续由原池的mark_used与已完成Fence epoch退休。

## 预算与帧顺序

- 一个Point槽，最多6个几何深度Pass/帧；与最多4个Spot合计10个局部深度Pass，不把Point算一个面。
  点光整组面预算小于6时拒绝整组，不进行跨帧拼接；原Shadow GPU计时组已经包括这六个Pass。
- Point整组合计最多65536个draw-instance引用，不是每面65536。准入先计算六面总量；超限整组无阴影。
  Spot原65536预算不变，两个独立有界instance arena，避免Spot消耗整份arena后Point永久饥饿。
  生产上限不允许调用者扩大；限额可收紧用于测试，不提供没有效果的作者字段。
- 复用原64MiB当前/候选、128MiB含退休、最多32张图的**地图分配预算**，查询真实VkImage内存要求。
  分配失败保上一套完整图或无阴影，第三面失败会回滚前两面；稳定失败/预算不变不重复申请。
- 256/512/1024档，默认Point512：D32F六面理论6MiB；1024六面24MiB。默认4 Spot1024+Point512+fallback256理论22.25MiB。
  Depth格式后备/tiling/alignment以实际分配计数，理论值不是实测显存。
- 80B×65536×2 frame slots的Point实例Buffer为10MiB，Spot另10MiB；这些**不是深度图预算**，不能隐去。
  默认D32F地图+两arena理论42.25MiB，未包含Pipeline/driver/其他Renderer内存，不冒称显卡总驻留量。
  arena/三条Pipeline在初始化/原窗口重建安全点创建，不每帧创建，也不随Bias/灯移动重建。
- Renderer在Runtime/Inspector最终快照准入后：方向阴影→Spot→Point六面→Scene/Game。
  Scene/Game共享同组六面；Player同样生成。没有新增主场景灯循环、每帧GPU读回、同步模型加载或DeviceWaitIdle。
  Project关闭先cancel再原池reset；最终shutdown/resize沿原GPU drain顺序清理。

`VulkanRenderer::point_shadow_statistics()`是只读轻量快照，给出状态、实际分辨率、faces_recorded/complete_mask、
总Caster/DrawCalls、逐面Caster、Caster代际及serial；不每帧刷Console，不把GPU状态保存进Scene。
原资源池`faces`是选中资源面数/预算，不能冒充实际绘制面数，需与本统计区分。

## 自动测试与尚未完成

新增`SenTwinPointShadowViewTests`：六面near/far/Up、独立非对称UV参考、12条边/8角、球形Range、非法输入、
灯旋转/镜像/缩放不改变六面、保守边界交叠和投影深度一致性。
新增`SenTwinPointShadowGenerationValidationTests`复用已有真实Vulkan夹具/生产生成系统：

- 六个不同距离的面中心逐面与CPU深度参考比较；六个已知UV的非对称离轴Caster检测翻转。
- 12条边两侧、8角三侧实际GPU深度覆盖；六个中心Caster只产生六个draw-instance，而不是36个。
- Mask真实sRGB alpha上传等待/替换/透明孔、Blend排除、双面、镜像、实际Assimp Model两Chunk、
  indexed/page range、共享实例批处理及释放Chunk后不制造请求。
- 完整mask63、拒绝31、取消、旧代际/Scene拒绝、移动/Range清旧、Point/Spot与超额Point隔离。
- 面预算5/实例预算5在首个面前拒绝；第三面分配失败/预算拒绝使用受控后端注入，前两面仍为真实Vulkan资源并验证回滚。
  它不是实际显卡OOM测试；1000次稳定查询不重新申请。旧资源Fence退休继续运行原池回归。

测试专用`point_shadow_probe.frag`仅将深度采样写入原RGBA32F夹具再读回，不打包Player、不进入运行时。
正式生成复用原`spot_shadow_depth.vert/frag`，不新建Point模型/纹理管线。
中间失败记录保留：auto声明混用float/double编译错误、夹具只读项目路径错误、在池尚未接纳新代际前错误期待旧token失效；
修正的是夹具与断言时序，没有放宽深度像素容差或移除失败场景。

最终证据：

- `build/sentwin/point-shadow-generation-final-build.log`退出0：SenTwinEditor/SenTwinPlayer Debug、CPU/GPU专项、
  原阴影/Collector/配置/发布回归目标完成；托管Debug增量构建0警告/0错误。共享正式Shader目标与测试probe均构建完成，
  probe首次编译输出在`point-shadow-generation-build.log`，未加入Player发布清单。
- `build/sentwin/point-shadow-generation-final-ctest.log`：**26/26通过，37.49秒，0跳过**。
  包含本轮两个新测试及原Spot/方向阴影、PBR/环境、Scene/Prefab配置、C#句柄/ABI、Player构建/包内Shader回归。
- RTX3060 Laptop真实Vulkan：Point generation Validation errors=0；六个面中心实测深度
  0.977108 / 0.982184 / 0.985698 / 0.988275 / 0.990245 / 0.991801与不同距离的CPU参考吻合。
  原Spot/PBR/IBL GPU回归及发布包Shader验证同样错误0。
  两条既存Steam Overlay/Fossilize JSON缺失loader消息分别保留，不当作应用Validation错误，也未屏蔽。
- 专项修正后`point-shadow-generation-third-ctest.log`亦2/2通过；最终26项在此之后重建并运行，不借用聚光旧证据。
  通过的注入失败测试验证回滚，不声称真实显卡OOM已测试。

审计确认：现有Renderer在途引用集合覆盖所有active/ready模型，而非仅主相机绘制列表；
Chunk清理遇到renderer_in_flight_references会延后。点光沿此原机制保活，不为阴影引入新的Chunk驻留权威。
没有运行本批独立Editor/Player桌面点光视觉验收、Release成本或跨设备验证，也不需要本阶段用户手验。
GPU深度probe与生成成功不是最终接收Shader/PCF接缝验证，后者仍待统一验收。
未实现：正式Point直接光采样/跨面PCF、最终可见接缝验收、多于一盏Point阴影、跨帧/静态缓存、阴影专属流式预加载。
现有正式材质已有16 fragment sampler；下一批采样必须处理六图准入后的设备profile/绑定布局，不能无条件加到22个并假设最低设备支持。
不宣称已完成点光照明阴影、全工业模型性能或原空Scene FPS问题；聚光剩余人工验收仍未确认。

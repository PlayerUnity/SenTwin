# SenTwin 局部光阴影方案与配置/资源基础

CPU接续（2026-11-22）：[候选共享与Point收集前复用](shadow-correctness-cpu-audit.md)分A/B独立构建测量。
本次命令录制复用同一合法候选，各灯/面独立筛选；Point精确依赖未变时在六面收集前命中，不改变Spot/方向更新、阴影采样或资源预算。

方向光正确性接续（2026-11-21）：[Alpha Mask与实际驻留Chunk接线](directional-shadow-alpha-mask.md)，保留Opaque快速路径，
Blend统一MVP不投影；未知Alpha清图回退，未修改PBR或Point静态CPU策略。以下旧批次“方向Mask未支持”保留为历史状态。

2026-11-21当前审计：[方向/聚光/点光正确性与CPU基线](shadow-correctness-cpu-audit.md)。方向Alpha/Chunk接线与逐面重复准备仍需后续修复，
本批只补诊断和测量，不重复创建已存在的局部阴影/资源系统。

交付接续（2026-11-13）：[完整回归/Release样本/独立Player/待验收B](local-shadow-final-acceptance.md)已记录，
字段与Shader layout见[接口](local-shadow-interface.md)。自动通过不等于人工通过；仍有逐面重复收集、当前驻留几何及方向Mask等明确边界。

当前接续（2026-11-13）：Point 已接正式直接光采样，完整 22 sampler profile 与原 16 sampler 安全回退、
方向域 9 tap 和精确深度依赖复用见[点光照明接入](point-shadow-lighting.md)。下文保留各历史批次原边界。

2026-11-08。审计时工作区尚无此方案文件，本记录固定本批采用的保守边界，不冒称已有用户视觉验收。
下文是11-08配置/资源阶段的历史基线。11-11聚光深度与正式Spot采样已经接通，当前实现、测试和待人工验收A见
[聚光阴影实施记录](spot-shadow-implementation.md)。11-12 Point已接入[整组六面深度生成](point-shadow-generation.md)，
但尚未接收端采样，**仍没有点光可见阴影**。

## 复用与缺口

- DirectionalShadowViewBuilder、VulkanDirectionalShadowSystem/DepthPass、ShadowCasterCollector已有真实实现。
  后端已有深度附件、raw/comparison sampler、render pass、framebuffer和serial退休；本批仅增加分配前实际字节准入入口。
  方向光仍独立管理，不塞入巨型通用类。
- Point/Spot已有组件、祖先Active、稳定GameObjectId、组件实例identity、1024源/256候选/32上传、Property Registry/命令/快照/Prefab及ABI8脚本。
  此前没有局部阴影字段/slot/深度图/采样；本批复用原配置和mutation路径，不新增灯光权威。
- 正式Mesh/Model的indexed/instanced/Chunk/LOD共享material_surface/pbr_lighting；方向阴影仅方向直接光。
  后续局部visibility只能调制对应局部直接项，不影响IBL、其他灯或Emissive。Alpha Mask需要与正式UV/Alpha一致的深度求值；Blend首版不投影，
  双面/负缩放保留已有安全绕序策略，不能把当前方向深度支持误称所有局部Alpha路径已接通。
  更具体地说，现有`shadow_depth.vert`没有fragment/Alpha纹理判定，DepthPass虽有`opaque/casts_shadow`输入，
  Renderer构造`ShadowGpuDrawItem`时沿默认true，并未把每个材质Alpha类别传入；现状可能按实心轮廓投影，不能宣称方向Mask/Blend已正确过滤。
  此缺口保留为下一批深度材质接线与像素回归，不在配置/资源批偷偷修改方向光画面。
- Collector使用SceneRenderData、Bounds、proxy/generation及已经驻留的LOD快照，不制造Chunk Demand。
  当前输入类型带DirectionalShadowView，下一批仅提取光视锥/范围选择适配，不重写主Scene、Mesh Cache或流式策略。

## 路线、资源和默认预算

1. 先Spot：light world -Z，透视RH、Vulkan ZO常规0近/1远、Y翻转，FOV=outer full cone、aspect1，far=Range；
   near=max(.0001,min(.05,Range*.01))且严格小于far。接收点不在视锥内为全亮，固定3×3 PCF，没有假Softness。
2. 后Point：六张独立2D深度图，方向+X/-X/+Y/-Y/+Z/-Z，90°透视、同near/far，按主轴选择面并使用相应投影深度。
   这是Cubemap的等价六面表示：复用现有单面后端/DepthPass且不要求layered geometry；代价是每点光**六次caster绘制**，边缘PCF接缝待后续GPU验证。
   六面look-at的forward按上述面序，up依次为(0,-1,0)/(0,-1,0)/(0,0,1)/(0,0,-1)/(0,-1,0)/(0,-1,0)，再统一投影Y翻转。
   Shader以light→receiver向量的最大绝对轴选择面（相等按X→Y→Z固定顺序），用该面world-to-shadow矩阵求UV/depth；
   不把这组六张2D图当作IBL的samplerCube坐标直接套用。跨面PCF必须在Point批明确处理，不能简单clamp伪称无接缝。
   采样阶段不能忽略descriptor能力：既有材质6图+方向raw/compare2图+环境4图已有12个fragment sampler，
   局部若每面只绑定一种比较路径，10面合计22；若同时保留raw/compare两套则达32，超过Vulkan最低保证16。
   因此下一批必须在pipeline创建前按实际device limits选择有界局部阴影profile（不足时缩减shadow槽或采用原无阴影pipeline），
   无阴影灯照明保留，不能盲目加binding后等Validation报错。本资源批未新增这些binding，也不宣称全设备局部阴影采样能力已成立。
3. 每Renderer固定4个Spot槽+1个Point槽；Point槽必须完整六面资源后才替换，不允许半套发布。
   选灯按(kind配额内)GameObjectId稳定字典序，不使用相机距离/容器顺序；身份另含组件instance identity，重建组件不能接受旧token。
   token再带资源池incarnation（单调值ID，不是地址）、Scene scope/lifetime、slot generation和内容代际，新的Renderer实例不能误接旧实例结果。
   超额仅无阴影，原32灯照明预算不变。首版可能给屏外灯占槽，作者可关闭Cast Shadows；不引入未经测试的距离迟滞。
4. 支持256/512/1024档，Point默认512，Spot默认1024；Cast Shadows均默认false，strength[0,1]。
   Depth Bias[0,.05]为接收端投影ZO深度偏移；Normal Bias[0,1]为世界单位法线位移，均非光照强度或raster slope factor。
5. 单次共享Scene/Game，固定灯视锥不依赖相机；Player复用正式Renderer，同一Scene scope/lifetime内共享资源，切Scene立即撤销发布权限。
   下一批每渲染帧更新全部被选灯，最多4+6=10个深度面/Pass；不按“1 Point=1 Spot”估算。
   这是完整实时更新的最坏caster提交成本，不提前实现静态缓存/部分面滞后更新。
6. 资源上限：64MiB当前+候选集合准入，128MiB含退休峰值，最多32张深度图（含候选/退休/无阴影fallback）。
   每轮替代先完整创建再切换；旧资源计入预算并留到原submission serial完成。达到峰值时等待退休，不全局GPU等待、不强制销毁。
   分配前查询vkGetImageMemoryRequirements并按实际要求准入；失败保留旧完整资源或无阴影，稳定失败不逐帧重分配。

## 理论与实际显存

D32F理论=R²×4字节/面；四个1024 Spot=16MiB，一个512 Point=6MiB（默认合计22MiB）；
全部1024为40MiB，另一个256 fallback理论.25MiB。D32S8后备可能约8字节/texel，并有alignment/tiling差异；
这些只是载荷估算，实际以Image memory requirements计数，不把两者混为“实测显存”。
64MiB当前预算还包括完整替换候选；后备格式/高档组合可能不能同时准入，保旧或关闭该灯阴影，不承诺所有选灯最高档均能生效。
同队列共享图像不为Scene/Game重复分配；descriptor/帧槽引用沿fence/serial保活。
没有几何数据时只清为far depth，并保持shadow-valid=false；下一批完整caster绘制后才能按完整面mask发布Ready。
资源统计`selected/faces`描述所选槽位/面数上限，`Allocated`只表示内存集合完整；本阶段局部caster draw数仍为0，不能把它们显示成已绘制阴影。

## Pass顺序与所有权

已有方向阴影→被准入Spot面→Point六面→Scene/Game各自HDR直接光/IBL→原显示/UI。
本阶段只有资源初始化clear/布局转换，不增加局部几何阴影Pass或Shader绑定；无阴影descriptor只来自已初始化的完整fallback，
初始化/分配失败时禁用新增局部功能，不写无效descriptor。旧slot/generation查询不能拿到上一灯的图。
组件只保存作者值；Renderer拥有LocalShadowResources，复用方向后端；retire/collect无文件操作、读回或DeviceWaitIdle。
Project关闭先停止资格/清slot，原GPU在途完成后释放；最终Shutdown使用既有device-idle安全点，不新增帧等待。
本批局部池回收直接复用已有`preview_fence_frames_`记录的提交epoch与`preview_completed_frame_`实际已等待Fence结果，
不是简单“过去N帧”推断完成，最小化/Acquire重建等没有成功提交的帧不会伪造完成。

## 分批与验收

- 本批：LocalLightData/Serialization、Property Registry、原Drawer/命令、Snapshot/Scene/Prefab/Player校验、原C# mutation；
  LocalShadowResources+原方向资源后端窄扩展、Renderer初始化/更新/退休，CPU fake backend和真实Vulkan资源验证。
- 下一批Spot：透视view/Collector适配、深度材质Mask、固定PCF、按稳定token的光记录映射，实际Mesh/Model/Chunk/双视图/Player像素验证。
- 再下一批Point：六面投影/一致face选择与边缘策略，完整六面Ready，旋转/遮挡/六倍Pass预算与实际GPU耗时。
- 最后集成：包内Shader、Scene/Prefab/Undo/脚本、禁用/删除/切Scene/resize/分配失败/Shutdown，集中视觉验收。

本批测试覆盖默认关闭/旧格式/非法范围、命令单历史及恢复、C++/C#一致校验、Active与删除、仲裁稳定、身份/代际拒旧、
预算/条目上限、分辨率失败保旧、fallback布局与GPU在途退休；完成Editor Debug构建。
不交付局部可见阴影，不宣称工业性能、完整GI、Clustered/RenderGraph或Unity各渲染管线内部等价。

## 本批实施及最终验证（2026-11-08）

已实施：

- `LocalShadowSettings/LocalShadowProperties`统一值校验；Point/Spot原Data、Property Registry十个新ID、原Drawer/协调器、命令和Scene通知。
  阴影强度等连续编辑只发布配置，结束一次历史；无变化不写命令，Escape沿原事务恢复。
- `LocalLightSerialization`写组件data_version=2、读取1/2。v1或缺版本的旧数据保持默认关闭；v2缺必需阴影字段/非法类型/超限拒绝，
  不静默接受损坏配置。Scene根版本仍6，不换GameObject/资源UUID，不自动重写旧Scene；Prefab字段覆盖合并/报告/恢复都接通。
- SceneRenderData发布值另带组件instance identity；父级Active、对象删除/组件删除沿原Scene资格规则，不从GPU缓存反推活灯。
- 原C# PointLight/SpotLight五个属性经ABI8新增opcode8..13、原令牌和Mutation Queue，支持读己之写/无变化去重。
  Native结构大小/回调表不变，旧opcode语义不变；旧Native对新操作明确拒绝，不把ABI布局兼容当作功能已存在。
- `VulkanLocalShadowResources`是Renderer的固定资源池，不是新的光照权威或场景调度器。方向类仅导出原后端工厂/有界创建入口，
  调用vkGetImageMemoryRequirements后、vkAllocateMemory前准入；原方向深度视图/投影/绘制算法未改。
  Slot/完整六面集合/退休均有硬边界；旧Renderer、Scene、组件、slot或内容代际不能完成新请求。
- 分配失败保持旧完整图集合但不伪造新的Ready；同一请求CreationFailed保持稳定，分辨率变化、关闭再开启或新Scope可重新尝试。
  WaitingBudget只在实际当前/退休占用、图数量或请求档位变化后重新准入；不会每帧反复分配再销毁半套Point资源。
  特别覆盖“失败1024→回到仍有效512→再次请求1024”：恢复512时清除旧失败尝试标记，后一次1024是真正的新尝试，不被旧失败永久挡住。
  1000次强度变化不新增深度图，2000次稳定失败/预算等待不重复尝试；其他槽照常推进，不因Point失败返回整池停止。
- 资源初始化只有一次far clear/布局转换，正式材质还没有局部阴影binding，Shadow Strength/Bias尚不改变正式画面。
  Descriptor查询在未初始化时不给出可绑定结果，完整fallback初始化后才可用；过期/未渲染token只能取fallback。
  六面完成mask须精确63，部分面不能Ready；当前Renderer不调用可见阴影完成发布，不会显示半套模型投影。

验证结果：

- `build/sentwin/local-shadow-final-retry-ctest.log`：**17/17通过，42.23秒，0跳过**（含Managed fixture）；前轮`local-shadow-final-ctest.log`亦17/17、31.72秒。
  最后增加失败档位恢复重试专项后重新执行整组，不是全仓库全绿声明。
  覆盖配置默认/范围/兼容、十字段命令单历史、连续编辑、Scene/Prefab/Play恢复、真实C#、旧代际、Active、
  稳定排序/物理槽、同ID组件重建、池incarnation、预算/图上限、失败第三面回滚、被使用资源退休、无变化不重试及容量恢复。
  Player Preflight覆盖当前v2、非法分辨率、缺字段和未来版本；Player Scene/托管生命周期、原直接光/方向阴影/Collector回归通过。
- `local-shadow-last-build.log`：SenTwinEditor/SenTwinPlayer Debug及本轮测试目标退出0；原ScriptCore/Host/Compiler/Tests Debug构建0警告/0错误。
  最后重试状态修复的产品/资源/GPU测试目标增量构建`local-shadow-final-retry-build.log`同样退出0。
  中间`local-shadow-resource-build.log`保留一次GameObjectId命名空间误用的编译失败；修正后的资源构建及最终产品构建均退出0，未把失败日志算通过。
- RTX3060 Laptop真实Vulkan夹具：清图/完整六面分配、fallback布局、分辨率替代、原图延迟退休和旧结果拒绝通过，
  **Validation errors=0**。两条既存Steam Overlay/Fossilize JSON缺失loader消息单列，未屏蔽或当作应用Validation成功的一部分。
  实际`VkImage memory requirements`：Point512六面+Spot1024+fallback256为10,747,904字节（10.25MiB）；
  Point替换成1024并保留旧六面时为35,913,728字节（34.25MiB）、14图。它是这个两灯样本，不是默认全部五槽或显卡总显存。
  这是资源与生命周期验证，**不是局部阴影像素/桌面验收**，不从原PBR像素回归借用可见局部阴影结论。

未执行/保留限制：局部caster Shader/PCF/descriptor profile、真实局部阴影遮挡与六面接缝、Release成本、跨驱动、
桌面Inspector手验及局部阴影包Shader发布均待后续批。现有PBR收尾记录的三项Inspector历史失败不在本批修复或抹去。
本阶段无需用户手验，不改用户Scene、不重新导入模型、不清Library、不暂存、不提交。

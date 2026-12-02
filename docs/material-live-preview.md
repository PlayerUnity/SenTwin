# 材质即时预览与共享更新

日期：2026-10-31。此记录接续 10-29 的 Material Inspector，不把此前 CPU 球近似计作真实 Shader 输出。

## 真实实现与本批变化

原 MaterialPreviewProvider 在 CPU 上追踪球面并计算一套近似高光、色调映射，再上传 RGBA。
原 Model 离屏预览只画简化的无纹理材质，且 Pipeline 属于每次输出；不能直接把它称作完整材质预览。

现在 Project 注册材质 Provider 的 GPU 模式：worker 仅提供不可变 CPU 材质值，现有 VulkanAssetPreviewRenderer
画固定球体。`mesh.frag` 与 `asset_preview_material.frag` 都 include 同一 `material_surface.glsl`，
共享 BaseColor/Alpha、MR 通道、UV、法线、AO、Emissive 和现有直接光求值，不复制一套 BRDF。
普通 Mesh 与 Model 正式路径仍使用原 `mesh.vert/mesh.frag` 契约，未修改材质/Scene 磁盘格式。

预览的明确差异：固定单位球、同一 UV0/UV1、35°相机、固定方向光/强度与深灰背景；不使用场景局部光、
方向光阴影、场景几何/遮挡，也不承诺与任意场景环境逐像素相同。不是新增 PBR/IBL。
旧 CPU 模式只保留兼容/无 GPU 夹具调用，Provider 名称及 Inspector 会区分 CPU/准备中和共享 Shader 模式。
GPU Shader 出错会报失败，不偷偷回退成 CPU 图并宣传为 Shader 效果。

## 权威与发布

- 编辑 Before/草稿仍由原 MaterialAssetEditCoordinator 管理；共享资产的当前显示值发布到原 AssetManager 的同 UUID 缓存。
- AssetManager 原 allocation 就地更新，内容无变化不推进代际；按 UUID 合并更新通知。Cancel 重新发布 Before，因此代际递增而不是倒退。
- 普通 Mesh 引用该共享对象，不写 Scene 持久化 fallback。Model 保存原 slot→override UUID 映射，按 UUID 替换只读派生材质值。
- Scene 在帧边界消费通知；材质派生代际更新，不改变模型几何绑定版本、Transform 代际、Scene content/作者 Revision。
  不重新提取整个 SceneRenderData、不读取 FBX、不重新创建工业模型或重新上传其几何。
- 两视图分别使现有材质 batch cache 重新配对，未变化实例值继续复用原 InstanceBufferUpdateCache 的帧槽/Revision。
  batch 身份使用实际覆盖材质 UUID，避免相同源材质槽但不同覆盖 UUID 被合并为同一材质。
- 模型异步创建收尾再从当前共享缓存解析覆盖，避免旧加载快照压回新编辑值；复制保留 UUID 映射，不创建隐藏 `.mat`。
- Commit 使用原保存服务并发增量资源事件；更名/移动不替换共享 allocation。删除切 Missing/default，不将迟到的取消变成资源复活。

通知只有稳定 UUID；Model 材质值是不可编辑的派生缓存，不是另一份可保存资产权威。
该通知集按项目清理；静态帧没有新的材质发布遍历。更新帧仍会查找对象/模型的引用者，未建立第二套 Scene 索引。
现有批次布局在材质变化时可能重新分组；本批没有证明所有场景下 CPU 成本恒定，也没有改变 Chunk/LOD/Meshlet/Hi-Z 策略。

## Key、调度与生命周期

Key 包含 Project、材质 UUID、自身文件/资源版本、单调内容发布代际、实际引用 Texture Artifact 的代际、
预览设置与尺寸。Project 小图和 Inspector 大图都从同一个 builder 取得共享值与依赖，不再只有大图知道未保存草稿。
不遍历所有纹理来失效无关材质；重复 UUID 的不同语义用组合哈希而非可相消的 XOR。

新内容使旧 CPU/GPU 请求过期；相同新 Key 合并，旧内容查询不能反向覆盖新版本。
GPU 草稿不等待 200ms CPU 球 debounce，但仍受原服务的 4 次离屏渲染/帧、上传与缓存预算约束。
未完成时可显示明确标注 Updating 的上一完成图，它不是新 Key 的 Ready/命中结果；句柄所有权转移而不重复拥有/提前释放。
快速连续输入可能直到 GPU 当前代完成才得到新图，不保证零帧延迟；不会冻结 Scene 渲染。

材质只使用现有离屏 target 池和高位 Handle、原 ImGui 注册/注销、原图形提交完成 serial/Fence：

- 每个输出拥有自己的常量/几何数据，不能覆盖在途帧；材质 Pipeline 按 blend/双面变体缓存，最多 4 个，尺寸使用动态 viewport/scissor。
- 纹理仍经 VulkanTextureSystem/原上传队列与 Descriptor 缓存，不新建加载器或改全局导入颜色空间；Loading 延后，Missing/Failed 使用正式语义默认纹理。
- 只有提交完成且 Project session/Key/request generation 仍有效才发布。已提交的过期输出等待原 serial 完成再回收。
- 材质删除、纹理依赖修改/重导入、Project 切换、关闭均拒绝迟到结果。依赖失效包含当前请求记录的 Texture UUID。
- 离屏图像原预算为 128 MiB；CPU 缓存 32 MiB、GPU 缓存 128 MiB、上传 8 MiB/帧。尺寸上限 512，退休/池清理沿用原预算。
- 不新增每次参数拖动的 Pipeline 重建，不新增 DeviceWaitIdle、同步深度读回或逐帧磁盘扫描。
  最终 Shutdown 仍沿用引擎已有的设备安全收尾。只有测试夹具做像素读回与等待。

## 自动验证与未验证项

回归覆盖共享 allocation、内容无变化、Cancel 新代际恢复、Model 原 slot/override UUID、复制实例、几何/pose 版本不变、
不同尺寸、旧查询/CPU/GPU 结果拒绝、相关/无关纹理依赖、同项目不同 session、关闭与 Handle 退休。
真实 Vulkan 测试画正式材质着色三角形与固定单面球，检查像素和尺寸/参数变化复用 Pipeline。
原正式 Mesh/Model 局部光 Vulkan 像素测试用于确认共享 Shader 提取没有改变原直接光行为。
本轮 Windows x64 / Debug 结果：

- 23/23 相关 CTest 通过（37.57 秒），0 跳过/NotRun。包括材质创建/编辑、ModelInstance、Prefab/Inspector、
  Project 隔离、预览服务/Session、纹理 GPU bridge、离屏池、InstanceBuffer 帧槽及两项真实 Vulkan 验证。
- CompileShaders 与 SenTwinEditor Debug 成功；附带的既有托管依赖构建也成功，未改托管 ABI/API。
- Vulkan 材质输出红、绿各 506 像素；固定单面球中心蓝通道 >80 的断言通过，证明不是仅输出背景。
  同一双面变体在参数变化及 128/64 尺寸间 Pipeline 数量仍为 1；另一个单面变体加入后总数为 2。
- ModelPreviewValidation 与正式 PointLightValidation 均为 Validation errors=0。二者各有两条 loader 消息，
  来自本机缺失 SteamOverlayVulkanLayer64/SteamFossilizeVulkanLayer64 JSON；不把它们记为零，也不归因于本批 Shader。
- 新完整球用例曾发现缺少 chunk_count，已修正并补 CPU 通用覆盖校验；预算暂满改为延后请求，
  已退休的错误尺寸池项可有界回收，仍在途的项不会提前销毁。最终测试未跳过这些检查。
- 本轮未做 Release 性能、其他平台、Player 发布/窗口独立运行或本次编辑器人工验收。

实际文件范围：AssetManager、Scene/ModelInstance 的派生材质通知；VulkanModelDrawPass 的材质 cache key 与真实覆盖 UUID；
VulkanRenderer 的现有预览路由；原 AssetPreviewTypes/Registry/Service、MaterialPreviewProvider/ProjectAssetPreviewProviders、
AssetInspectorPanel、EditorProjectPanel 及少量 EditorLayer 依赖通知；原 VulkanAssetPreviewRenderer/Publication 的复用与退休。
Shader 仅提取 material_surface.glsl 并增加材质预览两阶段包装；CMake、对应测试与文档随之更新。
本批没有更改 Model 资产格式、模型赋值命令或新增逐对象多槽 UI。工作区先前修改全部保留，未暂存、未提交。

用户尚未反馈本轮集中手动验收；没有声称窗口交互、所有贴图组合、驱动/DPI/长期压力测试通过。
CPU/GPU 代价与端到端预览延迟未实测，不编造性能收益。

## 保留边界

源 PNG/JPEG 不等于运行时 Texture Artifact；独立纹理导入工作流未在本批补齐。
支持沿已有 Artifact UUID 的重导入通知；若导入器改变 UUID，旧引用明确 Missing，不猜测新 UUID。
目前 Model 仍使用已有的模型资产导入材质 UUID overrides；本批不提供新的逐对象多槽编辑 UI，也不实现源材质“创建副本”入口。
原 Model 资产缩略图仍是旧简化路径，不因本批材质球变更而自动等价于完整材质模型预览。
[资产内容 Undo](material-content-undo-plan.md)后来在同一协调器中接入；本预览阶段没有引入外部文件冲突合并、标准 PBR/IBL、Shader Graph 或精确相交透明排序。

## 集中手动验收 A

1. 用本次 Debug SenTwinEditor 打开测试 Project（不进入 Play）。Project 目录右键 → Create → Material，记下 UUID。
2. 创建两个 Cube，用各自 MeshRenderer 的 Select Material/拖放赋同一 `.mat`；另放一个引用不同材质的 Cube 作对照。保存 Scene。
3. 在 Project 选中共享 `.mat`，同时观察小缩略图、Inspector 大图和 Scene View。拖 Base Color、Metallic、Roughness：
   两 Cube 同步，对照 Cube 不变；预览可短暂显示 Updating，不能把旧图标为当前 Ready，也不能卡住相机/渲染。
4. 持续拖参数时按 Escape：恢复激活前值，场景与大小预览最终一致；不应增加 Scene Undo/Scene Modified。
   再拖动释放提交，保存后重开 Project/Scene：UUID 不变、值保持，不出现自动复制的材质文件。
5. 验证导入 Model：在 Project 的模型源文件右键 → Model Import Settings... → Material display and UUID overrides，
   将相应源材质 UUID 的 Override 设为同一 `.mat`，用既有 Apply 完成一次初始绑定导入，再放入 Scene 并复制实例。
   此后只编辑 `.mat`，不要再 Apply/Reimport：两个 Model 与两 Cube 应同时变化，不能重新读入/重建模型或重新出现加载进度。
   这是现有模型资产覆盖，不是逐对象多槽新功能。
6. 可选贴图：用已有 Artifact 的 sRGB BaseColor/Emissive、Linear Normal/MR/AO 槽验证替换/清除、UV、Mask/Cutoff、Blend/双面。
   只有源图而无 Artifact 时，应明确失败；缺图显示默认语义及 Missing/Failed，不能无限等 Loading。
   对已绑定纹理走项目已有重导入流程，再观察相关材质刷新；若该项目只能通过模型重导入生成纹理，须区分用户明确重导入本身与材质参数编辑。
7. 快速切材质、折叠/隐藏 Inspector、切 Project；再回到原 Project。删除仍在生成预览的材质/纹理，确认旧图不覆盖新目标、无悬空绑定。
8. 若 Game View 可见，检查其引用也更新；最后关闭 Editor，检查本轮新增 Validation 错误/资源泄漏。请反馈每一步及 Console 日志，未收到反馈不标记手动通过。

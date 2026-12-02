# SenTwin 材质编辑工作流基线与实施方案

材质资产内容 Undo/Redo 的边界、保存冲突规则与实施矩阵见[独立设计](material-content-undo-plan.md)；仅为设计，未改变当前行为。

## 2026-11-04 渲染接续状态

[PBR工作流收尾与集中验收B](pbr-workflow-integration.md)接通`.mat` v3 HDR自发光、原Display环境选择/导入状态/重试，
并提供独立PBR示例Project及正式Player发布夹具；兼容读取v1/v2，不强制旧材质调参或重导入。

[HDR显示](hdr-display-pipeline.md)与[PBR直接光](pbr-direct-lighting.md)已接入原工作流：共享GGX、视线高光、材质球HDR/FilmicFit及正式资源绑定不另建编辑器。
[静态IBL](ibl-rendering.md)已接正式Mesh/Model与GPU材质球，复用原材质编辑/共享更新；Model缩略图与CPU fallback仍简化。
资产内容Undo、Shader Graph和高级材质仍未实现。下面10-31/10-29各节中的“未支持GGX/HDR/IBL”仅为该历史时点，不能覆盖本接续状态。

## 当前交付与最终集成验收（2026-10-31）

本节是当前状态；后面的 10-29 审计和分批计划是历史基线，不能将其中的旧缺口或旧测试数字当作当前结论。
最终自动证据、独立 Player 包与集中手动验收 B 见 [集成验收记录](material-workflow-integration.md)。

| 能力 | 当前支持与边界 |
| --- | --- |
| 独立资产 | 原 `.mat` v2，兼容 v1；JSON UUID 为身份，不要求重复 `.mat.meta`；创建、原子保存、移动/改名保身份。 |
| 参数/贴图 | Base Color/Opacity、Metallic/Roughness、Alpha/Cutoff/Double Sided、七种现有纹理语义与 UV0/1 变换；只允许已支持的通道/颜色空间。 |
| 预览/共享 | 固定球体的共享材质 Shader GPU 预览；Project/Inspector 共享服务。临时值、提交、取消经原协调器/AssetManager 同 UUID 发布，不产生隐藏材质或全模型重载。 |
| 对象绑定 | 普通 Mesh 一个槽；Model owner 的真实节点/子网格槽，保守 stable guard；无可靠 Scene 子网格命中时要求 Inspector 选槽。 |
| 覆盖优先级 | 对象稳定槽覆盖 → 模型导入级 remap → 原始导入/默认显示策略；Missing 保留目标 UUID，不偷换成源材质。清除对象覆盖表示继承。 |
| 保存与失败 | Scene 绑定 Undo/Revision 与资产内容保存分离；失败草稿、关闭确认、显式恢复副本和七类资源/保存状态已接线。 |
| Player | 正式 Preflight/Collector/DataBuilder/BuildService；沿实际对象覆盖和 `.mat` 纹理 UUID 收集闭包，包内索引/Shader/资源冷加载，不运行时导入源模型。 |

**未支持**：材质资产内容 Undo（字段 Escape 取消不等于资产 Undo）、标准 GGX PBR/IBL/HDR/曝光、Shader 编辑器/Graph、
Transmission/Clear Coat 等高级材质。完整独立源图导入入口、跨 DCC 修改的语义槽迁移、精确交叉透明排序也不在本轮交付。
源 PNG/JPEG 可预览不等于有可发布的 runtime Texture Artifact；不能靠文件名猜 UUID 或修改共享纹理全局颜色空间。
Model 槽 guard 失配保留 orphan，用户显式重绑；不声称任意 Reimport 都能自动语义匹配。

2026-10-31 的对象级 Model 多槽绑定与源材质显式复制见 [绑定工作流](material-binding-workflow.md)。

2026-10-31 的材质共享发布与 GPU 球预览交付见 [即时预览与共享更新](material-live-preview.md)。本文件保留审计时基线。

后续 Project Material Inspector 实施记录见 [工作流与限制](material-inspector-workflow.md)。
下面“当前”指本次基线审计时刻；独立资产现已兼容扩展为 `.mat` v2，不代表标准 PBR/IBL 或正式 GPU 预览完成。

日期：2026-10-29。状态：源码审计与后续设计，**不是材质系统升级交付记录**。
本轮只新增本文，保留工作区已有修改；不改变材质、Scene、导入、Preview 或 Renderer 行为。

后续实施补充：独立 `.mat` 创建/原子保存、结束编辑提交与失败草稿已单列
[创建与保存记录](material-asset-creation-save.md)。以下保留原审计基线，不将后续所有批次计为已完成。

## 0. 范围、依据与结论

已读取 `AGENTS.md`、`asset-naming.md`、`material-format.md`，并核对 architecture 的
Asset Registry/Artifact、Texture/Material、Scene Undo 和 Asset Preview 章节，
`artifact-format.md`、`model-import-architecture.md`、`model-import-settings-20261021.md`、
Inspector/Asset Inspector 提取记录、`asset-preview-design.md` 和 Player 依赖收集文档。
这些文档包含历史阶段或目标设计，以下以当前源码为准。例如“所有运行时只读 Artifact”
不能掩盖 Player 已实际支持直接读取独立 `.mat` 的例外。

参考 Unity 的功能模型仅限：材质独立身份、Renderer 显式引用、共享内容更新、绑定与内容编辑分离。
不照搬 Material API，不引入访问属性就发生的隐式克隆，也不承诺 Unity 各渲染管线的着色一致性。

结论：**不是从零建立材质系统，而是补齐两条既有材质路径及其编辑/通知边界**。
独立 `.mat`、Project 编辑、普通 Mesh 绑定、模型导入级 UUID remap、异步纹理和 Preview 已有代码；
主要缺口是公共内容表达、可靠资产编辑事务、模型共享内容热更新、真实纹理编辑入口及显示一致性。

### 当前证据入口

| 责任 | 当前文件/符号 |
| --- | --- |
| 独立材质 | `src/assets/MaterialAsset.h`、`MaterialAssetSerializer.h/.cpp`、`src/scene/Material.h` |
| 导入材质 | `src/assets/material/CpuMaterialAsset.h/.cpp`、`artifact/ModelArtifact.cpp` |
| 创建/保存/改名 | `src/editor/EditorProjectPanel.cpp`：create_material_asset、apply_inspector_material_edit、save_selected_material、rename_selected_material_file、process_asset_events |
| 资产 Inspector | `AssetInspectorPanel.h/.cpp`、`AssetInspectorActions.h/.cpp`、`InspectorPanel.cpp` |
| Scene 绑定/内联编辑 | `InspectorResourceController.cpp`、`MeshRendererComponentDrawer.cpp`、`SetMaterialReferenceCommand.cpp`、`scene/AssetReference*`、`ComponentPropertyRegistry.cpp` |
| 模型材质 | `ModelComponent.h`、`ModelInstance.h/.cpp`、`RenderProxy.cpp`、`assets/AssetLoadJob.cpp` |
| 导入策略/身份 | `assets/import/AssimpMeshImporter.cpp`、`ModelSourceMeta.cpp`、`ImportTypes.*`、`assets/model/ModelAsset.h` |
| 正式着色/纹理 | `shaders/mesh.vert/.frag`、`VulkanRenderer.cpp`、`rhi/vulkan/VulkanModelDrawPass.cpp`、`VulkanTextureSystem.cpp`、`GpuTexture.cpp` |
| 预览 | `editor/preview/ProjectAssetPreviewProviders.cpp`、`MaterialPreviewProvider.cpp`、`ModelPreviewSource.cpp`、`AssetPreviewService.*`、`rhi/vulkan/preview/VulkanAssetPreviewRenderer.cpp`、`shaders/asset_preview_model.frag` |
| Player | `build/PlayerBuildPreflight.cpp`、`PlayerDependencyCollector.cpp`、`PlayerDataBuilder.cpp`、`player/PlayerSceneSession.cpp`、共享 VulkanRenderer 的 standalone 路径 |

以上为本次查得的真实实现入口，不使用旧文档行号作为判断依据。

## 1. 已有能力、未接通入口与真实缺口

### 1.1 独立 `.mat` 已经能创建、编辑和绑定

- Project 当前目录右键 → Create → Material，生成 `Material.mat`，冲突时追加序号，使用新 UUID。
- Material 源 JSON **format_version=1**，`asset_type=Material`；支持读取历史标签/扩展名，不作为新文件命名。
- 内容为 name、RGB base_color、roughness、metallic、字符串 texture_slot。不是完整 CPU 导入材质的序列化镜像。
- Project 选择后由原 Inspector 的 Asset 分支显示预览与 Name/Color/Roughness/Metallic/Texture Slot 控件。
- 参数每次 changed 即保存；Name 每次输入也保存，结束编辑时额外执行文件改名。
- Created/Modified/Moved 经原 ProjectAssetEventQueue 增量更新 Registry、目录缓存和预览失效。
- MeshRenderer 已有 Select Material、Clear、Project `.mat` 拖放；绑定走稳定 UUID 的 Scene 命令。

这些能力应复用，不能再增加另一套 Material 资产创建器、Picker、Selection 或 Scene 绑定命令。

### 1.2 两条内容编辑路径并不等价

| 入口 | 当前写入/通知 | 保存与历史 |
| --- | --- | --- |
| Project Material Asset Inspector | 值意图 → EditorProjectPanel 重验 Project token/UUID/路径/preview key → 保存 → 按 UUID 同步普通 MeshRenderer | 自动保存 `.mat`；不进入 Scene Undo/Revision；没有完整资产内容 Undo |
| GameObject 的 MeshRenderer 内联字段 | InspectorResourceController::apply_material_values 直接改组件 Material 和引用的 MaterialAsset 内容 | 不调用 `.mat` 保存、不发同一资产事件、不进入属性事务/Scene Undo/Revision |
| 更换/清除 MaterialRef | InspectorResourceController → SetMaterialReferenceCommand → 原资源 resolver | Scene Dirty/Undo，保存的是绑定操作；不编辑材质文件 |

内联编辑在引用同一缓存对象时会影响其他引用者的实际画面：普通 Mesh 绘制优先读
`renderer->material_ref().asset->material`。但组件的兼容 Material 副本未必全同步，
磁盘 `.mat` 也未保存；刷新/重载后可能回到磁盘内容。不能把这种内存共享称为完整共享编辑闭环。

Project 内容编辑的同步函数目前只遍历 **MeshRendererComponent**，不会更新导入 ModelInstance 的值快照。
保存失败仍同步当前显示是现有行为；后续必须区分未保存预览与已持久发布，不能静默给出保存成功状态。

### 1.3 数据和安全缺口

- `MaterialAssetSerializer` 检查 envelope/版本/字段类型、UUID/名称非空，但没有复用 CPU 材质的完整有限性及范围校验；
  Inspector Slider 的范围不能代替文件/程序入口校验。
- 保存当前使用 `ofstream(...trunc)`，不是临时文件验证后原子替换；没有内容事务失败恢复。
- 连续拖动/输入逐次写磁盘及发事件，没有按一次编辑提交合并保存；Name 与文件改名耦合，失败可留下名称/路径不一致。
- `.mat` 没有正式的 Texture UUID/语义槽、颜色空间与 UV 编辑入口。texture_slot 是预留文本，不是贴图索引、路径或 UUID 的有效绑定协议。
- 导入 Material Artifact 可以有丰富字段，但没有独立可编辑 Asset Drawer，也没有通用“提取为可编辑 `.mat`”闭环。
- Project 未提供完整模型 Mesh/Material 子资产展开；已有 Model Import Settings 的覆盖选择不能被遗漏。
- C++ 类型都名为 MaterialAsset，但全局 authored 类型与 `sentwin::assets::MaterialAsset` 是两个不同数据模型。
  不能仅移动 include 或把二者互相 typedef 就宣称已统一。

## 2. 当前 Shader 与材质支持矩阵

本表区分“文件可存”“运行时数据能到 GPU”和“Inspector 已提供编辑”。
正式 Mesh/Model 当前使用同一 `mesh.vert/mesh.frag`，但绑定数据不同；Shader 有采样代码不代表所有 Renderer 已接通。

| 项目 | 独立 `.mat` / 普通 Mesh | 导入 CPU 材质 / Model 正式显示 | 当前限制 |
| --- | --- | --- | --- |
| Base Color | RGB 可存、可编辑、可显示；普通 Mesh alpha=1 | RGBA factor × BaseColor 纹理 × 可选顶点色 | ColorEdit 数值未建立独立的作者 sRGB→线性转换规范 |
| Metallic / Roughness | 标量可编辑显示 | 标量乘贴图；roughness Shader 下限 .04 | 都不等于标准 PBR 已完成 |
| BaseColor 纹理 | texture_slot 不接 GPU；普通 Mesh 绑定默认 set1 | 实际采样纹理 RGBA | 不能把输入文件名/UUID字符串当作贴图功能 |
| Normal 纹理 | 无正式入口/数据链 | 导数重建 TBN 后采样；不是直接使用导入 tangent 流 | CPU normal_scale 未进入 ModelInstanceMaterial/Shader |
| Metallic/Roughness 纹理 | 无 | 分离纹理取 R；packed MR 取 B/G | 任意 TextureChannelMapping 没有传入正式 Shader |
| Occlusion | 无 | 取 R，只乘固定 ambient 项 | CPU occlusion_strength 没有传入正式 Shader |
| Emissive | 无 | 有纹理时直接加 RGB，没纹理为 0 | CPU emissive factor 未进入正式 Shader；不是 factor×texture，预览与正式显示不同 |
| UV | 无正式编辑入口 | 每个纹理独立 UV0/UV1 和 mat3 变换 | CPU 能存 0…7；运行时 >1 告警用 UV0，缺 UV1 有回退；不支持任意 UV 集 |
| Binding strength / swizzle | 无 | CPU/Artifact 可存 | ModelInstanceMaterial/UV UBO 没有相应字段，不可宣称 GPU 已支持 |
| Height | 无 | 无 Normal 时把 Height binding 当 Normal 候选 | 不是 Height/Bump/Parallax 实现，不应提供看似有效的高度控件 |
| Opaque / Mask / Blend | `.mat` 无模式；普通 Mesh 按 opaque/default flags | Model 有 mask discard、blend alpha、相应 Pipeline | 非精确透明排序/OIT，不承诺交叉透明表面正确 |
| Double Sided | 无 `.mat` 字段/入口 | 有 CPU 标志、Cull 变体及背面法线翻转；镜像有保守处理 | 导入器对部分非 glTF 数据还有保守双面策略，不等于单一全局默认 |
| Vertex Color | 普通 Mesh 保留旧顶点色乘法 | 可显式启用；默认导入材质不乘辅助顶点色 | 兼容升级必须保留两种旧默认语义，不可统一为黑色乘法 |
| Light / Shadow | 原方向光、Point/Spot 共用当前简化着色 | 同左；方向阴影乘方向直接光 | ambient 固定 base×.18×AO；局部光无阴影；不能借材质工作流重写光照 |
| Unlit / Shader 选择 | 无可配置材质模式 | workflow 只有 MetallicRoughness | UI/Grid 的独立 Shader 不等于 Mesh Material 可选择 Unlit；没有可编程材质/Graph |

### 2.1 当前不是标准 PBR/IBL

正式 fragment 使用 `N·L` 驱动漫反射和 `pow(N·L, mix(96,2,roughness))` 风格的简化高光，
没有基于视向量的完整微表面 BRDF；天空显示不等于材质已接 IBL。
没有环境卷积、预过滤反射、BRDF LUT 的标准 PBR/IBL 材质采样闭环。
本阶段可称 metallic/roughness 参数工作流，不能据类型名或 CPU 预览名称称“标准 PBR 已实现”。

### 2.2 纹理与颜色空间的真实边界

- 导入器按语义设置 Color/Emissive 为 sRGB，Normal/MR/AO 等为 Linear；同一来源按 usage/colorspace/sampler 分键，
  不能将颜色贴图 UUID 直接复用于数据槽而假定它是线性。
- `TextureAsset` 保存用途、格式、Sampler、Mip；Mip generator 有 sRGB 线性域处理和 Normal 归一化路径。
- 当前正式 `GpuTexture` 仅上传单层 RGBA8 Texture2D（UNORM/SRGB）。Cube/HDR/BC 枚举存在不等于上传/压缩能力已完成。
- sRGB image format 负责硬件颜色采样解码；GPU 不应再次 pow 解码。
- mesh.frag 输出没有统一曝光/Tone Mapping/Gamma 段；Scene/Game 离屏颜色目标当前为 RGBA8_UNORM，
  Swapchain 优先 sRGB。不能据此宣称作者颜色、Editor ImGui 展示与 Player 已形成完整 HDR/色彩管理协议。
  后续 PBR 批次须分别测这两条展示路径，不在本轮工作流内顺带改变全局颜色管理。
- 源 PNG/JPEG 的 `.meta` 注册与 CPU 预览不等于已有独立 Texture Import Inspector/正式 `.texture` 生成闭环；
  当前模型 Importer 生成的贴图 Artifact 可实际进入运行时。未来普通材质 Texture Picker 必须显示可运行状态。
- 模型加载和 `VulkanTextureSystem` 已有 CPU 准备、异步上传、驻留、共享 Queue/Ticket/Fence、Descriptor 缓存及退休；
  未就绪/缺失时使用按语义的白色、平法线、MR/AO中性值、黑色 Emissive 默认图，保留所请求 UUID。

## 3. 身份、来源与回退规则

### 3.1 当前身份

| 种类 | 身份权威 | 保存/变更边界 |
| --- | --- | --- |
| 独立 `.mat` | JSON 内 uuid；AssetRegistry 索引 UUID↔路径 | 当前**不要求 `.mat.meta`**；创建/改名不新建第二份 UUID。改名保留 JSON UUID，事件更新路径 |
| 导入原始材质 | 模型 `.meta` 的 material_artifact_uuids、Artifact handle；Mesh/Chunk 源 material_ref | 初始导入器有确定性 ID；Meta 持久化并在重导入时按槽序保留；不是显示名称身份 |
| 导入覆盖 | ImportSettings/ModelAsset 的 source material UUID→target Material UUID | 存于模型 Meta/Model Artifact；依赖图记录目标；不是 Scene 实例覆盖 |
| 运行时 ModelInstanceMaterial | 按**源槽 UUID**保存的派生值 | AssetLoadJob 解析目标后仍把 handle 恢复为源 material_ref，保证 SubMesh/Chunk 查找一致 |
| 内置默认 | 保留 `material:default`，Material 默认白色/roughness=.5/metallic=0 | 不属于磁盘资产；UI 只读。C++ 暴露 shared_ptr 不等于类型本身不可变 |
| Missing | 保留请求 UUID，显示默认并诊断 | 不将缺失 UUID 改写成默认 UUID，否则无法恢复绑定或正确 Undo |

源材质 UUID 当前主要按槽序对应；DCC 重排/拆分材质槽后，不能保证语义上的原材质仍与同一 UUID 对齐。
后续不能用同名材质、节点数组下标或控件标题来补造“稳定身份”。

### 3.2 后续约束

- 独立 `.mat` 是可编辑作者资产；导入 `.material` 是生成产物，默认只读。
  编辑原始材质的入口应明确为修改导入设置，或**显式提取/复制**为新 `.mat` 再建立映射。
- 显式新建/提取才分配新 UUID；只改路径、显示名或材质参数不改变 UUID。不实现隐式实例化。
- 当前 `texture_slot` 原样兼容保留/提示废弃，不猜测它是文件路径、绑定编号或 UUID。
- 如扩展 authored 格式，使用显式新版本（建议 v2），旧 v1 映射成同一 CPU 内容的兼容投影；
  不静默把丰富材质降级写成 v1，也不改已有 UUID。`.mat` 与 `.material` 含义仍分别为源与产物。
- 优先复用 `sentwin::assets::MaterialAsset` 的字段和校验作为公共 CPU 内容基础，补足验证漏洞；
  原全局 MaterialAsset/Material 的兼容适配不能继续成为另一份可独立修改的权威。
  不为此大规模改名、重写资产缓存或制造新的 GPU Material 服务。
- Player 已可直接加载白名单中的 `.mat`；工作流统一不必强制给每个 `.mat` 新建 Artifact。
  如以后选择编译成 `.material`，需单独定义源/产物身份映射和兼容发布，不在本轮假定该编译器已存在。

## 4. 普通 Mesh 与 Model 绑定范围

### 4.1 普通 Mesh

`MeshRendererComponent` 当前一份 MeshRef、一份 MaterialRef，加一个兼容 Material 值副本，
没有多材质数组。普通 Mesh Draw 对整个 VulkanMesh 使用同一组材质因素与默认纹理 Descriptor。
已有 MaterialRef 选择、拖放、清除、Missing 回退和 Undo/Redo；不能称为逐 SubMesh 材质槽编辑。

当前 Scene v4/v5 保存 MeshRenderer 的 material_ref，同时还写兼容 material 值。
加载时有有效引用通常从 AssetManager 材质重建值；因此这些兼容数值不构成可靠的实例覆盖协议。
未来应明确其为兼容/派生数据，不能让场景内联副本与共享资产都声称自己是作者真相。

### 4.2 导入 Model

- ModelComponent 当前仅 ModelRef 与临时 runtime_instance 连接，没有节点/子网格材质覆盖字段。
- 内部节点不是独立 GameObject；Inspector ModelNode 分支只读。Mesh/Chunk 通过原始 material_ref 使用材质。
- 已有 Model Import Settings → Material display and UUID overrides；可选原材质/中性默认显示、选择 `.mat` 或 Material Artifact，
  Apply and Reimport 沿原后台事务。显式 remap 优先于显示策略，目标丢失保留映射并回退。
- `.mat` 覆盖当前只转 RGB/metallic/roughness；texture_slot 不转正式 binding。Artifact 覆盖可保留其丰富内容。
- 映射属于模型导入级，会影响使用同一模型的加载结果；不是某一个 Scene 实例独有。
- ModelInstance 在创建时复制有效材质快照并缓存 material signature；不能指望编辑 `.mat` 的 shared_ptr 自动改变它。
  Project 当前通知未形成对所有既有模型引用者的精确材质更新。可靠现有边界是重导入/重新加载，而非实时热更新保证。

### 4.3 推荐扩展顺序

先使**现有导入级 remap**可读、可定位且共享内容变化精确失效，不重复实现第二套 remap。
如后续确需实例级覆盖，再在现有 ModelComponent 加显式、可序列化的源槽 UUID→目标材质 UUID 表，
经原属性/资源命令、Snapshot、Prefab 与依赖收集接线。优先级应为：
显式实例覆盖 → 现有导入级 remap → 原/默认显示策略 → Missing 回退。

第一版以稳定源材质槽为单位：同一源材质在多个节点出现时一起覆盖，不能宣传为每个 occurrence 独立编辑。
若要逐节点/逐 SubMesh 的独立覆盖，必须先定义可验证的稳定槽键与 Reimport 迁移/冲突策略；
当前 node index/submesh index 不能独自承担跨导入持久身份。
所有覆盖都仍是引用，不复制材质内容、不更改共享 Mesh/Chunk 的源引用。

## 5. Inspector、协调、保存与 Preview 的职责

### 5.1 推荐单向依赖

`Asset/Scene Inspector Drawer（值意图） → 材质资产编辑协调 → 原 AssetManager/Serializer/ProjectAssetEventQueue`

`Scene Renderer 绑定意图 → 原 InspectorResourceController/SetMaterialReferenceCommand → Scene/Registry`

两条链明确分离；共同使用 UUID 解析和已发布 CPU 材质内容。Renderer 消费派生数据，不写作者文件。

- **AssetInspectorPanel**：显示来源、字段、支持能力、保存失败和 CPU/GPU 预览标记；持有输入展示状态，
  不拥有资产缓存、Scene、GPU 或后台任务。
- **MeshRenderer/Model Drawer**：展示引用/槽及 Missing，提供选择、清除、定位共享资产等意图。
  若保留折叠材质内容编辑，也必须委托同一资产协调，不再直接赋 shared_ptr 内容。
- **资产编辑协调**：可从原 EditorProjectPanel 材质方法做窄提取；绑定 Project UUID/lifecycle token、Asset UUID、
  内容版本、Before/After 与编辑来源。路径提交时重解析；Play/Project 变化拒绝旧意图。
  这是编辑协议，不是新的资产缓存/Registry。命名及新文件以实施时最小提取为准。
- **保存服务/Serializer**：统一验证、临时文件写入/flush/复读校验/平台原子替换、失败清理与明确诊断；
  复用已有项目文件/导入提交机制中适用部分，不顺带建立通用资产事务框架。
- **AssetManager/通知**：仍是内容缓存和 Registry 权威；同值不增加内容 Generation。
  完成后发一份原资产事件，精确失效引用和 Preview，不因材质颜色修改重导入 Mesh、重建全部 RenderProxy 或清 GPU Mesh Cache。
- **Renderer**：复用 VulkanTextureSystem、现有上传/Descriptor/退休机制；对普通 Mesh 和 Model 消费同一种已解析材质语义，
  不让 UI 保存 VkDescriptorSet，不每帧扫描磁盘、重读 `.mat` 或重新上传全部贴图。

### 5.2 当前 Preview 不能作为场景真值

- MaterialPreviewProvider 在 CPU 画球，再通过共享 RGBA 上传桥显示；界面已标记 “CPU sphere approximation”。
  它有自己的光照、采样和颜色编码，会用到 normal_scale、AO strength、emissive factor、channels 等
  **正式 Shader 未完全消费的字段**。看见预览变化不能证明场景字段已接通。
- MaterialSource 把独立 `.mat` 转成 CPU 材质的三个因素，不使用 texture_slot。
  其 authored 分支目前只显式判断 canonical `.mat`；Serializer/Project 兼容的旧扩展名在该 Preview adapter 中未同等分流，
  应补兼容测试，不声称所有旧材质预览均正常。
- Model 预览是真实 indexed GPU 离屏绘制、最低完整 LOD，但用 `asset_preview_model.frag`，
  不带真实纹理/Alpha 语义，且有独立 tone/gamma 近似。
  ModelPreviewSource 按源 Chunk material_ref 读因素，未复用 AssetLoadJob 的显示策略/remap 解析，
  因此默认显示/覆盖设置的结果也不能保证与正式 Scene 一致。
- Project 与 Inspector 已共享 AssetPreviewService、可见请求、异步 provider、Generation 拒绝、GPU 完成发布与延迟退休。
  不另建缩略图线程池、ImGui 纹理表或 Preview Renderer。
- 当前材质 Preview dependency stamp 保守折叠所有登记 Texture，而非精确反向依赖；这与
  PersistentArtifactRegistry 已有的 Artifact 反向依赖索引是两个边界，不能说整个项目没有依赖图。

后续先复用统一有效材质解析/策略，消除 remap/default 显示不一致；CPU 预览继续明确近似。
若要求真实材质 GPU 预览，应扩展现有 VulkanAssetPreviewRenderer 复用正式材质数据/Shader 契约，
提供隔离相机/灯光、明确关闭不相关阴影，不加入生产 Scene/Picking。
原尺寸/队列/内存预算、不可见暂停、Fence 发布和最后使用退休规则必须保留；
不能通过每个材质创建完整 Scene Renderer 或同步读回获得“真实预览”。

## 6. 保存、Undo 和运行态策略

### 6.1 推荐工作流约定

| 操作 | 持久化对象 | 历史与 Dirty |
| --- | --- | --- |
| 赋值/清除 Renderer 材质引用；未来显式实例槽覆盖 | Scene/Prefab 组件 | 原 Scene 命令、唯一 EditSession、Revision、Undo/Redo |
| 修改共享 `.mat` 内容 | Project 材质资产 | 不进入 Scene 历史，不因资产变化标记引用场景 Dirty |
| 修改导入显示策略/remap | 模型 Meta/Artifact 事务 | 现有 Apply and Reimport；不是 Scene Undo |
| 提取/复制/改名/移动资产 | Project 文件与 Registry | 原项目文件操作/确认；不伪装 Scene 撤销可恢复文件 |

建议保留“自动保存”使用方式，但改为一次有效控件编辑结束提交一份资产内容：
拖动/连续输入只更新可撤销的内存预览，结束编辑合并验证与一次保存；Escape 恢复 Before。
资产切换、隐藏、Play Enter、Project close 等按明确策略提交或取消，不能依赖控件继续绘制。
保存失败保留可读的未保存/重试状态，或恢复旧值；不得修改磁盘失败却当作已持久发布。
名称显示与文件改名应分成明确意图，冲突/权限失败不产生另一份 UUID。

**当前没有资产内容 Undo，不能称已有。** 推荐在资产编辑协调稳定后增加受预算限制的材质内容历史，
作用域为 Project+Asset UUID+内容版本，Undo/Redo 仍经同一验证/保存/事件路径；不是第二套 Scene CommandStack。
不将普通 Ctrl+Z 在资产控件中误路由成撤销场景绑定。若某批尚未交付资产 Undo，必须界面/文档明确限制，
不能以 ImGui 文本框内部 Undo 冒充整个材质的撤销能力。

### 6.2 Runtime 与冲突

Editor Play 继续锁作者资产编辑。未来显式 Runtime 材质变更如有需求，应单列 API/会话派生状态，
不能因提供共享材质工作流引入隐式实例或将 Play 的值写回 `.mat`。
外部文件修改、Reimport、同 UUID 内容换代需结束/拒绝旧编辑事务并反馈冲突；
不可用面板缓存的旧 Before 无条件覆盖新磁盘文件。

## 7. 分批文件范围、测试与验收条件

以下全部为**后续计划**，不表示本轮已实现。每批先核对当时真实实现，不依赖本文旧行号。

### 批次 A：统一当前三因素的编辑、校验与保存

范围：MaterialAssetSerializer、CpuMaterialAsset 校验适配、AssetInspectorPanel/Actions、
EditorProjectPanel 的材质方法、InspectorResourceController、MeshRendererComponentDrawer；
必要时窄提取 `src/editor/MaterialAssetEdit*`，不增加第二份持久资产。

验收：两个入口同一共享 UUID 更新并可重开；Scene Undo/Revision 不变；无变化不保存/不通知；
有限性/范围、保存权限/磁盘错误、改名冲突、连续拖动合并、Escape、隐藏/切资产/切 Project、Play 锁与外部改动冲突有测试。
若暂不做资产历史，明确仅提供提交/取消、无材质内容 Undo；不把此批包装成完整 Unity Undo 等价。

### 批次 B：公共 CPU 内容与明确纹理引用

范围：MaterialAsset/Material 兼容投影、CpuMaterialAsset、MaterialAssetSerializer v2、
AssetRegistry/AssetManager 既有分支、资产控件/Picker、现有 Texture 导入和 Artifact 入口、Player 源材质读取适配。

验收：v1 无损读取/原 UUID、v2 往返和未知版本拒绝；不猜 texture_slot；
Texture UUID/类型/可运行状态明确，颜色/数据槽颜色空间一致；非法枚举、UV、channels、非有限值统一校验。
先暴露已真实生效字段，未接 GPU 的字段只读标注或不显示，不能加无效果开关。
源图片无正式 Artifact 时明确提示需要导入，不能把能预览当作能发布。

### 批次 C：普通 Mesh/Model 的有效材质与共享更新

范围：MeshRendererComponent/Scene 派生数据、ModelInstanceMaterial、AssetLoadJob 的 remap 解析、
现有材质/纹理 demand、VulkanModelDrawPass/VulkanRenderer 最小接线、既有 Signature/Generation 失效；
精确目标依赖适配沿原 Registry/Scene 通知，不新建缓存权威。

验收：相同 `.mat` 同时供普通 Mesh、导入模型覆盖使用时内容一致；修改影响所有有效引用者，
只更换一个 Renderer 绑定不改资产或其他引用者；已加载模型精确刷新且源槽 key 保留。
覆盖普通 Mesh、完整模型/Chunk/LOD/实例化及回退绘制分支，不只测试 Cube。
贴图上传中替换/删除/切 Scene、负缩放、Mask/Blend/双面、MR通道与UV有 CPU/Shader/可执行GPU测试。
补齐 normal/AO/emissive 等参数传递时单独列明语义变化；不借机升级整个 BRDF、LOD、Hi-Z 或 Meshlet 调度。

### 批次 D：导入材质入口与显式覆盖工作流

范围：Model Import Settings/Meta、Project 资产展示、原 Model/Material Picker、
必要的显式提取服务及 Registry/文件操作。先复用已有导入级 remap。
如确认需要实例覆盖，另批加入 ModelComponent、AssetReference/Property Registry、Snapshot/Prefab/命令与 Player 依赖；
不得只增加 Inspector 字段却漏掉保存恢复。

验收：原材质/默认显示/显式覆盖优先级、重名区分、目标 Missing 恢复、重导入保 UUID、
提取只在用户确认时新建资产；Scene 实例覆盖如交付，需 Duplicate/Delete Undo/Prefab 重开和 Scope 失效测试。
源槽重排无法迁移时明确报告/保留未解析项，不静默错绑。

### 批次 E：预览真实性与依赖精确失效

范围：ProjectAssetPreviewProviders、MaterialPreviewProvider、ModelPreviewSource、
AssetPreviewService/ApplicationSession、VulkanAssetPreviewRenderer 与现有 Preview Shader/发布桥。

验收：相同有效材质解析用于 Scene 与 Preview；区分近似/真实模式；
默认显示/remap、贴图/Alpha/UV/参数覆盖结果可对照；同值不重画、仅相机变化不重读文件，
隐藏/快速切换/旧 Project/在途GPU发布/退休安全；没有 Scene 垃圾对象、Dirty、Undo、同步读回或逐帧资源重建。
GPU 不可运行时只报告 CPU/契约测试，不冒充像素或 Vulkan Validation 通过。

### 批次 F：Player 与最终回归

范围：PlayerBuildPreflight、PlayerDependencyCollector、PlayerDataBuilder、Runtime Asset Registry 安装、
公共材质 loader/Renderer 接线、相关正式 Shader 打包；不另建 Player 材质服务。

当前 collector 已收集 Model 的 material_refs/remap 目标和 Material Artifact 的 Texture bindings；
源 `.mat` 只验证 v1 内容，不从 texture_slot 推导依赖。Preflight 对部分材质缺失可给 fallback 警告，
正式依赖 collector 则可判清单不完整；不能以预检 warning 推断包一定可成功部署。
当前 DataBuilder 按依赖节点复制源 `.mat` 和 Material/Texture Artifact，保留 UUID，
区分 Assets/Artifacts 存储域并生成 AssetIndex/Manifest；不是将所有材质自动编译成另一种格式。
PlayerSceneSession 冷安装只读 Registry 快照，AssetManager 只读登记过的源材质，
Model 材质/纹理由原异步 loader 及共享 standalone Renderer 消费；没有运行时 Assimp 导入。
新 typed source textures 必须补依赖遍历、UUID/类型/版本和读取中换代校验。

验收：Scene/Prefab → 普通 Mesh/Model → 共享 `.mat`/导入材质 → Texture 的闭包、无重复/无漏包、
保留 Missing 诊断；正式 Player 包内 Shader/贴图齐全，独立运行无源码目录/Assimp/扫描回退。
Editor/Player Debug、受影响托管接口（若有）与相关 CTest；
独立包真实运行、画面/Validation 的人工或 GPU证据单独记录，不只凭编译宣布完成。

## 8. 与后续渲染升级的明确分界

1. **当前材质工作流**：资产身份、内容编辑/保存/历史、引用命令、 typed Texture、
   现有 Shader 语义补线、模型 remap、Preview/Player 一致性。
2. **下一阶段标准 PBR/IBL**：明确线性作者颜色与输出变换，视向量及标准 BRDF、
   HDR/exposure/tone mapping、环境卷积/反射预过滤/BRDF LUT、对现有亮度和贴图语义的迁移与测量。
   环境天空或 metallic 字段不能算这阶段完成；另立渲染方案，不夹带到资产保存批次。
3. **更后续 Shader / Shader Graph**：可编程 Shader 资产、属性反射/布局/variant/编译诊断、Graph 与发布依赖等。
   当前不存在相应完整契约，不提前给材质添加无实际实现的 Shader 下拉框、任意 uniform 字典或 Graph 文件格式。

## 9. 本轮验证与未执行项

- 扫描时工作区已有 1117 项修改/未跟踪状态，本轮不覆盖、不暂存、不提交；只新增本文。
- 运行**已有 Debug 测试程序**：AssetRegistry、AssetLoadJob、AssetPreviewRegistry、AssetPreviewService、
  AssetPreviewApplicationSession、TexturePreviewProvider、MaterialPreviewProvider，7/7 通过，8.44 秒。
  没有重新编译这些程序；不是以测试结果证明所有当前源码已完成重建，也不是新工作流验收。
- 查阅 AssetInspectorPanelTests、InspectorResourceTests、AssetLoadJobTests 等测试源码，
  区分已有测试意图与本轮实际运行；当前构建目录缺少的测试程序未计为通过。
- 未修改原生/托管源、Shader、资产格式或项目资产；本轮未执行 Editor/Player 构建、GPU 像素测试、
  Vulkan Validation 或手动验收。仅文档审计不需要创建测试 Scene。
- 仍需后续实测的重点：保存失败后的共享显示、内联值重开行为、
  `.mat` 覆盖热更新、Model Preview 策略差异、透明/法线/颜色空间和正式 Player 发布后的最终画面。

本方案不将标准 PBR/IBL、Shader Graph、资产内容 Undo、实例级 Model 覆盖或真实材质 GPU Preview 计为已完成。

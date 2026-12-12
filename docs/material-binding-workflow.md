# SenTwin Material 绑定工作流

2026-12-10 模型的单面与双面由材质设置决定。FBX 导入采用 Assimp 可读取的源材质标记，缺省单面，`.mat` 的 Double Sided 可显式选择双面。当前 Assimp FBX 读取器对 DCC 双面属性的支持有限，可在共享材质中明确设置。导入器版本 10 通过现有 Reimport 刷新旧的强制双面导入默认值，保留资源 UUID 和用户材质映射。静态模型与普通 MeshRenderer 的镜像变换保持单面面向，方向光的 Opaque/Mask 投影遵循单面、镜像与显式双面设置。

2026-12-08 模型 Prefab 方案将新实例的材质编辑定位到子 GameObject 的 MeshRenderer 稳定槽。Project 的模型材质映射决定默认值，场景绑定记录该实例的槽位覆盖，Project 的 `.mat` Inspector 编辑共享材质内容。槽位可以恢复为模板值。传统实例继续读取 ModelComponent 的材质覆盖，显式转换时按已验证的身份迁移。见[模型技术方案](model-import-architecture.md)及[实施路线](model-prefab-implementation.md)。

日期：2026-10-31。本批是对象材质绑定，不升级 BRDF、IBL、Shader Graph 或模型导入算法。

后续 Missing 状态/紫红回退、解析失败与草稿关闭策略见 [失败安全收敛](material-failure-safety.md)；下文保留绑定批次记录。

## 基线与职责

普通 MeshRenderer 原有单槽 MaterialRef、SetMaterialReferenceCommand、Picker 与 Project 拖放；
Model 原来只有 ModelAsset 的全资产 source material UUID remap，并没有逐对象多槽绑定。
历史源 material/mesh UUID 可能按导入列表位置保留，不能单独充当可靠的子网格身份。

现在 ModelComponent 的 `material_overrides` 是对象绑定的唯一持久权威：稳定槽位 → `.mat` UUID。
ModelAsset 的导入级 remap 不变，源 FBX/glTF、`.meta` 与 Artifact 不被对象绑定命令修改。
ModelInstance 只持有派生材质值/只读源材质，不能保存另一份 authored 材质。
同一个 UUID 的内容仍通过 AssetManager 原通知 → Scene 发布 → Model 派生代际更新，所有引用者同步。

修改槽位影响当前对象；编辑 Project 材质内容影响所有共享引用。没有隐式复制或隐藏材质实例。
MeshRenderer 旧数值编辑旁路现在是只读摘要，不能跳过资产事务/原子保存服务。
材质资产内容仍不支持资产 Undo；绑定操作才进入 Scene Undo。

## 支持与入口

- 普通 MeshRenderer：一个真实槽位；原 Material Picker、Project `.mat` 拖入、替换、清除。
- Model owner：Inspector 的 Material Slots 列出每个真实 node/mesh/submesh 上下文，
  源材质名称、绑定文件/UUID/路径、Missing 与失配状态。每槽可 Picker、拖入、替换、清除。
  ModelNode 子选择仍只读，不因此获得 owner 编辑权限。
- Scene View：复用原射线、可见性过滤和 Bounds 拾取，普通 Mesh 使用鼠标实际命中对象，
  不再误用当前 Selection。当前拾取不能可靠识别 Model 三角形/子网格；拖到 Model 只定位其 owner，
  提示去 Inspector 明确选槽，不修改任意槽位。空白拖放不修改当前选择的材质。
- `.mat` 类型与 Project Registry 归属重验；移动、改名按 UUID 解析新路径。
  已加载资产的绑定不会用旧磁盘内容覆盖尚未提交的编辑预览。
- 绑定清除表示继承：先使用原模型资产级 remap，否则使用原导入材质。
  Missing 覆盖保持 UUID 并显示默认材质，不偷偷恢复上一份自定义值。

## 槽位身份及保守 Reimport 策略

本轮不修改导入磁盘格式来假造不存在的语义槽 ID。`model-slot-v1` 是版本化的完整 canonical guard：
Model UUID、已有 source_node_path、Mesh UUID、Artifact 内容版本、原始子网格 first/count/base 范围，
以及 remap 之前的原始材质内容（含纹理 UUID、语义、UV、通道等）。
材质内容不包含临时 handle/index；纹理列表顺序归一，浮点以固定 classic locale 的 hexfloat 编码。
不使用 `std::hash` 作为持久身份，也不靠显示名称、material ordinal 或临时 node/submesh index 单独识别。

模型创建时建立一次 runtime tuple → stable slot 映射，正式 Chunk 和 legacy 子网格绘制均消费它；
绘制查询借用 mesh UUID，不为每个 Chunk 复制完整 UUID/槽位 key。
选择描边的材质 alpha/双面数据也使用相同映射。未修改 Chunk/LOD/Meshlet/Hi-Z 调度。

精确匹配继续应用；缺少 source path/content version、重复 key 等歧义时槽位只读。
不匹配的旧覆盖仍保存为 orphan，Inspector 明示“不应用”，允许清除及 Undo 恢复，但不会绑定给新槽。
新资源不能赋给已失配的槽；命令 Undo 可以恢复 orphan 记录而不误改当前几何。

这是**保守匹配**，不是完整 DCC 语义身份：几何、节点路径、源材质内容或内容版本变化可能使原本
用户认为相同的槽位失配，甚至使一批槽位失配。用户需检查后显式重新赋值。
完整 canonical key 比短 UUID 占用更多快照/Scene 空间；内存估算计入 key，未声称大模型性能收益。
未来若需要跨几何修改匹配，应在导入源身份层另行设计，不能在此 UI 按名称猜配。

## 命令、异步与持久化

复用 `AssetReferenceSlot` 的稳定槽位字段和原 `SetMaterialReferenceCommand`，仅保存
Project/Scene Scope、对象 ID、槽位 ID、Before/After UUID，不保存 Component/Asset/GPU 地址。
唯一 EditSession 在资源变更前收尾，执行时重验目标和 Scope；普通 Mesh 命令兼容原 slot 0。

Scene/Prefab 的 Model 可选 `material_overrides` 数组每项保存 `slot_id` 与 `material_ref.uuid`。
旧数据缺省空覆盖；版本/类型/UUID/资产格式原语义不变。组件快照、子树复制、Delete 恢复、
作者快照/Play 恢复及 Prefab 合并保留这些值。Prefab 更新按槽位合并，实例本地修改/清除优先。
Player 依赖闭包沿 `material_ref` 递归收集，不遗漏仅对象覆盖引用的 `.mat` 及其纹理。
保留的 orphan UUID 也进入依赖检查，Missing 时需显式清理/修复，不能把它默默排除后发布。

原 async request 的 Project/Scene/runtime generation 验证保留。Model 上传完成 attach 时从
**当前** ModelComponent 读取覆盖；不把请求启动时的旧绑定拷回组件。不为改材质重建整个模型。
资源事件/Project 初始化负责加载材质；Missing 对象覆盖不会触发旧 `material_asset` 的全项目扫描回退。
模型的原资源引用集合同时收集已解析材质的纹理 UUID；集合缓存同时校验几何绑定版本和材质代际，
提交集合也记录材质代际。换贴图/清除后产生新集合，旧集合仍由原在途帧 lease 持有至 Fence 完成。
不会通过改变几何绑定版本触发网格重绑，也不新建 GPU 资源退休权威。

## 显式复制只读源材质

在有效 Model 槽位按“创建可编辑材质副本”：借用当前只读原始材质值，转成现有 `.mat` 字段，
走原 MaterialAssetCreationService 的命名分配、原子创建、Project Registry/目录事件与选择链路。
当前新文件位于 Project Assets 根目录，使用既有 `Material.mat`/编号规则，获得新 UUID；
创建成功切到 Project Inspector。**不自动替换原槽**，用户随后显式选择新文件。
创建不是 Scene 命令，Undo 绑定不会创建或删除磁盘资产。

仅可无损表达的内容允许复制。UV>1、Height 语义、非固定通道、非单位纹理 strength、
normal/AO strength、不能表达的 emissive factor、vertex tint 等拒绝并在 Console 给出原因；
不会静默丢掉源语义，也不改变共享纹理导入配置。原文件和绑定保持不变。

## 验证状态

Windows x64 / Debug 最终相关 CTest **22/22 通过**，7.53 秒，0 跳过/NotRun。
新增回归覆盖逐槽隔离、共享 UUID 更新、命令 Undo/Redo、
清除/Missing、Scene/Prefab 往返、快照复制、迟到 attach、失配保留与 Scope/删除拒绝；
另外检查异步 remap 保留原始源值、显式复制的新 UUID/表达边界、Player 对象覆盖依赖。

- SenTwinEditor Debug 最终构建成功；相关原生测试目标重建成功，增量托管构建成功。
  没有修改 Native/Managed ABI 或公开脚本 API。本批未构建/运行独立 Player 包。
- 22 项包含 MaterialAssetWorkflow、MaterialInspectorWorkflow、ModelInstance、InspectorResource、
  PrefabData、组件/作者/子树快照、Duplicate、ModelDelete、SceneRestore、PlayerDependencyCollector、
  InspectorPanel/AssetInspector、AssetLoadJob、运行时资源引用、Picking policy、材质预览与原阴影材质回归。
- 真实 Vulkan 离屏夹具：indexed draws=2，红/绿像素各 506，Validation errors=0。
  两条 Steam implicit layer JSON 缺失 loader 消息仍存在，不算本批新增 Validation 错误。
  该夹具验证原预览/Shader 与退休路径，不冒充真实 Scene 多槽模型画面验收。
- 最后审计还补上覆盖纹理的原资源集合/材质代际失效，并移除逐 Chunk 查询的临时 UUID/长 key 拷贝。
  无新增 GPU 等待、同步读回、每灯/每材质整场景重复提交；未做 Release 性能测量，不宣称性能收益。

构建与测试日志位于 `build/sentwin/material-binding-editor-verified-build.log`、
`material-binding-final-build.log`、`material-binding-preview-build.log` 和 `material-binding-ctest.log`。
初次新增夹具缺少 UV/Bounds/Transform 的失败已修正，上述是修正并最终重建后的结果。

本步骤不要求单独手动验收；窗口中的拖放/Picker、工业模型真实画面与最终 Player 独立运行
留在集中最终验收，不把 CPU 映射测试或 Editor 构建称作这些手验已通过。

## 实际文件范围

- Scene：`ModelMaterialSlot.h`、`ModelMaterialOverridesJson.h`；原 ModelComponent/ModelInstance、
  AssetReference、ComponentPropertyId、ComponentSnapshot、GameObjectSnapshot、GameObjectSubtreeSnapshot/Clone、
  Scene、CandidateSceneState、PrefabData、PrefabInstanceSyncService、PrefabOverrideService。
- Assets：原 AssetLoadJob 值结果保留 source 材质；PrefabAssetSerializer 的可选覆盖字段。
- Editor：原 InspectorResourceEdit/Controller、ModelComponentDrawer、MeshRendererComponentDrawer、
  InspectorPanel、SetMaterialReferenceCommand、MaterialAssetCreationService、EditorProjectPanel、EditorLayer、EditorI18n。
- 渲染：原 VulkanRenderer 的 load handoff/引用集缓存；VulkanModelDrawPass 的 Chunk/legacy 材质解析、
  VulkanSelectionOutline。没有修改 Shader、模型几何 Artifact、资产 UUID 分配或 Chunk/LOD 调度。
- 测试：ModelInstanceTests、InspectorResourceTests、MaterialAssetWorkflowTests、AssetLoadJobTests、
  PlayerDependencyCollectorTests；CMake 仅给材质创建测试补 CPU 材质校验实现依赖。
- 文档：本文、architecture、editor-progress 与 material-workflow-plan 的后续交付链接。

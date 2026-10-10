# PlayerDependencyCollector：只读依赖清单

本阶段只实现服务与自动测试，没有接入 Build 按钮、复制文件或生成 Player 包。

## 输入与结果

`PlayerDependencyRequest` 持有当前 `ProjectContext`、`BuildSettings`、AssetRegistry、ArtifactRegistry、PersistentArtifactRegistry 条目的值快照，以及 Request Generation。调用方应在构建工作线程调用 `collect()`；它进行同步只读文件访问，不应在 UI 绘制中调用。支持 `stop_token` 协作取消。Project/资产变更后，调用方必须以当前 ProjectUuid 与 Request Generation 拒绝过期报告；最终打包前仍需重新校验文件，不能用一次收集消除外部修改的 TOCTOU。

启用 Scene 保留构建列表顺序，通过 UUID 解析当前路径，不采用 BuildSettings 中可能过期的诊断路径。资源按类型分类、按 UUID 确定排序；每个 UUID 收集一次，依赖边去重排序。每条资源记录 Assets/Artifact/Builtin 存储域、相对路径、大小与格式版本。错误包含分类、UUID、引用链和说明。失败或取消报告中的局部清单只用于诊断，`complete()` 为 false 时不得用于打包。

## 实际收集范围

- Scene v4/v5 的当前组件：Model、MeshRenderer、UIImage、UIText、Script，以及 Behavior/Script 类型安全 AssetUuid 属性；Prefab 实例资产关联。只读持久数据，不建立 Scene 或 GPU 对象。
- Prefab v1 使用现有序列化器验证节点和组件，再递归收集当前组件的资源 UUID。支持 Prefab 资产间通过真实 AssetUuid 属性形成的依赖链；**不新增 Nested Prefab 实例化、Variant 或嵌套文件格式**。
- 复用已登记 Artifact 依赖图。Model v2 只读取容器索引，收集 Material/Skeleton/Animation，内部 Mesh 不当作外部文件；旧 Model v1 读取持久模型文档。Mesh 材质关系使用 PersistentArtifactRegistry；缺少该元数据时明确阻止生成完整清单，不读取全部 LOD/Meshlet 数据来猜测。
- PBR Material 读取真实 Texture Binding，补全 Texture 依赖；旧源 Material 使用现有验证器，不将数字 texture_slot 伪造为 UUID。
- Texture 使用当前 runtime Artifact。源 PNG/JPEG 等只有预览可解码而尚无正式运行 Artifact 时返回 ReimportRequired，不承诺 Player 能直接加载源图片。
- 项目选择的 Input Action UUID 由请求显式传入；`.input` 使用现有序列化器验证项目与资产身份。Font UUID 收集真实字体文件；空字体引用所需的包内默认字体由后续打包阶段处理。
- Script 源文件只进入 `compilation_sources` 作为证据，不进入运行时文件清单。程序集依赖由成功编译目录明确提供 `ScriptAssetUuid → AssemblyUuid`，缺少映射返回 ScriptAssemblyMissing。脚本编译结果、ABI、程序集哈希、包内 .NET 与 Shader 等通用运行依赖仍由预检/后续打包管理，不猜 DLL 文件名。

## 安全与限制

不扫描 Assets/Library，不复制原 FBX、未引用 Scene、缩略图缓存或 Editor 预览资源。路径必须留在对应根目录内；文件缺失、循环引用、重复元数据 UUID、跨注册表类型冲突、身份/格式/索引不一致均有结构化诊断。引用缺失是清单不完整错误，不静默丢弃。

Artifact 校验包含真实头部 UUID/类型/版本、Persistent 元数据、可用的 Registry 大小/时间戳及读取期间文件变化。导入来源有 ModelSourceMeta 时比较源文件/声明依赖哈希与 importer 版本，变化要求 Reimport。来源文件丢失但 Artifact 仍有效时保留 Artifact 并警告；没有足够来源信息时明确 ReadinessUnverified，不声称已证明新鲜度。尚未复验用户当前 ImportSettings 的 settings_hash，也不在此阶段解码并校验全部几何/纹理 payload；完整构建预检与后续打包须保持这些边界。

静态依赖清单不能猜测脚本中运行时拼接路径/UUID 的资源；未来显式运行时资源声明属于独立步骤。没有新增 Scene/UI/Renderer 行为或新的资源格式。

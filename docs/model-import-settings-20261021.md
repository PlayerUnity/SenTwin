# 工业模型导入设置与材质/贴图工作流（2026-10-21）

## 入口与使用

- Project 空白右键 → **Model Import Options**：设置新模型的项目默认值。
- Project 模型文件右键 → **Model Import Settings...**：异步读取该模型已保存的设置。
- 面板按 Geometry、Material display/UUID overrides、Textures/relocation 分区。
- **Apply and Reimport**：后台执行现有 ModelImportJob 和事务；成功后才发布设置及产物。
  Cancel 不写 Meta、不改 Scene，也不启动重处理。
- 普通 Reimport 优先沿用该模型的设置，不再无条件采用当前项目默认值。

参考 Unity 的 [Model Materials 设置](https://docs.unity3d.com/Manual/FBXImporter-Materials.html)
和 [显式对象重映射](https://docs.unity3d.com/ScriptReference/AssetImporter.AddRemap.html) 的职责划分，
但复用 SenTwin 的 Meta、UUID、Registry、导入任务和加载流程，没有照搬 Unity 文件或资源。

## 真实行为

| 设置/操作 | 转换与存储 | 加载显示 |
|---|---|---|
| 默认材质显示 | 仍转换并保存源材质身份与数据、贴图引用和依赖 | 使用中性默认材质；不改源 Artifact，保留源双面标记 |
| 使用原材质 | 保存源材质数据 | 使用现有 PBR/贴图/Alpha 路径 |
| 关闭贴图处理 | 记录所有发现的源引用、嵌入/外部身份、路径和缺失状态，不解码对应像素 | 无对应贴图绑定，不伪装成已导入 |
| 嵌入/外部分别开关 | 在总贴图开关下分别控制；依赖发现独立进行 | 只加载启用并成功生成的绑定 |
| UUID 材质覆盖 | 保存 source material UUID → target material UUID；目标文件加入依赖 Hash | 优先于默认/原材质模式；保留原 draw slot UUID |
| 外部贴图 Locate | 精确原引用 → 用户选择的路径；不移动/改写所选文件 | Apply 后重新读取/解码并发布 |

工业模型节点名称、父子层级、source_node_path、ModelNode 身份和业务关联仍走原路径。
本轮检查发现 `preserve_node_hierarchy` 旧开关并没有实际扁平化实现，因此 UI 明确锁定为
保留层级，说明不支持扁平化；不提供一个看似可关闭但没有作用的选项。
法线、切线、单位、顶点颜色、LOD 使用现有实际处理能力，不另建转换系统。

默认显示并不意味着不导入材料，也不意味着自动跳过纹理解码；是否处理贴图是独立设置。
这可能比旧版 `import_materials=false` 的“直接不转换材料”耗时更多，不能当作导入提速模式。

## 映射、缺失与重导入

- 源材质槽位和目标均使用 UUID；下拉项显示路径与 UUID，仅用于人工选择，不按同名文件匹配。
- 普通 `.mat` 从 UUID 对应的 Registry 路径在工作线程读取，支持其现有颜色、金属度、粗糙度。
  `.mat` 的旧 `texture_slot` 字符串不等价于模型纹理绑定，当前不转换；面板说明并输出诊断。
  选择已导入的 Material Artifact 可沿用其 PBR/纹理绑定。
- 目标缺失时保留映射，加载给出警告并回到显示策略；目标损坏/不兼容由既有读取校验报告。
- 已映射材质的内容 Hash 也纳入导入依赖，修改目标 `.mat` 后 Reimport 不再误判无变化。
- 外部贴图的引用记录独立于是否启用解码；不存在的依赖保留空内容指纹，因此之后出现可失效。
- 关闭、缺失及重新启用贴图时保留纹理 UUID 对应表，显式重新定位不因新路径丢失旧身份。
- 显示状态是**上次成功导入时的文件存在/处理开关快照**，不是实时磁盘扫描或解码成功声明；
  解码失败仍报告 Console。Locate 后需 Apply 才会更新状态。
- 覆盖属于模型导入级设置，影响使用该模型的新加载结果，不是新增 Scene 实例级覆盖系统。
  设置重处理不会修改源模型、Scene 或把内部节点转换成 GameObject。

## 持久版本和兼容

- Model Meta **4**：保存完整 MeshImportSettings、UUID 覆盖、精确贴图定位、源贴图状态和纹理身份表。
  版本 1–3 可读并保留已有 UUID，但缺少完整设置时只能提出项目默认值；需要明确 Apply/Reimport，
  不声称能从旧的单向设置 Hash 还原用户历史选项。
- ProjectSettings **2**：保存嵌入/外部开关；版本 1 在内存兼容，缺少新增开关默认开启，显式保存后写 2。
- Model Container **索引版本 2**：保存显示策略与 UUID 映射，Payload 布局/容器外层版本不变；
  读者仍兼容旧索引 1（默认使用原材质、无映射）。旧引擎不保证能读新索引。
- 兼容 JSON Model 的导入策略有独立 `importPolicyVersion=1`；无此字段的旧文件使用原材质，
  未知策略版本拒绝。正式工业模型加载仍要求现有容器格式，不恢复旧 JSON 模型的运行支持。
- 新写出的材质源资产使用 `.mat`，运行时产物 `.material`；未新建带产品前缀的资产类型。

## 修改位置

- `ImportTypes / ModelSourceMeta`：设置、Hash、源引用与 UUID 持久化。
- `AssimpMeshImporter`：独立依赖发现、材质始终保留、嵌入/外部开关、精确路径重新定位。
- `ModelImportJob`：沿用模型设置，覆盖材质依赖加入事务；仍在后台重处理。
- `ModelAsset / ModelArtifact / ModelContainerArtifact`：显示策略与映射序列化、旧索引兼容。
- `AssetLoadJob / VulkanRenderer`：按 UUID 解析显示材料，后台读取自定义 `.mat`，不借用 UI 裸指针。
- `ProjectSettingsService / EditorProjectPanel`：项目默认值、异步设置面板、明确 Apply/Cancel。

## 验证与限制

自动回归覆盖设置保存重开、项目默认值不覆盖已有设置、默认显示保留源信息、原材质不被改写、
嵌入开关、中文路径、贴图移动/缺失/重新定位、禁用后重新启用的 UUID、用户材质变化、
UUID 覆盖优先级、缺失覆盖回退、旧 Meta/项目设置/容器索引兼容。
Debug `SenTwinEditor` 构建成功，最终日志 `build/model-import-settings-verified-build.log`。
相关 CTest **5/5 通过，14.03 s**：ProjectSettingsService、AssetImport、ModelArtifact、
AssetLoadJob、PlayerDependencyCollector；日志 `build/model-import-settings-final-ctest.log`。
额外覆盖 Registry 从磁盘重建仍保留映射目标、包依赖图包含覆盖材质，以及 Registry 路径仍在
但目标文件实际缺失的安全回退。修改文件的 `git diff --check` 通过。
本轮没有构建 Release 或同步已安装 Editor；手动验收需使用这次 Debug 构建。

未进行真实 Editor UI/画面验收，不以单元测试声称视觉或完整工业设备交互已经验收。
未实现自动提取嵌入贴图、按文件名猜测材质、逐 Mesh 增量导入、模型解包或实例级材质编辑。
源材料/拓扑被外部工具重排时，仍受现有导入器槽位身份能力限制；不是任意源重排的语义 UUID 迁移。
旧设置缺失的模型需要用户确认新设置。Player 打包后的覆盖材质部署未做真实运行验证。

## 用户手动验收清单

1. 新模型分别以默认材质和原材质显示，比较轮廓、颜色与源节点名称。
2. 设置关闭重开，普通 Reimport 后确认仍使用该模型设置；改变项目默认值不覆盖它。
3. 为一个源 UUID 选 `.mat` 覆盖，Reimport、重开项目，确认映射、颜色及其他槽位不变。
4. 在测试副本移动外部贴图，确认缺失提示；Locate 到中文/空格路径，Apply 后恢复。
5. 分别关闭嵌入/外部贴图，再启用，检查源引用与 UUID 不丢失。
6. Cancel 不改变设置和 Scene；Apply 在后台进行，面板继续可操作，无虚假成功状态。

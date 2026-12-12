# SenTwin 模型 Prefab 实施路线

2026-12-08 确定实施方向。本文定义后续交付与验收。现有实现仍按已发布的 ModelComponent 路径读取场景。目标数据规则见 [模型导入与 Artifact 技术方案](model-import-architecture.md)。

## 目标工作流

1. 在 Project 导入 FBX、OBJ、glTF 或 GLB。选中源模型可预览，查看导入状态、子资源、材质和缺失依赖，修改设置后应用并重新导入。
2. 把模型主资产拖入 Scene 或 Hierarchy。创建一个与模型 Prefab 关联的实例根，以及真实的子 GameObject。展开层级就能选中具体零件、双击取景、移动、旋转、缩放或挂组件。
3. 在 Project 设置模型的默认材质，在场景子对象上替换本实例的材质引用，在 Project 材质 Inspector 编辑共享 `.mat`。覆盖可逐项 Revert。生成的模型 Prefab 由重新导入更新。
4. 重新导入后，已有实例保留独立摆放和用户修改，继承其余模板更新。项目装配可保存为用户创建的 `.prefab`。模型 Prefab Variant 用于保留来源并复用装配改动。

该流程采用 Unity 6 的模型 Prefab、实例、覆盖和 Variant 关系。具体实现沿用 SenTwin 的导入器、资源身份、Scene 格式和 Vulkan 资源生命周期。[Unity 6 模型导入](https://docs.unity.com/en-us/engine/6000.0/manual/assets-and-media/asset-types/models/importing/importing-model-files) · [Unity 6 实例覆盖](https://docs.unity.com/en-us/engine/6000.0/manual/working-with-gameobjects/prefabs/override/prefab-instance-overrides) · [Unity 6 Prefab Variant](https://docs.unity.com/en-us/engine/6000.0/manual/working-with-gameobjects/prefabs/prefab-variants)

## 阶段一　生成模型 Prefab 与持久身份

- 在 `ModelImportService` 的候选导入事务内生成 `PrefabData`。版本化的 `.model` 数据承载生成模板。`.meta` 持久记录模型 Prefab UUID、源节点身份映射及子资源身份。资源注册表提供模型 Prefab UUID 到当前 Artifact 版本的解析，普通 `.prefab` 保持自己的读取和保存入口。
- 为有效源节点生成 Transform，为有几何的节点生成 MeshRenderer 快照。实例根使用稳定模板 ID。保留源顺序、单位和有效枢轴，验证坐标转换只应用一次。一个节点对应多个绘制范围时，用其 Mesh 子资源导出相应的网格和槽位描述。
- 模型导入面板沿用原设置、依赖诊断和预览服务。生成资产以只读来源注册。子 Mesh 和导入材质的身份随模型主资产发布。
- 发布前校验源文件及设置指纹、完整依赖、模板树、子资源引用和身份唯一性。保留上一代注册快照直到候选完整可见。导入失败、取消或过期时，引用方继续使用已发布版本。

**验收** 同一模型重复导入、移动和改名后仍可按原 UUID 找到。重名节点保持独立身份，调整顺序后稳定匹配。子 Mesh 的局部坐标与已有渲染结果一致。遇到损坏模板、歧义或无法等价表示的变换时得到明确诊断，原版本可加载。

### 阶段一的落盘与读取

模型容器的 Artifact 头仍为版本 2。索引版本 3 增加校验和及只读模板字段。通过索引即可还原 PrefabData 的节点和组件描述，以及 MeshRenderer 的多网格、多材质槽绑定。范围指向容器内的已有 Mesh，使用同一份局部坐标和局部矩阵。空枢轴和镜像原样参与层级计算。

源文件旁的版本 5 `.meta` 保存源 UUID、原 Model Artifact UUID、Prefab UUID、节点和子资源的匹配证据，以及当前代际的 Artifact 路径。发布的模型位于项目的 `Library/Artifacts/model-generations/<generation>/<model-uuid>.model`。持久 Registry 通过 Prefab UUID 解析模板和当前代际，重建时从源文件的 `.meta` 选取有效文件。Project 中仍从源模型进入 Inspector。

导入先校验完整候选并写入独立代际，再在 Registry 中记录候选与上一代。最后以原子替换 `.meta` 切换可见代际。提前打开 Registry 的读者仍可使用原文件。已退出发布范围的代际当前保留在 Library，便于旧快照读取，磁盘回收留待接入代际租用管理。

Assimp 有可用的 `persistent_id` 元数据时优先使用。其余匹配依赖局部变换、几何、层级和资源绑定的组合证据。相同输入允许重用经过验证的顺序。源重导出若同时改变多项证据，导入可能要求先解决歧义。受控骨骼入口的适用条件见下文，其余资产沿用原模型导入链路。

## 阶段二　用真实 GameObject 实例化静态模型

- 复用 Project 模型拖放的作用域、落点和插入顺序。模型主入口解析到生成模板。释放后在宿主提交点通过 `PrefabInstantiationService` 和 `InstantiatePrefabCommand` 预构建并提交整棵实例树。一次成功拖放记一条历史，Redo 恢复首次分配的 GameObjectId。Scene 中的放置和 Hierarchy 中的插入使用同一命令。
- 子节点进入现有 Scene GameObject 层级及 Transform 更新。Hierarchy、Inspector、取景、拾取、描边和 Gizmo 使用实际子对象 ID。骨骼、蒙皮与动画留到最后阶段验收。
- 扩展 MeshRenderer 的模型子资源引用与稳定材质槽，以子对象的世界矩阵提交几何。共享原 Mesh、Material、Chunk、LOD、Meshlet、GPU 缓存和资源退休。包构建收集模型 Prefab、子 Mesh 和材质依赖，Player 打开场景时从已生成资产还原。
- 场景保存实例根和子对象身份、当前值、模板关联与同步基线。面板提交与异步资源加载按 Project、Scene、实例和资源代际核对，Undo、删除或切换场景之后到达的结果安全取消。

**验收** 一个带空枢轴和两件网格的模型可在同一场景拖入两次。测试逐个子对象的 Transform、层级、材质槽、选中 ID、保存重开、一次撤销及 Redo。对比整机移动和独立零件移动的坐标、拾取与描边。无有效父级、过期载荷或中途失败时，场景树、选择和历史保持一致。

## 阶段三　编辑覆盖与重新导入同步

Alt 拖放的测试实例可编辑 Name、Active 和子节点的局部 Transform。实例根的缩放可逐项还原，位置、旋转、父级和同级顺序作为场景摆放保留。子对象的 MeshRenderer 用稳定槽 ID 保存材质覆盖，清除后重新继承导入默认值或 Project 材质映射。选择实例根可查看整棵树的覆盖，选择子节点可查看它自己的覆盖。

逐项还原和解除关联使用 Scene Undo。解除关联保留当前值和网格子资源引用。可添加场景子对象和用户组件，显式移除继承节点或 MeshRenderer 会记录模板身份。继承节点的手动换父和重排需要先解除关联。生成模板的 Apply 始终为只读。作者数据及结构移除记录随正常 Scene Save 保存。

Reimport 先完成资产事务，随后用已保存的模板基线和稳定节点、槽位身份为当前 Scene 预备整批合并。成功时更新已打开实例并通过现有 Revision 标记场景，同一 Scene 的旧 Undo/Redo 快照作废。打开已保存 Scene 时执行同一合并，磁盘上的原 Scene 由用户正常保存时更新。已发布资产发生 Scene 合并失败时保留现有实例和基线，Inspector 提供诊断及重试。源删除造成的冲突保留原对象和作者数据，旧几何只能继续使用仍被持有的对应版本资源。

- 复用属性命令、EditSession、资源选择器和组件 Descriptor。逐项支持子节点名称、Active、Transform 和材质引用，再验收用户组件和添加子对象。根位置和旋转按摆放处理，根缩放进入覆盖。新增节点、新增组件、移除模板项分别用可序列化的结构覆盖表达。继承节点的换父由源重新导入或解除关联后的编辑完成。
- 覆盖按模板节点和稳定属性、组件或材质槽身份定位。场景提供逐项 Revert 和实例 Unpack。导入模板在 UI 和命令校验中都使用只读来源。已有逐项可写 Apply 用于支持的用户 Prefab 字段，沿用源校验、写盘和 Undo 边界。
- 扩展 `PrefabInstanceSyncService`，以旧模板、当前实例和新模板制订整批同步计划。继续沿用 GameObjectId、已修改属性、用户组件和用户子树。模板新增节点自动实例化，已确认无用户修改和引用的旧派生节点可以移除。对匹配歧义、曾被编辑的已删除节点和失配材质槽保留实例值并显示冲突。
- 项目导入与 Scene 编辑使用原有历史边界。重新导入提交资产版本和派生更新，用户的覆盖、Revert 和 Unpack 进入 Scene Undo。同一 Scene 的同步先准备并重验整批变更，再在安全提交点一起发布树、节点映射和基线。失败或过期时保留上一个有效实例及其基线。涉及冲突的对象可继续引用安全的旧资源版本，旧资源按既有借用与退休规则管理。当前场景的显式修改随正常 Save 持久化。已关闭场景在加载时按其保存的基线合并新模板。

**验收** A、B 引用同源模型。A 旋转阀柄、换材质、挂碰撞体，B 继承默认值。重新导入后验证未覆盖字段、节点新增、删除和父级变动，以及 A 原有覆盖和对象 ID。另测缺失源、歧义、失败注入、旧结果迟到、保存重开和只读 Apply 拒绝。

## 阶段四　兼容转换与默认入口

- 旧 ModelComponent 场景和 Prefab 继续可加载，并保留传统模型实例的编辑权限。为已有模型实例提供显式转换，预览迁移的子树、原根 ID、摆放、场景子对象和材质覆盖。资源与身份可充分解析时整批提交，使用一次 Undo 回到原实例。未匹配的旧材质覆盖带原值和身份进入诊断。
- 既有 `.scene`、`.prefab`、模型与材质 UUID 和所有兼容别名按原规则读取。转换以当前场景的显式操作开始。生成的模型 Prefab 在 Project 仍以源模型主资产出现。
- 在 Inspector 的旧 Model 组件中选择「预览模型 Prefab 转换」，核对新增模型子树、保留的场景子对象和材质覆盖，再确认。转换保留根对象 ID 和摆放，生成零件在撤销后重做时使用同一批 ID。已加载的产物须与当前发布的静态模板内容一致，旧材质覆盖须能对应到稳定槽。未匹配的槽保留在旧实例中，处理后可重新预览。
- 使用相同 Release 构建和资产验证小模型、带重名和空枢轴的模型、复杂工业模型，以及大量重复实例。对比导入首帧、打开场景、编辑子对象、重新导入、帧时间、CPU/GPU 内存与打包依赖。记录 GameObject 数量增加带来的对象及序列化成本，核对网格共享、现有分块、LOD 和渲染批次。

**默认切换条件** 前三阶段的静态模型、Override 与重新导入端到端验收通过，兼容加载和显式转换通过，Editor 与 Player 使用生成资产成功恢复，并完成大模型性能对照。自动门禁通过后继续保留旧默认，经同版 Editor 和独立 Player 包集中手验确认，再切换受支持模型的默认入口。

Player 包在所属 `.model` 的资源记录中保存模型 Prefab UUID 和发布代际。构建预检校验关联，依赖收集从场景覆盖和模型默认值追踪材质与纹理，并校验内嵌 Mesh 和槽位。包内保留一个模型容器，Player 从包内索引解析模板和内嵌网格。旧包继续按原记录读取。

2026-12-09 Release 门禁中，独立 Player 包已通过 Vulkan 绘制与关闭验证。真实 sx1 模板已发布，生成实例的子树准备在约 340 秒后仍未进入场景保存。复杂样本没有有效的新路径对照，默认继续使用 ModelComponent。

## 阶段五　模型 Prefab Variant、嵌套与骨骼

- 接入以生成模型 Prefab 为基础的 Variant。用户 `.prefab` 保存本地覆盖和基础资产关联。场景实例可把支持的覆盖应用到明确选中的可写 Variant，生成来源仍随导入重新建立。
- 接入普通 Prefab 中的嵌套模型实例、引用映射与 Player 依赖闭包。覆盖按各自最近的可写模板作用域校验。
- 在静态链路验收后，接入骨骼层级、蒙皮及动画绑定。验证骨骼身份、动画轨道、播放重开及重新导入时的可编辑零件映射。

**验收** 用同一模型创建两个 Variant，其中一个包含局部材质替换。重新导入基座后验证两边的继承与覆盖，再验证嵌套场景的保存重开、解包和 Player。骨骼与动画能力按各自的真实资产复验后启用。

在 Hierarchy 选中普通父对象，用现有「保存为 Prefab」命令保存它和已摆放的模型实例。外层资产使用版本 3 保存嵌套发生点和内层来源。场景使用既有模型合并路径更新每个发生点。「仅解包外层 Prefab」保留内层关联。首版允许普通外层到一个或多个生成静态模型或模型 Variant，引用按发生点校验。[Prefab 数据模型](prefab-data-model.md) · [Unity 6 嵌套 Prefab](https://docs.unity3d.com/6000.0/Documentation/Manual/NestedPrefabs.html)

### 骨骼与蒙皮预览

在 Project 的模型导入设置中打开 `Rig` 分组，启用 `Enable skinning (preview)` 并重新导入。按住 Alt 拖入 Scene 或 Hierarchy 可放置生成实例。普通拖放使用传统 ModelComponent，并以绑定形状显示该模型。通过实例中关节 GameObject 的局部 Transform 编写静态姿势，场景保存这些覆盖。同源实例各自持有关节姿势，共享网格和骨骼资产。刚体部件使用现有 MeshRenderer 路径，蒙皮绘制通过独立 Vulkan 顶点路径使用当前关节矩阵。包内加载已生成的 `.model` 和 `.skeleton`。

首版支持 glTF 和 GLB，整个模型最多 64 个关节，每顶点最多四个有效影响，每个蒙皮网格最多 65,536 个顶点。通过 PrefabNodeId 标识关节，导入时把源权重索引重映射到按稳定 ID 排序的网格关节表。重新导入重验关节与网格的身份、父级及绑定关系，不能证明一致时拒绝发布。已验证的上一代继续可读。缺失关节、无效矩阵或无效权重均阻止错误的蒙皮形状进入绘制。

蒙皮 Bounds 由当前姿势的 CPU 顶点计算，主视图使用它做可见性判断。每视图每帧最多提交 64 个蒙皮网格绘制项，超过预算的绘制项会隐藏并记日志。此阶段的蒙皮主视图支持透明与不透明材质，蒙皮阴影投射、描边、逐三角形拾取、Chunk/LOD、变形目标、解除关联、Variant、嵌套、IK、Humanoid 和重定向暂未开放。可移动独立零件和实例根。需要另一个实例时，从同一源模型再次放置，以保留关节关联。

### 基础动画预览

在 Rig 导入设置启用 `Import joint animation Clips (preview)`，重新导入后从受控的 Alt 拖放入口放置实例。在实例根 Inspector 的 Model Animation 中选择 Clip，设置是否自动播放、循环、开始秒数和速度。Scene 保存这些配置，Play 中的 Play Clip、Stop Clip 和采样时间只作用于当前会话。顶部 Pause 暂停采样，Step 前进一步，Stop 恢复作者场景。非循环 Clip 到终点后保持末帧，Stop Clip 恢复作者姿势。

导入子集为 glTF／GLB 蒙皮关节的 LINEAR 平移、缩放和旋转通道，旋转使用四元数球面插值。源变换只在导入时统一坐标和单位。采样只替换明确声明的关节通道，其他通道保持作者值。当前最多 32 个 Clip，每 Clip 最多 65,536 个关键帧，单模型最多 131,072 个关键帧。STEP、CUBICSPLINE、变形目标、非关节轨道和会重复驱动蒙皮渲染节点的绑定会被拒绝。Animator、混合、Timeline、重定向、IK 和播放中热重载留在后续阶段。

当前场景的 Clip 引用在兼容重导入后按 UUID 保留。Clip 缺失或绑定无效时显示诊断并回到作者姿势。Player 发布预检拒绝缺失或无效的 Clip 依赖。集中验收时在同源两个实例上分别配置自动播放和静止，检查 Play、Pause、Step 和 Stop，再保存重开并运行独立包。

## 回归入口

阶段实施时显式构建拥有用例的 Release 测试目标，再运行 CTest。以下为复用的现有入口，新增覆盖按阶段接入。

| 验收范围 | 现有回归入口 |
|---|---|
| Artifact、实例与网格绑定 | `SenTwinModelArtifactTests`、`SenTwinModelInstanceTests`、`SenTwinModelBindingsTests` |
| 创建、同步、覆盖与 Apply | `SenTwinPrefabDataTests`、`SenTwinPrefabApplyPlanTests` |
| 拖放、Hierarchy、Inspector 与材质 | `SenTwinModelAssetDropTests`、`SenTwinHierarchyPanelTests`、`SenTwinInspectorResourceTests` |
| GameObject 选中与描边 | `SenTwinScenePickingPolicyTests`、`SenTwinSelectionOutlineTests` |
| Player 依赖与运行 | `SenTwinPlayerDependencyCollectorTests`、`SenTwinPlayerDataBuilderTests`、`SenTwinPlayerSceneSessionTests` |

截图先生成候选，再核对选择、权限、交互和历史断言。手验使用同一 Release 和同一测试工程，对照导入设置、拖入两次、编辑一个零件、重新导入及保存重开。

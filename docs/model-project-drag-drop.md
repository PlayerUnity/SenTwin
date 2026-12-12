# Project 模型拖放（2026-10-17）

## 模型 Prefab 拖放目标（2026-12-08）

Project 中的模型主资产代表导入生成的模型 Prefab。拖到 Scene 或 Hierarchy 时，共用现有落点与插入规则，由 Prefab 实例化命令一次创建根和真实子对象。完成后选中实例根，可展开并编辑独立零件。一次拖放产生一条 Undo，Redo 恢复实例根与所有子对象的首次 ID。

载荷保留项目和 Scene 作用域，携带稳定模型身份及预期资源代际。接收方在提交时解析模板，验证编辑权限、父级及完整资源状态。材质、导入设置和共享资源内容仍通过对应的 Project 或实例编辑入口处理。详细实施和默认切换条件见 [模型 Prefab 实施路线](model-prefab-implementation.md)。

下文记录当前的 ModelComponent 拖放实现及兼容边界。

## 静态模型 Prefab 测试入口

按住 Alt 开始从 Project 拖动已生成模板的静态模型，再释放到 Scene 或 Hierarchy。拖动开始时固定模板所属资源代际。Scene 继续使用现有落点规则，Hierarchy 继续使用父级及同级插入位置。普通拖动继续走 ModelComponent。

实例根承载摆放。源根和各级枢轴使用原局部变换，有几何的真实子对象使用内嵌网格 MeshRenderer。同一模型实例之间共享几何。Scene 保存实例树、绑定和基线，整棵实例占一条 Undo。模型源代际失效时，保留保存过的对象与绑定，按 Missing 显示。该入口用于 Editor 验证，重新导入的覆盖合并将在阶段三接入。

## 操作规则

Project 模型源资产拖入 Scene 或 Hierarchy 都创建新的普通 Model GameObject，
不重新导入源文件、不复制模型资产、不替换目标对象的 ModelComponent，
不自动创建 Collider。Inspector 的 Model 引用拖放仍是替换引用。

- Scene：鼠标射线优先命中现有可见对象的缓存 World Bounds；未命中时与
  Y=0 地面求交，再回退到射线前方 10 个世界单位。标记显示模型原点落点。
- Hierarchy 空白：创建根对象。
- 对象行中央：创建其子对象，Local Transform 为模型默认值（原点、单位缩放）。
- 对象行上/下三分之一区域：同级插入，显示插入线；中央显示目标边框。
- 创建后使用共用选择系统选中实例，并展开祖先路径。
- 每次释放只提交一条 CreateGameObjectCommand；Undo/Redo 保留 UUID、名称、
  父级、位置与同级顺序。场景保存仍使用原 ModelComponent / Snapshot 格式。

## 身份与生命周期

拖动载荷为有版本的值数据：Project UUID、项目 Generation、Scene Generation、
Model Artifact UUID。ImGuiCond_Once 固定拖动开始时身份，不随每帧刷新而重盖身份。
接受端通过当前 PersistentArtifactRegistry 解析移动后的源路径；提交时通过既有 Artifact Registry
解析模型 UUID，不在 UI 中加载 .meta 或执行模型导入。

悬停不创建临时 GameObject、不推进 GPU 上传、不修改 Scene Dirty 或 Undo。
释放先记录值请求，完成面板遍历后再执行命令，防止 Hierarchy 遍历中修改容器。
提交重新验证项目、Scene、编辑状态、父对象与源资源；Escape、失焦、过期载荷、
零尺寸视口、奇异父矩阵安全拒绝。异步实例加载、删除及 Undo 取消继续沿用现有
Scene 稳定 ID / Generation 生命周期，不新增平行加载器。

GameObjectSnapshot 增加可选的内存 sibling_index，区别于容器 insertion_index。
Scene 恢复及捕获使用它保留实际同级顺序；旧调用未提供该值时维持原有语义。
这是命令快照字段，不增加 Scene 磁盘格式字段。

Project 内移动模型文件夹/文件和 Inspector 模型引用替换也读取同一 UUID 载荷。
其他资产类型的既有拖放行为不扩展。

## 已知边界与验证

这是交互语义对齐，不是完整 Unity 放置系统。当前 Scene 命中基于现有 Bounds，
**不保证贴合真实三角面**，也没有法线对齐、网格吸附或完整模型 Ghost 预览。
Hierarchy 目标是普通 GameObject 行，不为导入模型的虚拟 ModelNode 创建另一套对象。

自动测试覆盖载荷格式、项目/Generation 隔离、Scene 切换失效、Hierarchy 插入规则、
射线坐标转换、地面/相机回退和非法输入；扩展共用创建命令测试覆盖 Model 的中文名称、
父级、顺序、位置与 Undo/Redo 稳定 ID。已有模型生命周期和项目隔离测试作为回归。
初版未完成真实鼠标拖放及大型模型性能验收，不能以自动测试代替。

2026-10-18 修复：初版错误地要求 FBX/OBJ 源文件存在于普通 AssetRegistry，导致
拖动源无法产生 UUID、所有目标均拒绝。现复用 Project 预览使用的 Model Artifact UUID，
只通过 PersistentArtifactRegistry 查询源路径，并拒绝缺失、删除中、失败及越界映射。
新增“普通 Registry 没有 FBX，但模型 Artifact 存在”的回归测试。

修复后 Debug 构建及 6 项相关 CTest 通过；使用独立副本 AK117 实际验证了拖入 Scene、
Hierarchy 空白和 Main Camera 内部创建子对象，三个拖动分别只执行一条创建命令，
模型加载并显示，日志没有 VUID 或 error。没有修改原项目或保存测试 Scene。
完整 Undo/Redo、同级拖放边界及大模型拖动性能仍需用户验收。

验证结果：SenTwinEditor Debug 构建成功；10 项相关 CTest 通过，包含本轮重新构建的
ModelAssetDrop、CreateGameObjectCommand、SceneRestoreTransaction 测试；后者实际验证
Scene 中间插入、根排序、捕获后删除/恢复的同级顺序。其余既有测试作为回归运行。

## 手动验收

1. 已导入的小模型拖入 Scene：观察落点标记，释放后一个实例被选中。
2. 拖到 Hierarchy 空白、对象中央、对象上方/下方：检查根/父级/排序；原对象模型不变。
3. Ctrl+Z / Ctrl+Y：一个实例完整撤销和恢复，不重复导入；保存重开检查位置与父级。
4. 拖动途中按 Escape、移到非目标窗口释放：不创建实例，不新增 Undo。
5. Inspector Model 区域仍可替换引用；Project 内模型文件移动仍正常。
6. 中文/空格模型名、已删除或尚未导入完成的模型、零缩放父级安全处理。
7. 大型模型拖动时确认悬停不触发重复加载；首次实例加载成本单独观察。

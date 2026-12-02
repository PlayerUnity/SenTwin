# Hierarchy 最终验收记录（2026-10-19）

## 2026-10-22 独立 Panel 自动 UI 补充

真实 HierarchyPanel 已在独立 GLFW/ImGui 窗口中执行鼠标/键盘输入、渲染与截图比较，
包含 Ctrl/Shift、多选、改名、实际行源拖动换父/上下插入/取消、删除 Undo/Redo 及失败回滚。
23 个检查点重复三次通过且超容差像素为 0，相关 CTest 18/18；不存在截图遮罩。
详见 [自动 UI 回归](hierarchy-ui-regression.md)。本结果不覆盖正式 Editor 的 Vulkan/OS 输入路由、
大型模型和既有跨面板/生命周期组合，不能据此关闭下面未完成的人工验收项。

## 结论与口径

**当前不能判定整体验收通过。** 最终 Debug 链接和小场景真实鼠标拖动已完成，
静止列表复用尚未达标，多选长拖及 sx1 大型模型验收仍未完成。不得把纯策略/命令测试等同于实际拖放正确，
也不得把视觉参考 Unity 表述为具备完整 Unity Hierarchy 能力。

本轮仅核对、构建、测试、添加低频诊断和记录，不新增模型解包、源节点编辑或多 Scene。
工作树中已有大量其他模块修改，未重置或覆盖它们。没有删除/Reimport 用户资产或保存用户场景。

## 13 项检查状态

| 项目 | 实现与自动证据 | 真实验收状态 |
| --- | --- | --- |
| 1. 标题、行高、缩进、图标、选中 | HierarchyPresentation 统一行；24px 基准行高、14px 缩进/图标；Theme 和 ImGui 测试 | 最终程序 AK117 和 689 节点模型已观察；多 DPI 未重测 |
| 2. 对象/模型/源节点身份权限 | 源节点 owner ID+index，只读 Inspector/菜单，无 Gizmo 或对象修改快捷键 | 最终程序再次确认源节点只读 Inspector、层级标记和 Gizmo 隐藏；展开箭头未改变原选择 |
| 3. 展开、搜索、多选、键盘 | 完整展开对象行用于范围；Ctrl/Shift、锚点、导航纯策略及 ImGui 焦点测试通过 | 单击、F2、Escape 确认；Ctrl/Shift 鼠标及实体方向键仍待验证 |
| 4. 三方同步与聚焦 | Scene Picking/命令事件才展开祖先、请求一次性定位，不逐帧滚动 | 单击与 Inspector 同步、双击 689 节点模型 Scene 聚焦确认；Scene 反向定位组合未验收 |
| 5. 创建/改名/复制/删除/粘贴 | 现有 CommandStack/Transaction；单对象直接 Duplicate；多子树 Copy/Paste/Delete/Cut | F2 进入、Escape 取消且无 Dirty 确认；其他组合仅自动测试 |
| 6. 单/多对象拖动与排序 | 新作用域载荷、规范化子树根、两阶段批量命令及回滚；核心命令测试通过 | 最终版单对象中央换父、标题移根、行上边缘排序实际成功；多选及行下边缘待验收。689 节点模型两次工具拖动未形成提交，原因未定，不标通过 |
| 7. 滚动/悬停展开/取消 | 边缘滚动 50ms 节流、650ms 延迟展开；Escape/失焦清载荷；策略测试 | 长拖、跨裁剪边缘、失焦和取消实际操作未验证 |
| 8. Local/World 和负缩放 | keep-world、不可逆/剪切拒绝；容差不再随平移大坐标放宽 | 变换及批量测试通过；真实鼠标配合 Inspector 数值未验证 |
| 9. Undo/Redo/磁盘/Prefab | 单次批量历史、顺序及失败回滚；真实 .scene 保存重开、Prefab 数据测试通过 | 最终版单对象换父、移根的 Undo/Redo 及排序 Undo 实际确认；批量、Editor 保存重启、Prefab 拖入组合未验证 |
| 10. 异步加载/失败/删除恢复 | Scene 生命周期及 ID 校验沿用；失效源选择清空而不升格为 owner 编辑权限 | 前轮见过 Loading→Ready；Missing/Failed、删除恢复未实机验证 |
| 11. Play/Stop/切换/退出 | 原有身份、快照、作用域重置；本轮补跑相关自动测试 | 两个独立项目分别启动；小场景正常退出及 GPU drain 日志确认；Play/Stop 和运行中切换未重验 |
| 12. Project 模型创建 | PersistentArtifactRegistry 的 Model Artifact UUID 路径保留；与已有对象移动载荷隔离 | 前轮 AK117 拖入 Scene、Hierarchy 根和父对象成功；同级位置及新版未重验 |
| 13. 替换引用/Project 文件移动 | Inspector 替换路径保留；模型移动 UUID 路径测试；对象→Project 单根保存 Prefab 已适配新载荷 | 本轮实际替换、移动及 Prefab 保存未重验 |

## 本轮构建和测试

- SenTwinEditor：2026-10-19 用户关闭旧进程后，最终 Debug 构建成功，Managed 部署与依赖部署完成。
  先前 LNK1168 的程序占用阻碍已解除。
- MSVC EditorLayer 节数超限的 `/bigobj` 修正已编译验证。
- 16 项核心 CTest 已重新构建并运行，全部通过：TransformHierarchy、EditorSelection、
  HierarchyInteraction、EditorTransformEditTransaction、GameObjectPropertyCommand、
  Create/Delete/Duplicate/ReparentGameObjectCommand、EditorTheme、HierarchyPresentation、
  ModelAssetDrop、EditorSceneManagement、EditorHierarchyFilter、PrefabData、SceneRestoreTransaction。
- 额外 ProjectLifecycle、PlayModeIdentity、EditorPlayModeController、ModelInstance、
  ModelRuntimeResourceReference 已重建并通过；2026-10-19 再运行合计 **21/21**，总耗时 1.90s。
  这是自动测试耗时，不是 Hierarchy CPU 性能数据。
- 本轮未修改 GPU 资源生命周期或 Vulkan 绘制算法。最终程序两次真实启动均启用 Validation；
  新日志未发现 `Validation Error`、`VUID-` 或 `[error]`。小场景正常退出，GPU Upload drain 完成、
  Preview 资源在 ImGui/Device 前释放。这里只证明所执行路径，不能覆盖全部拖放/生命周期组合。

## 性能与诊断

### 已核对的问题

可见行裁剪仍在，默认不会展开全部源节点，Hierarchy 本身未调用模型导入/磁盘扫描。
但是 **扁平行列表仍每帧重建**；搜索启用时匹配集合也每帧重算。
因此“纯 Hover、选择和相机变化不重建整个层级数据”要求未达标，
当前不能宣称存在完整的树版本/事件驱动复用缓存。

当前失效规则是每帧清空并重建；展开集合由箭头/导航/定位事件更新，
Scene/Project 切换清空观察状态。对象删除后校验 owner；模型源索引只检查当前实例边界，
尚未完成 Reimport 重排节点后源选择身份一致性的真实验证。

### 可核实的实际记录

小场景为独立项目 `build/model-drop-review-20261018/DropReview.project`，
`Assets/scenes/HierarchyInteractionReview.scene` 文件包含 90 个 GameObject。
旧运行日志 `SenTwinEditor-20261018-125511.log` 在 14:33:39–14:33:44 连续 5 次记录：
`Hierarchy FlatRows=88 VisibleRows=36`。父对象折叠后两个子对象不计入逻辑展开行。
这是**旧版小场景裁剪证据**，不是第三轮最终程序验收或新增计时结果。

2026-10-19 的最终程序日志为 `SenTwinEditor-20261019-090315.log`（小场景）和
`SenTwinEditor-20261019-090621.log`（第二独立项目）。小场景 09:04:00.170 的单个 4 秒窗口：
571 帧/571 样本，88 逻辑行、36 绘制行，重建 571、复用 0；CPU P50/P95/Max 为
0.6250/0.7321/1.3811ms。这是指定窗口的分位数，不是全会话合并分位数。

原计划大型副本 `build/model-final-acceptance-20261015/Acceptance.project` 实际内容已变化：
当前 Scene 为 4 个对象，其中 `FQ_6_RX_0_00m` 模型有 689 源节点、528 Chunk；
副本中没有原 sx1 的 Model Artifact，不使用原项目替代或自动 Reimport。
因此 sx1 验收仍未执行，旧 13625 节点结果不作为本轮数据。
689 节点模型默认折叠时只有 4 行；逐层展开后测试了 7 行，而非一次展开全部节点。
其 09:12:18.752 的 4 秒窗口为 109 帧/109 样本，7 逻辑/绘制行，重建 109、复用 0，
CPU P50/P95/Max 0.2777/0.3107/0.5470ms。不能据此推断全部节点展开性能。

两次运行均为 Windows、Ryzen 7 5800H、RTX 3060 Laptop GPU、MSVC Debug + Validation，
Swapchain 1920×1009、Scene 视口可见、Game 隐藏；截图为 1920×1033 窗口，
未独立测量 OS DPI，不能视为多 DPI 覆盖。

| 数据 | 小场景最终版 | sx1 最终版 |
| --- | --- | --- |
| 场景对象/逻辑展开行/实际绘制行 | 90/88/36 | 未测；副本实际为其他模型 |
| 列表重建/复用 | 选定 4 秒窗口 571/0 | 未测 |
| Hierarchy CPU P50/P95/Max | 0.6250/0.7321/1.3811ms（571 样本） | 未测 |
| 单/多对象拖动响应、世界误差、命令数 | 单对象三次实际提交均 WorldError=0、数量 90→90、Undo +1；多选未测；未量化端到端输入延迟 | 未测 |

小场景真实操作：Row 000→Row 001 中央成为子对象；再→Scene 标题成为根末项；
Ctrl+Z/Ctrl+Y 确认恢复/重做；Row 002→Row 001 上边缘，显示顺序为 Row 000、Row 002、Row 001。
三条 `HierarchyDropResult` 分别记录父 ID=Row 001、根 Sibling=87、根 Sibling=4，
均 WorldError=0，数量 90→90、Undo 各增加一条。测试后全部 Undo，标题 Dirty 星号消失，
日志 UndoCount=0；测试 .scene 修改时间仍为 2026-10-18 12:03:31，未保存测试操作。
第二项目的模型拖动工具尝试没有 `HierarchyDropResult`、Dirty 或历史变化，
未能区分输入注入时序与实际拖放缺陷，必须人工复测，不能以纯命令测试覆盖这个疑点。
两项目均正常关闭，GPU Upload drain 完成；没有强制终止或删除资产。

本轮新增 `HierarchyStats`，只写 Trace，每 4 秒汇总：Scene Generation、对象数、
帧数、样本数、平均逻辑/绘制行数、重建/复用次数、搜索重建次数、CPU P50/P95/Max。
CPU 覆盖 draw_hierarchy，包含该帧执行的层级命令；不是完整帧耗时。
每个窗口最多保存前 1024 个 CPU 样本，输出 Samples/Frames，不能隐去截断条件。
Scene 切换清样本，避免不同场景混算。当前 ListReuse=0 是如实记录，不是假缓存命中。

`HierarchyDropResult` 在提交后记录稳定 ID、父 ID、同级索引、世界矩阵最大误差、
对象数量前后、Undo 数量前后及子树根数。没有本轮真实拖动日志时不判提交正确。

## 操作限制与剩余问题

- 模型源节点不能独立变换、拖动、重命名、删除、挂组件或解包。
- 多选直接 Duplicate、重命名、指定父级创建、保存 Prefab 当前禁用；多子树复制请使用 Copy/Paste。
- 不支持多 Scene 编辑，不具备完整 Unity 层级能力。
- 搜索及展开行准备仍有重复 CPU 工作；sx1 实际响应尚未测量。
- 689 节点模型的工具拖动未形成提交，人工长按拖动和多选真实响应仍待核实。
- 源节点按 owner+index 的选择在资源重排后的语义、Project 模型异步挂到非默认父级后的
  Local/World 一致性仍需真实复测，不能仅以不崩溃判通过。

## 逐项手动验收清单

最终 Debug 已完成。仅打开独立副本，不保存测试操作到原项目。
小场景和 sx1 各执行一遍，记录时间、配置、窗口/DPI、视口、相机及模型规模。

1. 检查 Scene 标题、统一行高/缩进、图标，比较 Hover、选中、失焦选中。
2. 展开模型，检查“源层级”只读标记；源节点 Inspector、右键、F2/Delete 不应修改 owner。
3. 单击、Ctrl 增减、Shift 跨滚动范围；折叠后代不得被范围选择。
4. 上下移动、左右展开/父子导航；在搜索、改名和 Inspector 文本框里检查快捷键不误触。
5. Scene 选择模型后观察祖先展开、层级定位与 Inspector；手动滚动不能每帧被拉回，双击只聚焦一次。
6. 创建、改名 Enter/Escape、单对象 Duplicate、Copy/Paste；核对数量和单次历史。
7. 拖入对象中央、行上/下、Scene 标题根目标和根空白；检查高亮、插入线、父级及同级顺序。
8. 多选含父子同时拖动，只移动子树根；核对相对顺序、对象数量不变和 Undo 仅加一条。
9. 拖向自身/后代、奇异或不可表达 TRS 父级应拒绝；旋转/负缩放合法父级需保持世界矩阵。
10. 长拖到上下边缘；停留折叠目标 650ms；检查滚动、一次展开、Escape/失焦/面板外释放取消。
11. 单次 Undo/Redo 恢复父级、顺序和世界位置；另建专用测试文件保存重开，检查 Prefab 当前支持范围。
12. Project 模型分别拖到 Scene、Hierarchy 根、对象中央、同级位置；数量增加一、UUID 正确、悬停不重新导入。
13. 测试 Inspector 引用替换及 Project 文件移动；UUID 不变，旧拖动/异步结果不得提交到新 Scene/Project。
14. 检查 Loading/Failed/Missing、Play/Stop、Scene/Project 切换和正常退出。
    删除或 Reimport 前先确认具体测试目标并取得许可；不可自动删除用户资产。
15. 静止、Hover、选择、相机移动及展开/搜索分别记录 HierarchyStats；Debug 启动/退出核对 Validation 日志。

最终程序与真实 UI 尚未全部完成前，以上未勾选项保持“未验证”。

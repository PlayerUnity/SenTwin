# SenTwin 当前路线图

## 2026-12-08 模型导入与实例编辑

模型工作流转向 Unity 6 的模型 Prefab 模式。源模型导入后生成只读、可重新导入的模板，拖入 Scene 或 Hierarchy 后创建可编辑的 GameObject 子树。根对象保存摆放，子零件可独立编辑并记录覆盖，同源实例共享模型和材质资源。

先交付静态模型模板、稳定身份和实例化，再接通逐节点覆盖、重新导入同步、兼容转换与默认入口。模型 Variant、嵌套及骨骼动画按阶段验收。基础动画使用 Rig 预览与受控 Alt 拖放入口。默认入口切换以保存重开、Undo/Redo、Editor 与 Player 验证及复杂模型性能对照为条件。见[技术方案](model-import-architecture.md)和[实施路线](model-prefab-implementation.md)。

## 2026-10-13 大模型导入性能

sx1 完整导入事务历史基线为 185.15 秒，不能标记为已优化到 Unity 观察值。
已修复 Chunk 平方级查询与缓存恢复固定 8 个/帧限制；真实首次可见与交互
仍待用户验收。后续先测量、优化 UUID 查询及 CPU Cache 锁范围，然后处理转换、
打包和验证的重复工作，保持事务安全与完整模型显示。
详见[大模型性能计划](model-import-performance-plan.md)。

## 2026-10-09 UI 旋转边界

数据和运行时旋转、嵌套变换、裁剪、命中、保存加载及 Inspector 角度编辑
已接入共享路径。旋转手柄与旋转坐标下的鼠标 Move/Resize 属于后续独立
工具步骤，等待用户验收后再决定；不得添加仅编辑器可见的假旋转。
不扩展 World Space Canvas、动画或复杂布局。详见 runtime-ui-rotation.md。

后续资产类型遵循[资产命名规范](asset-naming.md)：不将 `SenTwin` 或 `n` 前缀用作资产身份、扩展名或默认名称。

## 2026-10-08 Player MVP 验收与后续

Windows x64 的单启动 Scene Player、Build Settings 后台构建、私有运行依赖和
便携 ZIP 已具备；完整 Debug/Release CTest 各 159/159 通过，Debug/Release Editor/Player
目标构建及样包校验通过。真实 Player 窗口已显示测试 Cube 和 UI，但这不等于
真实用户项目全链路通过。下一步按[打包与最终验收](packaging.md)中的清单，
在已安装 Editor 的 Hub 项目里完成两 Scene/Startup、Build & Run/Cancel/重试、
Prefab→Model→Material→Texture 依赖、C#/Input/Physics、阴影、UI 点击、
ProjectA/B 隔离和 Editor Play/Stop 手测，再在另一台 Windows x64 电脑测试 ZIP。
直接启动的中文空格路径测试项目已完成 Editor Play/Pause/Step/Stop/关闭冒烟，
并修复项目关闭时 C# 编译服务的悬空指针；仍须在真实 Hub 项目复核。

本阶段不把 Linux/麒麟、运行时 Scene 切换、安装向导、增量补丁、加密或在线发布
算作已支持。后续开发应先解决手测发现的问题，不因单元测试通过扩大功能声明。

## 2026-10-07 Build Settings 后台构建交互验收

Build / Build & Run 已接入后台服务；下一步在 Editor 中逐项实测正常构建、取消、失败重试、切项目、C# 项目与真实输出运行。目录当前需手动输入绝对路径；不支持覆盖已有目录，系统目录选择器与正式安装包发布仍属后续工作。自动测试不代表真实按钮验收。

## 2026-10-07 Player 场景绘制后的验收

独立窗口的 Vulkan Scene/方向光阴影/Runtime UI 提交路径已接通，不再只有清屏。
下一步先用真实发布包手动核对模型与材质纹理、Chunk/LOD/Meshlet/Hi-Z、UI 命中、
窗口 Resize/最小化恢复及关闭时 Validation。现行格式工业 Model Artifact 已在
隐藏窗口完成 GPU 上传、Draw 和安全关闭；包内 UI Texture Artifact 也已上传就绪。
但隐藏窗口无法证明最终像素、材质外观、鼠标命中或交互式窗口重建正确。
正式构建输出由 PlayerBuildService 生成，开发目录中的测试包不是发行包。

## 2026-10-07 Player 运行时边界

Startup Scene UUID 解析、只读包索引、运行时服务调度和失败/关闭清理已接通。
此段是渲染接入前的阶段记录；当前模型/纹理 GPU 加载与 Scene/UI 帧提交状态
见本文顶部。当前开发输出仍默认是 ClearOnly fixture，不自动复制开发项目。
本阶段没有实现完整 Scene 切换 API，不继续扩展功能。

## 2026-10-06 Runtime UI MVP 验收余项

Canvas、Rect、Image、Text、Button 的基础 Scene/Inspector/Game View/Play
链路已经接通；本阶段不扩充控件种类。接下来优先完成真实 Game View
手动验收：新建 Canvas→Image/Text/Button、中文与项目字体、Texture
缺失/移动/Reimport、点击与 C# 订阅、Play/Pause/Step/Stop、Scene 保存重启、
零尺寸/Resize、项目切换与 Shutdown，并在实际 UI Draw 下检查 Vulkan VUID。
需要在 Hub 创建的独立项目和正式 Editor ZIP 中各执行一次，不能用源码
目录启动代替。

工程余项：为 UI Scene 采集建立专属变更 Generation 和缓存，让静止控件
不再被 Renderer/输入路由每帧完整采集；对大字体加载移出渲染线程；
在许可证允许时随包分发 CJK 回退字体；对 UI 绘制的 Frame-In-Flight
资源替换做真实 Validation/关闭竞态压力测试。未完成这些之前，不能
宣称 Runtime UI 已通过大规模性能、跨环境中文显示或完整 GPU 生命周期
验收。Scroll View、Input Field、World Space Canvas、动画和复杂布局
仍属 MVP 范围外。

## 2026-10-04 Physics MVP 边界

已有 Box/Sphere Collider、Rigidbody、Collision/Trigger、Raycast/LayerMask、
C# 桥接和 Play/Stop 隔离。本轮 Debug/Release 构建、136 项 CTest、Managed
测试及 Release ZIP 布局通过；1000 Static/100 Dynamic 是无窗口自动压力测试，
真实 Editor 已验证单 Cube 重力、Pause/Stop、线框与组件 Undo/Redo，并启用
Vulkan Validation。下一验收优先补真实 100/1000 对象 UI 帧率、Project/Scene
切换、脚本重载与 Shutdown 竞态；这些未验证，不能从自动测试外推。

后续独立阶段才考虑 CapsuleCollider、MeshCollider、Compound Collider、
PhysicsMaterial Asset、Joint、CharacterController、Vehicle、Cloth、Ragdoll、
ShapeCast/Overlap、RaycastAll、完整 Collision Matrix 编辑器和网络确定性。
SenTwin 当前不等价于完整 Unity Physics。

## 2026-09-17 Model Project 闭环验收

bounded 最低完整 LOD 来源适配、应用调度、真实离屏输出和 Project 显示已接通，
不是仅有前置数据。AK117 已真实显示，相关自动与 Vulkan 验证通过。
当前暂停继续扩展，等待小模型和工业大模型手动验收；重点检查完整轮廓、
滚动缓存复用、Reimport 和项目切换。已知限制为旧容器和超预算最低 LOD
显式失败、近似材质因子。Inspector 旋转缩放不属于此步骤。

## 2026-09-17 Model 渲染基础验收

完整 Payload 的离屏 Indexed Draw 和直接 GPU 输出已实际验证，不再只有目标
分配或数据准备。bounded 最低完整 LOD 来源适配与应用调度现已接通；
当前不接 Inspector 交互、不改 Scene Renderer，材质纹理/Alpha parity 未承诺。

## 2026-09-16 Material 显示状态

Material CPU 球体 → 共享 GPU 上传 → Project 图片已接通并实际验证。
本步结束等待用户材质球验收，不继续 Model。后续可优化精确反向纹理依赖；
当前近似 CPU 着色和保守失效不等同于生产级 Material Preview Renderer。

## 2026-09-16 Texture 显示修复状态

Texture 原始 JPG 等文件的 UUID 登记和 Project 树形行内缩略图闭环已接通；
Debug 编辑器实际显示 textures/CC.jpg。下一验收由用户重开项目检查该文件。
Material/Model 离屏绘制不属于本次任务；不扩展新的预览类型。

## 文档用途

本文只描述当前里程碑、近期实施顺序和开发边界。完成情况的完整历史以 `editor-progress.md` 为准，长期架构以 `architecture.md` 为准。每次当前工作方向发生变化时，应优先更新本文。

## 当前里程碑

**Editor 基础编辑体验与可靠性闭环。**

Hub 本地项目管理和本地多 Editor 版本管理已经达到 MVP 水平；模型资源与大模型运行时已有较完整的技术骨架。当前不应继续横向增加孤立功能，而应优先让已有编辑行为进入统一、可靠、可撤销的命令体系，并完成真实项目回归。

## 已完成基础

### Hub 与项目环境

- Hub 与 Editor 独立可执行程序和安装目录。
- `.project` 创建、加载、最近项目及项目目录隔离。
- 本地 Editor Manifest、Registry、版本解析、ZIP 安装和安全卸载 MVP。
- zh-CN / en-US Hub 本地化基础。
- Editor、Hub 用户数据与不同 User Project 隔离。

### Editor 与场景

- GameObject + Component 统一对象身份。
- Transform 父子层级、Active、Hierarchy、Inspector、Picking 和 Gizmo。
- Scene 创建、打开、保存、脏状态和会话恢复基础流程。
- SceneRenderData 与 RenderProxy 数据提取基础。

### 资源与渲染

- Material、Model、Texture 与 Registry/Artifact 基础闭环。
- Assimp 导入 FBX、OBJ、glTF 和 GLB。
- CPU/GPU Cache、异步加载、分页 Buffer、Chunk Residency 和上传队列。
- LOD、Meshlet、Hi-Z、Instancing 和 Indexed Draw 回退技术路径。
- Texture、Visibility 和 Model Draw 子系统已经从 Renderer 中初步拆分。

### Undo / Redo

- `IEditorCommand`、`EditorCommandStack` 和 `EditorTransaction`。
- `DeleteGameObjectCommand` 已支持完整子树、稳定 ID、原兄弟顺序、Selection、Missing Asset 和 Model RuntimeDetached 恢复。
- 历史按命令条数和 Snapshot Bytes 双重限制；清空 Redo 会立即释放快照。
- 磁盘 Project Asset、`.meta` 与 Artifact 删除不属于本阶段 Scene Undo。
- Transform Inspector 与 Gizmo 共用 `TransformCommand` 路径。
- Name 和 Active 命令。
- GameObject 创建命令，Redo 保持稳定 GameObjectId。
- Edit 菜单 Undo/Redo 基础入口。

## 正在进行与下一步

按以下顺序推进，完成一项后再进入下一项：

1. **扩展已完成的通用 Component 工作流**
   - 增加多选批量 Add/Remove、Descriptor 创建参数 UI 和未来组件登记。
   - 保持现有快照、命令、保存恢复与生命周期约束。

2. **强化 Component 生命周期压力验证**
   - 验证 Inspector、Revision、Selection、渲染通知和保存重启。
   - 持续覆盖对象/Scene/Project 失效及 Missing/异步结果安全拒绝。

3. **执行真实项目压力回归**
   - 超大层级、真实 Model、长时间 Undo/Redo 和历史预算压力。
   - Hub 双项目 Assets、Library、Logs、Temp、Settings 和 Session 隔离。

4. **持续维护现有 Undo/Redo 闭环**
   - 不新增旁路 Scene 修改入口。
   - 保持属性、结构、资源与生命周期三组回归可独立定位。

5. **继续收敛 Renderer 边界**
   - 只处理已有职责迁移和稳定性，不在此阶段增加新渲染特性。
   - 固定真实资产集验证模型完整显示、LOD 切换、Residency 和误消失。

## 当前验收标准

- 常用编辑操作能够撤销和重做，连续操作不会污染历史。
- Undo/Redo 后 Hierarchy、Inspector、Picking、RenderProxy、SceneRenderData 和渲染结果保持同步。
- 保存、关闭和重新打开 Scene 后对象状态与资源引用正确恢复。
- 删除或切换对象、Scene、Project 不产生悬空引用和后台任务越界。
- Debug 构建与相关测试通过；性能和发布结论使用 Release 验证。

## 本阶段不做

- Hub 网络下载、在线更新、账号、云服务和插件市场。
- 完整 Editor Version Manager 在线服务；当前仅为本地版本管理 MVP。
- 运行中无缝热重载、C# 调试器、任意 NuGet、Native AOT Player、Python 后端和脚本沙箱。
- Prefab 嵌套和 Variant 按 [模型 Prefab 实施路线](model-prefab-implementation.md)分阶段交付。普通 Prefab 已有单字段 Camera FOV Apply。进阶物理、动画系统和 GPU Skinning 有各自的交付范围。
- 未登记的自定义 Component、批量 Add/Remove 与完整多选编辑。
- BC 离线纹理压缩和任意数量 UV Set，除非真实数字孪生资产明确需要。
- Mesh Shader 专用路径；必须继续保留普通 Indexed Draw 兼容路径。

## 不可越过的边界

- 不恢复 `RenderObject` 等旧 Scene 对象所有权体系。
- 不在 Command 历史中保存 GameObject、Component、Asset 或 Scene 裸指针。
- 不让上层模块依赖 Assimp、GLFW 或 Vulkan 具体类型。
- 不直接修改 Artifact 格式而不升级版本并提供 Reimport 提示。
- 不把项目 Assets、Library、Logs、Temp 或 Settings 写入 Hub/Editor 安装目录。
- 不让 Warm Cache 进入没有 Active Instance 的每帧可见性计算。
- 不以优化为由删除 Missing Asset、默认资源或 Indexed Draw 安全回退。
- 不把技术雏形、MVP 或测试实现描述为生产完成能力。

## 已完成：GameObject Reparent

- Delete、Duplicate、Reparent 已接入统一 EditorCommandStack。
- Reparent 已覆盖 Root/Parent 间移动、跨 Parent、Root 排序、同 Parent 排序、
  Keep World/Keep Local、稳定 GameObjectId 及 Undo/Redo。
- Hierarchy 拖拽只在合法 Drop 时提交一条命令；取消、循环、无效 Parent 和
  NoChange 不进入历史。
- Scene v5 已显式持久化 Parent、Root/Children 顺序和 Local Transform，并兼容
  旧 Scene 稳定迁移；该范围不包含 Project Asset、`.meta` 或 Artifact Undo。

后续 Reparent 工作仅保留超大层级、真实 Model 资产和长时间 Editor 会话压力回归，
不再新增旁路 Scene 层级修改路径。

## 已完成：组件普通属性 Undo/Redo

- CameraComponent：Field of View、Near Plane、Far Plane。
- DirectionalLightComponent：Color、Intensity；方向继续由 TransformCommand 管理。
- Inspector 拖动使用 EditorTransaction 实时预览并只产生一条历史；Escape 恢复。
- 属性命令验证 Project/Scene Generation、对象、组件、类型、范围和读写权限。
- 属性值计入历史内存；NoChange/Failed/Cancelled 不入历史，结构命令阻断合并。
- Scene/Project/Editor 生命周期会取消活跃属性事务；Save 保留历史和保存点指纹。

当前明确不支持 Camera Projection Mode、Orthographic Size，以及组件级 Double Sided、
Cast Shadow、Receive Shadow。ModelComponent 和 MeshRendererComponent 当前没有普通
可编辑持久属性。MaterialRef、MeshRef、ModelRef 已由专用资源命令接入 Undo/Redo，
不通过普通 ComponentPropertyCommand 写入。

## 已完成：Scene 资源引用 Undo/Redo

- MaterialRef、MeshRef、ModelRef 的绑定、替换和清除使用专用命令。
- Project 拖拽、Inspector 资源选择器与清除按钮不直接修改 Component 或 Runtime。
- UUID 是唯一持久身份；Scene 文件不保存资源绝对路径，Missing UUID 可持久恢复。
- 快速 Undo/Redo、Loading/Uploading、对象/Component 消失和 Scene/Project Scope 变化
  通过 Request/Registry/Scene Generation 拒绝过期结果。
- Save 不清空历史，保存点星号随 Undo/Redo 指纹变化；New/Open/Project Switch 清理
  旧历史和活跃交互。
- Project Asset 删除、移动、改名和 Reimport 明确不属于 Scene Undo/Redo；Missing
  Asset 只恢复引用身份，不恢复文件、Artifact 或旧 CPU/GPU 对象。

## 每次接手前检查

## 已完成：连续编辑生命周期收敛

- Inspector Transform、Camera/Light、Name、Hierarchy Rename 和 Scene Gizmo 共用
  `EditorEditSession`，Preview 不入历史，Commit 一次，Escape/Cancel 恢复 Before。
- 对象/Component/Selection/Scene/Project、模态弹窗、Play Mode 与 Editor Shutdown
  边界统一处理，不保留悬空目标或永久 Editing 状态。
- 自动合并要求完整 Merge Identity、相同命令类型和限定时间窗口；结构命令、不同
  Inspector/Gizmo 操作、Save 及 Scene/Project 边界不会跨越合并。
- 当前支持 Transform 数值与 Gizmo Move/Rotate/Scale（Local/World、Snap）、Camera
  FOV/Near/Far、DirectionalLight Color/Intensity 和 GameObject Name。

## 已完成：Scene Modified 单一权威

- SceneRevisionState 统一驱动标题栏 `*`、未保存弹窗和保存点。
- Save 不清空历史；Save As 成功后更换 Scope 并清空历史。
- Scene 切换立即清空历史，当前不为多个 Scene 长期保留独立 CommandStack。
- Runtime 派生状态不改变 Modified；Project A/B 的历史和异步结果完全隔离。

1. 阅读本文、`editor-progress.md` 和 `architecture.md`。
2. 查看 Git 分支、工作区、最近提交和未提交差异。
3. 查看根 CMake、Presets、依赖和目标目录结构。
4. 对照文档检查当前任务相关的真实代码与测试。
5. 未完成上述检查前不修改代码。

## 当前阶段结论：Scene Undo/Redo 已收敛

当前已支持 Transform Inspector、Gizmo Move/Rotate/Scale、Name、Active、Camera
FOV/Near/Far、DirectionalLight Color/Intensity、MaterialRef、MeshRef、ModelRef、
Create、Delete、Duplicate、Reparent、父子层级以及 Root/兄弟排序。Selection、Picking、
Bounds、SceneRenderData、RenderProxy 和 Visibility 已通过统一 Scene 通知同步。

明确不在 Scene Undo 范围内：Project 磁盘 Asset 创建、删除、移动、改名、`.meta` 与
Reimport。资源命令只恢复 UUID；Missing Material 使用默认材质，Missing Mesh 不保留旧
GPU Mesh，Missing Model 不伪造 Runtime Instance。移动/改名按 UUID 解析，Reimport
使用当前 Artifact Generation。过期异步结果返回 `AsyncResultExpired`；GPU 资源继续按
Unreferenced/Retired/Warm Cache 与 Timeline/Fence 延迟回收。

历史默认限制为 256 条和 64 MiB 快照预算（可配置）。超限淘汰最旧历史，Redo 清空立即
释放。单条命令超过预算时允许执行但不记录，并明确提示不可撤销。Failed、Cancelled、
NoChange 不占历史。

Parent 丢失策略：Delete/Duplicate 快照恢复到 Scene Root 并报告降级；Reparent/Create
严格拒绝，不改变当前层级。Scene/Project 切换清空历史，Save 保留历史，Save As 更换
Scope 后清空历史。

### 已完成里程碑：通用 Component / Add Component

1. 稳定 Component 描述、可添加性、依赖、互斥和 Transform 必需约束已完成。
2. 类型安全、无裸指针的 ComponentSnapshot 及内存估算已完成。
3. AddComponentCommand、RemoveComponentCommand 和 Scene 原子 API 已完成。
4. Inspector 搜索/分类 Add 菜单与标题 Remove 菜单只提交命令。
5. Camera、Light、MeshRenderer、Model 的 Revision、RenderData、Picking、Bounds、
   RuntimeDetach、Missing Asset 和异步生命周期已接入。
6. Scene v5 保存真实组件集合、持久属性与 UUID；Save/Open、Save As、Scene/Project
   切换和 Shutdown 生命周期已收敛。
7. Debug 构建与当前全量 89 项 CTest 已通过。

### 下一阶段

- 完整多选组件编辑与批量 Add/Remove。
- Descriptor 创建参数 UI 和未来通用 Add Component 扩展。
- Prefab 后续能力：嵌套、Variant、Apply、组件增删覆盖和结构覆盖。
- Camera Projection/Orthographic，以及 Renderer 真正支持后再登记阴影、Double Sided。
- 真实 GPU、超大模型、长时间 Undo/Redo 与 Shutdown 压力回归。

当前已知限制：历史不跨 Scene/Project；Save As 更换 Scope 后清空历史；Prefab 当前仅为
MVP，不含嵌套、Variant、Apply、组件增删和结构覆盖；完整多选和任意创建参数 UI 仍未完成；
自动化测试不能替代真实驱动/GPU 压力验证。

## 已完成：Prefab MVP

- `.prefab` 使用稳定 AssetUuid 和 PrefabNodeId，支持原子保存、Registry 移动/改名识别、
  损坏数据拒绝及 Missing 资源 UUID 保留。
- Hierarchy 右键 Save As Prefab 与 Hierarchy GameObject 拖入 Project 目录/网格空白均已接入；
  两者共享创建、增量 Registry 提交和源对象原地关联流程。文件创建是 Project 磁盘操作，
  不进入 Scene Undo；源对象关联通过 Scene Mutation 标记 Revision。
- Project 拖入、多个独立实例、单命令 Undo/Redo、Scene 保存重开和 Missing Prefab 保留已接入。
- Prefab 更新按节点及稳定 PropertyId 做三方合并；实例根 Transform、Name、Active、已登记
  标量属性和 Model/Mesh/Material UUID 覆盖优先，未覆盖字段继续同步。
- Inspector 显示覆盖字段，支持 Revert All 和 Unpack；两者进入 Scene Undo/Redo，Unpack
  保留当前子树。
- Model/资源引用继续使用现有异步 Generation、Runtime Reference 和 GPU 延迟退休路径；
  Project 磁盘资产操作不进入 Scene Undo。
- Play/Stop 通过 Authoring Snapshot 隔离运行态修改，不写回 Prefab 或 Edit Scene。

未实现：嵌套 Prefab、Variant、Apply To Prefab、组件增删覆盖和节点结构覆盖。
当前验收：SenTwinEditor Debug 构建及全量 CTest `119/119` 通过；原生保存窗口、真实双向拖放、
Revert/Unpack 点击、项目切换和带 GPU 工作的 Shutdown 仍需人工验证，不能由自动测试替代。

## 已完成：Play Mode 核心与生命周期

- 单 Scene Snapshot Play/Stop、Pause、Resume、单步固定 Tick。
- Authoring Scope 与 RuntimeEpoch/PlaySession/RenderGeneration 分离。
- Stop 两阶段事务恢复，恢复 Revision、命令历史和安全 Selection。
- AssetLoadJob、Model GPU Upload、Texture Upload、Chunk Demand 和 Runtime Reference 的旧结果
  隔离及 Fence/Timeline 安全回收。
- Scene/Project 切换和 Shutdown 释放 Play Snapshot、取消旧请求并隔离旧 Scope。
- 恢复后通知 Renderer 重建 SceneRenderData/RenderProxy 派生状态并失效 Hi-Z/Visibility 历史。
- RuntimeBehaviorWorld 稳定调度 Awake/Enable/Start/FixedUpdate/Update/LateUpdate/Disable/Destroy，
  并隔离 Missing Behavior、单实例回调错误和过期 Play Session。
- 内置 C++ Rotator、Mover、Spawner 已接入；Mover/Spawner 明确是验证行为，不是用户脚本系统。
- Runtime Mutation Queue 支持运行态创建/删除对象、Active 和 Transform，所有 RuntimeOnly 对象
  在 Stop 后消失，且不进入 Undo/Redo、Scene Dirty/Revision 或磁盘 Scene。
- Pause 仅停止 Runtime Tick；Step 每次推进一个固定 Tick；UI、GPU Timeline、异步收尾和缓存
  生命周期继续运行。

下一阶段不再是建立 C# 后端：C# Script MVP 已完成自动化闭环。后续重点转为真实 UI 人工验收、
物理 World（历史规划，基础 MVP 已实现）、Play Runtime 调试面板和独立 Runtime Application，并继续进行真实 GPU、Loading
中 Stop、连续 Play/Stop、大型模型和 Shutdown 压力测试。

## C# 用户脚本第一版边界与 Host/ABI 基础

- 语言与执行环境固定为 C#、`.NET 10 LTS`、CoreCLR JIT；Editor 和开发期 Player 都使用
  C++ `nethost`/`hostfxr` Hosting API。禁止 C++/CLI，第一版不使用 Native AOT。
- 每个 SenTwin 项目统一编译为一个 `ProjectScripts.dll`，不为每个 `.cs` 生成独立 DLL。
  第一版引用集合由 SenTwin 控制，不支持任意 NuGet 包恢复或加载。
- 第一版只在 Stop Play 后应用新程序集：先由 `RuntimeBehaviorWorld` 完成 Disable/Destroy 并
  释放脚本实例，再切换程序集代际；不承诺运行中无缝热重载或托管对象状态迁移。
- Scene 只持久化 Script Asset UUID、稳定 Script TypeId、Enabled 和类型化序列化属性。
  Managed Object、GCHandle、AssemblyLoadContext、模块代际、Runtime Handle 与诊断保持瞬态。
- C# 生命周期通过 `ScriptBehaviorAdapter` 复用唯一的 `RuntimeBehaviorWorld` Tick 与 Mutation
  边界，不建立第二套 Managed Tick 系统。
- `EditorRuntimeContext` 只提供安装侧 .NET Host/Runtime/SDK 依赖；脚本源码、编译产物、诊断
  与缓存受当前 `ProjectContext` 隔离。项目关闭由 `EditorProjectLifecycle` 负责拒绝新工作、
  使旧结果过期，并在释放 ProjectContext 前收敛脚本任务与托管引用。
- C# 只能使用 SenTwin 提供的高层、句柄化托管 API；不得直接访问 Vulkan、Renderer、GpuMesh、
  Chunk Cache 或任何原生裸指针。

`DotNetHost`、`NativeManagedBridge ABI v1`、Roslyn `ScriptCompiler`、CSharpScriptRuntime、
ScriptCompilationService、ScriptComponent Inspector、RuntimeBehaviorWorld 生命周期、Runtime
Mutation、结构化诊断和 Stop 边界换代均已落地。项目统一生成 `ProjectScripts.dll`；Play 中只
标记 PendingReload，Stop 后释放实例并回收 collectible AssemblyLoadContext，再加载新代际。

### C# Script MVP 最终验收（2026-09-29）

已实现：C# 编译、ScriptComponent 绑定、生命周期、Inspector 属性、保守重载、错误诊断。

自动测试覆盖 DotNetHost、ABI 版本、编译成功/失败、Asset UUID、Script Manifest、类型发现、
属性序列化、生命周期顺序、Pause/Step/Stop、Runtime Mutation、Missing Script、Managed 异常、
Generation 过期、AssemblyLoadContext 卸载、Scene/Project 隔离、Shutdown 和安装布局。SenTwinEditor
Debug/Release 构建成功；Debug 完整 CTest `128/128` 通过；Release 正式 ZIP 布局校验通过。

尚未实现：运行中无缝热重载、C# 调试器、任意 NuGet、Native AOT Player、Python 后端、脚本沙箱。

手动 UI 验收尚未完成：Cube 自动旋转、输入移动、Pause、Step、Stop 恢复、Inspector 属性、
Undo/Redo、保存重启、编译错误定位、Play 中修改脚本和项目切换。本次环境的 Windows 原生窗口
自动化接口未提供可控制窗口，不能把单元测试替代为手动结论。已验证 Debug Editor 能打开真实
项目并通过正常窗口关闭退出；正式 ZIP 可在无关工作目录运行 `--help`，其私有 .NET 10 Runtime
和 ScriptCompiler 可独立启动，但正式 ZIP 的完整脚本 UI 流程仍需人工确认。

## Directional shadow roadmap

Completed foundation: persistent DirectionalLight shadow settings, typed
Inspector Undo/Redo, compatibility defaults, independent Lighting/Shadow
Settings generations, and a Vulkan-free texel-snapped DirectionalShadowView.

Next rendering steps remain separate: shadow depth image/resource lifetime,
depth-only caster pass, descriptor/sampling integration, lighting attenuation,
debug visualization and real-GPU quality/performance validation. Those steps
must consume the CPU view result without moving Vulkan ownership into Scene or
Component code.

## Asset Preview next integration milestone

The cache, concurrency, budget and retirement contracts are implemented, but
final visual acceptance is blocked on the existing three-type pipeline: add the
Texture provider, create the application-owned AssetPreviewService, register
Material/Model concrete sources, pump CPU completions on the editor side, perform
preview upload/offscreen rendering on the render thread, publish ImGui-safe
handles, and retire evicted handles before Vulkan device teardown.

Do not add new preview types during this milestone. Asset dependency graphs,
animation, audio, Shader and Scene thumbnails remain later work. The current
infrastructure must not be presented as a production Asset Browser.
## Input Action status and next stage — 2026-09-30

The Keyboard/Mouse Input Action MVP is complete: Button, Axis1D, Axis2D, stable
Action Maps/Actions/Bindings, 1D/2D composites, `.input` asset/editor, Game View
routing and C# query APIs are connected. Runtime snapshots are generation-scoped
and shared without exposing native ownership across the managed boundary.

Deferred deliberately: Gamepad, Touch/XR, local multiplayer device pairing,
runtime rebinding UI, Tap/Hold/MultiTap, input recording/replay, vibration and full
Unity PlayerInput parity.

Recommended next stage: add an Input diagnostics panel showing the active `.input`,
routing owner, current Action values and generations. This improves debugging of
focus/binding problems without broadening the supported device or interaction set.

## C# 自动刷新交付边界（2026-10-16）

本轮补齐外部源码变化到安全生效的闭环，含源码/程序集哈希门禁与运行中等待 Stop。不扩展 IDE 集成、运行中热更新、自动类重构或自动排队 Play。仍需用户使用自己的 IDE 验收；轮询实现和编译 Generation 磁盘缓存清理限制见 [script-auto-refresh.md](script-auto-refresh.md)。

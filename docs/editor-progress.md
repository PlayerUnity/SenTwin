# Nexus Engine 当前进度与交接说明

## Editor 窗口品牌（2026-10-19）

窗口标题改为 SenTwin，左上角/任务栏图标使用用户图片生成的多尺寸 application.ico，
由 Windows 资源直接嵌入；不改 NexusEditor.exe 文件名、内部 API 或项目格式。
Hub 左侧继续使用原 Logo，新 PNG 仅用于独立启动窗。Editor/Hub Debug 构建通过，
ICO 七种尺寸与资源路径校验通过；实际桌面图标刷新效果待用户重启验收。

## Hub 启动过渡与 Editor 首帧交接（2026-10-19）

Windows 过渡现已改为独立无边框启动窗，按主屏工作区居中，不再跟随 Hub 移动。
按用户后续要求，仅启动窗读取本次新 Logo，Hub 左侧恢复原 Logo；新增安装/包校验规则。实机已检查正常启动、
新 Logo、独立窗口和移动 Hub 后启动窗不随动；5 项相关测试及 Debug Hub 包布局通过。

Hub 显示真实阶段与居中转圈提示（不显示进度条或耗时），通过独立 token/ProjectUuid/PID
状态通道等待首帧；内部计时仍用于超时和日志。
Editor 隐藏初始化，成功呈现后显示并发出 Ready；失败、提前退出及 180 秒超时分别处理。
进程创建成功不等于启动完成，不把 GPU/C# 加载搬进 Hub，不等待全部异步模型驻留。
直接启动 Editor 保持原行为。独立项目实机已观察过渡页、Editor 显示、过渡关闭、关闭
Hub 后 Editor 保持运行。一次自动化强制回切触发 GLFW 原生异常，未声称修复；
完整边界、测试与未验收项见 [启动交接](hub-editor-startup.md)。
补测修复快速退出丢失最后错误的竞态；真实失败弹窗已显示具体原因并可关闭。
最终正常启动约 1.46 秒就绪（仅小项目单次数据），未出现额外控制台；8 项相关 CTest
再次通过。真实 180 秒超时、打包版和多 DPI 仍未验收。

## Scene 背景、默认停靠与调速提示（2026-10-19）

读取用户正常退出时保存的 Session，并按实际打开窗口记录默认停靠结构和比例：
右侧 Inspector 通高，左上 Hierarchy/Scene，左下 Project/Console。已有 Session 优先，
Window → Reset Layout 可主动恢复新默认，不修改 Scene。
Scene 使用独立编辑器天空配色分支，缩窄地平线灰雾、调整下半部与网格对比；
Game/Player 保留原天空。右键+滚轮调速时显示基于初始 2.5 单位/秒的倍率，沿用输入路由。
实现与验收范围见 [视觉规格](editor-visual-spec.md)。不是 Unity 像素级复刻；
真实右键滚轮及不同 DPI 的交互待用户验收。

## Project 搜索、缩略图和多选删除（2026-10-19）

接通右上当前目录名称搜索、右下 16～128 尺寸滑条和紧凑列表、Ctrl+滚轮、固定锚点
Ctrl/Shift 多选、文件区 Ctrl+A、统一批量删除确认及后台顺序恢复式删除。
目录树和文件区有区分表面及可拖动边界；不修改 Scene/Undo，不新增完整 Unity 资产数据库能力。
实机已检查搜索、滑条、分隔拖动、全选、右键保留多选和删除取消，实际修改键鼠标/滚轮
及确认后的整条 UI 删除流程待用户验收。规则和清单见 [Project 文件区](project-browser.md)。

## 用户自制编辑器图标接入（2026-10-19）

用户提供 44 张 PNG，原字节及校验记录保存在 assets/editor/icons/custom。
接入 Project 类型回退图标、Hierarchy 模型/相机/灯光/UI、变换工具及 Inspector 组件标题；
保留真实资产缩略图、按钮回调、布局命中和缺图矢量回退。不读取桌面或 Infernux 路径。
不支持的音频、Capsule/Mesh Collider、蒙皮/精灵渲染及动画组件不增加虚假入口。
通用控件、手形平移和无既有 billboard 槽的图片保留未接入状态。
独立固定图集避免中文字体在帧内重排导致 UV 失效；由既有 ImGui Vulkan 后端管理。
完整对应、未接入资源和来源记录见[图标清单](../assets/editor/icons/custom/README.md)。

## Hierarchy 最终验收状态（2026-10-19）

当前不能判整体验收通过。21 项相关 CTest 已重建并通过，含批量移动回滚及真实 Scene 磁盘顺序测试；
最终 Debug 构建已成功；独立 90 对象场景实际完成单对象换父、移根、同级插入及 Undo/Redo，
日志确认世界误差 0、对象数量不变、每次拖动一条历史。两个项目新程序启动/退出均开启 Validation，
未发现 Validation 错误。多选长拖尚未实机验收；sx1 副本实际已换为 689 节点模型，不能代替 sx1 测试。
该模型只读源 Inspector 和双击聚焦已确认，但工具拖动未形成提交，保留人工复测疑点。
已发现扁平列表仍每帧重建、搜索仍重复计算，性能复用要求尚未达标；本轮未扩展缓存架构。
小场景指定 571 样本窗口 CPU P50/P95/Max 为 0.6250/0.7321/1.3811ms，88 逻辑行只绘制 36 行，
但重建 571 次、复用 0。完整 13 项状态、统计口径、限制和手动清单见 [Hierarchy 最终验收](hierarchy-final-acceptance.md)。

## Hierarchy 选择与基础操作（2026-10-18）

复用 EditorSelection 完善范围锚点、多选右键目标、方向导航、输入焦点隔离和 Scene 事件定位。
删除/剪切沿用组合命令，未支持的多选操作明确禁用；源节点保持只读。
Debug 和 14 项相关 CTest 通过。真实面板已确认单击及重命名取消；组合键及其他实机项目
尚未全部验收，详见[选择规则和验收清单](hierarchy-selection.md)。不继续扩展拖动。

## Hierarchy 显示整理（2026-10-18）

新增 Scene 标题和统一行样式，区分普通对象、模型实例及只读源节点；源根显示为“源层级”，
不改变实际模型结构。展开箭头不再改变源节点选择，模型默认折叠；只读节点不暴露 owner 编辑入口。
展开/滚动仅保存到 Editor Session，继续使用可见行裁剪。Debug、相关 CTest 与独立 AK117
实际面板检查结果及未验证项见[显示规则与验收](hierarchy-presentation.md)。本轮不扩展源节点编辑或拖动。

## Project 模型拖放统一（2026-10-17）

Project → Scene / Hierarchy 已统一创建 Model GameObject，支持落点标记、根对象、
子对象和同级插入反馈，沿用 CreateGameObjectCommand 与异步实例生命周期。
拖动载荷改为项目/Scene Generation 和 Model Artifact UUID；Inspector 保留模型替换语义。
Scene 放置目前复用 Bounds Picking，不是精确三角面贴合。
NexusEditor Debug 构建成功，10 项相关 CTest 通过。
真实鼠标拖放与大模型性能仍待人工验收，详见 [操作及边界](model-project-drag-drop.md)。

2026-10-18 已修复普通 AssetRegistry 不包含 FBX/OBJ 导致所有拖动失败的问题，
改用 PersistentArtifactRegistry 与模型预览一致的身份映射。Debug 构建和 6 项相关
CTest 通过；独立 AK117 副本实际拖入 Scene、Hierarchy 空白及对象内部均成功，模型显示正常。
其余组合及大模型性能仍待验收。

## Editor 统一菜单与选择器（2026-10-17）

添加组件、Model、Material、UI Texture、Font 和 C# Script 已接入共用搜索式选择器，
提供分类、搜索、禁用原因、路径区分、键盘确认和取消、工作区边界约束；确认仍走
原有命令系统，并重新校验当前项目、Scene、目标对象和资源身份。普通右键菜单沿用
已有子菜单机制及统一主题，非模态菜单失焦关闭，模态确认保留；弹窗阻止底层 Scene/Game 输入。

Debug 构建与 8 项相关 CTest 通过。独立项目实测了搜索、Esc、Enter 添加一次组件，
查看材质列表及同名路径；未保存 Scene。方向键真实手感、其余类型完整绑定及
Undo/Redo、项目切换、Game 输入隔离仍交由用户验收，详见 [验收步骤与限制](editor-popup-and-picker.md)。

## Editor 视觉表面层级（2026-10-16）

参照用户提供的 Unity 2022.3 截图，将应用底板、面板、标签、工具栏、输入框、浮动菜单统一到 `EditorTheme` 中的中性灰阶；Project、Hierarchy 和 Console 统一使用蓝色选中语义，组件标题保持中性灰。字体、窗口 ID、Dock 布局及 Scene/Game 渲染路径不变。颜色针对现有 sRGB Vulkan UI 输出集中转换，未修改模型或 Runtime UI Shader。

NexusEditor Debug 构建和主题、Console、Project 状态、资源网格共 4 项 CTest 通过。独立测试项目已在 100% DPI、1920×1009 Swapchain 下启动，并查看真实窗口；本次启动日志未发现 Validation Error / VUID。多 DPI 控件测试是无窗口几何测试，不等于真实显示验收。菜单、Inspector 属性、Play/Stop、拖动停靠及其他 DPI 的完整人工验收仍待用户确认。详见 [视觉规格](editor-visual-spec.md)。

## C# 自动刷新闭环（2026-10-16）

编译反馈已收敛到底部统一状态区，错误计数切换 Console，编译诊断可打开对应源码；显示 Play 检查与手动重试提示，不自动排队运行。相关 9 项 CTest 与 Debug 构建通过，底部状态、Console/源码跳转和修复恢复已用独立测试项目真实验证。详情见 [编译反馈 UI](script-auto-refresh.md#编译反馈-ui)。

外部脚本保存后台检测、增量资产事件、防抖编译、隔离 Generation 输出、源码/DLL 哈希校验、Play 前异步门禁和停止后应用已接入。Debug 构建与选定 10 项 CTest 通过；独立 Editor 已验证 AAA→BBB、Play 中等待 Stop、语法错误拒绝 Play 和修复恢复。外部写入采用文件工具模拟，VS/Rider 按钮操作等未人工验证项见 [验收记录](script-auto-refresh.md)。

## Script 创建与挂载体验（2026-10-15）

创建前命名、同目录生成匹配类名、Add Component 按编译类型搜索、Hierarchy/Inspector 脚本拖入、明确未绑定/编译状态及稳定 UUID 绑定已接入。保留单 ScriptComponent 限制；既有源码改名不自动进行类重构。验证范围与人工验收步骤见 [script-creation-workflow.md](script-creation-workflow.md)。

## Project 右键文件与文件夹工作流

补齐打开、资源管理器定位、相对/绝对路径复制、文件夹重命名、文件/文件夹剪切移动和删除确认。
树形目录菜单在 TreePop 后统一打开，避免展开目录的 ImGui ID 作用域冲突。
文件夹/非模型文件删除先移到当前项目 Library/DeletedAssets；不属于 Scene Undo。
目录内模型保持 UUID，更新元数据及 Registry，并沿用运行时解绑与 GPU 延迟退休。
明确未实现资产复制时的新 UUID 重映射和批量操作，不显示假能力。
说明与验收边界见 [Project 右键菜单](project-context-menu.md)。

## Project自定义目录与模型拖入

新增创建文件夹、按当前Project目录导入模型，以及外部模型文件落点排队。
保留原ModelImportJob事务、UUID、Registry提交、项目内模型拖移与Prefab拖放。
目录不是资产，不生成目录UUID；旧调用未指定目标时仍兼容Assets/models。
使用边界、测试与尚需真实UI验收的项目见
[Project目录与导入工作流](project-folder-import-workflow.md)。

## Project文件夹/文件图标与中文模型名称

Project网格使用原创矢量黄色文件夹与折角文件图标，取代Folder、[File]等缩略图区文字占位。
图标颜色集中在EditorTheme，不读取Windows Shell或Infernux图片，不新增GPU纹理缓存。
已有Texture/Material/Model真实预览仍优先显示；失败状态以警示点和Tooltip保留。
原单个Selectable继续拥有选择、双击、右键与拖拽，不增加重叠按钮。
已测试100/125/150/200%图标几何边界、非法尺寸与目录缓存，真实UI外观待用户确认。

中文模型修复：Model Container sourcePath显式UTF-8写入/解码，拖入Scene的对象名称、
模型选择列表和FBM目录保持中文；不更改Artifact格式版本或UUID。
中文FBX名称/路径、Container/Meta/Registry事务往返相关2项CTest已通过。
未自动重新导入用户的地形1029；原失败文件需用户在新版中Reimport后再拖入。

## 2026-10-15模型显示后查看：最终验收进行记录

本轮不新增算法，已复核前六步边界并完成Editor Debug构建，相关18项及补充4项CTest
共22/22通过。建立独立ProjectUuid的sx1验收副本，不覆盖原Demo。
Release构建、实际配置与UI覆盖状态见[最终验收记录](model-viewing-final-acceptance.md)。
不得把约3 FPS称为流畅，也不得把Debug Validation开销当作Release性能结论。

## 2026-10-15第六步：镜头/对象变化最小优化

确认Transform/Bounds已有局部更新，不为低耗时阶段另建缓存。
已消除Visibility单次候选内逐LOD重复Chunk驻留校验，增加实际重算计数。
NexusEditor Debug构建及16项相关CTest通过；真实sx1已加载并开启Validation。
静止模型World/Bounds与Proxy Chunk Bounds重算为0，仍保留13625节点dirty扫描。
本轮与历史双视口窗口不等条件，不宣称固定帧率或等条件性能提升。
实测、剩余瓶颈与未验证UI项见[第六步记录](model-motion-local-update.md)。

## 2026-10-15第五步构建与实测收尾

5A/5B最终Editor Debug构建已完成；5C只改预算需求索引稳定排序，不改预算决策。
相关12项CTest通过。真实sx1加载、删除、Undo与一次正常GPU关闭已检查。
Key稳定约8.7～10ms，驻留约80～89ms，预算部分窗口35→24ms；完整帧仍约290～305ms，
后续还出现427～432ms波动，不宣称固定收益或流畅。Scene内容变化、GPU历史重建及
系统负载差异限制A/B归因。当前用户接管镜头测试，专项未验证项和最新数据见
[第五步收尾](model-step-five-acceptance.md)。

## Visibility Key 材料签名复用

实际旧诊断版后台Trace确认Key约74.7ms。已实现ModelInstance不可变材料表签名按
绑定版本复用，并将Key的Scene总Generation替换为提取作用域/候选身份，保留
逐Chunk Residency/Range检查和逐帧Hi-Z。代码与自动测试不代表真实收益。
最终完整Debug构建已通过，真实模型加载、删除/Undo已补做；剩余专项UI验收仍需明确区分。
见[Visibility Key记录](model-visibility-key-optimization.md)。

## Residency / GPU Range 检查优化

已加入驻留细分诊断，实际sx1后台Trace发现页面重复查询与分配记录重复查找。
已实现单次实时Range身份校验、单次记录查找和PageId数值位置索引；不缓存有效性，
不改变上传和退休机制。最终Debug构建、实际模型加载/删除/Undo及GPU收尾已补做，
具体计时与未验证项见第五步收尾，不把历史不同条件数据当严格完整帧收益。
见[驻留检查记录](model-residency-range-optimization.md)。

## 2026-10-14 Demand/LOD 命中后重复工作优化

现有工作集原地复用、GpuMesh弱引用、几何值/历史权重分离、索引排序，以及同轮
Residency快照复用已实现。Debug构建及10/10相关CTest通过。真实sx1静止双视口：
Demand总P50 443.652→179.545ms，完整帧630.332→363.907ms，Draw1716/命令5917不变。
Visibility仍约76ms，主要是命中判断的全资源Key准备，未以关闭剔除等方式跳过。
用户已移动镜头，候选复制和引用重建均0，但Visibility/批次准备导致移动仍明显卡顿。
删除/Undo、GPU收尾和最终版本补充验证见
[Demand/LOD优化记录](model-demand-lod-optimization.md)。未宣称达到30/60FPS。

## 2026-10-14 IndexedFallback 重复绑定优化

只延后 collection 的无 Draw 绑定，并局部复用最终 Indexed 页 Buffer；Meshlet、
DirectFallback、Legacy 与实例 Buffer 保留完整提交状态，Indexed 显式恢复实例
PushConstant。Debug 构建与8/8相关CTest通过，真实sx1双视口/Validation/正常关闭完成。
相同静止观察条件：PipelineBufferBind P50 98.179→2.871ms，完整帧725.428→632.634ms；
模型 Draw 1716、间接命令5917保持不变，引用重建0。完整帧P95仍波动，低帧率未解决。
真实GPU全路径强制覆盖、Release和移动轨迹对照未做，不把策略单测等同画面验证。
详细计数、测试条件和剩余瓶颈见[命令记录诊断](model-command-record-diagnostics.md)。
未继续实施材质缓存、Transform/Bounds、Demand/LOD或可见性优化。

## 2026-10-14 Command Record拆解（未优化算法）

Debug构建、6/6相关CTest和真实sx1静止/用户移动采样完成。静止的旧CommandRecord
约244ms主要来自Pipeline/Buffer绑定约126ms、提交遍历约64ms；新增独占子计时后
父阶段约3ms是时间归类变化，不是性能优化。移动造成批次布局失效时，材质句柄解析
约211ms、额外批次准备约123ms。引用集合重建仍为0，References约0.07–0.10ms。
最终版本补计轻量Descriptor touch和Cull实例复制；详见
[命令记录诊断](model-command-record-diagnostics.md)。未执行Release/关闭Validation对照，
诊断阶段未实施后续优化；其后绑定延后已完成（见上节），材质解析复用和Fallback分组缓存仍未实施。

## 2026-10-14 资源引用按变化更新

Debug Editor 构建及 6/6 相关 CTest 通过。真实 sx1 双视口静止窗口 References（含
InFlight）P50 从历史258.452ms降至0.0882ms，集合重建0/复用14（7帧）；完整帧仍
826.368ms，尚未解决低帧率。新旧尺寸一致但未留存旧相机矩阵，不能当作严格轨迹 A/B。
详情、剩余瓶颈与未验证项见 [引用维护记录](model-reference-maintenance.md)。

## 2026-10-14 sx1 显示后完整帧定位（未改算法）

- 增加默认关闭的完整宿主帧计时与缓存计数，5 秒限频 Trace，固定采样容量，
  独占嵌套扣除及未归属残差；NexusEditor Debug 构建成功，相关 CTest 6/6 通过。
- 实际启动 Demo，sx1 完整取景 Render Ready，RTX 3060 Laptop/Debug/Validation。
  静止双视口窗口 P50 1129.991 ms；Chunk Demand/LOD 478.498 ms、引用含 InFlight
  258.452 ms、Command Record 剩余 251.984 ms、Visibility 77.242 ms。
  缓存仍全部命中，Bounds 约 3.374 ms、CPU Fence 等待约 0.104 ms。
- 经用户确认删除实例后，清理完成空场景 256 样本 P50 13.033 ms/P95 14.841 ms。
  删除事件所在帧仍约 2063 ms；Undo 保持 ID、恢复 Render Ready，但 GPU 缓存恢复
  仍慢。未保存测试 Scene，磁盘 Scene 修改时间保持 2026-10-13 17:20:14。
- 仅 Scene 的就绪短窗口 P50 1129.625 ms；因窗口宽度改变，不当作严格等尺寸 A/B。
  相机只采集取景动画移动帧，连续自由导航仍未验证；低 FPS 窗口仅 5 帧，
  P95 等于 Max，不能替代长时间统计或 Release 基准。
- 排序和完整阶段 P50/P95/Max、日志位置、开关说明见
  [完整帧诊断记录](model-frame-diagnostics.md)。下一步优先减少命中后仍执行的
  Demand、引用集合和剩余命令准备工作，本步未声称修复 1 FPS。

## 2026-10-13 sx1 场景加载与 Chunk 恢复

- 最近日志确认导入事务完成，但缓存重放模型未完成 GPU 就绪；约 900 ms/帧，
  模型 Draw 为 0。Chunk 调度对每个候选线性查询整个预算数组，恢复又硬限 8 个/帧。
- 预算决策建立 Key→Index 哈希索引，保留原排序/决策；缓存恢复改用数量 256、
  字节 32 MiB、CPU 分配入队约 2 ms 的三重预算，实际传输仍由现有上传队列限额。
  单次分配不可抢占，允许一个超大任务推进，完整覆盖和延迟退休规则不变。
- NexusEditor Debug 构建成功，相关 CTest 6/6 通过；新增 7193 项查找、移动/复制、
  缺失 Key、数量/时间/字节预算与超大任务推进测试。测试计划构建及两组查找
  47.137 ms，模拟小任务准入 29 帧；并非真实 GPU 或用户模型首帧数据。
- 未重新导入用户 sx1，也未进行真实 GPU/鼠标验收；185.15 秒完整导入仍属待优化。
  分阶段基线与后续顺序见[大模型性能计划](model-import-performance-plan.md)。

## 2026-10-13 模型场景启动与删除后空场景维护

- Demo 历史日志显示启动期间重复扫描 2175 个 Artifact，两次深度依赖修复各约
  19 秒，均发生在 ImGui 首帧之前。启动允许复用有效持久依赖索引，Scene 加载
  不再重复刷新已初始化的 Registry；手动 Refresh 仍执行完整修复。
- 删除后 Active Model Demand 和模型 Draw 已归零，但残留 7161 个 Warm Mesh
  引用每帧重新组织。现在按 GPU Cache 成员 Generation 更新 Warm 引用，未变化
  的引用不重复移除/插入；按引用类别遍历，避免空 Instance 查询扫描全部 Warm 项。
- 不同步清空 GPU Cache，不改变模型绘制、LOD、Chunk 或延迟退休规则。
- NexusEditor Debug 构建成功；ModelArtifact、ModelInstance、
  ModelRuntimeResourceReference、ModelDeleteLifecycle 四项 CTest 4/4 通过。
- 对实际 Demo 项目只读检测：2175 个 Artifact，依赖重建 0 次，修复阶段
  2626.13 ms。7161 个 Warm 引用的 120 次空运行引用保留操作为 0.521 ms。
  这些不是完整编辑器启动时间或完整帧耗时；真实窗口体验尚未手动验收。
- 缺失、损坏或过期索引仍需修复；首次导入后的模型在场渲染卡顿不属于本次
  已验证的修复范围。请使用新 build/Debug/NexusEditor.exe，旧安装版本不会自动更新。

## 2026-10-12 Hub 原生标题栏跟随主题

- 移除强制浅色 Windows 标题栏策略；启动与切换深浅主题时同步原生标题栏。
- Windows 11 使用 HubTheme 的背景、文字和边框颜色，旧系统按支持能力回退。
- 保留系统装饰、关闭/最大化/最小化按钮、拖动和 Resize；不做无边框自绘窗口。
- 新增真实原生窗口 DWM 属性测试；可见窗口的失焦、拖动及不同 DPI 外观仍需手测。
- NexusHub Debug 构建成功，相关 CTest 4/4 通过；原生测试实际执行，确认
  深色→浅色→深色的 DWM 属性及系统窗口样式，非跳过或仅模拟。

## 2026-10-09 Hub 中性显示名称

- Hub 窗口、侧栏、关于页、中英文文案、文件选择标题及启动错误提示移除
  Nexus 品牌文字，显示名称统一为 Hub，编辑器称为 Editor/编辑器。
- 不修改 NexusHub.exe/NexusEditor.exe 产品文件名、包识别协议、用户数据目录、
  安装 Registry 或内部 API 名称，避免已有项目与安装记录失效。
- Hub Debug 构建成功，相关 CTest 7/7 通过；新增中英文文本目录无 Nexus/NEXUS
  品牌字符串回归检查。真实窗口外观仍待用户确认。

## 2026-10-09 Hub 页面与配色调整

- 正式导航只保留 Projects、Installs、Settings；Discussion 页面入口及绘制已移除。
- HubTheme 改为中性深灰/蓝色强调，浅色主题对应白灰/蓝色；危险操作保留红色。
  配色为 Unity 风格参考，不复制品牌资源，也不声明像素一致。
- 项目创建/打开、安装、卸载和设置业务路径不变；本次不改变 Editor 主题。
- NexusHub Debug 构建成功，主题、导航和控件 CTest 3/3 通过，覆盖中英文、
  深浅主题与 100%～200% 逻辑 DPI；真实桌面外观仍待用户重新打开 Hub 验收。

## 2026-10-09 Runtime UI 旋转闭环

- NexusEditor 与 NexusPlayer Debug 构建成功；本步重新构建并执行的
  11 项相关 CTest 全部通过（包含真实 GPU Validation 测试）。
- 原实现缺少完整旋转语义，本次补齐 UIRect 角度、父子变换、四角、
  多边形裁剪、命中、Vulkan Image/纹理/文字与编辑器只读预览。
- Scene/Prefab 缺角度字段默认 0°，复制与 Snapshot 保留角度，Inspector
  角度使用属性命令 Undo/Redo。Game View 与 Player 使用同一运行时绘制路径。
- 真实 GPU 回读验证三种绘制各 0°/90°/37° 共九项通过，同步 Validation
  错误为零；两条 Steam Layer JSON 缺失为环境 Loader 诊断。
- 未添加旋转手柄，旋转元素的原轴对齐鼠标移动/缩放暂时禁用。
  编辑器真实交互与发布 Player 外观未手动验证，不能以 GPU 测试替代。
- 手动步骤及性能限制见 [旋转验收说明](runtime-ui-rotation.md)。

## 2026-10-09 UI Editor 多 Canvas 工作区

- NexusEditor Debug 构建成功，相关 CTest 19/19 通过；真实鼠标操作尚未验收。
- 同时显示多个有效 Canvas 的标题、参考尺寸、边界和已有 UI 内容；下拉选择、
  标题点击与 Hierarchy 选择确定当前 Canvas。Fit 当前和 Fit 全部均已接入。
- 标题拖动只更新项目 Editor Session 的观察位置，不改变 GameObject Transform、
  Canvas Sort Order、UI Rect、Scene Dirty 或 Undo。重叠绘制与命中按 Sort Order/ID。
- 静止时复用 Canvas 列表、UI 内容快照及每 Canvas 绘制缓存；离屏 Canvas/控件
  跳过绘制和纹理预览查询。内容改变后仍会重新提取 UI 快照，不宣称节点级增量。
- 测试覆盖两个 Canvas、排序/重叠、切换、Fit All、负工作区位置、拖动边界不跳变、
  Session JSON 往返与旧会话兼容、Scene/Project 切换和失效 Canvas ID 清理。
- 手动待验收：创建两个不同尺寸/Sort Order 的 Canvas；Fit 全部后拖动标题，确认
  Game View UI 位置和 Scene Dirty 不变；交叉选中两侧 UI；保存 Scene、关闭重开
  确认位置恢复；切换 Scene/项目，确认不出现旧 Canvas。

## 2026-10-09 UI Editor 吸附、辅助线与键盘微调

- NexusEditor Debug 构建成功，相关 CTest 19/19 通过；真实操作待用户验收。
- 网格/对齐独立开关，网格大小 1～256（默认 8）；Alt 临时关闭并在工具栏提示。
  父 Rect 与有效同级 Rect 提供边缘和中心参考；屏幕容差按 DPI/Zoom 换算。
- 移动和 Resize 复用纯设计坐标吸附，Resize 不移动固定对边；辅助线只在编辑
  手势期间显示，不保存到 Scene、不进入 Game View 或 Player。
- 聚焦且无文本输入/弹窗/冲突修饰键时方向键 1、Shift+方向键 10；按键重复
  属性命令合并，同次持续按键一次 Undo，松键/失焦/换对象断开合并。
- 自动测试覆盖父级/兄弟边缘中心、Zoom 容差、网格/Alt、固定边、输入策略和
  连续微调 Undo/Redo；实际鼠标、键盘和不同 DPI 手感仍需用户手动验收。

## 2026-10-09 UI Editor 创建工作流

- NexusEditor Debug 构建成功；相关 CTest 19/19 通过。真实 UI 交互尚未验收。
- 工具栏“创建”和画布右键提供 Canvas、Image、Text、Button、Empty UI Object；
  无 Canvas 时有明确创建入口。Canvas 是普通 Scene 根对象，控件使用当前 Canvas
  或同 Canvas 的选中有效 UI 父级；点击位置/可见中心转换复用 Runtime Rect 公式。
- 复用 CreateGameObjectCommand，创建后选择并展开 Hierarchy 路径；Button 保留
  默认 Text 子对象。删除/副本/复制粘贴沿用 Scene 命令和 Hierarchy 剪贴板，
  UI Editor 聚焦且没有文本输入/弹窗时支持 Delete、Ctrl+D/C/V。
- 自动测试覆盖创建位置、失效作用域/父级、稳定 ID、组件与子树复制、删除恢复、
  Scene 保存重开及 Missing Font/Texture UUID；真实右键菜单和键盘鼠标尚未验证。
- 手动：创建 Canvas，在画布右键创建 Button；确认 Text 子对象、Hierarchy 路径
  展开与 Inspector 同步；Undo/Redo 后 ID/父级保持，保存重开后 Button 仍在。

## 2026-10-09 UI Editor 尺寸手柄

- NexusEditor Debug 构建成功，相关 CTest 16/16 通过；真实鼠标手动验收未执行。
- 四角、四边中点八个可见手柄和边框命中，EditorTheme 管理 DPI 尺寸；
  固定对边、按 Pivot/拉伸 Anchor 调整 Size Delta 与 Anchored Position。
- 两属性合成一次 EditSession/Undo，失败或 Escape/失焦/删除/切换/Resize
  安全取消。Text 只复用现有文本区域、换行与裁剪，无新的 ResizeMode。
- 仅 UI Editor Overlay；没有修改 Runtime UI、Game View、Player 绘制。
  未实现旋转、锁定宽高比或吸附；真实鼠标手动验收未执行。

## 2026-10-09 UI Editor UIRect 拖动

- NexusEditor Debug 构建成功，相关 CTest 16/16 通过；真实鼠标手动验收未执行。
- 左键拖动更新 Anchored Position，复用 ComponentPropertyCommand 与共享
  EditorEditSession；PreviewUpdate 走 Scene 属性通知，释放只提交一条 Undo。
- 屏幕位移除以 Zoom 和共享 Canvas Scale；嵌套 Parent、Anchor、Pivot 不改动。
  Escape、失焦、删除/禁用、Scene/Project 切换或 Resize/观察变换改变安全取消。
- 无变化拖动不新增历史，Space+左键/中键保持观察平移；仅 Edit 允许持久拖动。
- 真实 Image/Text 鼠标拖动和三方面板/Game View 同步尚未手动验证。

## 2026-10-09 UI Editor 可视化选择

- NexusEditor Debug 构建成功，相关 CTest 13/13 通过；真实 UI 手动验收未执行。
- 点击 Image/Text/Button 视觉区域按共享绘制顺序选最上层有效 GameObjectId；
  与 Hierarchy、Inspector 共用 EditorSelection，并绘制裁剪后的选框。
- Hierarchy 新选择 UI 对象自动聚焦所属 Canvas；空白只清除 GameObject 选择，
  不清除 Project 资产选择。按钮文字子对象选中 Text 自身，不触发 Runtime Click。
- 编辑器隐藏/失活节点及其子树、透明/禁用视觉、删除和旧作用域安全排除；
  Space+左键/中键仍用于观察平移。未实现控件拖动、调整尺寸。
- 自动回归覆盖重叠/嵌套/裁剪、Canvas 隔离、文字身份、选择跟随、删除和作用域；
  真实 UI 三方选择同步仍待用户手动验证，不能以自动测试代替。

## 2026-10-09 UI Editor 工作区导航

- NexusEditor Debug 构建成功，相关 CTest 13/13 通过；未执行真实编辑器鼠标验收。
- 新增鼠标中心滚轮缩放（5%～200%）、中键和 Space+左键平移、Fit Canvas、100%。
- 观察坐标层复用原预览输出，不修改 Rect/Scene/Dirty/Undo；Resize/DPI 后保留
  可见画布。暂不跨重启保存 Zoom/Pan，Canvas/Scene/Project 切换重置。
- InputRouter 明确隔离工作区和 Runtime；文本编辑、失焦及已有 Scene/Game
  捕获时不开始导航。真实鼠标手感与 Play 下隔离仍待用户手动验收。

## 2026-10-08 UI Editor 只读设计预览

- NexusEditor Debug 构建成功，相关 CTest 12/12 通过（含新增
  NexusUIEditorPreviewTests）；真实 UI Editor/Game View 截图对照尚未验证。
- 所选 Canvas 按 Reference Resolution 显示，工作区中性背景、边界明确。
- Image/Text/Button 使用 Runtime 布局、父链裁剪、层级顺序及视觉适配器；
  字形位置与换行共用 Runtime 实现，中文及 Missing Font 回退使用现有字体核心。
- Image UUID 复用 AssetPreviewService 的完成 Handle 和安全占位，字体文件后台
  读取，Scene/Project/Generation 变化拒绝旧结果。未改动 Game/Player UI Pass。
- 只读：不支持控件点击、拖动、缩放。纹理为 512 档预览，文字缩小抗锯齿可能
  与 GPU Runtime UI 不同。UI Editor 与 Game View 的真实位置/外观对照仍需用户
  手动测试，不能以单元测试代替。

## 2026-10-08 Scene/Game Resize 修复

- 移除 Scene/Game 125ms 停止拖动防抖，下一安全帧直接应用最新有效尺寸。
- 过渡图片等比例居中；尺寸请求与图片/输入 Rect 分离，避免过渡拉伸与坐标漂移。
- 分辨率变化复用 Hi-Z Compute Pipeline；保留 Frame Fence 安全等待，移除其后的
  重复全设备等待；Resize 创建日志改为 Trace。
- NexusEditor Debug 构建成功，11 项相关 CTest 通过。新增连续 120 帧尺寸变化、
  隐藏/零尺寸/恢复、图片宽高比例和偏移测试。
- 真实 UI 拖动与本轮 GPU Validation 尚未验证。手动检查 Scene/Game 分隔条连续
  拖动、重新 Dock、Picking/Gizmo、Game UI 点击、隐藏恢复；重负载 Fence 等待仍存在。

新建资产采用 `.scene`、`.prefab`、`.input`、`.mat` 等中性名称；旧 `n` 前缀扩展名仅作读取兼容。详见[资产命名规范](asset-naming.md)。

本轮命名收敛完成 NexusEditor Debug 构建和 **11 项相关 CTest**（含 Managed）验证，覆盖
Registry、Prefab、Input Action、资产编辑、Artifact 事务、项目隔离、Player 预检/依赖/数据构建与启动 Scene。
15 个本地资产文档迁移后 UUID 和持久数据保持不变，无重复 UUID；未跟踪的开发 Prefab 与旧 Registry
原件备份到 `.codex-temp/asset-naming-backup-20261008`。新 Player 包使用规范扩展名，保留原文件内容。
本轮未进行原生保存窗口的实际点击验证。

## 2026-10-08 Build Settings + NexusPlayer MVP 最终回归

完整 Debug/Release 构建和两配置各 **159/159 CTest** 通过，包含 BuildSettings、Player 构建服务、
依赖/包校验、Managed、Prefab、Input、Physics、阴影、Runtime UI 与 Editor Play
相关测试。Debug/Release 的 NexusEditor 和 NexusPlayer 目标构建通过；
Release 便携 Player 样包及其 ZIP 解压目录各通过 221 个 Manifest 文件校验。
用当前 Debug Player 从非项目工作目录加载带 Camera/Cube/Canvas/Button/Text
的开发样包，在真实窗口看到 Cube 和 UI，Khronos Validation 已启用；
关闭返回 0，日志记录 7,764 帧、模型 7,764 次、UI 69,876 次绘制及
`Active=0 Retired=0 ExternalReferences=0`。简单 Release ZIP 样包也从无关
工作目录启动、最大化/最小化恢复并正常关闭；它没有 Camera，不能用于
模型/UI 视觉验收。
另用当前 Debug Player 的相同图形样包运行一次 Validation：最大化、最小化
恢复后继续绘制，退出码 0；过滤的 stdout/stderr 未捕获 VUID 或
Validation Error。拖拽 Resize、失焦输入及长时间 GPU 压力仍未验证。
直接以 `--project` 打开 `build` 内中文空格路径的测试项目，真实点击
Play → Pause → Step → Stop 后正常关闭。首次关闭暴露 ProjectPanel 在
ProjectLifecycle 释放 C# 编译服务后解引用旧指针的访问冲突；改为使用关闭前
缓存的任务视图后重测退出码 0。该样例是测试项目副本，不能替代 Hub 创建项目。

这不是完整人工验收：本机 Hub 新建项目被“没有可用版本”阻挡；真实项目的
Build/Build & Run/Cancel、中文空格路径、两 Scene 启动选择、复杂资产与脚本、
失焦/拖拽 Resize、复杂场景的 Editor Play/Stop、跨项目切换、异机启动均需用户实测。
自动测试覆盖相应数据/服务路径，不能代替这些 UI 与发布环境检查。
Release 测试源此前在 `NDEBUG` 下把 `assert(...)` 内的 fixture 初始化一并跳过，
导致测试异常/挂起；现仅对 `tests/` C++ 源保留 Release 断言，产品目标未改。
详见 [打包与最终验收](packaging.md)。

## 2026-10-07 Build Settings 按钮接入

Build、Build & Run、Cancel Build 已连接后台 `PlayerBuildService`，显示阶段、进度、耗时和错误；Background Tasks 与 Console 收摘要，Trace 留路径详情。只有本次 Project/Generation 匹配、未取消且全部文件通过校验并原子发布时，Build & Run 才启动新的 NexusPlayer。项目切换和 Editor 关闭会取消旧请求。相关构建测试通过；系统目录选择器及真实 Editor 按钮点击/Player 启动仍待人工验收。

## 2026-10-07 独立 Player 场景渲染阶段

Scene 模式已接通包内 UUID Scene/Artifact 索引、现有 Vulkan 模型路径、阴影、
Runtime UI Canvas/Image/Text/Button 与无 ImGui 的 Swapchain 呈现。开发测试包中
含 Camera、Directional Light、Cube、Canvas/Button/Text，Khronos Validation
启动并安全退出；130 帧记录 ModelDrawCalls=130、UiDrawCalls=1170，未见 VUID。
相关 Player/Input/UI/Texture 等 CTest 18/18 通过；NexusPlayer 与 NexusEditor
Debug 构建成功。
旧 v1 Model Artifact 被明确拒绝并提示 Reimport；现行格式工业 Model Artifact
在隐藏窗口完成 164.6 MiB GPU 上传，并记录 8274 次模型 Draw、3195 次 UI Draw；
退出码 0，未见 VUID 或页池残留。真实画面、UI 点击、Resize/最小化恢复及正式
分发包桌面操作仍需人工验证，不能用隐藏窗口统计代替视觉验收。
另用包内 113 MiB `.texture` Artifact 验证 Runtime UIImage 的 UUID 解析与 GPU
上传：Source=false、Artifact=true、TextureGpuEntries=7（含 6 个默认纹理），
上传队列归零，退出码 0；这证明纹理资源就绪，不代替肉眼检查最终像素。

## 2026-10-07 Player 输入与 Behavior/Physics 接入

Player 窗口由 InputSystem 单点驱动 GLFW 与 Runtime-only 路由，加载包内项目
Input Action；补齐独立 Session Generation、Pause/Resume/单步、固定步 Mutation
提交和输入边沿消费、运行时对象创建/删除网关及退出解锁。不修改 Editor
输入/Play 调用路径，不建立 Undo 或用于 Stop 恢复的 Scene Snapshot。

Player/Editor Debug 构建成功，相关 CTest **29/29** 通过，包括真实包内私有 .NET、
实际项目 C# 编译、生命周期、异常隔离、删除、Jolt 重力和碰撞。
已有单 Cube 测试包的真实窗口启动/WM_CLOSE 冒烟退出码 0，Khronos Validation
启用，没有捕获到 VUID/Validation Error。该窗口包无 C# 和输入资产，不能代替
脚本输入的真实桌面手测。Alt-Tab、鼠标锁定/恢复和用户包手测尚未完成。
此段记录输入宿主阶段；当前模型和 UI 绘制状态见本文顶部。详见 [Player Runtime 输入](player-runtime-input.md)。

## 2026-10-07 Player 单 Scene 生命周期

新增 `Scene` Manifest、只读 `Data/AssetIndex.json`、UUID Startup Scene 候选加载和
PlayerSceneSession。Input/Physics/Behavior、可选已发布 C# Host 与 UI Session/Layout
进入独立运行循环；日志使用 LocalAppData，不创建或保存 Editor 项目目录。
Player/Editor Debug 构建成功，Player 相关 CTest 7/7 通过。
此段记录单 Scene 生命周期阶段；当前独立绘制状态见本文顶部。真实画面和游戏程序集
手动验收仍未完成。详见 [生命周期说明](player-scene-lifecycle.md)。

## 2026-10-06 Runtime UI MVP 收敛检查

当前已接入 Canvas/Rect/Image/Text/Button 的 Scene 与组件快照、Hierarchy/
Inspector 命令入口、Game View Overlay、Pointer/Keyboard Button Click，以及
C# 稳定对象引用订阅和 Runtime 修改；Stop 使用原 Authoring Snapshot 恢复。
相关纯值/Scene/Command/Managed 测试覆盖了布局、命中、Click、组件约束、
快照和桥接。此次修正了 ComponentDescriptorRegistry 测试仍按 14 个组件
计数的问题：UIButton 已是第 15 个登记项，并补了其依赖/重复约束断言。

Debug Editor 与全部测试目标已构建，全量 CTest 为 **144/144 通过**；
其中原先 HubApplicationTest 要求异步 TemplateScan 必定写日志，
与立即关闭存在竞态，已改为检查同步完成的 Startup 记录。
正式 Editor ZIP 构建及包布局校验通过，已核对 6 个 Runtime UI Shader
和 Inter/OFL 文件。真实编辑器已启动；Debug 日志确认启用
`VK_LAYER_KHRONOS_validation`，`NEXUS_VALIDATE_UI_OVERLAY=1` 的独立
矩形探针记录 `Draws=1`，本次日志未检出 VUID。探针不覆盖真实 Texture、
Font Atlas、Button 与 GPU 退休竞态；验证进程退出码为 1，未拿到明确的
正常 Shutdown 记录，故不宣称 GPU Shutdown 完整通过。自动测试也不能代替用户
在 Game View 中亲自确认中文、纹理、Button、Pause/Step/Stop、重启、
Resize、删除/Reimport、Hub 项目及 GPU Shutdown 竞态。

包布局现在明确要求 6 个 Runtime UI Shader SPIR-V 和 Inter/OFL 文件；
资源目录由 EditorRuntimeContext 从安装根解析，不依赖源码工作目录。
但安装包未包含许可明确的 CJK 字体，Windows 会尝试系统黑体，跨平台
独立分发的中文回退尚未完成。可见项目字体首次加载仍可能阻塞渲染线程。
Layout/Text 局部缓存已存在，但 Renderer/输入路由依旧每帧采集 Scene UI，
海量静止控件的无全量遍历性能目标尚未达成，也无真实大场景帧率验收。
此处不增加 Scroll View、Input Field、World Space Canvas、动画或复杂布局。

## 2026-10-04 Physics MVP 最终收敛

基础物理包含独立 Play Session World、Box/Sphere Collider、Dynamic/Kinematic
Rigidbody、Static Collider、固定步、Pause/Step/Stop、Transform 写回和父子换算、
Collision/Trigger 派发、C# Rigidbody 与 Raycast/LayerMask，以及 Scene View
Physics Debug Overlay。Layer 属于 GameObject，随 Scene/Prefab/Duplicate 保存，
Inspector 修改走 Scene Undo/Redo。运行时物理不推进 Authoring Revision。
Sleeping Body 不重复写 Transform；Pose 写回只读取活跃 Dynamic Body；
Shape/关键配置变更才替换 Body。模型导入不会按 Chunk/Meshlet 自动生成 Collider。

验收记录：NexusEditor Debug、Release 构建均通过，136/136 项 CTest 通过，
Nexus.ScriptTests Debug 通过。Release 分发目标生成
`NexusEditor-0.1.0-windows-x64.zip`，布局校验通过，并独立检查其中包含
Editor、私有 .NET Runtime、ScriptCore/ScriptHost、Shader、模板及 Jolt MIT 许可。
新增 1000 Static + 100 Dynamic Body 自动压力
测试，默认容量从 1024 调整到 2048 Body；此项仅证明创建、固定步与清理，
不能推断编辑器大场景的实际帧率。真实 Debug 编辑器中创建 Cube、添加 Box
Collider/Rigidbody 后，确认重力下落、Pause 按钮、Stop 恢复、Physics Debug
线框和组件 Undo/Redo；临时组件与 Cube 已撤销。Step 按钮可操作，但因 Cube
当时已离开视野，单步位移未视觉确认。启动日志启用
`VK_LAYER_KHRONOS_validation`；本次手测日志无 Vulkan VUID，已有用户项目的
C# Script 编译另有 3 条诊断，不能据此宣称该项目脚本物理回归通过。
诊断均来自项目 `Assets/Scripts/NewScript3.cs`：重复 `ScriptTypeId`、重复
`InputProbe2` 类型及重复 `Update`；本次未修改该用户脚本。
项目/Scene 切换、Script Reload、100/1000 对象真实 UI 性能、完整 GPU
Shutdown 竞态等人工场景仍为未验证，不由自动测试代替。

任何未执行的人工压力场景必须保持“未验证”，不能由单元测试推断 UI 帧率
或 Vulkan 无错误。尚无 Capsule/Mesh/Compound Collider、
PhysicsMaterial Asset、Joint、CharacterController、Vehicle、Cloth、Ragdoll、
ShapeCast/Overlap、RaycastAll、完整 Collision Matrix、网络确定性物理和完整
Unity Physics 等价能力。

## 2026-09-17 启动后无法编辑：Scope 初始化顺序修复

根因不是默认进入 Play：Renderer 原先在 ImGui 初始化之前绑定 Scene，而 ImGui
初始化调用 set_contexts 清空 SceneIdentity/Generation。后续 Activate/Transform 等
命令使用空 Scene Scope，返回 InternalError，历史进入危险失败保护；Play preflight
也报告 current Scene 无效。现在先初始化 UI/ProjectContext，再绑定 Authoring Scene。
不绕过 Play 编辑权限或命令栈失败保护。绑定 Trace 记录 PlayState、Scope 和有效性。

新增 NexusEditorStartupBindingOrderTests 检查真实应用初始化顺序；这是一项源码
集成契约检查，不冒充启动运行测试。命令栈、Transform Inspector、Play Identity、
Controller 和 Preflight 相关测试一并回归。

NexusEditor Debug 构建及 6 项相关 CTest 通过。真实空 smoke 项目启动 Trace 为
PlayState=Edit、scene-document:1、Generation=1、ScopeValid=true；Active 修改、
Undo、Redo 成功并正确切换标题 `*`。进入 Play 锁定编辑，Stop 事务恢复后仍使用
同一 Authoring Scope；Position X 输入 0→1 并按 Enter 保持新值，提交一条
Change Position，Undo 恢复 0 和干净 Revision，随后正常关闭。测试未保存 Scene。

## 2026-09-17 Asset Preview 最终生命周期验证

结论：真实链路、相关自动测试和基础 Editor/GPU Shutdown 已验证；完整手动
压力验收尚未全部完成。没有新增预览类别。补充上传入口状态保护、关闭 Trace
和生命周期测试，保留原有项目和 Scene 渲染体系。

| 功能 | 实现与真实证据 | 验收边界 |
| --- | --- | --- |
| Texture 缩略图 | CC.jpg Project 行显示真实图，Inspector 显示独立大图；实际共享上传完成 | UI 上传中删除未验证；真实 GPU 测试已模拟删除事件 |
| Material 缩略图 | Metal.mat、Red.mat 显示材质球；Metal Inspector 显示真实大球 | CPU PBR 近似；UI 更新中 Reimport 未验证 |
| Model 缩略图 | AK117 Project 图与大预览；真实离屏 26 Draw / 19,367 三角形 | 最低完整 LOD、v2 容器；工业模型压力验收未完成 |
| Inspector 大预览 | 本轮 Texture→Material→AK117→pk Preparing→Texture→AK117，图像身份一致 | 基础短序列通过；大量连续快速切换压力未验证 |
| Model 交互预览 | 前轮实际旋转/缩放/Reset/折叠通过；本轮滚轮真实重绘到 Generation 2 / Ticket 6 / 新 Handle | 多模型持续旋转压力未验证；本轮瞬时自动拖动未产生回调，不据此声称重测旋转通过 |
| GPU Shutdown | 启用 Validation 的 Editor 使用真实 Preview 后正常退出；GPU barrier Result=0，释放后 Tickets/Requests/PreviewOwners=0 | 正常关闭通过；上传/绘制恰好进行中关闭由 GPU 测试覆盖，UI 竞态压力未验证 |

自动验证：NexusEditor Debug 构建成功；全部 10 项 Preview CTest 与 Chunk Demand、
Runtime Reference、Meshlet Visibility、Directory Cache 共 14 项通过，无跳过。
真实 Khronos + synchronization validation：Texture 提交后删除/关闭不发布、Image
持有到 shared queue drain；Model 提交后删除拒绝发布、同项目重开拒绝旧 session、
last-use retirement 通过。Model 实测红/绿像素均 506、2 次 Indexed Draw，资源/同步
Validation errors=0。Texture errors=0。各 GPU fixture 的两个 Steam JSON loader
环境错误仍存在，不计作已修复。Texture 测试首轮因新夹具缺少必需 name 并访问
空结果而超时，已补 name/显式数量检查，最终完整重跑通过。

生命周期覆盖：Material 更新中 Reimport 拒绝旧 generation；Failed/Cancelled/Stale
不进入上传；旧 Handle 替换等 last-used frame 完成才解绑；LRU 容量/字节预算淘汰；
close 等待被阻塞 Worker 完成，禁止后续请求；项目切换/同 UUID 重开隔离均有自动
测试。真实 Vulkan fixture 的失效事件不是 UI 磁盘操作，不替代手动删除/Reimport。

真实 Editor 证据：`build/material-preview-smoke/Logs/NexusEditor-20260917-142826.log`，
Validation layer enabled；未发现 VUID/SYNC-Hazard/Validation Error。Model 离屏开始
前及重绘后正式 Scene 均为 3 Draw/frame、84 DrawBatch/Instance；GpuMesh refs=306、
ChunkUploads=0 保持不变，Preview 没有加入正式 Draw/Visibility/Demand。项目当时
已有两个 Scene 模型，不把正式需求错误宣称为零。没有进行 Scene 编辑或保存。

仍未手动验证：UI 上传中删除 Texture、Material Reimport、绘制中删除 Model；
ProjectA→ProjectB 切换、独立 Close Project 后重开；真实容量压力淘汰；大量资产
滚动/切换和工业大模型压力。原因是本轮未执行这些可变磁盘与跨项目 UI 场景，
不是因为自动测试已覆盖就视为完成。正常 Editor 关闭会走项目关闭清理，但不
等价于独立关闭/切换项目的验收。

仍未接通/已知限制：Texture Inspector 的尺寸/Mip/格式/颜色空间仍仅提示文字，
未绘制具体 metadata 数值，Normal 显示模式控件未接入；Model 纹理/Alpha parity、
完整 Scene CPU/GPU 几何 Cache 共享、精确材质反向依赖索引、Legacy 容器预览未
完成。动画/音频/Shader/Scene 缩略图、依赖图不在当前范围。当前不宣称生产级
Asset Browser。关闭会 join 正在读文件的 Worker，并使用既有全局 device-idle
屏障，不能描述为完全无等待 Shutdown。

## 2026-09-17 Inspector Model 鼠标交互

Model 大预览支持区域内左键拖动 Orbit、滚轮距离缩放与 Reset View。相机参数
仅属于 Inspector UI；模型选择变化恢复默认角度和距离比例，再按当前 Bounds
计算中心、距离和裁剪面。沿用 128/256/512 尺寸档位和直接 GPU 输出。
相机变化复用缓存的最低完整 LOD 数据，不重新读取模型、不读回图片；同帧
变化合并为最新 Generation。GPU 请求在 UI 输入之后消费，保证持续拖动可
绘制当前请求。隐藏/折叠暂停未提交绘制，旧提交安全退休，展开后按需恢复。
静止不持续重绘，操作不进入 Scene 历史或 Modified。真实 AK117 鼠标验证已
观察旋转、缩放及重置画面变化，静止/折叠 Draw 计数保持 6，Undo/Redo 为 0；
模型切换与工业大模型由用户继续验收。材质仍为近似因子，非正式 Shader parity。

## 2026-09-17 Inspector 真实资产大预览

Texture、Material、Model 资产 Inspector 使用对应 128/256/512 尺寸的独立 Key，
通过已验证的统一 Handle 解析接口显示真实图片，不放大 Project 64 像素缩略图。
请求采用 Inspector 优先级，GPU 消费也跨类型按优先级调度。折叠预览、面板
不可见、被裁剪或尺寸无效时停止新增请求；切换选择与尺寸不复用旧 UI 绑定。
Missing/Failed 显示明确警告及占位区域。GameObject Component Inspector、
Scene Revision、Undo/Redo 和绑定操作保持原路径。本阶段仅静态 Model 大预览，
不提供旋转交互；已移除未接通的 Orbit 和 Normal 显示模式占位控件。
选择/尺寸/隐藏/删除与跨类型优先级自动测试通过，三类真实大图待用户手动验收。

## 2026-09-17 Project Model 缩略图接通

已接通后台最低完整 LOD → 独立离屏真实 Draw → 实际 Fence 完成 → 身份校验
→ GPU Handle 发布 → Project 图片绘制。真实 AK117 UI 验证：26 Draw、19,367
Triangle，Published=true、ImageDraw=true，Active Model Demand 为 0。
12 项相关 CTest、Debug 构建和 Vulkan 资源/同步 Validation 验证通过。
删除中绘制、重复查询、缓存命中、新 Generation 和延迟退休已覆盖测试。
工业大模型待用户验收；超预算明确失败，不降级到全 LOD0 或残缺轮廓。
本步骤不增加 Inspector 交互，模型材质仅近似因子，不承诺贴图/透明裁剪一致。

## 2026-09-17 Model 离屏真实 Draw

预览渲染器对已准备的完整低 LOD Payload 记录独立 Pipeline/Descriptor、
Vertex/Index 和材质因子，实际 Indexed Draw；GPU 完成后才返回 Ready 或发布
到现有服务。真实 Vulkan 验收：2 Draw、2 Triangle、两个 Mesh 各 506 个着色
像素、Validation 资源/同步错误 0。退休按实际最后使用 serial 延迟。
项目级最低完整 LOD 读取适配器仍缺失，应用层尚未调度 Model GPU；不能宣称
导入模型已在 Project/Inspector 显示。当前默认/因子材质是近似不透明预览。

## 2026-09-16 Material 真实缩略图闭环

已有 CPU 材质球复用共享上传/发布/退休路径，真实 Debug Project 已显示红色和
金属材质缩略图。UUID 纹理解析不再是占位；支持 CpuMaterialAsset 的六种语义、
通道映射和缺失默认值。CPU 球是近似预览，不保证与 Scene Shader 一致。
默认 200ms debounce，拒绝旧 Generation；纹理依赖目前保守全纹理失效。
`.mat` 未新增不存在的 UUID 纹理槽；Model GPU 预览仍未接入。

## 2026-09-16 Texture Project 闭环修复

源 JPG 等纹理登记持久 UUID（`.meta`），Refresh 同步 Provider 来源快照。
未登记文件明确 Failed；有效上传发布后，原树形 Selectable 行内按比例绘图，
替换 `[T]`，不改变选择、拖拽和右键入口。已在 Debug 编辑器项目 444 中
实际看到 textures/CC.jpg 缩略图，并确认上传完成、发布和 ImageDraw Trace。
本次未接入 Material/Model GPU 预览，旧验收记录不代表 Texture 当前状态。

更新时间：2026-08-12

## 1. 当前结论

Nexus Engine 已经从基础 Vulkan 编辑器雏形推进到“组件化场景 + 项目资源闭环 + 自有模型 Artifact + 大模型运行时技术验证”阶段。

当前可以完成的主流程：

```text
创建/编辑 Material
→ 导入 FBX、OBJ、glTF 或 GLB
→ 生成 .meta 和 Nexus Artifact
→ Project 拖入 Scene
→ Hierarchy 显示模型层级
→ Transform / Active 控制实例
→ 保存 Scene
→ 重启后通过 ModelRef 恢复
```

这仍然是工程化原型。Chunk Residency、LOD、Meshlet、Hi-Z、GPU 分页和纹理 Residency 已经有可运行代码与测试，但不能等同于经过大量项目验证的生产级方案。

## 2. 状态标记

- **已实现**：代码路径存在，能够运行或有自动化测试覆盖。
- **部分实现**：主流程存在，但仍需兼容性、性能或工具体验完善。
- **规划**：尚未形成完整可用链路。

## 3. 已实现功能

### 3.1 编辑器与场景

- Scene、Game、Hierarchy、Inspector、Project、Console 面板。
- Unity 风格顶部播放工具栏和 Scene 工具栏。
- Scene EditorCamera、右键飞行、滚轮、Q/鼠标中键平移和 F 聚焦。
- W/E/R Move、Rotate、Scale Gizmo。
- Local/World、Grid 和 View Gizmo。
- `GameObjectId`、`GameObject`、`ComponentType` 和 `GameObjectContainer`。
- Name、Active、Parent、Children、复制、删除和 Reparent。
- `TransformComponent` 的 Local/World Transform、父子传播、循环检测和保持世界坐标。
- `MeshRendererComponent`、`ModelComponent`、`CameraComponent`、`DirectionalLightComponent`。
- 基于 `GameObjectId` 的 `EditorSelection`。
- Hierarchy/Scene/Inspector 选中同步。
- Primitive 和导入模型使用统一 GameObject 身份。
- Scene 点击模型选择 Model GameObject。
- Model Active、Transform、复制和删除。
- `SceneRenderData` 统一提取 Mesh、Model、Camera 和 Directional Light 渲染数据。

### 3.2 Scene 保存与加载

- Scene v4 使用 GameObject + Components 格式。
- 保存 GameObjectId、Name、Active、父子关系、Transform 和资源引用。
- 保存 MeshRef、MaterialRef、ModelRef 和 Model Instance Transform。
- 兼容读取旧版 Scene，重新保存时写入 v4。
- Material 缺失时回退默认材质并记录 Missing Asset。
- Model 缺失时保留缺失状态并记录 Missing Model。
- Empty 项目无有效 Session 且没有 `.scene` 时打开不落盘的 `Untitled`，保留基础 Camera 和 Directional Light；首次保存要求用户选择当前项目 `Assets` 下的路径。
- Session 失效时会回退到 `Assets` 中已有 Scene；只有项目确实没有 Scene 时才创建内存 Untitled，启动不会覆盖已有文件。

### 3.3 Material 资源闭环

- `.mat` 独立资源格式。
- Project 右键创建 Material。
- 自动生成 UUID并保存到 `assets/materials/`。
- Project Refresh 后显示 Material。
- Inspector 编辑 Base Color、Metallic、Roughness 等基础属性。
- Material 从 Project 拖到 Scene 对象完成绑定。
- 多个对象共享同一 Material。
- Material 移动、重命名后 UUID 保持不变。
- Material 删除后缓存失效并回退默认材质。

### 3.4 Asset Registry

- UUID 与相对路径双向索引。
- 递归扫描项目 Material 资源。
- 启动和 Project Refresh 共用 Registry 刷新路径。
- 检测空 UUID、保留 UUID、重复 UUID 和重复路径。
- 对比刷新前后 Added、Modified、Moved、Removed。
- 资源移动、重命名和删除后刷新引用与缓存。

### 3.5 Model Import

- `IMeshImporter` 和 `AssimpMeshImporter`。
- `ModelImportService` 统一选择 Importer 和执行导入。
- Project 的 `Import Model...` 入口。
- 支持入口：FBX、OBJ、glTF、GLB。
- 保留模型节点父子层级、节点名称和局部 Transform。
- 读取 Vertex、Index、Normal、Tangent、UV0/UV1、Vertex Color。
- 读取 Mesh、SubMesh、Material、Texture 和骨骼权重；能够检测并统计动画数据。
- 三角化、法线/切线补全、重复顶点处理、包围盒和单位/坐标系转换。
- 导入模型可从 Project 拖入 Scene。

### 3.6 模型源文件生命周期

- 模型 `.meta`。
- Source UUID 和稳定 Artifact UUID。
- Source Hash、Import Settings Hash、Importer Version、Artifact Version 和依赖 Hash。
- 增量 Reimport；未变化时跳过。
- 导入事务：临时写入、验证、发布、Registry 更新。
- 模型移动/重命名同步 `.meta` 和纹理依赖目录。
- 外部删除检测与 SourceMissing。
- Reimport、Registry reconcile/repair/rebuild。
- Clean Unused Artifacts。
- 删除影响预览。
- 删除 Model Asset 后清理非共享 Artifact、运行实例和缓存引用。

### 3.7 Artifact Registry

- `.model`、`.mesh`、`.material`、`.texture`。
- `Library/ArtifactRegistry.registry` 持久化 Registry。
- Source 到 Artifact 的依赖图和反向依赖。
- Artifact Header、Content Hash、Format Version 和范围校验。
- `.mesh` 二进制 Section 与 Chunk Payload Range。
- 旧 Mesh Artifact 明确要求 Reimport。
- Registry 扫描、生命周期状态、修复和无用 Artifact 清理。

### 3.8 CPU/GPU Cache 与异步加载

- 线程安全 CPU ModelAsset/MeshAsset Cache。
- Cache Key：UUID + Artifact Version + Content Hash。
- Cache Hit/Miss、Load Count、Resident Bytes、Eviction Count 统计。
- `AssetLoadJob` / Ticket 异步读取和反序列化。
- 任务状态：Queued、Loading、ReadyToCommit、Completed、Failed、Cancelled。
- 结果提交前校验 UUID、Content Hash 和 Registry Generation。
- `GpuMeshCache` 共享同一模型的 GPU Mesh。
- Instance、Pending Upload、Renderer In-Flight 和 Warm Cache 引用跟踪。
- 删除最后一个实例后，Warm Cache 不进入每帧 Chunk/LOD/Meshlet/Hi-Z 候选。

### 3.9 GPU 上传与内存

- 少量大型 GPU Buffer 与 Range 引用。
- `GpuPageAllocator` 和 `VulkanBufferPagePool`。
- Vertex、Index、Meshlet、Indirect Page 类型。
- `StagingBufferPool` 分级、持久映射和复用。
- 批量 Buffer/Image Copy。
- Timeline Semaphore 优先、Fence 兼容。
- 每帧 16/32/64 MB 上传预算。
- Shutdown 停止接收任务、取消未提交任务、等待已提交 Ticket并按顺序释放资源。

### 3.10 Chunk、LOD、Meshlet 与 Hi-Z

- Chunk Residency 状态机。
- 单 Chunk Artifact Range 异步读取。
- Chunk 批量 GPU 上传。
- InitialCoverage 首次显示策略。
- Chunk Priority、视锥 Margin、快速移动预取和 Scene/Game View 需求并集。
- GPU Budget、冷却时间和加载/卸载滞回。
- meshoptimizer 索引/顶点优化和多级 LOD。
- 屏幕空间误差 LOD、Resident 后切换和 LOD 滞回。
- 每个 LOD 离线生成 Meshlet。
- CPU Meshlet 可见性和 Indexed Indirect Draw。
- Range/Bounds/Cone/Indirect 异常时回退普通 Indexed Draw。
- Scene/Game Hi-Z Depth Pyramid。
- 首帧、快速移动、窗口缩放、深度无效和场景变化时关闭遮挡剔除。
- Chunk、LOD、Meshlet、可见/剔除/提交和性能统计日志。

### 3.11 Texture 与 PBR 基础语义

- `TextureAsset` CPU 数据结构和 `.texture` Artifact。
- Base Color、Normal、Metallic、Roughness、Metallic/Roughness、Occlusion、Emissive 语义。
- Assimp 对 FBX、OBJ/MTL、glTF/GLB 的基础材质映射。
- 外部纹理依赖复制，覆盖普通目录和 `.fbm` 目录。
- TGA、PNG、JPG/JPEG、BMP、HDR 依赖识别。
- 中文路径 UTF-8 适配。
- 缺失纹理默认资源。
- Base Color/Emissive sRGB；Normal/Metallic/Roughness/Occlusion Linear。
- 未压缩 RGBA8 Mipmap 生成。
- UV0/UV1 和每纹理 UV Transform 基础路径。
- `TextureResidencyManager` 和 `VulkanTextureSystem`。
- 纹理异步 GPU 上传、默认纹理占位、GPU Cache、Descriptor 和生命周期。

### 3.12 Renderer 模块拆分

- `VulkanTextureSystem` 管理纹理需求、Residency、Descriptor 和回退。
- `VulkanVisibilitySystem` 管理 Active Demand、Chunk、LOD、Meshlet 和 Hi-Z 决策。
- `VulkanModelDrawPass` 管理模型批次、材质绑定、Instancing、Indexed/Indirect Draw 和模型绘制资源。
- `VulkanRenderer` 已删除迁移后的 Instance/Indirect/Occlusion 重复缓存和辅助函数。
- `VulkanRenderer` 当前边界是帧生命周期、Render Target、Pipeline/Render Pass 调度、Command Buffer 提交和 Present。

### 3.13 编辑器安装与用户项目分离

**已实现**

- `EditorRuntimeContext`：从编辑器安装位置解析 Editor Resources、Shader、Font、Icon、Theme、Built-in Resource 和 Template 路径；正式路径不依赖 Current Working Directory。
- `ProjectDescriptor`：定义 UTF-8 `.project`，包含项目身份、版本和 Assets/Library/Logs/Temp/ProjectSettings 目录配置。
- `ProjectContext`：为项目文件及全部项目目录提供规范化绝对路径，并已作为 Asset、Registry、Artifact、Scene、Import、项目日志与会话的路径来源。
- `ProjectSettingsService`：已提供 UTF-8、原子读写和损坏回退，保存默认 Scene、基础渲染选项、颜色空间、模型导入默认值与项目单位；文件只位于当前项目 `ProjectSettings/ProjectSettings.json`。默认 Scene 和模型导入默认值已接入现有流程，其余设置先作为持久化模型保留。
- `EditorSession` 已升级为 ProjectUuid 隔离的 v2 用户会话，记录当前/最近 Scene、Dock 面板布局、Scene Camera、GameObjectId 选择和 Project 面板目录。无效路径、对象已删除、目录越界或 ProjectUuid 不匹配时安全回退，临时 UI 状态不会进入 `.scene`。
- NexusEditor 已移除运行期 Current Working Directory 切换；Scene 打开/保存/Session/性能基线路径限制在当前 `AssetsRoot`，Shader、Hi-Z 和模型绘制 ShaderRoot 由 `EditorRuntimeContext` 显式传递，不再依赖全局 RuntimePaths。
- 开发构建只在启动边界保留 `NEXUS_DEVELOPMENT_ROOT`、开发 ShaderRoot 和 legacy project fallback；剩余边界及正式安装行为记录在 `runtime-path-compatibility.md`。
- `ProjectLoader`：验证项目文件、格式版本、UUID、引擎版本、目录安全性和权限，并返回结构化 `ProjectLoadResult` / `ProjectLoadError`。
- `ProjectCreationService`：支持项目名称与 UUID 生成、Empty 模板、临时目录写入、加载验证和原子发布；不覆盖已有非空目录。
- `NexusHub` 已是独立可执行程序，提供首页、项目、安装和设置页，不初始化 VulkanRenderer、Scene、AssetManager 或项目 Artifact 系统。
- `HubRuntimeContext` 已移除 Hub 同目录单 Editor 假设，分别管理 HubInstallationRoot、HubResourcesRoot、EditorsRoot、Registry、Template Catalog 和开发 Editor Candidate。
- `HubUserDataContext` 已与 `EditorUserDataContext` 分离：HubSettings、InstalledEditors、RecentProjects 和 Hub Logs 位于 `%LOCALAPPDATA%/NexusEngine/Hub`；Editor 设置、日志和 Session 位于 `%LOCALAPPDATA%/NexusEngine/Editor`。
- `EditorManifest` / Loader 已实现，校验 EditorId、EditorVersion、Platform、Architecture、Executable、BuildType/Commit、MinimumHubVersion、资源目录和安装 Marker。
- `EditorInstallationRegistry` 已支持多 Editor 安装记录、ID/版本/路径去重查询、默认 Editor、原子保存和损坏配置回退；`EditorInstallationScanner` 可增量发现 EditorsRoot 中带 Manifest 的本地版本。
- Hub 安装页已由 Registry 数据驱动，可显示版本、平台、架构、路径、校验状态和默认版本，并支持 Locate Editor、重新校验、设置默认版本和 Remove Record。
- `EditorVersionResolver` 已按项目 EngineVersion 区分精确匹配、兼容匹配、版本缺失、安装缺失/损坏和不兼容；多个兼容候选时按确定性规则选择，不静默用默认 Editor 打开旧项目。
- 项目创建窗口已从有效本地 Editor 中选择 EngineVersion，并将其写入 `.project`；没有可用 Editor 时不允许创建。
- Distribution Package 已支持本地 `NexusEditor-<version>-windows-x64.zip`，校验 PackageManifest、EditorManifest、文件大小、SHA-256、Zip Slip 和符号链接逃逸。
- `EditorInstallationService` 已实现验证、临时解压、完整性检查、原子发布和 Registry 登记的事务式本地安装；失败或取消不留半安装版本。
- `EditorUninstallService` 已区分只移除记录与安全卸载文件；只能删除 EditorsRoot 内带 Marker 的受管安装，外部 Locate 版本不允许由 Hub 删除。
- Hub 与 Editor 已分别生成发布包，正式目录为 `Hub/` 和 `Editors/<version>/`；包布局验证排除源码、测试项目、Library、Logs、Temp 和构建缓存。
- `HubLocalizationCatalog` 已将 Hub 主页、项目页、安装页、设置页、创建项目、版本错误和任务状态收敛为 zh-CN/en-US TextId，语言切换写入 HubSettings。
- `ProjectTemplateCatalog`：Hub 已通过模板描述文件展示 Empty 模板并预检格式与内容安全；接口为后续数字孪生、基础三维和空白 Vulkan 模板预留，目前这些扩展模板尚未启用。
- `Open Existing Project`：Hub 支持选择明确的 `.project`，后台完成路径规范化和完整加载，成功后写入最近项目并启动 Editor；加载失败显示分类、路径和原因。
- `Locate Project`：失效卡片可重新定位 `.project`；UUID 一致才修复原路径，UUID 不一致会显示对比确认窗口，并允许作为独立新项目添加或取消。
- Hub 路径操作：项目卡片支持在资源管理器定位和复制规范化路径；操作前校验绝对路径、扩展名与文件存在性，失败显示结构化错误。
- Editor 启动：创建后打开、Open Existing 和最近项目双击统一通过 `EditorLaunchService` 启动 `NexusEditor --project <absolute path>`，支持中文与空格路径并返回结构化系统错误。
- Editor 进程状态：Hub 跟踪本次会话启动的 Editor PID 和运行状态；重复打开同一 Project 时显示 Focus Existing、Launch New、Cancel，关闭 Hub 不会终止 Editor。
- Engine 版本边界：项目版本与本地 Editor 完全一致时直接启动；仅 patch 不同或未声明版本时显示确认警告；major/minor 不同或版本格式非法时阻止启动并显示原因。
- Hub 后台任务模型：`HubTaskViewModel` / `HubTaskQueue` 已统一接入项目校验、项目创建、模板扫描和 Editor 启动状态；支持进度、耗时、错误、取消标记、主线程限额提交、完成记录限量保留及关闭收尾。
- Hub 错误体验：`HubErrorPresenter` 已统一 ProjectLoad、ProjectCreation、模板和 EditorLaunch 错误；主页只显示简洁且去重合并的错误卡片，并提供 Copy Details、Open Log 和关闭操作，详细诊断进入 Hub User Data 下的 Hub 日志。
- Hub 日志：已接入现有 spdlog 封装并按 Hub.Startup、TemplateScan、ProjectValidation、ProjectCreation、RecentProjects 和 EditorProcess 分类；日志只写入 `HubUserDataContext::logs_root`，不写入 Editor User Data 或项目 Logs，高频轮询不会进入该文件。
- 正式安装布局：Hub 包只发布 NexusHub、Hub 依赖和 Resources；Editor 包按版本发布 NexusEditor、EditorManifest、运行依赖、assets/editor、shaders 和 Templates。正式启动只使用 InstallationRoot，开发构建继续保留 DevelopmentRoot 注入。
- `EditorUserDataContext`：Windows 使用 `%LOCALAPPDATA%\NexusEngine\Editor\` 保存 Editor 设置、Editor Logs 和按 ProjectUuid 隔离的 Session；最近项目不再存放于该目录。
- `RecentProjectsStore`：在 Hub User Data 内原子保存、去重、排序和恢复最近成功项目；损坏配置不会阻止显式 `--project` 启动。
- `EditorCommandLine`：支持 `--project`、`--project=<path>`、相对/空格/中文路径和 `--help`。
- 启动时在 Vulkan、AssetManager 和 Editor UI 之前确定 `ProjectContext`。项目选择顺序是显式命令行、最近成功项目、Debug 开发兼容项目。
- `EditorProjectLifecycle` 已接入正式 Editor 启动，统一维护 Unloaded、Loading、Loaded、Closing、Closed 和 Failed 状态；强制 ProjectLoader、项目日志、AssetManager、Asset Registry、Artifact Registry、Scene Session、Renderer 的真实初始化顺序，并在退出时包住现有 Renderer/GPU/后台任务/Scene/Asset 反向收尾及最后的日志关闭。加载失败、阶段乱序、初始化取消和正常关闭已有独立测试。
- 项目关闭已前移到最终状态 UI 之前：关闭期间禁用新 Import/Reimport 与运行时上传，取消未提交任务，drain 已提交 Timeline/Fence，保存 Session 后才释放 Scene、Cache、Asset/Registry 和 ProjectContext；项目日志保持到生命周期完成之后。
- View → Project Diagnostics 已提供项目只读诊断页，显示 ProjectName、ProjectUuid、项目文件及 Assets/Library/Logs/Temp/ProjectSettings、当前 Scene 和 Registry 健康状态；提供打开项目/日志目录、重建 Registry 和安全清理 Temp/未使用 Artifact 的入口，不允许修改 ProjectUuid。
- 已增加 ProjectLoader、ProjectCreationService、EditorUserDataContext、RecentProjectsStore、命令行、双项目隔离和完整启动流程测试。
- Hub 端到端工作流测试已覆盖首次空列表、最近项目恢复、中文项目创建、已有项目打开、路径失效与 Locate UUID 校验、损坏/不兼容项目、Editor 缺失、空格路径启动、重复启动和关闭时任务取消；测试完全使用临时目录和假 Editor 启动器，不访问真实 RecentProjectsStore，也不创建 Vulkan 窗口。
- Hub MVP 阶段验收已覆盖创建、添加、校验和打开项目，Editor 接收规范化绝对 `--project`，以及 Editor Installation、Editor User Data、ProjectA、ProjectB 之间的资源、Library、日志、Temp、ProjectSettings 和项目会话隔离。

三类目录的当前边界：

| 类别 | 保存内容 | 约束 |
| --- | --- | --- |
| Hub Installation | NexusHub、Hub Resources 和运行依赖 | 不保存 Editor 或项目数据 |
| Editor Installation | 按版本隔离的 Editor、Manifest、资源、Shader 和 Template | 正式环境不保存项目数据 |
| Hub User Data | HubSettings、InstalledEditors、RecentProjects 和 Hub Logs | 不进入 Editor 用户目录或项目目录 |
| Editor User Data | Editor 设置、日志和按 ProjectUuid 隔离的 Session | 不进入 Hub 用户目录或项目目录 |
| User Project | `.project`、Assets、Library、Logs、Temp、ProjectSettings | 项目间完全隔离 |

**开发兼容边界**

- 只有 Debug 构建在未指定项目且无法恢复最近项目时，才允许使用开发根目录兼容入口和临时 Current Working Directory 切换。
- 显式 `--project` 加载失败不会回退；Release/正式打包不会把 Editor Installation 当作 User Project。

**尚未实现**

- 网络 Editor 版本目录、下载、断点续传、在线更新、安装源签名与自动回滚。当前是本地多 Editor 版本管理 MVP，不是完整的在线 Editor Version Manager。
- 账号、授权、云项目/云同步、团队协作和远程服务。
- 插件市场、插件下载/安装、依赖解析和更新。

## 4. 部分实现与需要继续收敛的内容

### 4.1 Scene

- Camera/Directional Light 已组件化，但 Scene 内仍有少量兼容适配数据需要逐步收敛。
- `ModelInstance` 仍承担模型节点与运行时 GPU 绑定适配，不应误认为已经完成纯组件化运行时。
- 多 Scene 创建、切换、首次空项目 Untitled 和 Session 恢复已形成基础工作流；显式项目默认场景配置仍未实现。

### 4.2 Model Import

- 四种格式使用统一 Assimp 路径，但复杂材质、特殊 FBX 版本和不同 DCC 导出差异仍需固定资产集验证。
- FBX 外部贴图复制已有基础实现，仍需完善中文路径、同名贴图、源目录移动和更多 `.fbm` 布局的真实回归。
- 骨骼权重读取已有基础；`SkeletonAsset` 层级输出、`AnimationAsset` 转换、动画播放和 GPU Skinning 尚未实现。

### 4.3 Texture

- 纹理异步上传和 Residency 已接通，但大纹理压力、取消、场景快速切换和预算驱逐仍需长期验证。
- UV0/UV1 与纹理 UV Transform 已接通；任意多 UV Set 尚未实现。
- 当前不应把 PixelFormat 中的 BC 枚举描述为 BC 压缩已完成。

### 4.4 大模型运行时

- Chunk、LOD、Meshlet、Hi-Z 和 GPU 分页已经可运行，但仍是技术实现阶段。
- 需要固定模型、固定相机、固定分辨率和 Release 构建持续做性能基线。
- Hi-Z 在不同场景可能增加 Compute 与提交成本，必须以结果决定是否开启。
- Residency 策略和参数仍需防止模型误消失、抖动和频繁重载。

### 4.5 Renderer

- Texture、Visibility 和 Model Draw 已拆分。
- `VulkanRenderer.cpp` 仍包含部分模型异步提交、性能日志和 Scene pass 编排代码，后续应继续按明确职责提取，不能重新堆积功能。

### 4.6 平台

- Windows Debug 构建是当前主要验证路径。
- 麒麟 Linux、Wayland/X11、国产 Vulkan 驱动和国产 GPU 尚未实机验证。

### 4.7 Hub 与项目入口体验

- Hub/Project Browser UI 和本地多 Editor 版本主流程已实现，但 UI 与安装流程仍处于 MVP 阶段，需继续做真实安装包、路径失效、升级和恢复验证。
- Development Editor 候选只用于 VS/CMake 开发便利，不默认写入正式 InstalledEditors Registry；正式 Hub 不扫描源码构建目录。

## 5. 规划功能

- 物理 World（此处为历史规划，现已实现 MVP）、独立 Runtime Player 和 Play Runtime/C# 调试器；C# Script MVP 已完成自动化闭环。
- 未登记的自定义 Component、Descriptor 创建参数 UI 和批量 Add/Remove。
- Undo/Redo 已支持 Transform、Name、Active、创建 GameObject 和删除完整 GameObject 子树。删除命令恢复稳定 ID、原父级/兄弟顺序与安全选择，并覆盖 Missing Asset、Model RuntimeDetached、异步恢复和历史内存预算。剩余命令为复制、Reparent、组件属性和资源引用。
- Scene GameObject 删除不会删除磁盘 Model、`.meta` 或 Artifact；Project Asset 删除仍不进入 Scene Undo History。
- Prefab MVP 已完成；嵌套、Variant、Apply、组件增删和结构覆盖仍在后续规划。
- 多选和完善的 Snap。
- 运行中无缝脚本热重载；当前只支持 Stop 边界保守重载。
- 动画播放、Animator 和 GPU Skinning。
- 阴影、多光源和完整光照体系。
- 自动化渲染截图对比。
- Linux / 麒麟持续集成和国产 GPU 兼容矩阵。
- Hub 网络版本目录、下载、在线更新与签名验证。
- Hub 账号、云项目、团队协作和插件市场。

### 5.1 BC 纹理压缩

**后续按实际需求实施，数字孪生前期可以不做。**

目标方案：

- Base Color、Emissive：sRGB BC 格式。
- Normal：BC5 Linear。
- Metallic、Roughness、Occlusion：Linear 数据格式。
- 只在导入阶段压缩。
- `.texture` 保存完整压缩 Mip Payload。
- 运行时只上传压缩数据，不执行压缩。
- 检测设备支持；不支持时使用 RGBA8 Artifact。

## 6. 推荐开发顺序

当前步骤中的基础模块和通用 Component Add/Remove 闭环已经存在。近期以 `current-roadmap.md` 为唯一短期优先级入口：

```text
1. 扩展 Component 工作流
   增加多选批量编辑、Descriptor 创建参数 UI 和未来组件登记。

2. 执行 Component 真实项目回归
   覆盖复杂组合、Missing Asset、异步恢复和保存重启。

3. 完善生命周期压力验证
   覆盖对象/Scene/Project 失效、过期异步结果和 Shutdown。

4. 继续执行真实资产与历史压力回归
   验证超大层级、长时间 Undo/Redo、预算淘汰和 Editor Shutdown。

5. 固定真实资产集验证
   验证 FBX 外部贴图、大模型完整性、LOD 和 Residency。

6. 继续收敛 VulkanRenderer
   只迁移已有职责，不在本阶段横向增加渲染特性。

7. 按真实需求深化多 UV 和 BC 压缩
   当前不作为数字孪生主流程的阻塞项。
```

## 7. 当前测试与构建

当前 CMake 配置注册 83 项测试；实际数量以 `ctest -N` 为准。测试集还覆盖以下项目环境能力：

- GameObject、Transform、Hierarchy、Selection。
- Model Instance、InitialCoverage 和运行时引用。
- Asset Registry、Model Artifact、AssetLoadJob。
- Staging、Upload Shutdown、GPU Page、Vulkan Page Pool。
- Chunk Demand、Priority、Residency 和 Upload Scheduler。
- LOD、Meshlet、Hi-Z。
- Texture ColorSpace 和 Texture Residency。
- ProjectLoader、ProjectCreationService 和 EditorCommandLine。
- EditorUserDataContext 与 RecentProjectsStore。
- 两个独立项目的 Assets、Library、Logs、Temp、ProjectSettings、Scene 和 Registry 隔离。
- 显式/相对/中文项目路径、最近项目恢复、损坏项目和非项目工作目录启动。
- Hub 本地多 Editor Registry、Manifest、Distribution Package、安装/卸载、版本解析和正式安装布局。
- EditorCommandStack、事务、Transform、Name、Active、CreateGameObject 与 DeleteGameObject 命令；历史按条数和快照字节双重限制。

常用命令：

```powershell
cmake --build build --config Debug --target ALL_BUILD -j 1
ctest --test-dir build -C Debug --output-on-failure
```

并行 MSVC 构建如果出现同一个 `vc143.pdb` 写锁竞争，应避免同时从 Visual Studio 和命令行构建，或暂时降低并发。

## Component 属性命令收敛

- Camera 的 FOV、Near、Far 和 DirectionalLight 的 Color、Intensity 已支持实时
  预览、单事务提交、Escape 取消、合并和 Undo/Redo。
- 属性值计入历史内存预算；Failed、Cancelled、NoChange 不入历史，清空 Redo
  立即释放值快照。
- New/Open/Switch Scene、Project/Editor Close 会取消未提交属性事务；普通 Save
  不清历史，保存点指纹负责标题栏 `*` 的 Undo/Redo 状态。
- ModelComponent 与 MeshRendererComponent 当前没有普通可编辑持久属性。
- ModelRef、MeshRef、MaterialRef 在普通属性 Registry 中维持只读，并已通过
  SetMaterialReferenceCommand、SetMeshReferenceCommand、SetModelReferenceCommand
  接入专用 Undo/Redo 和运行时同步。

## Scene 资源引用 Undo/Redo（已完成）

- Material 绑定、替换、清除及 Missing 默认材质回退已进入命令历史。
- MeshRef 切换、清除和 Missing 安全状态已进入命令历史；当前产品仍只公开已有的
  Primitive/正式 Mesh 入口，不虚构 `.mesh` UI。
- ModelRef 切换、清除、Loading/Uploading 取消、RuntimeDetach、Warm Cache 重建及
  Missing Model 已进入命令历史。
- Scene 保存只写 UUID；Missing 和空引用可以关闭、重启后恢复。
- Save 保留历史和保存点；New/Open Scene、Project 切换与关闭会取消活跃交互并清理
  不同 Scope 的历史。
- Project Asset 文件删除、移动、改名、Reimport 不属于 Scene Undo/Redo。Missing Asset
  Undo/Redo 只恢复引用 UUID，不恢复磁盘 Asset、`.meta` 或 Artifact。
- 当前不存在 Camera Projection Mode、Orthographic Size，也不存在组件级 Double
  Sided、Cast Shadow 或 Receive Shadow。

## 8. 修改约束

- 不重新搭建框架，不恢复旧场景对象体系。
- 新 Scene 功能使用 GameObject + Component。
- 新资源引用使用 UUID / AssetHandle。
- Assimp 只用于导入阶段；运行时只读取 Nexus Artifact。
- CPU Asset 不依赖 Vulkan 类型。
- Vulkan API 只在渲染线程使用。
- Warm Cache 不得进入无实例的每帧可见性计算。
- Meshlet、Hi-Z 或 Indirect 数据异常时必须回退 Indexed Draw，不能让模型消失。
- 缺失 Material/Texture 使用默认资源；缺失 Model 保留明确状态和日志。
- 磁盘 Artifact 清理与内存 Residency 分开处理。
- 新纹理功能进入 `VulkanTextureSystem`。
- 新可见性功能进入 `VulkanVisibilitySystem`。
- 新模型绘制功能进入 `VulkanModelDrawPass`。
- 不继续把功能状态直接加入 `VulkanRenderer.cpp`。
- 每次代码修改后执行对应构建和测试。

## 9. 建议接手阅读顺序

1. `docs/editor-progress.md`
2. `docs/current-roadmap.md`
3. `docs/architecture.md`
4. `docs/development-guide.md`
5. `CMakeLists.txt`
6. `src/core/EditorRuntimeContext.h`
7. `src/core/ProjectDescriptor.h`
8. `src/core/ProjectContext.h`
9. `src/core/ProjectLoader.h`
10. `src/core/ProjectCreationService.h`
11. `src/core/EditorUserDataContext.h`
12. `src/core/RecentProjectsStore.h`
13. `src/core/EditorCommandLine.h`
14. `src/VulkanApp.cpp`
15. `src/scene/Scene.h`
16. `src/scene/GameObject.h`
17. `src/scene/SceneRenderData.h`
18. `src/assets/AssetManager.h`
19. `src/assets/registry/AssetRegistry.h`
20. `src/assets/artifact/PersistentArtifactRegistry.h`
21. `src/assets/import/ModelImportService.h`
22. `src/assets/import/AssimpMeshImporter.h`
23. `src/assets/artifact/ModelArtifact.h`
24. `src/rhi/vulkan/VulkanTextureSystem.h`
25. `src/rhi/vulkan/VulkanVisibilitySystem.h`
26. `src/rhi/vulkan/VulkanModelDrawPass.h`
27. `src/VulkanRenderer.h`
28. `src/editor/EditorLayer.h`
29. `src/editor/EditorProjectPanel.h`

## 10. 交接判断

当前最重要的不是继续增加孤立功能，而是：

1. 完成 GameObject 复制、Reparent 和组件属性的 Undo/Redo 接入；删除已完成。
2. 完成 Scene、资源引用和 Hub 双项目隔离回归。
3. 用固定真实资产集和 Release 场景继续验证模型、纹理及大模型稳定性。
4. 收敛 Renderer 子系统边界，并保持文档、Artifact 版本和测试同步。

## Reparent 收敛状态

- `ReparentGameObjectCommand` 已接入 Hierarchy 上方/主体/下方与 Root 空白落点。
- 已支持 Root/兄弟排序、跨 Parent、Keep World/Keep Local 和多次 Undo/Redo。
- Scene/Project 切换、对象或 Parent 删除、循环与 NoChange 均安全拒绝或清理历史。
- Reparent 后通过 Scene mutation 入口更新移动子树 Transform、Model Bounds、
  RenderProxy、SceneRenderData、Picking、Visibility 和 Scene 脏状态；无关 Model
  Instance generation 保持不变。
- Scene v5 显式保存 Parent、Root/Children 顺序和 Local Transform；旧 Scene
  按文件出现顺序稳定迁移。World Transform 不作为权威数据重复保存。

数字孪生前期应优先保证节点层级、资源引用、场景交互、大模型稳定显示和可诊断性。完整 PBR、任意多 UV 和 BC 压缩可以根据项目数据需求后置。

## 连续编辑生命周期

- Transform 数值输入、Camera/Light、GameObject Name、Hierarchy Rename 和 Gizmo
  Move/Rotate/Scale 使用同一 `EditorEditSession` 规则。
- 对象/Component 删除、Selection 或 Scope 改变、模态窗口、Play Mode 和 Shutdown
  不会遗留 Editing 状态。Trace 汇总 Began、Committed、Cancelled、NoChange、
  InvalidScope、DuplicateCommitPrevented；高频 Preview 不进入普通 Console。
- 自动合并使用完整稳定身份及限定窗口；不同对象、属性、来源和命令类型不合并。
  Create/Delete/Duplicate/Reparent 默认禁止自动合并，Save 和结构命令形成边界。

## Scene Revision 审计完成

- Inspector、Gizmo、Hierarchy、结构、Name/Active、组件属性和资源引用编辑均走命令栈。
- 标题栏星号与未保存确认只查询 SceneRevisionState；Save 保留历史，Save As 和 Scene
  切换清空历史并释放快照。
- 旧 Scene 迁移通过 external mutation 标记待保存；Runtime Model/GPU/Chunk、Missing、
  Bounds、Picking 和 Visibility 更新不会污染 Modified。
- Project UUID、Scene Identity/Generation 与异步 Request/Operation Token 隔离旧结果。

## Scene Undo/Redo 最终覆盖状态（2026-09）

已接入统一 `EditorCommandStack`：Transform Inspector、Gizmo Move/Rotate/Scale、Name、
Active、Camera FOV/Near/Far、DirectionalLight Color/Intensity、MaterialRef、MeshRef、
ModelRef，以及 Create、Delete、Duplicate、Reparent、Root/兄弟排序和完整父子子树恢复。
Hierarchy、Inspector、Selection、Picking、Bounds、SceneRenderData、RenderProxy 与
Visibility 使用现有 Scene mutation 通知同步，不维护第二套缓存路径。

ModelComponent 与 MeshRendererComponent 当前没有资源引用之外的普通可编辑持久属性；
Camera Projection/Orthographic、组件级阴影和 Double Sided 也尚不存在。上述项目不是
遗漏接入，而是当前数据模型/Renderer 尚未提供对应属性。

资源引用历史只保存 UUID。Missing Material 使用默认材质；Missing Mesh 保留 UUID 并
进入无旧 Mesh 的安全状态；Missing Model 保留 GameObject/ModelComponent/UUID，不伪造
Runtime Instance。资源移动或改名按 UUID 继续解析，Reimport 使用当前 Artifact；旧
Asset/Model/Mesh/Texture/GPU/Chunk 异步结果由统一请求身份判定为
`AsyncResultExpired`。运行时回收继续使用 Unreferenced、Retired、Warm Cache 和
Timeline/Fence，不同步销毁 GPU 使用中的对象。

Project Asset 文件创建、删除、移动、改名、`.meta` 和 Reimport 不支持 Undo，也不会
进入 Scene 历史。Scene Undo 仅恢复引用身份，不恢复磁盘文件。

Parent 丢失策略已固定：Delete/Duplicate 的快照恢复降级到 Scene Root，并返回带诊断的
Success；Reparent 和 Create 严格拒绝缺失 Parent，不部分修改层级。恢复前统一检查
Snapshot 完整性及全部稳定 GameObjectId 冲突。

历史默认上限 256 条、默认快照预算 64 MiB且可配置。超限从最旧项淘汰，Redo 清空立即
释放；超预算单命令执行但不记录，并提示不可撤销。Failed、Cancelled、NoChange 不计入
历史。Trace 记录 Undo/Redo/Merged/Dropped Count 和 Snapshot Bytes。

## Component Add/Remove 阶段完成（2026-09）

- 稳定 ComponentDescriptor、依赖/互斥/重复约束和类型安全 Snapshot 已完成；Transform
  始终不可重复添加或删除。
- Camera、DirectionalLight、MeshRenderer、Model 支持 Add、Remove、Undo、Redo；
  Snapshot Bytes 计入历史，Failed/Cancelled/NoChange 不入历史。
- Inspector Add Component 支持搜索、分类和不可用原因；标题菜单 Remove 只提交命令，
  Undo/Redo 后 Drawer 从真实组件集合立即刷新。
- Camera/Light Generation、活动选择、Scene/Game View、Picking 和无灯光回退已同步。
- MeshRenderer RenderData、Bounds、Picking、Visibility、资源引用、Missing 与缓存生命周期
  已同步。Model Remove 进入 RuntimeDetach，Undo 仅按 UUID 建立新异步实例请求。
- 异步 Model CPU Load/GPU Upload 提交验证 Project、Scene、GameObject、Component/Property、
  Asset UUID、Request Generation 和 Artifact Generation，旧结果返回 AsyncResultExpired。
- Scene v5 保存真实多组件集合、持久属性和资源 UUID，不保存 Runtime/GPU 状态；重开后
  稳定 ID、组件集合和 Missing UUID 保持一致。
- Save 保留历史；Save As、Scene/Project 切换与 Shutdown 按 Scope 规则清理交互和历史。
  命令析构不访问已释放的 Scene、Asset 或 Renderer。

当前 CMake 注册 99 项测试，最近一次 Debug `NexusEditor` 构建及全量 CTest 为 99/99。
下一阶段保留完整多选组件编辑、Prefab、组件创建参数 UI，以及真实 GPU/超大模型压力回归。

## Play Mode 生命周期阶段完成（2026-09）

- 完成 Play 身份模型、状态机、Enter Preflight、Authoring/Editor Snapshot 和候选 SceneState。
- Enter 冻结 Authoring CommandStack；Runtime 修改不进入历史或 SceneRevisionState。
- Pause/Resume/Step 使用独立接口，双 View 每帧只产生一次 Runtime Tick。
- Stop 分为当帧屏障和下一安全帧事务恢复，恢复 Revision、Scope、Undo/Redo 与 Selection。
- Model CPU Load/GPU Upload 校验 RuntimeEpoch 和 PlaySessionGeneration；Texture、Chunk Demand
  与 Runtime Reference 在 Scene 恢复或生命周期切换时通过现有 Generation/所有者路径收敛。
- Project Close 与 Editor Shutdown 先阻止新请求、取消 CPU/Texture/Chunk 工作并安全 drain 已
  提交 GPU Upload，再释放 Play Snapshot、历史、Scene、Asset 和 Renderer。
- Renderer 恢复通知只包含稳定身份和 Generation，并重置 Scene/Game Hi-Z 与 Visibility 历史。

### Runtime Behavior 最终回归

- `RuntimeBehaviorWorld` 已接入单一 Runtime Tick，覆盖稳定生命周期、父级 Active/Enabled、
  Pause、Resume、固定 Step、错误隔离、性能统计和 Stop 逆序清理。
- 已实现内置 C++ `Rotator`、`Mover (Built-in Validation)` 与
  `Spawner (Built-in Validation)`。Mover 使用 Game View 输入快照；Spawner 只通过稳定顺序的
  Runtime Mutation Queue 创建 RuntimeOnly 对象。
- Runtime 创建/删除、Active 和 Transform 修改不进入 Undo/Redo，不推进 Authoring Revision，
  不标记 Scene Dirty；Stop 事务式恢复进入 Play 前的 Scene、Selection、Scope 与历史。
- Pause 不冻结编辑器 UI、渲染、异步资源收尾、GPU Timeline 或 Retired/Warm Cache 流程；
  双 Scene/Game View 不会重复 Tick。
- Missing Behavior 被保留但不实例化；单个 Behavior 回调错误不会阻止其他实例或导致崩溃。

该历史阶段仍不包含运行中无缝热重载、C# 调试器、物理世界、独立 Runtime Player，以及
“退出 Play 时应用 Runtime 修改”功能；Stop 始终恢复进入 Play 前的 Authoring 数据。
## Script runtime boundary

- Added language-neutral Script runtime/module/factory contracts and safe instance handles.
- Added persistent `ScriptComponent` identity data with non-serialized runtime state.
- Added lifecycle adapter and generation-expiry validation using a Fake Runtime.
- Script identity/properties participate in Component/Authoring snapshots,
  subtree clone and `.scene` save/load; Inspector reports Missing/Failed state.
- C# behaviors now use the same RuntimeBehaviorWorld as built-in C++ behaviors; Roslyn compilation,
  CoreCLR hosting, managed type/instance dispatch and Stop-boundary reload are integrated.

## Directional shadow data/view foundation

- DirectionalLight now stores validated CastShadows, Strength, Bias,
  NormalBias, Distance and 1024/2048/4096 Resolution values.
- Snapshot, Scene save/load, old-Scene defaults, Inspector command editing,
  Undo/Redo, Lighting Generation and Shadow Settings Generation are connected.
- CPU-only DirectionalShadowViewBuilder produces stable view/projection,
  WorldToShadow, frustum, coverage and texel size with texel snapping.
- Vulkan shadow-map allocation, depth pass, sampling and lighting integration
  are intentionally not implemented in this stage.

## Asset Preview acceptance audit (2026-09-12, historical; superseded below)

- Completed: typed preview contracts, registry, asynchronous service, request
  coalescing, four-level priority, LRU entry/CPU/GPU budgets, per-frame upload and
  render gates, project/generation isolation, stale rejection and retired-handle
  handoff.
- Completed: CPU PBR Material sphere provider, lowest-complete-LOD Model provider,
  isolated Vulkan preview target allocation, Project visible-row query logic and
  Asset Inspector placeholder/interaction path.
- Verified: Debug `NexusEditor`, 108/108 CTest, package resource audit and a
  Validation Layer startup without validation messages.
- Not accepted visually: the executable does not own/pump/publish the preview
  service, TexturePreviewProvider is absent, and the Vulkan layer does not yet
  upload preview pixels or record Model preview draws. Real Project thumbnails
  and Inspector images therefore remain unavailable.
- Future preview types not implemented: dependency graph, animation, audio,
  Shader and Scene thumbnails. Current work is not a production Asset Browser.

## Project tree/grid final acceptance — 2026-09-18

### Implemented and inspected

- ProjectPanelState owns directory navigation, stable asset identities, range anchor,
  search and thumbnail size. Project selection does not overwrite GameObject selection;
  Inspector explicitly chooses its display source.
- Toolbar navigation/search, directory-only left tree, adjustable split and right
  virtual grid are connected. Versioned ProjectDirectoryDisplayList is reused until
  current-directory generation/search changes; the grid introduces no recursive scan.
  Existing background full Refresh remains available.
- AssetGridLayout clips rows; AssetCell and preview queries run only for visible cells.
  One cell hit region covers image/name; aspect fit, fixed name area, UTF-8 labels,
  ellipsis, tooltip and themed hover/selection feedback are shared.
- Interaction controller routes single/Ctrl/Shift selection, blank clearing, directory
  double-click, existing resource opening, context menu and existing rename/drag paths.
  Hidden-by-search selection is retained; actual deletion clears invalid identities.
  Unsupported batch actions are disabled. Existing Material/Model/Scene payloads are
  reused; independent Mesh drag/rename capabilities are not invented.
- Project and Inspector share the application-owned AssetPreviewService/providers,
  with separate size/settings keys and Inspector priority. Texture uses real pixel
  upload, Material uses an approximate CPU PBR sphere followed by the same upload,
  Model uses independent GPU indexed offscreen drawing and minimum complete LOD.
  Inspector big previews and existing model orbit/zoom/reset are connected.
- CPU/GPU session and request checks reject obsolete results. Moves retain UUID
  identity; deletion/Reimport invalidate results. Handles/descriptors/targets retire
  after their last GPU use; normal-frame retirement is bounded. Closing stops requests
  before releasing project state. Preview is not Scene visibility or Active Model Demand.

### This acceptance run

Debug NexusEditor build succeeded. All 16 relevant CTest cases passed. Actual GPU
Texture upload/sampling and Model offscreen indexed drawing ran (not skipped):
validation errors = 0 for both. Model fixture recorded 2 draws / 2 triangles and
506 red + 506 green output pixels. The Vulkan loader separately reported two missing
Steam layer JSON files; this is not a warning-free machine configuration.

Large-directory fixture: 10,000 real temporary files; 120 cached scrolling queries;
960 px width / 600 px viewport / 64 px thumbnails; maximum 66 visible cells;
1 list rebuild and 120 list cache hits. Initial display-list build = 515.487 ms;
cached list query + layout = 0.018225 ms/frame (Debug, single run, concurrent tests).
These are CPU fixture measurements, not real editor UI/frame or preview-cache timing.
The test cleans up its own temporary directory.
Actual editor GridBuildMs and PreviewCacheHit during large textured-directory scrolling
remain unverified; runtime Trace already records these counters. No task-storm claim
is made for an unobserved user session.

### Remaining limits and manual acceptance

Automated contract/GPU fixtures do not validate real Project/Inspector presentation,
industrial-model completeness, mouse/keyboard routing, Hub project switching or full
Editor shutdown. These remain manual checks, not silently accepted functionality.
The model preview owns preview geometry buffers rather than fully sharing all Scene
GpuMeshCache geometry. Material texture dependency invalidation conservatively folds
registered texture generations; a precise reverse-dependency index remains future work.
The legacy material picker still has its own scan/I/O behavior; it is not the grid
display-list or preview query path. Final shutdown uses the existing device-safe drain,
not a claim of fully asynchronous shutdown. This is not a complete production Asset Browser.

Manual checklist:

1. Check narrow/wide toolbar, breadcrumbs, Back/Forward/Up, split resize and directory tree.
2. Keep a Cube selected; navigate/select Project assets and return to GameObject Inspector.
3. Check single/Ctrl/Shift/blank selection, search-hidden selection, double-click once,
   right-click on selected/unselected assets, supported rename and existing drag targets.
4. Scroll a large real directory; record TotalAssetCount, VisibleCellCount, GridBuildMs,
   DirectoryListRebuildCount/CacheHit and preview cache/task counters from Trace.
5. Check real Texture, Material sphere and small/industrial Model thumbnails, loading,
   missing and failure states; verify Inspector uses a larger preview.
6. Rapidly switch assets; orbit/zoom/reset Model preview; hide/collapse Inspector.
   Confirm no wrong-asset image and no Scene Modified/Undo change.
7. Delete during Texture upload / Model render; Reimport Material/texture dependencies;
   rename/move through supported operations and check UUID continuity.
8. Switch Project A/B, close/reopen, evict/replace previews, then shut down after GPU work.
   Inspect Validation/Trace for stale publication, premature destruction and errors.

Model Mesh/Material subasset expansion is explicitly a later stage. No unsupported
subasset hierarchy/data is fabricated. Dependency graph, animation, audio, Shader
and Scene preview types are also outside this acceptance.
## Project page comparison and regression — 2026-09-19

This pass used the local Infernux `ProjectPanel.cpp` implementation and its
1245×653 repository demo screenshot as the reference. The live Nexus Editor
was observed at 856×512 and 1707×1021; a live Infernux editor with identical
DPI, window and directory content was not available. Therefore pixel-for-pixel
parity is **not verified**.

The Nexus Project page now follows the reference structure: a single `Path:`
label, directory-only tree (200 logical px when space permits), right-side
64 logical px grid, and `[..]` inside the grid. Back/Forward/Up, search and
nonfunctional View controls were removed. Project-only styling sets the gray
surface, 12×8 grid padding, 14 px tree indent, 64 px aspect-fitted image,
single-line centered filename without extension, Project-only gray surface,
neutral hover overlay and
2 px red selection outline. Layout scales for DPI and keeps a usable one-column
grid in a narrow panel. Refresh/Import remain in the existing context menu.
This does not change the global theme.

One AssetCell input region covers image and label. The interaction controller
uses stable UUID/path identity; release (not press) selects, a drag release
does not select/open, a second release on the same item within 0.4 s opens
once, Ctrl toggles and takes precedence over Shift, and Shift uses the current
primary asset in the current list order. Selected-item right-click preserves
the selection. Model/Scene rename now edits the inline name area through the
existing deferred file-operation path; unsupported batch operations and model
Mesh/Material subasset expansion remain absent. Project selection does not
change GameObject selection. No new preview/asset architecture was introduced.

Live Nexus observations: Texture images, Material CPU-approximation sphere,
Model GPU thumbnail and the corresponding larger Inspector Material/Model
previews were visible and Ready. The Project tree opened the Model and Material
directories. This is visual evidence for the observed assets, not a proof for
every texture, industrial model, drag/drop destination or directory size.

Build: NexusEditor Debug succeeded. Relevant CTest: 17/17 passed, including
Project state/layout/cache, preview service/providers and real Texture/Model GPU
fixtures. GPU Validation fixtures recorded zero validation errors; the Vulkan
loader also reported two missing optional Steam JSON manifests. The live
Nexus startup log enabled VK_LAYER_KHRONOS_validation. Full live Editor
shutdown could not be completed because window automation detected user input;
do not infer a clean shutdown from the fixture tests.

The 10,000-file CPU fixture remained one display-list build and 120 cache hits
over 120 scrolling queries, with at most 66 visible cells. Live small-directory
Trace showed 2 total/2 visible cells, 1 preview cache hit, and roughly
0.35–0.74 ms GridBuildMs samples; list rebuild count held at 4 while cache
hits increased from 6716 to 7556. These observations do not establish live
10,000-item GPU/preview behavior. Grid rendering still uses the existing
ProjectDirectoryCache and only queries previews from clipped visible cells.

Still unverified in live UI: comparable Infernux screenshot at the same DPI,
Ctrl/Shift selection, inline rename, resource drag/drop, delete, Reimport,
project switch, large-directory scrolling, handle replacement/eviction and
full Editor shutdown. Deletion/Reimport were not run on the user's project.
The GPU fixtures exercise deletion during submitted upload and Model indexed
rendering/retirement, but cannot replace those UI/lifecycle checks.

The Infernux runtime PNG icons and PingFang font have no adequate per-asset
provenance for Nexus redistribution; they were not copied. Nexus keeps
centralized text placeholders and its licensed Inter font. Independent model
Mesh/Material subasset enumeration/expansion is a future data-model task.
Nexus does not claim Infernux's complete asset creation, clipboard, prefab or
subasset workflow.

## Prefab MVP 最终回归（2026-09-22）

已完成的代码与自动化范围：`.prefab` 创建/往返与 Registry 识别、Project 实例化服务、
多个实例稳定 ID 隔离、Prefab 更新三方合并、属性覆盖优先级、Revert All、Unpack、
Undo/Redo、Scene 保存重开、Missing Prefab/资源 UUID、Model Runtime Reference、项目生命周期、
Play/Stop Authoring Snapshot 恢复和 Runtime Behavior 清理。Prefab 更新按属性合并，同一组件中
已覆盖字段保留，其他未覆盖字段仍可跟随资产更新。

本次 `NexusEditor` Debug 构建成功。相关 11 项 CTest 全部通过：PrefabData、
EditorCommandStack、AssetRegistry、ModelRuntimeResourceReference、EditorProjectLifecycle、
PlayModeIdentity、EditorPlayModeController、SceneRestoreTransaction 以及三组 RuntimeBehavior
测试。Debug Editor 已启动且窗口保持响应。

当前自动化环境未暴露原生窗口输入，因此以下真实 UI 操作标记为 **未验证**：从 Project
拖入真实 `.prefab`、两个实例材质覆盖的可视结果、Inspector Revert/Unpack 点击、资源移动/
删除期间的实时 UI、真实 Model Loading 中删除、Project 切换、连续 Play/Stop 画面以及带
GPU 工作的 Editor Shutdown。自动测试结果不能替代这些手动项目验证。

明确边界：不支持嵌套 Prefab、Variant、Apply To Prefab、组件增删覆盖和节点结构覆盖；
Project 磁盘 Asset 的创建、删除、移动、改名和 Reimport 不属于 Scene Undo。

## Save As Prefab 闭环验收（2026-09-27）

已接通 Hierarchy 右键“保存为 Prefab”和 Hierarchy GameObject 拖入 Project 有效目录/网格
空白区域两个入口。二者复用同一 `PrefabCreationService`、原子文件发布、增量 Registry/
DirectoryCache 提交和源对象关联流程。源子树完整保存稳定 PrefabNodeId、层级、兄弟顺序、
持久组件与资源 UUID；源对象原地成为第一个实例，不改变 GameObjectId、Parent、Transform、
Selection 或组件，初始 Override 为空。Project Prefab 拖回 Scene 支持多个独立实例，实例化、
Revert 和 Unpack 使用现有 Scene 命令历史；创建磁盘 `.prefab` 本身不属于 Scene Undo。

失败契约经测试覆盖：构建/序列化失败不产生部分结果；临时文件失败或重新加载验证失败不
发布最终文件；重复 AssetUuid 被拒绝；Registry 提交失败保留已发布文件并给出 Refresh 修复
路径；源对象关联失败回滚关联状态且不删除文件；损坏映射不会留下半关联实例。中文路径、
唯一重名、Missing UUID、Scene 保存重开、项目生命周期、Play/Stop 恢复和 Runtime Resource
生命周期均纳入自动回归。

本次 NexusEditor Debug 构建成功，全量 CTest `119/119` 通过。当前自动化环境无法驱动原生
Windows 文件选择窗口或真实鼠标拖放，因此右键文件窗口、Hierarchy -> Project、Project ->
Scene、Inspector Revert/Unpack 的真实点击，以及带在途 GPU 工作的项目切换/Editor Shutdown
仍标记为 **未手动验证**。自动测试不能替代上述系统 UI 与拖放验收。

明确未实现：Apply To Prefab、Nested Prefab、Prefab Variant、组件增删覆盖和节点结构覆盖。

## C# Script MVP 最终验收（2026-09-29）

已实现：C# 编译、ScriptComponent 绑定、生命周期、Inspector 属性、保守重载、错误诊断。
自动测试覆盖 DotNetHost、NativeManagedBridge ABI、编译成功/失败、Asset UUID、Script Manifest、
类型发现、属性序列化、生命周期顺序、Pause/Step/Stop、Runtime Mutation、Missing Script、
Managed 异常、Generation 过期、collectible AssemblyLoadContext 卸载、Scene/Project 隔离、
Shutdown 与安装布局。

验收结果：NexusEditor Debug/Release 构建成功；完整 Debug CTest `128/128` 通过；Release Managed
构建 0 警告/0 错误；正式 ZIP 安装布局校验通过。正式包在非项目工作目录执行 `--help` 成功，
包内私有 Microsoft.NETCore.App 10.0.9 和 ScriptCompiler 可独立启动。Debug Editor 打开真实项目
后窗口恢复响应，并通过正常窗口关闭路径安全退出。

本次 Windows 自动化接口没有暴露可控制的原生窗口，因此以下真实 UI 项保持 **未手动验证**：
Cube 自动旋转、输入移动、Pause、Step、Stop 恢复、Inspector 属性、Undo/Redo、保存重启、编译
错误定位、Play 中修改脚本、项目切换，以及正式 ZIP 的完整项目脚本 UI 运行。自动测试不能替代
这些结论。

尚未实现：运行中无缝热重载、C# 调试器、任意 NuGet、Native AOT Player、Python 后端、脚本沙箱。
## Input Action final acceptance — 2026-09-30

Implemented and connected:

- GLFW Keyboard/Mouse double-buffered input and focus/cursor reset.
- Central Editor, Scene View, Game View and Runtime routing.
- Button, Axis1D, Axis2D, Action Map, Action, Binding and 1D/2D Composite runtime.
- UUID-backed `.input` serialization, Registry identity, asynchronous reload and
  Project isolation.
- Three-column `.input` editor with save/discard/cancel and dirty state.
- Immutable Native/Managed snapshot plus C# name and UUID-reference queries.
- Pause/Step edge isolation, Play/Stop generation invalidation, empty-input fallback
  after asset deletion and rate-limited performance Trace.

The default Gameplay/UI definition is generated only when the user creates an
Input Action Asset. A pre-authored valid `.input` is intentionally not copied into
the Empty project or Editor package because it would embed a fixed ProjectUuid and
AssetUuid and pollute every new project. The creation service generates fresh stable
identities and publishes the normal Project asset event.

Automated acceptance covers 1000 Actions, repeated name queries, Chinese project
and asset paths, ProjectA/ProjectB isolation, reload/deletion generations,
Play/Stop loops, Pause/Step routing, focus loss, cursor capture, Native/Managed ABI,
C# safe defaults and Script assembly lifecycle. Real Play/Pause/Step/Stop and
Scene/Game View focus behavior must still be confirmed in the live Editor checklist;
automated tests are not presented as manual UI evidence.

Not implemented: Gamepad, Touch, XR, local multiplayer device pairing, runtime
rebinding UI, Tap/Hold/MultiTap, input recording/replay, vibration, or a complete
Unity PlayerInput equivalent.

Final automated run: NexusEditor Debug and Release builds succeeded. The same
8-test Input/C#/ABI group passed in both configurations (16 configuration-specific
runs total). It includes the managed Script tests, native/managed ABI, C# Runtime,
Input Core/Router, Action evaluation, `.input` serialization/Registry/Generation,
and Input Actions editor model. The Release distribution ZIP built successfully;
its layout verifier found the Editor, private managed runtime, ScriptCore/Host and
Empty project template resources. `NexusEditor.exe --help` ran from the staged
package. There is intentionally no static `.input` in the package: default content
is generated with fresh Project/Asset/Map/Action/Binding identities only when the
user chooses Create Input Actions.

Manual checklist still requiring a controllable Editor window:

1. Enter Play with Game View focused; verify Gameplay actions and no Scene-camera motion.
2. Focus Scene View; verify camera input and no Runtime action delivery.
3. Pause while holding an input, release it, resume, and confirm no delayed edge.
4. From Paused, Step repeatedly and confirm one snapshot/tick per click.
5. Stop, Play again, and confirm the previous session's held/pressed state is absent.
6. Hide/collapse Game View and resize it to zero; confirm Runtime receives neutral input.
7. Lock the Game View cursor, move outside it, then lose window focus; confirm unlock/reset.
8. Modify/Reimport/delete the active `.input`; confirm reload or one empty-input warning.
9. Open Project A then Project B with similarly named assets; confirm complete isolation.
10. Close the Project and Editor while input/script work is active; inspect Trace for stale access.

The current automation environment exposed no controllable native Editor window, so
the ten items above are explicitly **not manually verified** in this run.

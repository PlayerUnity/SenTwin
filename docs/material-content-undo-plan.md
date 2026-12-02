# SenTwin 材质内容 Undo/Redo 方案

2026-12-02，源码审计、实施设计及首版交付。以下审计段记录改动前的基线，当前用法和实现边界见文末。
接续[材质工作流](material-workflow-integration.md)、[即时预览](material-live-preview.md)、
[原子保存](material-asset-creation-save.md)、[Missing 与失败恢复](material-failure-safety.md)和[当前 .mat 格式](material-format.md)。
逐帧保存、CPU 预览和仅 Mesh 更新属于早期记录，不是当前基线。

## 当前路径与缺口

| 链路 | 当前源码证据与影响 |
| --- | --- |
| [AssetInspectorPanel](../src/editor/AssetInspectorPanel.cpp) → [AssetInspectorActions](../src/editor/AssetInspectorActions.cpp) → [EditorLayer](../src/editor/EditorLayer.cpp) | 控件发值意图；拖动实时显示、结束提交、Escape 或退出取消；贴图选择异步就绪后应用。Project 端检查作用域、路径、选择和 Preview Key。Name 会联动文件改名。 |
| [MaterialAssetEditCoordinator](../src/editor/MaterialAssetEditCoordinator.cpp) | Before 和当前值属于活动字段；committed 是首次保留草稿时的基线，不是历史游标。保存成功擦除条目，失败才留草稿/错误。不能把原 find() 改成只要有历史便返回“有草稿”。 |
| [EditorProjectPanel](../src/editor/EditorProjectPanel.cpp) → [MaterialAssetSerializer](../src/assets/MaterialAssetSerializer.cpp) | 保存重新解析当前来源并重读 UUID；相同内容不写。否则同目录排他临时文件、写/flush、复读校验、平台原子发布。**没有比较编辑基线与当前磁盘版本**，同 UUID 的外部更新可能被覆盖。Name 另经 Project 文件操作，可能内容已写而移动失败。 |
| [AssetManager](../src/assets/AssetManager.cpp) → [Scene](../src/scene/Scene.cpp) / Preview | 同 UUID 就地更新共享材质、单调推进发布代际并合并 UUID 通知；Scene 消费通知更新 Mesh/Model 派生值，小图和 Inspector 球用同一预览链。Registry 增量/Refresh 自身也能发布磁盘值；已知 Parse Failed 和真正删除有不同含义。 |
| Scene 绑定与关闭 | [材质槽绑定](material-binding-workflow.md) 走 SceneCommandStack；Project 关闭有 Review/Discard/Cancel，强制 teardown 尝试 Library 恢复。已保存历史不能被当成待保存草稿。 |

## 两条历史和首版范围

- **Scene Undo**只改 GameObject 或稳定 Model 槽的 MaterialRef UUID，含清除、继承和 Missing 引用恢复。恢复一个 UUID 后读取该材质**现在**的共享内容，不改资产历史。
- **材质内容 Undo**只改当前项目、当前选中独立 .mat UUID 的作者内容，不写 Scene/Prefab、不产生 Scene 命令或 Revision。两个对象共用 M，Undo M 后两个都更新；显式创建副本仍为独立 UUID，不隐式复制或另存对象副本。
- 不撤销创建、删除、移动、改名、源模型/纹理 Reimport，不编辑导入的只读 .material 或内部 Default/Missing。**Name 一律排除**，因为已联动文件名；Play 下作者资产仍只读。

### 值、身份和容量

在原协调器中增加专用 MaterialContent 值投影，不设计通用资产文档框架。Before/After 保存 Base Color/Opacity、Metallic/Roughness、Alpha/Cutoff/双面、Vertex Color 配置、线性 Emissive 颜色/强度、Normal/AO Strength，以及各贴图语义、Texture UUID、UV Set、完整 UV 变换与出现在作者格式中的绑定参数。隐藏但有效的参数（如非 Mask 的 Cutoff）也保留；一次 MR 布局切换引起的多槽更动为一条原子历史。Name、只读兼容 texture_slot 与 source_version 留在当前合法封套；不由重放恢复。不按最终 GPU 外观、预览哈希或浮点容差合并作者值。

轨道键为 ProjectUuid + Project 生命周期 token + MaterialUuid。Undo/Redo 意图携带预期游标修订和当次选择会话，不能从迟到的 Picker、Preview Key 或旧选择获得权限。路径仅在执行/保存边界经 Registry 重新解析，校验可编辑、登记类型、唯一有效 UUID 及 Assets 根；路径不作快照身份，不兜底写旧路径。历史不存 Scene/组件/Asset 指针、GPU Handle 或任何预览产物。

初始预算建议：每 UUID **32 步**，每项目 **128 条轨道 / 8 MiB**（快照、字符串、保存锚点均计入估算）。按操作/事件维护字节计数；先裁可达区间端点的旧步，项目超量优先淘汰最久未用的干净非活跃轨道。当前值、活动 Before、仍需要的已保存锚点和失败/冲突草稿不丢弃；若无法腾出空间，在接受编辑前显式拒绝并提示先处理草稿，不能静默修改却不给 Undo。数值是首版策略，不是实测。

| 生命周期 | 规则 |
| --- | --- |
| 切选择 / 隐藏 Inspector / 同项目切 Scene | 取消未结束字段，使 Picker 与贴图迟到意图失效；保留已提交历史、保存锚点和失败草稿，回选只恢复该 UUID。 |
| 移动 / 改名 | 证实同 UUID 连续移动且内容未变化则保留历史。内部成功改名更新合法封套、路径解析和磁盘锚点，但不入内容栈；无法确认连续性的外部变更不继承旧历史。 |
| 材质删除 / 已观测身份失效 | 撤销该 UUID 重放及保存权限，清除其可重放历史；不复活文件，原绑定保留 UUID 走 Missing。已确认未保存值可保留为仅恢复的草稿。重新出现开新轨；Parse Failed 不是删除。 |
| 项目切换 / 正常关闭 | 先取消活动字段，未保存/冲突草稿走原 Review/Discard/Cancel；取消关闭不清历史。真正关闭清会话历史和票据，即使重开同 UUID 也不恢复堆栈。 |
| 强制 teardown | 复用 Library/MaterialRecovery，仅导出未保存作者值和原 UUID，不保存堆栈或写 Assets/Registry；落盘失败沿原诊断，不承诺断电恢复。 |

## 状态与保存规则

- **编辑中**：活动手势持 Before 与临时显示值。Enter、释放、合法离焦或离散动作才确认，Escape 恢复 Before，并恢复原有失败草稿状态。活动手势期间禁用资产 Undo/Redo，不靠按钮隐式提交。
- **已确认历史**：Before/After 和游标记录作者确认过的选择，包括写盘失败的操作。一次有效手势产生一步，分叉丢弃旧 Redo；无变化、预览、保存重试和 Refresh 不入栈。
- **命令修订**：追加、重放、换基线和轨道注销都推进会话内的单调修订；Undo 不使用历史步号当新票据。即使 A→B→A 的值恰好相同，第一次 A 发出的迟到意图也不能应用到第二次 A。
- **已保存锚点**：最后一次成功写出的内容/磁盘版本（初次为经过验证的磁盘基线），即使对应历史步被裁剪也可保留。未保存为已确认值与锚点的比较，不是游标、资源代际或手势是否激活。保存状态单列已对齐、待保存、Save Failed、External Conflict、不可用，与资源层 Missing/Parse Failed/Texture Missing 正交；错误绑定相应历史修订。

| 操作 | 规则 |
| --- | --- |
| 合法字段结束 / 离散赋值 | 确认一步，经同 UUID 原共享发布更新，尝试原保存一次；无逐帧写盘。 |
| Undo / Redo | 重验作用域、文件身份和游标后只移动到相邻值，经同一共享路径立即发布，尝试自动保存一次。普通写盘失败仍保留目标显示和新游标；旧文件和锚点不变，可显式 Retry，不新增历史。 |
| 回到已保存值 | 验证磁盘仍是预期版本后无实际写入、无 Modified、不顺带迁移旧格式；旧 Save Failed 不再绑定当前值。发布内容代际单调，不随 Undo 倒退。 |
| Retry / Discard | Retry 只保存当前已确认修订，不入栈。Discard 回到当前合法磁盘值，清受影响 UUID 轨道，不允许 Redo 复活已放弃草稿；不读得源时保留既有 Missing/Parse Failed 规则与最后验证锚点，不写源。 |
| Name 改名 | 先处理同 UUID 的未保存内容；Name 不动历史游标，改名未完成时阻止该材质历史重放。共用磁盘版本检查；若新 Name 已写而文件移动失败，单列“文件名待处理”并按真实幸存路径确认已保存锚点。 |

例：A 已保存，编辑成 B 并保存成功；Undo 到 A 时文件只读。此时画面与游标是 A，磁盘与保存锚点仍是 B，UI 显示 Save Failed。
解除只读后 Retry 尝试保存 A；若改为 Redo 到 B，磁盘仍经核对是 B 则不必写盘，也不再提示 A 保存失败。

重放只校验既有作者值结构与 Serializer 规则，不重复执行“选择新贴图必须 Ready”。历史纹理此刻 Missing、Loading 或重导后不匹配时，
保留原 UUID、按语义默认值并显示原因，不静默清空或 Reimport。新赋值仍用原校验。Undo/Redo 用原 AssetManager/Scene 发布与 Preview；
旧 CPU/GPU Key 不得冒充新结果，GPU 仍由原提交/Fence 退休。无需改 Shader。

## 磁盘换版与原子替换

1. **基线**：在一次受限读中获得源文件原始字节与解析后的同 UUID 作者值。首版可保留原始字节精确比较，不另造哈希服务；
   建议单文件上限 1 MiB，计入预算；超限明确拒绝历史编辑，不截断或重写。mtime/大小是失效提示，不能证明内容没变。
   仅首次取得基线、明确提交/Undo/Redo/Retry、受影响 UUID 的既有通知或显式 Refresh 才读；不逐帧读、不全盘扫描。
2. **保存检查**：在原临时文件准备前比较现存目标，并在实际原子发布调用前再次核对 UUID/期望字节。复用原写入、复读、失败清理。
   历史保存使用明确的“替换已存在的期望版本”入口，不改变普通创建/导入。后续 Windows 实现优先用要求目标存在的替换原语，
   避免最后一次检查后删除又被通用 Replace 建回。已观测缺失、换 UUID 或冲突时绝不降级为 CreateNew。
3. **检测到冲突就拒绝覆盖**：干净轨道接受合法外部值并清该 UUID 旧历史；有未保存值则冻结草稿并停 Undo/Redo/Retry。
   共享显示以合法外部值为准，不可解析则遵循原 Parse Failed 最后有效显示/回退并标注。冻结草稿可显式导出恢复；
   采用磁盘版本须确认放弃草稿并从新基线开轨。无强行覆盖和自动三方合并。先检测到冲突则未结束字段按原规则取消；
   若操作已确认才在保存中发现冲突，保留其结果为冻结草稿。删除单列，不复活资产。
4. **区分自写回声**：记录实际写入的字节/修订，仅确认是同一次本地写入的事件才视为回声。
   EditorProjectPanel 处理增量事件，AssetManager 也可能先从 Registry 重读发布磁盘值；在原主线程事件交接、对应 Scene/Preview 消费前核对来源，
   避免迟到自写把更新的未保存值压回旧值。贴图 Artifact 重导/变更只更新依赖与预览，不推进 .mat 保存锚点或内容历史。
5. **不承诺跨进程条件原子性**：同一宿主串行本地 UUID 保存；外部进程不遵守本地锁。最后比较与平台原子替换之间仍有竞争，
   不是文件系统 compare-and-swap。发布后若观察到与预期不同的内容，保留草稿报冲突，不盲目重写。
   无法保证检测到恰好在这段窗口内发生且被替换覆盖的写入；首版不引入跨进程锁或文件监控。

## 实施文件与测试矩阵

1. **纯值历史**：MaterialAssetEditCoordinator.h/.cpp 和 MaterialInspectorWorkflowTests.cpp。只接作者值、范围和结构化结果，无磁盘、Scene 或 GPU 所有权。
2. **磁盘与事件**：MaterialAssetSerializer.h/.cpp 增加同缓冲验证和可选条件保存；EditorProjectPanel.h/.cpp 接路径、版本、改名与关闭。
   AssetManager.h/.cpp 仅补原事件/缓存交接缺口，不建新库或监控。先用现有真实 .mat 文件夹具证明安全边界。
3. **Inspector 接线**：AssetInspectorPanel / AssetInspectorFrame / AssetInspectorActions、InspectorPanel、EditorLayer::draw_inspector 与 EditorI18n。
   首版使用本地化“撤销材质 / 重做材质”按钮和禁用原因，不把全局 Scene Undo 自动改路由。已被材质文本控件消费的按键不传播给 Scene。
   重放不要求缩略图 Ready，只要求当前可编辑的合法源身份。复用原 CTest/GPU 夹具，确有新增目标才改 CMake。

| 测试对象 | 验收条件 |
| --- | --- |
| MaterialInspectorWorkflow | 连续拖动仅一次确认/保存；无变化和 Escape 不写；MR 多槽、UV、HDR、Normal/AO 强度；Undo/Redo 分叉、预算裁剪和保护草稿。 |
| MaterialAssetWorkflow / MaterialProjectFileOperation 夹具 | 真实只读/禁止替换时旧文件逐字节不变，逻辑目标/游标保留；Retry 不入栈，退回保存值不写。v1–v4、原 UUID、移动、改名部分成功、删除、另一 UUID 占原路径、清理临时文件。 |
| 同 UUID 磁盘换版 | 同大小/mtime 的不同字节、拖动或 Undo/Redo 前外改、临时文件复读成功后而发布前外改，自写回声不覆盖更新草稿；已检测冲突拒绝写入。另将平台残余并发窗口作为边界记录。 |
| AssetInspectorPanel、InspectorResource / PrefabData | 本地化、按钮禁用、键盘焦点、过期选择/项目票据、关闭门禁；M 被两个 Mesh 和一个 Model 槽共享更新。材质 Undo 不改变 Scene 栈/Revision，Scene Undo 只还原引用并读取 M 的最新内容。 |
| MaterialPreviewProvider、AssetPreviewService、VulkanAssetPreviewRenderer | 小图、大图、Scene/Game 与正式共享值一致；旧 CPU/GPU 结果拒绝，Missing 纹理保留 UUID/语义回退，删除/关闭后不发布，原 Fence 继续负责退休。 |

## 首版使用与实际边界

在 Project 选中可编辑的独立 `.mat`，用 Inspector 的 **撤销材质 / 重做材质**。不提供材质全局快捷键；材质 Inspector 捕获编辑焦点时，
Ctrl+Z/Ctrl+Y 不路由到 Scene，文本字段仍使用 ImGui 自身编辑行为。拖动实时显示、释放才确认；Escape 还原活动前值。
贴图就绪后的一次赋值或清除为独立一步。Name/文件改名、移动、创建、删除和 Reimport 不属于内容历史。项目关闭清历史，切换材质保留各自历史。

[协调器](../src/editor/MaterialAssetEditCoordinator.cpp)保留每 UUID 至多 32 步、每项目至多 128 条轨道和约 8 MiB 历史（含精确源字节锚点）。
保存失败的草稿和已确认游标独立：普通失败仍显示目标值，可重试；回到已保存值仍核对源但不重写。检测到外部换版不自动合并，冻结未保存草稿，
用合法的磁盘内容显示；不能解析时沿用错误/最后有效值。冲突草稿沿用关闭时的检查 / 放弃和强制关闭恢复路径。
[守卫保存](../src/assets/MaterialAssetSerializer.cpp)单个源文件上限 1 MiB；发布前后复查，Windows 使用要求目标仍存在的替换，Linux 使用交换式替换。
仍不提供跨进程 compare-and-swap，其他程序在最后检查和实际替换之间写入的竞争窗口无法完全消除。

[Project](../src/editor/EditorProjectPanel.cpp)复用 AssetManager 同 UUID 共享发布，Mesh/Model 绑定和 Scene Undo/Revision 不变。
旧纹理缺失时保留原 UUID 与现有语义回退；撤销/重做使在途旧预览失效，已完成的旧图若被沿用会明确标记为更新中的旧画面。
不改 Scene/Prefab/Player 格式、Shader、Model Reimport 或 GPU 退休。本轮不要求手动验收。

### 自动验证（Windows Debug）

- 构建通过：`SenTwinEditor`、`SenTwinMaterialInspectorWorkflowTests`、`SenTwinMaterialAssetWorkflowTests`、`SenTwinPbrWorkflowTests` 与 `SenTwinPrefabDataTests`。
- `ctest --test-dir build/sentwin -C Debug --output-on-failure` 分组运行，15 项通过。覆盖拖动与 Escape、贴图赋值/清除与 Missing UUID、各材质分支隔离、历史容量、只读保存、同时间戳外改、控件意图与焦点、共享 Mesh/Model 更新、旧 GPU 预览拒绝、Prefab/Inspector 截图和现有 Vulkan 预览回归。
- 未在 Linux 执行守卫替换测试；未运行真实窗口手验。现有 Vulkan 预览回归与用户视觉验收不是同一证据。

## 保存一致性收尾

落盘与素材通知仍由 Editor 主线程串行发出，实时值不入磁盘。确认后的当前值、已保存锚点和冲突草稿分别维护；
重试只读取最新草稿，迟到的控件结束不再隐式重试。普通失败保留显示值与上一次成功写盘；撤销回磁盘版本会清除待保存状态而不重写文件。

冻结冲突可以显式保留草稿，或确认从磁盘重读同 UUID 并只清这份历史。观察到删除后，即使同字节、同 UUID 文件在事件处理前被重建，也不继承旧历史；
无法从操作事件或源字节区分的外部替换不声称可检测。关闭仍沿用保存、放弃、取消和强制恢复。没有新增跨进程锁或原子 compare-and-swap 承诺。

Build / Build & Run 拒绝未处理的材质修改；正式包只用磁盘作者值，实际暂存文件的 UUID、格式和纹理依赖必须与依赖图吻合。
只支持内容 Undo，不撤销任何磁盘资产操作。工程使用与发布规则见[材质工作流](material-workflow-integration.md)。

### 验证记录与集中手验（待用户反馈）

- 2026-12-02，Windows Debug：SenTwinEditor、SenTwinPlayer 和材质发布夹具构建通过；材质文件、协调器、事件队列、Inspector / Prefab、预览和正式发布分组 CTest 共 11 项通过。真实隔离文件验证了只读失败、旧意图重试最新值、连续撤销/重做、外改保留或重载、按 UUID 移动、删除重建及新会话拒绝旧历史。正式构建阶段注入一次外部贴图 UUID 换版，构建拒绝了不一致的输出。
- 正式发布夹具为 `C:/Temp/mi-e8f2b36f`。打包时模拟 Editor 门禁之外的 Worker，磁盘粗糙度为 **0.36**，失败草稿为 **0.97**；包内 `.mat` 和冷启动 `PlayerSceneSession` 均只读到 **0.36**。纹理依赖可通过包内 Manifest 解析，无需作者工程。
- 独立 SenTwinPlayer 进程从包外目录启动，作者工程及 Library 离线；收到一条 `scene_ready`，关窗退出码为 **0**。包内 **251** 个文件的路径、大小、SHA-256 和修改时间未变。证据为 `C:/Temp/mi-e8f2b36f/Evidence/player-smoke.json` 及同目录诊断、标准输出。不是用户视觉确认。
- 两次从独立 Editor 进程打开同一项目，都加载并渲染 `MaterialWorkflow.scene` 后正常退出；两次都没有改写隔离材质文件，磁盘值仍为 **0.36**。证据为 `C:/Temp/mi-e8f2b36f/Evidence/editor-reopen.json`。

仅在隔离工程 `C:/Temp/mi-e8f2b36f/Project/MaterialWorkflow.project` 集中验收一次：

1. 打开 `MaterialWorkflow.scene`，选中 `Moved/Material.mat`，连续拖动粗糙度并快速撤销/重做，确认共享物体和预览同步，Scene 没有新增未保存标记。
2. 将这一份示例 `.mat` 设为只读再改材质，确认待保存、Build 被阻止；撤销到磁盘值后待保存消失。再造成一次失败，解除只读后点「保存材质」，关闭并重开工程核对磁盘值。
3. 对同一示例材质保留一份失败草稿，再外部修改文件并 Refresh；先选择「保留材质草稿」验证磁盘值不被覆盖，再确认重读，检查旧历史已经失效。若还需看发布画面，只运行该夹具的 `Standalone/SenTwinPlayer.exe`（它对应本记录的 0.36，不会自动反映手验中另行保存的值）。请一次反馈结果。

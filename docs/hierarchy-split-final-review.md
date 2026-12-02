# Hierarchy 独立及依赖治理最终复核（2026-10-22）

本报告只验收 Hierarchy 独立、宿主头依赖治理及已建立的 UI 回归，不实施 Inspector 迁移。
工作区开始和源码探针恢复后均有 914 条历史修改/未跟踪记录，包含品牌迁移及用户业务修改；
没有用 Git HEAD 代替阶段基线，没有覆盖用户修改或操作真实项目资产。

## 结构与权威来源

| 检查 | 本轮实际结果 |
| --- | --- |
| 独立模块 | HierarchyPanel/Controller 的本地 quoted-include 闭包共 106 文件，无 EditorLayer/ImGuiLayer；未发现 friend、宿主 std::function 转发网或万能 Context |
| 独立运行 | SenTwinPrefabDataTests 直接编译 Panel/Controller、真实 Scene/命令及受控 resolver；12 个编译/链接 tlog 中无 EditorLayer.h/.cpp/.obj，不依靠宿主满足依赖 |
| 权威来源 | Selection、CommandStack、EditSession、SceneRevisionState 均仍由原宿主持有；PanelFrame 只在同步 draw 内借用，不存跨帧 frame/对象/组件地址 |
| 修改路径 | Controller 通过原 Create/Delete/Duplicate/Rename/Reparent/BatchReparent/InstantiatePrefab 命令及唯一 EditSession 提交；Panel 不直接写 Scene 后补记历史 |
| 展示/操作状态 | Panel 持搜索、展开、滚动、输入缓冲、拖动预览、Session 观察值；Controller 持锚点、剪贴板值及名称编辑协调值；这些不是第二份 Scene/选择/Dirty |
| 旧路径 | Layer 的 11 个旧 Hierarchy 操作/转发定义及声明已删除；不存在 EditorLayerHierarchy.cpp；菜单和 UI Editor 使用同一 Controller |
| 宿主保留 | 构造/绑定、draw、安全点、Selection/Scope 事件、Session、关闭，以及共享 Registry/Model Artifact/Prefab 发布和现有命令 resolver；不把领域 resolver 误删为旧 UI API |
| 生命周期 | Scope/Scene reset 清 Panel/Controller；Play Enter 先结束原事务再取消交互；Stop 恢复选择后一次 Reveal；关闭先冻结观察值再取消交互；异步模型仍由原生命周期提交 |
| UI 兼容 | Hierarchy 稳定窗口 ID、对象 ID scope、源节点 owner+index scope、搜索/改名/child ID、HierarchyObservation schema 保留；自动窗口 ID/Session/焦点测试与截图共同验证，完整桌面组合仍待人工 |

HierarchyPanelFrame 具有当前面板必需的 Scene/Selection/命令借用，并非“完全无依赖”；
既有 EditorCommandContext 的领域 resolver 也仍是实际执行依赖，不是将 UI 操作回调到巨大宿主。
名称预览通过共享 EditSession 的 Rename 命令执行，不是直接改对象后补历史。
Panel 内少量输入检查和错误展示 wrapper 直接调用 Controller，没有转回 EditorLayer。

## 行数和代码量

物理行包含空行/注释；include 数为直接指令数，包含条件指令，不等于传递依赖或编译成本。
阶段前取职责文档第 11 节的实质拆分基线，不混用更早的图标提取或 Git HEAD。

| 文件 | 阶段前 | 本轮开始 / 结束 | 说明 |
| --- | ---: | ---: | --- |
| EditorLayer.cpp 行数 | 9785 | 8426 / 8426 | 减少 1359 行，13.89% |
| EditorLayer.h 行数 | 975 | 856 / 856 | 减少 119 行 |
| EditorLayer.cpp includes | 67 | 74 / 74 | 显式实现依赖回归 cpp，并非全部依赖消失 |
| EditorLayer.h includes | 73 | 75 / 75 | 未达到 20；值成员和 14 个 resolver 基类仍要求完整类型 |
| HierarchyPanel.cpp / .h | 0 / 0 | 1192 / 150 | 合计 1342 行，include 28 / 7 |
| HierarchyController.cpp / .h | 0 / 0 | 327 / 89 | 合计 416 行，include 19 / 7 |
| ProjectDragPayloads.h | 0 | 7 | 原类型字符串集中，原别名兼容 |
| EditorUIEditorPanel.cpp | 735 | 764 | 共用 Controller 接线及显式依赖 |

Panel + Controller 合计 **1758 行**。既有 Presentation.cpp/h 为 123/31 行，
Interaction.h 62 行、ObjectDrag.h 109 行，继续复用，不算本阶段全新系统。
头治理另外提取 RuntimeFixedStepClock.h 27 行、SceneRestoreNotification.h 14 行，
是原定义分离，不是新增性能算法。ImGuiLayer.h/.cpp 当前 145/659 行。

**净增量口径：**上表八个生产文件固定集合由 11495 → 11811 行，净增 **316 行**；
这包含 Layer、UI Editor、Panel/Controller 和载荷头，不含 ImGuiLayer、原时钟/通知/预览协议的迁移修改。
本次最终复核的生产代码净增 **0**，计时注释全部恢复；只新增/更新验收文档。
整个连续阶段所有生产、测试和构建脚本的精确总净增量**无法从已保存基线可靠复原**：
前轮只记录了部分固定集合，当前 Git HEAD 又混有大规模品牌及其他修改，不能把 +316 冒充全项目总净增量。
新增专用 UI 测试为 404 行；Controller/Panel 测试当前 172/159 行，共用测试 resolver 109 行；
另有 23 PNG + 23 JSON 基线。这些当前规模不是未保存起点文件的精确净差。
此前正式集成固定七生产文件 -51、两测试 +92、净 +41 是该轮口径，不与本表重复相加。

## 构建测量与依赖范围

Ryzen 7 5800H（8C/16T）、约 31.86 GiB，Windows x64、VS2022/MSVC，
build/sentwin，SenTwinEditor Debug，parallel 6，无 PCH；每组一次、暖缓存、顺序执行。
开始只看到 5 个 MSBuild nodemode/nodeReuse 常驻节点，无其他 cl/cmake 编译进程；
本轮未并行启动测试/构建。未强行关闭用户 IDE，OS/杀毒等背景负载未受控。
parallel 6 是构建项目并行上限，不等于单项目 6 个 TU 同时编译。

| 样本 | 第 11 节阶段起点 | 本轮复测 | 本轮生产重编译范围 |
| --- | ---: | ---: | --- |
| 无修改 | 9.5545 s | 5.9653 s | 0 TU |
| 实现注释探针 | Filter.cpp 9.6643 s | Panel.cpp 20.0589 s | 仅 HierarchyPanel.cpp，随后链接/部署 |
| EditorLayer.h 注释探针 | 68.7185 s / 6 TU | 37.6508 s / 3 TU | EditorUIEditorPanel.cpp、ImGuiLayer.cpp、EditorLayer.cpp |
| 恢复实现原文后 | 不作比较 | 16.4995 s | 仅 Panel |
| 恢复头原文后 | 不作比较 | 38.7628 s | 同上 3 TU |

前后实现文件不同，禁止计算该行提速/退化比例；头探针同为只加注释的失效测试，
不测试 ABI/layout 改变或真实优化器新代码成本。更贴近治理本身的旧同注释 A/B 是
80.21 s / 6 TU → 34.24 s / 3 TU，见 editor-header-dependencies.md；本轮 37.65 s 是独立复测。
所有时间含 managed 增量检查、链接、依赖部署，单样本不代表稳定收益。
原来另三个生产 TU（VulkanApp、VulkanRenderer、VulkanRhiRenderer）本轮没有重编译。
直接 include 75 并不抵消真实扇出收敛，也不代表 Layer 自身编译成本已经解决。

探针恢复 SHA256：

- HierarchyPanel.cpp：647A02C16BF1703981574E020E3BD79C572A4821B412C588303EE50933857162。
- EditorLayer.h：45A51F8AA73A315B3705F0CBC9EAA856DD5538C33755A708E1E4B4CD6E8FE4B5。

日志为 build/hierarchy-final-{nochange,implementation,implementation-restore,header,header-restore}-20261022.log。
这些是单 Editor 构建；测试目标和 compile-only HeaderChecks 构建另存，不混入日常增量计时。

## 自动与人工验收

SenTwinEditor Debug 构建成功；源码恢复后的最终 Editor 构建 exit 0。
SenTwinPrefabDataTests、SenTwinEditorHeaderChecks 和八个补充测试目标均构建成功，
日志 build/hierarchy-final-test-build-20261022.log。HeaderChecks 的两个头为各自 TU 首 include，
不靠 PCH/unity；ImGuiLayerHeaderCheck 明确断言 EditorLayer 仍是不完整类型。

| 本轮执行 | 结果 | 证据 / 不能代替的范围 |
| --- | --- | --- |
| 相关 CTest | **26/26 通过，37.31 s**，无失败/跳过 | build/hierarchy-final-related-ctest-20261022.log |
| 实际 ImGui Panel 截图与输入 | 主集合 18.14 s，通过 23 检查点 | 17926449940860980；不是只含 Scene 的离屏渲染 |
| 三次额外重复窗口回归 | **18.62 / 18.71 / 18.92 s，全部通过** | 17926450279333071、17926450465513537、17926450652705540；每次 23 检查点、超容差像素均为 0 |
| 图像差异/失败证据负向自检 | 1.63 s，通过自检 | 17926450122328724：600 坏像素，全图通过但 Hierarchy 保护阈值拒绝；故意保存 failure.json，不是产品测试失败 |
| 完整 Editor Vulkan / OS 输入人工验收 | **未执行、未收到用户通过反馈** | 不用上面 GL/ImGui 夹具替代 |
| 大模型、多显示器/DPI、Play/项目关闭组合 | **未验收** | 保留历史限制，不使用旧小场景结果冒充本轮验收 |

26 项包含 Hierarchy Panel/Controller/UI/UIEvidence/Presentation/Interaction/Filter、Selection、
Reparent、ModelAssetDrop、CommandStack、PrefabData、TransformHierarchy、Create/Delete/Duplicate、
ProjectLifecycle、InspectorModel、SceneManagement、PlayModeController、SceneRestoreTransaction、
RuntimeBehaviorWorld、AssetPreviewApplicationSession、PhysicsRuntimeSession/SceneBridge、BuildWorkflow。
新增构建的八个目标是原有轻量测试，不扩大为全测试构建；未发现失败后删测或更改基线的情况。

窗口回归复用实际 Panel/Controller、真实 Scene/命令及受控 resolver。
固定 1000×720、1×DPI、Inter-Regular 14px、EditorTheme、Dock、英文和初始稳定 ID，
每次独立临时项目，无用户 Session 读写，无测试操作自动保存。
输入进入 ImGui AddMouse/AddKey 队列，拖放由实际行源产生 payload；没有 SourceExtern、
手工 payload 或直接 submit_drop 冒充鼠标回归。使用既有 GLFW/OpenGL3 后端，未改产品 Vulkan 路径。
23 检查点同时对比 UI/几何、父子/同级/World、Selection、命令条数及 Revision，
包含展开折叠、搜索、Ctrl/Shift、改名提交/取消、换父/上下插入/取消、非法循环、删除/Undo/Redo及批量失败回滚。
自动测试中的删除仅作用于每次新建的七对象临时夹具，不是用户此前拒绝的 sx1 副本操作。

本轮实际查看了插入预览和非法循环提示的 actual.png；选择背景、插入标记、缩进和错误 Tooltip 可见。
比较使用既有 RGB 通道容差 12、全图 0.1%、整个 Hierarchy 0.02%，**无遮罩**，未重新录制基线。
全部原图、差异图、输入序列、状态/几何、环境和诊断保留在
build/sentwin/Testing/HierarchyUi/上述运行号/；重复运行日志为 build/hierarchy-final-ui-repeat-20261022.log。

人工清单（未打勾项保持待验）：

- [ ] 正式 Editor：Scene Picking、Hierarchy、Inspector 同步，跨面板输入/弹窗/快捷键隔离。
- [ ] 高 DPI/中文/用户 Dock：行、点击区域、图标、选中、搜索/改名和 Session 保存重开。
- [ ] 大模型/只读源节点、异步 Loading/Missing/RuntimeDetached、Project Model/Prefab/材质/脚本跨面板拖入；Inspector 引用替换不变。
- [ ] 长拖边缘自动滚动、延迟展开、真实窗口失焦/Escape，父子多选、负缩放及不可表达 TRS 拒绝。
- [ ] 测试项目中命令后一次定位、菜单/UI Editor 共用入口、Play/Stop、Scene/Project 切换及 Shutdown。
- [ ] 真实资产删除/Reimport 仍需明确许可；当前不执行，特别保留源节点 owner+index 在重排后的风险。

已知未优化：列表/搜索仍每帧准备投影而仅裁剪绘制，不是事件驱动缓存；不支持源节点独立编辑、
模型解包、多 Scene 或全部多选操作。未触及正式渲染/GPU 生命周期，本轮没有新的 GPU Validation 结论。

## 结论与下一轮边界

本阶段结构目标为“**Hierarchy 独立及依赖治理完成**”，不是整个 EditorLayer 拆分完成，
更不是完整 Unity Hierarchy 能力。EditorLayer.cpp 仍为 8426 行，距低于 3000 行的总计划完成线尚远。
主要剩余职责：Inspector/Header/各 Drawer/编辑协调，Scene/Game 输入与 Gizmo/Picking，
菜单/工具栏，Prefab 文件发布与实例关联，Scene 文档和命令 resolver，Play/Runtime/Physics，
Project 资源事件、预览/异步提交、UI Editor/Input Actions，以及项目关闭编排。

下一轮只设计/授权一个 Inspector 最小切片，按真实依赖顺序：

1. **Header 展示与输入状态**：draw_game_object_header（4279）及名称 buffer/对象 ID。
   Name/Active/Layer 只发明确意图，共用现有 HierarchyController::edit_name/原命令；
   不复制 EditSession，不把 Prefab Revert/Unpack、源节点权限和资源预览一并搬走。
2. **Component Drawer**：先 Camera（5117）/DirectionalLight（5154），复用 EditorInspectorModel、
   PropertyRegistry；再 Transform（4583）和 Model/Mesh/材质（4818/4977），最后 UI/Physics/Script。
   每批保留组件菜单、Missing、picker Scope 和原控件 ID，不创建每 Drawer 一套 Controller。
3. **单一编辑事务协调**：process_inspector_transform_item（4701）、process_component_property_item（5743）、
   submit_inspector_component_commands（4522）及 reconcile/finish/cancel；继续借唯一 EditSession/CommandStack，
   验证预览、Escape、失焦、选择变化、Play/Scope 切换的一次历史。Gizmo 与 Inspector 共用事务的收尾必须一起审查。

之后才分别评估 Scene/Game、Prefab、Play 和项目关闭。后两者是独立生命周期重构，
不能当无状态 UI 搬迁；不再把图标/只读边角提取作为主体里程碑。本轮不实施下一轮迁移。

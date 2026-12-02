# EditorLayer 头文件编译耦合治理（2026-10-22）

## 范围和结论

保留工作区已有修改。本轮不迁移 Inspector/Play/资源业务，不改 Scene、命令、GPU 或关闭时序。
目标是切断真实编译传播，而不是把 includes 藏进中转头文件。

EditorLayer.h 的直接 include **73 → 75**（其中本地头 62，标准/第三方头 13），未达到 20 个以内。
移除了实现专用依赖，但补上原先偶然经其他头获得的完整值类型依赖；不以数字变少作为正确性证据。
EditorLayer.h 改动实际影响的生产 TU 从 **6 → 3**，应用和渲染后端不再包含整个 EditorLayer。

## 实际改变

1. ImGuiLayer.h 不再包含 EditorLayer.h。原按值宿主改为唯一拥有的
   std::unique_ptr<EditorLayer>，构造、析构及 14 个访问完整类型的内联方法移到 ImGuiLayer.cpp。
   只增加每个 ImGuiLayer 一次宿主级分配，无每帧分配、共享所有权、虚接口、服务定位器或新 Context。
   EditorLayer 仍在 ImGuiLayer 构造时创建，仍在原成员析构位置销毁；cleanup/project-close 入口不变，
   不通过提前 reset 改变任务或 GPU 清理顺序。ImGuiLayer 继续不可复制/移动。
2. Project 面板的 preview 查询、纹理解析和 GPU consumer 回调别名归入既有 AssetPreviewTypes.h。
   原嵌套别名保留为同一 std::function 类型的别名，不改变调用签名；
   ImGuiLayer 只依赖这些预览协议值，不再为了公开签名拉入整个 Project 面板或 Preview Service。
3. EditorLayer 对 RuntimeBehaviorWorld、PhysicsRuntimeSession、PhysicsSceneBridge、
   IPlatformInputBackend、InputActionAssetLoadService 只保存原有指针，改用前置声明。
   EditorLayer 析构移到 cpp，确保 unique_ptr 删除点看到完整类型，不新增对应分配或所有权。
4. PendingSceneLoadValidation 和 PendingRuntimeInputAssetLoad 的定义迁入 cpp。
   原 shared_ptr/vector、future、atomic、mutex、错误数据和提交语义不变；
   头文件只保留嵌套类型声明，不再暴露 worker 内部细节。
5. PlayEnterPreflight、InspectorComponentMenu、AssetReferenceDropRouting、ModelPreviewProvider、
   PrimitiveMeshFactory、Physics 实现、输入后端和 SceneRestoreTransaction 只在使用它们的 cpp 包含。
   UI Editor 的 input backend 调用补显式 include；VulkanRenderer 的模型预览和 preview session
   调用补显式 include，不依赖旧传递包含。
6. 从 RuntimeBehaviorWorld.h 提出 RuntimeFixedStepClock.h，从 SceneRestoreTransaction.h 提出
   SceneRestoreNotification.h。仅分离既有时钟和通知值声明；实现、字段、默认值和原头兼容包含不变。
   没有把所有声明汇聚到一个 EditorTypes/Context。
7. 移出两个非必要的 Layer 内联转发（Project 外部 drop 入队和 GPU consumer 赋值）；
   保留直接读取本类值成员的简单 getter。ImGuizmo 枚举、optional<Aabb> 和现有面板值状态仍需完整类型。
8. Hierarchy 的展示状态未回流；宿主只保留既有 Panel/Controller 实例和生命周期协调。
   没有发现需恢复的旧 Hierarchy 行容器/搜索/拖动状态。

## 保留完整类型的原因

下面覆盖本地直接依赖，不把基类头或值成员改成指针来凑数。

| 依赖组 | 保留理由及对应头 |
| --- | --- |
| 14 个命令 resolver | Layer 仍继承这些已有接口，基类必须完整：TransformCommand、GameObjectPropertyCommands、ComponentPropertyCommand、AddComponentCommand、RemoveComponentCommand、SetMaterialReferenceCommand、SetMeshReferenceCommand、SetModelReferenceCommand、CreateGameObjectCommand、DeleteGameObjectCommand、DuplicateGameObjectCommand、InstantiatePrefabCommand、PrefabInstanceCommand、ReparentGameObjectCommand |
| 命令与修订值 | EditorCommandStack、EditorTransaction、SceneRevisionState：唯一历史/编辑会话/Revision 的值成员 |
| 既有模块值 | EditorConsole、EditorProjectPanel、InputActionsEditorModel、BuildSettingsWindowModel、BuildSettingsBuildController、EditorBackgroundTasksPanel、ProjectDiagnosticsPanel、EditorSceneDocumentState |
| Hierarchy | HierarchyController、HierarchyPanel、HierarchyPrefabSavePolicy、EditorSelection：现有模块实例、待发布 Prefab 值和共享选择 |
| Play/文档请求 | EditorPlayModeController、EditorPlaySessionSnapshot、SceneLoadRequestState、EditorSceneSession：控制器、optional 快照、请求状态、Session 嵌套值 |
| Inspector | ScriptInspectorModel、EditorPicker：manifest、多个 picker 的值成员 |
| 预览 | AssetPreviewApplicationSession、InspectorAssetPreviewPolicy：已有 session、consumer 和 binding 值 |
| 上下文值 | core/EditorRuntimeContext、core/ProjectContext：已有路径配置值，未改成万能 Context |
| 独立基础值 | AssetBounds、SceneRestoreNotification、ComponentSnapshot、ComponentProperty、Transform、GameObjectId、EditorTaskViewModel：optional/vector/map/member 或公开接口的精确类型 |
| Runtime/输入 | RuntimeBehaviorRegistry、RuntimeFixedStepClock、PhysicsContactEvent、InputRouter、InputActionRuntime：Registry/clock/router/runtime 值与 contact vector |
| Runtime UI | UIVisibilityDiagnostics、UIDrawCommand、UITextLayout、RuntimeUiTypes、RuntimeUIPointerEventSystem、RuntimeUIKeyboardEventSystem、UIRuntimeLayoutSystem |
| UI Editor | UIEditorPanelState、UIEditorPreviewFonts、UIEditorPreview、UIEditorViewport：当前仍按值持有的 workspace、preview/font/viewport/drag 数据 |

标准/第三方直接依赖为 glm、imgui、ImGuizmo，以及 array、optional、string、unordered_map、
vector、memory、filesystem、map、string_view、cstdint。没有依赖标准库的偶然传递 include。
继续减少 Layer 自身完整类型应在后续真实模块迁移后进行；本轮不新增多个私有实现分配。

## 包含关系与独立包含

新路径：Renderer → ImGuiLayer（稳定门面/值协议）；
仅 ImGuiLayer.cpp → EditorLayer → 当前面板/命令服务。
Layer 不反向 include ImGuiLayer，不存在新的双向服务依赖。
对这两个头可达的 167 个本地 quoted-include 文件做解析，未发现 DFS 回边；
这不代表整个仓库或所有条件编译组合均无循环。

SenTwinEditorHeaderChecks 是 EXCLUDE_FROM_ALL 的 compile-only OBJECT 目标，
不产生测试 exe、不链接 EditorLayer.cpp，不使用 PCH/unity。
两个 TU 分别以 EditorLayer.h / ImGuiLayer.h 为第一个 include；
静态检查完整性/析构声明/不可复制语义，且断言从 ImGuiLayer.h 看不到 EditorLayer 完整定义。

MSVC CL.read.1.tlog 记录（ReadPaths 包括源文件、编译器与外部头记录，不是“独有头数量”）：

| 生产 TU | 改前 ReadPaths | 改后 ReadPaths | 改后依赖 EditorLayer.h |
| --- | ---: | ---: | --- |
| VulkanApp.cpp | 708 | 536 | 否 |
| VulkanRenderer.cpp | 716 | 618 | 否 |
| VulkanRhiRenderer.cpp | 700 | 509 | 否 |
| EditorUIEditorPanel.cpp | 668 | 654 | 是 |
| ImGuiLayer.cpp | 673 | 659 | 是 |
| EditorLayer.cpp | 842 | 844 | 是 |

Layer 实现本身仍需完整依赖；没有声称自身解析成本大幅下降。

## 构建测量

Windows、Ryzen 7 5800H（8C/16T）、约 31.86 GiB；VS2022/MSVC，
build/sentwin，SenTwinEditor Debug，--parallel 6。
测量期间未并行构建/测试；VS IDE 保持打开，MSBuild 节点为本任务复用节点，
无法完全排除 IDE 后台/系统调度影响。每项均为暖缓存单次墙钟，不是全量构建或三轮统计。

| 同目标测量 | 改前 | 改后 |
| --- | ---: | ---: |
| 无源码修改构建 | 13.26 s | 4.93 s |
| 只增加同一条 EditorLayer.h 注释 | 80.21 s，6 TU | 34.24 s，3 TU |

改前 6 TU 为上表全部文件；改后为 EditorLayer.cpp、EditorUIEditorPanel.cpp、ImGuiLayer.cpp。
测量注释均已删除，最终头文件内容 SHA256 恢复为
45A51F8AA73A315B3705F0CBC9EAA856DD5538C33755A708E1E4B4CD6E8FE4B5；
恢复后的 Editor 构建为 35.98 s，同样 3 TU。
不将单次时间差宣传为稳定提速百分比，也不与历史不同目标/并行测试的数据混算。

日志：build/editor-header-before-nochange.log、editor-header-before-touch.log、
editor-header-after-nochange.log、editor-header-after-touch.log、editor-header-restore-build.log。
治理中首次完整构建暴露 UI Editor 对 IPlatformInputBackend 的隐式依赖并失败，
已补显式包含；后续完整 Debug 构建成功。失败尝试不计入增量收益。

## 验证与限制

Debug Editor 和两个独立包含 TU 编译通过；最终相关 CTest **16/16 通过，15.91 秒**。
覆盖 Hierarchy Panel/Controller/Selection/Interaction/Filter/Presentation、Reparent、
Model Drop、CommandStack、Prefab、BuildWorkflow，以及 RuntimeBehaviorWorld、SceneRestoreTransaction、
AssetPreviewApplicationSession、PhysicsRuntimeSession、PhysicsSceneBridge。
测试构建包括几个当前配置首次构建的独立 Scene/Runtime 可执行目标，合计 744.42 秒，
与 Editor 日常增量性能分开记录；没有扩大为构建全部测试。
日志：build/editor-header-related-tests-build.log、editor-header-final-ctest.log；
独立包含检查见 editor-header-checks-build.log、editor-header-explicit-build.log。
最终 EditorLayer.h / .cpp 为 856 / 8426 行，ImGuiLayer.h / .cpp 为 145 / 659 行；
行数仅为结构记录，不作为行为正确性或运行性能收益。
本轮没有改正式渲染/GPU 生命周期，没有执行真实 UI/Play/项目关闭验收或用户资产操作。
行为不变仍需人工检查：正常启动、选择/Inspector、Scene/Game、Play/Stop、项目切换和 Shutdown。
不能用头文件编译检查代替这些真实操作。

# PlayerBuildPreflight（Windows x64，只读预检）

## 当前范围

`src/build/PlayerBuildPreflight` 提供独立于 ImGui、Scene 实例和 Vulkan 的后台预检。它不创建输出目录，不复制文件，不编译脚本，不加载 .NET，不生成 Player；尚未接入 Build Settings 的 Build 按钮。

请求包含 `ProjectContext`、`BuildSettings` 和调用方捕获的值快照：AssetRegistry、ArtifactRegistry、PersistentArtifactRegistry 依赖条目及 ScriptCompilationSnapshot。还需提供脚本编译是否待完成、输出目录、Editor/Hub 安装根目录、当前 Player 构建版本，以及可选的项目 Input Action UUID。身份使用 UUID，路径仅用于解析和诊断。

## 调用和生命周期

- 主线程捕获当前项目数据，调用 `start(request)`；同一 job 正在运行时拒绝第二次启动。
- 工作线程只使用请求拥有的数据，通过 Registry 索引和已登记的依赖图查询文件，不递归扫描目录，不借用 ProjectContext、Scene、AssetManager 或 GPU 指针。
- 主线程轮询 `try_take_result(current_project_uuid, request_generation)`，没有结果时立即返回。
- Project 切换、资源/设置变更需取消或递增调用方 Request Generation。旧项目/旧请求结果返回 `AsyncResultExpired`，不能用于构建。
- `cancel()` 是协作式取消；析构取消发布而不在 UI 线程等待磁盘工作。后台任务自行持有值快照和完成状态，项目释放不会留下悬空访问。
- 宿主尚未接入任务管理/UI；此阶段通过自动测试驱动接口。正式构建提交前仍须复验身份和磁盘状态，预检不能消除外部修改产生的 TOCTOU。

## 结果和策略

报告包含 Project UUID、Request Generation、结构化 `errors` / `warnings`、按 BuildSettings 原顺序排列的有效启用 Scene，以及 Startup 标记。每个诊断包含分类、消息、路径及适用的 Scene UUID、Asset UUID、GameObject ID。只有无 Error、未取消且 Scene 清单非空时 `can_build()` 为 true；失败报告的局部 Scene 清单仅供诊断。

必须阻止构建：

- BuildSettings/项目身份错误，Startup Scene 未配置、未启用或不可加载。
- 启用 Scene 的 UUID、文件或 `.meta` 不匹配；JSON、层级、对象 ID、组件/持久属性数据无效。
- 已解析 Artifact 缺少或不匹配依赖元数据，无法证明依赖完整性。
- C# 上次编译失败、编译/Reload 待完成、当前项目未发布程序集；manifest 的版本、Project、Generation、程序集 SHA-256 或源文件 SHA-256 不匹配；场景 Script TypeId 不属于已发布源资产。
- 输出不是绝对目录、为根目录、覆盖受保护项目目录/Editor/Hub 安装目录（含祖先目录），或已有非空目录/普通文件。路径规范化处理 Windows 大小写与已有 symlink/junction。安装根目录必须明确提供。
- 项目版本与当前构建不兼容，或请求的 Player 版本与当前 EngineVersion 不匹配。当前没有独立版本的 Player 可供选择。

可构建但提示：

- Model、Mesh、Material、Texture、Prefab、Font、Input Action 等引用缺失、类型错误、文件不可用或可选资产损坏；保留 UUID，要求使用现有 Missing Asset/默认资源/禁用引用回退。
- 仅登记源 Model/Mesh/Texture、尚无可用 Runtime Artifact。
- Artifact 非 Valid 生命周期状态；兼容版本策略允许的项目版本差异。

资源依赖去重并设置数量预算。只读取 Artifact 头和身份元数据，不解码模型、纹理或请求 GPU；依赖关系来自现有持久 Registry。源 Material、Prefab、Input Action 使用只读格式校验。内置默认材质及真实已支持的 Primitive 不要求磁盘资产。

## 已知限制

- Scene 当前按实际组件格式 v4/v5 作只读结构校验，不调用会修改运行时状态的 `Scene::load_from_file()`；旧 Scene 必须先在 Editor 打开并重新保存。它不是完整运行时启动或 GPU 可绘制性验证。
- 不校验全部 Artifact payload/Chunk 校验和，不加载程序集验证所有托管依赖/ABI，不证明 Vulkan 设备能力或资源 Residency。脚本测试里的程序集是哈希契约 fixture，不是 .NET 启动测试。
- 输出校验不写探针文件；权限、剩余空间和最终写入成功仍属于后续构建执行器责任。
- 项目 Input Action 由调用方提供当前选中 UUID；场景属性中的资源 UUID 同样纳入引用检查，不扫描未引用的全部资产。
- 不接入 UI，不改变 Scene Revision、Undo/Redo、资源加载或 Renderer 行为。

## 自动验证

`SenTwinPlayerBuildPreflightTests` 覆盖有效项目与 Scene 顺序、中文路径、Scene UUID 改名恢复、缺失/禁用 Startup、损坏与未来格式、重复对象/循环层级、组件属性损坏、Missing Asset、Artifact 依赖闭包与循环去重、Input Action 格式、脚本失败/待完成/内容过期、不安全输出路径、空输出目录、版本、取消与旧项目/旧 Generation 结果。预检不产生输出文件。

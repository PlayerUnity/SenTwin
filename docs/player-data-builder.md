# PlayerManifest 与 PlayerDataBuilder

本阶段提供后台调用的数据打包服务，不接入 Build 按钮，不生成完整安装包，也不改变 Scene、Model、Material 或 Artifact 格式。

## 清单与身份

正式数据清单为 UTF-8 `PlayerManifest.json`，FormatVersion 为 2。记录当前 EngineVersion、ScriptApiVersion、Windows/x64、ProjectUuid、产品名称、窗口尺寸、有序的已启用 Scene、StartupSceneUuid、可选 Input Action UUID、Resources 和 Files。

Resources 用 AssetUuid 标识，记录类型、存储类别、Data 相对路径、格式版本和依赖 UUID。Files 记录 Data 相对路径、字节数和 SHA-256。路径禁止绝对路径、上级跳转、Windows 保留名和越界 junction；版本或完整性不匹配时拒绝加载。Scene 顺序沿用 BuildSettings。

Player v2 从 Manifest 建立只读运行时 Asset/Artifact 索引和依赖图，不读取原项目路径、不扫描 Assets/Library，也不把编辑器源文件 provenance 伪装成运行时 ArtifactRegistry。`Data/AssetIndex.json` 仅为兼容工具输出。原有 v1 开发启动清单仍保留；新 Builder 只输出 v2。

## 事务式构建

`PlayerDataBuilder::build()` 接收 ProjectContext/Registry 的值快照、依赖报告、成功脚本编译快照和明确列出的安装资源。调用者须放在后台任务中；服务不依赖 ImGui、不启动编译器、不执行全量扫描。

构建重新检查可达依赖，在输出旁创建本次调用独占的 staging 目录，复制已启用 Scene 和必要资源，保存并重新读取 Manifest，校验所有文件，最后原子发布目录。失败或取消只清理本次 staging。当前输出目录必须不存在，不覆盖用户已有目录，也不允许与项目 Assets/Library/ProjectSettings 或 Editor/Hub 安装目录重叠。

Scene 和 Artifact 字节原样复制。Model 容器仅接受运行时支持的 v2；旧 v1 必须 Reimport，不能在打包时转换。当前不支持的 Skeleton/Animation 类型明确失败。未引用 FBX、测试 Scene、缩略图缓存不会被顺带复制。

## 脚本一致性

验证当前项目/编译 Generation、最新编译状态、完整源文件 UUID 集合和内容 SHA-256、DLL SHA-256、ScriptApiVersion，以及编译时使用的 ScriptCore SHA-256。编译失败、进行中、源码增加/删除/修改、DLL 被替换或 API 不一致均停止构建。PDB 可选；包含时必须匹配编译产物哈希。

ScriptCompiler 的 v2 ScriptManifest 新增 `scriptApiVersion`、`scriptCoreSha256`、`pdbSha256` 元数据；旧清单缺少这些字段时须重新编译后才能打包，不会悄悄使用上次 DLL。原始 ScriptManifest 和 DLL 保留；Scene 中 Script 资源引用对应当前成功发布的程序集，而不将 .cs 源文件作为运行资源复制。

## 边界与验证

Runtime 文件通过明确的输入列表提供；服务校验必需 Shader 和脚本支持文件记录，但本阶段不负责收集/打包 exe、全部原生 DLL 或完整 .NET 运行时。测试使用真实 ScriptCompiler 生成 DLL/PDB；运行时支持文件测试夹具仅验证布局和完整性，不代表完整 CLR 启动验收。

相关测试涵盖清单往返、中文路径、UUID 索引、移动后的包加载、路径越界、版本/API、文件删除/篡改、依赖过期、取消、脚本来源一致性和失败清理。当前 Player 的最终模型/UI GPU 渲染接入仍属于后续阶段，不因数据打包成功宣称完整可发布 Player 已完成。

2026-10-07 验证：SenTwinEditor 与 SenTwinPlayer Debug 构建通过；数据构建器 30 项内部检查通过，17 项相关 CTest（含 Managed 与 ScriptCompileJob 集成测试/夹具）通过。未进行完整发布包的 CLR/GPU 启动手动验收。

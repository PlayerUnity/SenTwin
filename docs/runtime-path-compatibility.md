# Nexus Runtime Path Audit

## 已收敛边界

- Project Asset、Registry、Scene、Material、Model、Texture、Import、Artifact、EditorSession 与项目日志只从当前 `ProjectContext` 取得根目录。
- Editor Font、Icon、Shader、Theme、Built-in Resource 与 Project Template 只从 `EditorRuntimeContext` 取得根目录。
- NexusEditor 不再修改进程 Current Working Directory；从任意工作目录启动时，项目和编辑器资源解析结果保持一致。
- Scene 打开、保存、Session 恢复和性能基线 Scene 都限制在当前项目 `AssetsRoot` 内。
- 外部 FBX、OBJ、glTF、GLB 与纹理路径只作为 Import Source 输入；正式项目资源仍复制或生成到当前项目目录。

## 保留的开发兼容路径

1. `NEXUS_DEVELOPMENT_ROOT`
   - 仅在开发构建启动边界传给 `EditorRuntimeContext::discover()`，用于定位尚未安装的 Editor Font、Icon、Template 等只读资源。
   - 当没有 `--project` 且最近项目不可用时，可用于构造 legacy development `ProjectContext`。
   - 不允许 AssetManager、Scene、Import、Renderer 或项目日志直接读取该宏。
2. `NEXUS_DEVELOPMENT_SHADER_DIR`
   - 仅在开发构建中传给 `EditorRuntimeContext` 作为已编译 ShaderRoot。
   - Renderer 只读取 RuntimeContext 配置后的绝对 Shader 路径。
3. CMake 中的源码目录路径
   - 仅用于编译资源、Windows 图标、安装复制和安装布局校验，不属于运行时项目路径。

正式安装构建不启用 development project fallback，资源从 InstallationRoot 读取，项目数据从显式或最近成功加载的 `.nproject` 对应 `ProjectContext` 读取。

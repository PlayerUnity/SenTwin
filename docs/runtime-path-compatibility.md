# SenTwin 运行路径兼容边界

## 已收敛的路径职责

- Project Asset、Registry、Scene、Material、Model、Texture、Import、Artifact、EditorSession 和项目日志只从当前 `ProjectContext` 获取根目录。
- Editor Font、Icon、Shader、Theme、Built-in Resource 和 Project Template 只从 `EditorRuntimeContext` 获取根目录。
- SenTwinEditor 的正式 `.project` 启动流程不依赖修改进程 Current Working Directory。
- Scene 打开、保存、Session 恢复和项目性能场景均限制在当前项目 `AssetsRoot` 内。
- 外部 FBX、OBJ、glTF、GLB 和纹理路径只作为 Import Source；正式项目资源复制或生成到当前 ProjectRoot。

## 三类目录

```text
Editor Installation
├── SenTwinEditor
├── assets/editor
├── shaders
└── Templates

Editor User Data
├── User Settings
├── Editor Logs
└── Sessions/<ProjectUuid>

User Project
├── Project.project
├── Assets
├── Library
├── Logs
├── Temp
└── ProjectSettings
```

Editor Installation 视为只读资源目录；Editor User Data 保存跨项目或按 ProjectUuid 隔离的用户状态；User Project 保存项目内容和可重建缓存。三者不得相互写入。

## 开发兼容路径

### `SENTWIN_DEVELOPMENT_ROOT`

- 仅由开发构建传入 `EditorRuntimeContext::discover()`，用于定位尚未安装的 Font、Icon 和 Template 等只读资源。
- 没有 `--project` 且最近项目不可用时，可以用于构造 Legacy Development `ProjectContext`。
- AssetManager、Scene、Import、Renderer 和项目日志不得直接读取该宏。

### `SENTWIN_DEVELOPMENT_SHADER_DIR`

- 仅在开发构建中提供已编译 ShaderRoot。
- Renderer 只读取 RuntimeContext 解析后的绝对 Shader 路径。

### CMake 源码目录

- 只用于编译资源、Windows 图标、安装复制和安装布局校验。
- 不属于正式运行时项目路径。

## 正式启动规则

正式安装版本不启用 Development Project Fallback。Editor 资源从 InstallationRoot 读取，项目数据从显式 `--project` 或最近一次成功项目对应的 `ProjectContext` 读取。

Hub、Editor User Data 与不同 User Project 必须保持隔离；从任意 Current Working Directory 启动同一项目时，资源和写入路径应保持一致。

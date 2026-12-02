# Project BuildSettings（数据层，格式 v1）

## 当前范围

已实现项目级数据、校验、UTF-8 保存/加载、Scene 资源 UUID 登记，以及 File → Build Settings（文件 → 构建设置）窗口。仅支持 Windows x64；Build 和 Build & Run 已接入独立的后台 PlayerBuildService。仅打开窗口不会为已有项目创建文件。

独立后台 `PlayerBuildPreflight` 提供结构化错误/警告和可构建 Scene 清单；构建在工作线程执行，详见 [player-build-preflight.md](player-build-preflight.md) 与 [player-build-service.md](player-build-service.md)。

文件位置固定为当前 `ProjectContext::project_settings_root / BuildSettings.json`，通常是 `<ProjectRoot>/ProjectSettings/BuildSettings.json`。不使用 Editor User Data、当前工作目录或安装目录。

## 文件格式

```json
{
  "format_version": 1,
  "project_uuid": "<current-project-uuid>",
  "target": "WindowsX64",
  "scenes": [
    {
      "asset_uuid": "<scene-resource-uuid>",
      "relative_path": "Assets/Scenes/入口.scene",
      "enabled": true
    }
  ],
  "startup_scene_uuid": "<scene-resource-uuid>",
  "product_name": "我的产品",
  "window": { "width": 1280, "height": 720 }
}
```

`scenes` 数组顺序就是构建顺序。路径相对 ProjectRoot，仅用于显示和诊断；Scene 定位使用当前项目 AssetRegistry 的 UUID，不通过旧路径猜测替代资产。列表最多 4096 项，UUID 不可重复；窗口尺寸限制为 1–16384。StartupScene 必须指向列表中启用的 Scene。空列表/全部禁用列表允许空 StartupScene，表示尚未配置启动场景，不代表可以运行或构建。

## Scene 身份

Scene 文档通过现有资源 sidecar 机制生成 `<SceneFile>.meta` 并获得持久 Asset UUID；规范扩展名为 `.scene`，旧扩展名仍兼容读取：

```json
{ "version": 1, "assetType": "Scene", "uuid": "<scene-resource-uuid>" }
```

此 UUID 与编辑器内存 SceneIdentity / Authoring Scope Generation 不同，不改变 Scene 文件格式或 Undo/Redo Scope。Registry 的初次扫描和增量 Created/Modified 登记支持 Scene；Project 的已有移动/改名流程保留 `.meta` 并校验 UUID。外部文件管理器移动时必须同时移动 Scene 与 `.meta`，否则无法证明它仍是同一个资源。重复 UUID 或损坏 `.meta` 会报告错误，不静默重新生成身份。

## API 与错误策略

- `BuildSettingsService::defaults(project)`：只生成内存默认值，产品名称取项目名称，1280×720，无 Scene。
- `validate(project, settings)`：校验项目身份、格式、路径、目标、列表、启动场景和窗口尺寸。
- `save(project, settings)`：同目录唯一临时文件 → flush/close → 重新加载校验 → 原子替换。Windows 使用 `MoveFileExW(REPLACE_EXISTING | WRITE_THROUGH)`；失败清理本次临时文件，保留原文件。
- `load(project, &current_project_registry)`：解析数据并按 UUID 更新内存诊断路径，不自动写回磁盘。调用方可明确保存更新后的路径。
- `resolve_scene_paths(...)`：显式刷新 UUID 对应路径；Missing 非启动 Scene 保留配置并输出 `scene_issues`，Missing 启动 Scene 返回错误，保留解析出的数据用于修复。

缺失文件返回 `MissingFile`，不自动保存默认值。损坏、旧版本、未来版本及其他项目文件返回明确错误；`save` 拒绝覆盖这些原文件。v1 没有自动迁移旧格式。资源解析需传入当前项目拥有的 Registry，不复用其他项目 Registry。

## 自动验证

`SenTwinBuildSettingsServiceTests` 覆盖中文项目/路径/产品名称、保存加载与顺序、Scene sidecar 身份、改名移动后的 UUID 恢复、重复 UUID、无效 StartupScene、缺失/错误资源类型、非法尺寸/路径/UTF-8、旧/未来格式、损坏文件不覆盖、原子替换失败清理及项目隔离。

## Build Settings 窗口

独立 `BuildSettingsWindowModel` 保存项目值快照与轻量行状态；`BuildSettingsPanel` 只负责 ImGui 展示。EditorLayer 在 File 菜单打开窗口，在项目事件后刷新 UUID 对应路径和 Missing 状态，关闭/切换 Project 时清理窗口，不持有 Scene 或 Registry 指针。正常每帧只复用行列表，不扫描目录。

- 添加场景从当前项目已登记的 Scene 中选择；已添加场景不可重复添加。
- Add Open Scene 对 Untitled 先执行已有 Save As；取消不添加、不创建 BuildSettings 文件。保存后的 Scene 使用已有增量 Registry 登记，不全量扫描。
- 行支持启用/禁用、上移/下移、Startup 单选与移除。移除只修改配置，不删除磁盘 Scene。
- 首次添加启用 Scene 时设为 Startup；移除或禁用当前 Startup 时改为列表中第一个启用 Scene，无启用 Scene 时清空。资产丢失不会自动替换 Startup，保留 UUID 并显示 Missing；Missing 行不能被重新设为 Startup。
- 每次有效列表操作先原子保存，成功后提交窗口值；失败保留原列表并显示错误。移动/改名刷新诊断路径时不立即写盘，后续列表操作会保存最新路径。
- 产品和窗口初始尺寸当前只读显示。用户输入绝对输出路径（父目录须存在，目标目录须尚不存在）；Build、Build & Run、Cancel Build 显示阶段、总体进度及耗时。构建期间列表编辑和重复点击被禁用。
- Build & Run 仅消费本次通过校验并原子发布的输出；失败、取消及 Project/Generation 过期结果不会启动旧 Player。项目关闭/切换会取消并拒绝旧结果。背景任务与 Console 展示摘要，详细路径写 Trace。UI 不同步复制项目或等待脚本编译；尚无系统目录选择器，路径需手动填写。
- 不调用 Scene Undo/Redo 或推进 Scene Revision。唯一必要的 Scene 操作是为 Untitled 执行用户确认的保存。

`SenTwinBuildSettingsWindowTests` 覆盖默认窗口不落盘、Untitled 拒绝、重复项、排序/Startup、启禁用、移动/改名/删除、行移除不删文件、保存失败回滚、关闭/重开、项目切换与损坏文件保护。自动测试不代替真实菜单、系统 Save As 窗口和列表点击的手动验收。

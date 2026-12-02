# 独立 Material 资产创建与保存闭环（2026-10-29）

本批只补齐现有 `.mat` v1 的文件与 Project 工作流，不增加材质格式、资源数据库、光照算法或 Shader。
`material-workflow-plan.md` 是审计时点基线；本文是本批实施记录，不将其后续所有批次计为完成。

## 创建、身份与提交顺序

- Project 右键 Create → Material 使用右键目标目录；文件行目标取其父目录，空白区使用当前目录。
  菜单只记录一次创建意图，原 Project owner 在下一次处理阶段执行；Project 切换/关闭取消未执行请求。
- `MaterialAssetCreationService` 只准备文件，借用当前 ProjectContext，检查可编辑状态、既有真实目录和 Assets 范围。
  返回 `MaterialCreationResult`（状态、文件状态、目标路径、成功后的值、诊断），不拥有 Registry/Scene/GPU。
- 沿用 `Material.mat`、`Material 1.mat`…规则，并避开同名文件/目录及已有 `.meta`。
  UUID 每次显式创建只生成一次，竞争创建遇到已存在目标会选下一个名字，不覆盖别人的文件。
- 初始值仍为原 Material：白色 RGB、roughness=.5、metallic=0、空 texture_slot，可直接由当前 Shader 显示。
- **现有 `.mat` 的身份在 JSON 中，不要求/不新建 `.mat.meta`。** 源图片/模型的 `.meta` 规则不套到 `.mat` 上。
  已存在的历史 sidecar 由原 Project 文件操作在移动/改名时一起保留，不再生成另一份 UUID。
- 文件临时写入、验证与原子发布成功后，才调用原 AssetManager 的增量登记。
  登记成功后更新目录缓存、导航至目标目录、经原事件队列通知、按 UUID 选择资产并显示 Inspector。
  文件失败不登记/不发事件；登记拒绝时仅回滚本次拥有 UUID 的新文件，不删除其它资产。
  回滚失败保留诊断与可定位的有效文件，不宣称整体事务成功。

创建新 `.mat` 只有一个持久文件，没有多文件创建事务。磁盘发布与内存 Registry 更新不能跨层整体原子，
因此固定为“有效文件先提交 → Registry → 原事件/缓存/选择”。不能先发布 Registry 占位再尝试写文件。

## 原子保存与兼容

`MaterialAssetSerializer::save_atomic` 是原 Serializer 的新结果接口；原 bool save/load 接口保留。
仍写 `asset_type=Material`、`format_version=1`，读历史标签和扩展名，不改 UUID。

1. 检查 UUID/名称非空、有限颜色、[0,1] metallic/roughness 与字符串 UTF-8。
   不为旧 RGB 任意增加 [0,1] 上限；保留有限历史数值。保留默认/保留 UUID 的 Registry 校验权威。
2. JSON 以 UTF-8 字节、binary 模式写同目录的排他创建临时文件；完成写入、flush/close。
3. 用同一 Loader 复读校验临时内容与身份。
4. Windows 用原项目服务同类的 MoveFileExW/WRITE_THROUGH；Replace 使用 REPLACE_EXISTING，
   CreateNew 不允许覆盖。POSIX Replace 用同文件系统 rename，CreateNew 用不覆盖的 hard-link 发布。
5. 失败只清理本次临时文件，正式旧文件不截断、不先删除。异常转为结构化状态。

这是单文件发布原子性，不承诺任意文件系统、进程崩溃/断电下的跨文件事务或完整持久化恢复。
POSIX 分支本机未运行；Windows 实际执行了 readonly 和禁止删除共享句柄导致发布失败的测试。

旧 bool Serializer 仍保留按需建立父目录的兼容行为；Project 创建服务不因此把失效目标目录偷偷重建。
`.mat` 的 texture_slot 仍是兼容字符串，不解释为正式 Texture UUID，不新增贴图/标准 PBR 能力。

## 提交时机、失败草稿和通知

- Asset Inspector 在 InputText/ColorEdit/Slider 后立即采集 changed/deactivated 事件。
  changed 仅更新当前 Project owner 的会话草稿；释放、结束编辑或点击 Save Material 才提交。
- 相同内容不产生新保存/Modified 事件；静置、持续拖动不逐帧写盘。错误不会逐帧自动重试刷 Console。
- 保存失败保留 selected value、UUID、待保存与错误状态，Inspector 显示错误及 Save Material 重试入口。
  切换其它资产后再选回，按 UUID 恢复该 Project 会话的草稿；普通 Registry 刷新不覆盖它。
- 草稿是当前 Project owner 的暂存编辑状态，不是第二套资源数据库、运行时材质克隆或持久 Session 文件；
  不提供进程退出/Project 关闭后草稿恢复，也不在 Play 下开放作者资产写入。
- 提交前重读正式文件检查 UUID，不能用旧路径把另一身份的资产覆盖掉。
  本批未实现同 UUID 外部修改的内容版本冲突合并，后续资产编辑协调仍需补齐。
- 成功才走原 Modified/Moved 事件和共享 MeshRenderer 显示同步；失败不把未持久值发布成“保存成功”。
  不触发全项目扫描、模型 Reimport、Scene Undo 或 Scene Revision。

这里未重构 MeshRenderer 的旧内联内容编辑入口，也未完成 Model 覆盖热更新、资产内容 Undo 或真实 GPU 材质预览。
这些仍按原方案分批实施，不因本批文件保存闭环而宣称已经具备。

## 改名与移动的边界

普通 Project 移动/改名继续使用 `perform_project_file_operation`，包含原有权限、冲突、取消及 sidecar 回滚处理。
Asset Inspector Name 结束编辑复用它，不再直接在 Drawer 或 Panel 展示代码中实现 filesystem rename。

Name 修改的顺序为：检查目标冲突 → 原子保存内容 → 原 Project 文件/sidecar 移动 → Registry 路径提交 → 通知。
若保存失败，旧有效文件和草稿保留；若之后移动失败，内容可能已在原路径成功保存，
文件仍有效、UUID 不变，但改名保持待重试，不能称整个“内容+改名”跨文件原子。
Registry 提交异常时尝试用原文件服务回滚位置，并按实际幸存文件修复索引；双重失败明确报告部分结果。
场景 MaterialRef 始终是 UUID，路径只作当前解析位置，不因改名重新分配身份。

## 修改范围与验证

- 原 `MaterialAssetSerializer.h/.cpp`：校验、UTF-8、结构化保存结果与原子发布，兼容接口保留。
- 新 `editor/MaterialAssetCreationService.h/.cpp`：创建文件准备，不含 ImGui/Scene/GPU/Registry 所有权。
- 原 EditorProjectPanel、AssetInspectorPanel/Actions、EditorLayer 当帧值接线、EditorI18n：
  目标目录意图、Project 提交、结束编辑保存、失败草稿与本地化提示。
- CMake 与测试：MaterialAssetWorkflowTests；现有 ModelArtifactTests 的真实 Project 文件操作用例；
  现有 AssetInspectorPanelTests 的 changed/commit/重试与 idle 断言。

### 最终结果（Windows x64 / Debug）

- `SenTwinEditor` Debug 最终构建成功，包含本批最新文件与 Project/Inspector 接线；相关测试目标构建成功。
- **15/15 CTest 通过，27.69 秒，0 跳过/NotRun**：MaterialAssetWorkflow、AssetRegistry、AssetLoadJob、ModelArtifact、
  ProjectIsolation、PrefabData、AssetInspectorPanel、InspectorResource、ProjectDirectoryCache、ProjectDirectoryDisplayList、
  ProjectAssetEventQueue、MaterialPreviewProvider、AssetPreviewService、AssetPreviewRegistry、AssetPreviewApplicationSession。
  名称均带 `SenTwin` 前缀及 `Tests` 后缀。
- 新文件测试使用临时 Project，覆盖取消/越界/只读创建无新增登记、重名和 sidecar 冲突、中文/空格目录、UTF-8 字节、
  默认值、稳定 UUID、旧格式、非法字段、显式重试及临时文件清理。
- Windows 通过只读属性及正式文件禁止删除共享句柄注入实际保存/发布失败，逐字节比较上一有效文件。
  未声称覆盖所有 NTFS ACL、网络文件系统或磁盘断电情形。
- 既有 ModelArtifact 测试实际调用原 ProjectFileOperations 检查材质移动/改名、UUID、历史 sidecar、冲突及取消；
  Inspector 使用原 headless ImGui 夹具验证拖动不提交、释放提交、失败状态不自动重试和 Save 按钮意图。
- 首轮扩展测试曾因两个现有 MaterialAsset 类型同名、随后独立 TU 的 include 搜索路径而构建失败；
  已通过隔离测试 TU/沿用相对 include 修复并重新构建、运行，没有重命名或改造导入材质系统。
- 本批修改的 `git diff --check` 通过；只保留既有 LF/CRLF 提示。未暂存、未提交，保留原工作区修改。

无需本批单独手动验收；未执行真实 Editor 窗口右键操作、GPU 像素/Validation 或 POSIX 构建。
未改 Renderer 或照明，不以本批测试证明标准 PBR/IBL、Shader Graph、世界 UI 或整套材质工作流已经完成。

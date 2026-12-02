# Project Material Inspector

2026-11-30：现有 Inspector 新增 [Normal/AO Strength、v4 兼容与 Unity 贴图迁移](pbr-foundation-workflow.md)；正式 GPU 材质球与场景共享求值。
下文关于强度固定为 1 的描述属于历史批次。

2026-11-04：原Inspector新增线性HDR Emissive Color/Intensity（`.mat` v3，兼容v1/v2），
沿原激活Before/实时预览/结束保存/Escape取消/失败保留重试；材质资产Undo仍未实现。
Metallic/Roughness/Normal/Emissive Tooltip按正式GGX、独立UV/绿色+Y、HDR规则说明；Normal/AO strength仍固定1。
GPU预览明确标注固定中性IBL、灯光/相机、0EV/FilmicFit，不冒充当前Scene光照。
环境选择/显式HDR导入/状态/重试在原Display弹窗，不建第二个材质窗口，见[PBR工作流收尾](pbr-workflow-integration.md)。

2026-10-31 后续更新：GPU 材质球与 Model 共享值发布已接线，见 [即时预览与共享更新](material-live-preview.md)。
下文 10-29 的 CPU 近似及 Model 热更新缺口属于该阶段记录，不再代表后续状态。

本批在既有 `AssetInspectorPanel` 内编辑独立 `.mat`，不新增窗口、资源数据库、纹理加载器或 Scene Undo。
提交端再次校验材质 UUID、Project UUID、lifecycle token、预览依赖版本、当前选择和编辑权限。

## 字段与真实 Shader 边界

- 名称、UUID、路径；线性 Base Color RGB 与 opacity；Metallic、Roughness 标量。
- BaseColor、Normal、Metallic、Roughness、packed MR、AO、Emissive 贴图；不提供尚未进 Shader 的 Normal/AO strength 和 Emissive factor 控件。
- Opaque/Mask/Blend；仅 Mask 显示 Cutoff；Double Sided 复用已有管线。
- 每槽 UV0/UV1 与仿射矩阵两行：前两列保留旋转/缩放/剪切，末列为偏移；不强行分解丢失信息。
- 分离 Metallic/Roughness 固定取 R，打包 MR 取 B/G；显式切换，不猜文件名，不允许两种方式同时绑定。
- 普通 Mesh 和 Model 复用现有贴图 Descriptor、UV、材质 flags；不换 BRDF，不改 Chunk/LOD/Hi-Z。
- Blend 仍受现有透明物体顺序限制；UV1 缺失遵循既有 Mesh UV0 回退。

不包含标准 PBR/IBL、Transmission、Clear Coat、可编程 Shader 或 Shader Graph。

## 贴图引用与状态

槽位支持 UUID（Enter/失焦确认）、原 EditorPicker、原 Project 路径拖放、替换与清除。
身份为 Texture UUID，不是名称/路径；Tooltip 显示解析路径/UUID，元数据就绪时优先显示 Artifact 名称。
缩略图及元数据均经原 AssetPreviewService/TexturePreviewProvider，Panel 不读盘或创建 GPU 纹理。

- None：无引用。
- Loading：元数据/缩略图未就绪或正在刷新；异步等待，不先写入未验证绑定。
- Ready：当前 Project 的 runtime Artifact、支持的格式/颜色空间及预览就绪。
- Missing：UUID 未登记或资源缺失；保留已有引用，不静默清空。
- Failed：加载失败、类型/Scope 错误、格式/颜色空间不支持。替换失败保留原绑定并显示原因。

BaseColor/Emissive 要求 sRGB + Rgba8Srgb；Normal/Metallic/Roughness/MR/AO 要求 Linear + Rgba8Unorm。
不修改共享 Texture 的全局导入设置。任意通道 swizzle、HDR/压缩格式不在本批 authored 槽支持范围。
原始导入材质不会被此 Inspector 重写，保留原 UV、通道与资源身份。

**源图限制**：Project 源 PNG/JPEG 的预览 UUID 不必等于模型导入的 runtime Texture Artifact UUID。
仅源图片、没有同 UUID Artifact 时拒绝绑定并提示导入；CPU 预览成功不等于 runtime 可加载。
Picker 可选择当前 Artifact Registry 的纹理。源图拖放同样受此限制，本批未补完整独立纹理导入工作流，
不从文件名/路径猜另一个 Artifact。拖放保留原 SourceId、Project token，旧拖放不能跨 Project 使用。
同 UUID 的移动/改名沿 Registry 重新解析；失效不会回退选择同名资源。

## 编辑、保存与取消

`MaterialAssetEditCoordinator` 扩展原 Project 草稿，只有一个活动字段事务，不调用 SceneCommandStack。

1. 激活保存 Before；连续输入仅更新内存、原 CPU sphere 预览及普通 Mesh 共享材质显示。
2. Enter/失焦/释放提交，调用原 Project 保存/改名服务；无变化不保存。
3. Escape 恢复激活前完整材质及已有失败草稿/错误，不写文件。
4. 同资产切字段先结束旧字段，再记录新 Before；旧控件延迟取消不能取消新字段。
   异步贴图选择在其他字段编辑期间延后应用，不打断一次连续拖动。
5. 切资产、隐藏 Inspector、切 Scene Inspector、只读：取消未结束字段。已失败的待保存草稿按 UUID 留在当前 Project，可重新选择重试。
6. Project 关闭取消活动预览并清理会话；失败草稿不自动跨 Project 或落盘。
7. 保存失败保留草稿和旧有效文件；明确提交或“保存材质”才重试，不按绘制帧重试。

资产内容 Undo 尚未实现，UI 明示；Renderer MaterialRef 绑定仍走既有 Scene 命令。
外部进程同时修改同 UUID 文件的冲突合并尚未实现。名称改名沿用原 Project 多文件提交/回滚边界。

## 职责、存储与通知

- Panel：控件、立即采集 ImGui 事件、原 Picker、值意图；不持有 Scene/组件指针。
- Coordinator：Before、活动字段、失败草稿和预览 Revision；不做文件操作。
- EditorProjectPanel：选择/权限/Scope、Registry 值快照、原保存/改名服务和增量事件。
- 共享显示使用原 Project 材质缓存的同一对象；取消能恢复所有普通 Mesh 引用者，不写 Scene 的持久化 fallback 字段。
- Serializer：同一 `.mat` 升级 v2，UTF-8、同目录临时文件、原子替换、失败旧文件保留。
- Preview Service：拥有任务/缓存/GPU 发布句柄；草稿以 immutable owned CPU material override 传给原 Provider。
- PlayerDependencyCollector：沿 authored 贴图 UUID 收集现有 Artifact，不全项目扫描或模型 Reimport。

v1 默认 opacity=1、Opaque、cutoff=.5、单面、无 TextureRef；保留旧 texture_slot 但不解释为贴图。
扩展名/类型/UUID 不变，不生成第二份身份。v2 见 [材质格式](material-format.md)。

## 预览与剩余边界

球预览仍为原 CPU 近似，不是正式 Shader GPU 一致性验收；草稿 override 不写磁盘。
普通 Mesh 可读取完整字段；Model remap 加载链已消费新增字段，但**已加载 ModelInstance 的实时热更新未完成**，
可能需按既有流程重载模型/Scene。不能据普通 Mesh 或 sphere 变化宣称所有模型实时更新。
本阶段不单独窗口手动验收；贴图/透明排序/GPU 像素与 Vulkan Validation 留到预览阶段集中验证。

## 自动验证

新增 MaterialInspectorWorkflowTests 覆盖连续编辑/提交/无变化、Escape、字段/资产边界、失败草稿/重试、
五种纹理状态、Scope/类型、颜色空间、源图限制、旧拖放和支持字段校验。
MaterialAssetWorkflowTests 扩展 v1/v2 保存往返；headless ImGui AssetInspectorPanelTests 检查真实事件；
MaterialPreviewProviderTests 验证 owned 草稿不写源数据；PlayerDependencyCollectorTests 检查 `.mat` 专有纹理依赖。
AssetLoadJobTests 还检查真实异步 `.mat` remap 的贴图加载、UV/Alpha/双面数据以及源材质槽身份保留。

### 本批最终结果（Windows x64 / Debug）

- 相关 CTest **19/19 通过**，48.98 秒，0 跳过/NotRun：MaterialAssetWorkflow、MaterialInspectorWorkflow、
  AssetRegistry、AssetLoadJob、ModelArtifact、ModelInstance、ProjectIsolation、PrefabData、AssetInspectorPanel、
  InspectorResource、ProjectDirectoryCache、ProjectDirectoryDisplayList、ProjectAssetEventQueue、MaterialPreviewProvider、
  TexturePreviewProvider、AssetPreviewService、AssetPreviewRegistry、AssetPreviewApplicationSession、PlayerDependencyCollector。
  测试名均带 SenTwin 前缀及 Tests 后缀。
- 最后调整异步选择等待活动字段结束后，PrefabData/AssetInspectorPanel/InspectorResource/MaterialInspectorWorkflow
  再次 **4/4 通过**（3.40 秒）。SenTwinEditor Debug 重新构建成功。
- SenTwinPlayer Debug 构建成功，正式 staging 完成 Shader/元数据部署；不等于独立窗口运行或包内材质画面验收。
- Editor 的既有托管依赖构建成功：ScriptCore/ScriptHost/ScriptCompiler/ScriptTests，0 warning/error；未修改公开脚本 API/ABI。
- 首轮构建发现 authored/imported 两个 MaterialAsset 名称碰撞，已用明确作用域修正，不重命名资产类型。
  新 ImGui 测试发现 Picker 开启/绘制 ID 作用域不一致并已修复；最终测试无跳过或禁用断言。
- 未运行本批窗口手动验收、GPU 像素对比、Vulkan Validation、Release 性能或 POSIX 构建；不将 CPU 测试当成这些证据。
- 保留原工作区修改，不暂存、不提交。

### 实际文件范围

- `assets/MaterialAsset`、原 Serializer、`material/CpuMaterialAsset` 等值比较、RegistryScanner 的类型限定。
- `editor/MaterialAssetEditCoordinator`、`MaterialTextureReference`；原 AssetInspectorPanel/Actions、InspectorPanel、
  EditorProjectPanel、EditorI18n；EditorLayer 仅传递纹理选择值快照。
- 原 Preview Types/Material Provider/Project Providers/Texture Provider：owned 草稿与纹理元数据名称，不新增加载权威。
- `scene/ModelInstance` 提取原材质映射，`VulkanModelDrawPass` 复用贴图 demand，`VulkanRenderer` 普通 Mesh 接入已有语义；
  `AssetLoadJob` 消费 `.mat` 完整字段，PlayerDependencyCollector 补纹理边；未改 Shader/BRDF 或几何调度算法。
- CMake、相关资产/Inspector/Preview/Player 依赖测试与本批文档。上述范围中已有用户修改全部保留，
  不能将相对仓库 HEAD 的整份文件差异误认为本批新增。

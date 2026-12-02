# Project Asset Inspector 分离

2026-10-23。本批分离资产内容，不增加新的资产编辑器、预览缓存、GPU 资源或退休队列。

## 扫描结果与职责

- 实际可编辑的 Project Asset 是 Material：Name、Base Color、Roughness、Metallic、Texture Slot；修改沿用逐次保存，Name 编辑结束沿用原文件重命名入口。没有新增 Scene Undo 或新的 Save 工作流。
- Model/Texture 使用原 AssetPreviewService 的异步预览。Model 显示原 ModelPreviewPayload 的节点、Mesh、材质、Chunk、LOD、Meshlet 统计及最低完整 LOD 的旋转/缩放预览；Texture 保留原异步尺寸/格式说明，未伪装新增完整 Texture Import Inspector。
- 其他不受支持的资产、Missing 与不可用请求继续原占位行为，没有增加隐藏的 Asset 编辑功能。组件上的 Model/Mesh/Material/Texture/Font 替换仍由原 InspectorResourceController/命令处理，不属于 Project Asset 保存。

`InspectorPanel（窗口/Scene 与 Project 分流） → AssetInspectorPanel（资产内容/展示状态/值意图） → EditorProjectPanel 原资产保存与事件服务 → 原 Scene 材质显示同步`。

AssetInspectorPanel 自持绑定 key、Project token/路径/UUID、模型相机/拖动、材质输入失效标记和安全 ImGui ID；没有 Scene、Selection、Dirty、CommandStack 或资源所有权。MaterialAsset 与预览种子请求是当帧值快照；AssetPreviewService 指针和原纹理 resolver 是仅在 draw/hide 期间的借用，均不保存到 Panel，不捕获 Panel 发起后台任务。

## 保存与身份

- EditorProjectPanel.apply_inspector_material_edit 重验 Inspector 来源、可编辑状态、项目 UUID/lifecycle token、当前路径/Material UUID，以及原 Project builder 生成的 Artifact/依赖/settings key；失效意图不保存。
- 请求 key 仍由 selected_asset_preview_request 生成，Model 保留 Artifact Registry UUID，Panel 只把种子 extent 1 调整为原 128/256/512 预览尺寸，不另建资源解析或身份系统。
- Material 编辑只回写原 selected_material 的 name/material，保留 handle。save_selected_material、rename_selected_material_file 继续发布 Modified/Moved 事件；原刷新、预览失效、UUID 路径解析与目录缓存处理不变。
- AssetInspectorActions 的 synchronize_asset_material_display 原样迁出旧 Layer 同步：按 UUID 更新已有 MeshRenderer 材质值与引用，重命名成功仍 refresh_material_references。不会提交 Scene 命令、增加 Scene 历史或手动改 Revision。原“保存失败仍同步当前显示”的语义也保留，错误仍由 Console 报告。
- 名称与 Texture Slot 的 ImGui 输入在资产/项目切换、Play 锁或隐藏时清理；同时移除属于旧资产的 deactivation 标记，避免同名控件将旧缓冲或 rename-finish 意图提交到新资产。生命周期调用可以在帧外发生，输入清理延迟到下一次合法 UI 帧。

## 预览与生命周期

AssetInspectorPanel 保留原 `Asset Preview` Header、窗口/控件/Child ID、控件顺序、尺寸策略、Model orbit/wheel/Reset View 与 Theme/DPI。Material 下方仍是原编辑控件。没有新 Window 或额外 PushID，Session/Dock 不改。

Panel 只 query 已有服务、借原 resolver 展示安全 Handle，并用现有 InspectorPreviewBinding 跟踪当前 key。Frame 的 Project UUID/token 与请求必须一致，服务继续执行请求/发布 Generation 检查，旧项目图像不可进入新项目。Selection/路径/UUID/项目变化或预览 key 变化会释放旧可见绑定；隐藏/裁剪/折叠停止新查询与 orbit，但不取消其他消费者共享的 CPU 缓存工作。

ApplicationSession 的 begin_frame/pump_cpu_completions、UI 后 take_ready_for_gpu，以及渲染层上传/Fence/退休完全保留在宿主和原服务。隐藏模型按原策略拒绝过期 GPU 发布，GPU owner 处理结果/资源释放，Panel 不自行等待、释放或维护退休队列。服务关闭/重开前宿主显式 deactivate 旧绑定；纯 Scene scope 重置不拥有 Project Asset 的相机状态。

Layer 删除 draw_inspector_material、draw_asset_inspector_preview、hide_inspector_asset_preview、sync_selected_material_to_scene，以及预览路径/相机/绑定/未使用 normal-map 状态。InspectorLegacyDrawers 的 preview/material/hide_preview 和旧 editable_material Frame 字段删除，不留两条可运行路径。材质业务直接归原 Project 服务，没有为了转发建立额外 Controller。

## 构建与自动验证

Layer.cpp/h 6346/734 → 6117/719，直接 include 71/76 → 70/75。AssetInspectorPanel cpp/h 为 246/39 行，AssetInspectorActions cpp/h 为 23/22 行；结构指标不是性能收益或整个 Inspector 拆分完成线（Layer.cpp 仍高于 3000 行）。

独立首 include 检查不定义 EditorLayer、Scene 或 AssetPreviewService；共享 Scene/命令/ImGui 测试目标不链接 EditorLayer.cpp，tlog 未出现 EditorLayer.h/cpp/obj。

SenTwinEditor Debug、SenTwinEditorHeaderChecks、共享测试与预览/Validation 目标构建成功（parallel 6）；最终 **75/75 CTest 通过，61.81 秒，无跳过**。本批没有进行性能结论或正式桌面验收。

新增自动覆盖：

- 项目 token、UUID、路径、Artifact/依赖 Generation 与只读拒绝。
- 按 UUID 更新 Scene 材质显示、其他材质不受影响、Scene Undo/Revision 不变、原 Material Serializer 中文路径往返。
- 原生 headless ImGui 的 Material/Preview 分流、Slider 值意图、Name 输入及切换资产后旧输入/rename 意图拒绝、Play 锁。
- 真实 AssetPreviewService 的可见请求、受控 provider/安全 Handle 解析、Model 异步统计、Missing/Failed、隐藏中在途模型请求失效、应用层继续 pump，以及旧 Project 请求不显示。

新增 Panel 测试的纹理 resolver 与 GPU publication 使用受控 Handle，**不冒充真实 GPU 绘制**。Material apply 的 Project UI/自动文件改名组合仍需人工；原 Serializer、Registry/事件队列与显示同步分别自动验证。

相关日志：`build/asset-inspector-verification-build-20261023.log`、`build/asset-inspector-final-debug-build-20261023.log`、`build/asset-inspector-final-regression-20261023.log`、`build/asset-inspector-preview-validation-20261023.log`。

既有 Texture/Model 真 GPU Validation 夹具均通过，分别记录 Validation errors=0、loader/environment errors=2。Texture 检查实际上传/Descriptor、上传中删除与关闭；Model 检查实际 Indexed draw、像素读回、项目换代拒绝与退休。loader 环境诊断单独保留，不称所有 Vulkan 输出完全干净，也不据此宣称桌面 Inspector 已验收。

首轮提取缺少 imgui_internal 声明导致编译失败，已补齐；新测试曾遗漏宿主 CPU completion pump，已按真实 ApplicationSession 阶段修正。Name 切换测试实际发现旧 deactivation 可产生 rename 意图，已修复并重跑，不跳过失败项。

## 待人工检查：真实 Inspector GPU 预览

使用独立项目副本，不自动保存 Scene 或修改原始资产。尚未执行正式桌面检查：

1. Texture/Material/真实大型 Model 在当前字体、DPI、Dock、窄面板与 Resize 下的预览、比例、占位/错误和元数据。Material 仍是 CPU sphere approximation，不承诺与 Scene 完全一致。
2. Model 真实鼠标旋转、滚轮、Reset View；快速换资产、预览折叠/裁剪、隐藏再打开，检查旧图像不串入新资产、隐藏后不继续交互。
3. Material 连续输入/颜色/Slider 自动保存、Name 失焦文件改名，Scene 已引用材质立即更新；Scene Undo 数量/Dirty 不因资产保存增加，组件资源替换仍正常 Undo。
4. 独立副本中的移动、Missing、失败与恢复；在上传中切换 Project/关闭/重开同项目，检查旧结果拒绝、显存/Descriptor/Fence 退休。真实删除/Reimport 按用户授权目标执行，本轮未操作原项目这些动作。
5. Play 只读、切回 GameObject/ModelNode、材质编辑途中切换资产/项目，确认没有旧文本、重复改名、选错目标或悬空输入。

本批停止，不继续迁移 Behavior、Prefab、Scene/Game 或项目生命周期。

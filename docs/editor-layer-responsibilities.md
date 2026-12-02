# SenTwin EditorLayer 职责与拆分边界

这份总览记录当前的职责分工，不重复逐批试点、函数行号和未落地接口草案。
早期审计、接口草案、迁移明细和历史构建样本保留在 Git：`git show a31b2c3a:docs/editor-layer-responsibilities.md`。

## 谁负责什么

| 区域 | 权威状态与提交边界 |
| --- | --- |
| 宿主与视图 | `ImGuiLayer` 负责 ImGui/Vulkan 纹理接入和宿主生命周期；`EditorLayer` 仍负责编排菜单、Dock、Scene/Game、Gizmo、UI Editor、输入与跨面板协调。分到另一个 TU 不等同于移走状态所有权。 |
| Hierarchy | `HierarchyPanel` 负责窗口、行、搜索/展开/滚动、Rename/拖放展示；`HierarchyController` 协调选择、对象剪贴板、创建/删除/复制/换父/排序，走原 Scene 命令。ModelNode 权限与跨面板资源请求由原规则处理。见[最终复核](hierarchy-split-final-review.md)。 |
| Inspector | `InspectorPanel` 自持展示状态、选择分流、Picker、组件菜单及 Drawer 编排；各 Drawer/Controller 处理具体操作。脚本刷新、Project 保存、预览与 GPU 生命周期不归 Panel。见[接线与替换条件](inspector-integration-final.md#保留的接线和替换条件)。 |
| Project 与资源 | `EditorProjectPanel` 持有目录、资源选择、文件操作、脚本刷新和 Registry 事件消费；预览由现有应用服务与 GPU 桥负责。目录浏览和资产选择不改 GameObject Selection。见[项目浏览](project-browser.md)。 |
| Play、Scene 与项目 | 继续由原 Project/Scene 生命周期、PlayModeController 和 Runtime 系统维护；宿主在原调用点接入结果，不让每个视图各 Tick 一次。关闭、切换或旧异步结果失效不能依赖窗口可见性。 |
| 辅助窗口 | Build Settings 通过原 Build Controller 执行请求；Diagnostics、Console、Profiler 和 Background Tasks 自持各自展示状态。共享图标注册/注销由 ImGuiLayer 负责。 |

## 保持同一条状态和命令路径

- Scene 对象、Component、RenderProxy 仍由原 Scene/Runtime 管理；面板不保存跨帧对象或组件指针。
- 复用唯一的 `EditorSelection`、`EditorCommandStack`、`EditorEditSession` 和 Scene Revision。Scene 保存及 Project 资产写盘是不同路径。
- Panel 消费当帧数据、持有与展示有关的状态，向具体领域 Controller 或宿主返回带 Scope/稳定 ID 的意图。Controller 重验目标与权限后调用原命令，不先改 Scene 再补历史。
- 不把整个 EditorLayer 传进面板，不新增万能 Context、平行选择/事务或重复 GPU/资源所有者。

## 帧顺序与隐藏行为

1. 宿主推进 Player Build、输入资产和预览；处理延迟 Play 恢复、Project/Scene 生命周期及异步加载。
2. 发布当前命令作用域，核对共享编辑会话、输入快捷键、脚本 Manifest/epoch。隐藏面板也必须执行这一阶段。
3. 菜单、对话框和 Dock/Toolbar 后绘制 UI Editor、Scene/Game；刷新输入路由，再绘制 Hierarchy、Inspector 与 Project。
4. 消费场景模型拖放、处理输入和构建窗口，按原上限交接 GPU 预览结果，再更新 Console、诊断、Profiler 和任务显示。

拆分不能改变提交边界或原异步关闭顺序。像 `draw_inspector`、`draw_hierarchy`、`draw_project` 这样的入口可以消费操作请求，不应因名称是 draw 就假定无副作用。

## 后续拆分的验收线

- 用“是否真正移走展示状态、控制逻辑和编译依赖”衡量，而不是只移动成员函数或减少宿主行数。
- 分别记录物理行数、直接 include、实际重编译对象、同配置增量时间；独立头检查和编译测量见[头文件依赖](editor-header-dependencies.md)。行数下降不等于编译或运行提速。
- 验证 Selection、Undo/Redo、Revision、隐藏事务、作用域切换和实际 UI 输入。Hierarchy/Inspector 的自动窗口测试见[截图基准和临时证据](hierarchy-ui-regression.md#哪些截图应提交)；正式 Vulkan Editor 的跨面板、高 DPI 和生命周期组合仍需独立手验。
- 不把 Hierarchy/Inspector 收敛称作整个 EditorLayer 已完成；Scene/Game、Gizmo、UI Editor 和项目/运行时编排仍保留在宿主。

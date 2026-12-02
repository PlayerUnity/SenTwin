# Editor 菜单与搜索式选择器

## 本轮范围（2026-10-17）

沿用 C++ / Dear ImGui。普通右键菜单继续使用原有 MenuItem、子菜单和命令入口，
统一采用 EditorTheme 的 Popup、Hover、Selection 等颜色；Hierarchy 的重命名、
复制和删除项显示对应快捷键。非模态菜单在 Editor 窗口失焦时关闭；
Save / Discard / Cancel 等模态确认不因切换到其他窗口而被静默关闭。

新增共用 EditorPicker / PickerModel，接入以下真实入口：

| 入口 | 数据来源 | 确认后的既有操作 |
| --- | --- | --- |
| Inspector → 添加组件 | ComponentDescriptorRegistry、Runtime Behavior Registry、当前 C# Manifest | AddComponentCommand / 现有脚本绑定命令 |
| Model → 选择模型 | 当前项目 Artifact Registry 及 UUID 对应的来源路径 | SetModelReferenceCommand 路径 |
| Mesh Renderer → 选择材质 | 当前项目 AssetRegistry | SetMaterialReferenceCommand 路径 |
| UI Image → Select Texture | 当前项目 AssetRegistry 的 Texture | UIImageTextureUuid 属性命令 |
| UI Text → Font 按钮 | 当前项目 AssetRegistry 的 Font | UITextFontUuid 属性命令 |
| Script → Script 按钮 | 当前有效 C# Manifest 和源码 UUID | 现有 Script Snapshot 绑定命令 |

### 交互

- 打开后搜索框获得焦点；支持中英文名称、路径、分类和稳定 ID 搜索。
- 英文字母搜索忽略大小写；中文使用 UTF-8 文本精确子串匹配，不是拼音搜索。
- 分类下拉筛选、↑↓选择、Enter 确认、Esc 关闭、点击外部关闭。
- 选择列表跳过不可用项，显示重复组件、缺少依赖或 Missing 原因。
- 同名资产显示项目相对路径以区分；悬停提示完整名称和路径。
- 使用 ImGuiListClipper 绘制可见行，搜索条件不变时复用已过滤索引。
- 弹窗宽高取自 EditorTheme，按 DPI 缩放并限制在当前 Editor 工作区内。
- 一次点击或 Enter 只返回一个身份，不从选择器直接修改 Scene。

### 生命周期与性能

数据项仅保存稳定 ID、文本和值；不持有 Scene、GameObject、Component、GPU 或脚本对象指针。
目标作用域包含 ProjectUuid、Scene 文档身份、Scene Generation 和 GameObjectId。
切换选择、Scene、项目、进入 Play 或移除对应组件时取消相关选择器。
确认前重新查询当前 Registry / Manifest 并重新检查组件约束，拒绝过期选择。

资源清单在打开时从当前 Registry 获取快照，不在 UI 每帧递归扫描磁盘或刷新 Registry。
打开期间发生移动、删除、Reimport 或脚本重编译后，旧清单不自动完整重建；确认时
验证有效性，重新打开即可刷新。取消、输入搜索和切换分类不产生 Scene Undo 历史。
真正添加组件或绑定资源仍按现有命令系统记录 Undo/Redo。

弹窗打开时通过现有 InputRouter 的 editor_workspace_input_captured 屏蔽 Scene / Game
输入，避免搜索、方向键或确认键进入底层 Gameplay Action。未引入第二套输入循环。

## 构建与验证

SenTwinEditor Debug 构建通过。以下 8 项相关 CTest 通过：

- SenTwinEditorPickerTests
- SenTwinEditorThemeTests
- SenTwinProjectPanelStateTests
- SenTwinAssetGridLayoutTests
- SenTwinComponentDescriptorRegistryTests
- SenTwinInspectorComponentMenuTests
- SenTwinAddComponentCommandTests
- SenTwinRemoveComponentCommandTests

Picker 测试覆盖查询复用、分类、重复显示名称、UTF-8 路径、禁用项、10,000 项快照、
100%～200% DPI 的边界计算、键盘确认一次、Esc、外部点击、应用失焦、过期作用域取消，
以及应用失焦时模态确认保留。无窗口测试使用假的纹理确认，不冒充真实 GPU 显示验收。

真实检查使用独立项目 build/editor-popup-review 和独立用户会话目录，未保存测试 Scene。
在 100% DPI 下已看到添加组件弹窗与材质选择器；确认 Box 搜索和 Esc 取消、
Mesh 搜索并 Enter 添加一次 Mesh Renderer（日志中一条成功的 Add Component 命令），
以及同名 Material.mat 的不同相对路径。此次启动启用了 Vulkan Validation，
检查时日志未发现 Validation Error / VUID。

方向键在无窗口测试中通过，但本次桌面自动化没有观察到可靠的高亮切换证据，
因此真实键盘手感仍待人工验收。检测到用户输入后停止了自动接管。
Model / Texture / Font / Script 的完整真实绑定、Undo/Redo、项目切换及 Game 输入隔离
未在此次桌面操作中逐项完成，不列为人工验收通过。

## 用户验收步骤

1. 在测试 Scene 选中普通 GameObject，打开“添加组件”。输入 Box，检查结果过滤；
   按 Esc，确认没有增加组件、Scene 未因取消新增修改记录。
2. 再次打开，输入 Collider，用 ↑↓移动高亮并按 Enter；确认只添加一次。
   重开检查重复组件和互斥组件的禁用原因，Ctrl+Z / Ctrl+Y 检查 Undo/Redo。
3. 选择不同分类，检查搜索与分类共同生效；输入不存在的名称，确认空状态且 Enter 不误选。
4. 在 Mesh Renderer 选择材质，分别搜索名称和子目录；检查同名材质的完整路径、
   鼠标与键盘确认，以及取消不修改绑定。Model 的“选择模型”使用同样流程。
5. 在 Canvas 下的 UI Image、UI Text 检查 Texture / Font 选择；确认只列出当前项目
   的正确类型，清空或默认值及 Undo/Redo 正常。Script 中检查类型搜索和原有属性保持。
6. 打开弹窗后点击外部、切换系统窗口再返回，检查临时菜单关闭；未保存确认框应保留。
7. 右键 Hierarchy / Project，检查子菜单、禁用项、Esc 和原有命令；把窗口放在屏幕边缘，
   并调整窗口尺寸，确认弹出内容没有越出可操作区域。
8. Play 时聚焦 Game，再打开菜单或选择器，检查 ↑↓、Enter 不触发游戏 Action；
   最后测试 Scene / Project 切换后不出现旧目标或旧项目资产。

本轮是 Editor 内的搜索式文字选择器，不是独立操作系统窗口；不支持超出主窗口的
原生弹窗、资源缩略图浏览、Unity 完整 AdvancedDropdown 等价能力或模糊/拼音搜索。
系统文件选择窗口继续走原有平台接口，不属于本次改造。

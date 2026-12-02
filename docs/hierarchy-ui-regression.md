# Hierarchy 自动 UI 回归（2026-10-22）

## 已确认的设施与边界

| 能力 | 实际结果 |
| --- | --- |
| 独立 Panel/Controller + 真实 Scene/命令 | 复用 SenTwinPrefabDataTests，未链接 EditorLayer.cpp，也未间接包含 EditorLayer.h |
| 鼠标、键盘、字符输入 | 复用 ImGui AddMousePosEvent/AddMouseButtonEvent/AddKeyEvent/AddInputCharactersUTF8 |
| 原生窗口与 UI 图像 | GLFW 窗口 + 已安装的 ImGui OpenGL3 后端，读取实际 ImGui 帧缓冲；不是 3D Scene 离屏图 |
| 行鼠标拖放 | 已可靠执行按下、越过阈值、移动、悬停、释放；载荷由生产 Panel 的 BeginDragDropSource 产生 |
| OS 原生输入 / 完整 Editor Vulkan 窗口 | 本轮没有自动覆盖，不能把 ImGui 队列输入说成 OS SendInput 验收 |

没有安装新框架。测试宿主仅绘制真实 Hierarchy 与两个明确标注的固定辅助窗口，不实例化 EditorLayer。
OpenGL 后端只用于测试实际 ImGui 绘制，不改变产品 Vulkan 路径。
Undo/Redo 由小型测试宿主使用既有 should_route_scene_shortcuts 策略接键盘，再调用真实 CommandStack；
因此验证了 Panel/命令的组合，但不等同于完整 Editor 的 PlatformInputBackend/InputRouter 路由。
旧策略/命令测试仍保留，不能以本轮小场景替代所有生命周期和大模型检查。

## 固定夹具

- 每次在 build/sentwin/Testing/HierarchyUi/<独立运行号>/project 创建自己的项目目录和规范 .project 描述。
- 初始 Fixture.scene 只保存一次；断言所有操作后文件字节未改变，不自动保存测试操作。
- 不调用真实 Editor Session 读取/保存；io.IniFilename/LogFilename 均为 null，Dock 只在内存建立。
- 窗口/帧缓冲 1000×720；逻辑 DPI、FramebufferScale、FontScaleMain、FontScaleDpi 均为 1；关闭自动 DPI 缩放。
- Dock：左侧真实 Hierarchy（实际 bounds 0,0,419,720），右上固定 Scene 说明窗口、右下固定诊断窗口。
- 字体只用仓库 Inter-Regular.otf、14px，不读 OS 字体。记录版本 SHA256：
  546C3155911A8E84C320958F6BB55FF8EEB81BF32D60C18D9805E007FABE30E0。
- EditorTheme::apply(1)、English、固定 1/60 DeltaTime；禁用光标闪烁，不绘制 ImGui 软件鼠标。
- 初始选择 Outlet；全部对象折叠；搜索为空；Undo/Redo 为 0、Revision/saved 为 1。
- 7 个稳定 UUID 对象：Equipment 下有 Pump A、Valve B；另外四个根为 Outlet、Spare A、Spare B、Tail。
  初始 local X 分别为对象序号 1…7，World/父级/同级位置均保存检查，不只断言对象数量。
- 原生窗口默认隐藏以免抢焦点；它确实存在并渲染真实 ImGui 后台缓冲，不是 CPU 画的替代 UI。
  --visible 可观察测试窗口，但此模式同样由确定输入驱动，不接用户鼠标作为测试依据。

实际已测环境：Windows、ImGui 1.92.8、OpenGL 3.3.0 NVIDIA 610.74、RTX 3060 Laptop GPU。
高 DPI、中文字体、不同 GL 驱动/无桌面 CI 的结果未验证。无可用原生 GL 窗口时返回 77，CTest 显示 Skipped，不当作通过。

## 23 个检查点

覆盖初始状态、展开、折叠、搜索/清空、单选、Ctrl 多选、Shift 范围、改名提交/取消、
拖放预览/取消、换父、同级上/下插入预览与提交、禁止循环的实际 tooltip、
非法放置无部分修改、Delete、Undo、Redo、真实多对象拖放中的第二次执行失败回滚。

每个检查点比较完整 UI PNG、Panel bounds/行原点/步长/缩进等几何、Scene 的稳定 ID/名称/父级/
兄弟索引/World 矩阵、Selection/Primary、Undo/Redo、当前/保存/下一个 Revision、mutation count、Dirty。
状态对象按稳定 ID 排序，**不把容器存储顺序当作 Hierarchy 同级顺序**；真实同级索引继续严格检查。
测试的首次失败正是容器顺序断言过严，已规范化记录；没有修改引擎行为或放松父级/索引/矩阵检查。
多对象回滚复用原 Controller 测试 resolver 的第 2 次 reparent 失败注入；输入路径仍是完整行鼠标拖放，
没有直接调用 Controller.submit_drop、创建 SourceExtern 或手工制造 payload 冒充鼠标成功。
保留既有 InternalError 阻止危险操作策略，失败不增加历史或 Revision。

## 图像基线、容差与失败证据

基线位于 tests/editor/fixtures/hierarchy-ui：23 个 PNG + 23 个状态/几何 JSON，共约 1.38 MB PNG。
已查看真实初始选中、拖放预览、上下插入线和禁止循环 tooltip 的截图；不是由单元测试推断视觉正确。

没有截图遮罩。仅允许 RGB 每通道差值 ≤12；超过该值的像素，全图比例 ≤0.1%，
**整个 Hierarchy 区域**比例另限 ≤0.02%。保护区域包括选择、插入线、文本和面板内的错误提示，
不因为鼠标拖动而放宽。面板外 tooltip 仍受全图比较约束，没有遮掉任何 tooltip。
动态时间只出现在日志；UI 不显示时间/运行号。固定输入光标闪烁是确定性设置，不是截图遮罩。

默认测试只读基线，缺少基线立即失败，不自动接受当前图片。
--record 必须显式调用；先将候选放到本次运行目录，全部状态断言完成后才发布到基线目录。
重新录制应检查图片和状态差异，不能把失败结果直接覆盖成预期。

每次运行保存：*.actual.png、*.diff.png、*.state.json、*.geometry.json、*.diagnostics.json、
input-sequence.json（帧号、事件、坐标/按键/字符）、environment.json、comparison.json、result.json；
测试失败额外保存 failure.json 及失败检查点实际图。启动/基线缺失时无法计算有效差异，明确失败或环境跳过，
不生成伪造的对比结论。初始基线作者模式没有旧参考图时，也不宣称存在有效 diff。

### 哪些截图应提交

| 类型 | 位置 | Git 处理 |
| --- | --- | --- |
| Hierarchy 回归基准 | [hierarchy-ui](../tests/editor/fixtures/hierarchy-ui)：23 张 PNG、23 份同名状态/几何 JSON | 提交并成对更新。普通 CTest 读取它们，不重新生成预期值。 |
| Inspector 回归基准 | [inspector-ui](../tests/editor/fixtures/inspector-ui)：13 张 PNG、13 份同名状态/几何 JSON | 同上；参见 [Inspector 回归](inspector-integration-final.md#实际-imgui-输入回归)。 |
| 测试运行证据 | `build/sentwin/Testing/HierarchyUi/`、`build/sentwin/Testing/InspectorUi/`；包括 actual/diff、候选基准和比较报告 | 由 `/build/` 忽略。需要审阅时提供相关报告或截图，不把整次输出提交。 |
| 人工验收临时截图 | 仓库内统一放 `output/screenshots/`，也可保存在仓库外 | 该子目录已忽略；不影响其他项目资源、正式文档插图或测试基准。 |

仅在确认 UI 变化有意时成对更新 PNG/JSON；检查候选与旧基准的像素、布局和状态差异，再跑常规比较和负向证据测试。
Inspector 的 `--capture-candidates` 只生成候选，不写基准。不要为隐藏失败而重录，或全局忽略 PNG/JSON。

SenTwinHierarchyUiEvidenceTests 是比较器/证据的独立负向自检，不算作另一轮用户操作覆盖：
在选中行写入两像素高、300 像素宽的合成差异；实测 600 个坏像素，全图容差通过、Hierarchy 保护检查失败。
只有确认比较器拒绝且实际图/差异图/输入/失败诊断均保存，负向测试才通过；若误接受就失败。

## 执行

```powershell
cmake --build build/sentwin --config Debug --target SenTwinPrefabDataTests SenTwinEditor --parallel 6
ctest --test-dir build/sentwin -C Debug --output-on-failure -R '^SenTwinHierarchyUi(Tests|EvidenceTests)$'
ctest --test-dir build/sentwin -C Debug --output-on-failure -R '^SenTwinHierarchyUiTests$' --repeat until-fail:3
# 只有明确更新并复核基线时使用：
./build/sentwin/Debug/SenTwinPrefabDataTests.exe --hierarchy-ui --record
```

本轮 SenTwinEditor Debug 与测试构建通过。三次默认比较分别 18.87 / 18.98 / 18.68 秒，
每次 23 个检查点，均为 0 个超容差差异像素；不是 FPS 或渲染性能基准。
包含新增 UI/证据及原 Hierarchy、命令、Scene Restore、Runtime、预览、Physics 的相关 CTest **18/18 通过，33.60 秒**。
新增宏/测试源码的首次共享测试程序构建 389.61 秒，其后 UI 源码改动只需增量编译；没有构建所有测试或重复建立 Scene Runtime。
日志：build/hierarchy-ui-debug-final-build.log、hierarchy-ui-repeat-ctest.log、hierarchy-ui-related-ctest.log。

## 仍须手动验收

1. 正式 Editor Vulkan 窗口的 OS 输入、GLFW 后端、跨面板焦点/弹窗和全局快捷键。
2. 高 DPI/多显示器/中文字体与实际用户 Dock 布局；本夹具只验证固定 1× English 布局。
3. 大型模型/只读源节点的真实图像、异步加载、Project Model/Prefab 资产跨面板拖放。
4. 长距离滚动、边缘自动滚动、悬停展开、窗口失焦/重新激活和原生拖放取消组合。
5. 实际项目/Scene 切换、Play/Stop、保存重开 Session 与 Shutdown；本轮不操作用户项目，不做真实 Reimport。

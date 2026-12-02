# SenTwin World Space Canvas：最终回归与性能收尾

基线：2026-10-28。底层数据、布局和显示见[实现记录](world-space-canvas-implementation.md)。
逐批方案、World Pointer 和编辑器/InputField 原文可在提交 `a31b2c3a` 的 `docs/` 中查阅。

状态：本轮代码与自动回归收尾完成；**尚未收到集中手动验收 A/B 的反馈，人工验收未完成**。
本文不把测试后端、模拟平台事件或构建成功当作正式 Editor/独立 Player 窗口的视觉、IME、DPI 验收。
保留本轮开始时已有的全部工作区修改，未暂存、未提交，未清理无关文件。

## 1. 当前交付边界

- 模式：原 Screen Space Overlay 与 World Space 共存；没有 Screen Space Camera。
- 控件：复用原 Canvas、Rect、Text、Image、Button、单行 InputField、字体/图片/裁剪与 UI 事件。
  不建立新控件树、焦点、Selection、EditSession 或脚本调用生命周期。
- 视图：Scene 使用 EditorCamera 做编辑预览；Game/Player 使用实际运行相机和成像区域。
  Scene 预览不派发 Runtime Button 事件。生产相机为现有透视相机；数学核心有正交测试不等于已有生产正交 UI 入口。
- 原生/托管用稳定 ID、组件 identity、Scope/Runtime Epoch。本阶段没有新增托管 Canvas 配置 raw ABI；
  `RuntimeUI.Button(id)`、`RuntimeUI.InputField(id)` 及原订阅/焦点接口沿用，重新发布时以当前匹配的 ScriptCore 和 Player 为准。
- Inspector 配置走原属性命令、Revision、Undo/Redo；二维 UI Editor 编辑同一 Canvas 的局部 Rect。
  Canvas 根在 Hierarchy 选中后可用原 Transform/Gizmo 放置。未新增 Scene View 子 UI 专用拾取或三维 Rect handles。
- Scene/Prefab 使用 Canvas v2；旧数据缺字段默认 Overlay，World Pointer 缺省 Disabled。
  复制、组件快照与删除恢复保留配置，不保存焦点、选区、组合文本或运行时密码。

### 坐标、变换与背面

局部 UI 为左上原点、X 右、Y 下。`world_size` 是独立逻辑布局尺寸，不是 framebuffer 像素或世界米数；
`world_units_per_ui_unit` 是独立世界比例，`world_pivot` 从左上归一化。

```text
q = 现有 Rect 布局后的 Canvas 逻辑点
CanvasObjectLocal = ((q.x - pivot.x * width) * units,
                     (pivot.y * height - q.y) * units, 0)
World = Canvas 根的完整祖先 WorldMatrix * CanvasObjectLocal
Clip = 当前视图 Projection * View * World
```

世界几何快照的 `CanvasLocalToWorld` 已含上述比例/Pivot/Y 映射；消费者不能再次施加。
子对象三维 Transform 不再叠加到 Rect。World 布局不随窗口/DPI 改变世界尺寸。
支持可逆父级变换、非均匀缩放、镜像及 affine shear；零/病态/非有限变换明确拒绝。
正面沿 Canvas 对象局部 +Z 的有向面约定，镜像时按变换后有向基确定；单面显示/交互规则一致。

### 裁剪、排序与深度

- 先按原 Rect/旋转/祖先凸多边形在逻辑域裁剪，再以齐次坐标进入 World shader。
  Scissor 只是整个输出粗界，不替代局部裁剪；文字、图片、选区、光标和组合标记共用变换。
- 同 Canvas 保持原 paint/control 顺序，不用任意微小 Z 偏移。
  World Canvas 按 `sort_order`、中心 view-depth 远到近、稳定 ID 绘制；Overlay 最后绘制。
  命中使用反向 painter 优先级：实际命中 Overlay 优先，World 排序层高者、中心近者、稳定 ID 逆序优先。
  平面实际交点距离用于 Collider 阻挡，而不是另建逐控件三维拾取排序。
- World pass 接在现有场景/Grid 之后，加载同一颜色/深度，alpha blend、LESS、depth write=false。
  现有目标为单采样，未新增生产 MSAA、反向深度或 TAA/Jitter 路径，也未修改原投影深度历史约定。
- 不透明场景深度阻挡显示；透明模型与 World UI 没有统一精确透明排序队列。
  多个交叉/相互穿插 Canvas 不保证逐像素正确 OIT，共面模型仍需真实空间间隔。
- World Canvas 含嵌套 Canvas，或 World 处于其他 Canvas 内，均明确拒绝并报告诊断。
  原 Overlay 嵌套规则保留。本轮没有静默把嵌套 World 当 Overlay。

### 输入遮挡不是视觉遮挡等价能力

World Pointer 必须显式选 `Collider Blocking (MVP)`，否则仅显示。
复用当前已发布 PhysicsWorld 的 Box/Sphere、all layer、忽略 Trigger；每帧至多一次阻挡查询，多 Canvas 复用。
原 Pointer 继续处理 Hover/Press/Release/Click/Capture，InputField 继续持有唯一焦点。
删除、禁用、Scope/Epoch 改变、Scene 切换、Stop 清理旧 Capture/焦点，不把旧 gesture 交给新组件。

**无 Collider 的不透明 Mesh 不挡输入；透明或不可见但有有效 Collider 的对象仍可能挡输入。**
Collider 与可见网格、孔洞、LOD 不一致时显示与输入不一致；不能宣称“所有可见场景均不会隔墙点击”。
物理未就绪/源代际不一致时 fail closed，未增加同步 GPU 深度读回或全三角形遍历。
键盘导航不等于对每个目标执行视觉遮挡查询。动态物理步与显示插值仍有原有差异。

### InputField 与 Windows IME

点击世界字段时引擎将射线命中换回 Canvas 逻辑坐标，交原 RuntimeUIInputFieldSystem/TextEditModel，
使用真实字体排版定位光标、拖选和裁剪。Tab/Shift+Tab、Enter、Escape 沿用原规则；IME 消费确认键时不触发表单提交。
需要业务坐标查询时使用[相机查询 API](coordinate-query-closeout.md)，脚本不需要复刻 UI 点击映射。

候选位置从真实排版的局部插入点，经 Canvas 世界变换和当前运行相机投影，再通过实际成像区域映射到宿主 client 坐标，
只做一次窗口/DPI 转换。插入点裁剪、背面或作用域失效时取消组合并释放原平台会话，不提交队列中的旧文本；
新排版未发布时可在本次处理内复用已验证的局部插入点，用当前相机重新投影，不缓存旧屏幕坐标。
运行值、选择、焦点、组合文本和密码不进入编辑 Scene/Prefab/Undo；脚本不应主动打印读取到的敏感文本。

## 2. 本轮实际修复与文件范围

确认并修复了局部布局指纹过宽的问题：原 `source_fingerprint` 把 World 单位比例、Pivot、Pointer 策略、
当前模式不用的屏幕配置，以及 Canvas 排序层纳入局部几何依赖；改变这些配置会使整个子树 node generation
变化，继而无必要重排全部文字。

修复仅保留真正参与局部布局的依赖：Enabled、模式、World Size，或 Overlay 的参考分辨率/缩放配置。
完整配置仍先校验；非法数据不会绕过校验。每次输出仍更新当前排序层，输出 ID/paint/sort 变化仍推进整体
presentation/layout generation，不用“复用缓存”冻结显示、命中顺序或世界变换。

本轮生产修改只有：

- `src/runtime/ui/UIRuntimeLayoutSystem.cpp`：上述精确失效与排序代际传播。
- `src/rhi/vulkan/ui/RuntimeUIRenderPass.h/.cpp`：添加累计 atlas page、staging buffer、atlas upload 数值诊断；
  不改变资源所有权、fence、上传/退休算法。

本轮测试/构建修改：

- 新 `tests/runtime/UIWorldCanvasCacheTests.cpp`：独立真实字体缓存/定向失效回归，不链接 Scene/EditorLayer/GPU。
- `tests/rhi/RuntimeUIRotationValidationTests.cpp`：双 World 视图加 Overlay、2 在途槽位、稳定资源计数，
  以及测试专用 `--shader-root` / `--font-root`，不改变产品 CLI。
- `tests/build/RunMockAccountDemo.cmake`、`CMakeLists.txt`：正式 Player 发布后，用包内 Shader/字体执行 GPU 验证。

另更新 architecture、editor-progress 及 World Canvas 阶段文档的当前状态链接。
此前 World 数据、Pointer、Inspector/InputField 的大量工作区差异不是本轮新增量；未拿 Git HEAD 重做迁移。
未修改模型加载、Chunk/LOD/Meshlet/Hi-Z/GPU Cache 调度、Scene 材质或资源生命周期。

## 3. 性能测量与真实结果

CPU 夹具使用真实 Inter 字体、32 个 World 文字控件、4 个 Overlay 文字控件；热缓存后执行240帧、
每帧两个不同 extent/DPI 的视图，并准备移动相机查询。断言重算/重排次数，不用墙钟阈值判定通过。

| 操作 | 修复前证据 | 修复后 |
| --- | --- | --- |
| 稳定 World，双视图 extent/DPI/相机变化 | 局部重算0、文字重排0 | 局部重算0、文字重排0 |
| 仅改 World units | 局部重算33、文字重排32，回归失败 | 局部重算0、文字重排0 |
| 改 Pivot、Pointer、未生效的 reference 配置 | 原指纹包含这些依赖；没有独立前测样本 | 各局部重算0、文字重排0 |
| 改一个文字内容 | 未采独立前测 | 局部重算0、文字重排1 |
| 改一个叶 Rect | 未采独立前测 | 局部重算1、文字重排1 |
| 混合模式 resize | 未采独立前测 | 只重算5个 Overlay 布局节点、重排4个 Overlay 文字 |
| 改 Canvas sort_order | 未采独立前测 | 局部重算0、文字重排0，输出排序值和整体代际更新 |

前测 `loop_ms=1014.65`，最终 CTest 样本 `loop_ms=1021.82`；前测期间有并发编译，
不是同条件性能 A/B，**不据此宣称耗时/FPS 提升**。计数证明的是排版/几何工作消除，不是零 CPU 开销。

GPU 使用实际 Vulkan 后端：Scene 类 World、Game 类 World、Overlay 三个独立 pass，
两个在途槽位、128×128/64×96不同 target，矩阵逐视图/帧变化。warm 后24帧：

```text
new_UI_atlas_pages=0
new_UI_staging_buffers=0
UI_atlas_uploads=0
Validation errors=0
environment loader errors=2
```

只在复用槽位时等该 fence，不新增每帧 DeviceWaitIdle。原像素验证测试自身的 GPU readback/等待仅用于测试，
没有接入产品查询或 UI 渲染路径。多视图资源测试验证真实提交与同步，不冒充正式双窗口截图人工对照。
两条环境错误是已有 SteamOverlay/Fossilize layer JSON 缺失，单独保留，不算 Validation 错误，也未更改系统配置。

没有每 Canvas/控件离屏 RT，因而没有新增离屏尺寸重建预算。
原 CPU atlas 为1024×1024 R8、最多8页；三个 GPU pass × 两槽位的 atlas 像素载荷理论上限48 MiB，
CPU atlas 上限8 MiB，不含字体源文件、staging、descriptor、驱动对齐等，不能当作精确 VkDeviceMemory 占用。
每 pass 原 descriptor pool 容量128；按需分配，帧槽位安全点上传/退休，shutdown cleanup 清理。

保留的性能边界：

- 新字形/字体变化仍可能按原路径分配页、staging 和上传；上述零新增只适用于已测热缓存，不是任意变化保证。
- 每视图仍采集 Scene UI 值快照、做元数据遍历/排序、复制拼装绘制数据和 Canvas 几何求逆。
  `UIRuntimeLayoutSystem::update` 不是完全 retained/零分配 UI；本轮没有全面改写它。
- 相机变化不要求重排局部文字，但仍更新投影和可见性；未冻结 UI。
- 显示明文的密码不进入通用文字缓存，可能重排；安全隔离优先，不为缓存额外保留密码副本。
- 原首用字体路径仍可能同步读文件而卡顿；稳态走已有资源缓存，没有新逐帧磁盘扫描。
  未做系统磁盘 I/O 跟踪，不声称整个 Editor/Player 绝对零磁盘访问。

## 4. 构建、测试与发布证据

环境：既有 `build/sentwin`、Visual Studio 17 2022、x64、Debug、构建并行度6。
使用该缓存配套 VS CMake 3.31.6-msvc6，不清缓存、不切换到 PATH 的4.4预览版。

- SenTwinEditor Debug、SenTwinPlayer Debug、现有托管 Debug 构建成功。
  ScriptCore/ScriptHost/ScriptCompiler/ScriptTests 由原 SenTwinManaged 构建链执行。
- `SenTwinEditorHeaderChecks` 独立头检查成功；受影响测试目标已重新编译，不仅运行旧 exe。
- 最终相关 CTest **44/44通过，0失败、0跳过，41.23秒**，`-C Debug -j 1 --output-on-failure -V`。
  包含布局/几何/Pointer/InputField/IME模拟/密码、UI Editor/Inspector、Prefab/属性命令、坐标/视口、
  输入路由、四项 Physics、Play/Stop/preflight/upload shutdown、Player Scene/Managed生命周期及发布验证。
- 原 Overlay 与 World Vulkan 像素测试实际执行；World 的30组变换/图片/字形/装饰/深度挡板像素对照通过。
  挡板为测试深度附件数据，不把它描述为正式生产 Cube 场景人工验收。
- `SenTwinWorldCanvasPlayerPublicationTests` 通过正式 PlayerBuildService 创建发布包，
  用其实际 Data/Shaders、字体执行 World GPU 绘制，并保留原真实 PlayerSceneSession/Native/Managed 示例流程验证。
  实际路径为 `build/ui-5e723e33/Player/Data/Shaders`、`Data/Fonts`，证据在同级 `world-ui-validation.txt`。
  该发布 Scene 是原 Overlay 示例；World shader/backend 另测，**尚未覆盖独立 Player 窗口中的 World Scene 全链路**。
  本轮为 Debug 开发发布流程验证，未宣称 Release 安装包/签名发布已验收。

日志：

- `build/world-canvas-closeout-cache-baseline2-20261028.log`：修复前33/32重算/重排失败。
- `build/world-canvas-closeout-perf-check-20261028.log`：CPU/GPU 专项复验。
- `build/world-canvas-closeout-debug-build-20261028.log`：Editor/Player/托管/独立头与受影响测试构建。
- `build/world-canvas-closeout-lifecycle-build-20261028.log`：Play/Stop、upload shutdown 和发布夹具构建。
- `build/world-canvas-closeout-ctest-20261028.log`：最终44项详细结果。
- `build/ui-5e723e33/validation.txt`、`world-ui-validation.txt`：实际发布包生命周期及 Shader/字体 GPU 验证。

本轮相关已跟踪文件 `git diff --check` 通过；新文件另外检查空白格式，未暂存或提交。

复跑：

```powershell
& 'D:/Program Files/Microsoft Visual Studio/2022/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe' --build build/sentwin --config Debug --target SenTwinEditor SenTwinPlayer SenTwinManaged SenTwinEditorHeaderChecks SenTwinUIWorldCanvasCacheTests SenTwinMockAccountPackageTests --parallel 6
ctest --test-dir build/sentwin -C Debug --output-on-failure -V -j 1 -R '(UIWorld|WorldUIRender|RuntimeUI|RuntimeUiFoundation|UIHitTester|UIRuntimeLayout|UITextLayout|UIEditor|UIComponentDrawer|Physics(Foundation|RuntimeSession|Contact|SceneBridge)|NativeManagedBridgeAbi|Player(SceneSession|ManagedLifecycle|Startup|DataBuilder|BuildService|BuildPreflight)|WorldCanvasPlayerPublication|PrefabData|Coordinate(Query|Camera)|ViewportCoordinate|ManagedTests|InputFoundation|InputActionTests|SenTwinInspector(TransformTests|PanelTests|UiTests)|PlayModeIdentity|EditorPlayModeController|PlayEnterPreflight|GpuUploadQueueShutdown)'
```

此构建命令用于已建立的测试目录增量复验；首次准备所有44项测试仍需构建各承载目标，
例如 UI Component Drawer/Inspector 测试由 `SenTwinPrefabDataTests` 承载，并非同名独立 build target。

## 5. 仍需集中手动验收

没有收到 A/B 反馈，因此没有虚构“根据反馈修复”的视觉结论。本轮修复来自可重复自动诊断。
使用隔离项目和测试账号。可先按[显示布置](world-space-canvas-implementation.md#集中手动验收-a只验显示)摆好相机与对照物，再集中验证显示和交互：

1. 同 Scene 放 World Canvas（800×600、units=.01、pivot=.5）与 Overlay；加入 Text、Image、Button、InputField。
   Scene/Game 使用不同透视视角，检查拉近、侧看、父级旋转/非均匀/负缩放、裁剪、内部顺序与切背面。
   在二维 UI Editor 检查子控件的尺寸、锚点和重叠选择；在 Scene 用原 Gizmo 移动 Canvas 根，子布局只随根变换一次。
2. 不透明 Cube 挡板先检查显示，再加 BoxCollider、启用 Collider Blocking 检查输入。
   对照无 Collider 的已知穿点边界；检查多 Canvas、按下后移出、删除/禁用和切 Scene。
3. 检查不同窗口比例、100%/125%/150%/200% DPI、Game Dock/偏移及 Player client 映射。
   World 输入框测试拖选、Tab/Enter/Escape、真实 Windows IME 候选随相机/面板移动、密码 Show/Hide。
4. 保存重开、Prefab、复制、Undo/Redo；Play/Pause/Stop反复执行并正常退出 Editor。
   确认无悬空 Capture/焦点，运行输入不污染 Scene Dirty/Undo，测试密码不出现在文件或日志。
5. 通过当前 Build Settings 发布包含该 World Scene 的新 Debug Player 包，运行独立窗口重复上述显示/输入。
   记录 Vulkan Validation；专项测试的0错误不替代这一生产组合的实际结果。

未实现且不列为本轮成果：世界锚点标签、自动避让、动态图表、曲面 UI、VR、多点触控或完整 Unity UI 等价能力。
收到集中结果后，仅处理可定位到本轮的问题，不扩大到无关功能。

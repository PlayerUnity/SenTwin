# SenTwin 视口与 C# 坐标查询接线

2026-10-26。接续 [核心](coordinate-query-core.md) 与 [审计方案](coordinate-query-plan.md)。
本批开始工作区有 1048 项状态；保留既有修改，不暂存、不提交。
后续 [收尾记录](coordinate-query-closeout.md) 修复重复准备/求逆、补独立测试依赖并记录重新验证结果。
用户仍未提供集中手动验收结果；下文自动验证记录是本接线批次基线，不是人工通过声明。

## 真实 Picking 对照

Scene Picking 是 CPU RenderProxy / Bounds 最近命中，不是 GPU ID/depth picking。
原公式为 Image 内连续鼠标 XY → normalized UV → inverse(P*V) 的 device 0/1 两点，
origin=近设备面、direction=normalize(far-near)。不 floor、不加 .5 像素、不额外翻转 Y。
实际区域是 ImGui Image 的 GetItemRectMin / 拟合后尺寸，不包含工具栏、Dock 边距和黑边。
P 已有 Vulkan Y flip，当前没有 TAA/jitter 交互矩阵差异。

现在 Scene Picking 的射线段使用 `host_ray`，候选过滤、ModelNode/Chunk 范围、Bounds、最近距离及 Selection 路径不动。
Model Drop 的旧 combined-VP API 保留签名、边界/有效性拒绝及放置业务，反投影公式改为核心兼容入口；
核心共用矩阵求逆与射线构造，用 device .5 内部点求方向，不要求远端有限。
正常相机前后结果用容差对照，不能将浮点运算从 float 改为 double 声称逐位一致。

`SenTwinViewportCoordinateTests` 对不同 far、平移旋转、153 个 UV 网格点逐项比较旧公式，
并比较受控 Bounds 夹具的最近候选。它不冒充真实 Vulkan 窗口点击或所有贴边模型的视觉验收。
未发现需要改写的生产 GPU Picking 路径；GPU 光栅、深度采样、Grid Shader 和 ImGuizmo 特有的去 Y flip 约定均未改。

主相机仍使用原 GLM RH_NO P 配合 Vulkan device [0,1]；本批**没有修正主投影**。
device depth 是实际 clip.z/w，不执行 `.5*z+.5`，也不是相机空间距离。

## 视口和输入边界

`math/ViewportInteraction` 是不依赖 UI 的窄适配器：host Image rect + 已生效 output extent + ready。
`host_to_screen` 只做一次 host→actual RT 比例转换，拒绝黑边；
`host_ray` 使用同一成像区域和借用的 V/P，`screen_to_host` 用于诊断回投。
不读取 GLFW/DPI，不隐含像素中心修正，不创建或重建 RT。

- Scene 使用 Renderer 发布的 EditorCamera V/P，与自己的 Image / RT 配对。
- Game 使用 Scene::extract_render_data 的真实 SceneCameraRenderData，不用兼容 CameraObject 的另一种旋转规则。
- Editor 在脚本调度前只发布新的**查询专用只读** actual Game extent/ready；
  原 Runtime UI 的 texture-size 发布与输入顺序不移动。
- 新 Screen 查询要求上次实际 Image 对应的 extent 与 actual extent 相同；resize 不匹配时失败，
  不以 requested 面板大小推断 RT 已生效。Image 的几何和输入仍遵循现有帧顺序，查询不提前绘制 UI。
- Player 从 Renderer 只读 getter 发布实际 Game RT；窗口 framebuffer/resize 与实际输出不匹配时查询不可用。
  GLFW logical→framebuffer 的原有一次转换保留。最小化/零尺寸不会生成新射线。

Screen 的单位始终是目标输出像素，左上原点、X 右/Y 下。
Editor Game 宿主坐标是 client/ImGui Image 几何，**不是 C# Screen**；宿主→RT 由适配器完成。
Player Screen 是 Player 输出像素，不能把桌面坐标或旧 MousePosition Action 直接传入。
旧 MousePosition Action / 输入消费、按钮事件、焦点与 InputField 路由均未重新定义。
新指针位置附着于现有不可变 InputActionSnapshot，从原路由数据派生；
相机 API 读取该快照，不轮询 GLFW、不建第二个鼠标状态权威。
坐标可查询不表示按钮/键盘事件未被 UI 消费，脚本仍须遵循已有 Action 消费规则。

## 运行时、身份与 C#

`SceneCameraQuery` 只在同步 Runtime 回调调度期间借用 Scene，提供值快照，不捕获进任务。
身份包含稳定 Camera GameObjectId、Scene extraction lifetime、PlaySession 和 RuntimeEpoch；
每次还校验 caller 的 Project/Scene Scope、对象、Camera 组件和当前呈现相机。
相机改选不重定向旧 CameraRef；删除、Scene 同 ID 重建、Stop/新 Play 均安全失败。
Stop 在销毁回调之前解除相机借用；相机组件/Scene/Renderer/GPU 仍由原生命周期拥有。
查询只读最近发布的 render data，不提交 Runtime Mutation、不运行 Scene update 或资源任务；
Update 中的查询不承诺等于随后 LateUpdate/物理插值后的最终呈现帧。
隐藏 Game 没有有效呈现区域时返回 ViewUnavailable；Pause 仍遵循原脚本/UI 策略，不新增调度链。

NativeManagedBridge / ScriptCore / Host ABI 同步为 **7**，保留 size/version guard，旧 ABI 拒绝混用。
发布过的 ABI 6 Player 数据和脚本包需要按现有发布流程重新构建，不混拷新旧 DLL。
核心库不依赖托管层。桥接只传 POD，ID 使用 owned bounded UTF-8（128 字节含终止符），无组件指针。
正常 UUID 满足该限制；超长 ID 返回 InvalidArgument，不截断身份。

C# 公开 `RuntimeCamera.TryGetGameCamera`、`CameraRef` 的 World/Viewport/Screen 正反投影和射线、
`TryGetPointerScreenPosition`、`CoordinateQueries.TryIntersectPlane`，复用 Vector2/3。
DeviceDepth01 显式区分非线性设备深度。World→投影同时返回 InFront/InsideImage/InsideDepth，
屏外/后方有限点可数学成功；ScreenRay 默认拒绝区域外点。纯 Viewport 数学允许外推。
Ray 原点在有效近设备面、方向单位化；Plane 不要求单位法线。
Try 失败输出 default **不是有效结果**，必须检查 bool/status；回调外安全返回 ScopeExpired。
Plane 查询也经现有桥接调用核心，当前仅在有效脚本回调期间提供，不增加托管矩阵或第二份求交算法。

```csharp
// 在 SenTwinBehaviour.Update 内；不改变选择、Scene 或命令历史。
if (RuntimeCamera.TryGetGameCamera(out var camera, out var status) &&
    camera.TryGetPointerScreenPosition(out var pointer, out status) &&
    camera.TryScreenRay(pointer, out var ray, out status) &&
    CoordinateQueries.TryIntersectPlane(ray, new Plane(Vector3.Up, 0), out var hit, out status))
{
    camera.TryWorldToScreen(hit.Point, out var projected, out status);
    // projected.Point 与 pointer.Pixels 比较；不要每帧刷 Console。
}
```

## 可关闭诊断与集中人工验收

1. 启动本轮 Debug SenTwinEditor，打开已有 Scene，显示 Scene 和 Game 窗口。
2. 菜单 **视图 → 坐标查询诊断**（英文 `View → Coordinate Query Diagnostics`）。默认关闭，不保存到 Session。
3. Scene 相机向下观察世界 Y=0 平面，在图像内移动鼠标。
   白字显示输出像素、extent、射线与求交状态；绿色圆是交点回投，紫色十字是原鼠标，应该重合。
   平行/反向无唯一交点时只显示状态/射线，不伪造标记。
4. Game 相机也朝向 Y=0，分别在 Edit 和 Play 检查 Game；转动 Scene 相机不应改变 Game 的查询。
5. 改变 Dock 比例，制造 letterbox/pillarbox；黑边、工具栏和边距不应出现有效交互标记。
   调整窗口、150%/200% DPI，再次比较；resize 待生效可短暂不可用，不应返回错位射线。
6. 开关诊断前后正常点击模型、ModelNode 和拖入模型，确认结果、原点放置规则不变。
   诊断不捕获输入、不创建持久对象、不保存 Scene、不增加 Undo/Dirty；关闭开关叠加消失。
7. 使用上述 C# 示例检查 Play/Stop、切 Scene、删除 Camera 后的安全失败。
   Player 使用重新发布的 ABI 7 测试包检查相同查询；编辑器 ImGui 坐标不能传入 Player API。

诊断复用现有 ImGui overlay 绘制能力，仅画屏幕标记与数值，不建立三维 Debug Draw 系统。
真实 Vulkan 窗口、DPI、复杂模型贴边点击和 Player 动态 resize 的集中人工验收待用户执行。
**World Space Canvas、世界锚点 UI、跟随标签、GPU Picking 替换均未实现。**

## 自动验证记录

环境：既有 build/sentwin，VS 2022 x64，VS bundled CMake 3.31.6，Debug，parallel 6。

- `SenTwinEditor`、`SenTwinPlayer`、`SenTwinManaged` Debug 构建成功；ScriptCore/Host/Compiler/Tests 托管构建 0 warning / 0 error。
- 最终相关 CTest **29/29 通过，0 failed，0 skipped，59.14 秒**（包含一个 Managed Runtime 构建 fixture）。
  证据：`build/sentwin/Testing/Temporary/LastTest.log`。
- 新增 `SenTwinViewportCoordinateTests`：原公式射线/受控 Bounds 候选、Scene/Game 相机分离、实际 Image/RT 比例、黑边和 DPI。
- 新增 `SenTwinRuntimeCameraQueryTests`：真实 Scene/Camera、稳定 Scope/Play/Epoch/Scene lifetime、无效 Transform、
  相机组件移除/对象删除、同 ID 新 Scene、Stop 借用解除、桥接参数/返回状态、只读不改变 content generation。
  复用既有 Scene 测试 executable，不链接 EditorLayer.cpp。
- `SenTwinDotNetHostTests` 增加真实 Native→Managed→Native `CoordinateNativeProbe`：
  世界/Viewport/Screen 往返、显式设备深度、Ray/非单位 Plane、后方分类、非法输入、原指针位置与失效 token。
  不是仅用 managed mock 代替跨语言验证；`SenTwinNativeManagedBridgeAbiTests` 与 managed layout 检查同时通过。
- 另覆盖 Managed / PlayerSceneSession / PlayerManagedLifecycle / DotNetHost ABI mismatch / CSharpScriptRuntime /
  RuntimeBehaviorWorld / InputFoundation / InputAction / Runtime UI InputField/Keyboard/Pointer / UIEditorInteraction /
  ScenePickingPolicy / ModelAssetDrop / ViewRenderPolicy / Hierarchy/Inspector Panel/UI/evidence 回归。

过程中修正了新增测试的 `.success()` 调用、漏配 Transform，以及测试误用禁止删除 Camera 的旧便捷入口；
最终通过已有命令目标删除路径验证相机删除，没有放宽生产约束或跳过失败。
自动测试不等于以上集中人工验收，不宣称实际 Vulkan/DPI/Player 交互已通过。

复测命令（在仓库根目录，用本机 VS bundled CTest）：

```powershell
& 'D:/Program Files/Microsoft Visual Studio/2022/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/ctest.exe' `
  --test-dir build/sentwin -C Debug `
  -R '^SenTwin(Coordinate(Query|Camera)|ViewportCoordinate|RuntimeCameraQuery|ModelAssetDrop|ScenePickingPolicy|ViewRenderPolicy|Input(Foundation|Action)|RuntimeUI(InputField|KeyboardEvent|PointerEvent)|UIEditorInteraction|Hierarchy(Controller|Panel|Ui|UiEvidence)|Inspector(Panel|Ui|UiEvidence)|CSharpScriptRuntime|RuntimeBehaviorWorld|NativeManagedBridgeAbi|DotNetHost|DotNetHostAbiMismatch|PlayerSceneSession|PlayerManagedLifecycle|Managed)Tests$' `
  --output-on-failure --timeout 180
```

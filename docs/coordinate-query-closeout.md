# SenTwin 坐标转换、屏幕射线与诊断

日期：2026-10-26。范围仅为坐标投影/反投影、屏幕射线与射线平面求交基础。
**尚未收到用户集中手动验收结果；不声明手动验收通过，也没有据此确认或修复视觉问题。**
本次完成代码审查、已证实的重复计算/测试接线修复及自动验证，不修改无关模型加载或渲染调度。

## 1. 收尾修复与依赖

审查发现上批 SceneCameraQuery 每次 read 组装 V/P 并用一次中心射线校验，随后真正的 C# 查询再准备/求逆一次。
新增 `prepare_camera_projection` 与不可变 `PreparedCameraProjection`，批量接口只消费已校验的派生数学值，不再求逆。
一次性借用接口仍保留，调用时现算，避免对任意外部借用地址建立隐藏全局缓存。

SceneCameraQuery 仍借用既有 `Scene::extract_render_data()` 缓存，**不创建第二个 Scene/Camera 权威**：

- 每次先做当前 Scope、Scene lifetime、Play/Runtime、对象/Camera 组件、实际呈现目标及输出可用性检查。
- 对同一同步调度内的稳定源数据，复用同一份已准备的 V/VP/inverse VP。缓存不跨调度留存，不含 Component 或 RenderData 裸指针。
- cache key 比较实际发布的 camera Transform/lens 和权威 world matrix，不能仅依赖 content/camera generation。
  现有 render-only pose 会原位更新相机快照，并增加 content generation，但不会增加 camera generation；
  不能只用 camera generation 判断复用，此路径也必须使查询缓存失效。
- 快速授权和源值检查仍会读取当前 Scene 的已缓存快照；不能为省这一步而冻结相机或让旧句柄继续访问新 Scene。
  未声称完全没有 Scene 读取，也没有声称测得运行时 FPS 收益。
- RuntimeCameraFrame 只发布一份有效的 prepared projection，不同时暴露可分别改写的 raw V/P 与旧 inverse。
- 在 host 解除借用之外，adapter 本身也检查 Scene 的 stop/request 和当前 Runtime epoch，拒绝已缓存的旧帧。

模型拖入标记和 Physics 调试叠加的投影映射已复用公共接口。
前者保留原本只要求 front-facing 的标记规则；后者保留原 `.001` clip-w guard 和设备深度裁剪，
不将屏外有效数学点误删，也不改变主场景、Bounds Picking、ImGuizmo 的专用约定或 GPU 采样。
诊断一次准备矩阵，再用于射线和回投，不对同一点重复求逆。
Model Drop 的地面放置上限 10000/前向 10 单位 fallback 属于原业务策略，继续保留，
不将它当作通用 Ray→Plane 规则；单次 Picking/拖入入口仍可用一次性便利接口，不增加全局跨帧缓存。

显式重链接发现独立 Scene 测试目标缺少 `InputActionSnapshot::valid_for` 的实现依赖，
已补上原 InputActionSnapshot/InputActionRuntime 实现源；不通过移除作用域验证或链接 EditorLayer.cpp 规避。

核心只依赖 GLM/标准库；Runtime adapter 向下读取 Scene/数学，C# 经原桥接调用，数学核心不反向依赖托管层。
没有新增 GPU wait、同步读回、文件/目录扫描、Scene update、Mutation 提交或 Undo 操作。

## 2. 公共坐标契约

| 数据 | 准确含义 |
| --- | --- |
| World | 现有引擎世界坐标；列向量，clip=P*V*world；RH View 前方 -Z |
| ViewportPoint | 实际图像归一化坐标；左上 (0,0)、右下 (1,1)，X 右、Y 下 |
| ScreenPoint | 当前输出面连续像素；左上原点，X 右、Y 下；不是桌面/窗口逻辑/ImGui 坐标 |
| DeviceDepth01 | 非线性 clip.z/clip.w，输入 [0,1]；不是相机距离或 ray distance，不自动读 GPU 深度 |
| Ray | 原点在有效近设备面，非 Camera position；方向为单位世界方向 |
| Plane | dot(normal, world)+offset=0，法线可不归一化；交点 distance 是世界距离 |

当前 P 已包含 Vulkan Y flip，适配器不再 `1-y`。无隐式 +.5 像素、无按整数像素中心重新量化。
主相机的原 GLM RH_NO P 与 Vulkan device [0,1] 使用方式保留，**未暗改主投影**；
device=0 的有效近面不一定是 Camera 配置 near，不做 `.5*z+.5` 重映射。

纯数学支持正交、反向深度与无限远透视样例，不等于新增这些生产相机入口。Ray 从有效近设备面起算，
方向取同一射线上的内部深度点，因此不依赖 far 端能反投影成有限世界点。前向深度近面为 0，反向为 1，矩阵与元数据不匹配时拒绝。
平面法线不要求单位长度，交点始终返回世界距离；平行、共面、后向命中及非法数值分别报错。

Scene 使用自己的 EditorCamera V/P、Image 起点与拟合后区域；Game 使用实际发布的 SceneCameraRenderData 和 Game RT。
两者不共享错误的相机或面板 requested extent。Player 使用自身实际输出 extent 和相机，而非编辑器坐标。
Editor host→Image→RT 与 Player logical→framebuffer 都只转换一次，不再额外乘 DPI。
工具栏、Dock 边距和 letterbox/pillarbox 不属于 Image。交互 ScreenRay 默认拒绝黑边，不 Clamp；
纯数学投影/反投影允许有限屏外外推，是否视锥内由独立标记表示。

**一个二维屏幕点不能单独唯一确定世界点。** 它通常对应一条射线；必须再给设备深度、平面或几何命中约束。
`ScreenToWorld` 不等于“鼠标下物体”，也不会隐式做 Physics 或 GPU Picking。
`WorldToScreen` 的数学成功不表示点在前方或可见；检查 InFront/InsideImage/InsideDepth。
InsideFrustum 也不等于没有被别的物体遮挡，本批没有遮挡判断。

## 3. C++ 最小示例

```cpp
#include "math/CoordinateQuery.h"
#include "math/GeometryQuery.h"
#include "math/ViewportInteraction.h"

// view/projection 来自现有相机的当前发布数据，必须活到 prepare 调用结束。
const auto prepared = sentwin::math::prepare_camera_projection({view, projection});
if (!prepared) { /* inspect prepared.status */ return; }
const sentwin::math::ViewportPresentation presentation{
    {{100,300},{800,400}}, {1920,960}, true}; // 实际 host Image、actual RT extent、ready
const auto pixel = sentwin::math::host_to_screen(presentation, {600,400});
if (!pixel) { /* black bar/unready -> no interaction */ return; }
const sentwin::math::ScreenViewportRect output{{0,0},presentation.output_extent};
const auto ray = sentwin::math::screen_ray(*prepared.value, output, *pixel.value);
if (!ray) return;
const auto hit = sentwin::math::intersect_ray_plane(*ray.value, {{0,1,0},0});
if (!hit) { /* Parallel/Coplanar/BehindRay/etc. */ return; }
const auto back = sentwin::math::world_to_screen(*prepared.value, output, hit.value->point);
if (back && back.value->in_front) {
    // Compare back.value->point with pixel; no second inverse, Scene write or Undo.
}
```

PreparedCameraProjection 是纯数学捕获值，不是持久的相机句柄；源矩阵改变后应重新 prepare。
Runtime 不凭这份值授予 Scene 访问权限，稳定 CameraRef 的每次查询仍需走 adapter 校验。

## 4. C# 最小示例

```csharp
using SenTwin.ScriptCore;

// SenTwinBehaviour.Update 内；不额外轮询鼠标，也不要每帧输出 Console。
if (RuntimeCamera.TryGetGameCamera(out var camera, out var status) &&
    camera.TryGetPointerScreenPosition(out var pointer, out status) &&
    camera.TryScreenRay(pointer, out var ray, out status) &&
    CoordinateQueries.TryIntersectPlane(ray, new Plane(Vector3.Up, 0), out var hit, out status))
{
    if (camera.TryWorldToScreen(hit.Point, out var projected, out status) && projected.InFront)
    {
        // Compare projected.Point with pointer.Pixels.
    }
}

// 已知设备深度时：不是把世界距离填写到这里。
if (RuntimeCamera.TryGetGameCamera(out var current, out var queryStatus))
    current.TryViewportToWorld(new ViewportPoint(new Vector2(.5f,.5f)),
        new DeviceDepth01(.5f), out var world, out queryStatus);
```

公共 API：WorldToViewport/ViewportToWorld、WorldToScreen/ScreenToWorld、ViewportRay/ScreenRay、
TryGetPointerScreenPosition、TryIntersectPlane。保留 Try/out/status 风格，复用现有 Vector2/3。
旧 MousePosition Action 仍是原窗口逻辑坐标，不能当作 ScreenPoint；使用现有快照派生的 pointer API。
Native/Managed ABI 仍为上批的 7，没有再次改 ABI 或磁盘格式；旧 ABI 6 包需按原发布流程重建。

## 5. 失败方式及相机能力

- `QueryResult<T>` 失败无 value；C# Try=false 时 out=default，不可把默认零点当作真实命中。
- ScopeExpired：回调外、Project/Scene/Play/Runtime 不匹配或 Stop。CameraMissing：对象/Camera 组件不存在。
  CameraNotPresented：该身份不再是当前呈现相机；不会默默改指向另一相机。
- ViewUnavailable/InvalidViewport：无有效 RT、零尺寸、隐藏/resize 数据无法配对；查询不会触发重建 RT。
- InvalidArgument/InvalidDepth/InvalidMatrix/SingularMatrix：非法数值、越界深度或矩阵失效。
- PointAtInfinity：无法反投影为有限点；无限远投影的 far endpoint 也会如此，但内部深度射线仍可构造。
- Plane 的零/非有限法线、零方向会拒绝；Parallel/Coplanar/BehindRay 各自区分，不伪造交点。

实际 Editor/Game/Player 相机仍仅为现有透视、常规深度。
纯数学夹具支持正交、正反 0..1 深度、无限远透视；**不等于增加了这些 Camera 模式的编辑器/运行时入口**。
所有 API 都保持旧主投影，不在本批修正历史 RH_NO/ZO 差异、CameraObject 兼容旋转规则或渲染采样。

## 6. 诊断与人工验收

1. 用 Debug SenTwinEditor 打开测试 Scene，分别显示 Scene 和 Game；开启 **视图 → 坐标查询诊断**（英文 `View → Coordinate Query Diagnostics`）。
2. 让两侧相机看向 Y=0，在图像区域移动鼠标：紫色十字是鼠标，绿色圆是平面交点回投，正常时应重合。平行或反向无交点时不显示伪标记。
3. 分别改变 Scene/Game 相机及 Dock 尺寸，验证另一视图不串相机；黑边、工具栏和边距不接受有效交互。用 150%/200% DPI 和窗口 resize 复查；目标未就绪时允许暂时不可用，不应出现错位射线。
4. 对照关闭诊断时的模型 Picking 和原拖入放置规则；验证 Play/Stop、切 Scene、Camera 删除后旧查询安全失败。用当前版本重新发布 Player 后验证窗口缩放，不能把编辑器逻辑像素直接传进 Player API。

该诊断默认关闭，不保存到 Session、不消耗输入、不写 Scene、不增加 Undo 或 Dirty；关闭后叠加消失。
正式 Vulkan 窗口、DPI、复杂模型边缘点选和 Player 动态 resize **仍待手验**。

## 7. 自动验证与范围

本次未收到手动验收反馈，没有运行真实用户窗口/DPI 的人工操作。
待验证的真实交互见[诊断与人工验收](#6-诊断与人工验收)。

新增自动回归包括 prepared/one-shot 数值等价、源变化后的捕获语义、原 overlay 裁剪/坐标对照、
稳定查询的 preparation count、render-only 无 camera-generation bump 失效、lens 改变、缓存后 Stop 拒绝。
它们不证明所有真实图形交互已通过，也不作为 FPS 提升证据。
最终自动结果（VS 2022 x64，VS bundled CMake 3.31.6，既有 build/sentwin，Debug，parallel 6）：

- `SenTwinEditor`、`SenTwinPlayer`、托管 ScriptCore/Host/Compiler/Tests Debug 构建成功；托管 0 warning / 0 error。
- 相关 CTest **29/29 通过，0 failed，0 skipped，55.51 秒**，含一个 Managed Runtime 构建 fixture。
  原生/托管真实桥接、ABI mismatch、Player Scene/Managed lifecycle、坐标与 Picking/ModelDrop、Input/Runtime UI、
  Hierarchy/Inspector UI/evidence、CSharp runtime 与 RuntimeBehaviorWorld 均已复测。
- 新增专项测试实测稳定源的 20 次 read 仅一次 preparation；随后 C# 查询序列无新增 preparation；
  render-only pose、lens 改变会分别增加一次，Stop 后已有缓存仍被拒绝。
- 独立 Scene 测试生成目标显式编入 SceneCameraQuery/CameraQueryBridge/Input 实现，不含 EditorLayer.cpp 或 SenTwinEditor 链接依赖。
- 当时的本地证据位于 `build/sentwin/Testing/Temporary/LastTest.log`。核心复测：
  `ctest --test-dir build/sentwin -C Debug --output-on-failure -R 'SenTwin(Coordinate|ViewportCoordinate|RuntimeCameraQuery|ModelAssetDrop|ScenePickingPolicy|NativeManagedBridgeAbi|DotNetHost)'`。
- 过程中出现的独立测试链接错误已补显式依赖；render-only generation 的错误测试假设也按实际源码修正。
  没有跳过失败、放宽生产 Scope 检查或以旧可执行文件声明完成。

上述结果是自动/构建验收，**不是集中手动验收通过**；不将测试用时差异或 preparation count 当作 FPS 提升。

本文仅覆盖 **坐标投影/反投影、屏幕射线及射线平面求交基础**。它不会自行实现世界锚点跟随、几何遮挡或标签避让。
World Space Canvas 属于后续单独能力，见[交付边界](world-space-canvas-final-review.md)。

实际修改范围（相对于本次开始的脏工作区，不以 Git HEAD 为基线）：

- `src/math/CoordinateQuery.h/.cpp`：批量派生快照与复用，显式深度注释。
- `src/runtime/RuntimeCameraQuery.h`、`SceneCameraQuery.h/.cpp`、`CameraQueryBridge.cpp`：只发布一份 prepared 投影、局部缓存及 Scope/Stop 防护。
- `src/editor/EditorLayer.cpp`、`CoordinateQueryDiagnostics.cpp`：标记/调试投影去重、单次诊断准备；不迁移其他 Editor 职责。
- `managed/SenTwin.ScriptCore/CoordinateQueries.cs`：准确的 Screen/Viewport/depth 文档，不改 API/ABI。
- `tests/math/CoordinateQueryTests.cpp`、`ViewportInteractionTests.cpp`、`tests/runtime/RuntimeCameraQueryTests.cpp`、`DotNetHostTests.cpp`：相关回归适配与增补。
- `CMakeLists.txt`：独立 Scene 测试的显式 Input 实现依赖。
- 早期方案、纯数学和运行时接线的逐批记录可在提交 `a31b2c3a` 的 `docs/` 中查阅。

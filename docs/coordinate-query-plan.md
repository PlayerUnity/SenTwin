# SenTwin 坐标转换与屏幕射线基础方案

实施更新（2026-10-26）：A 批独立数学核心已经实现，真实 API、与本轮新要求一致的语义调整及验证记录见
[coordinate-query-core](coordinate-query-core.md)。下面保留审计时的草案；其中持有矩阵的 CameraProjection、
后方点直接失败、屏外反投影拒绝及另设 Ray3 的设想，以实施记录的借用接口/分类语义/单一 Ray 定义为准。
视口、Runtime 相机查询、C# ABI 7 与可关闭诊断的实施范围和集中人工验收步骤见
[coordinate-query-integration](coordinate-query-integration.md)。本文件下文的“尚未实现”等描述是审计基线，不代表接线后的状态。
公共批量查询、缓存边界、准确 API 示例及最新验收状态见 [coordinate-query-closeout](coordinate-query-closeout.md)。

审计日期：2026-10-26。本文描述当前工作区的真实实现及后续接口草案，**不是功能已实现或视觉已验收的声明**。
本轮读取根 AGENTS.md、architecture 的 Window/Camera/SceneRenderData/Renderer/Script 边界、C# Input/Physics、
Player 生命周期/输入及 Selection Outline 文档，并以当前源码、生成的编译配置和 Shader 校正历史描述。
开始时工作区有 1044 项状态；保留全部已有修改，不以 Git HEAD 作为当前实现基线。
本轮只新增本文，不修改代码、资产、选择结果或运行时行为，不暂存、不提交。

## 1. 结论与实施前提

已有 Scene/Game 相机、拟合成像区域、CPU Bounds Picking 和 Physics Raycast，不能再建立一套相机或拾取系统。
缺少的是公共、可测试的坐标数学边界、明确单位的屏幕包装，以及 Runtime/C# 的只读相机查询接线。

有四个必须明确的现状：

1. **主相机的默认 GLM 投影是 RH / NDC Z=-1..1，但 Vulkan 光栅、Frustum 和 Picking 按 Z=0..1 使用。**
   这不是反向深度，也没有找到 Shader 的补偿映射。基础查询必须消费实际矩阵，不能暗中改投影来“统一约定”。
2. **Game/Player 真正渲染使用 SceneCameraRenderData，而非兼容 CameraObject 的 view_matrix。**
   后者旋转取 conjugate，前者 inverse(TRS)，二者一般不等价，尤其有旋转/缩放时。
3. Runtime UI 的鼠标已有 Game RT 像素位置；**MousePosition Action 仍读取窗口逻辑坐标**。
   不能把 `Input.ReadVector2` 的任意鼠标 Action 直接当作新的 Screen 坐标。
4. 当前 Player 已通过 `SENTWIN_STANDALONE_RENDERER` 复用 Game/Scene GPU 绘制及 Runtime UI。
   早期 Player 文档中的“仅清屏”是历史边界，不是本次扫描的源码现状。

首批可以独立实现纯数学和显式映射；替换旧调用必须另一步验证等价性。
主投影校正、兼容 Camera 收敛、相机禁用语义等属于单独问题，不是本文对后续实施的隐含授权。

## 2. 当前真实链路与代码位置

下列位置为本轮扫描时的位置，后续实施应重新搜索函数名。

### 2.1 相机与矩阵

| 实现 | 当前职责与注意事项 |
| --- | --- |
| `src/editor/EditorCamera.cpp:142,146` | Scene View：lookAt，默认位置 (0,0,3)，前向按 yaw/pitch 指向 -Z；45°、near=.1、far=100000。projection 为 glm::perspective 后 `[1][1] *= -1`。 |
| `src/scene/CameraComponent.h/.cpp` | GameObject 上持久配置：FOV/near/far；默认 45°/.1/10000，范围约束已存在。没有 Orthographic/ProjectionMode/独立 Camera viewport 配置。 |
| `src/scene/Scene.cpp:1317,1659,1726,2070` | Scene 保留当前 game_camera ID；移除后按现有对象顺序找 Camera。extract_render_data 从 Camera 对象的 world_transform 分解 TRS，填充唯一当前 SceneCameraRenderData；sync_camera_from_game_object 更新兼容对象。 |
| `src/scene/SceneRenderData.h:35` | **实际 Game/Player 相机值快照**。V=inverse(transform.matrix())，包含 scale；P 同样使用默认 perspective 并翻转 Y。不要自行改成 rotation/position-only View。 |
| `src/scene/CameraObject.cpp:5,17` | 兼容数据：conjugate(rotation) 旋转 -Z/up 后 lookAt，忽略 scale；不能当作实际 Game 渲染矩阵来源。 |
| `src/Camera.cpp:8,12` | 旧原型 Camera，lookAt + 同类 projection；仍编入目标，但搜索未发现生产对象持有/使用它。保留，不围绕它新增公共相机管理器。 |
| `src/VulkanRenderer.cpp:1172,4448,5290` | Scene 矩阵发布到 Editor；UBO 与绘制/Visibility 各自从 EditorCamera 或 SceneCameraRenderData 获取 V/P。VP=P*V，逆矩阵没有公共校验/查询快照。 |

Transform 当前 `src/scene/Transform.cpp:6` 为 **T*R*S**，GLM 列向量，世界点经过 `P * V * M * vec4(local,1)`。
世界基轴 X 右、Y 上，RH 相机看向其 View 空间 -Z；不是“所有世界物体必须朝 -Z”。
`managed/SenTwin.ScriptCore/MathTypes.cs:28` 的 `Vector3.Forward` 则是 **(0,0,+1)**，是现有常量，不能拿它代替 Camera 前向，
也不能为了本批改其值。Camera 的实际世界前向应从其真实逆 View 对 View 空间 (0,0,-1,0) 的变换导出。

注意：Scene 当前相机选择检查组件存在性，并非查找名为 Main Camera 的对象；
`record_scene_objects_pass` / `record_game_view_pass` 的 Game 绘制入口仅检查 camera ID，有效但 inactive 的相机没有统一的入口拒绝。
新查询须明确绑定“当前用于 Game 绘制的相机”，不顺带改变这些选择/启用规则。

### 2.2 Vulkan、深度与 Y

| 证据 | 结论 |
| --- | --- |
| CMakeLists.txt、src、当前 `build/sentwin/SenTwinEditor.vcxproj` | 没有 GLM_FORCE_DEPTH_ZERO_TO_ONE / GLM_FORCE_LEFT_HANDED；Debug/Release 的生成定义均未提供它们。 |
| 本机 vcpkg GLM `detail/setup.hpp:573–583`、`ext/matrix_clip_space.inl:338–347` | 默认选择 RH_NO；主相机 `glm::perspective` 因而把配置 near/far 映射至 -1/+1。 |
| `shaders/mesh.vert:55`、selection_mask.vert | 直接使用 P*V*world，没有 `.5*z+.5*w` 的 Z 重映射。 |
| `src/VulkanRenderer.cpp:4063,4201,5375,5394` | LESS，clear depth=1，minDepth=0/maxDepth=1，正 viewport.height、全 RT scissor；常规 Vulkan device depth，不是 reverse-Z。 |
| `src/scene/Frustum.cpp:19` | near plane 使用 row2，far 使用 row3-row2，即 0<=clip.z<=clip.w 的裁剪约定。 |
| `src/rhi/vulkan/preview/VulkanAssetPreviewRenderer.cpp:207,225` | Preview 已显式用 perspectiveRH_ZO；它是独立预览相机，不能推断主 Scene/Game 已相同。 |

搜索 src/shaders 未发现本链路启用 TAA、投影 jitter 或 negativeOneToOne 的 Vulkan depth-clip-control 配置。
当前交互矩阵与渲染矩阵没有人为的 jitter 差别；以后引入 TAA 时应显式区分 interaction/non-jittered 与 render/jittered，
不能从一个含义不明的“latest VP”读取。CPU Picking/屏幕查询默认取非抖动矩阵；从真实抖动深度图重建位置须取配对的渲染矩阵，
这是另外一种带来源标记的输入，不能混用。

**现状的准确含义：** Vulkan 此时实际裁掉 P 所产生的负 Z 半段。查询的 DeviceDepth01 就是实际 `clip.z/clip.w`，
不是把默认 GLM 的 [-1,1] 再映射到 [0,1]。对默认 RH_NO 透视，device=0 的有效裁剪面距离为 `2*n*f/(n+f)`，
不等于 CameraComponent 中配置的 near。旧 Picking 从 device=0 构造的射线仍与该光栅裁剪面对应。
历史 selection-outline-diagnosis 中“0..1 projection”的措辞不足以证明矩阵本身是 RH_ZO，实施以本轮源码证据为准。

### 2.3 显示区域、DPI 与输入

- `src/editor/ViewportImageLayout.h:14` 的 fit_viewport_image 已按当前纹理宽高比 contain-fit，提供 width/height/offset。
  `EditorLayer::draw_viewport:3659` / `draw_game_view:4063` 把 Image 放在拟合偏移后，UV=(0,0)→(1,1)，
  用 GetItemRectMin 和实际 Image 尺寸记录命中区域。黑边不是成像区域。
- `ImGuiLayer.cpp:472,476` 的 scene/game_viewport_size getter 实际返回 **requested panel extent**；
  Renderer 的 resize 函数 :4598/:4661 把它转为 RT 尺寸。不能把这个 getter 当作当帧实际 Image 大小。
- Renderer 的 :1168、:1185、:4503/:4520 使用/发布实际 RT extent。请求大小、显示逻辑大小、实际 RT 像素是三个量。
  当前 Editor resize 请求没有统一乘 framebuffer scale；因此一个 RT 像素不一定对应一个窗口 framebuffer 像素。
- `ImGuiLayer.cpp:66–82` 开启 docking、键盘导航，没有启用多平台 ImGui Viewports；字体/主题按窗口 content scale 缩放。
  当前单窗口中 ImGui 显示坐标可与 GLFW client 逻辑位置配对；不能把此假设扩展到未来 detached 平台窗口。
  ImGui 后端绘制自身时的 DisplayFramebufferScale 不等于 Game RT 的鼠标缩放系数。
- `GLFWPlatformInputBackend.cpp:185` 保存 GLFW client 逻辑鼠标坐标，不乘 DPI。
  `EditorLayer::refresh_input_routing:1979` 通过 `(mouse - game_image_min) * actual_texture_size / displayed_image_size`
  生成 mouse_game_view_position，给现有 Runtime UI 使用。
- `src/input/InputActionRuntime.cpp:440` 的 MousePosition control **仍取 mouse_window_position**，不是上面的 Game 像素位置。
  InputActionSnapshot / C# Input 当前没有独立、带成像面身份的 Screen 指针快照。
- `src/input/TextEditingPlatform.h` 已有反向的 text_caret_to_client 纯转换，按实际拟合 Image/target extent 映射 IME 光标。
  可复用相同边界思想；不让坐标核心反向依赖输入法或 ImGui。

### 2.4 Picking 与重复数学

| 位置 | 已有计算 / 需保留的业务 |
| --- | --- |
| `EditorLayer::select_scene_object_at:4474` | Image-local normalized XY，inverse(P*V)，unproject z=0/1，除 w，origin=near，direction=normalize(far-near)。之后做 Mesh world AABB、ModelNode/Chunk/submesh bounds 最近命中，更新原 EditorSelection、Hierarchy reveal。 |
| `src/editor/ModelAssetDrop.h:51–72` | ModelDropRay、model_drop_ray 重复上面的射线构造，多了 finite/determinant 检查；model_drop_fallback 是 y=0 平面、前向且 <=10000 的放置策略，否则沿射线 10 个单位。 |
| `EditorLayer::model_drop_scene_position:5396` | 使用已有模型拖入射线、Bounds 和上述放置兜底，不是三角面 Picking。 |
| `EditorLayer::draw_physics_debug_overlay:4598` | 自有 world→clip→Image 像素投影 lambda，检查 w 与 0..1 深度。 |
| `EditorLayer::draw_viewport:3741` | Model Drop 标记又有一套 clip.xy/w→Image 坐标计算。 |
| `EditorLayer::draw_transform_gizmo`（:4423） | 为 ImGuizmo 单独撤销 P 的 Y flip，再使用 Image SetRect。这是外部 Gizmo 约定，不得把此 P 用作 Vulkan Screen 查询。 |
| `shaders/grid.vert:17` | GPU 中 inverse(view)*inverse(projection) 反投影。是 Shader 计算，不在本批改写或搬到 C++。 |

当前没有通用 Ray/Plane 几何模块；ModelDropRay 是局部值类型，不是可直接供 Runtime 依赖的公共类型。
intersect_ray_aabb 及选择过滤属于现有业务，后续只替换数学来源，不改变候选、距离比较、ModelNode 身份、Chunk 集合或未命中行为。
不以 Physics Raycast 替代 Scene Picking：前者仅查询已建立的 Collider，结果集合与渲染 Bounds Picking 不同。

### 2.5 Physics、C# 与 Player

- `PhysicsWorld.cpp:127` → `PhysicsScriptAccess.cpp:84` → JoltPhysicsBackend::raycast(:499) 已有最近命中 Raycast，
  支持 layer mask / trigger；非单位 direction 会按 max_distance 归一化，零/非有限方向及非法距离拒绝。
  `PhysicsScriptApi.h:39,96` 保存值结果与稳定 ID/Generation，不持有原生 Body 指针。
- `managed/SenTwin.ScriptCore/Physics.cs:145` 已通过 NativeManagedBridge 调用该路径；无 Rigidbody 的调用者也可查询。
  RaycastHit 不是 Ray；目前没有公共 Camera、Ray、Plane、Matrix4x4 类型。
  MathTypes.cs 只有 Vector2/Vector3、Quaternion、Color 及少量运算；不要再建一组 Vector。
- `src/runtime/NativeManagedBridge.h:14` 与托管对应文件当前 **ABI=6**，有 Size/AbiVersion、布局断言、callback-scoped caller handle 校验。
  `RuntimeBehaviorContext` 目前借用 mutation/physics/input，不提供 Camera 或 Viewport 查询。
  任意 Camera 对象不能伪装成当前脚本 caller 的 NativeHandle；应通过现有 caller 校验后，用稳定 Camera GameObjectId 查询。
- `PlayerSceneWindow.cpp:43–53` 采集 framebuffer 尺寸与逻辑窗口尺寸，把鼠标按两者比例变成像素，先 session.tick，再 renderer.draw_frame。
  Renderer standalone 分支不建立 Editor Dock；Game pass/CameraRenderData 和 Shader 与 Editor Game 路径复用。
  初始化及 swapchain recreate（VulkanRenderer.cpp:3208）使 Game RT 等于 swapchain extent；当前 Player 全窗口显示，没有独立 camera letterbox。
  `PlayerVulkanPresentation.cpp` 是最终纹理呈现，不是另一套相机。

## 3. 新接口的坐标契约

### 3.1 单位和原点

| 名称 | 契约 |
| --- | --- |
| World | 当前 Scene 的世界坐标，沿用 Transform/Physics 的引擎单位，不自行宣称所有资产单位都是米。 |
| View | 使用实际相机 V，前方 z<0；包括现有 Game 相机 scale 影响。不从另一个 Quaternion 约定重建 V。 |
| ViewportPoint | 左上 (0,0)，右下 (1,1)，X 向右、Y 向下；不是 Unity bottom-left viewport。 |
| DeviceDepth01 | 当前 Vulkan depth range 中的设备深度，[0,1]；本链路常规 near-side=0、far-side=1，非线性、非欧氏距离。 |
| ScreenPoint | 当前查询所绑定**输出绘制面**中的连续像素坐标，左上 (0,0)，X 右、Y 下。Editor Game=Game RT 像素，Scene 查询=Scene RT 像素，Player=Game RT 像素（正常帧等于 swapchain framebuffer）。不是桌面绝对坐标或 Dock 逻辑单位。 |
| ClientPoint | GLFW 窗口客户区逻辑单位。仅 presentation adapter 接受此类型，不把它直接传给 Screen API。 |

ScreenViewportRect 表示该相机在输出绘制面中的真实成像矩形，当前均为完整 RT；
Editor Dock 产生的 letterbox/pillarbox 则记录在 ClientImageMapping 的显示矩形中，二者不能混为同一 rect。
以后如输出面内部有黑边，只用真实的 camera image rect，不把黑边当作相机 viewport，也不预先实现新 viewport 功能。

屏幕坐标是连续坐标，不对所有鼠标无条件加 .5。只有将明确的整数 texel index 转成 texel center 时才加 .5，单列转换接口/测试。

### 3.2 唯一转换边界

Editor：GLFW client / 当前 ImGui Image logical rect → **一次**按实际 Image 与 RT extent 比例映射 → ScreenPoint。
不得先无条件乘系统 DPI，再重复乘 RT/Image 比例。ImGui 自身后台绘制负责自己的 framebuffer scale。

Player：GLFW client → **一次** framebuffer/window-size 比例映射 → 当前 Game 输出面像素；复用 SceneWindow 现有宿主边界，
若目标还未随 swapchain 更新，见第 6 节的无效帧处理。纯坐标数学不读取 DPI、窗口或 ImGui 状态。

正反映射使用同一个 ClientImageMapping；可在后续用其小型纯数学实现复用 IME 的等价换算，但本批不重构输入法。
不改变 MousePosition Action 的旧逻辑单位语义；新的 Script Screen 指针必须有明确入口，不能悄悄重解释既有 .input 绑定。

## 4. 纯数学接口草案

下面均为待实现的签名示意，不是已存在 API。命名沿用 native snake_case、C# PascalCase。
新建职责明确的 `src/math/GeometryQuery.h/.cpp`、`CoordinateQuery.h/.cpp`、`ScreenMapping.h/.cpp`，
namespace `sentwin::math`；只依赖 GLM/标准库，不依赖 Scene、EditorLayer、ImGui、GLFW、Physics、Vulkan 或 C#。

```cpp
struct ViewportPoint { glm::vec2 value; };
struct DeviceDepth01 { float value; };
struct ScreenPoint { glm::vec2 pixels; };
struct ScreenViewportRect { glm::vec2 min_pixels, size_pixels; };
struct Ray3 { glm::vec3 origin, direction; }; // factories guarantee unit direction
struct Plane3 { glm::vec3 normal; float offset; }; // dot(normal, world)+offset=0
struct ViewportProjection {
    ViewportPoint point;
    float device_depth; // may lie outside [0,1]; inspect clip flags before DeviceDepth01 input
    bool inside_xy, inside_depth;
};
struct ScreenProjection { ScreenPoint point; float device_depth; bool inside_xy, inside_depth; };
struct RayPlaneHit { float distance; glm::vec3 point; };

// QueryResult<T> owns optional value and a small QueryStatus. No logging/hidden fallback.
QueryResult<CameraProjection> make_camera_projection(const glm::mat4& view,
                                                   const glm::mat4& projection);
QueryResult<ViewportProjection> world_to_viewport(const CameraProjection&, glm::vec3 world);
QueryResult<glm::vec3> viewport_to_world(const CameraProjection&, ViewportPoint, DeviceDepth01);
QueryResult<Ray3> viewport_ray(const CameraProjection&, ViewportPoint);
QueryResult<ScreenProjection> world_to_screen(const CameraProjection&, const ScreenViewportRect&, glm::vec3);
QueryResult<glm::vec3> screen_to_world(const CameraProjection&, const ScreenViewportRect&, ScreenPoint, DeviceDepth01);
QueryResult<Ray3> screen_ray(const CameraProjection&, const ScreenViewportRect&, ScreenPoint);
QueryResult<RayPlaneHit> intersect_ray_plane(const Ray3&, const Plane3&);
```

CameraProjection 是经过校验的**只读值快照**，私有保存 V/P/VP/inverseVP，工厂一次计算派生值；
不公开四组可独立修改的矩阵、不管理 Camera 对象、不自行创建投影、不持有 Camera/Scene/RT 指针。
调用者可为一组同步查询复用它，不建立全局“当前相机”或第二套跨帧相机缓存。
Ray3 的通用创建也校验非有限/零方向并归一化；Plane3 通过点+法线或系数工厂归一化法线及 offset。

算法约定：

1. 投影：`clip=P*V*vec4(world,1)`；除 w 后 `uv=(ndc.xy+1)/2`、`deviceDepth=ndc.z`。
   P 已包含 Vulkan Y flip，不再额外执行 `1-v`；不加 `z*.5+.5`。
2. 反投影：`h=inverseVP*vec4(uv*2-1, deviceDepth,1)`，检查并除 w。
3. 射线：a=unproject(uv,0)，b=unproject(uv,1)，origin=a，direction=normalize(b-a)。
   **origin 不改成 Camera position**；当前 legacy P 的 a 是有效 device=0 裁剪面，不是配置 near。
   Physics 的 maxDistance 也从此 origin 计量。需要相机原点语义时以后另命名接口，不偷偷替换。
4. 平面：`t=-(dot(n,origin)+offset)/dot(n,direction)`，仅 t>=0 命中；不加入 Model Drop 的 10000 上限/10 单位兜底。
   ModelDropRay 后续可作为 Ray3 的兼容别名，原 fallback 策略继续留在 ModelAssetDrop，不把业务兜底混进几何库。

首批不提供相机深度便捷接口。以后如增加，应为 `viewport_to_world_at_view_depth(..., ViewSpaceDepth)`，
明确正值为 `-view.z`，不是 device depth，也不是 ray t/距离；Game 相机带 scale 时尤其不能自动声称单位等同世界距离。
禁止把 `ScreenToWorld(Vector3 screenWithAmbiguousZ)` 作为本方案接口。
ScreenToWorld 的深度由调用者显式提供，不读取 GPU 深度纹理，也不自动返回鼠标下物体的位置；
需要几何命中时组合 Ray 与现有 Physics/Bounds/Plane 路径，按各自语义使用。

### 4.1 错误与边界语义

QueryStatus 至少区分 InvalidArgument、InvalidMatrix、SingularMatrix、InvalidViewport、InvalidDepth、
BehindCamera、HomogeneousDivideFailed、OutsideImage、DegenerateRay、InvalidPlane、Parallel、Coplanar、BehindRay。
Runtime adapter 再增加 ViewUnavailable、ScopeExpired、CameraMissing、CameraNotPresented/InvalidCameraTransform，
不把“无相机/未就绪”伪装成原点或单位矩阵。

- 输入与矩阵逐元素有限；逆矩阵有限、可逆性和残差需校验，不能只依赖一个绝对 determinant 阈值。
  float 与大坐标/远裁剪面误差需用相对/尺度相关容差测试；不以失败时随意返回上一帧结果掩盖错误。
- device depth 输入必须有限且在 [0,1]；project 的 front-facing 点在屏外或裁剪区外仍返回数值及 inside 标记，不 clamp。
  首版反投影/射线的 Viewport 输入限定 [0,1]；Screen 输入不在真实 image rect 时为 OutsideImage。
  连续坐标几何边界允许 0/1；实际鼠标命中是否含右/下边界继续由各宿主原规则决定。
- View 空间 z>=0 的点不返回可用于 UI 的虚假有效坐标，区分 BehindCamera 与不可除的 w≈0。
  此契约针对当前 RH 透视相机；不在本批新增 Orthographic Camera 功能。
- 零/负/非有限尺寸拒绝；core 的有效尺寸可以小于现有 Editor “<=1 不绘制”的门限，宿主门限不因此改变。
- Ray/Plane 平行、共面、交点在射线后方分别报告；非平行且 t=0 可命中。不要任选一个共面点冒充唯一交点。
- 不对 query 的普通失败逐帧打 warning；Try 调用清空失败输出并返回状态，由业务在必要时显式诊断。

### 4.2 坐标示例与当前投影差异

取 V=identity、FOV=90°、aspect=2、near=1、far=11，P 含当前 Vulkan Y flip；世界点 (1,1,-2)。

| 项目 | 数值 |
| --- | --- |
| Viewport | (.625,.25)，世界 +Y 在画面上方 |
| 当前默认 GLM RH_NO 的 device depth | .1；不是 .55，更不是相机距离 2 |
| 显式 RH_ZO 数学夹具的 device depth | .55；这是另一个 P 的结果，不是本轮把主相机改成它 |
| 当前 P 的 device=0 中心射线起点 | (0,0,-1.8333333)，非 (0,0,-1) |
| 当前 P 对上述 UV 的射线 | origin=(.9166667,.9166667,-1.8333333)，direction≈(.4082483,.4082483,-.8164966) |
| Game RT 1920x960 的 Screen | (1200,240) |

Editor 可用区域：client 起点 (100,200)，800x600；纹理比例为 2:1。
现有 fit 输出 Image 800x400、offset=(0,100)，故实际 Image 起点 (100,300)。
client (600,400) → uv(.625,.25) → Game Screen(1200,240)；client (600,250) 在上黑边，拒绝，不 clamp 到图像顶部。
即使窗口 DPI=200%，也不能再把这个 Game Screen 乘 2。

上述数字来自所检查投影公式的代数计算，不是本轮 GPU 实测。

## 5. Runtime / C# 接线草案

推荐新增窄的 `runtime/RuntimeCameraQuery.h` 契约与 `runtime/SceneCameraQuery.h/.cpp` Scene adapter：
只接受现有 Scope、当前 Camera 稳定 ID 和宿主的纯值 view/extent 元数据，同步取得相机值快照。
不暴露 EditorLayer、Renderer 或全部服务；不把这些能力塞入 mutation API 或物理服务。

依赖方向：

```text
C# CameraRef → NativeManagedBridge → IRuntimeCameraQuery ← SceneCameraQuery
                                                           ↓
Editor Picking / ModelDrop ───────────────→ CoordinateQuery / GeometryQuery
host image/extent values ─────────────────→ ScreenMapping

SceneCameraQuery 同步读取 SceneCameraRenderData，调用上面的数学接口。
Editor/Player 生命周期只向 RuntimeBehaviorContext 绑定借用的 IRuntimeCameraQuery。
Ray3 / managed Ray → 原 Physics.Raycast(origin,direction,...)（可选重载）
```

这里新增的是一个专职借用能力，不是持有全部宿主服务的 Context 或另一套 Runtime Camera 管理器。
宿主只负责绑定/失效，Scene 继续决定当前 Game Camera，GPU 与 RT 生命周期继续归 Renderer。
MVP 只查询实际用于 Game/Player 的 Camera；不是任意 Camera 自动拥有一张 RT，也不是按名称或 EditorSelection 查找相机。

C# 可采用与当前 RuntimeUI 的 Ref 风格一致的草案：

```csharp
RuntimeCamera.TryGetGameCamera(out CameraRef camera, out CoordinateQueryStatus status);
camera.TryWorldToViewport(world, out ViewportProjection projected, out status);
camera.TryViewportToWorld(viewport, new DeviceDepth01(depth), out Vector3 world, out status);
camera.TryWorldToScreen(world, out ScreenProjection screen, out status);
camera.TryScreenToWorld(screenPoint, new DeviceDepth01(depth), out world, out status);
camera.TryViewportRay(viewport, out Ray ray, out status);
camera.TryScreenRay(screenPoint, out ray, out status);
plane.TryIntersect(ray, out RayPlaneHit hit, out status);
```

- 复用现有 Vector2/3；补最小必要 Dot/归一化等运算。Ray/Plane 为纯值，不需要 Scene/VM 调用上下文。
  C# Plane 求交可本地计算，增加 Native/Managed 对照夹具；投影/反投影则先由 Native 复用唯一算法，
  不为了 API 再引入整套 C# Matrix4x4 并承担行/列主序歧义。
- CameraRef 只保存稳定 Camera GameObjectId 与现有 Scene/Play/Runtime Scope 身份，不保存 Component/Native 地址。
  它指向该 Scope 中的逻辑 Camera 组件，逐次确认对象/组件仍存在且仍是被呈现相机；不会因相机改选悄悄指向另一对象。
  同 ID 新 Scene/新 Runtime 必须拒绝；组件移除期间查询返回缺失，不缓存跨帧组件地址。
- Native 回调沿用当前脚本 caller handle/Generation 校验，再验证目标 Camera 的稳定身份；
  返回受限 POD、状态及 owned/按现有生命周期复制的身份数据，不传 glm 对象或 Native 指针到托管侧。
- 当前 ABI=6。新增 callback/输入快照字段时，须同步 Native/Managed Size/version/layout guard，
  按届时版本有控制地升级并重建 Core/Host/Native/测试/Player 包。不能悄悄延长 ABI=6 表而不更新校验。
- 暂不修改旧 MousePosition Action。新增明确的 `Input.TryGetPointerScreenPosition(...)` 草案，
  从现有路由后的 mouse_game_view_position 发布 typed ScreenPoint、valid、surface generation/source frame，
  加入既有不可变 InputActionSnapshot/桥接；不得在 C# API 或 Camera adapter 直接轮询 GLFW。
  新 pointer 与相机输出面标记必须能配对；UI 消费按钮并不等于该坐标本身允许触发业务操作，事件消费规则不变。
- `Physics.Raycast(Ray,...)` 如加入，仅转发已有 origin/direction API；不改 Layer、Trigger、最近命中、Physics Generation 或物理更新。
  投影本身不要求 PhysicsWorld 就绪，也不要求相机对象带 Rigidbody。

## 6. 帧阶段、有效期与一致性缺口

现在的时间顺序：

- Editor Renderer 先依据上一帧 requested extent resize，在 :1172 发布 Scene 相机矩阵；
  update_uniform_buffer(:4437) 先 Runtime Tick/Scene update 再更新 UBO，随后 :1185 发布实际纹理尺寸并开始 ImGui 绘制。
  Runtime 输入采集发生在新的 ImGui Image 提交前，会借用上次显示区域；resize 期间它与新 RT 尺寸有潜在时间差。
- Player 先按新 framebuffer 尺寸映射输入并 tick，后调用 renderer.draw_frame；swapchain resize 的生效也在后者。
  因此不能把 tick(width,height) 一概视为 Renderer 已经采用该 extent 的证明。
- 现有多个消费者在不同阶段重新取得 V/P，没有完整的 camera + image mapping + RT generation 配对快照。
  本轮没有运行 resize 动态复现，以上是明确的时序风险，不声称已测得用户可见错误。

接入原则：宿主发布小型 **ViewFrameMetadata 值**，仅含输出面/代际、实际 extent、可用状态、相机来源/矩阵用途与序号；
Editor 的 presentation adapter 另持实际 Image rect。以当前已生效 RT 为准，不以 requested 大小推断。
resize 待生效或输入映射与目标代际无法配对时，新的 Screen API 返回 ViewUnavailable/ScopeExpired，
不冻结相机、不返回旧射线、不等待 GPU，不因此重排现有 Runtime/Physics/Render 帧顺序。

Scene adapter 同步读取最近已提交/发布的 SceneCameraRenderData，复用其实际 V/P；
不为一次查询提前 flush Runtime Mutation、执行 Scene update 或推进脚本。排队但尚未提交的相机变更不承诺立即可见。
相机可在 Update/LateUpdate 之间改变，回调时的查询值不等于“最终呈现帧截图”；此区别必须在 API 文档保留。

CameraProjection 数学值快照可由调用者显式复制用于一组纯数学运算，但不能作为继续访问 Scene 的授权。
CameraRef 的实时查询逐次检查 Scope/当前目标；Stop、Scene/Project 切换、目标删除/移除组件、输出面销毁后旧引用不得再访问。
Runtime provider 及 RuntimeBehaviorContext 的借用仅在同步主线程回调有效，不得捕获进任务。
没有必要让 C# 持有渲染 Frame、Vulkan image、Fence 或新的共享资源所有权。

## 7. 分步文件范围、验收与风险

| 步骤 | 文件范围 | 完成条件 / 不包含的工作 |
| --- | --- | --- |
| A. 独立数学核心 | 新 math/GeometryQuery、CoordinateQuery、ScreenMapping；CMake 小型 GLM 目标；新 tests/math | 投影/反投影、typed depth、Ray/Plane、explicit image 映射独立可测；不接真实 UI、不改主相机投影。 |
| B. 相机/成像元数据只读接线 | RuntimeCameraQuery、SceneCameraQuery；宿主的窄元数据绑定；Editor/Player 生命周期清理 | 用真实 CameraRenderData/extent，错误/代际/resize 均显式；不建立新相机选择器，不新增 RT。 |
| C. 原生调用去重 | EditorLayer 的 select_scene_object_at 射线段、ModelAssetDrop 的数学段、debug overlay/标记映射 | 每个入口逐项对照旧结果，保留 Selection/ModelNode、Bounds 命中和 fallback；不迁移 EditorLayer/Inspector 职责。 |
| D. C# 与指针快照 | MathTypes 的最小补充、CoordinateQueries.cs/CameraRef；RuntimeApi、双端 NativeManagedBridge；InputActionSnapshot；现有 Editor/Player provider | 稳定身份/版本/错误/帧配对；真实托管桥接、Play/Stop/Scene 切换回归；不替换既有 Input Actions。 |
| E. 端到端验证 | 现有 Editor/Player fixture、原 Picking 回归与受控几何场景 | 同点投影/射线一致，窗口缩放/DPI/letterbox 正确；文档区分自动与后续真窗口验收。 |

低风险首批仅 A：真实生产入口可以保持不动。B/C/D 须分别验收，不一次性更换相机数学、Picking 和 ABI。
主投影从默认 perspective 改为显式 RH_ZO 是**另外一项行为变更**，不能混在 A/C 里；
若未来专门批准，必须同时核对 Frustum/Grid/Shadow/Selection/Picking/Preview 等深度消费者并新增近裁剪回归，不能仅加全局 GLM 宏。

### 7.1 测试计划与可复用测试

已有 `SenTwinModelAssetDropTests` 只用 identity VP 检查中心射线、非法鼠标/奇异矩阵和地面 fallback，不能证明透视/深度约定正确。
`SenTwinViewRenderPolicyTests` 已覆盖 contain-fit、resize 请求和空尺寸；继续复用而不再造另一套 fit。
另复用 TransformHierarchy/Camera 属性、Physics、InputRouter、NativeManagedBridgeAbi、CSharpScriptRuntime、PlayerSceneSession/Managed 生命周期测试。
本轮只审计这些设施和 CMake 注册，不声称运行过本轮新测试或完成新构建。

新增有逻辑的回归应至少覆盖：

1. 明确 RH_ZO 与当前 legacy RH_NO 两种 P，含 Y flip；各自 project/unproject round-trip、配置 near 与实际 device=0 不混淆。
2. 中心及四角射线、origin/单位方向，非零相机平移/旋转、父层级与现有 scale；对照实际 SceneCameraRenderData，而非 CameraObject。
3. World +Y 对应屏幕上方，World +X 对应右方，Camera 后方、w≈0、屏外点/裁剪外点及状态。
4. 非有限输入/矩阵、不可逆与近退化矩阵、无效 extent/depth、远平面/大坐标精度；不返回 NaN 或假成功。
5. Ray/Plane 正交、斜交、平行、共面、反向、t=0、非单位输入/非法法线及 native/managed 一致性。
6. letterbox/pillarbox、非零 Image 起点、150%/200% DPI、X/Y 缩放不等、连续鼠标与整数像素中心区别、黑边拒绝。
7. requested/actual/image 不一致，resize 新旧代际配对、隐藏/零窗口；不通过冻结数学或 GPU 同步读回解决。
8. 原 Scene Picking 相同正常输入返回相同 GameObjectId/ModelNode 与最近距离顺序；保留 Active/Hidden/Detached/ready 过滤。
   Model Drop 原 fallback、上限与选择/命令数量不变；射线数学测试不得冒充完整 Picking 验收。
9. C# 新接口的显式深度类型、旧 MousePosition Action 语义保持、新 Screen 指针单位及 frame/surface 标记；UI/角色输入消费不改变。
10. ABI size/version 对称检查、坏布局/旧版拒绝、相机缺失/组件移除/相机改选/同 ID 新 Scene/Stop 后引用失效、回调外调用拒绝。
11. Editor 与 Player 同一 V/P/extent/Screen 输入得到相同数学结果；无 Physics 的相机也可查询，已有 Raycast 继续沿用 mask/trigger 与稳定命中身份。
12. 查询不提前提交 Runtime Mutation，不产生 Scene Dirty/Undo，不新增磁盘访问、GPU 资源或渲染等待。

### 7.2 明确保留的问题

- **确认的约定差异：** 主投影 RH_NO 与 Vulkan/Frustum 的 0..1 使用方式；兼容 CameraObject 与实际 CameraRenderData 的旋转/scale 差别；C# Forward 与 camera local-forward 差别。
- **确认的接口缺口：** 没有统一坐标查询、公开 Ray/Plane/Camera API、Script Screen 指针或 callback-scoped Camera 查询能力。
- **确认的相机现状：** CameraComponent 只有透视参数；当前 CameraRenderData 分解 world TRS，忽略 set_from_matrix 的失败返回。
  Query adapter 需在无效源 Transform 时返回 InvalidCameraTransform，不凭 identity fallback 宣称相机有效；不要顺带重写 Scene 的 TRS/shear 处理。
- **需后续定向验证：** resize/Script 相机变化时的输入/渲染快照配对、大坐标/远裁剪精度、非单位/负 scale 与父层级。
  本轮没有实机测量，不将风险写成已复现错误或性能瓶颈。
- 不实现 World Space Canvas、世界锚点 UI、GPU Picking 替换、Orthographic 新能力、新物理系统或磁盘资产格式。
  规范扩展名继续使用 `.scene`、`.prefab`、`.input`、`.project` 等；不新增产品前缀资产类型。

本阶段不要求用户手动测试，止于审计与方案；后续按新的实施指令推进，不自动修改上述现有行为。

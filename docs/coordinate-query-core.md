# SenTwin 独立坐标查询核心

2026-10-26，落实 [coordinate-query-plan](coordinate-query-plan.md) 的 A 批。
本批是数学核心，不是 Runtime/C# 接线或 Picking 重构。工作区开始有 1045 项状态，保留既有修改。
后续接线与收尾更新见 [coordinate-query-integration](coordinate-query-integration.md) 和
[coordinate-query-closeout](coordinate-query-closeout.md)；收尾增加了可显式复用的 PreparedCameraProjection，
本节“不缓存”描述针对 A 批的一次性借用入口，不代表后续调度内派生快照也重复求逆。

## 接口与依赖

`SenTwinCoordinateQueries` 静态目标只公开依赖 GLM，使用现有 glm::vec/mat 类型和标准库。
公共头在 `src/math/`：

- `CoordinateQuery.h`：World/Viewport/Screen 投影、反投影、射线。
- `ScreenMapping.h`：实际成像矩形中的 Screen↔Viewport 转换。
- `GeometryQuery.h`：Ray 归一化、Plane 构造及求交。
- `Ray.h`：原 ModelDropRay 的 origin/direction 值定义迁到此处；旧名为同类型别名，不存在第二种 Ray。
- `QueryResult.h`：状态码与 optional 值。失败没有有效输出，不用零向量或 NaN 表示成功。

没有 Scene、ImGui、EditorLayer、GLFW、Vulkan 对象、Physics 或 C# 依赖。
`QueryNumeric.h` 仅为这些查询的内部有限值、受检精度转换及齐次除法辅助，不是宿主工具集合。

```cpp
const glm::mat4 view = /* borrow/read the existing camera V */;
const glm::mat4 projection = /* existing P, including Vulkan Y flip */;
const sentwin::math::CameraProjectionView camera{
    view, projection,
    sentwin::math::ProjectionType::Perspective,
    sentwin::math::DeviceDepthConvention::ForwardZeroToOne
};
const sentwin::math::ScreenViewportRect image{{100, 300}, {800, 400}};
const auto ray = sentwin::math::screen_ray(camera, image, {{600, 400}});
if (ray) {
    const auto hit = sentwin::math::intersect_ray_plane(*ray.value, {{0, 2, 0}, 0});
    // Consume hit only when hit.success(); inspect hit.status otherwise.
}
```

CameraProjectionView **只按调用借用 V/P 引用**，调用期间须存活，不应保存进跨帧状态。
相机位置、前向与深度几何都由这组矩阵导出，不另存一份 Camera pose 或矩阵权威。
实现用局部 GLM double 临时值进行乘法、校验和逆运算，返回沿用的 float 值；没有持久矩阵缓存、Scene 指针或资源所有权。
矩阵始终是调用者实际发布的那一组，下一调用可看见源矩阵变化，不在查询里重建相机投影。

## 数值契约

- RH View 前方为 -Z，Projection 已含 Vulkan Y flip；Viewport 左上 (0,0)、右下 (1,1)，X 右/Y 下。
- Screen 是绑定输出面内的连续像素，**不是窗口逻辑坐标或桌面坐标**。实际成像区域由同一个 ScreenViewportRect 明确给出。
  当前 Editor Game 对应 Game RT；Player 正常帧对应其输出 RT。核心不猜 DPI、不拟合 Dock、不隐式加 .5 像素。
- DeviceDepth01 是实际 `clip.z/clip.w`，输入范围 [0,1]，非线性、不是相机距离。
  主相机目前的默认 GLM RH_NO 矩阵原样消费，不自动 `.5*z+.5`，不修正 Renderer。
  因此其 device=0 仍对应 `2*n*f/(n+f)` 的有效裁剪面，而非配置 near。
- 计算成功不等于可见：投影返回 `in_front`、`inside_image`、`inside_depth`，
  `inside_frustum()` 是三者合取。相机后方的有限点仍可数学成功，不能拿结果当作前方可见点。
  位于相机透视中心平面、无法齐次除法的点返回 PointAtInfinity。
- 有限屏外点可以外推与往返，不强制 Clamp；`screen_to_viewport` 另返回 inside_image。
  黑边点会保持 outside；是否允许选择/拖动由未来宿主接线继续沿用原规则，数学成功不能冒充鼠标命中。
- 设备深度越界/非有限输入、无效尺寸、不可逆/非有限矩阵、不匹配的投影元数据、输出无法以 float 表示均明确失败。
  逆矩阵检查先按规模归一化、计算 double 逆矩阵并检查残差，不以一个固定绝对 determinant 门限拒绝小尺度矩阵。
  齐次除法按 w 项消减误差检查，避免把很远但有限的点仅因 |w|<固定值误判为无穷远。

### 射线、投影类型和无限远

Ray 起点为**有效近设备深度面**：ForwardZeroToOne 为 0，ReversedZeroToOne 为 1；不是 Camera position。
方向取该点到同一射线 device=.5 内部点并归一化，不依赖固定 far 距离或 far 端点一定有限。
反向深度若与实际矩阵顺序不匹配则拒绝，不返回指向相机的伪正常射线。

纯数学接口支持 Perspective/Orthographic、forward/reversed 0..1，以及无限远透视矩阵的射线。
无限远投影 far 端的 World 反投影明确返回 PointAtInfinity，但同一投影的射线可成功。
这些额外数值夹具**不意味着引擎已经新增正交、反向深度或无限远 Camera 模式**；当前实际 Editor/Game Camera 仍是原透视/常规深度。
本批没有新增任何相机属性、Inspector 入口或 Renderer 路径。

### Ray → Plane

Plane 为 `dot(normal, world)+offset=0`。法线**不要求单位长度**，求交同时缩放法线与 offset。
调用者直接构造的非单位 Ray 也会先校验、归一化，返回的 distance 始终是世界距离，不是原 direction 的参数倍率。
零/非有限方向、零/非有限法线及非法容差拒绝。

默认 angular_tolerance=1e-6，是单位向量点积的角度门限；distance_tolerance=1e-5 使用世界单位，
仅在近似平行时判断 Coplanar/Parallel。后方交点为 BehindRay；非平行且 t=0 可命中。
没有任意远距截断、地面放置兜底、Physics 请求或 Scene 修改。

## 相对审计草案的明确调整

以本轮用户要求为准，覆盖草案里的下列临时设想：

1. 不采用持有四组矩阵的 CameraProjection 对象，改为调用期间的 CameraProjectionView 借用。
2. 后方有限投影不是失败，数学成功与前方/视锥内状态分别返回。
3. 屏外反投影和射线允许纯数学外推，containment 单列；不将它们直接接进 UI。
4. 不新增与 ModelDropRay 平行的 Ray3；迁移值定义并保留原名别名。
5. 射线使用内部深度点，覆盖无限远端点不能反投影为有限世界点的情况。

## 修改范围与验证

新增数学目标、独立测试目标，以及与实际 Camera 实现对照的兼容测试目标；SenTwinEditor 链接该库。
既有业务文件只改 `ModelAssetDrop.h` 的类型定义为别名及增加该值头 include。
其 model_drop_ray / fallback 函数、Scene Picking、UI、Vulkan 相机投影、Scene/C# ABI 均未改。

`SenTwinCoordinateQueryTests` 只链接数学库/GLM；三个测试 TU 分别首 include 公共查询头。
覆盖已知中心/四角、正反投影、实际区域/letterbox/比例、非零起点、后方/屏外分类、近远深度、相机平移旋转、
非有限/奇异/小尺度矩阵、射线单位长度、平面非单位法线/近似平行/背向/零向量、正交/反向/无限远数值路径。
`SenTwinCoordinateCameraTests` 直接使用实际 EditorCamera、SceneCameraRenderData 和旧 Camera，
检验长 far、现有 GLM 深度差异、Game TRS/scale、源矩阵借用和旧拖入射线对照；
不链接 Scene.cpp、EditorLayer.cpp、ImGui 或 Vulkan。EditorCamera 的输入 TU 需要链接 GLFW，但测试不创建窗口或采集输入。

构建环境：既有 build/sentwin、VS 2022 x64、VS bundled CMake 3.31.6、Debug、parallel 6。
A 批基线：核心/真实 Camera 测试及相关回归 14/14 通过（43.12 秒），SenTwinEditor Debug 构建通过。
不以数学测试冒充真实 Picking/UI 输入验收。A 批本身无需手动测试。
后续视口/C# 接线已在独立批次实施，修改旧调用后的验证以
[coordinate-query-integration](coordinate-query-integration.md) 为准，不把本节 A 批基线当作接线验证。

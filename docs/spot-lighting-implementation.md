# SenTwin 聚光、局部光编辑入口与集中验收 A

后续状态（2026-11-11）：聚光阴影已接入正式Spot直接项，见[聚光阴影实施与验收A](spot-shadow-implementation.md)。
下文“Point/Spot均无阴影”为10-29阶段记录，不是当前聚光支持范围；点光阴影仍未实现。

后续C#组件、Runtime Mutation、ABI8与Player接线见 [脚本阶段记录](local-lighting-script.md)。
下文“未接C#”是聚光编辑阶段的当时边界，不代表接续批次当前状态。

2026-10-29。本批接续 [点光前向照明](point-lighting-implementation.md)，只完成聚光照明及两类局部光的编辑入口、范围可视化。
**点光、聚光均无阴影**。被物体挡住的表面仍可能被照亮，不是用临时射线或硬切衰减应当“修复”的现象。
未接 C# 灯光 API，不宣称最终性能验收、独立 Player 发布实跑或完整 Unity 渲染能力已完成。
开始时已有1097项工作区修改，保留；不暂存、不提交、不清理无关文件。

## 1. 实际接线与边界

原 PointLightRenderData 泛化/更名为 `LocalLightRenderData`，Scene只发布一个 `local_lights` 值数组。
共同字段仍为稳定 GameObjectId、有效Active、颜色/强度/Range、已发布世界矩阵；新增 kind 与Spot全角对。
稳定排序key为 `(GameObjectId, LocalLightKind)`，同对象可以有一个Point和一个Spot，不能互相覆盖或去重。
Scene完整提取、常规Transform发布、运行时子树更新、父级render-only插值及配置变更均覆盖两种记录。
配置通知保留当帧已发布的显示矩阵；每次插值基于权威世界矩阵推导，不累乘前帧结果。

仍只有一个 `LocalLightViewBuilder`、一个 `VulkanLocalLightSystem`、一个set0/binding3 UBO和共享mesh.frag循环。
两类灯**合计**源池1024、候选256、上传32；源超限稳定ID/type截断，视图评分/量化/稳定排序沿用点光规则。
Scene保存全部组件；超过源上限时仍需扫描已发布源以选稳定最小key，不能宣称总CPU扫描也恒为1024项。
诊断 `VulkanRenderer::local_light_statistics(0/1)` 的 selected_ids 加 selected_kinds 共同表示当前上传记录。
0为Scene、1为Game/Player。每视图/每acquired image仍有独立持久映射Buffer，帧fence和回收权威不变。
GPU块仍为2064字节（16字节header + 32×64字节记录），没有新增Spot descriptor、逐灯整场景提交或逐帧GPU分配/等待。

普通Mesh与导入Model/Chunk、实例化与indexed/indirect回退继续共享正式mesh Shader与camera descriptor。
方向光及其阴影、环境/emissive、alpha/材质贴图及颜色空间沿用原语义，未重写BRDF。
Grid、选择描边、天空、Runtime UI/World Space Canvas未接入局部受光。

## 2. 方向、角度及裁剪

出射方向为 `normalize(mat3(publishedWorld) * (0,0,-1))`，CPU用double归一化。
它取已发布完整祖先旋转/变换轴，不用局部Euler拼方向，不对父级重复旋转，不强行从shear矩阵分解TRS。
有效非均匀缩放/shear按变换后的轴定义圆锥；负Z缩放可反转方向。Range及圆锥角不随Scale放大或变成椭圆锥。
非有限、非affine、零/近奇异变换被拒绝；Point原有规则不变。

Inspector保存/显示的Inner、Outer是**全锥角，单位度**：`0 ≤ inner ≤ outer`，`0.1 ≤ outer ≤ 175`。
CPU上传 `ci=cos(inner/2)`、`co=cos(outer/2)`，Shader用：

```text
c = dot(emissionDirection, directionFromLightToSurface)
t = clamp((c-co)/(ci-co), 0, 1)
angular = t*t*(3-2*t)
direct = existingBRDF * color * intensity * pointDistanceAttenuation * angular
```

内锥权重1，外锥之外0；不在片元调用acos/cos。相等全角单独标记硬边，cos量化后相等时也走同一分支，不除零。
无效角度在原组件/Property Registry及builder拒绝；零距离沿用Point的无定义方向保护，不输出NaN/爆亮。
先按Range球的包围AABB做现有Vulkan视锥保守裁剪，不用锥中心或窄锥误裁宽角。
Range定义为从光源到片元的径向最大距离，不是锥轴高度。

## 3. 编辑入口与Gizmo

- Hierarchy空白右键 → 创建 → 点光/聚光；对象右键的创建子对象也复用原入口。
  这些菜单在数据阶段已存在，本批核对/回归，不复制另一套创建流程。
- 菜单走 `HierarchyController::create_object → create → CreateGameObjectCommand`；创建、Selection、Revision及Undo/Redo复用原权威。
- Inspector → 添加组件：Point Light/Spot Light，要求Transform，同类不可重复；两类可共存。
- `LocalLightComponentDrawer`独立于EditorLayer，输出值/事件后走原Property Registry、协调器和唯一EditSession。
  强度、Range、内/外角的连续拖动一次历史；角度属性仍为原子Vec2，不因外角下降而偷偷修改内角。
  外角控件下限为max(inner,0.1)，两角上限175；手动数值输入也受界限约束。
- Drawer显示线性RGB、非流明的相对强度、Range世界单位/范围、全锥角及无阴影说明。
  长说明换行，接原本地化、TextDisabled/主题，不增加看似可用的Cast Shadows开关。
- 选中灯的GameObject后，Scene View显示Point三条范围圆、Spot内外锥及方向箭头；无需打开Physics Debug。
  范围外圈用主题Accent/Info、内锥TextMuted、方向Warning；线宽随既有DPI主题缩放。
- 没有通用三维Debug Draw服务，沿用现有Physics Debug的ImDrawList屏幕线叠加方式，调用已有坐标投影核心。
  几何生成在独立 `LocalLightGizmoGeometry` 中，为每个选中灯最多128段固定存储（Point96/Spot75），不生成模型资源。
  两种灯的锥缘端点均受径向Range球约束，175°不使用tan制造超大几何。
  EditorLayer只传当前选择/快照/相机/图像区域，未增加灯光算法、Selection或EditSession。
- Gizmo无输入Widget或命中区域，不进入Picking、Scene、Prefab、Undo、GPU资源或运行UI。
  ModelNode子选择不显示owner灯的Gizmo；禁用祖先/无效变换不画。它是选中辅助线、叠加显示，不宣称受场景深度遮挡。
  与已有Physics Debug一致，穿近/远裁剪面的线段可能被整段略过，未新增复杂调试线裁剪系统。
  不含可拖动锥角手柄，位置/旋转仍用原Transform/Gizmo。

## 4. 本轮文件范围

- scene/LocalLightRenderData（原Point头更名）、SceneRenderData、Scene.h/.cpp：共同发布、缓存及稳定key。
- scene/LocalLightViewBuilder、rhi/vulkan/VulkanLocalLightSystem、VulkanRenderer.cpp：共同预算/方向/余弦/类型，不变更GPU块大小或帧生命周期。
- shaders/mesh.frag：Spot角权重，Point和原方向项保留。
- editor/LocalLightComponentDrawer、EditorI18n；新LocalLightGizmo/LocalLightGizmoGeometry；EditorLayer仅增加只读绘制调用。
- tests/scene/LocalLightViewBuilderTests、LocalLightDataTests；tests/rhi/PointLightValidationTests扩为同时验证Point/Spot；CMake接线。
- 本文、架构/进度及local-lighting-plan的接续状态。

## 5. 自动验证记录

最终 **26/26 Debug CTest通过，56.82秒，0跳过**；不是沿用点光阶段或只验证组件存在。
SenTwinEditor Debug、SenTwinPlayer Debug、SenTwinEditorHeaderChecks及相关测试目标构建通过，正式mesh Shader编译通过。
沿用VS2022/x64、缓存配套VS CMake 3.31.6-msvc6、`build/sentwin`、并行6，未清缓存。
最终Drawer换行/说明更新后重新构建Editor及Prefab测试；最终Spot方向阴影共存像素断言更新后重新构建GPU测试并重跑全部回归。

实际Vulkan测试使用 **NVIDIA GeForce RTX 3060 Laptop GPU**，开启synchronization validation，
Point/Spot正式mesh Shader像素与资源销毁检查通过，**Validation错误0**。
UI旋转/World UI两项独立Vulkan回归亦通过、Validation错误0。既有两条Steam layer JSON缺失为loader环境消息，
单独记录为2，未屏蔽Validation或把skip当通过。

正式编译的`build/sentwin/shaders/mesh.frag.spv`与Player Debug暂存资源
`build/sentwin/Player/Debug/Data/Shaders/mesh.frag.spv` SHA256一致：
`301ACC49430C6F3CB2F0BC375A81CB352FA981C1562FAB69AC79FA0909F307C7`。
这证明本批Shader进入现有Player构建复制路径，**不代表独立发布包启动/视觉验收已通过**。
没有在本批测0/1/8/32灯的完整场景Release CPU/GPU成本，不将Debug测试帧时当性能收益。

日志：

- `build/spot-light-core-build-20261029.log`：CPU、共同预算及Gizmo几何/Shader夹具构建。
- `build/spot-light-debug-build-20261029.log`：Editor/Player/Prefab/头检查首轮构建。
- `build/spot-light-focused-ctest-20261029.log`：Scene/创建/真实Drawer及数学/GPU三项聚焦通过。
- `build/spot-light-final-debug-build-20261029.log`：最终Drawer、Scene及方向阴影/UI/Player服务回归目标构建。
- `build/spot-light-gpu-final-build-20261029.log`：最后Spot方向阴影独立性像素断言构建。
- `build/spot-light-regression-build-20261029.log`、`build/spot-light-final-ctest-20261029.log`：最终26项回归。

复跑新增能力（原GPU目标名保留，已包含两类灯）：

```powershell
ctest --test-dir build/sentwin -C Debug -V --output-on-failure -R '^SenTwin(LocalLightData|LocalLightViewBuilder|PointLightValidation)Tests$'
```

覆盖：角度/相等角/宽角/非法数、父级旋转/非均匀/镜像归一化、混合预算与同owner key、保守裁剪，
范围几何/方向/有限Bounds；Scene发布两种灯、显示插值不累乘、配置不跳回物理姿态；
Scene/Prefab/恢复、Add约束、实际Hierarchy创建入口、原命令Undo/Redo/Scope/编辑锁；
真实ImGui鼠标拖动两种灯的强度/Range及Spot内外角，校验一条历史与精确Undo/Redo，说明文字不覆盖控件事件。

GPU测试沿用 `SenTwinPointLightValidationTests` 名称（覆盖已扩为两类），真实运行正式mesh.vert/mesh.frag，
包含实际Assimp导入且生成Chunk的indexed/instanced/indirect像素检查、内锥/半影/外锥/背向/等角/宽角/
非法/零距/混合Point+Spot/方向阴影独立性。夹具不等于完整VulkanModelDrawPass流式调度或独立Player窗口运行。
手动验收A未执行，当前不能声称视觉验收通过。C#灯API、完整Release性能与独立发布运行不在本批交付中。

## 6. 集中手动验收 A：最小场景

先正常关闭旧编辑器，用本轮新Debug版本打开测试Project。创建独立 `LocalLighting.scene`，不要覆盖工作Scene。
以下坐标均为世界单位；角度为Inspector的度值。Scene视图即可先验收，不必Play。

不要让Hub仍打开旧安装版来测试本轮。可在PowerShell运行（第二个路径换成你自己的真实`.project`）：

```powershell
& "E:\Dev\NexusEngine\build\sentwin\Debug\SenTwinEditor.exe" --project "E:\YourProject\Demo.project"
```

1. Hierarchy空白右键 → 创建 → 3D对象 → Plane（平面），命名Ground：位置`(0,-0.5,0)`，旋转`(0,0,0)`，缩放`(12,1,12)`。
2. 同处创建Cube：位置`(0,0,0)`、缩放`(1,1,1)`。导入/拖入一个已有模型到`(2,0,0)`附近，
   调整其缩放/高度，使包围盒约1–2世界单位并落在地面上；不改变导入格式或为测试强制加载最高LOD。
3. Project空白右键 → 创建 → 材质，建立`Neutral.mat`。在材质Inspector设置Base Color RGB为`(0.25,0.25,0.25)`、
   Metallic为0、Roughness为0.7，不配发光贴图。将材质拖到Ground和Cube（或其Mesh Renderer的材质引用）。
   导入模型可先保留自身材质，用来确认实际材质/Chunk也受光；需要对照时用其既有材质Override入口，不改导入文件。
   内置Cube原本每面带彩色顶点色，原Shader会乘该色；中性材质不会抹掉它，本批没有改此历史行为。
   因此以白顶点色Plane和中性导入模型判断纯红/蓝光色，Cube用于检查普通Mesh受光与移动，勿把原面色误报为点光串色。
4. 选中原Directional Light，把Intensity从默认1降到`0.05`；保留其原阴影设置。
   **当前没有环境亮度控件**：原材质环境项固定为`baseColor × 0.18 × AO`。
   不虚构“环境强度”菜单，不改全局色彩管理；中性灰0.25把环境底色贡献降至约0.045，配合弱方向光突出局部光。
   这降低的是该测试材质的环境底色贡献，不等同于新增可调环境系统。如果需要独立环境亮度，另行定义后续范围。
5. Hierarchy空白右键 → 创建 → 点光：位置`(-2,2,1)`；Linear RGB`(1,0,0)`、Intensity`6`、Range`7`。
6. Hierarchy空白右键 → 创建 → 聚光：位置`(2,3,2)`、旋转`(-60,0,0)`；
   Linear RGB`(0,0,1)`、Intensity`12`、Range`8`、Inner全角`25`、Outer全角`50`。
   默认局部-Z经X=-60°旋转朝下/朝-Z，蓝色光斑应落在模型附近地面；以选中后的方向箭头检查朝向。
7. 用Scene相机从上斜视覆盖Ground/Cube/模型。若LDR局部饱和，先降低两灯Intensity；不要提高环境或曝光来“修正”锥边。
   Game对照时，把运行Camera放在能看到同一组物体的位置，打开Game窗口；两个视图各用自己的相机选灯。
8. 保存`.scene`，关闭后重开；两灯配置、Transform和材质引用应保留。

验收要点：

- 红色点光四周衰减、Range边缘平滑；蓝光内锥稳定、半影平滑、外锥及背向无该灯贡献。
- 转动聚光、移动父对象/灯/相机，观察Cube和导入模型一起正确受光；选灯可见范围球/内外锥/方向。
- 连拖Intensity/Range/内角/外角，松开后一次Undo恢复；Redo还原。创建/删除/Duplicate也检查Undo/Redo。
- 将Inner=Outer观察硬边，测试Outer=175宽角，不应NaN/爆亮；Range不随Transform缩放。
- 禁用/删除灯再恢复、切Scene后不残留旧灯；Scene/Game同时打开不互相串光。
- 阴影只来自原方向光。**局部光可照到遮挡物后方**，不要把这项预期行为误报为阴影失效。
- 不以ImDrawList范围线的叠加可见性判定受光或遮挡，范围线不是场景几何。

请反馈截图/视频、Scene/模型、两灯配置、Scene还是Game视图及具体哪一步异常。
本批在此暂停，等待验收A；不自动进入局部光阴影、C#或最终性能阶段。

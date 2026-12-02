# SenTwin PointLight 前向实时照明

本文是点光阶段记录；后续Spot接入、两类灯编辑入口与当前集中手动验收A见
[聚光实施记录](spot-lighting-implementation.md)。下文“Spot未实现”是当时阶段边界，不代表接续批次的当前状态。

2026-10-29。本批只接 PointLight，无阴影；SpotLight 仍只有组件/命令/保存能力，不发光。
不改方向光阴影、材质模型、模型导入、Chunk/LOD/Meshlet/Hi-Z/GPU Cache 调度。
本轮开始已有1087项工作区修改，保留，不暂存、不提交。

## 数据、失效与所有权

`SceneRenderData::point_lights` 是纯值数组：稳定 GameObjectId、祖先有效 Active、
PointLightData、已发布完整世界矩阵。数组按 ID 排序，没有组件或 GPU 指针。
Scene extraction_scope 与 local_lighting_generation 隔离 Scene 寿命及内容/运行显示姿态。
组件仍是灯配置唯一权威，未给 LightObject 增加点光副本。

完整提取发布数组；属性通知用二分查找原地更新，不使模型代理缓存 dirty。
运行时 subtree Transform patch 更新子灯；render-only 父级插值从当前权威子世界矩阵乘 display delta，
不累乘上帧结果。仅改灯配置保留当前已发布的插值矩阵，不在帧中跳回物理姿态；
常规Scene Transform更新对现有已发布灯做值/姿态核对，未变化不推进局部代际，不重建模型代理。
删除、Active、结构变更、恢复走原 Scene 失效入口。
无相机、无成像尺寸或非法视图发布0灯；Scene 替换不复用旧值。

`LocalLightViewBuilder` 不依赖 Scene、Editor、Vulkan 或托管层，不保留借入数据地址。
`VulkanLocalLightSystem` 只拥有每视图×swapchain-image Buffer、映射和选灯缓存；
相机 Descriptor Set 仍归原 Renderer。未增加组件对象或几何调度权威。

## 世界变换与照明语义

- Point 的位置为完整世界矩阵的平移列；父级旋转/缩放影响子灯位置，不重复变换。
- Range 是世界单位半径，不随 Transform Scale 缩放。Point 自身旋转不改变球形照明。
- 非有限、非 affine（底行容许1e-5逆矩阵乘法舍入）、零缩放或相对行列式≤1e-6的变换不贡献；
  支持有效镜像/非均匀缩放/shear。
- Color 为线性 RGB，Intensity 为非物理相对强度，沿用数据阶段边界。
- `d <= 1e-6` 时光线方向无定义，直射为0；其他位置为
  `max(1-(d/Range)^4,0)^2 / (1+d*d)`；Range 外为0，边缘连续且一阶导数趋零。
  近源衰减有界，不使用无上限的1/d²。
- 复用现有简化 diffuse/specular（不是 GGX/PBR 升级）；原方向项数学顺序不变，
  环境/AO、emissive只算一次，方向阴影只乘方向项。
- 当前 mesh 材质格式/Shader没有独立 Unlit 模式；未发明或复用未知材质 flag。
  原本不受光的 Grid、天空、选择遮罩/描边、Runtime UI 使用其他 Shader，未增加局部光计算。
- 保留纹理原 sRGB 解码和最终输出路径，不另加 gamma、曝光或色调映射。
  RGBA8 UNORM 离屏仍是 LDR，强光可饱和；局部光不投影，墙后的表面也可能被照亮。

## 裁剪、预算与确定性

每视图独立读取其真实 P*V、相机位置及有效 extent。沿用 Vulkan 实际 `0<=clip.z<=clip.w` 裁剪；
不把主相机默认 GLM RH_NO 矩阵偷偷改成 RH_ZO。Range 球的包围 AABB 与已有 Frustum 相交，
这是保守裁剪，不只测灯中心，不做灯的 Hi-Z 遮挡剔除。

1. 在有效、Active、非零强度记录中按稳定 ID 留前1024个源。
2. 视锥相交后，按 `I * linearLuminance * R²/(R²+cameraDistance²)` 计算 double 分数；
   `floor(16*log2(1+score))` 降序，同桶按 ID 升序。
3. 候选上限256，最终上传上限32；上传前再按 ID 升序，以固定顺序累加。
4. 源选择用固定1024项堆，候选工作数组固定1024项；不会按每帧容器随机顺序截断。
   Scene保存全部灯；源超过1024时扫描全部已发布灯以确定稳定最小ID，只有视锥/评分限制为最多1024项。
5. 静止 key（Scope/局部代际/P*V/相机位置/extent/valid）复用结果；相机移动仅重新选灯，
   不因查询反查 Scene、加载模型或修改几何需求。

这是有上限的 Forward MVP，不是逐像素最优选灯。稳定ID源截断可能丢掉更重要灯；
量化降低小变化换灯，但不能保证超过32灯时完全没有预算边界跳变，也没有时间滤波或滞回。
32次片元循环和透明 overdraw 有真实成本，未承诺全场景无限灯数。

开发诊断：在调试器对 `VulkanRenderer::local_light_statistics(0)` / `(1)` 查看 Scene / Game（Player也是1）。
包含 source、inactive、invalid、source_dropped、frustum_culled、candidate_dropped、upload_dropped、
uploaded、selected_ids、view_valid、rebuilds、cache_hits；常量上限在 LocalLightViewBuilder.h。
`local_light_system_.bytes_uploaded()` 是生命周期累计拷贝字节。无逐帧 Console 日志或新常驻调试窗口。

## GPU ABI、共享绘制与生命周期

原 set0 binding0相机/方向光、binding1/2方向阴影、set1材质保持不变；新增 binding3 fragment UBO。
显式 std140：16字节 `uvec4 count`，32条64字节记录（4×vec4），总2064字节，CPU断言大小/偏移/16字节对齐。
Point用 position_range、color_intensity；后两vec4预留且为0，不代表已支持 Spot。
设备 maxUniformBufferRange 在初始化校验；第一次绑定即全零有效块。

Scene/Game各自 N 个持久映射 HOST_VISIBLE|HOST_COHERENT Buffer，N是swapchain image数，
不是frames-in-flight数。原Descriptor Pool UBO容量由2N增为4N，Set数仍2N。
按原当前frame fence与acquired image的 images_in_flight fence完成后写该image；
每槽独立比较字节，未变化不复制，0灯也清 count 和尾槽，不借另一视图数据。
3张image时载荷总计12384字节，不含驱动对齐/分配开销。
初始化/交换链重建/退出沿用原安全点；没有新增逐帧 Buffer、Descriptor、staging、
GPU读回、磁盘访问、QueueWaitIdle 或 DeviceWaitIdle。

普通 Mesh 和 VulkanModelDrawPass 的导入 Model/Chunk、实例化、indirect/indexed回退
均消费原 mesh pipeline 和 camera descriptor，点光在共享 mesh.frag 中一次累加，未逐灯重绘。
测试夹具的像素读回及 fence等待只存在测试代码，不进入生产路径。

## 文件范围

- 新增 scene/PointLightRenderData、LocalLightViewBuilder；SceneRenderData/Scene.h/Scene.cpp 的发布和patch。
- 新增 rhi/vulkan/VulkanLocalLightSystem；VulkanRenderer.h/.cpp 的布局/池/初始化/绑定/视图上传接点。
- shaders/mesh.frag；未修改其他生产 Shader、Vertex ABI、材质布局或导入调度。
- tests/scene/LocalLightViewBuilderTests、LocalLightDataTests；tests/rhi/PointLightValidationTests、
  tests/fixtures/point-light-plane.obj.in（CMake复制到build下的.obj），及 CMake 接线。
- 本文、local-lighting-plan/data、architecture、editor-progress 的阶段状态。

## 本轮验证

最终 **26/26 Debug CTest通过，42.72秒，0跳过**，不是沿用数据阶段结果。
包括 Point发布/属性/Scene/Prefab、CPU选灯、正式mesh Shader GPU像素、方向阴影builder/material/
caster/resource、选择描边策略、Runtime UI旋转与World UI Vulkan、Meshlet可见性、批次/视图策略、
Hierarchy/Inspector命令和UI、PlayerSceneSession。所有目标先针对当前源码重编译。

构建环境：VS2022 x64、缓存配套VS CMake 3.31.6-msvc6、`build/sentwin`，`--parallel 6`；未清缓存。
**SenTwinEditor Debug、SenTwinPlayer Debug、SenTwinEditorHeaderChecks、相关测试目标均成功**。
最后Scene/显示姿态配置修复后再次构建Editor、Player及Prefab/PlayerSceneSession测试服务。
新公共CPU/GPU头亦由以其为首include的测试翻译单元独立编译。
Release仅额外构建CPU builder测试用于测量，不宣称完整Editor/Player Release构建或发布验收。

GPU测试真实执行（非skip）：**NVIDIA GeForce RTX 3060 Laptop GPU**，
正式mesh Shader + synchronization validation，包含退出销毁检查，**Validation错误0**。
两条SteamOverlay/Fossilize layer JSON路径缺失为环境loader消息，单独计数2，未屏蔽Validation。
Runtime UI两项Vulkan回归亦报告Validation=0；它们验证原UI路径，不替代完整编辑器窗口回归。

正式Shader输出 `build/sentwin/shaders/mesh.frag.spv` 与Player Debug已暂存资源
`build/sentwin/Player/Debug/Data/Shaders/mesh.frag.spv` 的SHA256均为
`221DFB45F2D778F2C06F71F10CA3BB3D4BB0D068F2D736A1EB7964CF36983886`。
未增加新Shader文件名，原CompileShaders/Player复制清单可复用；这不是完整发布安装包实跑。

CPU测量：独立LocalLightViewBuilderTests、1024个有效同域源灯，10次预热+200次强制换generation重选，
`steady_clock`逐次计时再排序。Release `/O2 /Ob2` 三次p50为0.2454–0.2456 ms/视图，
p95为0.2507、0.2579、0.2507 ms/视图；Debug最终p50=2.9911、p95=3.1836 ms/视图。
**Release p95略高于方案≤0.25 ms目标，未宣称达标**；这是单机小夹具，不是工业场景或GPU帧时。
固定大小工作区、静态缓存命中及同槽不重复上传有测试；相机变化仍需重选，未测32灯GPU开销。
测试框架对Release测试源现有`/UNDEBUG`策略会产生D9025覆盖提示；未修改该全局策略，
配置标签改用CMake `$<CONFIG>`，不以NDEBUG猜测构建类型。

中间失败保留：GPU夹具初次编译的VkInstance/instance buffer同名和VkImageAspectFlags窄化，
已修复夹具后重建并执行真实GPU测试；未降低断言、屏蔽Validation或改生产着色掩盖失败。

日志（均在build，不纳入提交）：

- `point-light-final-debug-build-20261029.log`：方向阴影/UI/描边/独立头等构建。
- `point-light-final-verify-build-20261029.log`：Meshlet/批次/视图策略与点光GPU测试构建。
- `point-light-final-source-build-20261029.log`：最终生产源码的Editor/Player/Scene测试服务构建。
- `point-light-final-ctest-20261029.log`：26项完整Debug回归及实际GPU证据。
- `point-light-release-cpu-final-build-20261029.log`、`point-light-debug-cpu-final-build-20261029.log`：
  测试配置标签修正后的CPU构建。
- `point-light-release-cpu-final-ctest-20261029.log`、`point-light-debug-cpu-final-ctest-20261029.log`：
  Release三次重复与Debug补跑通过；不把同一测试重复三次称为三个不同测试。
- `point-light-gpu-build-20261029.log`：中间夹具编译失败；retry与gpu-ctest日志保留修复后首次GPU通过。

复跑关键点光测试：

```powershell
ctest --test-dir build/sentwin -C Debug -V --output-on-failure -R '^SenTwin(LocalLightData|LocalLightViewBuilder|PointLightValidation)Tests$'
```

CPU测试覆盖世界光值patch、父级姿态及render-only不累乘、Scene隔离、属性不重建Mesh缓存，
裁剪、1025/256/32预算、排列无关、无效输入、有限衰减及布局。
GPU夹具使用正式 mesh.vert/mesh.frag SPIR-V、真实 Vulkan + synchronization validation、
生产LocalLightSystem、生产Vertex/GpuInstanceData布局。验证像素衰减/边界、0距离、
方向光/方向阴影隔离、两彩灯、0灯清除、Scene Scope、两视图×三image分离与静态无重复上传。
通过生产AssimpMeshImporter生成实际Mesh/Chunk，验证 indexed/instanced/indirect Shader路径。
它不执行整个VulkanModelDrawPass的流式加载/LOD/Hi-Z调度，也不模拟交换链乱序acquire；
共享管线接线与既有调度回归应单独列明，不把手工提交Chunk说成端到端工业场景验收。

本阶段不要求独立手动验收。尚未执行：Editor/Player真实窗口点光视觉、复杂导入工业场景、
32灯GPU时间、长期多帧压力及发布安装包实跑；Spot接入后统一集中验收。
没有实现Spot照明、局部阴影、C#灯API、Forward+/Clustered、物理光单位或HDR。

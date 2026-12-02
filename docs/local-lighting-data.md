# SenTwin 点光/聚光：组件、命令与保存阶段

当前（2026-11-13）Spot/Point 已接正式直接光阴影，配置/采样/更新契约见[局部阴影接口](local-shadow-interface.md)，
最终自动证据和待人工验收B见[交付记录](local-shadow-final-acceptance.md)。下文保留各历史数据阶段边界。

2026-11-08追加[局部阴影配置/资源基础](local-shadow-plan.md)：每类五个阴影作者字段（默认关闭），组件data_version写2、兼容1，
原命令/快照/Scene/Prefab/Play恢复及字段覆盖继续复用；尚无Point/Spot阴影采样，不覆盖下面子批历史边界。

日期：2026-10-28开始，2026-10-29收尾。接续 [局部照明方案](local-lighting-plan.md)。
本批只接入数据与编辑/保存闭环，**没有接入实际光照、Shader、GPU灯列表或局部光阴影**。
本批不要求手动测试，不将组件出现或构建成功描述为场景已被照亮。

## 数据契约

- PointLight：线性RGB Color=(1,1,1)、相对Intensity=1、世界单位Range=10。
- SpotLight：相同三字段，加Inner Spot Angle=20°、Outer Spot Angle=30°，均为全锥角。
- 沿用户最新要求，不实现方案中曾建议的独立Enabled；有效Active直接来自原GameObject/祖先链。
  组件没有另一份Active、Transform、位置、方向或LightObject。后续空间姿态消费原Transform。
- Color每分量[0,1]，Intensity[0,10000]，Range[.001,100000]；全部有限。
  角度满足0≤Inner≤Outer、.1≤Outer≤175。非法输入拒绝、保留原值，不钳制后悄悄成功。
- `LocalLightData.h` 统一校验组件、Registry、Snapshot及JSON读取的值；`set_data`验证完整候选后原子赋值。
  内外角相等定义为硬边锥。此阶段只保存该语义，不执行角衰减或可能除零的照明计算。
- 新组件位于 `sentwin::scene`；PointLight/SpotLight内部ComponentType只追加在枚举末尾。
  稳定类型ID为0x00110001/0x00120001，原ID不变；同对象可各有一个Point与Spot，均要求Transform。

## 编辑、命令和失效

ComponentDescriptor登记Add/Remove；Hierarchy创建走原CreateGameObjectCommand，局部光为普通可删除/复制对象，
不扩展Camera/Directional的原保护。Inspector使用独立值Drawer，经原Property Registry、
InspectorPropertyEditCoordinator、ComponentPropertyCommand和唯一EditSession预览、取消与提交。
复用原灯图标及中英文本地化；没有将灯光算法搬回EditorLayer。

7个原子属性：Point Color/Intensity/Range，Spot Color/Intensity/Range/Angles。
Spot Angles是Vec2(inner,outer)原子属性，界面仍显示两个控件；任何预览、Undo/Redo或Prefab覆盖都是完整角度对。
非法交叉角度拒绝，不自动修改另一角。连续输入一次历史，预览不推进Revision，提交才进入原SceneRevisionState；
无变化不增加历史；Escape回滚；Play持久编辑锁及旧Scope拒绝复用既有规则。

新增LocalLighting impact与Scene/SceneRenderData的独立local_lighting_generation。
不复用会改选directional_light_的旧Lighting通知，方向光及shadow_settings_generation不因局部属性改变而更新。
局部属性只修补已发布缓存的内容/局部光代际，不令整个SceneRenderData dirty，也不重建所有RenderProxy。
结构变更继续走原Scene组件/对象路径；局部属性、祖先Active/Transform、reparent、运行姿态、复制/删除和恢复
覆盖必要派生失效。Stage A没有发布局部灯空间数组；实际世界光列表、裁剪、限额和GPU上传留给后续批次。

## 保存、快照、Prefab与Player

Scene v5仍保存原components[]，新类型名PointLight/SpotLight、data_version=1；Prefab沿原格式保存组件Snapshot。
不增加新资产扩展名，不改UUID、旧组件类型ID或方向光默认值。旧Scene/Prefab没有这些组件时不自动加灯。
缺失必需新字段、错误数据版本、非有限/越界值或非法角度拒绝；Scene读取先验证新字段，再替换现有Scene。

接入ComponentSnapshot的capture/validate/restore/type、创建GameObjectSnapshot、子树capture/clone精确比较、
Duplicate、Delete/Undo、Prefab数据/实例化/覆盖/Revert与属性级同步，以及Authoring Snapshot/CandidateSceneState/Play恢复。
Runtime或GPU派生状态不序列化。新组件不是资源，变化不触发模型导入、Chunk/LOD需求或GPU资源管线。

PlayerBuildPreflight和PlayerSceneSession组件白名单接受新类型；Preflight与Scene/Prefab共用相同数据校验，
不会把局部灯RGB误验为RGBA。Player运行Scene可保留这些组件，**但仍没有局部照明输出**。
本批未增加C#灯访问/Mutation、NativeManagedBridge字段或ABI版本，也未改变Shader打包清单。

## 实际文件范围

- 新数据：LocalLightData、PointLightComponent、SpotLightComponent、LocalLightSerialization四个小型头。
- Scene/保存：Component/PropertyId/PropertyRegistry/Property impact、ComponentSnapshot、GameObjectSnapshot、
  GameObjectSubtreeSnapshot/Clone、Scene/SceneRenderData、SceneAuthoringSnapshot、CandidateSceneState、SceneRestoreTransaction、
  PrefabAssetSerializer、PrefabOverrideService、PrefabInstanceSyncService。
- 编辑：ComponentDescriptorRegistry、LocalLightComponentDrawer、InspectorPanel/PropertyEditCoordinator、HierarchyPanel、EditorIconAtlas、EditorI18n。
- Player：PlayerBuildPreflight、PlayerSceneSession；测试与CMake接线。
- 未改：mesh Shader、VulkanRenderer光照/Descriptor/Buffer、方向光阴影系统、C# API、模型加载/渲染调度。

## 自动验证记录

回归包括默认/非法值/边界、完整角度对、原属性命令/Revision/Undo/Redo/Escape/无变化、Scope隔离和同ID新Scene拒绝，
父级Active、Scene保存加载与旧格式、新组件删除恢复/Duplicate/Delete Undo、Prefab恢复/覆盖/Revert，
以及原Authoring恢复流程。独立公开头编译检查不链接EditorLayer。

最终验证：**20/20相关CTest通过，0失败、0跳过，42.71秒**（Debug，串行）。
包含新增LocalLightDataTests、组件注册/快照、Prefab、Hierarchy/Inspector/物理/UI Drawer回归，
实际Hierarchy/Inspector ImGui截图回归，以及Player预检/原生托管Scene生命周期和方向光阴影CPU契约/caster测试。
没有重录旧截图基线；新灯实际OS鼠标输入/正式Vulkan窗口不是本批验收内容。

SenTwinEditor Debug、SenTwinEditorHeaderChecks及全部本次所运行测试的承载目标重新编译成功。
既有SenTwinManaged Debug链构建成功；没有新增或改变托管灯API。
PlayerSceneSession测试使用更新后的正式服务库加载含Point/Spot组件的包内Scene，检查组件没有被丢弃；
这不是SenTwinPlayer独立窗口的灯光视觉验证，也未在本批另构建完整Player可执行程序。

构建沿用build/sentwin、VS 2022/x64、Debug、并行6与缓存配套VS CMake 3.31.6-msvc6。
Component/Scene/Snapshot公共头改变会传播重编译；未清缓存，未承诺本批编译或运行性能提升。
新增属性回归以非空Mesh提取缓存的存储身份不变验证“属性修改不触发全提取”，另校验方向光ID/Generation及阴影设置代际不变；
这不是大模型FPS实测。没有修改RenderProxy构建/模型导入算法。

中间失败如实保留：扩展Play恢复测试后缺少SceneRestoreTransaction/PlayModeIdentity链接源，
已在测试承载目标接入原实现；新测试最初漏初始化日志服务导致崩溃，补齐日志生命周期后通过。
夹具还显式添加必需Transform，并使用隔离临时Project，避免读取默认空项目路径。
这些修改没有放宽生产校验、屏蔽日志或降低断言。
最终日志中的非法Scene载入错误、旧测试的受控属性失败/过期Scope警告属于预期负向用例，不是运行失败。

日志：

- `build/local-light-data-debug-final-build-20261028.log`：Editor/独立头/Player服务/快照/方向阴影测试构建。
- `build/local-light-data-last-build-20261029.log`：最终Drawer ID隔离、夹具更新后Editor及测试增量构建。
- `build/local-light-data-final-ctest-20261029.log`：最终20项完整测试输出。
- `build/local-light-data-debug-build-20261028.log`、`local-light-data-focused-tests-20261028.log`：保留中间链接/夹具失败。

复跑最终测试：

```powershell
ctest --test-dir build/sentwin -C Debug --output-on-failure -V -j 1 -R '^(SenTwin(LocalLightData|ComponentDescriptorRegistry|ComponentSnapshot|PrefabData|CameraLightDrawer|InspectorPanel|InspectorTransform|InspectorResource|InspectorUi|HierarchyController|HierarchyPanel|HierarchyUi|UIComponentDrawer|PhysicsDrawer|PlayerBuildPreflight|PlayerSceneSession|PlayerManagedLifecycle|DirectionalShadowViewBuilder|DirectionalShadowMaterial|ShadowCasterCollector)Tests)$'
```

新测试由SenTwinPrefabDataTests承载，命令行为`--local-lights`，不是独立同名build target。
以上为数据阶段结束时状态。后续Point世界灯数据、视图选灯、真实着色与GPU上传接入情况
见 [Point前向照明](point-lighting-implementation.md)；Spot照明、C#灯访问与集中视觉验收仍未完成。
保留本轮开始时1077项工作区修改，不暂存、不提交、不清理无关文件。

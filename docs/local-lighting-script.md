# SenTwin PointLight / SpotLight Runtime 脚本接线

当前（2026-11-13）五项已有阴影脚本配置已作用于正式 Spot/Point 阴影，ABI8布局未改变。
字段范围、深度单位及GPU边界见[局部阴影接口](local-shadow-interface.md)，自动/人工验收状态见[交付记录](local-shadow-final-acceptance.md)。
以下为对应日期历史记录。

2026-11-08：[局部阴影配置/资源基础](local-shadow-plan.md)追加`CastShadows`、`ShadowStrength`、`ShadowBias`、`ShadowNormalBias`、`ShadowResolution`。
共用原组件校验/延迟Mutation/身份令牌/读己之写；仅配置资源，当前无局部阴影画面。
ABI8结构/大小/回调表不变，追加opcode8..13（8为ShadowRead，9..13为五项写入）；ShadowRead明确复用响应R/G/B/Intensity/Range为
cast/strength/projected bias/world normal bias/resolution，不占用Reserved字段。旧Native对新opcode明确拒绝，新API不静默成功；旧操作语义不变。
这是加法能力，不以二进制布局不变宣称旧Native已实现新功能。

2026-10-29，接续[聚光阶段](spot-lighting-implementation.md)。只补脚本、Runtime Mutation及Player接线；
没有独立灯服务、第二份Transform/Active/命令历史或局部光阴影，World Space Canvas仍默认无光照。
保留工作区已有修改，不暂存、不提交，不变更模型或Chunk/LOD/Meshlet/Hi-Z/GPU Cache调度。

## 公共API

```csharp
if (GameObject.TryGetPointLight(out var point))
{
    point.Color = new Vector3(1, 0, 0); // Linear RGB, no Alpha.
    point.Intensity = 3;
    point.Range = 10;
}
if (GameObject.TryGetSpotLight(out var spot))
{
    spot.SetAngles(20, 50); // FULL cone degrees, atomic pair.
    spot.InnerSpotAngle = 25;
    spot.OuterSpotAngle = 60;
}
```

沿TryGetRigidbody风格增加TryGetPointLight/TryGetSpotLight；GameObject.PointLight/SpotLight为缺组件时抛异常的便捷getter。
引用是readonly值类型，仅保存稳定GameObjectId、灯种类、Scene Scope、Play Session、Runtime Epoch和组件实例identity，
没有组件指针或Scene所有权。IsValid在非回调/过期时false；非法读写用SenTwinApiException体系拒绝，不把零值当成功。

| 属性 | 类型/契约 |
| --- | --- |
| Color | Vector3线性RGB，[0,1]，无Alpha，不额外gamma转换 |
| Intensity | float，[0,10000]相对直射强度，不是流明/坎德拉 |
| Range | float，[0.001,100000]世界单位，不随Transform Scale缩放 |
| InnerSpotAngle / OuterSpotAngle | float，度/全锥角；0≤inner≤outer，0.1≤outer≤175 |
| SetAngles(inner,outer) | 原子角度对；相等角为硬边 |

位置、旋转继续通过原TransformHandle，Position遵循现有父级局部坐标约定。
没有C#范围/角度规则副本；NaN/Infinity/非法范围由原生组件valid_local_light拒绝，提交由原Property Registry再次验证。

## 依赖、身份和队列

原SenTwinBehaviour回调 → NativeManagedBridge → RuntimeBehaviorContext/World MutationQueue → 原Editor/Player Mutation sink
→ SceneRuntimeMutation灯属性白名单 → Property Registry/LocalLighting通知 → 原每视图选灯和per-image上传。
RuntimeLocalLight、LocalLightBridge只是值类型及校验/ABI转换函数，不拥有Scene或调度生命周期。
IRuntimeMutation增加窄的read_local_light；Editor和Player委托相同Scene读取函数，直接查目标组件，
不调用extract_render_data、磁盘、GPU或布局服务，不创建资源。

Scene Scope复用全局唯一render extraction scope，而非每个Scene都从1开始的局部lifetime计数。
Point/Spot各有运行期单调instance_identity，复制/clone/恢复生成新identity；不序列化，不改变稳定组件类型ID或data_version。
入队前和落地均校验Scope/Session/Epoch/组件identity，所以删除重加、同ID换Scene及Stop不能让旧请求修改新目标。
禁用对象不销毁组件引用，但原有效Active使其不再发光；原对象创建/组件注册/删除生命周期继续适用。

只增加Point Color/Intensity/Range、Spot Color/Intensity/Range/Angles的SetValue白名单，不开放任意Registry属性。
同一回调连续修改Inner/Outer时，读取会在已提交值上叠加**原待提交队列**的同身份属性，不增加第二份灯缓存。
单角setter在原生组装Vec2角度对；读取可看到已排队的写，不代表已提交。目标若随后删除，落地仍拒绝并由原MutationFailed路径报告。
完全相同候选不入队，Registry还有no-change保护，不因重复灯配置修改推进代际或历史。
该保证针对灯配置；Transform沿用现有Mutation语义，不在本批重写全部Transform失效策略。

Awake/OnEnable仍由原World initialize调度。Editor在EnteringPlay且Scene Runtime身份已激活时可绑定灯引用；
Awake写只入原队列，在Enter完成后的正常安全Tick提交，未打开Editor accepting_commands或新增调用链。
Pause无Update，Step一次固定步；Stop停止请求、清队列/实例，并通过原作者快照/RestoreTransaction恢复编辑值。
运行写不进入Undo、不写Scene/Prefab/编辑器设置或包内文件；值引用不保活原生组件或脚本AssemblyLoadContext。

## ABI与Player发布

统一升级 **7→8**：原生桥常量、托管NativeManagedBridge.AbiVersion、ScriptApi.Version、
NativeEntryPoints.HostAbiVersion、Player kPlayerScriptApiVersion使用同一契约。
CallbackTable保留原偏移，末尾增加LocalLightQuery：112→120字节，新字段offset112。

| POD结构 | x64尺寸/偏移 |
| --- | --- |
| LocalLightToken | 168字节，ObjectId offset40，最多127 UTF-8字节+终止0 |
| LocalLightRequest | 200字节，Token offset16 |
| LocalLightResponse | 216字节，R offset184 |

只传固定宽数字和拥有的ID字节，无GLM布局/组件指针；原回调期对象Handle+Generation验证仍在。
响应也校验ABI、尺寸和目标identity。旧Host/回调表不兼容时明确拒绝，不尽量加载。
原正式PlayerDataBuilder同时核对ScriptApiVersion和ScriptCore精确SHA256，更新Core后须重新编译项目脚本。
不要混用本批Debug API与旧Release安装/Player模板；本批不替换用户已安装Release程序。

Shader本批未改名/改算法，仍由CompileShaders及原正式Player清单复制mesh.vert/mesh.frag。
两类合计32上传槽、各视图独立相机裁剪及view×acquired-image Buffer未改；无脚本专用上传或UI受光路径。

## 最小示例

[RuntimeLightDemo.cs](../examples/LocalLighting/RuntimeLightDemo.cs)已由托管测试项目直接编译，
[使用说明](../examples/LocalLighting/README.md)说明如何拷入Project的Assets/Scripts并挂载两个脚本类型。
PointLightMotion在Start记住原局部位置、Update按DeltaTime缓慢移动；SpotLightPulse改变聚光强度和原子全角对。
没有Task、线程或计时器。Pause停止变化，Step只推进一个Tick，Stop恢复作者Transform/灯配置。
本阶段不另要求手动测试，收尾时统一验收。

## 验证记录与边界

最终 **33/33 Debug CTest通过，65.19秒，0跳过**（包含1项Managed Runtime setup fixture）。
SenTwinEditor Debug、SenTwinPlayer Debug、SenTwinManaged、SenTwinManagedTests、SenTwinEditorHeaderChecks，
原生API/World/Scene及正式Player Preflight/DataBuilder/BuildService测试目标构建成功。
SenTwinManagedDistribution Debug也执行正式dotnet publish到`build/sentwin/managed-package/Debug`，
不是只生成源码目录的DLL。沿用VS2022/x64、缓存配套CMake 3.31.6-msvc6、并行6，未清缓存。

ScriptCore编译产物与正式暂存`Managed/SenTwin.ScriptCore.dll`的SHA256均为
`236417306B6B0A8CE30DD57E1B4AFA8E4397EC679AE30A77D1D3C21B02ACA1F3`。
正式mesh.frag.spv与Player Debug `Data/Shaders/mesh.frag.spv`的SHA256均为
`301ACC49430C6F3CB2F0BC375A81CB352FA981C1562FAB69AC79FA0909F307C7`，本批没有修改Shader算法。
Point/Spot正式Shader像素与UI/World UI Vulkan回归仍执行，Validation错误0；两条既有Steam layer JSON缺失为独立loader环境消息。

日志（build目录，不暂存）：

- `local-light-script-core-build-20261029.log`：ABI8核心/托管/原生桥构建。
- `local-light-script-native-build-20261029.log`：Editor/Player/Scene服务首轮构建。
- `local-light-script-integration-build-20261029.log`：真实Native/Managed测试及布局目标。
- `local-light-script-focused-ctest-20261029.log`：保留中间6通过/1夹具卡住终止的记录，不算最终通过。
- `local-light-script-final-debug-build-20261029.log`：保留托管契约检查发现ScriptApi.Version仍为7的中间失败。
- `local-light-script-final-remaining-build-20261029.log`：公开版本同步8后托管完整测试与发布目标通过。
- `local-light-script-regression-build-20261029.log`：原World/组件Mutation回归构建。
- `local-light-script-final-source-build-20261029.log`：最后队列序号回归、Editor/Player及正式ManagedDistribution构建。
- `local-light-script-final-ctest-20261029.log`：最终33项完整结果。

旧ABI真实Host测试改为单进程单次请求版本7，未来版本拒绝由原Managed边界测试覆盖；
只终止了本批夹具启动的卡住测试进程，没有关闭用户编辑器，没有放宽版本或布局断言。
中间遗漏的公开ScriptApi.Version已修为8，完整托管测试现在验证Native/Host/API三者同步。
正常初始化后的Play/Pause/Step/Stop与模块卸载不是该连续失败CLR初始化夹具，不能混为一谈。

复跑核心接线：

```powershell
ctest --test-dir build/sentwin -C Debug -V --output-on-failure -R '^SenTwin(LocalLightScript|NativeManagedBridgeAbi|DotNetHostAbiMismatch|PlayerManagedLifecycle|PlayerDataBuilder|Managed)Tests$'
```

SenTwinLocalLightScriptTests运行真实DotNetHost、当前ScriptHost/ScriptCore及Native Probe，读取/修改真实Scene，
走生产World队列，覆盖同回调角度读写、9条有效变化、重复/非法不入队、提交前Scene不变、
渲染快照原地更新及两相机裁剪隔离、禁用、删除重加、旧入队目标、同ID同Session标签换Scene、Stop、程序集卸载回收和作者恢复。
PlayerManagedLifecycleTests在发布形态的私有Data/Managed/.NET目录中编译并执行真实用户脚本，
使用实际PlayerSceneSession加载器和MutationQueue，验证Pause/Step、销毁及包文件逐字节不变；
PlayerSceneSessionTests也覆盖运行时创建对象后添加原灯组件、变更/删除。
正式Preflight/DataBuilder/BuildService回归包含版本和精确Core来源拒绝，不以存在组件或Shader编译成功冒充桥接验证。

未执行：新API独立Player Vulkan窗口的集中视觉验收、完整Release性能与长期运行；
包内SceneSession测试不是安装包窗口视觉验收。局部阴影、GI、IES/Cookie、体积光、面积光和物理灯具单位仍不支持。

已知限制：本批夹具将两次失败CLR初始化串在同进程时，观察到第二次卡住；其Host重入根因未进一步定位，
未扩大范围重写Host生命周期。旧ABI拒绝使用独立进程/单次初始化验证，不把卡住记为通过；
生产ABI不匹配应退出并部署匹配版本，不在同进程反复尝试不同ABI。
引用仅在有效SenTwinBehaviour回调中使用，不支持后台线程；ID上限127 UTF-8字节与现有相机桥相同。
读写叠加扫描原待提交队列，不宣称零分配或无限查询性能。

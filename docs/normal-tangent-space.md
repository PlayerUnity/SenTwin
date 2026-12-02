# SenTwin 法线矩阵与导数切线空间

2026-11-30 接续：[基础 PBR 工作流](pbr-foundation-workflow.md)已接通 Normal/AO Strength，导入切线对法线重正交并测试镜像手性。
正式 GPU 仍以 Normal 槽的变换后 UV 求导，不消费导入切线，不宣称完整 MikkTSpace。下文“未新增 Strength”为历史批次。

2026-11-02。接续[PBR设计](pbr-environment-plan.md)与[颜色/纹理采样契约](material-color-space.md)。
本批修复实际法线求值，不交付GGX/IBL/HDR；不修改用户Scene、模型源、资产UUID或Library，不暂存、不提交。

## 审计结论与保留边界

- CPU `MeshVertexStreams`/Artifact确实保存可选Tangent（w为handedness），Assimp也可生成切线。
  但正式GPU `Vertex`只有Position、Color、Normal、UV0/1，`mesh.vert`不读取导入Tangent。
  正式受光路径是**基于世界位置和Normal专用UV的屏幕导数TBN**。本批保留此路径，不扩Vertex/Chunk/Artifact格式。
- 普通Mesh的`VulkanRenderer::record_scene_objects_pass`、Model直接提交和
  `InstanceBufferUpdateCache::update_instance_transform`已经使用`transpose(inverse(model))`，保留这些正确实现。
  模型父级、非均匀缩放、镜像及shear经完整已发布世界矩阵进入同一矩阵，不额外重复父变换。
- 材质球`asset_preview_material.vert`原来用`mat3(model)*normal`，非均匀缩放不正确；
  Model简化预览已有逆转置，但缺少退化/零向量保护。两者改用共享安全逆转置辅助。
- 旧TBN仅检查绝对UV determinant，T numerator漏掉det的符号；镜像UV会把T/B方向弄错。
  它还会normalize零切线/零贴图向量；小UV tiling与退化UV没有可靠区分。
- Model当前为镜像/病态变换使用no-cull，并把effective double-sided传给Shader；
  旧Shader仅看gl_FrontFacing翻N，会将镜像绕序误当真实背面。普通Mesh未使用相同镜像安全回退。

不改Chunk/LOD/Meshlet/Hi-Z、模型导入绕序、FrontFace设置或现有工业FBX的no-cull策略。
普通Mesh补同一`transform_reverses_winding`回退；Model原策略不变，不新增严格CW cull来意外丢掉工业几何。

## 法线和TBN契约

### 世界空间与归一化

正式顶点仍消费现有CPU法线矩阵，变换后安全归一化，片元对插值结果再归一化。
`normal_surface.glsl`先按最大分量缩放再求长度，防止极大/极小有限值在dot中溢出/下溢；
零值、NaN、Infinity不进入BRDF。顶点异常法线输出0，片元可退回几何法线。
预览逆矩阵只在模型矩阵有效时计算，奇异输入返回0；不在正式片元逐像素求世界矩阵逆。

片元几何回退遵循已有**positive viewport + projection Y flip**：从世界位置导数恢复canonical面法线。
Scene/Game/Player与现有预览都使用该约定。零法线是防御回退，不代表可以任意替换正式的导入平滑法线。
零面积/不可定义切线的输入保持有限；不承诺病态矩阵具有正确可用的几何朝向。

### 对应UV与handedness

只用`texture_uv(1)`，即Normal槽自己的UV Set与UV Transform；不读取BaseColor槽的UV变换。
UV1缺失继续沿既有Mesh UV0回退，未新增任意UV集。

```text
d = du_dx*dv_dy - dv_dx*du_dy
Traw = (dPdx*dv_dy - dPdy*dv_dx)/d
Braw = (dPdy*du_dx - dPdx*du_dy)/d
T = normalize(Traw - N*dot(N,Traw))
h = sign(dot(cross(N,T), Braw))
B = h*cross(N,T)
Ns = safeNormalize(T*Nt.x+B*Nt.y+N*Nt.z, N)
```

GPU先共同缩放位置/UV导数，并以乘`sign(d)`代替形成巨大的`1/d`；归一化后方向等价。
UV退化判断采用`abs(d)/(length(dUVdx)*length(dUVdy))`，而不是绝对1e-8，
避免把有效的极小uniform tiling或大比例非均匀tiling全部视为退化。
Gram–Schmidt确保T与N正交，h由实际Braw决定，保留镜像UV/UV旋转/剪切的bitangent handedness。
退化UV、零位置导数、T与N平行或不可定义B时，Normal Map退回未贴图N，不输出NaN或随机方向。

所有法线图继续作为**Linear数据**采样，RGB解码`2*rgb-1`；绿色为+Y，沿当前已导入且经过Normal UV Transform的切线空间+V方向。
不因文件名、扩展名或贴图槽偷偷反转绿色，不重复翻图/翻UV。保留Assimp现有源UV原点归一化策略。
不同DCC的-Y法线需在源/显式导入流程中转成此契约；本批未新增一个无效果的Flip Green开关。
导数TBN不等同于MikkTSpace烘焙切线，不宣称与所有DCC bake逐像素一致；若真实资产需要完整导入Tangent贯通，另立有版本/预算的批次。

### 镜像与双面

顶点从实际世界`mat3(model)`推导transform parity，以一个flat varying传给片元。
`canonicalFace=(gl_FrontFacing?+1:-1)*parity`区分变换镜像与真正背面：

- 镜像绕序仍走原no-cull安全回退，但不会仅因反射就把逆转置的outward Normal翻反。
- 真正双面背面在完成TBN映射之后**翻转最终Ns一次**；不先翻N再把T/B各翻一次。
- 镜像UV只影响TBN，不冒充物体镜像；父级镜像已包含在世界矩阵，不再手工重复计数。
- Model简化预览也使用相同parity解释，仍是简化材质预览，不冒充正式PBR。

新增的是Shader输出varying，不改变GPU Vertex/InstanceBuffer、push constants或CPU/托管ABI。
所有对应vertex/fragment Shader一起编译；CMake显式跟踪`normal_surface.glsl`依赖，Player继续发布原文件名的完整SPIR-V。
无新Artifact字段、类型ID或UUID规则，因此**无需Reimport**，也不自动改写旧模型/材质。

## Normal Strength与现有材质限制

本批**未新增Normal Strength**，不显示无效字段。导入CPU材质原有normal_scale尚未完整贯通正式材质GPU常量，
后续若接入，必须同时完成`.mat`版本/兼容、导入因子、派生材质、Registry/依赖通知、Inspector事务/保存、预览及正式Shader。
当前法线修复不把该已存但未消费的因子宣传成已实现控制。
历史Height→Normal兼容映射不是bump/parallax，仍是PBR设计中明确的后续边界，未借本批重写导入语义。

## 测试与实际路径

- `SenTwinSurfaceNormalTests`调用生产`update_instance_transform`，验证旋转/非均匀/镜像/shear后的法线与切向量正交、归一化及不变值不重算。
  独立double参考覆盖UV镜像/旋转/handedness、退化/零几何、各向异性tiling、平坦和面向规则。
- 扩展原`SenTwinPointLightValidationTests`，使用生产`mesh.vert/mesh.frag`、GpuTexture/GpuUploadQueue与真实Vulkan浮点像素读回。
  Normal使用独立UV1，UV0刻意常量；改变BaseColor变换不能影响Normal。覆盖绿色方向、镜像/旋转/shear、1e-8 tiling与1e6/1e-6 tiling，
  UV退化、T与N平行、零顶点法线、无效法线矩阵、非均匀缩放、镜像no-cull和真正双面；indexed/instanced/indirect分别对照。
- 同一生产Assimp夹具补明确UV，关闭缺失切线生成；以实际导入的两个Chunk、现有UV归一化结果验证无Tangent仍可正确受Normal Map影响。
  夹具不重新导入用户模型，也不修改模型调度。它验证真实Shader/几何提交，不冒充端到端工业FBX/流式/Hi-Z实景性能验收。
- RGBA8平坦法线为(128,128,255)，XY不严格等于0，因此与未绑定Normal允许小的量化差异；对照映射后的参考向量仍使用严格像素误差。
  测试读回/fence等待仅存在夹具，没有加进生产帧。

## 本轮验证结果

- `normal-space-debug-build.log`及最终`normal-space-final-build.log`：SenTwinEditor / SenTwinPlayer Debug、CompileShaders与相关测试目标构建退出码0。
  Editor依赖的ScriptCore/ScriptHost/ScriptCompiler/ScriptTests托管Debug构建也成功，0警告/错误；本批无公开脚本ABI变更。
- `normal-color-last-ctest.log`：法线、颜色空间、材质文件/Inspector协调、导入、Prefab/灯数据/Drawer、预览等**16/16相关CTest通过**，
  3.45秒，0跳过，包含最后补充的真实过滤零法线texel。不是全仓库CTest通过声明。
- `normal-space-last-repeat.log`：SurfaceNormal、PointLightValidation、ModelPreviewValidation、TextureMaintenanceValidation
  **4项各重复5轮通过**，8.04秒；这是4种测试20次运行，不写成20个不同测试。
- 实际GPU为NVIDIA GeForce RTX 3060 Laptop GPU；正式mesh颜色/法线/灯光像素、真实材质球/Model离屏输出、纹理缓存/退休夹具
  **Vulkan synchronization Validation错误均为0**。每个GPU夹具仍有2条既有Steam Layer JSON缺失的loader环境错误，未屏蔽也不算Validation错误。
  Model/材质预览分别观察红/绿各506像素；不将其替代所有工业模型视觉验证。
- `build/sentwin/shaders`与`Player/Debug/Data/Shaders`的mesh.vert/frag SPIR-V分别SHA256一致：
  vertex=`BC59CFE9B68FDBAFFEDCF2A8BD2DA413CBFFA7F349FD15C3D9707BF92D78F4F7`，
  fragment=`461E8081C8D472D27F61EC2C9802653656D7377D6BE3C29652B69AE085DAD6F6`。
  这是正式Player staging一致性，不冒充独立发布包实景运行。

中间GPU测试最初在镜像用例失败：原灯光夹具使用恒等projection，没有真实视图Y翻转；
随后按生产相机约定补夹具，并修正零顶点法线的canonical几何回退方向，未放宽法线对照误差。
RGBA8平坦图仅在“与未贴图比较”时显式容许量化差；其余normal reference像素仍用原2e-4误差。

未执行：真实Editor/Player窗口工业FBX视觉、全DCC/MikkTSpace bake一致性、Release性能与多驱动验证。
本阶段无需单独手验，不全局Reimport；不因此宣称标准PBR或整个材质/渲染回归已经完成。
上一颜色批扩大检查中还有3项Inspector回归未通过，保留在[颜色记录](material-color-space.md)，未改基线或隐藏失败。

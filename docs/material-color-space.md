# SenTwin 材质颜色与纹理采样契约

2026-11-30：`.mat` v4 接通 Normal/AO 强度，未改变颜色编码或采样格式。Unity R/A Metallic/Smoothness 转 SenTwin B/G 的线性转换步骤见[迁移规则](pbr-foundation-workflow.md#从-unity-standard--urp-lit-迁移)。以下 v3 内容为历史链路记录。

## 当前完整链路（2026-11-08）

颜色/数据输入规则保持本表契约：BaseColor/Emissive颜色图使用sRGB VkFormat仅解码RGB，数据图不解码，Alpha不变；
材质/灯光/顶点颜色按既有线性语义，不按文件名猜通道、不因槽位修改共享导入配置，也不额外Shader pow。
正式链路现为线性GGX直接光+静态IBL+HDR自发光→各视图浮点HDR内透明混合→`2^EV`→FilmicFit或LegacyClamp→
sRGB附件编码。后续采样display图的解码/最终sRGB交换链编码是存储往返，不是重复tone map或重复Gamma。
Grid/World UI/描边/Overlay在曝光后沿原Unlit顺序合成；环境背景参与曝光。HDR中间量不等于HDR显示器输出。
FilmicFit仅ACES近似，非完整ACES。Inspector仍是Linear Float输入，没有感知Hex编辑模式。
`.mat`当前v3保留线性HDR Emissive，环境RGBE直接float→RGBA16F Cube/LUT，GPU已支持对应上传；
**模型材质HDR源图的LDR导入入口仍明确拒绝静默8bit降格**，不能把环境专用路径当作所有HDR/EXR贴图支持。
三次Release测量、带Validation正式GPU颜色/法线/Alpha/PBR/IBL像素与剩余限制见[自动收尾](pbr-final-acceptance.md)。
人工验收待用户反馈。下文记录2026-11-02子批历史能力/失败，不覆盖本段当前完整链路。
下文3项Inspector扩大回归失败已于11-08重新构建/执行，仍复现；未更新golden或弱化断言，最新证据在最终收尾记录。

2026-11-02。接续 [PBR/HDR 设计](pbr-environment-plan.md)，本批只统一颜色输入和采样解释，
不交付 GGX、IBL、场景 HDR、曝光、tone mapping 或新的 TextureManager。
用户 Scene、源资源 UUID、`.meta`、Library 均不清理，不批量重导，不暂存、不提交。

## 已有语义与本批边界

| 内容 | 持久化/CPU 解释 | GPU/编辑解释 |
| --- | --- | --- |
| 材质 BaseColor、方向/Point/Spot Color | 已是线性 sRGB primaries/D65 RGB；旧有限值不批量转换 | Shader 原值参与光照，灯光强度仍为相对单位 |
| BaseColor/Emissive 贴图 | RGBA8 sRGB Artifact | SRGB VkFormat 只解码 RGB，Alpha 仍为线性 coverage；不另加 Shader pow |
| Normal/M/R/MR/AO/Height 数据 | Linear RGBA8 UNORM Artifact | 不解码；MR 固定 B/G，分离 M/R 固定 R；AO R |
| 顶点 RGB | 导入器保留原值，作为线性乘色数据 | 保留 use_vertex_colors 策略，不无条件解码或改写原顶点；当前不新增顶点 Alpha |
| 默认/Missing 纹理 | 颜色默认是 sRGB，数据默认是 Linear | Normal=(128,128,255)，不是白色；BaseColor白、乘法M/R/AO白、Emissive黑 |
| Inspector | 保存/事务值仍是 Linear RGB，Alpha不转换 | 材质/灯光共用 Float+RGB 控件，禁止全局 ImGui Uint8/Hex 选项改变此解释；色块沿现有sRGB输出显示 |

本批明确使用**线性浮点数值输入**，尚未新增感知 sRGB/Hex 输入模式；不能把直接线性数值乘255冒充sRGB Hex。
该更丰富的颜色输入模式仍是设计的后续子项，不影响当前统一存储/采样契约。
颜色控件激活/连续编辑/Commit/Cancel继续使用原唯一EditSession/资产协调；本批没有新增Scene或资产Undo权威。
只读Mesh材质展示使用同一数值解释。Runtime UI/World Canvas仍是原无光照路径，没有被新增材质颜色校验强制转码。

## 复用与修改

- `math/ColorSpace.h` 提供标准分段 sRGB encode/decode，供CPU mip、兼容CPU预览、主题设计色边界复用。
  数据和Alpha不调用它。RGBA8 mip保留原查表优化/计算顺序，避免为统一函数引入每像素pow退化。
- `CpuMaterialAsset::material_texture_is_color` 是材质颜色/数据语义判定；导入和Inspector不各猜一套规则。
- `GpuTexture` 记录实际上传格式；VulkanTextureSystem在创建材质descriptor前验证每个槽的采样解释。
  错配绑定原语义默认纹理，保留请求UUID；Console仅首次状态变化警告，`statistics().sampling_mismatches`可诊断。
- 同UUID已驻留/正在上传时，不能把不同格式注册成旧GPU对象的成功命中。格式变化必须先走原invalidate/Generation/上传/退休。
  descriptor key包含请求UUID、解析UUID、Generation、实际格式与UV，不通过GpuTexture地址复用身份。
  全量TextureAsset验证只在新准入发生，正常缓存命中不遍历Mip。
- CPU近似材质预览同样对不匹配采样使用语义回退；它仍明确是兼容近似路径，不是新PBR参考实现。
- 原UI image使用Artifact原生解释，内部不套材质BaseColor槽限制；原TextureSystem/Descriptor/上传/退休仍是唯一权威。

### 同源图片的两种用途

现有Assimp导入key已经包含 `source path + TextureUsage + sRGB/Linear + sampler`，并通过原稳定子资产身份生成不同Texture UUID。
因此同一源图用于BaseColor和MR/Normal时，分别产生合法sRGB/Linear Artifact，且重导保持各自UUID。
本批不改该key/UUID算法，也不把一份sRGB mip链偷偷当作正确的数据mip链。

独立`.mat`的同一Texture UUID继续代表一份确定格式的Artifact：Inspector会拒绝颜色空间不匹配的替换；
文件/程序入口绕过Inspector时，运行时仍安全回退，不修改该共享资产的全局设置。
**未增加同UUID的任意view重解释入口**。若以后支持该功能，必须将采样解释、Mip生成和对应GPU view身份一起纳入缓存，
不能只做mutating flag或在Shader简单pow来“修正”。

## 旧数据与HDR审计

`.mat` v1/v2原字段都是直接线性数值参与Shader；本批没有改变存储表示，因此不需要升级格式。
读取、v1→当前v2保存均不解码/钳制原RGB，不改UUID/引用，也不要求删除.meta或清空Library。
新增格式/环境/Emissive HDR factor按原PBR方案另批实施，不能借本次修改提前宣称v3或HDR已经支持。

实际HDR路径：

1. 模型外部/压缩内嵌贴图原来最终调用`stbi_load_from_memory(...RGBA8)`；识别`.hdr`扩展不代表保留float动态范围。
   本批在该LDR解码入口用实际内容探测HDR并明确返回`Assimp.TextureDecodeFailed`，说明需要floating-point Texture Artifact。
   模型几何仍可导入；该不支持的纹理不生成伪HDR Artifact，沿既有缺失/默认规则显示。用户可用显式LDR替代输入。
   未压缩内嵌`aiTexel`本身已经是8bit输入，不能据它或文件后缀推断上游是否曾有HDR数据，也不能恢复已丢失的动态范围。
2. Texture Preview源图分支确实使用`stbi_loadf_from_memory`解码HDR，然后Reinhard+sRGB压到RGBA8缩略图；
   这只是图片显示，不用于正式材质/环境输入，不能从缩略图恢复HDR。
3. TextureAsset虽有Rgba16Float/Cube枚举，正式GpuTexture仍只接受单层RGBA8 2D；float Artifact缩略图亦未接通。
   以前已生成的LDR Artifact不会自动恢复动态范围，不强制用户重导。后续HDR环境批次须完整打通float存储、校验、上传和发布。

## 回归与证据

本批测试覆盖：标准sRGB基准/256级往返、线性数据、Alpha mip不变、MR B/G、默认/平坦Missing Normal、
同源多用途稳定UUID、真实RGBE源图不被静默降格、旧v1线性值含>1保存往返、CPU近似采样错误回退、
Inspector线性Float控件无操作不改值、共享GPU格式冲突、UI原生解释与材质回退隔离、2000次错配查询无重复descriptor/警告。

正式mesh Shader GPU夹具从生产GpuTexture/GpuUploadQueue上传相同字节的sRGB和Linear Artifact，读回浮点目标并与CPU参考对比；
测试BaseColor/Emissive解码、AO/MR线性取样、Alpha不解码、平坦默认Normal，以及indexed/instanced/indirect提交。
测试中的fence等待和读回只在夹具，不加入生产帧。

### 最终构建与定向验证（同后续法线批一起完成）

SenTwinEditor / SenTwinPlayer Debug及相关目标最终构建成功，Editor托管依赖Debug构建0警告/错误。
最终`normal-color-last-ctest.log`中**16/16相关CTest通过，3.45秒、0跳过**，包含颜色/纹理/导入/材质文件/Inspector协调及后续法线/预览。
4个关键CPU/GPU夹具各5轮重复通过，见`normal-space-last-repeat.log`；不作为全仓库CTest通过声明。
两批实际文件与GPU验证共用原服务/Shader，不新增独立TextureManager。

实际RTX 3060 Laptop上，生产GpuTexture上传+正式mesh Shader的BaseColor/Emissive、线性AO/MR、Alpha及平坦Normal像素通过；
TextureSystem错配/2000次查询/已驻留与Pending格式冲突/显式invalidate后新格式/UI原生采样/退休也通过。
正式mesh、预览和缓存夹具的Vulkan Validation均0错误；每夹具既有2条Steam Layer JSON缺失loader环境错误单列。
新sRGB采样对照曾因GPU texture-unit精度与CPU FP32有差异失败：192/255的参考.527115、GPU .527344。
仅sRGB RGB对照使用5e-4绝对误差，Alpha仍2e-6，线性/原BRDF断言不变；没有改Shader去逼近CPU或跳过验证。
UI隔离测试首次因夹具未登记Registry身份返回Missing，补原只读runtime snapshot后通过；未绕过生产Scope检查。

证据日志均在`build/sentwin`：`color-contract-tests-build.log`、`color-contract-cpu-ctest.log`、
`color-contract-gpu-final.log`、`color-contract-cache-gpu-retry.log`、`normal-space-debug-build.log`、`normal-space-final-build.log`、`normal-color-last-ctest.log`。
一次构建命令曾误把CTest名InspectorUiTests当构建目标，已改用实际PrefabDataTests目标；中间失败日志保留，不计作构建成功。
用户在构建中接续法线任务后，未完成的Player/最终测试构建由后续批重新执行成功，不将中断日志当作成功证据。

### 扩大回归仍未通过（没有批量更新基线）

`color-contract-inspector-ctest.log`保留额外7项检查的3项失败，另外4项通过；这些失败不从总览中隐去：

- `SenTwinInspectorPanelTests`：仍期待旧`Missing or unavailable asset preview`，当前服务输出`Preview missing`。
- `SenTwinInspectorResourceTests`：显式Refresh后未保留已知损坏材质的Registry身份；本轮未修改其AssetManager/Registry生产路径，也未顺带修复。
- `SenTwinInspectorUiTests`：截图01-initial与旧材质工作流基线不符，既有内容包括旧Texture Slot/旧fallback及不同布局；
  也包含本批预期的Linear Float显示差异。已查看actual/diff，未批量重录以掩盖混合差异。

以上不是本轮完整前后对照归因，不宣称全仓库回归全绿。新线性控件的真实ImGui交互、取消/唯一事务、Asset Inspector和材质保存定向检查已通过。
未运行真实Editor窗口视觉、Release性能、完整发布包运行或全量CTest；源HDR浮点上传仍未实现，不将本批当作PBR/HDR交付。

# Material 资源格式

## 当前写入 v4（2026-11-30）

在 v3 上增加必需的 `material.normal_scale`（有限且 ≥0）和 `material.occlusion_strength`（有限且在 [0,1]）。
读取 v1/v2/v3 时两项默认为 1；导入二进制 `.material` 不改格式，现有同名因子开始在正式渲染中生效。
贴图项的 `strength` 对作者材质仍为 1；不会再乘一次。原颜色/Alpha 规则、UUID、失败安全与按需原子保存不变，不批量迁移。
作用、Unity 通道转换与验证见[基础 PBR 工作流](pbr-foundation-workflow.md)。下文为历史增量。

2026-11-21方向光深度已复用当前材质Alpha/UV/对象槽覆盖，详见[方向Mask](directional-shadow-alpha-mask.md)。
无材质格式/UUID迁移；Opaque保持快速路径，方向Blend改为MVP不投影，未知Mask Alpha不画实心回退。

## 当前契约核对（2026-11-08）

当前写入v3，读取v1/v2/v3；UUID、贴图引用、同目录原子保存和失败草稿策略不变，不批量迁移旧材质。
BaseColor/Emissive因子及灯光RGB是场景线性值，Inspector为Linear Float；颜色贴图SRGB采样只解码RGB，
Normal/M/R/MR/AO为线性数据、Alpha不解码。HDR Emissive允许>1，具体v3范围见下节；没有新增Normal/AO强度字段。
正式Mesh/Model与GPU材质球共享GGX、静态IBL和HDR显示求值；roughness为perceptual r，求值最低.04、alpha=r²。
AO仅间接漫反射，方向阴影仅方向直接光，Emissive不被两者整体压暗。材质内容保存不推进Scene Revision/Undo，绑定变化仍走Scene命令。
新Mask/Blend正式Shader像素、兼容保存及共享预览回归见[最终自动收尾](pbr-final-acceptance.md)。
人工验收待反馈，Model缩略图/CPU fallback仍不等同正式PBR。下文历史段落均保留对应日期边界。
已知失败安全限制：损坏材质事件可暂留最后有效值，但随后显式全量Refresh仍可能丢失其已知Registry登记，不能宣称所有恢复路径闭环；
本次`SenTwinInspectorResourceTests`仍在该断言失败，详见最终收尾记录。此限制不是正常保存覆盖旧有效文件的许可。

## 2026-11-04 PBR 工作流接续：当前写入 v3

`.mat` v3 在 v2 上增加必需的 `material.emissive_color`（三个场景线性浮点）和
`material.emissive_intensity`（线性倍率）。两者各为有限非负值，≤65504，RGB乘积也须≤65504；
`emissive_color × emissive_intensity × 可选解码后的Emissive贴图` 是正式 HDR 自发光，无贴图时采样因子为1。
强度0关闭自发光；不受AO/直接光阴影影响，不代表Bloom或向其他物体发光/GI。

读取兼容 v1/v2/v3：v1/v2 无Emissive绑定默认强度0，有绑定默认白色/强度1，保留原贴图亮度。
只有显式保存写v3，不批量重写旧文件、不更换UUID、不要求清Library/Reimport。旧版仅识别v2的读取器会明确拒绝v3。
导入二进制`.material`格式未变；已有CPU emissive因子现在贯通到Model/普通Mesh/正式Shader与GPU材质球。
以前被忽略的导入自发光因子开始生效，是求值修复，不是灯光单位或旧Scene强度迁移。

原AssetInspector/编辑协调器/原子保存/内容代际/共享更新沿用，无独立资产Undo或隐式材质克隆。
Normal/AO强度依旧不提供无效果控件，UV/通道和sRGB契约不变。
IBL已接入，当前范围及验收B见[PBR工作流收尾](pbr-workflow-integration.md)。以下v2/简化Shader描述属于对应历史阶段。

2026-11-03：[PBR直接光](pbr-direct-lighting.md)已消费原BaseColor/Metallic/Roughness及现有贴图语义，仍为`.mat` v2/兼容v1，
不改UUID、不要求Reimport。Roughness为perceptual r，求值clamp[.04,1]，GGX alpha=r²；不回写文件中的0或历史超范围颜色。
Emissive/Normal/AO未贯通的导入因子仍不新增为可操作控件；IBL尚未交付。

2026-11-02：材质/灯光线性数值、颜色与数据采样、Alpha及运行时错配回退已按
[颜色空间契约](material-color-space.md)统一；存储表示未改变，仍写v2/兼容v1，不批量转换旧RGB或改变UUID。

Material 以独立 JSON 文件保存，扩展名为 `.mat`。

以下为兼容读取的版本 1 最小结构（当前写入版本为 4，不是新文件模板）：

```json
{
    "asset_type": "Material",
    "format_version": 1,
    "uuid": "6f011c3d-6cb2-9d22-5f9b-0000f6e50140",
    "name": "Default Material",
    "material": {
        "base_color": [1.0, 1.0, 1.0],
        "roughness": 0.5,
        "metallic": 0.0,
        "texture_slot": ""
    }
}
```

## 字段说明

- `asset_type`：新文件写入 `Material`；读取时兼容旧的 `SenTwin.Material`。
- `format_version`：整数格式版本，当前写入 `4`，兼容读取 `1`/`2`/`3`；v3 起要求自发光字段，v4 另要求两个强度字段。
- `uuid`：稳定资源 UUID，供 Scene 和编辑器资源引用使用。
- `name`：在编辑器中显示的材质名称。
- `material.base_color`：由三个浮点数组成的 RGB 基础颜色。
- `material.roughness`：浮点粗糙度。
- `material.metallic`：浮点金属度。
- `material.texture_slot`：历史保留字符串，不作为 TextureRef 或运行时贴图解析。

## 兼容规则

- Loader 必须拒绝 `asset_type` 不匹配的文件。
- Loader 必须拒绝不支持的 `format_version`，不得静默猜测格式。
- 版本 1 中的必需字段必须显式存在；字段缺失应当加载失败，使损坏资源尽早暴露。
- Scene 通过 Material UUID 保存引用；未绑定使用普通白色默认，Missing Material 保留原 UUID 并使用内部紫红安全回退。
  已知损坏资源可保持最后有效显示值并报告解析失败；不得将回退身份写回作者引用。

## 文件保存与身份（2026-10-29）

独立 `.mat` 的 UUID 在 JSON 中，不要求生成另一份 `.mat.meta`。改名/移动保留 UUID；
历史 sidecar 仍由既有 Project 文件操作保留。新文件仍是同一 `.mat`/Material 标签，本记录原写v2，当前写v3。
Serializer 保存使用同目录排他临时文件、UTF-8、复读校验及平台原子发布，失败不截断旧有效文件。
名称/UUID 必须非空，数值必须有限，metallic/roughness 在 [0,1]；有限历史 RGB 不另加上限。
Project Asset Inspector 在结束编辑提交而非逐帧保存，错误和待保存草稿留在当前 Project 会话供显式重试。
提交/回滚顺序、兼容边界及验证见 [创建与保存记录](material-asset-creation-save.md)。

## v2 增量字段

`material` 在原字段之外必须包含：`opacity` [0,1]、`alpha_mode` 整数 0/1/2（Opaque/Mask/Blend）、
`alpha_cutoff` [0,1]、`double_sided` bool、`use_vertex_colors` bool，以及 `textures` 数组。
v1 缺少这些字段时默认 1/Opaque/.5/false/true/空数组，保留旧普通 Mesh 顶点色语义。

每项结构：

```json
{"semantic":0,"texture_uuid":"stable-texture-uuid","uv_set":0,
 "uv_transform":[1,0,0,0,1,0,0,0,1],"channels":[2,3,4,5],"strength":1}
```

semantic 0..6 依次是 BaseColor、Normal、Metallic、Roughness、MetallicRoughness、Occlusion、Emissive。
同语义不能重复；MR 不与 Metallic/Roughness 分离绑定并存。UV 只支持 0/1，矩阵九个有限值按列优先保存。
channels 必须是默认 RGBA（枚举 2/3/4/5），strength 必须为 1：主 Shader 尚不支持 authored 任意 swizzle/强度。
MR 固定取 B/G，标量贴图取 R。非法枚举/非有限数/不支持配置拒绝保存，不覆盖上一有效文件。
这是原格式兼容扩展，不改变独立资产 UUID、导入二进制 `.material` 格式或原始模型材质语义。
编辑与纹理边界见 [Project Material Inspector](material-inspector-workflow.md)。

## 当前运行与发布契约（2026-10-31）

`.mat` 是作者资产，不是导入生成的二进制 `.material`；两者不互相重命名来切换可编辑状态。
显式复制只读源材质才生成新 UUID，原绑定不自动替换。名称、路径、预览 Handle 都不是资源身份。

Base Color 因子在线性空间参与 Shader 运算。BaseColor/Emissive 纹理要求 sRGB Rgba8Srgb，
Normal/M/R/MR/AO 要求 Linear Rgba8Unorm；硬件采样负责 sRGB 解码，不再额外翻转/解码。
颜色空间来自 Texture Artifact，不从文件名猜测，材质槽不会静默改变共享纹理导入设置。
UV 变换作用在已有 UV0/1；缺失 UV1 沿原 Mesh 回退，非任意 UV 集或高度/视差贴图能力。

Inspector 连续编辑先发布临时值，结束编辑才原子保存；取消恢复 Before，无变化不保存。
内容变更不产生 Scene Undo/作者 Revision；对象的 UUID 绑定变更才走 Scene 命令。
保存失败保留待保存值，重试/关闭策略见 [失败安全记录](material-failure-safety.md)。

Player 保留 `.mat` 原 UUID 和字节，通过 Manifest 的包内相对路径解析；递归收集 `textures[].texture_uuid`，
不解析历史 `texture_slot` 字符串。对象级 Model 覆盖也进入闭包，未引用纹理不因存在于 Registry 而自动入包。
包只依赖显式打包的 Shader/Artifact/运行时；不从项目 Assets、Library、源码 assets 或外部绝对路径回退。
缺失依赖可以在 Editor 安全显示，但正式发布仍须通过依赖完整性检查，不能把回退当作漏包许可。

本节在2026-10-31时着色仍是简化直接光；当前GGX/静态IBL/HDR范围已由后续批接通，见本文顶部与
[最终自动收尾](pbr-final-acceptance.md)，不支持可编程Shader/Shader Graph。
早期GPU/Player证据和未执行项保留于[材质集成验收](material-workflow-integration.md)，人工结果不自动升级为通过。

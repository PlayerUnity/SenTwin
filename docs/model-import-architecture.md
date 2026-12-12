# SenTwin 统一模型导入与资源 Artifact 技术方案

2026-12-08 确定目标架构，按 [模型 Prefab 实施路线](model-prefab-implementation.md) 分阶段开发与验收。现有项目仍可使用传统模型实例。

## 1. 技术结论

SenTwin 采用 Unity 6 的模型 Prefab 工作流。Project 中的源模型由 Assimp 导入，生成一个可预览、可重新导入的只读模型 Prefab。拖入 Scene 或 Hierarchy 后，实例展开为真正可编辑的 GameObject 子树。源资产决定模板默认值，场景保存模板关联、独立的对象身份和实例修改。Unity 6 将源模型导入为一种不可写的 Prefab 资产，并允许在场景实例上保留覆盖。[Unity 6 模型导入](https://docs.unity.com/en-us/engine/6000.0/manual/assets-and-media/asset-types/models/importing/importing-model-files) · [Unity 6 不可写 Prefab](https://docs.unity.com/en-us/engine/6000.0/script-reference/unityeditor/prefabutility/ispartofimmutableprefab)

Assimp 继续作为统一导入前端，主要覆盖 FBX，并兼容 OBJ、glTF 和 GLB。

- 不接入 tinygltf，不建设 glTF 专用导入链路。
- Assimp 只存在于编辑器和离线资源导入阶段。
- Scene、AssetManager、Runtime Asset Loader、Renderer 和 RHI 不得包含或暴露 Assimp 类型。
- 运行时不解析 FBX、OBJ、glTF 或 GLB，只读取 SenTwin 自有 Artifact。
- 数字孪生和工业模型默认保留节点名称、父子层级和局部变换。
- 不默认启用破坏层级语义的预变换、场景扁平化或全局 Mesh 合并。

Assimp 官方定位是将多种源格式统一解析为内存场景，并提供三角化、法线/切线生成、重复顶点合并等后处理能力。这与 SenTwin 的“统一导入前端”需求匹配，但 Assimp 的内存结构不是 SenTwin 的运行时资源格式。

## 2. 完整资源流程

```text
FBX / OBJ / glTF / GLB
        |
        v
IMeshImporter
        |
        v
AssimpMeshImporter
        |
        v
SenTwin CPU Asset
  ModelAsset / MeshAsset / MaterialAsset / TextureAsset
  SkeletonAsset / AnimationAsset
        |
        v
资源校验与预处理
        |
        v
SenTwin Artifact 与源身份
  .model / .mesh / .material / .texture
  .skeleton / .animation
        |
        +--> 模型 Prefab 模板 --> 实例化 --> 场景 GameObject 子树
        |                                     |
        |                               MeshRenderer 引用
        |                                     |
        +----------------------------> Runtime Asset Loader
                                              |
                                       Renderer / Vulkan RHI
```

### 2.1 模型 Prefab 与可编辑实例

- **Project 入口** 选中源模型可预览，查看导入状态、子资源和依赖，以及修改比例、坐标转换、法线和材质映射。显式应用设置或重新导入更新模板默认值。模型 Prefab 作为源模型的主可实例化资产，`.model` Artifact 承载版本化模板数据，Project 只展示一个模型主入口。
- **实例根和子零件** 每次放置创建一个实例根。源层级中的有效节点按原父子关系和顺序实例化为 GameObject，包含局部 Transform，有几何的节点使用 MeshRenderer。保留有意义的空枢轴。导入辅助节点可在矩阵等价时折叠。存在无法无损表示的局部变换时，保留可诊断的源路径，在导入或构建实例前报告问题。模型根、子零件和同级位置使用同一套 Hierarchy 交互。
- **普通编辑** 子零件以自己的 GameObjectId 参与选中、取景、Gizmo、Inspector、脚本与物理组件编辑。实例根的位置、旋转、Scene 父级和同级顺序属于场景摆放。根缩放与子节点 Transform 可记录为覆盖。可编辑属性和结构覆盖均通过 Scene 命令。继承节点的换父使用显式解除关联后的普通层级编辑，源文件的层级更新走重新导入同步。
- **持久化** `.scene` 沿用 Prefab 实例关联的分层语义，保存模板来源、节点映射、摆放、当前实例值和同步基线。可恢复的场景快照用于源缺失和同步冲突。模型几何、纹理和生成模板由资产系统提供。
- **二次复用** 可写 `.prefab` 承载项目装配。保留模型继承的 Prefab Variant 与嵌套模型 Prefab 按实施路线接入。生成模板的属性和结构由导入更新。场景提供 Revert 和 Unpack。需要保存可复用的场景改动时，写入用户创建的 `.prefab` 或 Variant。

### 2.2 资产、节点和材质的持久身份

| 标识 | 用途 |
|---|---|
| 源模型 UUID | 关联源文件及 `.meta` 的导入设置和依赖 |
| 模型 Prefab 资产 UUID | 在首次生成时持久登记，由节点模板、实例关联及包依赖使用。移动、改名与重新导入保留该身份 |
| PrefabNodeId | 模型 Prefab 内的节点身份，来源于持久的导入节点映射。同一模型的多个实例共享模板节点身份 |
| GameObjectId | 场景实例内的独立对象身份。Undo/Redo、保存重开和源同步保留已匹配对象的 ID |
| Mesh 子资源和材质槽身份 | 定位节点引用的几何和材质槽。槽位顺序和当前绑定值可随模板改变 |

稳定源标识优先使用可跨导出保留的标识。源格式无法提供时，使用导入端持久映射及可唯一证明的匹配建立对应关系。名称、路径、导入数组下标和内容哈希可用于诊断或辅助比对。重名、结构歧义或缺少匹配证据时，保留现有实例和修改并报告冲突。

模型导入材质和 Project 材质映射共同决定模板默认值。场景子对象的 MeshRenderer 按稳定槽记录材质覆盖，恢复槽位时回到模板默认值。共享 `.mat` 的内容修改由现有资源发布机制传播给所有引用者。

### 2.3 重新导入与旧场景

重新导入先生成并校验新版本的 Artifact、身份映射和模板，再更新完整资源发布。打开的场景以旧模板基线、当前实例值和新模板执行三方同步。未修改字段继承新值，独立修改留在当前实例。源新增节点生成新对象并登记映射。源删除节点时，只有未修改且无用户组件、子对象或引用的派生节点可自动移除。有本地数据或引用的节点保留并标记冲突，由用户处置。保存过的场景在下次加载时解析新模板。

现有 `.scene` 和 `.prefab` 内的 ModelComponent 继续按兼容路径读取。显式转换以同一实例根身份迁移整套对象与材质覆盖，对变换、资源和覆盖完成校验后一次提交。转换前后的对象树可由一次 Undo/Redo 恢复。新项目的新放置入口在相应验收完成后采用模型 Prefab。

## 3. 模块边界

建议目录：

```text
src/assets/
  model/
    ModelAsset.h
    ModelNode.h
    MeshAsset.h
    SubMesh.h
    SkeletonAsset.h
    AnimationAsset.h
  material/
    MaterialAsset.h
  texture/
    TextureAsset.h
  import/
    IMeshImporter.h
    ImportTypes.h
    AssimpMeshImporter.h
    AssimpMeshImporter.cpp
  artifact/
    ArtifactHeader.h
    ModelArtifactWriter.h/.cpp
    MeshArtifactWriter.h/.cpp
    ModelArtifactReader.h/.cpp
    MeshArtifactReader.h/.cpp
src/render/
  gpu/
    GpuMesh.h
    GpuBuffer.h
    GpuTexture.h
    GpuMaterial.h
```

依赖方向必须保持：

```text
AssimpMeshImporter -> Assimp + SenTwin CPU Asset
Artifact Writer    -> SenTwin CPU Asset
Runtime Loader     -> Artifact Reader + SenTwin CPU Asset
GPU Upload         -> SenTwin CPU Asset + RHI
Renderer           -> GPU Resource + Scene Ref
```

禁止的依赖：

```text
Scene / Renderer / RHI -> Assimp
Runtime Asset Loader   -> Assimp
ModelAsset / MeshAsset -> aiScene / aiMesh / aiMaterial
AssimpMeshImporter     -> VulkanBuffer / VulkanImage / VkDevice
```

## 4. IMeshImporter 设计

`IMeshImporter` 是源模型导入接口。名称沿用当前要求，但返回的是完整 Model 导入结果，不仅是单个 Mesh。

```cpp
enum class ModelSourceFormat {
    Unknown,
    Fbx,
    Obj,
    Gltf,
    Glb
};

enum class ImportSeverity {
    Info,
    Warning,
    Error
};

struct ImportMessage {
    ImportSeverity severity;
    std::string code;
    std::string message;
    std::string source_object;
};

struct MeshImportSettings {
    bool preserve_node_hierarchy = true;
    bool triangulate = true;
    bool join_identical_vertices = true;
    bool generate_missing_normals = true;
    bool generate_missing_tangents = true;
    bool import_vertex_colors = true;
    bool import_materials = true;
    bool import_textures = true;
    bool import_skeleton = true;
    bool import_animations = true;
    bool calculate_bounds = true;
    bool improve_vertex_cache_locality = true;
    bool validate_data_structure = true;
    bool split_large_meshes = false;
    uint32_t max_vertices_per_mesh = 0;
    uint32_t max_indices_per_mesh = 0;
    float source_unit_scale = 0.0f; // 0 表示自动读取源文件元数据
};

struct ImportStatistics {
    uint64_t source_file_bytes = 0;
    uint32_t node_count = 0;
    uint32_t mesh_count = 0;
    uint32_t submesh_count = 0;
    uint64_t vertex_count = 0;
    uint64_t index_count = 0;
    uint32_t material_count = 0;
    uint32_t texture_count = 0;
    uint32_t bone_count = 0;
    uint32_t animation_count = 0;
    double parse_milliseconds = 0.0;
    double convert_milliseconds = 0.0;
};

struct ModelImportResult {
    bool success = false;
    ModelSourceFormat source_format = ModelSourceFormat::Unknown;
    std::shared_ptr<ModelAsset> model;
    std::vector<std::shared_ptr<MeshAsset>> meshes;
    std::vector<std::shared_ptr<MaterialAsset>> materials;
    std::vector<std::shared_ptr<TextureAsset>> textures;
    std::shared_ptr<SkeletonAsset> skeleton;
    std::vector<std::shared_ptr<AnimationAsset>> animations;
    std::vector<ImportMessage> messages;
    ImportStatistics statistics;
};

class IMeshImporter {
public:
    virtual ~IMeshImporter() = default;

    virtual const char* name() const = 0;
    virtual bool supports_extension(std::string_view extension) const = 0;
    virtual ModelSourceFormat detect_format(
        const std::filesystem::path& source_path) const = 0;
    virtual ModelImportResult import(
        const std::filesystem::path& source_path,
        const MeshImportSettings& settings) = 0;
};
```

约束：

- 不返回 `aiScene*`，不允许上层管理 Assimp 生命周期。
- 所有错误和警告进入 `ImportMessage`，同时可通过 SenTwin 日志输出。
- `success == false` 时不得留下半注册资源；导入结果先在临时上下文中构建，校验通过后再提交给 AssetManager。
- 格式判断优先使用扩展名；Assimp 的签名检测仅作为补充。

## 5. SenTwin CPU Asset

### 5.1 ModelAsset 与 ModelNode

```cpp
struct ModelNode {
    std::string name;
    int32_t parent_index = -1;
    std::vector<uint32_t> children;
    glm::mat4 local_transform{1.0f};
    std::vector<AssetHandle> mesh_refs;
    std::string source_node_path;
    Aabb local_bounds;
    Aabb hierarchy_bounds;
};

struct ModelAsset {
    AssetHandle handle;
    std::string name;
    std::filesystem::path source_path;
    uint32_t root_node = 0;
    std::vector<ModelNode> nodes;
    std::vector<AssetHandle> mesh_refs;
    std::vector<AssetHandle> material_refs;
    AssetHandle skeleton_ref;
    std::vector<AssetHandle> animation_refs;
    Aabb bounds;
};
```

节点数组索引用于当前版本内的拓扑查找。`source_node_path` 用于业务定位和诊断。跨版本关联通过持久的模型节点与 PrefabNodeId 映射表示，详见第 2.2 节。

### 5.2 MeshAsset 与 SubMesh

```cpp
struct MeshVertexStreams {
    std::vector<glm::vec3> positions;
    std::vector<glm::vec3> normals;
    std::vector<glm::vec4> tangents;
    std::vector<glm::vec2> texcoord0;
    std::vector<glm::vec2> texcoord1;
    std::vector<glm::vec4> colors0;
    std::vector<glm::uvec4> bone_indices;
    std::vector<glm::vec4> bone_weights;
};

struct SubMesh {
    uint32_t first_index = 0;
    uint32_t index_count = 0;
    int32_t base_vertex = 0;
    AssetHandle material_ref;
    Aabb bounds;
};

struct MeshAsset {
    AssetHandle handle;
    std::string name;
    MeshVertexStreams vertices;
    std::vector<uint32_t> indices;
    std::vector<SubMesh> submeshes;
    Aabb bounds;
};
```

索引统一使用 `uint32_t`。Artifact Writer 可在满足范围时选择 16 位压缩，但 CPU 规范结构不应受当前 Primitive 原型的 `uint16_t` 限制。

### 5.3 MaterialAsset

第一阶段沿用当前金属度/粗糙度模型并扩展纹理引用：

```cpp
struct MaterialAsset {
    AssetHandle handle;
    std::string name;
    glm::vec4 base_color{1.0f};
    float metallic = 0.0f;
    float roughness = 0.5f;
    glm::vec3 emissive{0.0f};
    float normal_scale = 1.0f;
    AlphaMode alpha_mode = AlphaMode::Opaque;
    float alpha_cutoff = 0.5f;
    bool double_sided = false;
    AssetHandle base_color_texture;
    AssetHandle normal_texture;
    AssetHandle metallic_roughness_texture;
    AssetHandle occlusion_texture;
    AssetHandle emissive_texture;
};
```

Assimp 材质映射按语义处理，不能假设所有格式都提供完整 PBR 参数。导入器先读取 Assimp
已经归一化的 PBR 语义，再按源格式执行回退；源格式专用键不得泄漏到 `MaterialAsset`。

#### 5.3.1 统一属性映射

| 读取优先级 | Assimp/源语义 | SenTwin 字段 | 默认值与转换规则 |
|---|---|---|---|
| 1 | PBR Base Color | `base_color` | 缺失时回退 Diffuse；仍缺失使用 `(1, 1, 1, 1)` |
| 2 | Diffuse Color | `base_color.rgb` | 仅作传统材质回退，不覆盖已读取的 Base Color |
| 1 | Opacity / Base Color Alpha | `base_color.a` | 两者同时存在时相乘并限制到 `[0, 1]` |
| 1 | Metalness Factor | `metallic` | 缺失使用 `0.0`；传统 Specular 不直接等价为金属度 |
| 1 | Roughness Factor | `roughness` | 缺失时尝试由 Shininess 转换，否则使用 `0.5` |
| 2 | Shininess | `roughness` | 仅传统材质回退，使用 `sqrt(2 / (shininess + 2))` 并限制到 `[0.04, 1]` |
| 1 | Emissive Color | `emissive` | 缺失使用 `(0, 0, 0)`；若存在 Emissive Intensity 则相乘 |
| 1 | Normal Scale / Bump Scale | `normal_scale` | 缺失使用 `1.0`；Height 回退为 Normal 时沿用 Bump Scale |
| 1 | Occlusion Strength | `occlusion_strength` | 缺失使用 `1.0` |
| 1 | Alpha Mode | `alpha_mode` | glTF 精确映射；其他格式按透明度与贴图启发式判断并记录信息 |
| 1 | Alpha Cutoff | `alpha_cutoff` | `Mask` 时读取，缺失使用 `0.5` |
| 1 | Two Sided | `double_sided` | 缺失使用 `false`；不得通过关闭背面剔除修改 Mesh 数据 |
| - | Specular Color / IOR | 暂不写入 | 当前仅支持 Metallic-Roughness；保留导入警告和源元数据供后续扩展 |

冲突处理遵循“显式 PBR 属性 > 格式标准属性 > 传统材质回退 > SenTwin 默认值”。任何回退只填补
缺失字段，不覆盖高优先级数据。所有非无损转换都写入 `ImportMessage`，包含材质名、源语义和采用的规则。

#### 5.3.2 统一纹理映射

| Assimp/源纹理语义 | SenTwin `MaterialTextureSemantic` | 颜色空间 | 通道映射 |
|---|---|---|---|
| Base Color / Diffuse | `BaseColor` | sRGB | RGBA 原样读取 |
| Normal Camera / Normals | `Normal` | Linear | RGB 原样读取；优先于 Height/Bump |
| Height / Bump | `Height`，可派生 `Normal` | Linear | 单通道读取；派生法线时记录转换 |
| Metalness | `Metallic` | Linear | 优先 R；仅单通道图可接受灰度复制 |
| Diffuse Roughness | `Roughness` | Linear | 优先 R；仅单通道图可接受灰度复制 |
| glTF Metallic-Roughness | `MetallicRoughness` | Linear | R=`One`、G=`Green`、B=`Blue`、A=`One`，即 G=roughness、B=metallic |
| Ambient Occlusion / Lightmap | `Occlusion` | Linear | glTF 使用 R；其他格式优先 R 并记录来源 |
| Emissive | `Emissive` | sRGB | RGB 原样读取 |
| Opacity | 合并到 `BaseColor` Alpha 或独立预处理输入 | Linear | 优先 R；Artifact 阶段合并 Alpha，不新增运行时语义 |

每个 `MaterialTextureBinding` 同时保存 `texcoord_set`、UV 变换、Sampler、`strength` 和
`TextureChannelMapping`。同一纹理文件以不同颜色空间或用途使用时生成不同的 `TextureAsset`
导入实例，不能复用错误的 sRGB/Linear 解码结果。路径解析规则为：嵌入纹理标识优先，外部纹理
相对模型文件目录，其次才使用用户配置的搜索目录；禁止依赖进程工作目录。

当源文件提供独立 Metallic 与 Roughness 纹理时，CPU 阶段保留两个 Binding；Artifact 预处理
可以打包为 G=roughness、B=metallic。不得同时在最终 `MaterialAsset` 中保留独立纹理和
`MetallicRoughness` Binding。若两个语义来自同一张图，必须依据源格式声明通道，不能按文件名猜测。

#### 5.3.3 源格式差异

| 语义 | FBX | OBJ/MTL | glTF/GLB |
|---|---|---|---|
| 工作流 | 常见 Lambert/Phong，也可能包含 DCC 厂商 PBR 扩展 | 传统 Phong | 标准 Metallic-Roughness |
| Base Color | 优先 PBR Base Color，否则 Diffuse | `Kd` | `baseColorFactor` |
| Base Color Texture | PBR Base Color，否则 Diffuse 通道 | `map_Kd` | `baseColorTexture` |
| Metallic | 仅在显式 PBR 属性存在时读取；不由 Specular 猜测 | 默认 `0.0` | `metallicFactor` |
| Roughness | 显式 Roughness；否则由 Shininess 回退 | 由 `Ns` 转换 | `roughnessFactor` |
| Metallic/Roughness Texture | 读取显式语义，独立通道优先保留 | MTL 非标准扩展仅在 Assimp 明确解析时读取 | `metallicRoughnessTexture`：G=roughness、B=metallic |
| Normal/Height | Normal 优先；Bump/Height 仅作回退 | `norm` 优先，`map_Bump`/`bump` 作为 Height | `normalTexture`，并读取 `scale` |
| Occlusion | Ambient/AO 仅在语义明确时读取 | `map_ao` 等非标准扩展只在明确解析时读取 | `occlusionTexture`：R，并读取 `strength` |
| Emissive | Emissive Color/Texture | `Ke` / `map_Ke`（若解析器支持） | `emissiveFactor` / `emissiveTexture` |
| Alpha | Opacity、Transparent Color 和贴图组合，启发式判定 Blend | `d` 或 `Tr`，`map_d` | `alphaMode`、`alphaCutoff` 精确映射 |
| Double Sided | 读取 Two Sided 属性；缺失为 false | MTL 无标准字段，默认 false | `doubleSided` |
| UV | 保留 Assimp 返回的 UV channel 和变换 | 通常 UV0；保留贴图变换（若可得） | 精确保留 `texCoord` 与 `KHR_texture_transform`（若 Assimp 暴露） |

FBX 和 OBJ/MTL 的透明度、法线与 PBR 扩展在不同导出器之间差异较大。导入器必须记录实际命中的
属性、贴图语义和回退路径；不支持的厂商属性保留为导入警告，不能静默伪造高置信度 PBR 参数。
glTF/GLB 按规范语义映射，不应用 FBX/OBJ 的文件名猜测或 Shininess 回退覆盖其显式值。

#### 5.3.4 Alpha 判定与降级

| 条件 | `alpha_mode` | 处理 |
|---|---|---|
| glTF `OPAQUE` / `MASK` / `BLEND` | 精确对应 | `MASK` 同时读取 cutoff |
| 非 glTF：Opacity 或颜色 Alpha `< 1` | `Blend` | 记录启发式判定信息 |
| 非 glTF：存在 Opacity Texture | `Blend` | Artifact 阶段合入 Base Color Alpha |
| 无任何透明语义 | `Opaque` | Base Color Alpha 规范化为 `1` |
| Renderer 暂不支持某模式 | 保留原模式 | 使用最接近的运行时降级并记录警告，不修改资产语义 |

缺失纹理时保留材质因子并跳过对应 Binding；无法解析的纹理、无效 UV 集或不支持的嵌入格式均记为
`Warning`。材质本身仍可成功导入，运行时使用因子和默认纹理。只有材质结构损坏或必需数据无法验证时
才将该材质标为导入失败。

### 5.4 TextureAsset

```cpp
struct TextureAsset {
    AssetHandle handle;
    std::string name;
    std::filesystem::path source_path;
    TextureUsage usage = TextureUsage::Color;
    ColorSpace color_space = ColorSpace::Srgb;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t mip_count = 1;
    PixelFormat format = PixelFormat::Rgba8;
    std::vector<std::byte> pixels;
};
```

外部纹理路径相对源模型目录解析；嵌入纹理提取为独立 TextureAsset。颜色纹理使用 sRGB，法线、金属度、粗糙度和遮蔽纹理使用线性空间。

### 5.5 SkeletonAsset 与 AnimationAsset

- Skeleton 保存关节的稳定 PrefabNodeId、父关节、绑定矩阵及每个 Mesh 的逆绑定表。
- Animation 保存以秒表示的时长和关键帧，以及通过 PrefabNodeId 绑定的平移、旋转和缩放通道。导入时校验并使用源 ticks-per-second。
- 源节点名用于解析 Assimp 通道。重名歧义拒绝导入，运行时使用对应的稳定关节 ID。
- 模型容器、Skeleton 和 Clip 由同一导入事务发布。静态模型沿用自己的产物版本。

## 6. 坐标系、单位与后处理

SenTwin 规范空间暂定为：

- 右手坐标系。
- Y 轴向上。
- 长度单位为米。
- 正面绕序为逆时针；当前 Vulkan Rasterizer 使用 CCW。
- Vulkan 投影 Y 翻转属于相机/渲染层，不写入模型顶点。

导入器必须显式读取并记录源单位。FBX 的 `UnitScaleFactor` 等元数据需要进入转换过程和导入报告，不能仅依赖格式默认值。

默认 Assimp 后处理建议：

- `aiProcess_Triangulate`
- `aiProcess_JoinIdenticalVertices`
- `aiProcess_SortByPType`
- `aiProcess_ValidateDataStructure`
- `aiProcess_ImproveCacheLocality`
- 缺失时使用 `aiProcess_GenSmoothNormals`
- 具备 UV 和法线时使用 `aiProcess_CalcTangentSpace`
- 需要统一单位时使用明确配置的全局缩放流程

默认禁止：

- `aiProcess_PreTransformVertices`：会把节点变换烘焙进顶点并破坏层级用途。
- `aiProcess_OptimizeGraph`：可能重写节点结构。
- `aiProcess_OptimizeMeshes`：可能按材质等条件合并 Mesh，工业模型默认关闭。
- 无条件 `MakeLeftHanded` / `FlipWindingOrder`：只允许由明确坐标转换策略启用。

所有后处理开关必须写入 Import Settings Hash，保证重新导入可追踪。

## 7. CPU 与 GPU 分层迁移

当前 `src/scene/MeshAsset` 是过渡实现：它同时描述 Primitive 类型并直接持有 `VulkanMesh`。该结构违反目标分层，但不能在 Assimp 接入时直接删除。

分三步迁移：

1. 新增纯 CPU `assets/model/MeshAsset`、`ModelAsset` 和 `SubMesh`，不包含 Vulkan 头文件。
2. 将当前 `VulkanMesh` 演进为 `GpuMesh`，由 GPU Upload/Renderer 管理。
3. PrimitiveMeshFactory 也输出新的 CPU MeshAsset，再走统一 GPU 上传路径；完成后删除旧的混合型 `scene/MeshAsset`。

迁移期间应避免两个同名 `MeshAsset` 长期并存。实际落代码时可先将旧类型改名为 `PrimitiveMeshResource`，再引入正式 CPU `MeshAsset`。

## 8. SenTwin Artifact

Artifact v1 的完整二进制布局、版本策略、依赖模型、校验规则和运行时状态机见
[`docs/artifact-format.md`](artifact-format.md)。本节保留总体约束。

### 8.1 通用头

每个 Artifact 包含：

```text
magic
asset_type
format_version
engine_version
uuid
source_uuid / source_path
source_content_hash
import_settings_hash
payload_size
dependency_count
dependencies[]
```

要求：

- 明确字节序和字段宽度。
- 版本不兼容时拒绝猜测读取。
- Artifact 写入采用临时文件 + 原子替换。
- UUID 在重新导入时保持稳定。
- Source Hash 或 Import Settings Hash 变化时标记需要重导入。
- Artifact 中只保存 UUID/相对 Artifact 路径，不保存开发机绝对路径。

### 8.2 文件职责

| 扩展名 | 内容 |
|---|---|
| `.model` | 节点层级、局部变换、资源引用、整体 Bounds，以及新版本中的模型 Prefab 模板和子资源身份映射 |
| `.mesh` | 顶点流、索引、SubMesh、材质引用、Bounds |
| `.material` | PBR 参数和 TextureAsset 引用 |
| `.texture` | 处理后纹理、Mip、格式、色彩空间 |
| `.skeleton` | 骨骼层级和逆绑定矩阵 |
| `.animation` | 动画 Clip 和关键帧通道 |

当前 `.mat` 保留为编辑器可修改的材质源资源，由 AssetCompiler 生成运行时 `.material`，避免破坏
现有 Material 工作流。Scene 和其他 Artifact 仅保存 Material UUID。

## 9. 大模型预留

工业与数字孪生模型不得在导入时默认扁平化。建议在保持逻辑节点树的同时，建立独立空间分块数据：

- ModelNode 保留源业务层级、诊断路径及持久节点身份。
- Render Chunk 保存可流式加载的 Mesh/SubMesh 集合。
- 节点到 Render Chunk 使用多对多映射，不用物理合并替代逻辑层级。
- 每个 Node、Mesh、SubMesh、Chunk 都保存 Bounds。
- Artifact 允许按 Chunk 分文件，支持异步 IO 和分阶段 GPU 上传。
- GPU 上传使用预算队列，避免一次导入导致显存峰值。
- LOD、实例化、纹理压缩和卸载策略由预处理阶段生成元数据。
- 业务绑定通过持久的源节点标识、PrefabNodeId 或实例 GameObjectId 表达。
- 后续视锥裁剪先以 Node/Chunk Bounds 做粗粒度，再以 SubMesh Bounds 做细粒度。

## 10. 构建与部署边界

最终 CMake 应拆出至少两个目标：

```text
SenTwinAssetCore       # CPU Asset、Artifact Reader/Writer，无 Assimp/Vulkan
SenTwinAssimpImporter  # 链接 assimp，只供 Editor/AssetCompiler 使用
SenTwinRuntime         # Artifact Reader、AssetManager、RHI，不链接 assimp
SenTwinEditor          # 使用 SenTwinAssimpImporter
```

Windows 与麒麟 Linux 均通过 vcpkg/CMake `find_package(assimp CONFIG REQUIRED)` 接入。Assimp 不应作为运行时发布包的必要动态依赖；优先将导入器放入编辑器或独立 AssetCompiler 交付物。

当前 Windows 开发环境已经通过 vcpkg 安装 Assimp，并实现独立 `SenTwinAssimpImporter` 静态目标。
麒麟 Linux 构建仍需在对应 triplet 中安装并验证 Assimp；发布 Runtime 时不得携带不需要的导入依赖。

## 11. 实施顺序

以现有 Assimp、Artifact、Prefab 和编辑命令为基础，依次完成模型模板与稳定身份、静态模型实例化、覆盖与重新导入同步、兼容转换与默认入口、Prefab Variant 与嵌套。骨骼和动画单独验收。每阶段的接入点、测试和默认切换条件见 [模型 Prefab 实施路线](model-prefab-implementation.md)。

## 12. 验收标准

- 同一接口成功识别并导入 FBX、OBJ、glTF、GLB。
- 上层代码不存在 `aiScene`、`aiMesh` 等 Assimp 类型。
- 导入器销毁后 SenTwin CPU Asset 仍完整有效。
- 导入过程不创建任何 Vulkan 对象。
- FBX 节点名称、父子关系和局部变换得到保留。
- 缺失法线/切线可按设置生成，所有面被三角化。
- Material 和 Texture 依赖使用 AssetHandle。
- 新实例展开为正常可编辑的 GameObject 子树。Scene 保存实例身份、源关联、场景摆放与覆盖，资源按 UUID 恢复。
- 两个实例共用模型资产，子零件各自有独立 GameObjectId。改绑、保存重开、重新导入和撤销按同一套关联恢复。
- 第二次启动可仅通过 SenTwin Artifact 恢复资源，不读取源 FBX。
- Missing Asset 有明确日志和默认资源回退策略。
- 大模型导入不会默认启用破坏节点层级的合并选项。

## 13. 风险与验证样本

需要建立固定测试资产集：

- FBX：厘米/米单位、Y-up/Z-up、嵌入纹理、多材质、多节点、重复节点名、骨骼动画。
- OBJ：多 object/group、MTL、缺失法线、非三角面、外部纹理。
- glTF：外部 bin/纹理、PBR 材质、多 UV。
- GLB：嵌入纹理、动画、蒙皮。
- 工业大模型：深节点树、大量小 Mesh、超大单 Mesh、重复实例。

重点风险：FBX 单位元数据差异、坐标变换重复应用、材质语义不一致、嵌入纹理命名、重复节点名、超大索引范围和导入峰值内存。所有转换都必须进入 Import Report，禁止静默修正。

## 14. 生成骨骼数据

启用骨骼预览时，导入事务将含蒙皮范围的模型发布为版本 4 的 `.model` 容器索引。同一 `Library/Artifacts/model-generations/<generation>/` 目录下的 `<skeleton-uuid>.skeleton` 记录 Model UUID、生成 Prefab UUID、拓扑顺序的稳定 Bone ID、父关节、模型空间绑定矩阵和每个内嵌 Mesh 的逆绑定表。源 `.meta` 持久记录骨骼 UUID，运行时 Registry 和 Player 包沿用同一个身份。旧权重流和引用字段仍按原格式处理。

顶点索引只作为当前网格关节表的偏移。关节身份来自经源节点匹配验证的 PrefabNodeId。导入和读取时检查关节映射、有限且可逆的仿射矩阵、逆绑定一致性和归一化权重。当前姿势由 Scene 的关节 GameObject 提供。计算关节矩阵时先去掉实例摆放，再转换回网格的绑定空间，最终应用该零件的当前世界变换。Renderer 共享 CPU/GPU 几何，每实例提交自身的姿势矩阵。

## 15. 模型动画 Clip

模型动画 Clip 使用同一代际目录下的 `<clip-uuid>.animation`。二进制 Artifact 描述段版本 1 保存模板、模型、骨骼 UUID 和秒制关键帧。绑定使用稳定的关节 PrefabNodeId。源 Clip 可通过 glTF `animation.extras.persistent_id` 提供持久身份，缺省时按稳定关节与通道组合和关键帧证据做一对一匹配。名字用于展示，歧义会拒绝发布。Player 从包内注册表验证 Clip 的所有者和绑定。每实例的时间与姿势只存在于当前 Runtime。

## 16. 参考

- [Assimp 官方仓库与能力说明](https://github.com/assimp/assimp)
- [Assimp 官方文档](https://assimp-docs.readthedocs.io/)
- [Unity 6 Rig 导入设置](https://docs.unity3d.com/6000.0/Documentation/Manual/FBXImporter-Rig.html)

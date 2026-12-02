# SenTwin Artifact Format

## 1. 目标与边界

SenTwin Artifact 是资源导入或预处理后的运行时格式。源 FBX、OBJ、glTF、GLB、图片和编辑器
`.mat` 都不是 Artifact；它们由 Editor/AssetCompiler 转换后，Runtime Asset Loader 只读取
Artifact，不依赖 Assimp，也不解析源资源。

v1 设计目标：

- 同时支持 Windows 与麒麟 Linux，文件布局与编译器 ABI 无关。
- 支持按资源 UUID 查找、依赖预取、异步 IO 和分阶段 GPU 上传。
- 小资源可整文件加载，大 Mesh/Texture 可按 Section 或独立 Chunk 加载。
- Writer 可演进，Reader 对未知可选 Section 前向兼容。
- 损坏、不完整和版本不兼容必须可诊断，禁止猜测读取。

非目标：Artifact 不是用户手写格式、不是场景源文件、不是长期保存 Assimp 数据的容器，也不直接
序列化 C++ 对象内存、指针、`std::string`、`std::vector`、`glm` 或 Vulkan 句柄。

## 2. 文件与目录约定

| 资源 | 扩展名 | 主要内容 |
|---|---|---|
| Model | `.model` | 节点树、局部变换、资源引用、Bounds |
| Mesh | `.mesh` | 顶点流、索引、SubMesh、Bounds |
| Material | `.material` | PBR 参数、纹理 Binding |
| Texture | `.texture` | GPU 就绪纹理、Mip、Sampler、色彩空间 |
| Environment | `.environment` | v1静态环境索引；source hash/版本/settings和4个Texture UUID，见[环境预计算](environment-precompute.md) |
| Skeleton | `.skeleton` | 骨骼层级、逆绑定矩阵、节点映射 |
| Animation | `.animation` | Clip、通道、关键帧 |

建议缓存布局：

```text
Library/Artifacts/
  ab/
    abcdef...uuid.mesh
  cd/
    cdef01...uuid.texture
Library/ArtifactRegistry.registry
```

前两位目录仅用于分散文件数量。Registry 保存 `UUID -> 相对路径、类型、版本、依赖、状态`，不是
唯一真相；Registry 丢失时可以扫描 Artifact Header 重建。Artifact 内不得保存开发机绝对路径。

`.mat` 保持为可编辑的 Material 源资源，导入后生成 `.material`。Scene 和其他 Artifact 只引用
资源 UUID，不引用 `.mat` 路径。

## 3. 通用二进制规则

- 所有整数采用 Little Endian。
- `float32` 使用 IEEE 754；禁止写入 NaN 和 Infinity。
- 矩阵按明确字段顺序逐元素写入，不能直接写 `sizeof(glm::mat4)`。
- Offset 与 Size 使用 `uint64_t`，支持超过 4 GiB 的工业资源。
- Section 起始位置默认 16 字节对齐；GPU 上传数据建议 256 字节对齐。
- 字符串采用 UTF-8，格式为 `uint32 byte_count + bytes`，不包含结尾零字符。
- UUID 在 v1 中编码为 UTF-8 长度字符串，以兼容当前 UUID 表示；Reader 限制最大 128 字节。
- 枚举以固定宽度无符号整数编码；未知必需枚举值必须拒绝，未知可选值允许降级。
- 所有数量在分配内存前进行上限、乘法溢出和文件范围校验。

## 4. 容器布局

```text
+----------------------------+
| ArtifactHeader (fixed)     |
+----------------------------+
| Metadata                   |
| - asset UUID/name          |
| - source identity/hashes   |
| - dependency records       |
+----------------------------+
| SectionTable               |
+----------------------------+
| Section 0 data             |
+----------------------------+
| padding/alignment          |
+----------------------------+
| Section 1 data ...         |
+----------------------------+
```

### 4.1 ArtifactHeader v1

以下是线上的逻辑字段顺序，不代表可用 C++ `struct` 直接读写：

| 字段 | 类型 | 规则 |
|---|---|---|
| magic | `byte[8]` | ASCII `SENTWINART` |
| endian_marker | `uint32` | 固定 `0x01020304` |
| header_version | `uint16` | 当前为 `1` |
| asset_type | `uint16` | Model/Mesh/Material/Texture/Skeleton/Animation |
| format_version | `uint32` | 该 asset type 的 payload 版本，v1 均从 `1` 开始 |
| flags | `uint32` | 容器能力位；未知必需位拒绝读取 |
| header_size | `uint32` | Header 字节数 |
| file_size | `uint64` | 完整文件大小 |
| metadata_offset | `uint64` | Metadata 起点 |
| metadata_size | `uint64` | Metadata 大小 |
| section_table_offset | `uint64` | Section Table 起点 |
| section_count | `uint32` | Section 数量 |
| reserved | `uint32` | 必须写零，Reader 忽略 |
| content_hash | `byte[32]` | 除该字段外规范化文件内容的 SHA-256 |

`header_version` 只描述容器头；`format_version` 描述具体资源 payload。两者独立演进。

### 4.2 Metadata v1

Metadata 按以下顺序编码：

```text
asset_uuid
asset_name
source_uuid              # 无则为空串
source_relative_path     # 仅编辑器诊断使用，可为空
source_content_hash[32]  # SHA-256；无源资源则全零
import_settings_hash[32] # 规范化 settings 的 SHA-256
engine_writer_version
dependency_count: uint32
dependencies[]
```

Dependency Record：

| 字段 | 类型 | 说明 |
|---|---|---|
| uuid | UTF-8 string | 被引用资源 UUID |
| asset_type | `uint16` | 预期资源类型 |
| usage | `uint16` | Mesh/Material/Texture/Skeleton 等用途 |
| flags | `uint32` | Required、Optional、Streaming |

依赖记录只保存 UUID 和类型，不保存绝对路径。Required 依赖缺失时该资源进入 `MissingDependency`；
Optional 依赖缺失时使用对应默认资源并输出一次可定位日志。

### 4.3 Section Table

每个 Section Entry 固定包含：

| 字段 | 类型 | 说明 |
|---|---|---|
| section_type | `uint32` | 类型内定义的 Section ID |
| flags | `uint32` | Required、Compressed、Streamable |
| offset | `uint64` | 文件内偏移 |
| stored_size | `uint64` | 文件中实际字节数 |
| decoded_size | `uint64` | 解压后字节数 |
| element_count | `uint64` | 可为 0；便于预分配和校验 |
| alignment | `uint32` | 2 的幂，至少 1 |
| compression | `uint16` | None；v1 预留 Zstd，不强制实现 |
| reserved | `uint16` | 写零 |
| checksum | `uint32` | stored bytes 的 CRC32，用于快速局部校验 |

Reader 必须跳过未知的 Optional Section；未知 Required Section、Section 重叠、越界、非法对齐或解压
大小不匹配均拒绝加载。SHA-256 用于内容寻址和完整性，CRC32 用于流式 Section 的快速错误定位。

## 5. 各资源 Payload v1

### 5.1 `.model`

| Section | 内容 |
|---|---|
| ModelInfo | Root node index、整体 Bounds、节点/引用数量 |
| Nodes | 名称、parent index、child range、局部 TRS/Matrix、local/hierarchy Bounds、source node path |
| ChildIndices | 扁平化的 child index 数组 |
| MeshRefs | 节点到 Mesh UUID 的引用范围 |
| MaterialRefs | Model 使用的 Material UUID 集合 |
| SkeletonRefs | Skeleton UUID 集合，可选 |
| AnimationRefs | Animation UUID 集合，可选 |

节点数组顺序稳定，重新导入时优先使用规范化 `source_node_path` 匹配；数组索引只在同一 Artifact 内有效，
业务绑定不得持久化节点数组下标。

### 5.2 `.mesh`

| Section | 内容 |
|---|---|
| MeshInfo | Vertex/index/submesh 数量、Bounds、Topology、index type |
| VertexLayout | 每个流的 Semantic、Format、stride、element count |
| VertexStream | Position/Normal/Tangent/UV/Color/Skin 等独立流，可多个 |
| IndexData | `uint16` 或 `uint32`；由 Artifact Writer 选择 |
| SubMeshes | index range、base vertex、Material UUID、Bounds |

Position 是必需 Section；其余顶点流可选。Writer 只有在所有有效索引均可表示时才输出 `uint16`。
大 Mesh 可以拆为多个 `.mesh`，不得让单个 Section 的局部索引范围溢出。

### 5.3 `.material`

| Section | 内容 |
|---|---|
| MaterialInfo | workflow、Base Color、Metallic、Roughness、Emissive、Normal/AO 强度、Alpha、Double Sided |
| TextureBindings | Semantic、Texture UUID、UV set、UV transform、Channel Mapping、Strength |

具体语义和各源格式映射遵循 `docs/model-import-architecture.md` 的材质映射表。同一语义最多一个最终
Binding；独立 Metallic/Roughness 与打包 MetallicRoughness 不得同时存在。

### 5.4 `.texture`

| Section | 内容 |
|---|---|
| TextureInfo | dimension、usage、color space、pixel format、尺寸、layer/mip 数量、Sampler |
| MipTable | 每个 layer/mip 的尺寸、Data Section 内 offset/size |
| TextureData | GPU 就绪像素或块压缩数据，Streamable |

Mip 以 layer-major、mip-minor 排列，与当前 `TextureAsset` 校验规则一致。初期允许 RGBA8；BC 等压缩格式
由平台构建配置决定，不能把 Windows 专用格式无条件发布到麒麟目标。

### 5.5 `.skeleton` 与 `.animation`

- SkeletonInfo + Bones：名称、parent、inverse bind matrix、ModelNode 稳定路径。
- AnimationInfo + Channels + Keyframes：Clip 时长、ticks per second、目标路径、T/R/S 关键帧。
- 时间统一存 `float64` 秒或明确的 ticks；v1 Writer 选定后同一文件不可混用。
- 动画 Section 可按 Clip 拆分并标记 Streamable。

## 6. 版本与兼容策略

- `header_version` major-only：不支持即拒绝整个文件。
- 每个 asset type 独立维护 `format_version`，不能用引擎版本替代格式版本。
- 新增 Optional Section 或尾部可跳过字段可保持版本；改变字段含义、顺序或必需性必须升版本。
- Reader 至少支持当前版本；是否支持旧版本由显式 Migrator 决定，禁止在 Reader 内散布猜测逻辑。
- Writer 始终只写当前版本。旧 Artifact 通过重新导入或离线迁移升级。
- `engine_writer_version` 仅用于诊断，不参与兼容判断。

## 7. 生成、提交与失效

Artifact Key 由以下规范化输入计算：

```text
SHA-256(
  source_content_hash
  + import_settings_hash
  + importer_id_and_version
  + artifact_schema_version
  + target_platform_profile
)
```

同一源资源重新导入时资产 UUID 保持稳定，内容 Hash 可以变化。生成流程：

1. Writer 在目标目录创建唯一临时文件。
2. 完整写入、回填 Header 和 Hash，并重新打开校验 Header/Section。
3. Flush 文件内容。
4. 使用同目录原子替换提交目标文件。
5. 最后更新 Registry；Registry 更新失败不破坏已完成 Artifact。

导入中断或校验失败只删除本次临时文件，不覆盖上一个有效 Artifact。Source Hash、Settings Hash、Importer
版本、Schema 或目标平台变化均标记 `Stale`；依赖内容变化是否级联重建由 usage 决定，UUID 变化必定重建引用者。

## 8. Runtime Loader 状态与错误

建议状态机：

```text
Unloaded -> HeaderReady -> DependenciesReady -> CpuReady -> UploadQueued -> GpuReady
                    \-> MissingDependency / Failed
```

- Header/Metadata 可单独读取，用于 Registry 重建和依赖调度。
- Mesh 的 Position/Index 与 Texture 的低 Mip 可优先加载，剩余 Streamable Section 后续补齐。
- CPU Reader 只产出 SenTwin CPU Asset；GPU Upload 层才创建 Vulkan 资源。
- 同一 UUID 的并发请求合并，资源发布采用不可变快照；失败不得留下半初始化对象。
- 错误至少包含 Artifact 路径、UUID、类型、Header/Payload 版本、Section 和失败原因。
- 缺失 Material/Texture 使用默认资源；缺失必需 Mesh/Model 不伪造几何体，并向场景返回明确失败状态。

## 9. 安全与校验限制

实现 Reader 时必须配置上限并可由构建目标调整：文件大小、Section 数量、字符串长度、依赖数量、节点数、
顶点/索引数、Mip 数、解压后大小和总内存预算。读取顺序为 Header 基础校验、文件范围校验、Section
不重叠校验、CRC、解压预算、Payload 语义校验、可选 SHA-256。任何 `count * stride` 都使用 checked
arithmetic。

来自项目外部或下载缓存的 Artifact 一律视为不可信输入。Artifact 不包含可执行代码；压缩算法和图片
解码器也必须接受严格大小预算。

## 10. 第一阶段实现范围

第一阶段只实现：

1. 通用 Header、Metadata、Dependency、Section Table 和校验工具。
2. `.model`、`.mesh`、`.material`、`.texture` 的无压缩 Writer/Reader。
3. SHA-256 内容 Hash、Section CRC32、临时文件原子提交。
4. 基于 UUID 的简单 Registry 和同步加载；接口预留异步加载。
5. Round-trip、截断文件、越界 Section、错误版本、缺失依赖和确定性输出测试。

Zstd、LOD/Chunk、远程缓存、骨骼动画和真正的异步流式加载后续实现，不阻塞静态模型闭环。

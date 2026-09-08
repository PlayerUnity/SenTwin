# Model Container Artifact v2

## 目标

Model Container 将一个 `.nmodel` 与大量独立 `.nmesh` 收敛为一个或少量可顺序读取的容器。容器继续使用 `.nmodel` 扩展名，并通过 `format_version=2` 与旧引用型 `.nmodel v1` 区分。

该格式用于保存容器索引、Node/Mesh/Chunk Table 和连续 Payload。旧 `.nmodel v1` 交给 Container Reader 时必须明确返回 `Reimport required`，不得静默解释为新格式。

## 逻辑布局

```text
ArtifactHeader
ModelContainerHeader
NodeTable
MeshTable
ChunkRangeTable
Payload
```

- `ModelContainerHeader`：索引版本，Node、Mesh、Chunk 数量及各 Table Range。
- `NodeTable`：名称、源节点路径、父节点、Local Transform、Bounds 和 Mesh Index。
- `MeshTable`：Mesh UUID、名称、Chunk 起始位置与数量、Bounds，以及 Vertex、Index、LOD、Meshlet 总 Range。
- `ChunkRangeTable`：所属 Mesh、Chunk Index、SubMesh、Material、Bounds，以及 Vertex、Index、LOD、Meshlet、Remap、Primitive Range。
- `Payload`：所有 Mesh 的连续二进制数据区。

Mesh Range 的 Offset 相对于 Payload 起点，数据默认按 16 字节对齐。每个 Payload Range 包含：

```text
Offset + Size + Count + Alignment + Checksum
```

每个 Mesh 的 Vertex、Index、LOD 和 Meshlet 分别保存校验信息；Reader 同时验证容器总体 Payload Checksum 和各 Range Checksum。

## 读取策略

- 首次读取 Model Header、Node Table、Mesh Table 和 Chunk Range Table。
- 根据需求合并相邻 Payload Range，避免针对每个 Mesh 或 Chunk 重复打开文件。
- 小模型可以顺序读取完整 Payload；大模型按 Initial Coverage 和 Chunk Priority 读取目标 Range。
- 未修改 Artifact 的 Content Hash 校验结果可以缓存，避免重复执行完整校验。
- 异步结果提交前检查 Model UUID、Content Hash、Artifact Version、Registry Generation、Range 和 Checksum。

## 版本规则

- `.nmodel v1`：旧引用型 Model Artifact。
- `.nmodel v2`：Model Container。
- Container Reader 不接受 v1；旧资源需要 Reimport。
- 新导入事务成功发布 Container 后，才允许清理旧的独立 Mesh Artifact。
- Registry 依赖从“Model → 多个 Mesh 文件”升级为“Model Container → 内部 Mesh UUID”。

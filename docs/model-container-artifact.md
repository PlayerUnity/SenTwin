# Model Container Artifact v2

## 目标

Model Container 将一个 `.nmodel` 和大量独立 `.nmesh` 收敛为一个或少量可顺序读取的容器。容器继续使用 `.nmodel` 扩展名，通过 `format_version=2` 与旧的引用型 `.nmodel v1` 区分。

本阶段完成容器索引、每 Mesh Payload 打包和格式边界，不替换现有运行时 Reader。旧 `.nmodel v1` 交给容器 Reader 时必须明确返回 `Reimport required`。

## 逻辑布局

```text
ArtifactHeader
ModelContainerHeader
NodeTable
MeshTable
ChunkRangeTable
Payload
```

- `ModelContainerHeader`：索引版本，Node、Mesh、Chunk 数量和各表 Range。
- `NodeTable`：名称、源节点路径、父节点、Local Transform、Bounds 和 Mesh Index。
- `MeshTable`：Mesh UUID、名称、Chunk 起始位置与数量、Bounds，以及 Vertex、Index、LOD、Meshlet 总 Range。
- `ChunkRangeTable`：所属 Mesh、Chunk Index、SubMesh、Material、Bounds，以及 Vertex、Index、LOD、Meshlet、Remap、Primitive Range。
- `Payload`：所有 Mesh 的连续二进制数据区。

Mesh Range 的 Offset 相对 Payload 起点，数据按16字节对齐。所有 Payload Range 均包含：

```text
Offset + Size + Count + Alignment + Checksum
```

每个 Mesh 的 Vertex、Index、LOD、Meshlet 分别保存 CRC32。Reader 同时校验容器总 Payload Checksum 和每个 Mesh Range Checksum。

## 版本规则

- `.nmodel v1`：旧引用型 Model Artifact，继续由现有 Reader 加载。
- `.nmodel v2`：Model Container。
- Container Reader 不接受 v1，不允许把旧文件静默解释成新容器。
- 运行时正式切换到 v2 前，导入事务和 Registry 仍保持现有行为。

## 后续接入顺序

1. 将 Container Packer 接入 Model Import Transaction，发布真实 `.nmodel v2`。
2. AssetLoadJob 一次打开容器，根据 Range Table 合并相邻读取。
3. Registry 依赖从“Model → 多个 Mesh 文件”升级为“Model Container → 内部 Mesh UUID”。
4. Reimport 成功提交后再删除旧的独立 Mesh Artifact。

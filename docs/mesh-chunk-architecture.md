# Mesh 优化与 Chunk 架构

## 导入流程

Assimp 将 `aiMesh` 转换为 SenTwin 自有 `MeshAsset` 后，才进入 Mesh 优化阶段；该阶段不得依赖 Assimp 类型。

当前流程如下：

1. 保留源模型的 `ModelNode` 层级和 `SubMesh` 材质边界。
2. 将 `base_vertex` 归一化到 32 位 Index Buffer。
3. 在每个 `SubMesh` 内独立进行三角形空间排序。
4. 将排序后的三角形拆分为 Chunk。
5. 优化每个 Chunk 的顶点缓存局部性和 Overdraw。
6. 重映射全部 Vertex Stream，改善 Vertex Fetch 局部性。
7. 重新计算 Mesh、SubMesh 和 Chunk Bounds。

默认单个 Chunk 最多包含 16,384 个三角形。Chunk 不跨越 `SubMesh`，因此一个 Chunk 始终只对应一种材质。Chunk 阈值属于 Import Settings；阈值或 Importer Version 变化后需要 Reimport。

## CPU 与 Artifact 数据

`MeshChunk` 保存：

- 连续 Index Range；
- 源 `SubMesh` 索引；
- Material 引用；
- 唯一顶点数量；
- 局部空间 AABB；
- LOD 与 Meshlet Range；
- Artifact Payload Range 和校验信息。

当前 `.mesh` 使用二进制 Section 和 Chunk Payload Range Table 保存 Vertex、Index、LOD 与 Meshlet 数据。旧 Artifact 版本不得静默按新布局读取，应明确要求 Reimport。

## LOD 与运行时边界

每个导入 Chunk 保存 LOD0，并可使用 `meshopt_simplify` 生成多个简化层级。LOD 选择以屏幕空间误差、相机距离、Viewport 和驻留状态为依据。

目标 LOD 尚未 Resident 时必须继续绘制上一个有效 LOD，不能直接消失。近景优先使用 LOD0；生成低 LOD 时需要保护 Chunk 边界，避免工业模型产生明显接缝。

运行时使用 GPU Page 分配 Vertex、Index、Meshlet 和 Indirect Range。多个 Chunk 可共享 Page，但每个 Chunk 独立记录 Range 和 Residency 状态，因此可按预算加载或卸载而不影响同模型的其他 Chunk。

## Chunk Residency

当前运行时包含：

- 可配置的 GPU Mesh Budget；
- Active Model Demand；
- `ChunkPriorityCalculator`；
- 异步 Artifact Range 读取；
- `StagingBufferPool` 与批量 GPU 上传；
- Timeline Semaphore/Fence Ticket；
- Initial Coverage 首次完整轮廓策略；
- 冷却时间和滞回卸载；
- Warm Cache 与运行时引用跟踪。

只有当前 SceneRenderData 中 Active 且具有有效 Runtime Instance 的模型、Pending Upload 和显式 Preload Request 可以形成 Chunk Candidate。Warm Cache 不参与每帧可见性和 Chunk 请求。

## 可见性与实例化

Scene View 和 Game View 分别计算可见列表，并共享 Chunk Residency。Chunk 的世界空间 Bounds 位于 Frustum 外时，不进入当前 View 的绘制列表。

可见 Draw Item 按以下关键属性分组：

- Pipeline；
- Material 与 Alpha Mode；
- Vertex/Index Buffer Page；
- Mesh UUID、Chunk 和选中 LOD；
- 兼容的 Instance Layout。

相同批次的多个 Model Instance 通过 Instance Buffer 合并。支持时使用 MultiDrawIndirect 或 DrawIndirectCount；设备能力不足、Range 异常或 Meshlet 路径失败时回退普通 Chunk Indexed Draw，模型不得消失。

Chunking 不合并 ModelNode、不拍平模型层级，也不跨材质合并。这是工业模型和数字孪生业务节点映射的基本约束。

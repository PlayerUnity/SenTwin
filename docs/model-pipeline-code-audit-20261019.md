# 工业模型导入到稳定显示：代码审计与 sx1 实施依据

日期：2026-10-19。范围：当前工作区真实代码；仅检查和记录，未修改加载、渲染、资源生命周期或资产。未启动 sx1、未清缓存、未执行 Reimport、构建或性能测试。因此下文没有本轮 P50/P95、FPS 或收益数字；历史验收文档中的数字不能作为当前基线。

## 1. 结论

当前并非没有缓存，也并非所有耗时都在 Assimp：已有源文件/依赖判定、文件快照和 CRC 缓存、CPU/GPU 缓存、分帧上传、Demand/几何缓存、双视口 Visibility/批次缓存、增量 Bounds/RenderProxy 和 InFlight 退休。

但这些设施没有完全贯穿主路径：

1. 当前异步 Model Container 入口仍解包全部 Mesh，没有复用 CpuAssetCache 的已解码 Model/Mesh；GPU 热缓存是在此后提交阶段才查询。
2. Range Table 已存在，但主入口先读整文件快照，再复制 Mesh 数据；不能据此声称已实现“只读当前需要 Chunk 的磁盘流式加载”。
3. 后台读取完成后的主线程提交仍有逐 Mesh 线性查找，以及 GPU 缓存 Miss 时的验证、顶点转换和 Chunk 重打包。
4. 静止缓存命中后仍存在 Key 全量遍历、候选状态复位、驻留验证、预算计划构造/排序、可见 Draw 遍历等工作；其中安全检查不能直接删除。
5. Hierarchy 的可见行绘制裁剪有效，但展开行列表和搜索过滤并非持久复用。

上述是代码事实，不是耗时排名。下一轮必须计时才能确定优先级。

## 2. 五条实际路径

### 2.1 首次导入：源文件到持久 Artifact

调用关系：

```text
EditorProjectPanel 的导入任务
  → ModelImportJob::start / run（后台 future）
  → evaluate_model_reimport（已有项目内源文件及 meta 时）
  → ModelImportService::import_model
  → AssimpMeshImporter::import
      → Assimp::Importer::ReadFile
      → ImportConverter::convert
      → optimize_mesh_and_build_chunks
      → ModelImportResult::validate
  → ModelImportTransaction::commit
      → prepare_model_source_meta
      → stage_model_container / stage_asset
      → 写暂存文件、读回验证、备份与发布、meta/Registry 更新
  → EditorProjectPanel::finish_model_import → ImportCompleted 资产事件
```

具体工作与证据：

- [ModelImportJob.cpp](/E:/Dev/SenTwin/src/editor/ModelImportJob.cpp:105)：`run` 检查取消，执行 Reimport 判定。Unchanged 直接完成；DependenciesOnly 仍调用完整 `import_model`，只在提交时禁止写 Model/Mesh，不等于跳过几何解析和优化。
- [ModelImportService.cpp](/E:/Dev/SenTwin/src/assets/import/ModelImportService.cpp:429)：`import_model` 检查格式、源路径和目标 Assets 范围，按策略复制/复用源文件，复制 FBX/glTF 依赖，再调用 importer。SourceReused 只表示源文件复用，不表示导入结果缓存命中。
- [AssimpMeshImporter.cpp](/E:/Dev/SenTwin/src/assets/import/AssimpMeshImporter.cpp:1485)：`import` 配置 Assimp、ReadFile、转换、汇总拓扑数量并验证；`ImportConverter::convert` 先按设置转换材质/纹理，再转换 Mesh、模型节点等。纹理解码/组合和 mip、法线/切线等受实际设置与输入影响，不是每次必然全执行。
- [MeshOptimizer.cpp](/E:/Dev/SenTwin/src/assets/model/MeshOptimizer.cpp:124)：`optimize_mesh_and_build_chunks` 包含按设置的索引/顶点优化、Chunk、属性约束简化 LOD、Meshlet 构建。这是离线导入工作，不应归入稳定显示每帧耗时。
- [ModelImportTransaction.cpp](/E:/Dev/SenTwin/src/assets/import/ModelImportTransaction.cpp:62)：`stage_model_container` pack 后写 `.model`，再 `ModelContainerIndexReader::read` 和 `unpack_model_container_meshes` 验证。它实际读回并解包几何，不能因日志叫 LightweightVerify 就认定只检查头部。
- `commit` 默认同时写 Model/Mesh 时使用一个 Model Container；不能假设每个 Mesh 都对应一个独立 `.mesh` 文件。材质/纹理另行发布；meta/Registry 失败有回滚路径。
- [EditorProjectPanel.cpp](/E:/Dev/SenTwin/src/editor/EditorProjectPanel.cpp:2230)：`finish_model_import` 发布资产事件。导入完成不等于实例已创建、GPU 上传完成或首帧已显示；端到端测量必须继续跨越下面的加载链。

### 2.2 已有 Artifact 冷加载：不再走 Assimp

```text
VulkanRenderer::instantiate_artifact_model
  → Registry UUID → Artifact 路径；构建 artifact_paths
  → AssetLoadJob::start_model / run_model（后台）
      → acquire_artifact_file_snapshot + read_artifact_identity
      → ModelContainerIndexReader::read(package)
      → unpack_model_container_model / unpack_model_container_meshes
      → CpuAssetCache::artifact_key
      → 读取 Material / 去重后读取 Texture
  → VulkanRenderer::process_asset_load_jobs（主线程轮询与提交校验）
  → commit_artifact_model
      → 按 Mesh UUID 查 CPU Mesh → GpuMeshCache::acquire
      → Miss: GpuMesh::enqueue_upload
  → process_model_uploads / update_chunk_streaming / GpuUploadQueue::process_frame
  → ModelInstance::create、初始覆盖检查 → render_ready → 正式绘制
```

- [VulkanRenderer.cpp](/E:/Dev/SenTwin/src/VulkanRenderer.cpp:1391)：每个实例请求遍历 Registry 构造 UUID→路径表，保存项目、Scene 生命周期、对象/运行时身份。不是加载原始 FBX。
- [AssetLoadJob.cpp](/E:/Dev/SenTwin/src/assets/AssetLoadJob.cpp:287)：`run_model` 当前成功主路径要求容器格式；旧 Model 格式明确要求 Reimport，不能把后面的兼容 CPU 缓存分支当成当前正常容器路径。
- [ArtifactHeader.cpp](/E:/Dev/SenTwin/src/assets/artifact/ArtifactHeader.cpp:107)：`acquire_artifact_file_snapshot` Miss 时分配整文件大小并读入内存。这里的 content_hash 从 Artifact 头取得，不是这个函数重新计算整文件哈希。
- [ModelContainerArtifact.cpp](/E:/Dev/SenTwin/src/assets/artifact/ModelContainerArtifact.cpp:806)：索引 Reader 另外打开文件读取 metadata、解析 JSON 并建立节点/Mesh/Chunk 索引，执行 `index.validate`。
- [ModelContainerArtifact.cpp](/E:/Dev/SenTwin/src/assets/artifact/ModelContainerArtifact.cpp:952)：package Reader 对所有 Mesh 的 vertex/index/lod/meshlet ranges 排序合并，分配 payload 并从快照 memcpy；统计里的 merged payload read 是此处内存区间复制，不代表相同数量的磁盘读。
- `ModelContainerPackage::validate` 检查总 payload 与 Mesh ranges 的 CRC；已验证快照可跳过重复 CRC，但仍有结构校验。`unpack_model_container_meshes` 再分配全部 Mesh 顶点流、基础/LOD 索引、Meshlet 等并验证 Mesh。
- 独立 Mesh Range Table 的 `ModelArtifactReader::read_chunk` / `MeshChunkLoadJob::run` 存在范围/类型/UUID/版本/CRC 校验，但不能用它证明当前 Model Container 实例化主路径按 Chunk 冷读。需区分“能力存在”与“入口实际使用”。
- [VulkanRenderer.cpp](/E:/Dev/SenTwin/src/VulkanRenderer.cpp:1878)：`process_asset_load_jobs` 在 `draw_frame` 调用；完成结果经 Generation/身份校验后提交。后台读取不代表后续 CPU/GPU 准备也全部在后台。
- [GpuMesh.cpp](/E:/Dev/SenTwin/src/rhi/vulkan/GpuMesh.cpp:259)：`enqueue_upload` 验证 Mesh，`build_vertices`，按 Chunk 重映射局部顶点/索引并准备 Meshlet 数据。函数名的 enqueue 不能解读为“只把指针放进队列”。
- `update_model_initial_coverage` 和 Visibility 的 `render_ready` 门禁防止把先到的低 LOD 碎块当作完整模型；最低完整轮廓所需时间需单列，不能用首个上传完成代替可见完成。

### 2.3 CPU/GPU 缓存命中：需要分层报告

| 层 | 已有行为和命中后仍执行的工作 | 失效/淘汰边界 |
| --- | --- | --- |
| 源导入判定 | `evaluate_model_reimport` 检查源 hash、settings、importer/schema、Artifact 身份和依赖 hash；Unchanged 不重导入，但检查不是零成本 | 源/依赖、设置、版本、文件缺失；DependenciesOnly 仍进入 importer |
| Artifact 文件快照 | path + size + write_time 命中复用整文件 bytes；已验证 range CRC 可复用 | 显式 invalidate、尺寸/时间变化、文件缓存预算淘汰；不是已解码 Mesh 缓存 |
| CPU Model/Mesh | `CpuAssetCache::load_model/load_mesh` 用 UUID/format/content hash 查已解码对象；`make_key` 有路径身份 memo | invalidate UUID、同 UUID 新 key、clear；Mesh 有预算/冷却期/use_count 淘汰 |
| 当前 Container job | 先完整解包，随后 `artifact_key`；容器 `result.cache_hit=false`，没有调用上述已解码 Model/Mesh 加载入口 | 每个新实例请求仍可重复解包；快照/CRC 命中不改变此事实 |
| GPU Mesh | `GpuMeshCache::acquire` key 为 Mesh UUID + Artifact version/hash + GPU layout；命中避开上传 factory | 新内容/布局、Registry modified/removed、预算/冷却淘汰、clear；旧版本进入退休队列 |
| GPU Chunk | 命中 GpuMesh 不保证所有 Chunk 仍驻留；Demand 可能恢复缺失 Chunk | 预算驱逐、Range/Generation、上传失败/替换；必须检查实际状态 |

证据：[CpuAssetCache.cpp](/E:/Dev/SenTwin/src/assets/CpuAssetCache.cpp:100)、[GpuMeshCache.cpp](/E:/Dev/SenTwin/src/rhi/vulkan/GpuMeshCache.cpp:7)、[ModelSourceMeta.cpp](/E:/Dev/SenTwin/src/assets/import/ModelSourceMeta.cpp:446)。

重要限制：GPU 缓存查询发生在完整后台加载之后；当前 `instantiate_artifact_model` 没有先用 GPU 热缓存绕过 `AssetLoadJob`。`commit_artifact_model` 每个 mesh_ref 用 `find_if(loaded_result->meshes)`，M 个 Mesh 对 M 个结果最坏 O(M²)，然后才获取 GPU 缓存。此时即使命中也已经付出了查找、拓扑统计和 key 构造等成本。

`CpuAssetCache::make_key` 身份 Miss 会另外读文件计算 FNV 内容 key；`load_model/load_mesh/artifact_key` 持有同一 mutex，因此检查锁覆盖 I/O/哈希的耗时。但当前 Container 不走 decoded cache，不应把全部解包时间误记为该锁竞争。

### 2.4 稳定显示：每帧不是重新导入，但仍不是 O(1)

主链：[Scene::tick_scene_state](/E:/Dev/SenTwin/src/scene/Scene.cpp:237) → [VulkanRenderer::draw_frame](/E:/Dev/SenTwin/src/VulkanRenderer.cpp:880) → 上传/资源维护 → `update_chunk_streaming` → Visibility → ModelDrawPass → submit/present。编辑器 Hierarchy 与此并行属于同一主线程帧预算的另一个阶段，不应遗漏。

- Scene：更新 GameObject 世界变换状态，逐 ModelInstance 同步。`ModelInstance::update_world_transforms` 有矩阵/Dirty/Generation 复用，静止不必重算 Bounds，但仍扫描 nodes 找 Dirty roots，并分配 dirty_roots 容器；不能把“零重算”当成“零遍历”。
- SceneRenderData：`extract_render_data` 未 Dirty 直接返回同一缓存，重复调用不等于重复提取。Dirty 时遍历 GameObject，按 ID 线性寻找旧 proxy；旧 proxy 可 move 复用。普通 MeshRenderer 的 Bounds 在重提取时重算。
- 引用：`sync_runtime_resource_references` 按 `resource_binding_version` 复用 Instance 集合，Pending 按 reference_version，Warm 按 GPU topology / texture binding generation。仍构建 owner 集合和 submitted_versions，但不再每帧遍历所有 Mesh/Chunk 重建资源集合。
- Preview：`record_model_previews` 在产生预览目标时登记引用；`pump_model_previews` 与已完成 frame/ticket 处理退休；不是每帧重建所有预览资源引用。
- InFlight：当前 frame fence 等待完成后移除该 frame owner，实际提交前设置 prepared 集合。缓存命中不能跳过 Fence、Timeline、使用记录和退休。
- Demand：[VulkanVisibilitySystem::update](/E:/Dev/SenTwin/src/rhi/vulkan/VulkanVisibilitySystem.cpp:218) 先遍历对象/node/binding/Chunk LOD metadata 建拓扑与几何 key；命中后复用候选成员与几何计算结果，但仍复位 candidates、应用历史和优先级、读取 residency、构建预算需求。优先级/距离未变时可复用其 order。
- Budget：[ChunkResidencyManager::plan_budget](/E:/Dev/SenTwin/src/rhi/vulkan/ChunkResidencyManager.cpp:358) 每次新建 order、stable_sort、decisions 和 hash 索引。上层 Demand order 复用不代表这一层排序也复用。`ChunkBudgetPlan::find` 已是 hash 索引，不应再诊断成线性 find。
- Residency：[GpuMesh::chunk_resident](/E:/Dev/SenTwin/src/rhi/vulkan/GpuMesh.cpp:1312) 推进上传状态并校验当前五类 Range；`validate_chunk_ranges` 使用 PagePool allocation handle 和 Generation 校验。Restore 只对 desired/resident 不一致者调用，不应把已有零 Restore 的静止路径说成一直重新上传。
- Visibility：[make_visibility_cache_key](/E:/Dev/SenTwin/src/rhi/vulkan/VisibilityFrameCacheKey.h:50) 用局部版本代替部分矩阵/材质深哈希，但仍遍历 nodes、bindings、chunks 和五种 Range；Scene/Game 各自计算。`build_visible_draw_list` 命中复用 DrawList，仍调用 Hi-Z `begin_frame`，没有把历史冻结。
- Draw：[VulkanModelDrawPass::execute](/E:/Dev/SenTwin/src/rhi/vulkan/VulkanModelDrawPass.cpp:1011) 按 draw_layout_signature + texture binding generation 缓存批次；Transform 未变可复用实例 CPU 数据。命中仍检查 draw_to_batch、touch Descriptor、重置每帧提交字段并遍历可见 Draw，继续生成/提交当前帧 Vulkan 命令。
- IndexedFallback 收集/提交分离仍存在：IndexedCollection 不发不必要绑定，真正 IndexedSubmission 恢复完整状态，并有局部 Vertex/Index page binding 状态；Meshlet/Direct/Legacy 保留各自实际 Draw 所需绑定。不能为减少计数一并删掉。
- Hierarchy：[draw_hierarchy](/E:/Dev/SenTwin/src/editor/EditorLayer.cpp:4878) 每帧调用 filter、校验展开身份、构造 rows、遍历根并递归当前展开层；之后 `ImGuiListClipper` 只绘制屏幕行。无搜索时 filter 早退，但开启搜索会重新匹配对象和模型源节点。模型默认折叠减少成本，不代表 rows 有跨帧缓存。

### 2.5 相机变化与单对象变化

| 变化 | 当前应该/实际推进的链 | 当前局部性限制 |
| --- | --- | --- |
| Scene 编辑相机 | Renderer 的 view/projection/viewport → Demand geometry miss、Visibility camera miss → LOD/Frustum/Hi-Z、DrawList | 不要求对象 World/Bounds 或资源引用成员变化；但 key 遍历仍执行，几何缓存失效会重评整个相关工作集 |
| Game Camera 对象 | Scene Camera Generation/RenderData → Game 视图更新 | 通知入口影响范围不同，不能保证每种相机修改都只改相机数据 |
| 单个对象/父 Transform | 世界变换状态 → ModelInstance Dirty 子树 → Bounds → `last_updated_nodes` → proxy 动态字段和 Chunk world bounds | `notify_game_object_changed` 仍同步所有 ModelInstance 并标记整个提取缓存 Dirty；不是所有入口都已局部化 |
| Runtime Transform | `set_runtime_game_object_transform` → `sync_model_instances_in_subtree` → 原有提取缓存局部 patch | 已存在局部路径；patch 查对应 proxy/mesh 列表仍线性，不需另建平行系统 |
| Reparent | 已校验层级操作 → `notify_game_object_reparented` 同步受影响子树，再使提取 Dirty | 不同于普通 changed 入口；不能把所有 Reparent 说成全 ModelInstance 重算 |
| 材质/资源/Active/删除 | 对应资源绑定/拓扑/材质/状态 Generation，pending 身份验证，Draw 缓存失效，延迟退休 | 必须保留旧 GPU 使用期；不能只依据相机或 Scene 总 Generation 统一失效 |

证据：[ModelInstance.cpp](/E:/Dev/SenTwin/src/scene/ModelInstance.cpp:272)、[RenderProxy.cpp](/E:/Dev/SenTwin/src/scene/RenderProxy.cpp:142)、[Scene.cpp](/E:/Dev/SenTwin/src/scene/Scene.cpp:1547)。`update_model_render_proxy` 实例/引用/节点数改变重提取；否则 source_update_generation 相同时早退，变化时只更新 last_updated_nodes。不得为统一优化重复建立一套 Bounds 缓存。

## 3. 上传与生命周期边界

- [StagingBufferPool::acquire](/E:/Dev/SenTwin/src/rhi/vulkan/StagingBufferPool.cpp:109)：按 size class 找最小可复用空闲 allocation，不足时回收空闲旧 allocation 或新分配。是映射 buffer 池，不是已经实现了 Unity 式单一 ring buffer。
- [GpuUploadQueue::enqueue](/E:/Dev/SenTwin/src/rhi/vulkan/GpuUploadQueue.cpp:231)：保存带所有权 payload/ticket，不等于立刻 GPU 完成。
- [process_frame](/E:/Dev/SenTwin/src/rhi/vulkan/GpuUploadQueue.cpp:455)：按 frame 字节预算、空闲 BatchSlot 获取 staging，切片 memcpy 并记录 copy/barrier/提交；没有空闲 slot 时返回，不在这里主动等全部上传。字节预算不能保证上游重打包 CPU 时间受控，也不能冒称所有环节都有毫秒时间片。
- [retire_completed](/E:/Dev/SenTwin/src/rhi/vulkan/GpuUploadQueue.cpp:392)：查询 Timeline/Fence，全部 slice 完成后才清 payload/keep_alive、释放 staging。正常空闲维护和真正 drain/shutdown 要分开计时。
- GPU cache 的旧版本退休还有 completed_epoch/use_count 限制；Renderer 在实际 fence 完成后推进 frame 使用释放。优化查找/缓存不能替代这些条件。

## 4. 已确认的重复准备与待测假设

下表按定位价值列出，不代表当前 sx1 实测耗时顺序。

| 项目 | 已确认代码事实 | 下一次必须测量 / 最小候选方向（尚未实施） |
| --- | --- | --- |
| Container 热加载 | 快照命中仍 JSON 索引解析、payload 分配复制、全 Mesh 解包 | 文件 I/O、索引、CRC、复制、解包各耗时与峰值内存；优先接通现有 decoded cache/不可变结果复用 |
| 导入后读回 | stage_model_container 再完整 read+unpack；后续实例化再次走加载链 | pack/write/verify/load 分开，确认重复验证收益边界；不直接删安全验证 |
| DependenciesOnly | importer 仍转换 Mesh，提交才跳过写几何 | 仅纹理修改时 Assimp/几何优化耗时；先明确已有事务可否复用几何 |
| 主线程 commit | 每个 mesh_ref 对 meshes 做 find_if，最坏 O(M²)；GPU Miss factory 在 cache mutex 内执行 enqueue_upload 重打包 | AssetCommit 长帧、比较次数、build_vertices/Chunk 打包/分配、锁持有；可先消除线性查找，不动 LOD 决策 |
| 内容身份 | 快照读入之后 `artifact_key` 身份 Miss 另做文件哈希 | 读字节、OS 缓存影响、hash 毫秒；确认已有可信内容身份能否复用 |
| Demand 命中 | Key 仍遍历节点、Bounds、Chunk LOD；候选仍复位并应用历史 | Sources/Key、Candidate、Priority、History/Sort 各阶段；只复用不变描述，历史仍推进 |
| Budget | 每帧构造需求/决定/hash 表并 stable_sort | BudgetSort、分配数、真正状态变化数；安全保护/冷却期/初始覆盖必须参与失效 |
| Residency | Demand、Visibility Miss、Draw 等路径可能对同资源再次验证 Range | 按调用阶段统计实际检查数、PagePool 锁/查找与 Generation；无可靠失效通知不得跨帧信任旧有效结果 |
| Visibility Key | 局部版本已用，但每视口仍走整套 Chunk/Range 哈希 | Key 节点/绑定/Chunk 次数、两视口重复比例；候选版本与 Range 状态版本分层，Hi-Z 不冻结 |
| Transform/Proxy | 零重算仍扫描节点；通用通知同步全部实例，局部 runtime/reparent 路径已存在 | visit/recompute 分开、普通单对象修改 vs runtime 分开；不要重复创建缓存 |
| Draw 命中 | batch hit 仍遍历可见 Draw、触碰批次和 Descriptor、当前帧记录命令 | LayoutCheck、CachedBatchTouch、VisibleChunkVisit、材质查询、实际 Draw/绑定；确认必要提交与重复准备的比例 |
| Hierarchy | clipper 前 rows 每帧重建，搜索时重新过滤 | 折叠/展开/搜索、总行/绘制行、rows 构造/过滤/绘制分别计时；先复用已有成员/展开/查询失效信息 |
| 维护/锁 | CPU cache 持锁可能读盘，GPU factory 持锁做 CPU 准备；清理统计可能遍历缓存 | 线程实际竞争、持锁与等待区分；不得看到 mutex 就宣称主要原因是锁 |

统计盲区：package Reader 的 metadata 独立 ifstream 没有并入其 file_metrics；不能只用现有 file_open_count/merged_payload_read_count 宣称真实所有 I/O 已统计完整。

## 5. 公开设计原则映射（不是能力等价声明）

| 参考 | 公开原则 | SenTwin 对应与缺口 |
| --- | --- | --- |
| Unity Asset Database | 按文件变化、内容 hash、导入设置/版本和依赖决定重新导入 | 复用 ModelSourceMeta、PersistentArtifactRegistry、ProjectAssetEventQueue、现有事务；已有 Unchanged/DependenciesOnly，但后者并未省掉几何计算 |
| Unity Async Upload Pipeline | 可适用资源将 header 与二进制数据分开，借复用 buffer、多线程和跨帧上传控制工作量；不是所有资源都自动使用异步路径 | 已有容器索引、Range、StagingPool、上传 ticket 和字节预算；缺口是整文件/全解包及主线程 GPU 打包，不能仅把上传分帧就宣称端到端异步 |
| UE Cached Mesh Draw Commands | 稳定 Draw 状态预构建；逐帧选择合适命令；依赖改变时失效，动态数据与稳定绑定分离；引用资源仍需正确生命周期 | 复用现有 RenderProxy、DrawBatchLayoutCache、实例数据和绑定状态；当前缓存主要是布局/批次，不是完整可复用的 Vulkan 命令缓冲。不要缓存过期 Buffer/Descriptor 或跳过实际帧使用登记 |

官方来源（仅概括原则，不复制实现；Unity 上传文档描述的是适用资源的加载管线，不是 FBX 首次导入速度保证）：

- [Unity 6.0：刷新资源数据库](https://docs.unity3d.com/cn/6000.0/Manual/AssetDatabaseRefreshing.html)
- [Unity 2022.2：Loading texture and mesh data](https://docs.unity3d.com/2022.2/Documentation/Manual/LoadingTextureandMeshData.html)
- [Epic：Mesh Drawing Pipeline / Cached Mesh Draw Commands](https://dev.epicgames.com/documentation/en-us/unreal-engine/mesh-drawing-pipeline-in-unreal-engine)

## 6. 下一轮实施前的测量约定

1. 分开记录：首次导入、已有 Artifact 进程冷加载、同进程二次实例化/Undo 恢复、稳定静止、仅移动相机、单对象和父对象变化。进程冷不等于 OS 磁盘缓存冷；不能擅自清用户缓存。
2. 端到端节点统一为：请求 → 导入完成 → Artifact 可读 → CPU Ready → 主线程 commit 完成 → 必要 Chunk 上传完成 → 初始完整轮廓可见 → 稳定查看。不要只比较 GPU 利用率或单个子阶段。
3. 每段记录 wall time、主线程 CPU、自有/等待时间、次数、字节/峰值内存；完整帧列 P50/P95/Max、FPS 和样本数。父/子计时扣除，剩余时间保留 Unknown。
4. Scene/Game 双视口与仅 Scene 分开；Debug+Validation 用于正确性，Release 无 Validation 用于性能。记录硬件、sx1 Artifact identity、导入设置、窗口/视口、相机、驻留状态。
5. 先按实测选择上表一个最小改动；不新建资源系统，不同时改导入器、Visibility、LOD 和绘制。已有引用缓存、IndexedFallback 绑定分离、Hi-Z 历史和退休条件作为回归约束。
6. 删除/Undo、Reimport、项目切换或资产替换需要测试副本及相应用户许可；本次未执行这些操作。现有自动化/历史验收不代表当前 sx1 已重新真实验证。

本次交付为实施依据，不宣称 sx1 已提速、已流畅，或上述待测方向已实现。

# 导入缓存、依赖失效与 Reimport（2026-10-21）

## 范围及公开设计原则

参考 [Unity 静态/动态依赖说明](https://docs.unity3d.com/Manual/AssetDatabaseRefreshing.html)：
把导入器身份、版本、目标与导入中发现的文件依赖分别纳入失效判断。
参考 [UE Derived Data Cache](https://dev.epicgames.com/documentation/en-us/unreal-engine/using-derived-data-cache-in-unreal-engine)：
派生结果可由源数据重建，缓存缺失则重新生成。本轮映射到现有 Model Meta、
PersistentArtifactRegistry、内容 Hash 和 ModelImportTransaction；不新增 DDC 服务、
全局内容寻址系统或第二套资源缓存。以下规则是 SenTwin 实现，不声称具备 Unity/UE 的全部能力。

## 输入、派生结果及复用边界

| 派生结果 | 必须相同的有效输入 | 当前复用粒度 |
|---|---|---|
| Model 节点、Mesh、Chunk、Bounds、LOD、Meshlet | 源内容、几何依赖、材质库成员/分组、设置、导入器/格式、目标 | 完整 Model 容器或完整重建；没有逐 Mesh 增量 Reimport |
| 材质、纹理身份与绑定 | 源中的材质定义、外部材质库、纹理引用、设置及相同版本/目标 | 材质库变化保守全量重建，不能假定只改参数 |
| 纹理像素、Mip | 纹理内容、用途/色彩空间/采样相关设置及相同版本/目标 | 仅外部纹理内容变化时保留 Model/Mesh，重发依赖产物 |
| 无变化导入 | 源/设置/已记录依赖 Hash、导入器、格式、平台、有效 Registry、所有产物完整性 | 不调用 Assimp、不转换、不写入、不发布 |

本地 UUID 是引用身份，不是内容 Hash。Meta 保留现有 UUID 映射，输出路径和名称也属于
项目来源信息；不能据内容相同就无条件跨项目共用身份。现有 FNV-1a 内容 Hash 是
非密码学缓存指纹，不宣称数学唯一或恶意碰撞安全。涉及输出布局的导入器/第三方库变化
仍须维护 `kAssimpMeshImporterVersion`，没有自动识别任意第三方库二进制差异。

目标标记由 `model_import_target_platform()` 给出当前 OS/架构/raw-v1；这是当前原始
几何/RGBA 管线的保守宿主目标，不是新的跨目标 Cook API。未来加入平台纹理压缩、
编译器/图形 API 特定数据时，必须把相关实际目标及设置纳入键，不能沿用 raw-v1。

## 本轮修改

1. `ModelSourceMeta.h/.cpp`：Meta 升至 3，读写 `target_platform`。版本 1/2 仍能读取以
   保留身份，但不能命中新键；下一次真实导入成功后才写入新 Meta。未自动批量迁移用户项目。
2. `evaluate_model_reimport`：版本、目标、源码与设置先比较；命中候选必须检查产物 UUID、
   类型、格式及 Payload，而非只读 Artifact 头部。容器经过既有 Reader 的 Range/CRC 校验、
   Model 解包和 Mesh 解包/索引/语义校验；旧独立产物复用 `ModelArtifactVerifier`。
3. 显式 Reimport 检查先使既有文件快照缓存失效，因此同大小且保持 mtime 的损坏也不能
   用旧内存快照伪装命中。这会保守地失效相关读取快照；不释放 GPU 资源、不绕过退休。
4. `ModelImportJob::run`：成功复用前检查现有 Registry 的 UUID、来源、类型、格式、路径及
   Valid 状态。缺项/不兼容转全量导入；损坏 Registry 不冒充成功，事务失败仍回滚。
5. 取消发生在 Hash/校验期间时，完成该不可抢占检查后返回 Canceled，不能返回成功缓存命中。
   没有承诺 Assimp、完整文件 Hash 或解包过程能立即取消。
6. 外部材质库变化改为全量导入。MTL 的变化可能改变材质成员与 Assimp 的 Mesh 分组，
   仅更新依赖产物不能可靠保留旧几何引用。只有已跟踪的 Texture 内容变化走 DependenciesOnly。
7. `ModelContainerIndexWriter::write(package)` 改为只读引用，去掉写入前对整个 Package 的
   值复制（含拥有的 Payload 与索引）。原有 Range/Checksum/写入检查不变。
8. `file_hash_impl` 在读取失败时拒绝部分内容 Hash，不将读取错误当作完整输入。

## 没有伪装成增量实现的限制

- DependenciesOnly 是**发布范围缩小**：当前 `ModelImportService`/`ImportConverter`
  仍执行完整 Assimp 与转换，仍会处理其他材质/纹理。不能称为“只重算变化的纹理”。
  这是现有导入接口尚未拆阶段，不是纹理格式本身绝对不允许增量。
- Model 容器整体打包，尚无逐 Mesh/Chunk 事务替换；源内容、设置、几何依赖变化仍完整重建。
- 首次打包先验证源 Model/Mesh，打包后和写入前再次校验 Package；事务读取刚写入的
  Artifact，再完整解包 Mesh 进行索引及语义验证。无变化 Reimport 也会读取并验证现有内容。
  这些重复遍历确有成本，但没有可靠的更细粒度验证凭证前，本轮不删除这些检查。
- Reader 已用共享只读 Payload 避免读取后再复制整个切片，并在同一已验证快照内复用 CRC。
  此为已有能力；本轮只去掉 Writer 的额外值复制，不冒领 Reader 既有优化收益。
- 依赖发现继续使用既有收集规则（glTF URI、OBJ 材质库、成功解析的外部纹理），
  尚不是完整、原子的文件系统输入快照。未解析/缺失引用后来出现、新发现依赖、导入期间
  文件变化等仍需进一步补齐精确读取依赖记录；本轮不宣称解决所有动态依赖场景。
- UUID 映射复用既有列表位置；本轮验证兼容重导入/修复时稳定，不声称拓扑/材质重排后
  任意子资源都具有语义稳定映射。没有改 Scene、GPU/在途资源或退休规则。

## 实测：首次导入与无变化 Reimport

Release，Ryzen 7 5800H，独立 sx1 源副本，同进程、相同默认设置；无 Editor、无并行编译。
`SenTwinModelArtifactTests --measure-reimport <sx1>` 每次创建独立临时项目，首次导入成功后
对项目内副本执行 Reimport，完成后清理该次临时测试数据。不是 UI/首显测试。
源 SHA256：`11185F840522FDD0DCC3AC5E799AC7FA180DF9CF6FA9DC26BE8C7C6927E131BA`。

| 最终实现采样（各 1 次，非 P50/P95） | 首次导入 | 无变化 Reimport |
|---|---:|---:|
| 墙钟 | 66.674 s | 18.680 s |
| 导入服务 | 17.151 s | 0 |
| 事务写后校验 | 17.878 s | 0（未执行事务） |
| 写出 Artifact 数 | 2124 | 0 |
| 跳过转换 | 否 | 是 |

Reimport 的 18.680 s **包含缓存完整性校验**；日志 VerifyMs=0 只指事务写后校验没有执行，
不能理解成未校验缓存。其余首次时间包含打包、写入、发布、依赖/源 Hash 等。
原始日志 `build/import-cache-sx1-release-final.log`。
采样时 Release 程序 SHA256：
`F631D658800CD169A10B180FC31C93D0068D726818E26A716741C09329E81D51`。
后续只补充了失败回滚测试代码，未改变测量路径。
初步采样（最终 MTL 保守分支调整前，sx1 无变化路径相同）为 68.736/18.665 s，
日志 `build/import-cache-sx1-release-measurement.log`；不混合两组作为统计分位数。

这不是“本轮前后加速 72%”：跳过未变化转换本来就存在，而本轮**增加了命中安全校验**，
相对原有头部检查会增加命中成本。Writer 去复制没有做独立 A/B，不给虚构毫秒收益。
上述只是当前首次导入与安全 Reimport 的实测比较，不能推广为编辑器启动/模型首显收益。

## 回归与构建

新增/强化测试覆盖：无变化零写出；设置；导入器版本；目标平台；格式版本；旧 Meta；
同大小/mtime 损坏；修复后 UUID 稳定；取消；MTL 保守重建；真实纹理内容变化保留几何；
Registry 损坏禁止命中；事务失败保留上一份 Model/Meta。保留已有范围、索引、CRC、
重导入、孤立资源清理及事务回滚回归。

Debug `SenTwinEditor`、`SenTwinModelArtifactTests`、`SenTwinAssetImportTests` 构建成功，
日志 `build/import-cache-debug-build.log`。Debug 相关 CTest 2/2 通过（8.79 s），
日志 `build/import-cache-debug-ctest.log`。Release 测量程序构建成功；补充失败回滚测试后，
Release ModelArtifact CTest 1/1 通过（1.68 s），日志 `build/import-cache-release-ctest.log`。
本轮源文件 `git diff --check` 通过。

真实 UI 的 Reimport/显示未验证，GPU Validation 未执行；
本轮不修改 GPU 路径，也不以命令行导入成功代替真实画面验收。

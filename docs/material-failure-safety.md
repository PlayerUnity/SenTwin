# SenTwin 材质 Missing 与失败安全

2026-11-14接续：修复新建/移动材质在进入持久化索引前损坏，Refresh/后台核对将ParseFailed误当删除的问题。
原Registry复用已验证live身份/不可变worker副本，保留最后有效值，真实删除与无效新文件不造身份；见[回归记录](integration-acceptance-inspector-20261114.md)。

日期：2026-10-31。本批接续 [材质绑定工作流](material-binding-workflow.md)，不改变材质格式、纹理驻留算法或模型加载调度。

## 状态契约

`assets/MaterialResourceStatus.h` 提供同一组状态名称。AssetManager 发布只读的 CPU/source 解析状态；
保存错误仍由原 MaterialAssetEditCoordinator/Project owner 持有，不建立第二个资源数据库。

| 状态 | 含义与处理 |
| --- | --- |
| 未绑定 / Unbound | 没有用户 MaterialRef；使用普通默认材质。Model 空对象覆盖表示继承，另显示实际继承来源状态。 |
| Loading | 已知 UUID 的 CPU 值尚未加载，或纹理预览/上传仍在进行。不是 Missing，也不是保存失败。 |
| Resolved | 当前 source/CPU 值解析成功。不保证所有 GPU 纹理已经驻留；纹理槽另显示异步状态。 |
| Material Missing | UUID 对应资源不可用；保留原引用，使用内部紫红色安全材质。 |
| Texture Missing | 材质存在，某纹理语义引用不可用；保留纹理 UUID，使用对应语义默认值。 |
| 解析失败 / Parse Failed | 文件损坏、身份/格式解析失败。已知身份保留最后有效显示值，并提供错误；没有最后有效值时安全回退。 |
| 保存失败 / Save Failed | 作者草稿未成功持久化；保留内容、错误和 Save Material 重试，不进入 Scene Undo。可与 source 解析错误同时存在。 |
| 材质外部修改冲突 / External Material Conflict | 检测到磁盘源版本改变，禁止继续用草稿覆盖。合法磁盘内容用于显示；保留冻结草稿，或在 Inspector 明确确认重载并放弃这一份草稿和旧历史。 |

普通 Mesh、Model 槽位和 Project Asset Inspector 均显示相关状态、身份及原因。
Model 继承模型资产级 remap 时显示有效目标 UUID，而不是把“对象未覆盖”误当作源材质不存在。
缺少预览时仍能看到草稿 UUID、待保存和保存错误；没有有效当前请求时不发编辑意图、不解引用空预览。
材质/纹理 Picker、替换和清除继续使用原协调路径。

## 身份、回退和恢复

- 资源删除不改 MaterialRef/TextureRef；不通过同名路径猜测新身份。移动/改名仍按原 UUID 解析。
- `material:missing` 仅为内部保留的回退标识，不注册 authored 资产、不写回用户绑定。
  普通默认材质保持原白色；Missing 材质为 opaque、非顶点着色的紫红色。原方向光/材质 BRDF 不变。
- 纹理默认值沿用 DefaultTextureAssets：BaseColor 白、Normal **Linear (128,128,255)** 平坦法线、
  Metallic/Roughness/AO 数据白、Emissive 黑。不是所有槽位都套普通白色纹理。
- Mesh、对象 Model 覆盖和导入级缺失 remap 都使用同一 Missing 外观，不偷偷退回另一份自定义或源材质。
- 真实文件损坏不会触发“保存默认材质”。已知 `.mat` 的增量更新失败保留原 Registry 身份和最后有效 CPU 值；
  显式 Refresh 也不把这个已知解析失败简单归为删除。未知损坏文件只有路径和解析错误，不制造 UUID。
- Repair/Reimport/重新出现 → 原 Registry/依赖失效 → 同 UUID 缓存发布 → 受影响引用者更新。
  不重导入模型、不因改材质刷新全部模型资源。旧 UUID 的迟到内容通知不能覆盖已替换的新绑定。
- `material_asset` 缺失查询不再调用全项目扫描；失败读取等待明确资源事件/Refresh 后重试。
  VulkanTextureSystem 的无效 header 也等待原 invalidate 清除失败记录，不每个 draw 重试读文件。

## 保存与关闭策略

原 Serializer 继续 UTF-8、同目录临时文件、校验和原子发布。失败保留旧有效文件和失败草稿。
提交重读源文件及 UUID；损坏/被另一身份占据的文件不被隐式覆盖。外部已经损坏的源文件不等于磁盘还有自动备份：
本批只保证应用不会用错误值进一步覆盖它，保留的是最后验证过的内存显示值/作者草稿。

- 连续调节只有预览，结束编辑才提交；无变化不保存；保存失败只在显式重试时再写盘。
  非有限/非法字段在进入共享预览之前复用原材质校验拒绝，不把 NaN 发布给渲染。
- 重试不是历史操作，只保存协调器仍持有的最新确认值。撤销回最后成功版本在核对磁盘后不写文件。
  Windows 原子替换若报告部分失败，会尝试把同目录的原文件恢复到空路径；如路径已被占用或无法恢复，保留原字节并报告恢复路径，不覆盖占用者。
- 切换资产、隐藏面板：取消尚未结束字段；已失败的提交按 UUID 留在当前 Project 的原草稿协调器。
  返回该资产显示草稿和重试入口。提交/改名时重查 UUID 的当前路径，不在旧路径偷偷重建文件。
- 正常关闭 Editor/Project：先取消未结束字段；仍有失败草稿则阻止关闭，显示 **Review Material / Discard Material Changes / Cancel**。
  Review 返回待保存材质；用户修复权限/源文件后用原 Save Material 重试，再次关闭。
  Discard 是明确放弃，恢复当前有效磁盘值（不可读时恢复首次已提交基线），不复活已删除资源。
- 绕过正常确认的强制 teardown/context 切换：对仍有的草稿尝试保存到
  `Library/MaterialRecovery/<session>/Material N.mat`，使用原 Serializer 和**原 UUID**，不写 Assets/Registry，
  不生成隐式资产。Console 给出准确位置；恢复副本不会自动覆盖源文件。
  请在清理 Library 前备份/检查这些文件，按 UUID 对照源材质后显式恢复；不要把同 UUID 恢复副本直接当第二个资产导入。
- 若进程被杀、断电或恢复目录也不可写，不能保证草稿落盘。普通关闭仍要求 review/discard；
  强制路径的恢复失败明确输出错误，不宣称已保存。恢复文件保留材质值，不保存失败改名操作的旧文件路径或完整 UI 会话。
- 项目关闭后取消/迟到意图先拒绝；不再访问关闭后的 AssetManager。普通取消也重验 Project 所属关系及 Registry 身份，
  不向已经删除/失效的资产重新发布 Before。

## 通知、日志和 GPU 生命周期

source 解析错误按 UUID+原因发生变化时给 Console 一条摘要，细节进 Trace；已知材质的重复失败事件不重复给 Console 第二条告警。
没有全局关闭 warning 或按绘制帧自动重试保存。纹理失败仍使用原语义默认值、已有失败状态和 invalidate 恢复入口。

本批不修改 TextureResidencyManager、GPU 资源所有权、Fence/在途引用与延迟退休；
不新增 GPU 同步读回、DeviceWaitIdle 或 Shader/Pipeline 方案。资源内容发布只更新原缓存/派生代际，
不增加 Scene Undo/作者 Revision；只有绑定命令继续推进原 Scene Revision。

## 实际文件范围

- AssetManager、MaterialAsset（内部回退）、新 MaterialResourceStatus、原 AssetRegistryEntry 的保留标识。
- Scene、ModelInstance、AssetLoadJob 的 Missing 值路径；不改网格上传/Chunk/LOD/加载调度。
- 原 InspectorResourceController、MeshRenderer/Model Drawer、AssetInspectorPanel/Frame、EditorI18n。
- 原 MaterialAssetEditCoordinator、MaterialAssetCreationService（只复用 Serializer 保存恢复副本）、
  EditorProjectPanel；EditorLayer 只接状态与关闭门禁/对话框结果。
- 原 Material/Texture Preview Provider 的失败分类；VulkanTextureSystem 只增加无效 header 请求锁存。
- CMake 的材质文件回归目标补 Coordinator；相关测试及本文/架构/进度文档。

## 验证状态

Windows x64 / Debug：最终相关 CTest **22/22 通过，11.60 秒，0 跳过/NotRun**。
SenTwinEditor Debug 构建成功，随构建执行的托管增量构建成功；Native/Managed ABI 与脚本 API 未改。

新增自动回归使用真实临时 `.mat/.texture` 文件，覆盖删除、移动、
损坏、重复失败、修复、依赖重新出现、紫红回退、法线默认值、快速替换、Scene Revision 隔离，
以及真实只读文件保存失败、失败草稿切换/取消/重试/放弃、原 UUID 的恢复文件往返和缺失预览的草稿身份显示。
原预览服务关闭/过期上传拒绝、纹理驻留失效和 GPU 延迟退休回归继续运行。

冷启动的已发布索引指向不存在文件也验证为 Material Missing，而不是 Parse Failed。
重复损坏事件及 Refresh 的 Console 消息队列断言：同一 UUID/原因只有一条解析失败摘要。
真实只读保存失败及 Library 恢复副本采用原 Serializer，不以假的 save 回调代替文件回归。

Vulkan：真实纹理上传/采样描述符及材质 indexed 离屏绘制夹具均 Validation errors=0；材质红/绿像素各 506。
每个夹具仍有两条既有 Steam implicit layer JSON 缺失的 loader/environment 消息，不是本轮新增 Validation 错误。

回归中确认并修正了一条旧测试的时序误判：异步 CPU Mesh 已在 Reimport/invalidate 前完成发布时，
返回的共享只读值可以继续持有；应要求失效后的缓存为空、新读取取得新版本，而不是一概要求旧 future 为空。
诊断复现为 `operation=2, published_before_invalidation=1, entries_after=0`。
测试现在确定性覆盖合法完成分支，保留其余在途 invalidate/clear/delete 及旧请求 Scope/Generation 拒绝检查；
模型缓存/加载生产代码未因此改动。修正后该目标连续三次通过，之后完整 22 项也通过。

证据日志：`build/sentwin/material-safety-ctest.log`、`material-safety-verified-build.log`、
`material-safety-preview-validation-build.log`、`material-safety-preview-build.log`。

未执行：真实窗口中的关闭确认/Review/跨 Project 操作、工业模型全部材质画面、独立 Player 包运行；
不把这些列作手动验收通过。Release 性能未测。

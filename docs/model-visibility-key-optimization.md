# Visibility Key 重复工作优化

## 2026-10-15收尾进展

最终Editor Debug构建、相关12项CTest及真实sx1检查已补做。稳定Key约8.7ms，
材料签名每帧复用2、重建0；旧诊断约74.7ms。Scene内容已变化，历史对照存在条件
差异，不把5A/5B组合收益全部归因于B。下文为前次待验收记录，最新实测及未验证项
以[第五步收尾](model-step-five-acceptance.md)为准。

## 基线与当前状态

第5步A的优化后Editor最终链接、GPU与性能A/B尚未完成。本轮不把它当作已验证基线。
当前进程仍是第5步A加入细分诊断、尚未启用A/B优化的Editor，日志
`D:/pro/Demo/Logs/SenTwinEditor-20261014-233328.log`。
23:51:39静止双视口16帧：Key P50/P95/Max=74.712/77.279/77.279ms，
Visibility总计75.011/77.765/77.765ms，完整帧330.649/339.438/339.438ms。
这是实际后台Trace；桌面锁屏，当前画面未经截图验证，不当作真实UI验收或等条件A/B。

## 实际重复工作

旧Key每个Chunk查询同一ModelInstance材质，反复复制6个AssetHandle及6份UV数据，
逐字段哈希纹理UUID、UV矩阵、颜色、透明和双面状态。双视口重复此工作。
ModelInstance材料表在create完成后没有可变访问接口；只有创建与clone复制该表。
已有独立resource_binding_version对创建/clone/显式资源成员变化提供失效标记。

本轮只将这套材料表的Key签名按绑定版本复用：签名保存在ModelInstance中，只有
两个数值字段；没有新缓存服务、任务队列、GPU资源所有权或组件裸指针。
生成签名时按材料UUID排序，完整保留原材料、纹理与UV属性；静止命中不再排序、
复制或遍历材料表。材质替换创建新实例后得到新的绑定身份和材料签名。

## 失效边界

- 候选成员：Key不再使用Scene总Generation，使用Scene提取生命周期身份、
  Primitive局部mesh_renderer_generation、对象ID、节点/范围结构、绑定版本。
- Scene/Project切换：Scene实例有独立数值extraction_scope；clear更新该身份。
  字段仅在运行时提取数据中存在，不修改Scene/Prefab文件格式。
- Transform/Bounds：仍逐节点读取已有版本；没有版本的节点保留矩阵与Bounds值校验。
  Primitive仍读取实际矩阵、Bounds、Active、资源身份和材料状态。
- 相机/视口：VP矩阵和像素尺寸仍每次检查，不失效不变材料表签名。
- GPU资源替换：GpuMesh拥有数值resource_identity，创建及destroy/reupload时变化，
  防止同UUID、同局部Range Generation的新资源错误命中旧绘制列表。
- Residency/Range：没有完整覆盖全部变化的聚合版本，仍逐Chunk读取状态和Range，
  没有将有效性检查冻结。Range的page、buffer、offset、size和Generation都进入Key。
- Hi-Z：原begin_frame、Compute和深度历史推进未改；history有效状态仍进入Key。
  LOD controller Generation仍保留。没有改变Frustum、LOD、Meshlet或Hi-Z判定。

已有Visibility缓存本身的资源引用行为不变；新增签名和生命周期字段只保存数值。
`VisibilityFrameCacheKey.h`抽出原Key构建，以便直接测试生产函数，没有另建可见性系统。
旧Trace的Scene Miss类别现在表示候选成员/提取作用域变化，不再表示Scene总Generation。

## Trace与测试

沿用VisibilityKey、FRAME_VISIBILITY_TOTAL和VisibilityKeyChunkVisit，以及原Miss分类。
新增VisibilityMaterialReuse、VisibilityMaterialRebuild、VisibilityMaterialVisit，
均进入现有5秒Trace报告，不在Console逐帧输出。诊断关闭时不构造报告。

ModelInstanceTests直接覆盖生产Key：静止材料复用、相机、Resize、Hi-Z有效状态、
Transform/Bounds、Active、删除、Undo替换、Scene身份、Range替换与驻留完成。
另覆盖材料替换不污染旧实例、显式绑定失效、GpuMesh重建身份不复用。
原Hi-Z、Meshlet、资源引用和驻留测试保留。

当前已完成优化代码、测试目标Debug构建及Editor的ClCompile编译检查；ClCompile
只编译对象文件，不是最终Editor链接或完整Debug构建。当前运行的旧Editor仍占用
可执行文件，未强制关闭。最终相关CTest为10/10通过（0.82秒）：ModelInstance、
FrameDiagnostics、GpuMeshResidency、MeshletVisibility、HiZOcclusionController、
ModelRuntimeResourceReference、ChunkPriorityCalculator、ChunkDemandSet、GpuPageAllocator、
VulkanBufferPagePool。最终Editor ClCompile成功；未执行最终链接。
未提供提取作用域的手工/旧快照不复用最终可见列表，避免无作用域数据串用旧结果。

## 尚未验证与收益结论

优化后Key/Visibility P50/P95/Max、Draw数、完整帧、References及Demand均未实测，
没有收益数字。第5步A与B同时处于未完成GPU验收状态，后续不能将组合收益全部归因B。
近距离查看、遮挡恢复、Reimport/替换、删除/Undo、Scene/Project切换和Shutdown的
真实GPU/UI检查尚未完成，不能用上述单测代替。

需用户解锁并关闭当前Editor，完成最终Debug链接后再继续真实sx1对照。
本轮没有优化Chunk状态扫描、材质解析/绘制算法、预算、Transform/Bounds算法或导入。

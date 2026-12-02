# Model / MeshRenderer Drawer 提取

2026-10-22。本批为 Inspector 逐组件迁移，不是新模型加载系统，也不是整个 Inspector 拆分完成。

## 边界与语义

`InspectorPanel → ModelComponentDrawer / MeshRendererComponentDrawer → 值操作 → InspectorResourceController → 原引用命令 → 原宿主 resolver → Scene / AssetManager 生命周期`。

- Drawer 只读当次值快照，返回 Select/Clear/Drop 或已有内联材质值编辑。无组件、ModelInstance、GPU、任务或 Scene 所有权；ImGui payload 在返回前复制成自有字节，不保留 ImGui 地址。
- Panel 持有 model_picker_/material_picker_，原两个宿主访问器删除。窗口、组件 Header、按钮/popup ID、顺序、Missing warning ID scope、默认材质禁用、资源路径和原控件参数不变。
- 无状态 InspectorResourceController 按稳定 GameObjectId、引用种类和 EditorCommandScope 读取及提交；借用原 CommandStack/唯一 EditSession，先收尾编辑，再重读权威 Before，调用 SetModelReferenceCommand / SetMeshReferenceCommand / SetMaterialReferenceCommand。没有新历史或事务副本。
- 替换 Model 是修改引用，不是创建另一个 GameObject；GameObjectId、Name、Parent、Active、Transform 不由 Drawer/协调器改变。源 ModelNode 仍在 Panel 的只读分流中，不能升格成 owner 编辑权限。
- 旧 Model 绘制中源节点详情已被前置只读分流覆盖，不保留第二份不可达实现。

Model/Mesh/Material 绑定均复用既有命令。**原 MeshRenderer 没有 Mesh Picker/拖放 UI，本批不新增此能力**；其 MeshRef 展示和缺失状态迁出，协调器可复用现有 MeshRef 命令，保留原路由的 mesh_binding_ui_supported 限制。

原 MeshRenderer 的 Base Color/Roughness/Metallic/Texture Slot 内联编辑也迁出。它原本直接修改组件 Material 和已加载 MaterialAsset，没有完整属性事务/自动保存；本批保留该语义，由协调器校验当前材质 UUID/可编辑状态后应用，没有将其伪装成新命令化材质编辑。

## 资源选择与失效

- Picker 仅打开时从当前 Registry 建立值列表；模型用 Artifact Registry，材质用 Asset Registry，不在每帧扫描磁盘或加载模型。
- Picker 确认按 UUID 重新查当前条目和当前源路径；读取 Meta/材质文件时核对预期 UUID，避免旧路径或被替换文件绑定到另一资源。移动/改名不按同名文件猜测身份。
- Project 模型载荷沿用 read_model_asset_drag 的 Project/Scene Generation 校验，借用 Project 当前 generation 值，关闭时不可用。沿用 PersistentArtifactRegistry → Model Artifact UUID → Meta，不要求 FBX/OBJ 注册成普通资产，不在悬停时导入或加载。
- 模型源扩展名判断从 Project 匿名 helper 提到已有 ModelAssetDropRegistry.h，共用原 FBX/OBJ/GLTF/GLB 规则，无平行资源系统。
- 旧 Material payload 是路径 ABI；新消费点检查边界/NUL 与当前项目 Registry 归属，避免非终止或跨项目旧路径操作。
- Model 替换可能同步销毁旧 runtime；提交后重新按 ID 取展示快照，不跨命令保存 runtime 地址。没有操作时复用本次快照，不重复构造同一材质警告列表。
- Model 显示 Unassigned、Loading、Missing、Failed、Cancelled、Ready。空引用不再误标 Loading；Mesh 缺失和 Material 默认回退保持原行为，默认/缺失材质仍只读。
- 选择/组件/Scope/只读/Play/Project 变化继续由 Panel.validate 和原生命周期收尾；隐藏面板仍校验 Picker。异步任务及结果提交仍由原 Scene/宿主服务完成，本批无异步捕获或加载/Chunk/LOD/Meshlet/GPU 上传/退休改动。

## 结构

| 项目 | 本批前 | 本批后 |
| --- | ---: | ---: |
| EditorLayer.cpp 行数 | 7622 | 7266 |
| EditorLayer.h 行数 | 800 | 794 |
| cpp/h 直接 include | 76/76 | 75/76 |

删除两个旧 Drawer 定义/声明和 legacy 分支；现有 Scene 资源拖放入口也委托同一协调器，不保留两份绑定算法。Drawer cpp/h 分别为 Model 49/15、MeshRenderer 46/15 行；Controller cpp/h 174/27 行，值操作头 20 行。行数仅是结构指标，不证明行为或性能；剩余 Inspector/Script/UI/Prefab/预览和宿主生命周期仍需独立处理。

## 验证范围与证据

专项 SenTwinInspectorResourceTests 和适配后的 InspectorPanelTests 已通过。新增测试使用临时独立根和真实 Scene/命令，覆盖绑定/清除/UndoRedo/一次历史、缺失回退、对象身份不变、过期目标/Scope/只读、快速替换、Generation、材质中文路径移动和 Picker 旧 UUID 重解析。

受控 Model Registry 快照覆盖 Artifact-only 模型拖放、Loading 中 Undo/旧结果拒绝，以及 Scene-owned CPU runtime 的同步销毁和快照安全；这部分未执行真实 Assimp 导入或 GPU 加载，不将夹具文件称为真实工业模型。

真实 headless ImGui 覆盖按钮 ID/Select/Clear、状态文字/默认禁用、完整 Panel 打开 Picker/Enter 绑定/加载中清除/Undo，以及隐藏 Scope 变化和选择变化关闭 Picker；未模拟调用命令冒充鼠标拖放。真实 OS Project→Inspector 拖放、高 DPI/字体和 Vulkan 画面仍待人工。

新 Controller 和两个 Drawer 均有独立首 include 编译检查；共享真实 Scene 测试不链接 EditorLayer，实际 tlog 中 EditorLayer.h/cpp/obj 命中为 0。

最终 SenTwinEditor Debug、共享测试、三个新独立头检查及补建的 RuntimeReference/ProjectAssetEventQueue/ModelDeleteLifecycle 测试构建成功（parallel 6）。相关 **42/42 CTest 通过，35.49 秒，无跳过**。包含原引用/Registry/命令/Scene/Play/Hierarchy 回归。

初次扩展回归缺三个测试 EXE，记录为 Not Run，未计为通过；已补建并重跑全部集合。适配期间纠正了测试夹具的空几何 Ready 状态预期，以及旧回调迁出后的 Camera 实际控件定位，未修改产品状态机或跳过断言。

最终日志：`build/resource-drawer-complete-build-20261022.log`、`build/resource-drawer-final-regression-20261022.log`；初次未运行记录保留于 `build/resource-drawer-regression-20261022.log`。

## 待人工验收

1. 独立测试项目中，在 ModelComponent 用 Picker/Project 拖放替换模型、Clear、Undo/Redo；核对数量、ID、名称、父级、Active、Transform 不变。
2. 模型加载中快速 A→B→Clear→Undo/Redo；旧模型不得重现或覆盖新引用；切 Scene/Project、Play/Stop、关闭时无悬空 Picker/崩溃。
3. MeshRenderer 选择/拖入/清除 Material，Undo/Redo；缺失 Mesh、Missing Material/default fallback 和原参数控件禁用状态正确。
4. 在独立副本中移动/改名资源（按需另行许可），包含中文/空格路径；已有引用仍按 UUID，打开着的 Picker 选择不会绑定到同名其他文件。
5. 选择只读 ModelNode，无 owner 资源编辑入口；测试折叠/隐藏、焦点切换、不同字体/DPI 下布局和拖放命中区域。

不自动保存测试 Scene，不修改用户真实项目，不执行用户此前拒绝的真实 Reimport/删除操作。本轮结束后等待用户验收。

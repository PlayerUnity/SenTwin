# SenTwin 提交前 Inspector 三项门槛修复

2026-11-14。用户要求代执行隔离准备、建立验证分支及处理三项已知失败；随后明确同意逐检查点审阅后定向更新截图基准。
当前分支为`codex/integration-acceptance`，承接main全部已有工作区修改，未暂存/提交。
开始检查时没有运行中的SenTwinEditor/Player，未强制终止程序或丢弃未保存内容。
未修改用户Scene/源资产、未清Library/删除.meta；测试只操作已有自建夹具与独立临时项目。

## 复现与实际修复

首次Debug构建成功，指定三项CTest **0/3通过**，原始失败保留：
`build/sentwin/integration-acceptance-inspector-before-20261114.log`。

1. **InspectorPanel**：旧断言仍要求`Missing or unavailable asset preview`。
   当前明确的`Preview missing`契约由真实Panel输出；更新精确文案断言，并增加不能泄露之前对象FOV控件的断言，不改生产文案迎合旧测试。
2. **InspectorResource**：实时创建/移动的材质身份已登记到AssetRegistry，但尚未进入持久化启动索引。
   损坏后显式Refresh/worker从旧持久化索引核对，找不到已验证的旧身份，将ParseFailed误当删除并移除最后有效值。
   原`verify_index`增加可选、只在本次调用借用的已知源身份输入；显式Refresh借用当前Registry，worker只用原request中已有的不可变sources副本。
   对现存但解析失败的Material保留已验证UUID/路径，指纹仍无效，资源仍真实解析/失败，不伪造成功或相信缓存证明文件内容正确。
   当前快照已删除的身份不能被旧磁盘索引复活；真正缺文件/从未合法过的文件不凭路径猜造UUID。
   原Registry v2、原Project token/Generation、原保存/取消/Player只读边界保持，不增加数据库或后台并发写live Registry。
3. **InspectorUi**：旧基准显示Uint8颜色、预留Texture Slot、旧Missing回退与布局；当前材质状态/共享内容提示/Linear Float已是正式契约。
   生成候选时继续精确校验全部13个旧Scene/Selection/history/Revision状态，不写旧基准，result明确`candidate_review_only`而非图像通过。
   实际继续执行后发现旧鼠标定位器的三个固定探测列找不到移动后的Select按钮，扩展有界探测列；仍由真实ImGui HoveredId/鼠标键盘事件定位，不直接调用命令。
   逐图审阅还发现长路径挤出Clear按钮。未接受该候选；修复Mesh绑定按钮独占一行，补长路径下可见/可点击回归，再重新生成候选。

## 截图审阅与防止掩盖回归

最终候选：`build/sentwin/Testing/InspectorUi/17946659457374345`。
13个PNG逐项查看，原状态JSON全量精确相等，Inspector矩形仍为(320,0,680,1200)；仅显示及实际输入位置变更。
逐项记录见`tests/editor/fixtures/inspector-ui/review-20261114.md`。
未运行`--record`，未降低通道容差12、全图.001或Inspector保护区.0002；没有遮罩、删测试或跳过检查。
旧基准完整保留在`build/integration-acceptance-20261114/inspector-ui-baseline-before`，可恢复，不依赖Git原本已跟踪它们。

最终正常比较运行`17946688349897582`：13检查点全图/保护区差异像素总和均0。
负向运行`17946688533510516`：故意破坏480个保护区像素，全图门槛仍通过但保护区正确拒绝；自检通过。
这些是固定1000×1200、DPI1、Inter14px、英文、隐藏GLFW/OpenGL实际ImGui夹具，不是正式Vulkan Editor用户手验。
主机设备查询为RTX3060 Laptop（driver32.0.16.1074）及GameViewer虚拟显示适配器；不据此宣称多显示器/DPI验证完成。

## 最终构建与测试

- **原指定三项3/3通过，21.16秒**：`integration-acceptance-inspector-after-20261114.log`。
- **相关17/17通过，0失败/跳过，46.06秒**：`integration-acceptance-inspector-related-20261114.log`。
  包含RegistryStartup、AssetRegistry、MaterialAssetWorkflow、MaterialInspectorWorkflow、ModelArtifact、PrefabData、HierarchyController/Panel、
  InspectorPanel/Resource/Ui/UiEvidence/Transform、AssetInspectorPanel、CameraLightDrawer、LocalLightData及UIComponentDrawer。
- 新RegistryStartup回归实走：索引发布前新建/中文移动材质→worker检测损坏→保留身份/最后有效值→显式Refresh→修复原UUID→
  删除后同路径无效替代不复活旧磁盘身份→真正删除/从未合法文件不造身份。Player只读、无变化快启/不重写、预算/取消原测试继续通过。
- Editor、Player Debug、相关测试及SenTwinEditorHeaderChecks构建退出0：`integration-acceptance-inspector-verified-build-20261114.log`。
  早期两个扩展命令误用了不存在的测试target名（实际承载为SenTwinModelArtifactTests），MSB1009日志保留，未将其写作构建成功；最终使用正确目标重建。
- 本轮相关路径`git diff --check`通过。上述日志均位于`build/sentwin`。

## 不能扩大为全部可提交结论

这一步已解除明确的三项自动门槛；未执行全仓Debug/Release构建和全量CTest，未运行Release性能或正式Editor的跨窗口/高DPI视觉手验。
不修改主场景Shader/光照/LOD/预览预算，不宣称原空Scene FPS残余已解决，不把截图基准审阅授权当作用户验收B通过。
材质/PBR、阴影、Preview、World UI/真实IME及真实用户项目发布等集中手动清单仍待反馈。
后续完整提交门槛仍按自动全量回归→集中手验→新Player发布→暂存内容审查执行；本轮不暂存、不提交。

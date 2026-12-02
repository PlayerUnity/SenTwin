# Player 输入与 Runtime 生命周期

Player 窗口使用自身 `GlfwWindow` 的现有 GLFW callback 链，由 `InputSystem`
统一执行 Begin → GLFW Poll（一次）→ Device Snapshot → Runtime Route → Action
求值 → Runtime Tick → End。没有 Editor Game View hover、ImGui Capture 或
Editor 快捷键路由；逻辑鼠标坐标由窗口宿主转换为 framebuffer 像素坐标。

项目 `.input` 按发布数据 Registry 中的 AssetUuid 加载，Binding 只在加载时
解析。C# Awake 之前已有带 Project、Session、Input Generation 的有效空快照。
每次 Runtime 启动分配新的 PlaySessionGeneration；退出时使输入 Generation
失效、释放鼠标捕获并解除宿主引用。

窗口失焦清空键盘/鼠标状态并解除捕获，不自动暂停模拟。恢复焦点后允许再次
显式锁定光标，不自动重新抓取用户光标。零尺寸窗口不提供游戏输入；最小化时
仍在输入帧内处理事件，不建立第二条消息循环。

## 调度

- Playing：固定步使用现有 1/60 秒默认值，每宿主帧最多 8 步。
- 每个固定步：FixedUpdate → 安全 Mutation 提交/实例同步 → Physics reconcile
  → 命令刷新/Physics step → Dynamic pose 回写 → Contact 主线程回调。
- 随后 Update → Scene Transform 更新 → LateUpdate → 本帧 Mutation 提交。
  插值只改变展示 Pose，不改变物理权威 Pose。
- 一个宿主输入样本的 Pressed/Released 不会重复提供给多个固定子步；Update
  仍能查询本帧边沿。重复单步消费同一输入样本时不再重发边沿。
- Pause：继续窗口事件、渲染与 GPU 收尾，不求值 Action、不更新 Behavior/Physics。
- Step：只允许 Paused，一次请求执行一个固定步及一次 Update/LateUpdate，随后
  保持 Paused。当前是服务接口，不增加 Player 暂停菜单或写死输入绑定。
- Shutdown：停止 Tick → Disable/Destroy Behavior（Scene、VM、Physics 仍存活）
  → 释放 Script 实例/Host → Physics → 输入失效/解锁 → Scene 清理。

Player 不创建 Editor Undo、Revision 历史或 Stop 恢复用 Authoring Snapshot，
运行修改和创建对象只存在于只读包加载后的内存 Scene；关闭不写回 Data。

## 验证边界

本阶段 Player/Editor Debug 构建通过，相关 CTest 29/29 通过。单 Cube v2
测试包的真实 Player 窗口启动及 WM_CLOSE 退出码为 0；NVIDIA RTX 3060 Laptop
上已启用 Khronos Validation，未捕获 VUID/错误。这个窗口包没有 C# 和输入
资产，C# 与输入闭环由下述独立集成测试验证。

`SenTwinPlayerSceneSessionTests` 使用 Fake 平台 Backend 驱动真实 InputSystem、
项目输入资源、内置 Spawner、Jolt 重力/碰撞、Pause/Step 和关闭。
`SenTwinPlayerManagedLifecycleTests` 将真实私有 .NET Runtime 放入测试 Data，
实际编译项目 C# 并通过 PlayerSceneSession 验证 Awake、Start、FixedUpdate、
Update、碰撞、异常隔离、Disable/Destroy。不是 Fake Script Host。

真实窗口 Alt-Tab、光标捕获恢复和桌面关闭操作仍须手动验收。当前 Player 图形
宿主仍清屏：模型/Runtime UI 最终 GPU 绘制尚未接通，不能把本阶段描述为可视化
完整游戏运行或用清屏窗口证明对象已正确显示。没有新增输入资源编辑或物理功能。

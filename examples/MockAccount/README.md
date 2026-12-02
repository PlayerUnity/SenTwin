# Mock Account Demo（模拟注册登录）

这是 Runtime UI 示例，不是认证服务。任何非空用户名和测试密码都能按演示规则成功；
不创建账号、不保存密码，没有网络、HTTPS、令牌或安全凭据存储。请勿输入真实凭据。

## 打开与编辑

从当前 Debug SenTwinEditor 打开本目录的 `MockAccount.project`，打开
`Assets/Scenes/MockAccount.scene`。Scene 包含 Canvas、登录/注册/欢迎页及独立的脚本宿主，
可以在 Hierarchy / Inspector / UI Editor 中调整并保存布局，Stop 后重开验证。
不要丢弃 `.meta` 或改变现有 UUID；脚本宿主的 GameObjectId 字段可在 Inspector 重新绑定。

在仓库根目录执行以下命令可构建、编译示例、生成独立 Player 并验证原生/托管运行：

```powershell
./tools/PrepareMockAccountDemo.ps1
```

脚本使用当前 CMakeCache 中的构建工具，不修改系统 PATH，不覆盖已有 Player 输出。
最后打印 Editor 项目路径及 Player 路径；Player 包带所需原生库、字体、着色器、
托管程序集和选定的 .NET 10 Runtime，不包含 SDK 或示例 C# 源码。

## 操作

- 登录：用户名、密码，字段右侧 Show/Hide，登录或 Enter，切换注册。
- 注册：用户名、密码、确认密码，注册或 Enter，返回登录。
- `demo`（或其他普通用户名）：约 1.25 秒模拟成功，进入欢迎页。
- `fail`：确定性失败；`cancel`：确定性取消；公共 Cancel 按钮可提前取消。
- 空值、确认密码不相同均显示不含输入内容的错误。
- 请求期间字段和提交按钮禁用；重复点击/Enter 不会启动第二个请求。
- 页面切换或 Stop 会使旧模拟结果失效；Pause 遵循现有 Runtime UI 策略并冻结脚本计时。

业务逻辑仅在 `Assets/Scripts/MockAccountFlow.cs` 和 `MockAccountPage.cs`。
延迟由 Runtime Update 推进，不使用 Sleep、阻塞等待或未受控后台 UI 回调。
输入变化只通知身份；示例显示通用提示，不打印用户名或密码，也不把输入保存成脚本字段。

## 验收

在 Editor 和独立 Player 分别检查 Tab/Shift+Tab、Enter、点击提交、Show/Hide、粘贴、
注册校验、失败、取消、页面切换以及连续两次 Play/Stop。
检查 1280×720、1920×1080、960×540 和 100%/150%/200% DPI。
使用自定义唯一假密码，保存/重开后搜索 Scene、Prefab、Session、设置及日志，不能出现该值。
真实 Windows IME、候选位置和正式 Vulkan 窗口仍需人工验收，自动状态测试不能替代这些检查。

完整能力、测试证据和已知限制见 [实施记录](../../docs/runtime-ui-mock-account-demo.md)。

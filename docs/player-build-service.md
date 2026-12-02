# PlayerBuildService

无 ImGui 的异步构建编排器，复用已有 Preflight、DependencyCollector、DataBuilder 和 Player 启动文件校验。现已接入 Build Settings 的 Build / Build & Run；当前无系统目录选择器，用户必须明确输入输出目录。

## 阶段

Preflight → CollectingDependencies → PreparingInputs → WritingOutput → ValidatingOutput → AwaitingPublication → Publishing → Completed。

PreparingInputs 验证当前 Artifact 和成功 ScriptAssemblies；不自动 Reimport、不自动编译、不使用失败编译前的旧 DLL。需要重新导入或编译时返回错误。WritingOutput 包含 DataBuilder 的原样 Data 拷贝和明确提供的 Player exe/原生依赖；最终校验 Manifest、Data 哈希、原生拷贝哈希、必需 Shader 和当前 Player 启动依赖。此校验不代替真实 GPU/CLR 启动。

## 调用与身份

`start(PlayerBuildRequest)` 接收 Project/Registry/Settings 的值快照、Project Generation、非零 Build Generation、安装资源输入列表和新的绝对输出路径。工作线程不借用 ProjectContext、Scene、组件或 UI 对象指针。

调用方读取 `progress()` 获取项目、Generation、阶段、总体进度及 Data 拷贝字节数，使用 `cancel()` 请求取消。`busy()` 为 false 后，调用 `try_take_result(current_project_uuid, current_build_generation)`；只有当前身份匹配、未取消且全部文件已通过校验，才执行最后的目录 rename。项目关闭或切换时必须 cancel，并在消费结果时使用当前项目和 Generation；旧结果返回 AsyncResultExpired，不发布目录。

完成或失败的请求需先消费，才能再次 start。错误带状态、消息、错误路径、失败阶段及原始 Preflight/Package 诊断。服务销毁请求取消，不在 UI 线程 join 后台任务。

## 输出安全

本阶段不支持 Replace。**已有目录（包括空目录）均拒绝**，不删除、不覆盖、不改名旧输出。输出父目录必须已存在，不能与项目保护目录或 Editor/Hub 安装目录重叠。

服务在所选父目录下独占创建 `.sentwin-build-<uuid>.staging`，其中 `Package` 保存待发布结果。失败/取消只清理本次创建、绝对路径及 canonical 身份仍匹配的临时目录。最终发布不使用 replace 标志；若用户/其他任务抢先创建目标，保留其文件并报错。发布时还检查父目录 canonical 身份未改变。已成功的旧构建始终不受影响。

原生输入必须明确来自受信的 Editor 或已安装 Player 资源根且落在包顶层；不递归复制整个 Editor，不把原项目目录打包。当前要求 SenTwinPlayer.exe、nethost.dll 及 Player 启动路径要求的 GLFW/Vulkan/spdlog/fmt 依赖。ScriptCore/ScriptHost、私有 .NET hostfxr/shared runtime 与必要许可从明确安装根读取，即使项目暂时无 C# 脚本也保留统一包布局；目录展开和复制仅在工作线程进行，不自动下载安装 .NET。项目 ScriptAssemblies 只在存在有效已编译源码时写入。ScriptHost 要求的 10.0.0 可由同主/次版本的较新安全补丁运行时满足，Manifest 记录实际打包版本。

## 测试边界

自动测试覆盖成功发布、发布前身份门控、重复 start、已有目标、取消、Project/Generation 过期、目标创建竞争、不可写文件路径、损坏 Scene/Shader、缺失原生依赖、编译失败及服务复用。单元测试的原生文件是布局夹具，不宣称它们是可执行 Player。

Build Settings 的控制器测试覆盖 Build & Run 成功门控、失败、取消、项目/Generation 过期和重复点击。服务测试还覆盖受信 Player 根与工作线程展开 Runtime 目录。真实按钮与输出运行仍需用户在 Editor 手动验收。

2026-10-07 验证：SenTwinEditor Debug 构建通过；13 项相关 CTest 全部通过，其中服务测试有 21 项内部检查。真实开发版 Player 文件生成的示例输出位于 `build/PlayerBuildService-smoke-20261007`，含测试 Scene（不是用户项目）、真实 exe/DLL、编译 Shader 和 v2 Manifest；未执行该输出的 GPU/CLR 运行验收。

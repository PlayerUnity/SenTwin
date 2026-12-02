# SenTwin.ScriptCore 场景切换 API

`SceneManager` 是 Player 的回调作用域能力，复用 `PlayerSceneSession` 的请求、异步准备和主线程帧边界提交。
只接受正式包现有场景表中已启用的稳定 Scene UUID。名称、相对/绝对文件路径和未打包 UUID 均不能作为加载入口。
调用不读取整包、不等待任务或 GPU、不在脚本/碰撞/UI 回调中替换 Scene。

```csharp
SceneSwitchResult result = SceneManager.RequestSwitch(publishedSceneUuid);
SceneSwitchRequestId request = result.RequestId;
SceneSwitchResult status = SceneManager.GetStatus(request);
if (status.CanCancel)
    status = SceneManager.Cancel(request);
string activeUuid = SceneManager.ActiveSceneUuid;
```

通常把请求放在现有 Runtime UI 的 `SubscribeClick` 处理器内，在 Update 查询阶段。
在 OnDisable 释放 UI 订阅。没有完成委托、事件、Task 或对旧行为对象的宿主持有。
完整示例见 `examples/SceneSwitch/Assets/Scripts/SceneSwitchPage.cs`。

| 结果码/阶段 | 含义 |
| --- | --- |
| Accepted / Reused | 返回稳定 RequestId；重复同目标复用当前请求。 |
| Busy | 已有其他目标的准备或提交，不排队。返回正在进行的请求信息；保留调用返回的 Busy 值用于 UI 提示。 |
| NoChange | 目标就是当前活动场景，不启动任务，RequestId 为 0。 |
| InvalidTarget | UUID 不在包内启用场景名单中；包括名称、路径、禁用和未发布目标。 |
| Queued / Reading / Validating / AwaitingCommit | 实际阶段；没有伪造百分比。RequiredDataReady 只表示必需 CPU 数据已被主线程接收。 |
| Failed / InvalidScene、MissingResource 等 | 提交前失败，A 继续运行，旧脚本可查询诊断。 |
| Cancelled | 提交前取消，A 继续运行。准备租约直到真实后台工作结束才释放。 |
| Committing / Irreversible | 已越过 A 的退出边界，取消返回 CancellationRejected。 |
| Committed | B 是唯一活动 Runtime，不代表模型/纹理已达到最高质量。 |
| FailedAfterCommit / InitializationFailed | 不可逆后失败，清理不完整 B 并沿 Player 致命错误路径退出，不假装恢复 A。 |
| RequestUnavailable | 未知 RequestId 或它的有界记录已过期。 |
| NotSupported | 宿主未接入；当前 Editor Play 的请求、状态和取消都明确返回此码。 |

`SceneManager.Status` 返回当前/最近请求的快照，并附带真实 `ActiveSceneUuid`。
Request 的 Busy/NoChange 返回值不会覆盖另一个正在进行的请求记录。
显式 `GetStatus(id)` 只搜索 Session 的当前请求记录与最近一次成功提交记录，不保存无限历史。
记录只有值、字符串、阶段和指标，不含托管实例或对象操作句柄。
RequestId 即使被新场景保存或手动构造，也不能转换成 GameObjectHandle 或绕过当前回调的身份校验。
取消未知、已失败、已取消、已完成或不可逆请求返回 CancellationRejected，不改写原终态或另一个请求。
含 NUL、无法编码为 UTF-8 或达到 ABI 的 128 字节容量的目标，按不会匹配任何已发布 UUID 的空目标交给宿主。
不会截断成另一个 UUID；空闲 Player 仍返回同一套 InvalidTarget、活动 UUID 和 RequestId，
忙时按 Busy 处理，Editor Play 仍返回 NotSupported。
`CanCancel` 是值快照提示：仅已接受或复用的请求，且处于 Queued / Reading / Validating / AwaitingCommit 时为 true。
`IsInProgress` 仍包含 Committing；`CanCancel` 不包含。即使提示为 true，真正的 Cancel 仍重新核对请求 ID 和边界。
一个已经取消的任务若还在协作退出，新的请求可以短暂返回 Busy，不再排队。

切换成功不回调已销毁 A。B 在自己的 Awake/OnEnable 已能查询活动 UUID B，
此时状态可能仍为 Committing；只有初始化完成后才发布 Committed，下一帧 Start/Update 可观察它。
同 ID 的旧对象句柄仍由 PlaySession/RuntimeEpoch/组件身份拒绝。异步 continuation 在回调外调用此 API
会得到 RuntimeApiUnavailableException；RequestId 只是状态查询值，不延长旧脚本生命周期。

Editor Play 的 `ActiveSceneUuid` 便捷属性会抛出带 NotSupported 说明的 RuntimeApiUnavailableException；
需要非异常分支时检查 `SceneManager.Status.Code`。Editor 不会调用 Player 的加载器或修改作者 Scene。

Native bridge、ScriptHost ABI 与 `ScriptApi.Version` 同步为 **9**。
内部使用一个带 Size/AbiVersion 的请求/响应回调，回调表为 128 字节；请求 48 字节，响应 832 字节。
响应使用固定 UUID/诊断数组，不能持有 native 指针或旧托管对象。双方都检查布局/版本；
正式 PlayerManifest 和项目脚本 Manifest 沿原规则检查 ScriptApiVersion。
ABI 8 与 ABI 9 必须显式拒绝混用；已有旧发布包继续携带自己的匹配运行时，新发布需重新编译项目程序集。
`CanCancel` 只从已有返回字段计算，本轮未改变 ABI、现有结果枚举或 Manifest。

提交与首帧指标、取消边界和资源退休见 [运行时场景切换方案](runtime-scene-switch-plan.md)。
本步原子主线程构造/生命周期仍有长帧风险；C# 接口没有隐藏等待或另建调度器。

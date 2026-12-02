# SenTwin C# Physics API（MVP）

物理 API 只在当前 Play Session 的 `SenTwinBehaviour` 回调中有效。脚本可通过
`GameObject.TryGetRigidbody(out var body)` 或 `SenTwinBehaviour.Rigidbody` 获取
Rigidbody；无 Collider 的 Rigidbody 可以保存，但不会建立可查询的 Physics Body。
`AddForce`/`AddTorque` 推荐在 `FixedUpdate` 调用；从 `Update` 提交的命令会在下一
固定步执行。`Force`、`Acceleration` 随固定步积分，`Impulse`、
`VelocityChange` 立即改变速度，后两者分别考虑或忽略质量。Kinematic Body
不接受动力学 Force。

```csharp
if (Physics.Raycast(origin, direction, out RaycastHit hit,
        maxDistance: 100.0f,
        layerMask: LayerMask.Only(PhysicsLayer.Default),
        triggerInteraction: QueryTriggerInteraction.Ignore))
{
    // hit.GameObject / hit.Collider 是有 Play/Physics Generation 的稳定身份。
    // hit.Point、hit.Normal、hit.Distance、hit.IsTrigger 是值快照。
}
```

GameObject Layer 为 0–31，默认 0，在 Inspector 编辑并随 Scene/Prefab 保存。
方向允许非单位向量，Native 后端会归一化语义；零/非有限方向及无效距离被拒绝。
LayerMask 在 Jolt 查询阶段过滤，返回最近命中。`UseGlobal` 采用当前 PhysicsWorld
的全局 Trigger 查询选项；`Ignore` 与 `Collide` 为单次查询覆盖。
Raycast 不创建 Body。Stop、Scene/Project 切换或 Body 删除后，旧命中句柄失效；
不要把它们当作组件或 Jolt 对象指针长期使用。

支持 `OnCollisionEnter/Stay/Exit` 与 `OnTriggerEnter/Stay/Exit`。事件在物理步后
由 Runtime 主线程派发，不在 Jolt Worker Thread 调用托管代码。回调异常被隔离，
不会中断整个 PhysicsWorld。所有运行时物理变化均不进入 Scene Undo/Redo 或
Authoring Revision，Stop 恢复 Play 前的场景。

当前仅支持 Box/Sphere Collider、Static/Dynamic/Kinematic Body、单次 Raycast。
尚未实现 CapsuleCollider、MeshCollider、Compound Collider、PhysicsMaterial Asset、
Joint、CharacterController、Vehicle、Cloth、Ragdoll、ShapeCast/Overlap、
RaycastAll、完整 Collision Matrix 编辑器、网络确定性物理或完整 Unity Physics 等价。

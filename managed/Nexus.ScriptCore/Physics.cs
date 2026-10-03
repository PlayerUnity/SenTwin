namespace Nexus.ScriptCore;

public enum ForceMode { Force, Acceleration, Impulse, VelocityChange }

/// <summary>Callback-scoped Rigidbody identity. No native body pointer is retained.</summary>
public readonly struct Rigidbody
{
    private readonly GameObjectHandle _owner;
    private readonly ulong _physicsGeneration;
    internal Rigidbody(GameObjectHandle owner, ulong physicsGeneration)
    {
        _owner = owner;
        _physicsGeneration = physicsGeneration;
    }

    public bool IsValid => _owner.IsValid &&
        ScriptRuntimeApi.Bridge.ReadRigidbody(_owner, out var state).Success &&
        state.PhysicsGeneration == _physicsGeneration;

    private RigidbodySnapshot Read()
    {
        ScriptRuntimeApi.EnsureValid(_owner);
        var result = ScriptRuntimeApi.Bridge.ReadRigidbody(_owner, out var value);
        ScriptRuntimeApi.ThrowIfFailed(result, "ReadRigidbody");
        if (value.PhysicsGeneration != _physicsGeneration)
            throw new InvalidGameObjectHandleException("Rigidbody PhysicsGeneration expired.");
        return value;
    }

    private void Submit(PhysicsCommandKind kind, Vector3 vector = default,
        float w = 0, float scalar = 0, bool flag = false,
        ForceMode mode = ForceMode.Force)
    {
        _ = Read();
        ScriptRuntimeApi.ThrowIfFailed(ScriptRuntimeApi.Bridge.SubmitPhysicsCommand(
            _owner, new PhysicsCommand(_physicsGeneration, kind,
                vector, w, scalar, flag, mode)), kind.ToString());
    }

    public float Mass { get => Read().Mass;
        set => Submit(PhysicsCommandKind.SetMass, scalar: value); }
    public bool UseGravity { get => Read().UseGravity;
        set => Submit(PhysicsCommandKind.SetUseGravity, flag: value); }
    public bool IsKinematic { get => Read().IsKinematic;
        set => Submit(PhysicsCommandKind.SetKinematic, flag: value); }
    public Vector3 LinearVelocity { get => Read().LinearVelocity;
        set => Submit(PhysicsCommandKind.SetLinearVelocity, value); }
    public Vector3 AngularVelocity { get => Read().AngularVelocity;
        set => Submit(PhysicsCommandKind.SetAngularVelocity, value); }

    /// <summary>Prefer FixedUpdate. A call from Update queues for the next fixed step.</summary>
    public void AddForce(Vector3 force, ForceMode mode = ForceMode.Force) =>
        Submit(PhysicsCommandKind.AddForce, force, mode: mode);
    public void AddTorque(Vector3 torque, ForceMode mode = ForceMode.Force) =>
        Submit(PhysicsCommandKind.AddTorque, torque, mode: mode);
    public void MovePosition(Vector3 position) =>
        Submit(PhysicsCommandKind.MovePosition, position);
    public void MoveRotation(Quaternion rotation) =>
        Submit(PhysicsCommandKind.MoveRotation,
            new Vector3(rotation.X, rotation.Y, rotation.Z), w: rotation.W);
    public void WakeUp() => Submit(PhysicsCommandKind.WakeUp);
    public void Sleep() => Submit(PhysicsCommandKind.Sleep);
}

public readonly record struct ColliderHandle(
    string GameObjectId, ulong ColliderId,
    ulong PlaySession, ulong PhysicsGeneration);

public readonly struct Collider
{
    internal Collider(string gameObjectId, ulong colliderId,
        ulong playSession, ulong physicsGeneration)
    {
        Handle = new ColliderHandle(gameObjectId, colliderId,
            playSession, physicsGeneration);
    }
    public ColliderHandle Handle { get; }
    public string GameObjectId => Handle.GameObjectId;
    public ulong ColliderId => Handle.ColliderId;
    public ulong PlaySession => Handle.PlaySession;
    public ulong PhysicsGeneration => Handle.PhysicsGeneration;
    public bool IsValid => ColliderId != 0 &&
        ScriptRuntimeApi.IsCurrentPlay(PlaySession) &&
        ScriptRuntimeApi.Bridge.IsPhysicsObjectValid(GameObjectId,
            PhysicsGeneration, ColliderId);
}

public readonly struct Collision
{
    internal Collision(Collider other, Vector3 point, Vector3 normal,
        Vector3 relativeVelocity)
    {
        Other = other;
        Point = point;
        Normal = normal;
        RelativeVelocity = relativeVelocity;
    }
    public Collider Other { get; }
    public Vector3 Point { get; }
    public Vector3 Normal { get; }
    public Vector3 RelativeVelocity { get; }
}

public readonly struct RaycastHit
{
    internal RaycastHit(Collider collider, Vector3 point, Vector3 normal,
        float distance)
    {
        Collider = collider;
        Point = point;
        Normal = normal;
        Distance = distance;
    }
    public Collider Collider { get; }
    public Vector3 Point { get; }
    public Vector3 Normal { get; }
    public float Distance { get; }
}

public static class Physics
{
    public static bool Raycast(Vector3 origin, Vector3 direction,
        out RaycastHit hit, float maxDistance = 1000.0f)
    {
        var scope = ScriptRuntimeApi.Current;
        hit = default;
        var body = ScriptRuntimeApi.Bridge.ReadRigidbody(scope.GameObject,
            out var state);
        // Queries do not require the caller itself to own a Rigidbody. The
        // bridge accepts generation zero and resolves the active Play World.
        ulong generation = body.Success ? state.PhysicsGeneration : 0;
        var result = ScriptRuntimeApi.Bridge.PhysicsRaycast(scope.GameObject,
            generation, origin, direction, maxDistance, out var found);
        ScriptRuntimeApi.ThrowIfFailed(result, "Physics.Raycast");
        if (found.ColliderId == 0) return false;
        hit = new RaycastHit(new Collider(found.GameObjectId, found.ColliderId,
            scope.GameObject.PlaySession, found.PhysicsGeneration),
            found.Point, found.Normal, found.Distance);
        return true;
    }
}

namespace Nexus.ScriptCore;

public readonly record struct GameObjectHandle
{
    internal GameObjectHandle(
        string gameObjectId,
        ulong playSession,
        uint generation,
        ulong runtimeHandle = 0)
    {
        GameObjectId = gameObjectId ?? string.Empty;
        PlaySession = playSession;
        Generation = generation;
        RuntimeHandle = runtimeHandle;
    }

    public string GameObjectId { get; }
    public ulong PlaySession { get; }
    public uint Generation { get; }
    internal ulong RuntimeHandle { get; }
    internal bool HasIdentity => !string.IsNullOrWhiteSpace(GameObjectId) &&
        PlaySession != 0 && Generation != 0;

    public bool IsValid => ScriptRuntimeApi.IsValid(this);

    public TransformHandle Transform
    {
        get
        {
            ScriptRuntimeApi.EnsureValid(this);
            return new TransformHandle(this);
        }
    }

    public bool TryGetRigidbody(out Rigidbody rigidbody)
    {
        rigidbody = default;
        if (!IsValid) return false;
        var result = ScriptRuntimeApi.Bridge.ReadRigidbody(this, out var state);
        if (!result.Success || state.PhysicsGeneration == 0) return false;
        rigidbody = new Rigidbody(this, state.PhysicsGeneration);
        return true;
    }

    public Rigidbody Rigidbody => TryGetRigidbody(out var body) ? body :
        throw new NexusApiException("GameObject has no active Rigidbody/Collider Body.");
}

public sealed class TransformHandle
{
    private readonly GameObjectHandle _gameObject;
    internal TransformHandle(GameObjectHandle gameObject) =>
        _gameObject = gameObject;

    public bool IsValid => _gameObject.IsValid;
    public GameObjectHandle GameObject
    {
        get
        {
            ScriptRuntimeApi.EnsureValid(_gameObject);
            return _gameObject;
        }
    }

    public Vector3 Position
    {
        get => Read().Position;
        set
        {
            Write(new TransformMutation(Position: value));
        }
    }

    public Quaternion Rotation
    {
        get => Read().Rotation;
        set
        {
            Write(new TransformMutation(Rotation: value));
        }
    }

    public Vector3 Scale
    {
        get => Read().Scale;
        set
        {
            Write(new TransformMutation(Scale: value));
        }
    }

    public void SetPositionAndRotation(Vector3 position, Quaternion rotation)
    {
        Write(new TransformMutation(Position: position, Rotation: rotation));
    }

    private TransformSnapshot Read()
    {
        ScriptRuntimeApi.EnsureValid(_gameObject);
        var result = ScriptRuntimeApi.Bridge.ReadLocalTransform(
            _gameObject, out var transform);
        ScriptRuntimeApi.ThrowIfFailed(result, "ReadLocalTransform");
        return transform;
    }

    private void Write(in TransformMutation mutation)
    {
        ScriptRuntimeApi.EnsureValid(_gameObject);
        var result = ScriptRuntimeApi.Bridge.SubmitTransformMutation(
            _gameObject, mutation);
        ScriptRuntimeApi.ThrowIfFailed(result, "SubmitTransformMutation");
    }
}

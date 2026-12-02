namespace SenTwin.ScriptCore;

public class SenTwinApiException(string message) : InvalidOperationException(message);

public sealed class InvalidGameObjectHandleException(string message)
    : SenTwinApiException(message);

public sealed class RuntimeApiUnavailableException(string message)
    : SenTwinApiException(message);

public sealed class StaleInputSnapshotException(string message)
    : SenTwinApiException(message);

public sealed class InvalidInputActionReferenceException(string message)
    : SenTwinApiException(message);

internal readonly record struct RuntimeApiResult(bool Success, string Error)
{
    internal static RuntimeApiResult Ok => new(true, string.Empty);
    internal static RuntimeApiResult Fail(string error) => new(false, error);
}

internal readonly record struct TransformSnapshot(
    Vector3 Position,
    Quaternion Rotation,
    Vector3 Scale)
{
    internal static TransformSnapshot Identity =>
        new(Vector3.Zero, Quaternion.Identity, Vector3.One);
}

internal readonly record struct TransformMutation(
    Vector3? Position = null,
    Quaternion? Rotation = null,
    Vector3? Scale = null);

internal readonly record struct RigidbodySnapshot(
    ulong PhysicsGeneration, ulong ColliderId, float Mass,
    bool UseGravity, bool IsKinematic,
    Vector3 LinearVelocity, Vector3 AngularVelocity);

internal enum PhysicsCommandKind : uint
{
    SetLinearVelocity, SetAngularVelocity, AddForce, AddTorque,
    MovePosition, MoveRotation, WakeUp, Sleep,
    SetMass, SetUseGravity, SetKinematic,
}

internal readonly record struct PhysicsCommand(
    ulong PhysicsGeneration, PhysicsCommandKind Kind,
    Vector3 Vector = default, float W = 0,
    float Scalar = 0, bool Flag = false,
    ForceMode ForceMode = ForceMode.Force);

internal readonly record struct PhysicsRaycastSnapshot(
    string GameObjectId, ulong ColliderId, ulong PhysicsGeneration,
    Vector3 Point, Vector3 Normal, float Distance, bool IsTrigger);

internal readonly record struct RuntimeTickSnapshot(
    float DeltaTime,
    float FixedDeltaTime,
    double ElapsedTime,
    ulong Tick);

[Flags]
internal enum InputActionStateFlags : byte
{
    Pressed = 1 << 0,
    PressedThisFrame = 1 << 1,
    ReleasedThisFrame = 1 << 2,
}

internal struct InputActionStateSnapshot
{
    internal uint RuntimeIndex;
    internal byte ValueType;
    internal byte RuntimeState;
    internal InputActionStateFlags Flags;
    internal byte Reserved;
    internal ulong ActionUuidHash;
    internal ulong ActionNameHash;
    internal float ValueX;
    internal float ValueY;
}

internal readonly unsafe struct RuntimeInputSnapshot
{
    private readonly InputActionStateSnapshot* _states;

    internal RuntimeInputSnapshot(
        ulong projectUuidHash,
        ulong playSessionGeneration,
        ulong inputGeneration,
        ulong frameSequence,
        ulong actionAssetGeneration,
        InputActionStateSnapshot* states,
        uint stateCount,
        bool gameViewFocused,
        Vector2 legacyMoveAxis)
    {
        ProjectUuidHash = projectUuidHash;
        PlaySessionGeneration = playSessionGeneration;
        InputGeneration = inputGeneration;
        FrameSequence = frameSequence;
        ActionAssetGeneration = actionAssetGeneration;
        _states = states;
        StateCount = stateCount;
        GameViewFocused = gameViewFocused;
        MoveAxis = legacyMoveAxis;
    }

    internal ulong ProjectUuidHash { get; }
    internal ulong PlaySessionGeneration { get; }
    internal ulong InputGeneration { get; }
    internal ulong FrameSequence { get; }
    internal ulong ActionAssetGeneration { get; }
    internal uint StateCount { get; }
    internal bool GameViewFocused { get; }
    internal Vector2 MoveAxis { get; }
    internal ulong Sequence => FrameSequence;
    internal bool IsValidFor(ulong playSession) =>
        ProjectUuidHash != 0 && PlaySessionGeneration == playSession &&
        InputGeneration != 0 && ActionAssetGeneration != 0 &&
        (StateCount == 0 || _states != null);

    internal bool TryFind(ulong hash, bool byUuid,
        out InputActionStateSnapshot state)
    {
        for (uint index = 0; index < StateCount; ++index)
        {
            ref readonly var candidate = ref _states[index];
            if ((byUuid ? candidate.ActionUuidHash : candidate.ActionNameHash) == hash)
            {
                state = candidate;
                return true;
            }
        }
        state = default;
        return false;
    }
}

internal enum ScriptLogLevel : uint
{
    Info = 1,
    Warning = 2,
    Error = 3,
}

internal interface IScriptRuntimeBridge
{
    SceneSwitchResult SceneSwitch(in GameObjectHandle caller, uint operation, SceneSwitchRequestId request, string target) =>
        new(request, SceneSwitchPhase.Failed, SceneSwitchCode.NotSupported, target, "", "Runtime Scene switching is not supported by this host.");
    RuntimeApiResult QueryLocalLight(in GameObjectHandle caller, in LocalLightIdentity identity,
        LocalLightOperation operation, Vector3 value, out LocalLightSnapshot state)
    { state = default; return RuntimeApiResult.Fail("Local light bridge unavailable."); }
    CoordinateQueryStatus QueryCoordinates(in GameObjectHandle caller, in CoordinateQueryRequest request,
        out CoordinateQueryReply reply) { reply = default; return CoordinateQueryStatus.ViewUnavailable; }
    RuntimeApiResult ReadInputField(in GameObjectHandle caller,string target,ulong expected,out ulong identity,out string text) {
        identity=0;text=string.Empty;return RuntimeApiResult.Fail("InputField bridge unavailable.");
    }
    RuntimeApiResult SubmitInputField(in GameObjectHandle caller,string target,ulong identity,string property,object value) =>
        RuntimeApiResult.Fail("InputField bridge unavailable.");
    RuntimeApiResult SubmitUiMutation(in GameObjectHandle caller,
        string targetId, string property, object value) =>
        RuntimeApiResult.Fail("Runtime UI bridge is unavailable.");
    bool IsHandleValid(in GameObjectHandle handle);
    RuntimeApiResult ReadLocalTransform(
        in GameObjectHandle handle,
        out TransformSnapshot transform);
    RuntimeApiResult SubmitTransformMutation(
        in GameObjectHandle handle,
        in TransformMutation mutation);
    RuntimeApiResult EnqueueConsoleMessage(
        in GameObjectHandle handle,
        ScriptLogLevel level,
        string message);
    RuntimeApiResult ReadRigidbody(in GameObjectHandle handle,
        out RigidbodySnapshot snapshot)
    {
        snapshot = default;
        return RuntimeApiResult.Fail("Physics bridge is unavailable.");
    }
    RuntimeApiResult SubmitPhysicsCommand(in GameObjectHandle handle,
        in PhysicsCommand command) =>
        RuntimeApiResult.Fail("Physics bridge is unavailable.");
    RuntimeApiResult PhysicsRaycast(in GameObjectHandle handle,
        ulong physicsGeneration, Vector3 origin, Vector3 direction,
        float maxDistance, LayerMask layerMask,
        QueryTriggerInteraction triggerInteraction,
        out PhysicsRaycastSnapshot hit)
    {
        hit = default;
        return RuntimeApiResult.Fail("Physics bridge is unavailable.");
    }
    bool IsPhysicsObjectValid(string gameObjectId, ulong physicsGeneration,
        ulong colliderId) => false;
}

internal static class ScriptRuntimeApi
{
    [ThreadStatic]
    private static InvocationScope? s_scope;
    private static IScriptRuntimeBridge? s_bridge;
    private static readonly HashSet<ulong> s_missingInputWarnings = [];
    private static readonly object s_missingInputWarningLock = new();
    private static ulong s_missingInputWarningPlaySession;

    internal static IDisposable InstallBridge(IScriptRuntimeBridge bridge)
    {
        ArgumentNullException.ThrowIfNull(bridge);
        var previous = Interlocked.Exchange(ref s_bridge, bridge);
        return new RestoreBridge(previous);
    }

    internal static IDisposable EnterInvocation(
        SenTwinBehaviour behaviour,
        GameObjectHandle gameObject,
        RuntimeTickSnapshot time,
        RuntimeInputSnapshot input)
    {
        if (!input.IsValidFor(gameObject.PlaySession))
        {
            throw new StaleInputSnapshotException(
                "Input Action Snapshot is missing or belongs to an expired Play Session.");
        }
        var previous = s_scope;
        lock (s_missingInputWarningLock)
        {
            if (s_missingInputWarningPlaySession != gameObject.PlaySession)
            {
                s_missingInputWarnings.Clear();
                s_missingInputWarningPlaySession = gameObject.PlaySession;
            }
        }
        s_scope = new InvocationScope(behaviour, gameObject, time, input);
        return new RestoreScope(previous);
    }

    internal static IScriptRuntimeBridge Bridge => s_bridge ??
        throw new RuntimeApiUnavailableException(
            "The SenTwin Script Runtime bridge is not available.");

    internal static InvocationScope Current
    {
        get
        {
            var scope = s_scope ?? throw new RuntimeApiUnavailableException(
                "This API is only available during a SenTwinBehaviour callback.");
            EnsureValid(scope.GameObject);
            return scope;
        }
    }

    internal static bool IsValid(in GameObjectHandle handle) =>
        handle.HasIdentity && (handle.IsPhysicsIdentity
            ? IsCurrentPlay(handle.PlaySession) &&
                s_bridge?.IsPhysicsObjectValid(handle.GameObjectId,
                    handle.PhysicsGeneration, handle.ColliderId) == true
            : s_bridge?.IsHandleValid(handle) == true);

    internal static bool IsCurrentPlay(ulong playSession) =>
        s_scope?.GameObject.PlaySession == playSession;

    internal static void EnsureValid(in GameObjectHandle handle)
    {
        if (!handle.HasIdentity)
        {
            throw new InvalidGameObjectHandleException(
                "GameObjectHandle has no stable GameObjectId, PlaySession, or Generation.");
        }
        if (!IsValid(handle))
        {
            throw new InvalidGameObjectHandleException(
                $"GameObject '{handle.GameObjectId}' is no longer valid for " +
                $"PlaySession {handle.PlaySession}, Generation {handle.Generation}.");
        }
    }

    internal static void ThrowIfFailed(RuntimeApiResult result, string operation)
    {
        if (!result.Success)
        {
            throw new SenTwinApiException(string.IsNullOrWhiteSpace(result.Error)
                ? $"SenTwin Runtime operation '{operation}' failed."
                : result.Error);
        }
    }

    internal static void ReportMissingInputAction(ulong hash, string identity)
    {
        var scope = Current;
        lock (s_missingInputWarningLock)
        {
            if (!s_missingInputWarnings.Add(hash)) return;
        }
        _ = Bridge.EnqueueConsoleMessage(scope.GameObject, ScriptLogLevel.Warning,
            $"Input Action '{identity}' does not exist in the active Input Action asset. " +
            "The query returned a safe default value.");
    }

    internal sealed record InvocationScope(
        SenTwinBehaviour Behaviour,
        GameObjectHandle GameObject,
        RuntimeTickSnapshot Time,
        RuntimeInputSnapshot Input);

    private sealed class RestoreBridge(IScriptRuntimeBridge? previous) : IDisposable
    {
        private IScriptRuntimeBridge? _previous = previous;
        private readonly bool _restoreNull = previous is null;
        private bool _disposed;
        public void Dispose()
        {
            if (_disposed) return;
            Interlocked.Exchange(ref s_bridge,
                _restoreNull ? null : _previous);
            _previous = null;
            _disposed = true;
        }
    }

    private sealed class RestoreScope(InvocationScope? previous) : IDisposable
    {
        private InvocationScope? _previous = previous;
        private bool _disposed;
        public void Dispose()
        {
            if (_disposed) return;
            s_scope = _previous;
            _previous = null;
            _disposed = true;
        }
    }
}

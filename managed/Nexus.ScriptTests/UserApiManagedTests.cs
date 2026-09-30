using System.Reflection;
using Nexus.ScriptCore;
using Nexus.ScriptHost;
using ScriptDebug = Nexus.ScriptCore.Debug;

namespace Nexus.ScriptTests;

internal static class UserApiManagedTests
{
    internal static void Run()
    {
        LifecycleSurfaceIsVirtualAndEmptyByDefault();
        HasNoPublicHandleConstructor();
        DispatchesLifecycleAndReadsSnapshots();
        RejectsExpiredAndDefaultHandles();
        MathValuesRemainBackendNeutral();
        RejectsStaleInputSnapshots();
        InputQueriesUseCompactSnapshotWithoutAllocating();
        MissingActionReturnsSafeValueAndWarnsOnce();
    }

    private static unsafe void LifecycleSurfaceIsVirtualAndEmptyByDefault()
    {
        string[] names = ["Awake", "OnEnable", "Start", "FixedUpdate",
            "Update", "LateUpdate", "OnDisable", "OnDestroy"];
        foreach (var name in names)
        {
            var method = typeof(NexusBehaviour).GetMethod(name,
                BindingFlags.Public | BindingFlags.Instance,
                binder: null, types: Type.EmptyTypes, modifiers: null);
            Require(method is { IsVirtual: true, IsAbstract: false } &&
                method.ReturnType == typeof(void),
                $"NexusBehaviour.{name} is not a virtual empty callback.");
        }
        var bridge = new TestRuntimeBridge();
        using var installed = ScriptRuntimeApi.InstallBridge(bridge);
        var behavior = new EmptyBehaviour();
        var handle = new GameObjectHandle("empty", 1, 1);
        var input = new RuntimeInputSnapshot(1, 1, 1, 1, 1,
            null, 0, false, Vector2.Zero);
        foreach (var callback in Enum.GetValues<ScriptLifecycleCallback>())
            ScriptTypeCatalog.InvokeUserApi(behavior, callback, handle,
                default, input);
    }

    private static void HasNoPublicHandleConstructor()
    {
        Require(typeof(GameObjectHandle).GetConstructors(
                BindingFlags.Public | BindingFlags.Instance).Length == 0,
            "GameObjectHandle exposed a public constructor.");
        Require(typeof(TransformHandle).GetConstructors(
                BindingFlags.Public | BindingFlags.Instance).Length == 0,
            "TransformHandle exposed a public constructor.");
    }

    private static unsafe void DispatchesLifecycleAndReadsSnapshots()
    {
        var bridge = new TestRuntimeBridge
        {
            Transform = new TransformSnapshot(
                new Vector3(1, 2, 3), Quaternion.Identity, Vector3.One),
        };
        using var installed = ScriptRuntimeApi.InstallBridge(bridge);
        var handle = new GameObjectHandle("game-object-稳定-id", 14, 9);
        var time = new RuntimeTickSnapshot(0.25f, 0.02f, 12.5, 77);
        InputActionStateSnapshot* states = stackalloc InputActionStateSnapshot[3];
        states[0] = ActionState("action.jump", "Gameplay/Jump", 0,
            InputActionStateFlags.Pressed | InputActionStateFlags.PressedThisFrame,
            1.0f, 0.0f);
        states[1] = ActionState("action.move", "Gameplay/Move", 1,
            InputActionStateFlags.Pressed, -1.0f, 0.5f);
        states[2] = ActionState("action.throttle", "Gameplay/Throttle", 2,
            InputActionStateFlags.Pressed, 0.75f, 0.0f);
        var input = new RuntimeInputSnapshot(11, 14, 3, 88, 5,
            states, 3, true, new Vector2(-1, 0.5f));
        var behaviour = new UserApiProbe();

        foreach (var callback in Enum.GetValues<ScriptLifecycleCallback>())
        {
            ScriptTypeCatalog.InvokeUserApi(
                behaviour, callback, handle, time, input);
        }

        Require(string.Join(',', behaviour.Trace) ==
            "Awake,Enable,Start,FixedUpdate,Update,LateUpdate,Disable,Destroy",
            "NexusBehaviour lifecycle dispatch order is incorrect.");
        Require(behaviour.ObservedDeltaTime == 0.25f &&
            behaviour.ObservedFixedDeltaTime == 0.02f &&
            behaviour.ObservedElapsedTime == 12.5 &&
            behaviour.ObservedTick == 77,
            "Time did not read the Runtime Tick snapshot.");
        Require(behaviour.ObservedFocused &&
            behaviour.ObservedMoveAxis == new Vector2(-1, 0.5f) &&
            behaviour.ObservedInputSequence == 88,
            "Input did not read the current frame snapshot.");
        Require(behaviour.ObservedJump && behaviour.ObservedJumpEdge &&
            behaviour.ObservedMove == new Vector2(-1, 0.5f) &&
            behaviour.ObservedThrottle == 0.75f &&
            behaviour.ObservedJumpByReference,
            "Input Action queries did not read the compact snapshot.");
        Require(bridge.MutationCount == 1 &&
            bridge.Transform.Position == new Vector3(4, 5, 6),
            "Transform write did not submit a Runtime Mutation.");
        Require(bridge.Messages.Count == 1 &&
            bridge.Messages[0] == (ScriptLogLevel.Info, "中文日志"),
            "Debug.Log did not enqueue the Console message.");
        Require(behaviour.GameObject.GameObjectId == "game-object-稳定-id" &&
            behaviour.GameObject.PlaySession == 14 &&
            behaviour.GameObject.Generation == 9,
            "GameObjectHandle did not preserve stable identity fields.");
    }

    private static void RejectsExpiredAndDefaultHandles()
    {
        var bridge = new TestRuntimeBridge();
        using var installed = ScriptRuntimeApi.InstallBridge(bridge);
        var valid = new GameObjectHandle("object", 3, 2);
        Require(valid.IsValid, "Valid Handle was rejected.");
        bridge.Valid = false;
        Require(!valid.IsValid, "Expired Handle remained valid.");
        RequireThrows<InvalidGameObjectHandleException>(
            () => _ = valid.Transform,
            "Expired GameObjectHandle did not produce a clear exception.");
        RequireThrows<InvalidGameObjectHandleException>(
            () => _ = default(GameObjectHandle).Transform,
            "Default GameObjectHandle did not produce a clear exception.");
        RequireThrows<RuntimeApiUnavailableException>(
            () => _ = Time.DeltaTime,
            "Time was readable outside a Runtime callback.");
        Require(bridge.MutationCount == 0,
            "Invalid Handle reached the Runtime Mutation bridge.");
    }

    private static void MathValuesRemainBackendNeutral()
    {
        Require(new Vector3(1, 2, 3) + new Vector3(4, 5, 6) ==
                new Vector3(5, 7, 9) &&
            new Vector2(3, 4).Length == 5.0f &&
            Quaternion.Identity.W == 1.0f && Color.White.A == 1.0f,
            "ScriptCore math value behavior is incorrect.");
        Require(typeof(NexusBehaviour).Assembly.GetReferencedAssemblies().All(
                assembly => !assembly.Name!.Contains("Vulkan", StringComparison.OrdinalIgnoreCase) &&
                    !assembly.Name.Contains("Renderer", StringComparison.OrdinalIgnoreCase) &&
                    !assembly.Name.Contains("Editor", StringComparison.OrdinalIgnoreCase)),
            "ScriptCore references an internal rendering or Editor assembly.");
    }

    private static unsafe void RejectsStaleInputSnapshots()
    {
        var bridge = new TestRuntimeBridge();
        using var installed = ScriptRuntimeApi.InstallBridge(bridge);
        var behavior = new EmptyBehaviour();
        var handle = new GameObjectHandle("stale", 7, 1);
        var stale = new RuntimeInputSnapshot(1, 6, 1, 1, 1,
            null, 0, false, Vector2.Zero);
        RequireThrows<StaleInputSnapshotException>(() =>
            ScriptTypeCatalog.InvokeUserApi(behavior,
                ScriptLifecycleCallback.Update, handle, default, stale),
            "An expired Play Session input snapshot was accepted.");
        RequireThrows<RuntimeApiUnavailableException>(
            () => _ = Input.IsPressed("Gameplay/Jump"),
            "Input was readable outside a NexusBehaviour callback.");
    }

    private static unsafe void InputQueriesUseCompactSnapshotWithoutAllocating()
    {
        var bridge = new TestRuntimeBridge();
        using var installed = ScriptRuntimeApi.InstallBridge(bridge);
        InputActionStateSnapshot* states = stackalloc InputActionStateSnapshot[1];
        states[0] = ActionState("action.jump", "Gameplay/Jump", 0,
            InputActionStateFlags.Pressed, 1.0f, 0.0f);
        var snapshot = new RuntimeInputSnapshot(1, 9, 1, 1, 1,
            states, 1, true, Vector2.Zero);
        var behavior = new AllocationProbe();
        var handle = new GameObjectHandle("allocation", 9, 1);
        ScriptTypeCatalog.InvokeUserApi(behavior, ScriptLifecycleCallback.Update,
            handle, default, snapshot); // JIT warm-up.
        behavior.Measure = true;
        ScriptTypeCatalog.InvokeUserApi(behavior, ScriptLifecycleCallback.Update,
            handle, default, snapshot);
        Require(behavior.AllocatedBytes == 0,
            $"Input Action hot path allocated {behavior.AllocatedBytes} bytes.");
    }

    private static unsafe void MissingActionReturnsSafeValueAndWarnsOnce()
    {
        var bridge = new TestRuntimeBridge();
        using var installed = ScriptRuntimeApi.InstallBridge(bridge);
        var snapshot = new RuntimeInputSnapshot(1, 21, 1, 1, 1,
            null, 0, true, Vector2.Zero);
        var behavior = new MissingInputProbe();
        var handle = new GameObjectHandle("missing-input", 21, 1);
        ScriptTypeCatalog.InvokeUserApi(behavior, ScriptLifecycleCallback.Update,
            handle, default, snapshot);
        Require(!behavior.Pressed && behavior.Axis == Vector2.Zero,
            "Missing Input Action did not return safe default values.");
        Require(bridge.Messages.Count == 1 &&
            bridge.Messages[0].Level == ScriptLogLevel.Warning,
            "Repeated missing Input Action queries were not folded to one warning.");
    }

    private static InputActionStateSnapshot ActionState(
        string uuid, string name, uint runtimeIndex,
        InputActionStateFlags flags, float x, float y) => new()
    {
        RuntimeIndex = runtimeIndex,
        Flags = flags,
        ActionUuidHash = Input.StableIdentifierHash(uuid),
        ActionNameHash = Input.StableIdentifierHash(name),
        ValueX = x,
        ValueY = y,
    };

    private static void RequireThrows<TException>(Action action, string message)
        where TException : Exception
    {
        try
        {
            action();
        }
        catch (TException)
        {
            return;
        }
        throw new InvalidOperationException(message);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    [ScriptTypeId("tests.user-api")]
    private sealed class UserApiProbe : NexusBehaviour
    {
        internal List<string> Trace { get; } = [];
        internal float ObservedDeltaTime { get; private set; }
        internal float ObservedFixedDeltaTime { get; private set; }
        internal double ObservedElapsedTime { get; private set; }
        internal ulong ObservedTick { get; private set; }
        internal bool ObservedFocused { get; private set; }
        internal Vector2 ObservedMoveAxis { get; private set; }
        internal ulong ObservedInputSequence { get; private set; }
        internal bool ObservedJump { get; private set; }
        internal bool ObservedJumpEdge { get; private set; }
        internal bool ObservedJumpByReference { get; private set; }
        internal Vector2 ObservedMove { get; private set; }
        internal float ObservedThrottle { get; private set; }

        public override void Awake()
        {
            Trace.Add("Awake");
            ObservedDeltaTime = Time.DeltaTime;
            ObservedFixedDeltaTime = Time.FixedDeltaTime;
            ObservedElapsedTime = Time.ElapsedTime;
            ObservedTick = Time.Tick;
#pragma warning disable CS0618 // Explicitly verify the short-term compatibility adapter.
            ObservedFocused = Input.GameViewFocused;
            ObservedMoveAxis = Input.MoveAxis;
#pragma warning restore CS0618
            ObservedInputSequence = Input.Sequence;
            ObservedJump = Input.IsPressed("Gameplay/Jump");
            ObservedJumpEdge = Input.WasPressedThisFrame("Gameplay/Jump");
            ObservedMove = Input.ReadVector2("Gameplay/Move");
            ObservedThrottle = Input.ReadFloat("Gameplay/Throttle");
            ObservedJumpByReference = Input.IsPressed(
                new InputActionReference("action.jump"));
            Transform.Position = new Vector3(4, 5, 6);
            ScriptDebug.Log("中文日志");
        }

        public override void OnEnable() => Trace.Add("Enable");
        public override void Start() => Trace.Add("Start");
        public override void FixedUpdate() => Trace.Add("FixedUpdate");
        public override void Update() => Trace.Add("Update");
        public override void LateUpdate() => Trace.Add("LateUpdate");
        public override void OnDisable() => Trace.Add("Disable");
        public override void OnDestroy() => Trace.Add("Destroy");
    }

    private sealed class EmptyBehaviour : NexusBehaviour { }

    private sealed class AllocationProbe : NexusBehaviour
    {
        internal bool Measure { get; set; }
        internal long AllocatedBytes { get; private set; }
        public override void Update()
        {
            long before = GC.GetAllocatedBytesForCurrentThread();
            bool pressed = false;
            for (int index = 0; index < 10_000; ++index)
                pressed ^= Input.IsPressed("Gameplay/Jump");
            long after = GC.GetAllocatedBytesForCurrentThread();
            GC.KeepAlive(pressed);
            if (Measure) AllocatedBytes = after - before;
        }
    }

    private sealed class MissingInputProbe : NexusBehaviour
    {
        internal bool Pressed { get; private set; }
        internal Vector2 Axis { get; private set; }
        public override void Update()
        {
            Pressed = Input.IsPressed("Gameplay/DoesNotExist");
            _ = Input.IsPressed("Gameplay/DoesNotExist");
            Axis = Input.ReadVector2("Gameplay/DoesNotExist");
        }
    }

    private sealed class TestRuntimeBridge : IScriptRuntimeBridge
    {
        internal bool Valid { get; set; } = true;
        internal TransformSnapshot Transform { get; set; } = TransformSnapshot.Identity;
        internal int MutationCount { get; private set; }
        internal List<(ScriptLogLevel Level, string Message)> Messages { get; } = [];

        public bool IsHandleValid(in GameObjectHandle handle) =>
            Valid && handle.GameObjectId.Length > 0 &&
            handle.PlaySession != 0 && handle.Generation != 0;

        public RuntimeApiResult ReadLocalTransform(
            in GameObjectHandle handle,
            out TransformSnapshot transform)
        {
            transform = Transform;
            return Valid ? RuntimeApiResult.Ok : RuntimeApiResult.Fail("expired");
        }

        public RuntimeApiResult SubmitTransformMutation(
            in GameObjectHandle handle,
            in TransformMutation mutation)
        {
            if (!Valid) return RuntimeApiResult.Fail("expired");
            Transform = Transform with
            {
                Position = mutation.Position ?? Transform.Position,
                Rotation = mutation.Rotation ?? Transform.Rotation,
                Scale = mutation.Scale ?? Transform.Scale,
            };
            ++MutationCount;
            return RuntimeApiResult.Ok;
        }

        public RuntimeApiResult EnqueueConsoleMessage(
            in GameObjectHandle handle,
            ScriptLogLevel level,
            string message)
        {
            if (!Valid) return RuntimeApiResult.Fail("expired");
            Messages.Add((level, message));
            return RuntimeApiResult.Ok;
        }
    }
}

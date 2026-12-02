using System.Reflection;
using SenTwin.ScriptCore;
using SenTwin.ScriptHost;
using ScriptDebug = SenTwin.ScriptCore.Debug;

namespace SenTwin.ScriptTests;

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
        RigidbodyCommandsAndExpiredGeneration();
        PhysicsContactDispatchAndExceptionIsolation();
        RuntimeUiClickSubscriptionsAndMutations();
        SceneSwitchUnsupportedAndScope();
    }

    private static unsafe void SceneSwitchUnsupportedAndScope() {
        bool rejected=false;try{_ = SceneManager.Status;}catch(RuntimeApiUnavailableException){rejected=true;}
        Require(rejected,"Scene API escaped the callback scope.");
        using var installed=ScriptRuntimeApi.InstallBridge(new TestRuntimeBridge());
        var probe=new SceneSwitchUnsupportedProbe();
        ScriptTypeCatalog.InvokeUserApi(probe,ScriptLifecycleCallback.Update,new GameObjectHandle("scene-caller",1,1),
            default,new RuntimeInputSnapshot(1,1,1,1,1,null,0,false,Vector2.Zero));
        Require(!typeof(GameObjectHandle).GetConstructors().Any(),"Request ID must not grant an object handle constructor.");
    }

    private static unsafe void LifecycleSurfaceIsVirtualAndEmptyByDefault()
    {
        string[] names = ["Awake", "OnEnable", "Start", "FixedUpdate",
            "Update", "LateUpdate", "OnDisable", "OnDestroy"];
        foreach (var name in names)
        {
            var method = typeof(SenTwinBehaviour).GetMethod(name,
                BindingFlags.Public | BindingFlags.Instance,
                binder: null, types: Type.EmptyTypes, modifiers: null);
            Require(method is { IsVirtual: true, IsAbstract: false } &&
                method.ReturnType == typeof(void),
                $"SenTwinBehaviour.{name} is not a virtual empty callback.");
        }
        var bridge = new TestRuntimeBridge();
        using var installed = ScriptRuntimeApi.InstallBridge(bridge);
        var behavior = new EmptyBehaviour();
        var handle = new GameObjectHandle("empty", 1, 1);
        var input = new RuntimeInputSnapshot(1, 1, 1, 1, 1,
            null, 0, false, Vector2.Zero);
        foreach (var callback in Enum.GetValues<ScriptLifecycleCallback>()
                     .Where(value => value <= ScriptLifecycleCallback.Destroy))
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

        foreach (var callback in Enum.GetValues<ScriptLifecycleCallback>()
                     .Where(value => value <= ScriptLifecycleCallback.Destroy))
        {
            ScriptTypeCatalog.InvokeUserApi(
                behaviour, callback, handle, time, input);
        }

        Require(string.Join(',', behaviour.Trace) ==
            "Awake,Enable,Start,FixedUpdate,Update,LateUpdate,Disable,Destroy",
            "SenTwinBehaviour lifecycle dispatch order is incorrect.");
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
        Require(typeof(SenTwinBehaviour).Assembly.GetReferencedAssemblies().All(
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
            "Input was readable outside a SenTwinBehaviour callback.");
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
    private sealed class UserApiProbe : SenTwinBehaviour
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

    private static unsafe void RigidbodyCommandsAndExpiredGeneration()
    {
        var bridge = new TestRuntimeBridge();
        using var installed = ScriptRuntimeApi.InstallBridge(bridge);
        var handle = new GameObjectHandle("physics-object", 42, 7);
        var behavior = new EmptyBehaviour();
        var input = new RuntimeInputSnapshot(1, 42, 1, 1, 1,
            null, 0, false, Vector2.Zero);
        using (behavior.EnterCallback(handle, default, input))
        {
            Require(handle.TryGetRigidbody(out var body) && body.IsValid,
                "Rigidbody lookup should use the stable GameObject identity.");
            Require(body.Mass == 2.0f && body.UseGravity,
                "Rigidbody snapshot was not read.");
            body.AddForce(new Vector3(1, 2, 3), ForceMode.Impulse);
            body.AddTorque(Vector3.Up, ForceMode.VelocityChange);
            body.LinearVelocity = new Vector3(4, 5, 6);
            body.UseGravity = false;
            Require(bridge.PhysicsCommands.Count == 4 &&
                bridge.PhysicsCommands[0].ForceMode == ForceMode.Impulse &&
                bridge.PhysicsCommands[1].ForceMode == ForceMode.VelocityChange,
                "ForceMode/velocity/property commands were not forwarded.");
            Require(Physics.Raycast(Vector3.Zero, Vector3.Forward,
                out var hit) && hit.Collider.ColliderId == 12 &&
                hit.GameObject.GameObjectId == "other" && hit.GameObject.IsValid,
                "Physics Raycast did not return a stable Collider identity.");
            Require(Physics.Raycast(Vector3.Zero, Vector3.Forward,
                out hit, 20.0f, LayerMask.Only(5),
                QueryTriggerInteraction.Ignore) &&
                bridge.LastRaycastLayerMask.Bits == (1u << 5) &&
                bridge.LastRaycastTriggerInteraction == QueryTriggerInteraction.Ignore &&
                hit.GameObjectId == "other" && !hit.IsTrigger,
                "LayerMask or Trigger policy was not forwarded to the bridge.");
            bridge.PhysicsGeneration++;
            Require(!hit.GameObject.IsValid && !hit.Collider.IsValid,
                "Old Raycast hit remained valid after PhysicsGeneration changed.");
            Require(!body.IsValid,
                "Old Rigidbody remained valid after PhysicsGeneration changed.");
            RequireThrows<InvalidGameObjectHandleException>(() => body.WakeUp(),
                "Expired Rigidbody command was not rejected.");
        }
        bridge.Valid = false;
        Require(!handle.IsValid, "Stopped Play handle remained valid.");
    }

    private static unsafe void PhysicsContactDispatchAndExceptionIsolation()
    {
        var bridge = new TestRuntimeBridge();
        using var installed = ScriptRuntimeApi.InstallBridge(bridge);
        var handle = new GameObjectHandle("physics-object", 42, 7);
        var input = new RuntimeInputSnapshot(1, 42, 1, 1, 1,
            null, 0, false, Vector2.Zero);
        var other = new Collider("other", 12, 42, bridge.PhysicsGeneration);
        var collision = new Collision(other, Vector3.Zero,
            Vector3.Up, Vector3.Forward);
        var failed = new FailingContactBehaviour();
        RequireThrows<InvalidOperationException>(() =>
            ScriptTypeCatalog.InvokeUserApi(failed,
                ScriptLifecycleCallback.CollisionEnter, handle, default,
                input, collision, other),
            "Collision callback exception did not remain isolated at the invocation boundary.");
        var healthy = new ContactProbeBehaviour();
        ScriptTypeCatalog.InvokeUserApi(healthy,
            ScriptLifecycleCallback.CollisionEnter, handle, default,
            input, collision, other);
        ScriptTypeCatalog.InvokeUserApi(healthy,
            ScriptLifecycleCallback.TriggerStay, handle, default,
            input, collision, other);
        Require(healthy.CollisionCount == 1 && healthy.TriggerCount == 1,
            "Healthy Behavior did not receive contact callbacks after another failed.");
    }

    private sealed class ContactProbeBehaviour : SenTwinBehaviour
    {
        internal int CollisionCount, TriggerCount;
        public override void OnCollisionEnter(Collision collision) => CollisionCount++;
        public override void OnTriggerStay(Collider other) => TriggerCount++;
    }

    private static unsafe void RuntimeUiClickSubscriptionsAndMutations()
    {
        var bridge = new TestRuntimeBridge();
        using var installed = ScriptRuntimeApi.InstallBridge(bridge);
        var behavior = new UiProbeBehaviour();
        var handle = new GameObjectHandle("script-owner", 41, 1);
        var input = new RuntimeInputSnapshot(1, 41, 1, 1, 1,
            null, 0, true, Vector2.Zero);
        ScriptTypeCatalog.InvokeUserApi(behavior, ScriptLifecycleCallback.Enable,
            handle, default, input);
        ScriptTypeCatalog.InvokeUserApi(behavior, ScriptLifecycleCallback.UIButtonClick,
            handle, default, input, uiClickTarget: "button-A");
        Require(behavior.Clicks == 1 && bridge.UiMutations.Count == 3,
            "One Button Click must invoke one subscribed callback and queue three UI changes.");
        Require(bridge.UiMutations[0].Target == "label" &&
            bridge.UiMutations[1].Target == "image" &&
            bridge.UiMutations[2].Target == "button-A",
            "UI mutations lost their stable target identity.");
        ScriptTypeCatalog.InvokeUserApi(behavior, ScriptLifecycleCallback.UIButtonClick,
            handle, default, input, uiClickTarget: "button-B");
        Require(behavior.Clicks == 1, "A different Button must not invoke the subscription.");
        ScriptTypeCatalog.InvokeUserApi(behavior, ScriptLifecycleCallback.Disable,
            handle, default, input);
        ScriptTypeCatalog.InvokeUserApi(behavior, ScriptLifecycleCallback.UIButtonClick,
            handle, default, input, uiClickTarget: "button-A");
        Require(behavior.Clicks == 1, "Disable must clear Button subscriptions.");
        ScriptTypeCatalog.InvokeUserApi(behavior, ScriptLifecycleCallback.Enable,
            handle, default, input);
        ScriptTypeCatalog.InvokeUserApi(behavior, ScriptLifecycleCallback.UIButtonClick,
            handle, default, input, uiClickTarget: "button-A");
        Require(behavior.Clicks == 2, "Re-enable must allow a fresh subscription.");
        ScriptTypeCatalog.InvokeUserApi(behavior, ScriptLifecycleCallback.Destroy,
            handle, default, input);
        ScriptTypeCatalog.InvokeUserApi(behavior, ScriptLifecycleCallback.UIButtonClick,
            handle, default, input, uiClickTarget: "button-A");
        Require(behavior.Clicks == 2, "Destroy must clear Button subscriptions.");
        var nextSessionInput = new RuntimeInputSnapshot(1, 42, 1, 1, 1,
            null, 0, true, Vector2.Zero);
        var oldReference = new StaleUiReferenceProbe { Button = behavior.LastButton };
        RequireThrows<InvalidGameObjectHandleException>(() =>
            ScriptTypeCatalog.InvokeUserApi(oldReference,
                ScriptLifecycleCallback.Update,
                new GameObjectHandle("new-scene-script", 42, 1), default,
                nextSessionInput),
            "A Button reference from an earlier Play Session reached a new Scene.");
    }

    private sealed class UiProbeBehaviour : SenTwinBehaviour
    {
        internal int Clicks;
        internal UIButtonRef LastButton;
        public override void OnEnable()
        {
            LastButton = RuntimeUI.Button("button-A");
            LastButton.SubscribeClick(OnClick);
            LastButton.SubscribeClick(OnClick);
        }
        private void OnClick()
        {
            ++Clicks;
            RuntimeUI.Text("label").SetText("clicked");
            RuntimeUI.Image("image").SetColor(Color.Red);
            RuntimeUI.Button("button-A").SetInteractable(false);
        }
    }

    private sealed class StaleUiReferenceProbe : SenTwinBehaviour
    {
        internal UIButtonRef Button;
        public override void Update() => Button.SetInteractable(true);
    }

    private sealed class FailingContactBehaviour : SenTwinBehaviour
    {
        public override void OnCollisionEnter(Collision collision) =>
            throw new InvalidOperationException("contact probe");
    }

    private sealed class EmptyBehaviour : SenTwinBehaviour { }

    private sealed class AllocationProbe : SenTwinBehaviour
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

    private sealed class MissingInputProbe : SenTwinBehaviour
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
        internal List<(string Target, string Property)> UiMutations { get; } = [];
        public RuntimeApiResult SubmitUiMutation(in GameObjectHandle caller,
            string targetId, string property, object value)
        {
            if (!Valid) return RuntimeApiResult.Fail("expired");
            UiMutations.Add((targetId, property));
            return RuntimeApiResult.Ok;
        }
        internal bool Valid { get; set; } = true;
        internal ulong PhysicsGeneration { get; set; } = 9;
        internal List<PhysicsCommand> PhysicsCommands { get; } = [];
        internal TransformSnapshot Transform { get; set; } = TransformSnapshot.Identity;
        internal int MutationCount { get; private set; }
        internal List<(ScriptLogLevel Level, string Message)> Messages { get; } = [];

        public bool IsHandleValid(in GameObjectHandle handle) =>
            Valid && handle.GameObjectId.Length > 0 &&
            handle.PlaySession != 0 && handle.Generation != 0;

        public RuntimeApiResult ReadRigidbody(in GameObjectHandle handle,
            out RigidbodySnapshot snapshot)
        {
            snapshot = new RigidbodySnapshot(PhysicsGeneration, 12, 2.0f,
                true, false, Vector3.Zero, Vector3.Zero);
            return Valid ? RuntimeApiResult.Ok : RuntimeApiResult.Fail("expired");
        }
        public RuntimeApiResult SubmitPhysicsCommand(in GameObjectHandle handle,
            in PhysicsCommand command)
        {
            if (!Valid || command.PhysicsGeneration != PhysicsGeneration)
                return RuntimeApiResult.Fail("expired");
            PhysicsCommands.Add(command);
            return RuntimeApiResult.Ok;
        }
        public RuntimeApiResult PhysicsRaycast(in GameObjectHandle handle,
            ulong physicsGeneration, Vector3 origin, Vector3 direction,
            float maxDistance, LayerMask layerMask,
            QueryTriggerInteraction triggerInteraction,
            out PhysicsRaycastSnapshot hit)
        {
            LastRaycastLayerMask = layerMask;
            LastRaycastTriggerInteraction = triggerInteraction;
            hit = new PhysicsRaycastSnapshot("other", 12, PhysicsGeneration,
                Vector3.Forward, Vector3.Up, 1.0f, false);
            return Valid ? RuntimeApiResult.Ok : RuntimeApiResult.Fail("expired");
        }
        public LayerMask LastRaycastLayerMask { get; private set; }
        public QueryTriggerInteraction LastRaycastTriggerInteraction { get; private set; }
        public bool IsPhysicsObjectValid(string gameObjectId,
            ulong physicsGeneration, ulong colliderId) => Valid &&
            physicsGeneration == PhysicsGeneration && colliderId == 12;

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

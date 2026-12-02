using System.Reflection;
using System.Runtime.InteropServices;
using SenTwin.ScriptCore;
using SenTwin.ScriptHost;

namespace SenTwin.ScriptTests;

internal static class Program
{
    private static int Main()
    {
        try
        {
            DiscoversAndCreatesScriptTypes();
            DispatchesLifecycleInRequestedOrder();
            ValidatesNativeManagedBridgeLayout();
            RejectsIncompatibleNativeManagedBridgeVersion();
            VerifiesCollectibleScriptLoadContexts();
            UserApiManagedTests.Run();
            MockAccountTests.Run();
            Require(!RuntimeCamera.TryGetGameCamera(out var noCamera,out var noScope) &&
                noScope==CoordinateQueryStatus.ScopeExpired && noCamera==default,"camera query outside callback must fail safely");
            ScriptCompilerManagedTests.RunAsync().GetAwaiter().GetResult();
            Console.WriteLine("SenTwin managed tests passed.");
            return 0;
        }
        catch (Exception exception)
        {
            Console.Error.WriteLine(exception);
            return 1;
        }
    }

    private static void DiscoversAndCreatesScriptTypes()
    {
        var types = ScriptTypeCatalog.Discover(Assembly.GetExecutingAssembly());
        if (!types.TryGetValue("tests.lifecycle", out var descriptor))
        {
            throw new InvalidOperationException("Attributed script type was not discovered.");
        }
        Require(descriptor.TypeName.EndsWith(nameof(LifecycleProbe), StringComparison.Ordinal),
            "Discovered script type has the wrong identity.");
        Require(ScriptTypeCatalog.CreateInstance(descriptor) is LifecycleProbe,
            "Discovered script type could not be created.");
    }

    private static void DispatchesLifecycleInRequestedOrder()
    {
        var script = new LifecycleProbe();
        var context = new ScriptExecutionContext(new EntityHandle(7, 3), 0.25f, 0.02f);
        foreach (var callback in Enum.GetValues<ScriptLifecycleCallback>()
                     .Where(value => value <= ScriptLifecycleCallback.Destroy))
        {
            ScriptTypeCatalog.Invoke(script, callback, context);
        }

        const string expected =
            "Awake,Enable,Start,FixedUpdate,Update,LateUpdate,Disable,Destroy";
        Require(string.Join(',', script.Trace) == expected,
            "Lifecycle dispatch order did not match RuntimeBehaviorWorld callbacks.");
        Require(script.LastEntity == context.Entity,
            "Lifecycle context did not preserve the entity handle.");
    }

    private static unsafe void ValidatesNativeManagedBridgeLayout()
    {
        Require(NativeEntryPoints.HostAbiVersion ==
                (int)NativeManagedBridge.AbiVersion,
            "ScriptHost entry-point ABI drifted from NativeManagedBridge ABI.");
        Require(ScriptApi.Version == NativeManagedBridge.AbiVersion,
            "Published Script API version drifted from the native/managed bridge contract.");
        Require(sizeof(NativeManagedBridge.Utf8StringView) == 24,
            "Managed UTF-8 view layout changed.");
        Require(sizeof(NativeManagedBridge.NativeHandle) == 24,
            "Managed Handle + Generation layout changed.");
        Require(sizeof(NativeManagedBridge.BridgeError) == 528,
            "Managed structured error layout changed.");
        Require(sizeof(InputActionStateSnapshot) == 32,
            "Managed input action state layout changed.");
        Require(sizeof(NativeManagedBridge.InputActionSnapshotView) == 72,
            "Managed input action snapshot view layout changed.");
        Require(sizeof(NativeManagedBridge.ManagedRigidbodySnapshot) == 56,
            "Managed Rigidbody snapshot layout changed.");
        Require(sizeof(NativeManagedBridge.ManagedPhysicsCommand) == 48,
            "Managed Physics command layout changed.");
        Require(sizeof(NativeManagedBridge.ManagedRaycastQuery) == 56,
            "Managed Raycast query layout changed.");
        Require(sizeof(NativeManagedBridge.ManagedRaycastHit) == 88 &&
                sizeof(NativeManagedBridge.ManagedContactSnapshot) == 120,
            "Managed Physics event/result layout changed.");
        Require(Marshal.OffsetOf<NativeManagedBridge.ManagedContactSnapshot>(
                nameof(NativeManagedBridge.ManagedContactSnapshot.GameObjectA)).ToInt64() == 16 &&
                Marshal.OffsetOf<NativeManagedBridge.ManagedContactSnapshot>(
                nameof(NativeManagedBridge.ManagedContactSnapshot.ColliderA)).ToInt64() == 64 &&
                Marshal.OffsetOf<NativeManagedBridge.ManagedRaycastHit>(
                nameof(NativeManagedBridge.ManagedRaycastHit.GameObjectId)).ToInt64() == 24,
            "Managed Physics ABI field offsets changed.");
        Require(Marshal.OffsetOf<NativeManagedBridge.Utf8StringView>(
                nameof(NativeManagedBridge.Utf8StringView.Data)).ToInt64() == 8,
            "Managed UTF-8 Data offset changed.");
        Require(Marshal.OffsetOf<NativeManagedBridge.NativeHandle>(
                nameof(NativeManagedBridge.NativeHandle.Generation)).ToInt64() == 16,
            "Managed Handle Generation offset changed.");
        Require(Marshal.OffsetOf<NativeManagedBridge.NativeCallbackTable>(
                nameof(NativeManagedBridge.NativeCallbackTable.BridgeHandle)).ToInt64() == 8,
            "Managed callback table header layout changed.");
        Require(sizeof(NativeManagedBridge.NativeCallbackTable)==128&&Marshal.OffsetOf<NativeManagedBridge.NativeCallbackTable>(
            nameof(NativeManagedBridge.NativeCallbackTable.ReadInputField)).ToInt64()==96,"InputField callback ABI layout changed.");
        Require(sizeof(NativeManagedBridge.SceneSwitchRequest)==48 && sizeof(NativeManagedBridge.SceneSwitchResponse)==832 &&
            Marshal.OffsetOf<NativeManagedBridge.SceneSwitchResponse>(nameof(NativeManagedBridge.SceneSwitchResponse.TargetUuid)).ToInt64()==64 &&
            Marshal.OffsetOf<NativeManagedBridge.NativeCallbackTable>(nameof(NativeManagedBridge.NativeCallbackTable.SceneSwitch)).ToInt64()==120,
            "Scene switch ABI layout mismatch.");
        Require(sizeof(NativeManagedBridge.CameraToken)==152 && sizeof(NativeManagedBridge.CoordinateRequest)==216 &&
            sizeof(NativeManagedBridge.CoordinateResponse)==208 && Marshal.OffsetOf<NativeManagedBridge.NativeCallbackTable>(
                nameof(NativeManagedBridge.NativeCallbackTable.CoordinateQuery)).ToInt64()==104,"Coordinate query ABI layout changed.");
        Require(NativeManagedBridge.AbiVersion==9 && sizeof(NativeManagedBridge.LocalLightToken)==168 &&
            sizeof(NativeManagedBridge.LocalLightRequest)==200 && sizeof(NativeManagedBridge.LocalLightResponse)==216 &&
            Marshal.OffsetOf<NativeManagedBridge.LocalLightToken>(nameof(NativeManagedBridge.LocalLightToken.ObjectId)).ToInt64()==40 &&
            Marshal.OffsetOf<NativeManagedBridge.LocalLightResponse>(nameof(NativeManagedBridge.LocalLightResponse.R)).ToInt64()==184 &&
            Marshal.OffsetOf<NativeManagedBridge.NativeCallbackTable>(nameof(NativeManagedBridge.NativeCallbackTable.LocalLightQuery)).ToInt64()==112,
            "Local light ABI version/layout mismatch.");
        Require(Marshal.OffsetOf<InputActionStateSnapshot>(
                nameof(InputActionStateSnapshot.ActionUuidHash)).ToInt64() == 8 &&
            Marshal.OffsetOf<NativeManagedBridge.InputActionSnapshotView>(
                nameof(NativeManagedBridge.InputActionSnapshotView.States)).ToInt64() == 48,
            "Managed input snapshot ABI offsets changed.");
    }

    private static unsafe void RejectsIncompatibleNativeManagedBridgeVersion()
    {
        NativeManagedBridge.NativeCallbackTable callbacks = default;
        callbacks.Size = (uint)sizeof(NativeManagedBridge.NativeCallbackTable);
        callbacks.AbiVersion = NativeManagedBridge.AbiVersion + 1;
        callbacks.BridgeHandle.Size =
            (uint)sizeof(NativeManagedBridge.NativeHandle);
        callbacks.BridgeHandle.AbiVersion = callbacks.AbiVersion;
        NativeManagedBridge.ManagedExportTable exports = default;
        exports.Size = (uint)sizeof(NativeManagedBridge.ManagedExportTable);
        exports.AbiVersion = callbacks.AbiVersion;
        NativeManagedBridge.BridgeError error = default;

        int status = NativeManagedBridge.Initialize(
            &callbacks, &exports, &error);
        Require(status ==
                (int)NativeManagedBridge.Status.AbiVersionMismatch,
            "Managed bridge accepted an incompatible ABI version.");
        Require(error.Code ==
                (int)NativeManagedBridge.Status.AbiVersionMismatch,
            "Managed bridge version error was not structured.");
    }

    private static SenTwinBehaviour? s_staticEventLeakSimulation;

    private static void VerifiesCollectibleScriptLoadContexts()
    {
        using (var session = ScriptAssemblyLoadSession.Load(
                   Assembly.GetExecutingAssembly().Location))
        {
            bool callbackDetached = false;
            session.RegisterUnloadCleanup(() => callbackDetached = true);
            session.RegisterBackgroundTask(Task.Delay(
                Timeout.InfiniteTimeSpan, session.UnloadCancellation));
            CreateAndReleaseLoadedInstance(session);
            var unloaded = session.UnloadAndVerify();
            Require(unloaded.Success && unloaded.LoadContextCollected &&
                    callbackDetached,
                $"Collectible script context was not reclaimed: {unloaded.Diagnostic}");
        }

        using (var leakedSession = ScriptAssemblyLoadSession.Load(
                   Assembly.GetExecutingAssembly().Location))
        {
            s_staticEventLeakSimulation =
                leakedSession.CreateInstance("tests.lifecycle");
            var leaked = leakedSession.UnloadAndVerify(maximumGcCycles: 2);
            Require(!leaked.Success && !leaked.LoadContextCollected &&
                    leaked.Diagnostic.Contains("static events", StringComparison.Ordinal),
                "A static-event-style root was not reported as an unload failure.");
        }
        s_staticEventLeakSimulation = null;
        GC.Collect();
        GC.WaitForPendingFinalizers();
        GC.Collect();
    }

    [System.Runtime.CompilerServices.MethodImpl(
        System.Runtime.CompilerServices.MethodImplOptions.NoInlining)]
    private static void CreateAndReleaseLoadedInstance(
        ScriptAssemblyLoadSession session)
    {
        var instance = session.CreateInstance("tests.lifecycle");
        session.RegisterGcHandle(GCHandle.Alloc(instance));
        session.ReleaseInstance(instance);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }

    [ScriptTypeId("tests.lifecycle")]
    public sealed class LifecycleProbe : ScriptBehavior
    {
        public List<string> Trace { get; } = [];
        public EntityHandle LastEntity { get; private set; }

        public override void Awake(in ScriptExecutionContext context) => Record("Awake", context);
        public override void OnEnable(in ScriptExecutionContext context) => Record("Enable", context);
        public override void Start(in ScriptExecutionContext context) => Record("Start", context);
        public override void FixedUpdate(in ScriptExecutionContext context) => Record("FixedUpdate", context);
        public override void Update(in ScriptExecutionContext context) => Record("Update", context);
        public override void LateUpdate(in ScriptExecutionContext context) => Record("LateUpdate", context);
        public override void OnDisable(in ScriptExecutionContext context) => Record("Disable", context);
        public override void OnDestroy(in ScriptExecutionContext context) => Record("Destroy", context);

        private void Record(string callback, in ScriptExecutionContext context)
        {
            Trace.Add(callback);
            LastEntity = context.Entity;
        }
    }
}

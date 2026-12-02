using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Reflection;
using System.Text;
using System.Text.Json;
using SenTwin.ScriptCore;

namespace SenTwin.ScriptHost;

internal static unsafe class NativeManagedBridge
{
    internal const uint AbiVersion = 9;
    internal const int ErrorCapacity = 512;

    internal enum Status : int
    {
        Success = 0,
        InvalidArgument = 1,
        AbiVersionMismatch = 2,
        StructSizeMismatch = 3,
        InvalidUtf8 = 4,
        InvalidHandle = 5,
        NativeCallbackFailed = 6,
        ManagedException = 7,
        NotSupported = 8,
        InternalError = 9,
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct Utf8StringView
    {
        internal uint Size;
        internal uint AbiVersion;
        internal byte* Data;
        internal ulong Length;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeHandle
    {
        internal uint Size;
        internal uint AbiVersion;
        internal ulong Value;
        internal uint Generation;
        internal uint Reserved;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct BridgeError
    {
        internal uint Size;
        internal uint AbiVersion;
        internal int Code;
        internal uint MessageLength;
        internal fixed byte Message[ErrorCapacity];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct RuntimeMutation
    {
        internal uint Size;
        internal uint AbiVersion;
        internal uint Kind;
        internal uint Reserved;
        internal NativeHandle Target;
        internal Utf8StringView Payload;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct ManagedTransformSnapshot
    {
        internal uint Size;
        internal uint AbiVersion;
        internal float PositionX;
        internal float PositionY;
        internal float PositionZ;
        internal float RotationX;
        internal float RotationY;
        internal float RotationZ;
        internal float RotationW;
        internal float ScaleX;
        internal float ScaleY;
        internal float ScaleZ;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct ManagedRigidbodySnapshot
    {
        internal uint Size, AbiVersion;
        internal ulong PhysicsGeneration, ColliderId;
        internal float Mass;
        internal uint Flags;
        internal float LinearX, LinearY, LinearZ;
        internal float AngularX, AngularY, AngularZ;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct ManagedPhysicsCommand
    {
        internal uint Size, AbiVersion;
        internal ulong PhysicsGeneration;
        internal uint Kind, ForceMode;
        internal float X, Y, Z, W, Scalar;
        internal uint Flag;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct ManagedRaycastQuery
    {
        internal uint Size, AbiVersion;
        internal ulong PhysicsGeneration;
        internal float OriginX, OriginY, OriginZ;
        internal float DirectionX, DirectionY, DirectionZ, MaxDistance;
        internal uint LayerMask, QueryTriggerInteraction;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct ManagedRaycastHit
    {
        internal uint Size, AbiVersion;
        internal ulong PhysicsGeneration, ColliderId;
        internal Utf8StringView GameObjectId;
        internal float PointX, PointY, PointZ;
        internal float NormalX, NormalY, NormalZ, Distance;
        internal uint Hit;
        internal uint IsTrigger;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct ManagedContactSnapshot
    {
        internal uint Size, AbiVersion;
        internal ulong PhysicsGeneration;
        internal Utf8StringView GameObjectA, GameObjectB;
        internal ulong ColliderA, ColliderB;
        internal float PointX, PointY, PointZ;
        internal float NormalX, NormalY, NormalZ;
        internal float RelativeX, RelativeY, RelativeZ;
        internal uint IsTrigger;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct ManagedUiClickSnapshot
    {
        internal uint Size, AbiVersion;
        internal Utf8StringView TargetGameObjectId;
        internal ulong FrameSequence;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct InputActionSnapshotView
    {
        internal uint Size;
        internal uint AbiVersion;
        internal ulong ProjectUuidHash;
        internal ulong PlaySessionGeneration;
        internal ulong InputGeneration;
        internal ulong FrameSequence;
        internal ulong ActionAssetGeneration;
        internal InputActionStateSnapshot* States;
        internal uint StateCount;
        internal uint Flags;
        internal float LegacyMoveX;
        internal float LegacyMoveY;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct CameraToken
    {
        internal ulong SceneLifetime, PlaySession, RuntimeEpoch;
        internal fixed byte ObjectId[128];
    }
    [StructLayout(LayoutKind.Sequential)]
    internal struct CoordinateRequest
    {
        internal uint Size, AbiVersion, Operation, Reserved;
        internal CameraToken Camera;
        internal float X, Y, Z, Depth, DX, DY, DZ, PlaneOffset, NX, NY, NZ, Padding;
    }
    [StructLayout(LayoutKind.Sequential)]
    internal struct CoordinateResponse
    {
        internal uint Size, AbiVersion, Status, Flags;
        internal CameraToken Camera;
        internal float X, Y, Z, Depth, DX, DY, DZ, Distance, Width, Height;
    }
    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeCallbackTable
    {
        internal uint Size;
        internal uint AbiVersion;
        internal NativeHandle BridgeHandle;
        internal delegate* unmanaged[Cdecl]<NativeHandle*, uint,
            Utf8StringView*, BridgeError*, int> Log;
        internal delegate* unmanaged[Cdecl]<NativeHandle*, NativeHandle*,
            BridgeError*, int> ValidateObject;
        internal delegate* unmanaged[Cdecl]<NativeHandle*, RuntimeMutation*,
            BridgeError*, int> SubmitRuntimeMutation;
        internal delegate* unmanaged[Cdecl]<NativeHandle*, NativeHandle*,
            ManagedTransformSnapshot*, BridgeError*, int> ReadLocalTransform;
        internal delegate* unmanaged[Cdecl]<NativeHandle*, NativeHandle*,
            ManagedRigidbodySnapshot*, BridgeError*, int> ReadRigidbody;
        internal delegate* unmanaged[Cdecl]<NativeHandle*, NativeHandle*,
            ManagedPhysicsCommand*, BridgeError*, int> SubmitPhysicsCommand;
        internal delegate* unmanaged[Cdecl]<NativeHandle*, ManagedRaycastQuery*,
            ManagedRaycastHit*, BridgeError*, int> PhysicsRaycast;
        internal delegate* unmanaged[Cdecl]<NativeHandle*, Utf8StringView*,
            ulong, ulong, BridgeError*, int> ValidatePhysicsObject;
        internal delegate* unmanaged[Cdecl]<NativeHandle*,NativeHandle*,Utf8StringView*,ulong*,byte*,ulong,ulong*,BridgeError*,int> ReadInputField;
        internal delegate* unmanaged[Cdecl]<NativeHandle*,NativeHandle*,CoordinateRequest*,CoordinateResponse*,BridgeError*,int> CoordinateQuery;
        internal delegate* unmanaged[Cdecl]<NativeHandle*,NativeHandle*,LocalLightRequest*,LocalLightResponse*,BridgeError*,int> LocalLightQuery;
        internal delegate* unmanaged[Cdecl]<NativeHandle*,NativeHandle*,SceneSwitchRequest*,SceneSwitchResponse*,BridgeError*,int> SceneSwitch;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct SceneSwitchRequest
    {
        internal uint Size, AbiVersion, Operation, Reserved;
        internal ulong RequestId;
        internal Utf8StringView TargetUuid;
    }
    [StructLayout(LayoutKind.Sequential)]
    internal struct SceneSwitchResponse
    {
        internal uint Size, AbiVersion, Phase, Code, Flags, Reserved;
        internal ulong RequestId, CandidateObjectCount;
        internal double CandidateBuildMilliseconds, CommitMilliseconds, FirstValidFrameMilliseconds;
        internal fixed byte TargetUuid[128], ActiveUuid[128], Message[512];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct LocalLightToken
    {
        internal ulong SceneScope, PlaySession, RuntimeEpoch, ComponentIdentity;
        internal uint Kind, Reserved;
        internal fixed byte ObjectId[128];
    }
    [StructLayout(LayoutKind.Sequential)]
    internal struct LocalLightRequest
    {
        internal uint Size, AbiVersion, Operation, Reserved;
        internal LocalLightToken Token;
        internal float X, Y, Z, W;
    }
    [StructLayout(LayoutKind.Sequential)]
    internal struct LocalLightResponse
    {
        internal uint Size, AbiVersion, Reserved0, Reserved1;
        internal LocalLightToken Token;
        internal float R, G, B, Intensity, Range, Inner, Outer, Padding;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct ManagedExportTable
    {
        internal uint Size;
        internal uint AbiVersion;
        internal delegate* unmanaged[Cdecl]<Utf8StringView*, BridgeError*, int>
            ProbeUtf8;
        internal delegate* unmanaged[Cdecl]<BridgeError*, int> ProbeException;
        internal delegate* unmanaged[Cdecl]<BridgeError*, int> Shutdown;
        internal delegate* unmanaged[Cdecl]<Utf8StringView*, ulong,
            BridgeError*, int> LoadModule;
        internal delegate* unmanaged[Cdecl]<Utf8StringView*, Utf8StringView*,
            ulong, ulong, uint, ulong, ulong*, BridgeError*, int> CreateInstance;
        internal delegate* unmanaged[Cdecl]<ulong, ulong, uint, float, float,
            ulong, InputActionSnapshotView*, ManagedContactSnapshot*,
            ManagedUiClickSnapshot*,
            BridgeError*, int> Invoke;
        internal delegate* unmanaged[Cdecl]<ulong, ulong, BridgeError*, int>
            ReleaseInstance;
        internal delegate* unmanaged[Cdecl]<ulong, uint*, BridgeError*, int>
            UnloadModule;
    }

    private static NativeCallbackTable s_callbacks;
    private static bool s_initialized;
    private static IDisposable? s_runtimeBridgeRegistration;
    private static readonly Dictionary<ulong, ScriptAssemblyLoadSession> s_modules = [];
    private static readonly Dictionary<ulong, InstanceState> s_instances = [];
    private static ulong s_nextInstanceHandle = 1;

    private sealed record InstanceState(
        ulong Generation,
        ScriptAssemblyLoadSession Session,
        SenTwinBehaviour Instance,
        GameObjectHandle GameObject);

    internal static int Initialize(
        NativeCallbackTable* callbacks,
        ManagedExportTable* exports,
        BridgeError* error)
    {
        try
        {
            ClearError(error);
            if (callbacks is null || exports is null || error is null)
            {
                return Fail(error, Status.InvalidArgument,
                    "NativeManagedBridge received a null ABI structure.");
            }
            if (callbacks->AbiVersion != AbiVersion ||
                callbacks->BridgeHandle.AbiVersion != AbiVersion ||
                exports->AbiVersion != AbiVersion)
            {
                return Fail(error, Status.AbiVersionMismatch,
                    "NativeManagedBridge ABI version is incompatible.");
            }
            if (callbacks->Size != (uint)sizeof(NativeCallbackTable) ||
                callbacks->BridgeHandle.Size != (uint)sizeof(NativeHandle) ||
                exports->Size != (uint)sizeof(ManagedExportTable))
            {
                return Fail(error, Status.StructSizeMismatch,
                    "NativeManagedBridge ABI structure size is incompatible.");
            }
            if (callbacks->Log == null || callbacks->ValidateObject == null ||
                callbacks->SubmitRuntimeMutation == null ||
                callbacks->ReadLocalTransform == null ||
                callbacks->ReadRigidbody == null ||
                callbacks->SubmitPhysicsCommand == null ||
                callbacks->PhysicsRaycast == null ||
                callbacks->ValidatePhysicsObject == null || callbacks->LocalLightQuery == null || callbacks->SceneSwitch == null)
            {
                return Fail(error, Status.InvalidArgument,
                    "NativeManagedBridge callback table is incomplete.");
            }

            s_callbacks = *callbacks;
            NativeHandle bridgeHandle = s_callbacks.BridgeHandle;
            int validation = s_callbacks.ValidateObject(
                &bridgeHandle, &bridgeHandle, error);
            if (validation != (int)Status.Success)
            {
                s_callbacks = default;
                return validation;
            }

            exports->Size = (uint)sizeof(ManagedExportTable);
            exports->AbiVersion = AbiVersion;
            exports->ProbeUtf8 = &ProbeUtf8;
            exports->ProbeException = &ProbeException;
            exports->Shutdown = &Shutdown;
            exports->LoadModule = &LoadModule;
            exports->CreateInstance = &CreateInstance;
            exports->Invoke = &Invoke;
            exports->ReleaseInstance = &ReleaseInstance;
            exports->UnloadModule = &UnloadModule;
            s_initialized = true;
            s_runtimeBridgeRegistration?.Dispose();
            s_runtimeBridgeRegistration = ScriptRuntimeApi.InstallBridge(
                new CallbackRuntimeBridge());
            return (int)Status.Success;
        }
        catch (Exception exception)
        {
            s_runtimeBridgeRegistration?.Dispose();
            s_runtimeBridgeRegistration = null;
            s_callbacks = default;
            s_initialized = false;
            return ConvertException(error, exception);
        }
    }

    internal static int ConvertBoundaryException(
        BridgeError* error,
        Exception exception) => ConvertException(error, exception);

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ProbeUtf8(Utf8StringView* value, BridgeError* error)
    {
        try
        {
            ClearError(error);
            if (!s_initialized || value is null || error is null)
            {
                return Fail(error, Status.InvalidArgument,
                    "UTF-8 probe called before bridge initialization.");
            }
            if (value->Size != (uint)sizeof(Utf8StringView) ||
                value->AbiVersion != AbiVersion ||
                value->Length > int.MaxValue ||
                (value->Length != 0 && value->Data is null))
            {
                return Fail(error, Status.StructSizeMismatch,
                    "UTF-8 string view layout is invalid.");
            }

            try
            {
                var strictUtf8 = new UTF8Encoding(
                    encoderShouldEmitUTF8Identifier: false,
                    throwOnInvalidBytes: true);
                _ = strictUtf8.GetString(
                    new ReadOnlySpan<byte>(value->Data, (int)value->Length));
            }
            catch (DecoderFallbackException)
            {
                return Fail(error, Status.InvalidUtf8,
                    "UTF-8 string view contains invalid data.");
            }

            NativeHandle bridgeHandle = s_callbacks.BridgeHandle;
            int callbackStatus = s_callbacks.Log(
                &bridgeHandle, 1, value, error);
            return callbackStatus == (int)Status.Success
                ? (int)Status.Success
                : callbackStatus;
        }
        catch (Exception exception)
        {
            return ConvertException(error, exception);
        }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ProbeException(BridgeError* error)
    {
        try
        {
            throw new InvalidOperationException(
                "Managed boundary probe exception was converted.");
        }
        catch (Exception exception)
        {
            return ConvertException(error, exception);
        }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int LoadModule(
        Utf8StringView* assemblyPath,
        ulong generation,
        BridgeError* error)
    {
        try
        {
            ClearError(error);
            if (!s_initialized || generation == 0)
                return Fail(error, Status.InvalidArgument,
                    "Managed module generation is invalid.");
            string path = ReadUtf8(assemblyPath);
            if (s_modules.ContainsKey(generation))
                return (int)Status.Success;
            s_modules.Add(generation, ScriptAssemblyLoadSession.Load(path));
            return (int)Status.Success;
        }
        catch (Exception exception) { return ConvertException(error, exception); }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int CreateInstance(
        Utf8StringView* typeId,
        Utf8StringView* gameObjectId,
        ulong runtimeHandle,
        ulong playSession,
        uint objectGeneration,
        ulong moduleGeneration,
        ulong* instanceHandle,
        BridgeError* error)
    {
        try
        {
            ClearError(error);
            if (!s_initialized || instanceHandle is null || runtimeHandle == 0 ||
                playSession == 0 || objectGeneration == 0 ||
                !s_modules.TryGetValue(moduleGeneration, out var session))
                return Fail(error, Status.InvalidArgument,
                    "Managed Script instance identity or module is invalid.");
            var instance = session.CreateInstance(ReadUtf8(typeId));
            ulong handle = s_nextInstanceHandle++;
            if (handle == 0) handle = s_nextInstanceHandle++;
            var gameObject = new GameObjectHandle(
                ReadUtf8(gameObjectId), playSession, objectGeneration, runtimeHandle);
            s_instances.Add(handle,
                new InstanceState(moduleGeneration, session, instance, gameObject));
            *instanceHandle = handle;
            return (int)Status.Success;
        }
        catch (Exception exception) { return ConvertException(error, exception); }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Invoke(
        ulong instanceHandle,
        ulong moduleGeneration,
        uint callback,
        float deltaTime,
        float fixedDeltaTime,
        ulong tick,
        InputActionSnapshotView* input,
        ManagedContactSnapshot* contact,
        ManagedUiClickSnapshot* uiClick,
        BridgeError* error)
    {
        try
        {
            ClearError(error);
            if (!s_instances.TryGetValue(instanceHandle, out var state) ||
                state.Generation != moduleGeneration ||
                callback > (uint)ScriptLifecycleCallback.UIInputFieldSubmit)
                return Fail(error, Status.InvalidHandle,
                    "Managed Script instance Handle or Generation is invalid.");
            if (input is null ||
                input->Size != (uint)sizeof(InputActionSnapshotView) ||
                input->AbiVersion != AbiVersion ||
                input->ProjectUuidHash == 0 ||
                input->PlaySessionGeneration != state.GameObject.PlaySession ||
                input->InputGeneration == 0 ||
                input->ActionAssetGeneration == 0 ||
                (input->StateCount != 0 && input->States is null))
                return Fail(error, Status.InvalidArgument,
                    "Input Action Snapshot is missing, malformed, or expired.");
            Collision? collision = null;
            Collider? otherCollider = null;
            if (callback >= (uint)ScriptLifecycleCallback.CollisionEnter &&
                callback <= (uint)ScriptLifecycleCallback.TriggerExit)
            {
                if (contact is null || contact->Size != (uint)sizeof(ManagedContactSnapshot) ||
                    contact->AbiVersion != AbiVersion || contact->PhysicsGeneration == 0)
                    return Fail(error, Status.InvalidArgument,
                        "Physics contact snapshot is missing or malformed.");
                string a = ReadUtf8(&contact->GameObjectA);
                string b = ReadUtf8(&contact->GameObjectB);
                bool selfA = state.GameObject.GameObjectId == a;
                if (!selfA && state.GameObject.GameObjectId != b)
                    return Fail(error, Status.InvalidHandle,
                        "Contact does not belong to this Script object.");
                otherCollider = new Collider(selfA ? b : a,
                    selfA ? contact->ColliderB : contact->ColliderA,
                    state.GameObject.PlaySession, contact->PhysicsGeneration);
                var normal = new Vector3(contact->NormalX, contact->NormalY,
                    contact->NormalZ);
                if (!selfA) normal *= -1.0f;
                collision = new Collision(otherCollider.Value,
                    new Vector3(contact->PointX, contact->PointY, contact->PointZ),
                    normal, new Vector3(contact->RelativeX,
                        contact->RelativeY, contact->RelativeZ));
            }
            string? uiClickTarget = null;
            if (callback >= (uint)ScriptLifecycleCallback.UIButtonClick && callback <= (uint)ScriptLifecycleCallback.UIInputFieldSubmit)
            {
                if (uiClick is null || uiClick->Size != (uint)sizeof(ManagedUiClickSnapshot) ||
                    uiClick->AbiVersion != AbiVersion)
                    return Fail(error, Status.InvalidArgument,
                        "UI Click snapshot is missing or malformed.");
                uiClickTarget = ReadUtf8(&uiClick->TargetGameObjectId);
                if (string.IsNullOrWhiteSpace(uiClickTarget))
                    return Fail(error, Status.InvalidArgument,
                        "UI Click target GameObjectId is invalid.");
            }
            ScriptTypeCatalog.InvokeUserApi(
                state.Instance,
                (ScriptLifecycleCallback)callback,
                state.GameObject,
                new RuntimeTickSnapshot(deltaTime, fixedDeltaTime, 0.0, tick),
                new RuntimeInputSnapshot(
                    input->ProjectUuidHash,
                    input->PlaySessionGeneration,
                    input->InputGeneration,
                    input->FrameSequence,
                    input->ActionAssetGeneration,
                    input->States,
                    input->StateCount,
                    (input->Flags & 1u) != 0,
                    new Vector2(input->LegacyMoveX, input->LegacyMoveY)),
                collision, otherCollider, uiClickTarget);
            return (int)Status.Success;
        }
        catch (Exception exception) { return ConvertException(error, exception); }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int ReleaseInstance(
        ulong instanceHandle,
        ulong moduleGeneration,
        BridgeError* error)
    {
        try
        {
            ClearError(error);
            if (!s_instances.Remove(instanceHandle, out var state))
                return (int)Status.Success;
            if (state.Generation != moduleGeneration)
                return Fail(error, Status.InvalidHandle,
                    "Managed Script instance Generation is invalid.");
            state.Session.ReleaseInstance(state.Instance);
            return (int)Status.Success;
        }
        catch (Exception exception) { return ConvertException(error, exception); }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int UnloadModule(
        ulong moduleGeneration,
        uint* loadContextCollected,
        BridgeError* error)
    {
        try
        {
            ClearError(error);
            if (loadContextCollected is null)
                return Fail(error, Status.InvalidArgument,
                    "LoadContext result pointer is missing.");
            *loadContextCollected = 0;
            foreach (var pair in s_instances
                         .Where(pair => pair.Value.Generation == moduleGeneration)
                         .ToArray())
            {
                pair.Value.Session.ReleaseInstance(pair.Value.Instance);
                s_instances.Remove(pair.Key);
            }
            if (!s_modules.Remove(moduleGeneration, out var session))
            {
                *loadContextCollected = 1;
                return (int)Status.Success;
            }
            var result = session.UnloadAndVerify();
            *loadContextCollected = result.LoadContextCollected ? 1u : 0u;
            return result.Success ? (int)Status.Success :
                Fail(error, Status.InternalError, result.Diagnostic);
        }
        catch (Exception exception) { return ConvertException(error, exception); }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Shutdown(BridgeError* error)
    {
        try
        {
            ClearError(error);
            foreach (var state in s_instances.Values)
                state.Session.ReleaseInstance(state.Instance);
            s_instances.Clear();
            foreach (var session in s_modules.Values)
                _ = session.UnloadAndVerify();
            s_modules.Clear();
            s_runtimeBridgeRegistration?.Dispose();
            s_runtimeBridgeRegistration = null;
            s_initialized = false;
            s_callbacks = default;
            return (int)Status.Success;
        }
        catch (Exception exception)
        {
            return ConvertException(error, exception);
        }
    }

    private static int Fail(BridgeError* error, Status status, string message)
    {
        WriteError(error, status, message);
        return (int)status;
    }

    private static string ReadUtf8(Utf8StringView* value)
    {
        if (value is null || value->Size != (uint)sizeof(Utf8StringView) ||
            value->AbiVersion != AbiVersion || value->Length > int.MaxValue ||
            (value->Length != 0 && value->Data is null))
            throw new ArgumentException("UTF-8 string view layout is invalid.");
        return new UTF8Encoding(false, true).GetString(
            new ReadOnlySpan<byte>(value->Data, (int)value->Length));
    }

    private static int ConvertException(BridgeError* error, Exception exception)
    {
        try
        {
            string detail = exception.ToString();
            if (exception is ReflectionTypeLoadException typeLoad)
            {
                detail += Environment.NewLine + string.Join(
                    Environment.NewLine,
                    typeLoad.LoaderExceptions
                        .Where(loader => loader is not null)
                        .Select(loader => $"LoaderException: {loader}"));
            }
            WriteError(error, Status.ManagedException, detail);
        }
        catch
        {
            WriteFallbackError(error, Status.ManagedException);
        }
        return (int)Status.ManagedException;
    }

    private static void ClearError(BridgeError* error)
    {
        if (error is null)
        {
            return;
        }
        error->Size = (uint)sizeof(BridgeError);
        error->AbiVersion = AbiVersion;
        error->Code = (int)Status.Success;
        error->MessageLength = 0;
        error->Message[0] = 0;
    }

    private static void WriteError(
        BridgeError* error,
        Status status,
        string message)
    {
        if (error is null)
        {
            return;
        }
        ClearError(error);
        error->Code = (int)status;
        Span<byte> destination = new(error->Message, ErrorCapacity);
        var strictUtf8 = new UTF8Encoding(
            encoderShouldEmitUTF8Identifier: false,
            throwOnInvalidBytes: true);
        strictUtf8.GetEncoder().Convert(
            message.AsSpan(), destination, flush: true,
            out _, out int bytesUsed, out _);
        error->MessageLength = (uint)bytesUsed;
    }

    private static void WriteFallbackError(BridgeError* error, Status status)
    {
        if (error is null)
        {
            return;
        }
        ClearError(error);
        error->Code = (int)status;
        ReadOnlySpan<byte> fallback = "Managed exception"u8;
        for (int index = 0; index < fallback.Length; ++index)
        {
            error->Message[index] = fallback[index];
        }
        error->MessageLength = (uint)fallback.Length;
    }

    private sealed class CallbackRuntimeBridge : IScriptRuntimeBridge
    {
        public RuntimeApiResult QueryLocalLight(in GameObjectHandle caller, in LocalLightIdentity identity,
            LocalLightOperation operation, Vector3 value, out LocalLightSnapshot state)
        {
            state = default;
            if (!IsHandleValid(caller) || s_callbacks.LocalLightQuery == null) return RuntimeApiResult.Fail("Light callback scope expired.");
            var id = Encoding.UTF8.GetBytes(identity.GameObjectId ?? string.Empty);
            if (id.Length == 0 || id.Length >= 128) return RuntimeApiResult.Fail("Light stable ID length is invalid.");
            LocalLightRequest request = new() {Size=(uint)sizeof(LocalLightRequest), AbiVersion=AbiVersion,
                Operation=(uint)operation, X=value.X, Y=value.Y, Z=value.Z};
            request.Token.SceneScope=identity.SceneScope; request.Token.PlaySession=identity.PlaySession;
            request.Token.RuntimeEpoch=identity.RuntimeEpoch; request.Token.ComponentIdentity=identity.ComponentIdentity;
            request.Token.Kind=identity.Kind;
            for (int i=0;i<id.Length;++i) request.Token.ObjectId[i]=id[i];
            LocalLightResponse response = new() {Size=(uint)sizeof(LocalLightResponse), AbiVersion=AbiVersion};
            NativeHandle bridge=s_callbacks.BridgeHandle, handle=NativeHandleFor(caller);
            BridgeError error=default;
            var result=ResultFrom(s_callbacks.LocalLightQuery(&bridge,&handle,&request,&response,&error),&error);
            if (!result.Success) return result;
            if (response.Size!=sizeof(LocalLightResponse) || response.AbiVersion!=AbiVersion ||
                response.Token.Kind!=identity.Kind || response.Token.ComponentIdentity==0)
                return RuntimeApiResult.Fail("Local light response ABI/identity mismatch.");
            int length=0; while(length<128 && response.Token.ObjectId[length]!=0) ++length;
            if (length==128) return RuntimeApiResult.Fail("Invalid light response ID.");
            var token=new LocalLightIdentity(Encoding.UTF8.GetString(response.Token.ObjectId,length),response.Token.Kind,
                response.Token.SceneScope,response.Token.PlaySession,response.Token.RuntimeEpoch,response.Token.ComponentIdentity);
            if (token.GameObjectId!=identity.GameObjectId || (operation!=LocalLightOperation.Bind && token!=identity))
                return RuntimeApiResult.Fail("Local light response identity mismatch.");
            state=operation==LocalLightOperation.ShadowRead
                ? new(token,default,0,0,0,0,new(response.R==1,response.G,response.B,response.Intensity,(uint)response.Range))
                : new(token,new(response.R,response.G,response.B),response.Intensity,response.Range,response.Inner,response.Outer);
            return result;
        }
        private const int SceneSwitchUuidCapacity = 128;
        private static readonly UTF8Encoding s_sceneSwitchUtf8 = new(false,true);
        private static byte[] SceneSwitchTargetBytes(string target)
        {
            // An empty target is never published. Send it for invalid transport
            // inputs instead of fabricating a result without the host's capability,
            // current Scene identity, or Busy/RequestId rules.
            if (target.Length >= SceneSwitchUuidCapacity || target.Contains('\0')) return [];
            try {
                var bytes=s_sceneSwitchUtf8.GetBytes(target);
                return bytes.Length < SceneSwitchUuidCapacity ? bytes : [];
            } catch (EncoderFallbackException) { return []; }
        }
        public SceneSwitchResult SceneSwitch(in GameObjectHandle caller, uint operation, SceneSwitchRequestId id, string target)
        {
            if (!IsHandleValid(caller)) throw new InvalidGameObjectHandleException("Scene switch callback scope expired.");
            var uuid = SceneSwitchTargetBytes(target);
            fixed (byte* p = uuid) {
                SceneSwitchRequest query = new() { Size=(uint)sizeof(SceneSwitchRequest), AbiVersion=AbiVersion,
                    Operation=operation, RequestId=id.Value, TargetUuid=new() {Size=(uint)sizeof(Utf8StringView),AbiVersion=AbiVersion,Data=p,Length=(ulong)uuid.Length} };
                SceneSwitchResponse response = new() {Size=(uint)sizeof(SceneSwitchResponse),AbiVersion=AbiVersion};
                NativeHandle bridge=s_callbacks.BridgeHandle, handle=NativeHandleFor(caller);BridgeError error=default;
                var status=ResultFrom(s_callbacks.SceneSwitch(&bridge,&handle,&query,&response,&error),&error);
                if(!status.Success) throw new SenTwinApiException(status.Error);
                if(response.Size!=sizeof(SceneSwitchResponse)||response.AbiVersion!=AbiVersion||
                    response.Phase>(uint)SceneSwitchPhase.FailedAfterCommit||response.Code>(uint)SceneSwitchCode.CancellationRejected||
                    (response.Flags & ~7u)!=0) throw new SenTwinApiException("Scene switch response ABI mismatch.");
                return new(new(response.RequestId),(SceneSwitchPhase)response.Phase,(SceneSwitchCode)response.Code,
                    SceneSwitchString(response.TargetUuid,SceneSwitchUuidCapacity),SceneSwitchString(response.ActiveUuid,SceneSwitchUuidCapacity),SceneSwitchString(response.Message,512),
                    (response.Flags&1)!=0,(response.Flags&2)!=0,(response.Flags&4)!=0,response.CandidateObjectCount,
                    response.CandidateBuildMilliseconds,response.CommitMilliseconds,response.FirstValidFrameMilliseconds);
            }
        }
        private static string SceneSwitchString(byte* bytes,int capacity) {
            int length=0;while(length<capacity&&bytes[length]!=0)++length;
            if(length==capacity)throw new SenTwinApiException("Scene switch response string is not terminated.");
            return s_sceneSwitchUtf8.GetString(bytes,length);
        }
        public CoordinateQueryStatus QueryCoordinates(in GameObjectHandle caller, in CoordinateQueryRequest q,
            out CoordinateQueryReply reply)
        {
            reply = default;
            if (!IsHandleValid(caller) || s_callbacks.CoordinateQuery == null) return CoordinateQueryStatus.ScopeExpired;
            CoordinateRequest request = new() { Size=(uint)sizeof(CoordinateRequest), AbiVersion=AbiVersion,
                Operation=q.Operation, X=q.Point.X, Y=q.Point.Y, Z=q.Point.Z, Depth=q.Depth,
                DX=q.Direction.X, DY=q.Direction.Y, DZ=q.Direction.Z,
                NX=q.Plane.Normal.X, NY=q.Plane.Normal.Y, NZ=q.Plane.Normal.Z, PlaneOffset=q.Plane.Offset };
            request.Camera.SceneLifetime=q.Camera.SceneLifetime; request.Camera.PlaySession=q.Camera.PlaySession;
            request.Camera.RuntimeEpoch=q.Camera.RuntimeEpoch;
            byte[] id=Encoding.UTF8.GetBytes(q.Camera.GameObjectId ?? string.Empty);
            if (id.Length>=128) return CoordinateQueryStatus.InvalidArgument;
            for (int i=0;i<id.Length;++i) request.Camera.ObjectId[i]=id[i];
            CoordinateResponse response=new() {Size=(uint)sizeof(CoordinateResponse),AbiVersion=AbiVersion};
            NativeHandle bridge=s_callbacks.BridgeHandle, handle=NativeHandleFor(caller);
            BridgeError error=default;
            int result=s_callbacks.CoordinateQuery(&bridge,&handle,&request,&response,&error);
            if (result!=0) return CoordinateQueryStatus.ScopeExpired;
            if (response.Size!=sizeof(CoordinateResponse)||response.AbiVersion!=AbiVersion ||
                response.Status>(uint)CoordinateQueryStatus.CameraNotPresented) return CoordinateQueryStatus.InvalidArgument;
            if (response.Status!=0) return (CoordinateQueryStatus)response.Status;
            int length=0; while (length<128 && response.Camera.ObjectId[length]!=0) ++length;
            if (length==128) return CoordinateQueryStatus.InvalidArgument;
            var camera=new CameraRef(Encoding.UTF8.GetString(response.Camera.ObjectId,length),response.Camera.SceneLifetime,
                response.Camera.PlaySession,response.Camera.RuntimeEpoch);
            reply=new(camera,new(response.X,response.Y,response.Z),new(response.DX,response.DY,response.DZ),
                response.Depth,response.Distance,response.Flags,new(response.Width,response.Height));
            return CoordinateQueryStatus.Success;
        }
        public RuntimeApiResult ReadInputField(in GameObjectHandle caller,string target,ulong expected,out ulong identity,out string text)
        {
            identity=0;text=string.Empty;
            if(!IsHandleValid(caller)||s_callbacks.ReadInputField==null)return RuntimeApiResult.Fail("InputField reference expired.");
            byte[] id=Encoding.UTF8.GetBytes(target), output=expected==0?[]:new byte[1024*1024];
            fixed(byte* p=id) fixed(byte* result=output)
            {
                Utf8StringView view=new(){Size=(uint)sizeof(Utf8StringView),AbiVersion=AbiVersion,Data=p,Length=(ulong)id.Length};
                NativeHandle bridge=s_callbacks.BridgeHandle, handle=NativeHandleFor(caller);
                ulong instance=expected,written=0;BridgeError error=default;
                var status=ResultFrom(s_callbacks.ReadInputField(&bridge,&handle,&view,&instance,result,(ulong)output.Length,&written,&error),&error);
                if(!status.Success)return status;
                identity=instance;text=Encoding.UTF8.GetString(output,0,checked((int)written));return status;
            }
        }
        public RuntimeApiResult SubmitInputField(in GameObjectHandle caller,string target,ulong identity,string property,object value) =>
            SubmitUi(caller,target,"input:"+property,value,identity);
        public RuntimeApiResult SubmitUiMutation(in GameObjectHandle caller,
            string targetId, string property, object value) => SubmitUi(caller,targetId,property,value,0);
        private RuntimeApiResult SubmitUi(in GameObjectHandle caller,string targetId,string property,object value,ulong instance)
        {
            if (!IsHandleValid(caller))
                return RuntimeApiResult.Fail("Script callback handle is expired.");
            if (string.IsNullOrWhiteSpace(targetId))
                return RuntimeApiResult.Fail("Runtime UI target ID is missing.");
            byte[] payload = JsonSerializer.SerializeToUtf8Bytes(new
            {
                target = targetId, property, value, instance,
            });
            fixed (byte* bytes = payload)
            {
                Utf8StringView view = new()
                {
                    Size = (uint)sizeof(Utf8StringView), AbiVersion = AbiVersion,
                    Data = bytes, Length = (ulong)payload.Length,
                };
                RuntimeMutation request = new()
                {
                    Size = (uint)sizeof(RuntimeMutation), AbiVersion = AbiVersion,
                    Kind = 3, Target = NativeHandleFor(caller), Payload = view,
                };
                NativeHandle bridge = s_callbacks.BridgeHandle;
                BridgeError error = default;
                return ResultFrom(s_callbacks.SubmitRuntimeMutation(
                    &bridge, &request, &error), &error);
            }
        }
        public bool IsPhysicsObjectValid(string gameObjectId,
            ulong physicsGeneration, ulong colliderId)
        {
            if (!s_initialized || physicsGeneration == 0 ||
                string.IsNullOrEmpty(gameObjectId)) return false;
            byte[] utf8 = Encoding.UTF8.GetBytes(gameObjectId);
            fixed (byte* bytes = utf8)
            {
                Utf8StringView view = new()
                {
                    Size = (uint)sizeof(Utf8StringView), AbiVersion = AbiVersion,
                    Data = bytes, Length = (ulong)utf8.Length,
                };
                NativeHandle bridge = s_callbacks.BridgeHandle;
                BridgeError error = default;
                return s_callbacks.ValidatePhysicsObject(
                    &bridge, &view, physicsGeneration, colliderId, &error) ==
                    (int)Status.Success;
            }
        }

        public RuntimeApiResult ReadRigidbody(in GameObjectHandle handle,
            out RigidbodySnapshot value)
        {
            value = default;
            if (!IsHandleValid(handle))
                return RuntimeApiResult.Fail("Rigidbody GameObject Handle is expired.");
            NativeHandle bridge = s_callbacks.BridgeHandle;
            NativeHandle objectHandle = NativeHandleFor(handle);
            ManagedRigidbodySnapshot snapshot = new()
            {
                Size = (uint)sizeof(ManagedRigidbodySnapshot), AbiVersion = AbiVersion,
            };
            BridgeError error = default;
            int status = s_callbacks.ReadRigidbody(
                &bridge, &objectHandle, &snapshot, &error);
            if (status != (int)Status.Success) return ResultFrom(status, &error);
            value = new RigidbodySnapshot(snapshot.PhysicsGeneration,
                snapshot.ColliderId, snapshot.Mass,
                (snapshot.Flags & 1u) != 0, (snapshot.Flags & 2u) != 0,
                new Vector3(snapshot.LinearX, snapshot.LinearY, snapshot.LinearZ),
                new Vector3(snapshot.AngularX, snapshot.AngularY, snapshot.AngularZ));
            return RuntimeApiResult.Ok;
        }

        public RuntimeApiResult SubmitPhysicsCommand(in GameObjectHandle handle,
            in PhysicsCommand command)
        {
            if (!IsHandleValid(handle))
                return RuntimeApiResult.Fail("Rigidbody GameObject Handle is expired.");
            NativeHandle bridge = s_callbacks.BridgeHandle;
            NativeHandle objectHandle = NativeHandleFor(handle);
            ManagedPhysicsCommand request = new()
            {
                Size = (uint)sizeof(ManagedPhysicsCommand), AbiVersion = AbiVersion,
                PhysicsGeneration = command.PhysicsGeneration,
                Kind = (uint)command.Kind, ForceMode = (uint)command.ForceMode,
                X = command.Vector.X, Y = command.Vector.Y, Z = command.Vector.Z,
                W = command.W, Scalar = command.Scalar, Flag = command.Flag ? 1u : 0u,
            };
            BridgeError error = default;
            return ResultFrom(s_callbacks.SubmitPhysicsCommand(
                &bridge, &objectHandle, &request, &error), &error);
        }

        public RuntimeApiResult PhysicsRaycast(in GameObjectHandle handle,
            ulong physicsGeneration, Vector3 origin, Vector3 direction,
            float maxDistance, LayerMask layerMask,
            QueryTriggerInteraction triggerInteraction,
            out PhysicsRaycastSnapshot hit)
        {
            hit = default;
            if (!IsHandleValid(handle))
                return RuntimeApiResult.Fail("Physics query GameObject Handle is expired.");
            NativeHandle bridge = s_callbacks.BridgeHandle;
            ManagedRaycastQuery query = new()
            {
                Size = (uint)sizeof(ManagedRaycastQuery), AbiVersion = AbiVersion,
                PhysicsGeneration = physicsGeneration,
                OriginX = origin.X, OriginY = origin.Y, OriginZ = origin.Z,
                DirectionX = direction.X, DirectionY = direction.Y, DirectionZ = direction.Z,
                MaxDistance = maxDistance,
                LayerMask = layerMask.Bits,
                QueryTriggerInteraction = (uint)triggerInteraction,
            };
            ManagedRaycastHit result = new()
            {
                Size = (uint)sizeof(ManagedRaycastHit), AbiVersion = AbiVersion,
            };
            BridgeError error = default;
            int status = s_callbacks.PhysicsRaycast(&bridge, &query, &result, &error);
            if (status != (int)Status.Success) return ResultFrom(status, &error);
            if (result.Hit != 0)
                hit = new PhysicsRaycastSnapshot(ReadUtf8(&result.GameObjectId),
                    result.ColliderId, result.PhysicsGeneration,
                    new Vector3(result.PointX, result.PointY, result.PointZ),
                    new Vector3(result.NormalX, result.NormalY, result.NormalZ),
                    result.Distance, result.IsTrigger != 0);
            return RuntimeApiResult.Ok;
        }

        public bool IsHandleValid(in GameObjectHandle handle)
        {
            if (!s_initialized || handle.RuntimeHandle == 0) return false;
            NativeHandle native = NativeHandleFor(handle);
            NativeHandle bridge = s_callbacks.BridgeHandle;
            BridgeError error = default;
            return s_callbacks.ValidateObject(&bridge, &native, &error) ==
                (int)Status.Success;
        }

        public RuntimeApiResult ReadLocalTransform(
            in GameObjectHandle handle,
            out TransformSnapshot transform)
        {
            transform = TransformSnapshot.Identity;
            if (!IsHandleValid(handle))
                return RuntimeApiResult.Fail("The Transform Handle is no longer valid.");
            NativeHandle native = NativeHandleFor(handle);
            NativeHandle bridge = s_callbacks.BridgeHandle;
            ManagedTransformSnapshot snapshot = new()
            {
                Size = (uint)sizeof(ManagedTransformSnapshot),
                AbiVersion = AbiVersion,
            };
            BridgeError error = default;
            int status = s_callbacks.ReadLocalTransform(
                &bridge, &native, &snapshot, &error);
            if (status != (int)Status.Success) return ResultFrom(status, &error);
            transform = new TransformSnapshot(
                new Vector3(snapshot.PositionX, snapshot.PositionY, snapshot.PositionZ),
                new Quaternion(snapshot.RotationX, snapshot.RotationY,
                    snapshot.RotationZ, snapshot.RotationW),
                new Vector3(snapshot.ScaleX, snapshot.ScaleY, snapshot.ScaleZ));
            return RuntimeApiResult.Ok;
        }

        public RuntimeApiResult SubmitTransformMutation(
            in GameObjectHandle handle,
            in TransformMutation mutation)
        {
            if (!IsHandleValid(handle))
                return RuntimeApiResult.Fail("The Transform Handle is no longer valid.");
            var payload = JsonSerializer.SerializeToUtf8Bytes(new
            {
                component = "Transform",
                position = mutation.Position,
                rotation = mutation.Rotation,
                scale = mutation.Scale,
                playSession = handle.PlaySession,
                generation = handle.Generation,
                gameObjectId = handle.GameObjectId,
            });
            fixed (byte* bytes = payload)
            {
                Utf8StringView view = new()
                {
                    Size = (uint)sizeof(Utf8StringView),
                    AbiVersion = AbiVersion,
                    Data = bytes,
                    Length = (ulong)payload.Length,
                };
                RuntimeMutation request = new()
                {
                    Size = (uint)sizeof(RuntimeMutation),
                    AbiVersion = AbiVersion,
                    Kind = 1,
                    Target = NativeHandleFor(handle),
                    Payload = view,
                };
                NativeHandle bridge = s_callbacks.BridgeHandle;
                BridgeError error = default;
                int status = s_callbacks.SubmitRuntimeMutation(
                    &bridge, &request, &error);
                return ResultFrom(status, &error);
            }
        }

        public RuntimeApiResult EnqueueConsoleMessage(
            in GameObjectHandle handle,
            ScriptLogLevel level,
            string message)
        {
            if (!IsHandleValid(handle))
                return RuntimeApiResult.Fail("The logging Handle is no longer valid.");
            byte[] utf8 = Encoding.UTF8.GetBytes(message);
            fixed (byte* bytes = utf8)
            {
                Utf8StringView view = new()
                {
                    Size = (uint)sizeof(Utf8StringView),
                    AbiVersion = AbiVersion,
                    Data = bytes,
                    Length = (ulong)utf8.Length,
                };
                NativeHandle bridge = s_callbacks.BridgeHandle;
                BridgeError error = default;
                int status = s_callbacks.Log(
                    &bridge, (uint)level, &view, &error);
                return ResultFrom(status, &error);
            }
        }

        private static NativeHandle NativeHandleFor(
            in GameObjectHandle handle) => new()
        {
            Size = (uint)sizeof(NativeHandle),
            AbiVersion = AbiVersion,
            Value = handle.RuntimeHandle,
            Generation = handle.Generation,
        };

        private static RuntimeApiResult ResultFrom(
            int status,
            BridgeError* error)
        {
            if (status == (int)Status.Success) return RuntimeApiResult.Ok;
            int length = error is null
                ? 0 : Math.Min((int)error->MessageLength, ErrorCapacity);
            string message = length == 0
                ? ((Status)status).ToString()
                : Encoding.UTF8.GetString(
                    new ReadOnlySpan<byte>(error->Message, length));
            return RuntimeApiResult.Fail(message);
        }
    }
}

#pragma once

#include <cstddef>
#include <cstdint>

#if defined(_WIN32)
#define SENTWIN_MANAGED_ABI_CALL __cdecl
#else
#define SENTWIN_MANAGED_ABI_CALL
#endif

extern "C" {

static constexpr std::uint32_t SENTWIN_MANAGED_BRIDGE_ABI_VERSION = 9;
static constexpr std::uint32_t SENTWIN_MANAGED_BRIDGE_ERROR_CAPACITY = 512;

enum SenTwinManagedBridgeStatus : std::int32_t {
    SenTwinManagedBridgeStatus_Success = 0,
    SenTwinManagedBridgeStatus_InvalidArgument = 1,
    SenTwinManagedBridgeStatus_AbiVersionMismatch = 2,
    SenTwinManagedBridgeStatus_StructSizeMismatch = 3,
    SenTwinManagedBridgeStatus_InvalidUtf8 = 4,
    SenTwinManagedBridgeStatus_InvalidHandle = 5,
    SenTwinManagedBridgeStatus_NativeCallbackFailed = 6,
    SenTwinManagedBridgeStatus_ManagedException = 7,
    SenTwinManagedBridgeStatus_NotSupported = 8,
    SenTwinManagedBridgeStatus_InternalError = 9,
};

enum SenTwinManagedLogLevel : std::uint32_t {
    SenTwinManagedLogLevel_Trace = 0,
    SenTwinManagedLogLevel_Info = 1,
    SenTwinManagedLogLevel_Warning = 2,
    SenTwinManagedLogLevel_Error = 3,
};

enum SenTwinRuntimeMutationKind : std::uint32_t {
    SenTwinRuntimeMutationKind_None = 0,
    SenTwinRuntimeMutationKind_SetProperty = 1,
    SenTwinRuntimeMutationKind_InvokeCommand = 2,
    SenTwinRuntimeMutationKind_SetUiProperty = 3,
};

struct SenTwinUtf8StringView {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    const std::uint8_t* Data;
    std::uint64_t Length;
};

struct SenTwinNativeHandle {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    std::uint64_t Value;
    std::uint32_t Generation;
    std::uint32_t Reserved;
};

struct SenTwinManagedBridgeError {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    std::int32_t Code;
    std::uint32_t MessageLength;
    std::uint8_t Message[SENTWIN_MANAGED_BRIDGE_ERROR_CAPACITY];
};

struct SenTwinRuntimeMutation {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    std::uint32_t Kind;
    std::uint32_t Reserved;
    SenTwinNativeHandle Target;
    SenTwinUtf8StringView Payload;
};

struct SenTwinManagedTransformSnapshot {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    float PositionX;
    float PositionY;
    float PositionZ;
    float RotationX;
    float RotationY;
    float RotationZ;
    float RotationW;
    float ScaleX;
    float ScaleY;
    float ScaleZ;
};

struct SenTwinManagedRigidbodySnapshot {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    std::uint64_t PhysicsGeneration;
    std::uint64_t ColliderId;
    float Mass;
    std::uint32_t Flags; // bit 0 gravity, bit 1 kinematic
    float LinearX, LinearY, LinearZ;
    float AngularX, AngularY, AngularZ;
};

struct SenTwinManagedPhysicsCommand {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    std::uint64_t PhysicsGeneration;
    std::uint32_t Kind;
    std::uint32_t ForceMode;
    float X, Y, Z, W;
    float Scalar;
    std::uint32_t Flag;
};

struct SenTwinManagedRaycastQuery {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    std::uint64_t PhysicsGeneration;
    float OriginX, OriginY, OriginZ;
    float DirectionX, DirectionY, DirectionZ;
    float MaxDistance;
    std::uint32_t LayerMask;
    std::uint32_t QueryTriggerInteraction;
};

struct SenTwinManagedRaycastHit {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    std::uint64_t PhysicsGeneration;
    std::uint64_t ColliderId;
    SenTwinUtf8StringView GameObjectId;
    float PointX, PointY, PointZ;
    float NormalX, NormalY, NormalZ;
    float Distance;
    std::uint32_t Hit;
    std::uint32_t IsTrigger;
};

struct SenTwinManagedContactSnapshot {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    std::uint64_t PhysicsGeneration;
    SenTwinUtf8StringView GameObjectA;
    SenTwinUtf8StringView GameObjectB;
    std::uint64_t ColliderA;
    std::uint64_t ColliderB;
    float PointX, PointY, PointZ;
    float NormalX, NormalY, NormalZ;
    float RelativeX, RelativeY, RelativeZ;
    std::uint32_t IsTrigger;
};

struct SenTwinManagedUiClickSnapshot {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    SenTwinUtf8StringView TargetGameObjectId;
    std::uint64_t FrameSequence;
};

enum SenTwinInputActionSnapshotFlags : std::uint32_t {
    SenTwinInputActionSnapshotFlag_GameViewFocused = 1u << 0,
};

struct SenTwinInputActionStateSnapshot {
    std::uint32_t RuntimeIndex;
    std::uint8_t ValueType;
    std::uint8_t RuntimeState;
    std::uint8_t Flags;
    std::uint8_t Reserved;
    std::uint64_t ActionUuidHash;
    std::uint64_t ActionNameHash;
    float ValueX;
    float ValueY;
};

struct SenTwinInputActionSnapshotView {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    std::uint64_t ProjectUuidHash;
    std::uint64_t PlaySessionGeneration;
    std::uint64_t InputGeneration;
    std::uint64_t FrameSequence;
    std::uint64_t ActionAssetGeneration;
    const SenTwinInputActionStateSnapshot* States;
    std::uint32_t StateCount;
    std::uint32_t Flags;
    float LegacyMoveX;
    float LegacyMoveY;
};

using SenTwinManagedLogCallback = std::int32_t (SENTWIN_MANAGED_ABI_CALL*)(
    const SenTwinNativeHandle* bridge_handle,
    std::uint32_t level,
    const SenTwinUtf8StringView* message,
    SenTwinManagedBridgeError* error);
using SenTwinValidateObjectCallback = std::int32_t (SENTWIN_MANAGED_ABI_CALL*)(
    const SenTwinNativeHandle* bridge_handle,
    const SenTwinNativeHandle* object_handle,
    SenTwinManagedBridgeError* error);
using SenTwinSubmitRuntimeMutationCallback = std::int32_t (SENTWIN_MANAGED_ABI_CALL*)(
    const SenTwinNativeHandle* bridge_handle,
    const SenTwinRuntimeMutation* mutation,
    SenTwinManagedBridgeError* error);
using SenTwinReadLocalTransformCallback = std::int32_t (SENTWIN_MANAGED_ABI_CALL*)(
    const SenTwinNativeHandle* bridge_handle,
    const SenTwinNativeHandle* object_handle,
    SenTwinManagedTransformSnapshot* transform,
    SenTwinManagedBridgeError* error);
using SenTwinReadRigidbodyCallback = std::int32_t (SENTWIN_MANAGED_ABI_CALL*)(
    const SenTwinNativeHandle*, const SenTwinNativeHandle*,
    SenTwinManagedRigidbodySnapshot*, SenTwinManagedBridgeError*);
using SenTwinSubmitPhysicsCommandCallback = std::int32_t (SENTWIN_MANAGED_ABI_CALL*)(
    const SenTwinNativeHandle*, const SenTwinNativeHandle*,
    const SenTwinManagedPhysicsCommand*, SenTwinManagedBridgeError*);
using SenTwinPhysicsRaycastCallback = std::int32_t (SENTWIN_MANAGED_ABI_CALL*)(
    const SenTwinNativeHandle*, const SenTwinManagedRaycastQuery*,
    SenTwinManagedRaycastHit*, SenTwinManagedBridgeError*);
using SenTwinValidatePhysicsObjectCallback = std::int32_t (SENTWIN_MANAGED_ABI_CALL*)(
    const SenTwinNativeHandle*, const SenTwinUtf8StringView*,
    std::uint64_t, std::uint64_t, SenTwinManagedBridgeError*);

// Owned, bounded UTF-8 identity; no pointer escapes a callback. Inputs/outputs
// contain only scalars, never GLM, Scene or Component addresses.
struct SenTwinCameraToken {
    std::uint64_t SceneLifetime, PlaySession, RuntimeEpoch;
    std::uint8_t ObjectId[128];
};
struct SenTwinCoordinateRequest {
    std::uint32_t Size, AbiVersion, Operation, Reserved;
    SenTwinCameraToken Camera;
    float X, Y, Z, Depth;
    float DX, DY, DZ, PlaneOffset;
    float NX, NY, NZ, Padding;
};
struct SenTwinCoordinateResponse {
    std::uint32_t Size, AbiVersion, Status, Flags;
    SenTwinCameraToken Camera;
    float X, Y, Z, Depth;
    float DX, DY, DZ, Distance;
    float Width, Height;
};

struct SenTwinLocalLightRequest;
struct SenTwinLocalLightResponse;
struct SenTwinSceneSwitchRequest {
    std::uint32_t Size, AbiVersion, Operation, Reserved;
    std::uint64_t RequestId;
    SenTwinUtf8StringView TargetUuid;
};
struct SenTwinSceneSwitchResponse {
    std::uint32_t Size, AbiVersion, Phase, Code, Flags, Reserved;
    std::uint64_t RequestId, CandidateObjectCount;
    double CandidateBuildMilliseconds, CommitMilliseconds, FirstValidFrameMilliseconds;
    std::uint8_t TargetUuid[128], ActiveUuid[128], Message[512];
};
struct SenTwinNativeCallbackTable {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    SenTwinNativeHandle BridgeHandle;
    SenTwinManagedLogCallback Log;
    SenTwinValidateObjectCallback ValidateObject;
    SenTwinSubmitRuntimeMutationCallback SubmitRuntimeMutation;
    SenTwinReadLocalTransformCallback ReadLocalTransform;
    SenTwinReadRigidbodyCallback ReadRigidbody;
    SenTwinSubmitPhysicsCommandCallback SubmitPhysicsCommand;
    SenTwinPhysicsRaycastCallback PhysicsRaycast;
    SenTwinValidatePhysicsObjectCallback ValidatePhysicsObject;
    std::int32_t (SENTWIN_MANAGED_ABI_CALL* ReadInputField)(const SenTwinNativeHandle*,const SenTwinNativeHandle*,
        const SenTwinUtf8StringView*,std::uint64_t*,std::uint8_t*,std::uint64_t,std::uint64_t*,SenTwinManagedBridgeError*);
    std::int32_t (SENTWIN_MANAGED_ABI_CALL* CoordinateQuery)(const SenTwinNativeHandle*, const SenTwinNativeHandle*,
        const SenTwinCoordinateRequest*, SenTwinCoordinateResponse*, SenTwinManagedBridgeError*);
    std::int32_t (SENTWIN_MANAGED_ABI_CALL* LocalLightQuery)(const SenTwinNativeHandle*, const SenTwinNativeHandle*,
        const struct SenTwinLocalLightRequest*, struct SenTwinLocalLightResponse*, SenTwinManagedBridgeError*);
    std::int32_t (SENTWIN_MANAGED_ABI_CALL* SceneSwitch)(const SenTwinNativeHandle*, const SenTwinNativeHandle*,
        const SenTwinSceneSwitchRequest*, SenTwinSceneSwitchResponse*, SenTwinManagedBridgeError*);
};

enum SenTwinLocalLightOperation : std::uint32_t {
    SenTwinLocalLight_Bind = 0, SenTwinLocalLight_Read = 1,
    SenTwinLocalLight_Color = 2, SenTwinLocalLight_Intensity = 3, SenTwinLocalLight_Range = 4,
    SenTwinLocalLight_Angles = 5, SenTwinLocalLight_Inner = 6, SenTwinLocalLight_Outer = 7,
    // Additive ABI8 opcodes; layouts unchanged. ShadowRead packs configuration
    // into R/G/B/Intensity/Range = cast/strength/depthBias/normalBias/resolution.
    SenTwinLocalLight_ShadowRead = 8, SenTwinLocalLight_CastShadows = 9,
    SenTwinLocalLight_ShadowStrength = 10, SenTwinLocalLight_ShadowBias = 11,
    SenTwinLocalLight_ShadowNormalBias = 12, SenTwinLocalLight_ShadowResolution = 13,
};
struct SenTwinLocalLightToken {
    std::uint64_t SceneScope, PlaySession, RuntimeEpoch, ComponentIdentity;
    std::uint32_t Kind, Reserved; // Kind 0 Point, 1 Spot; not ComponentType ordinal.
    std::uint8_t ObjectId[128];
};
struct SenTwinLocalLightRequest {
    std::uint32_t Size, AbiVersion, Operation, Reserved;
    SenTwinLocalLightToken Token;
    float X, Y, Z, W;
};
struct SenTwinLocalLightResponse {
    std::uint32_t Size, AbiVersion, Reserved0, Reserved1;
    SenTwinLocalLightToken Token;
    float R, G, B, Intensity, Range, Inner, Outer, Padding;
};

using SenTwinManagedProbeUtf8Fn = std::int32_t (SENTWIN_MANAGED_ABI_CALL*)(
    const SenTwinUtf8StringView* value,
    SenTwinManagedBridgeError* error);
using SenTwinManagedProbeExceptionFn = std::int32_t (SENTWIN_MANAGED_ABI_CALL*)(
    SenTwinManagedBridgeError* error);
using SenTwinManagedBridgeShutdownFn = std::int32_t (SENTWIN_MANAGED_ABI_CALL*)(
    SenTwinManagedBridgeError* error);
using SenTwinManagedLoadModuleFn = std::int32_t (SENTWIN_MANAGED_ABI_CALL*)(
    const SenTwinUtf8StringView* assembly_path,
    std::uint64_t generation,
    SenTwinManagedBridgeError* error);
using SenTwinManagedCreateInstanceFn = std::int32_t (SENTWIN_MANAGED_ABI_CALL*)(
    const SenTwinUtf8StringView* type_id,
    const SenTwinUtf8StringView* game_object_id,
    std::uint64_t runtime_handle,
    std::uint64_t play_session,
    std::uint32_t object_generation,
    std::uint64_t module_generation,
    std::uint64_t* instance_handle,
    SenTwinManagedBridgeError* error);
using SenTwinManagedInvokeFn = std::int32_t (SENTWIN_MANAGED_ABI_CALL*)(
    std::uint64_t instance_handle,
    std::uint64_t module_generation,
    std::uint32_t callback,
    float delta_time,
    float fixed_delta_time,
    std::uint64_t tick,
    const SenTwinInputActionSnapshotView* input,
    const SenTwinManagedContactSnapshot* contact,
    const SenTwinManagedUiClickSnapshot* ui_click,
    SenTwinManagedBridgeError* error);
using SenTwinManagedReleaseInstanceFn = std::int32_t (SENTWIN_MANAGED_ABI_CALL*)(
    std::uint64_t instance_handle,
    std::uint64_t module_generation,
    SenTwinManagedBridgeError* error);
using SenTwinManagedUnloadModuleFn = std::int32_t (SENTWIN_MANAGED_ABI_CALL*)(
    std::uint64_t module_generation,
    std::uint32_t* load_context_collected,
    SenTwinManagedBridgeError* error);

struct SenTwinManagedExportTable {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    SenTwinManagedProbeUtf8Fn ProbeUtf8;
    SenTwinManagedProbeExceptionFn ProbeException;
    SenTwinManagedBridgeShutdownFn Shutdown;
    SenTwinManagedLoadModuleFn LoadModule;
    SenTwinManagedCreateInstanceFn CreateInstance;
    SenTwinManagedInvokeFn Invoke;
    SenTwinManagedReleaseInstanceFn ReleaseInstance;
    SenTwinManagedUnloadModuleFn UnloadModule;
};

using SenTwinManagedBridgeInitializeFn = std::int32_t (SENTWIN_MANAGED_ABI_CALL*)(
    const SenTwinNativeCallbackTable* callbacks,
    SenTwinManagedExportTable* exports,
    SenTwinManagedBridgeError* error);

} // extern "C"

#ifdef __cplusplus

#include <memory>
#include <functional>
#include <string>
#include <string_view>

namespace sentwin::runtime {

class ICSharpScriptHost;

using NativeManagedLogHandler = std::function<void(
    std::uint32_t level, std::string_view message)>;
void set_native_managed_log_handler(NativeManagedLogHandler handler);

struct NativeManagedBridgeResult {
    std::int32_t status = SenTwinManagedBridgeStatus_Success;
    std::string diagnostic;

    bool success() const noexcept {
        return status == SenTwinManagedBridgeStatus_Success;
    }
};

class NativeManagedBridge final {
public:
    NativeManagedBridge();
    ~NativeManagedBridge();
    NativeManagedBridge(const NativeManagedBridge&) = delete;
    NativeManagedBridge& operator=(const NativeManagedBridge&) = delete;

    NativeManagedBridgeResult initialize(
        SenTwinManagedBridgeInitializeFn initialize,
        std::uint32_t requested_abi_version =
            SENTWIN_MANAGED_BRIDGE_ABI_VERSION) noexcept;
    NativeManagedBridgeResult probe_utf8(std::string_view value) noexcept;
    NativeManagedBridgeResult probe_exception() noexcept;
    NativeManagedBridgeResult shutdown() noexcept;

    bool initialized() const noexcept;
    std::uint32_t abi_version() const noexcept;
    std::shared_ptr<ICSharpScriptHost> create_script_host();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

bool native_managed_bridge_layout_is_valid() noexcept;
const char* native_managed_bridge_status_name(std::int32_t status) noexcept;

} // namespace sentwin::runtime

#endif

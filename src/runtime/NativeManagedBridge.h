#pragma once

#include <cstddef>
#include <cstdint>

#if defined(_WIN32)
#define NEXUS_MANAGED_ABI_CALL __cdecl
#else
#define NEXUS_MANAGED_ABI_CALL
#endif

extern "C" {

static constexpr std::uint32_t NEXUS_MANAGED_BRIDGE_ABI_VERSION = 5;
static constexpr std::uint32_t NEXUS_MANAGED_BRIDGE_ERROR_CAPACITY = 512;

enum NexusManagedBridgeStatus : std::int32_t {
    NexusManagedBridgeStatus_Success = 0,
    NexusManagedBridgeStatus_InvalidArgument = 1,
    NexusManagedBridgeStatus_AbiVersionMismatch = 2,
    NexusManagedBridgeStatus_StructSizeMismatch = 3,
    NexusManagedBridgeStatus_InvalidUtf8 = 4,
    NexusManagedBridgeStatus_InvalidHandle = 5,
    NexusManagedBridgeStatus_NativeCallbackFailed = 6,
    NexusManagedBridgeStatus_ManagedException = 7,
    NexusManagedBridgeStatus_NotSupported = 8,
    NexusManagedBridgeStatus_InternalError = 9,
};

enum NexusManagedLogLevel : std::uint32_t {
    NexusManagedLogLevel_Trace = 0,
    NexusManagedLogLevel_Info = 1,
    NexusManagedLogLevel_Warning = 2,
    NexusManagedLogLevel_Error = 3,
};

enum NexusRuntimeMutationKind : std::uint32_t {
    NexusRuntimeMutationKind_None = 0,
    NexusRuntimeMutationKind_SetProperty = 1,
    NexusRuntimeMutationKind_InvokeCommand = 2,
    NexusRuntimeMutationKind_SetUiProperty = 3,
};

struct NexusUtf8StringView {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    const std::uint8_t* Data;
    std::uint64_t Length;
};

struct NexusNativeHandle {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    std::uint64_t Value;
    std::uint32_t Generation;
    std::uint32_t Reserved;
};

struct NexusManagedBridgeError {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    std::int32_t Code;
    std::uint32_t MessageLength;
    std::uint8_t Message[NEXUS_MANAGED_BRIDGE_ERROR_CAPACITY];
};

struct NexusRuntimeMutation {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    std::uint32_t Kind;
    std::uint32_t Reserved;
    NexusNativeHandle Target;
    NexusUtf8StringView Payload;
};

struct NexusManagedTransformSnapshot {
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

struct NexusManagedRigidbodySnapshot {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    std::uint64_t PhysicsGeneration;
    std::uint64_t ColliderId;
    float Mass;
    std::uint32_t Flags; // bit 0 gravity, bit 1 kinematic
    float LinearX, LinearY, LinearZ;
    float AngularX, AngularY, AngularZ;
};

struct NexusManagedPhysicsCommand {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    std::uint64_t PhysicsGeneration;
    std::uint32_t Kind;
    std::uint32_t ForceMode;
    float X, Y, Z, W;
    float Scalar;
    std::uint32_t Flag;
};

struct NexusManagedRaycastQuery {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    std::uint64_t PhysicsGeneration;
    float OriginX, OriginY, OriginZ;
    float DirectionX, DirectionY, DirectionZ;
    float MaxDistance;
    std::uint32_t LayerMask;
    std::uint32_t QueryTriggerInteraction;
};

struct NexusManagedRaycastHit {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    std::uint64_t PhysicsGeneration;
    std::uint64_t ColliderId;
    NexusUtf8StringView GameObjectId;
    float PointX, PointY, PointZ;
    float NormalX, NormalY, NormalZ;
    float Distance;
    std::uint32_t Hit;
    std::uint32_t IsTrigger;
};

struct NexusManagedContactSnapshot {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    std::uint64_t PhysicsGeneration;
    NexusUtf8StringView GameObjectA;
    NexusUtf8StringView GameObjectB;
    std::uint64_t ColliderA;
    std::uint64_t ColliderB;
    float PointX, PointY, PointZ;
    float NormalX, NormalY, NormalZ;
    float RelativeX, RelativeY, RelativeZ;
    std::uint32_t IsTrigger;
};

struct NexusManagedUiClickSnapshot {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    NexusUtf8StringView TargetGameObjectId;
    std::uint64_t FrameSequence;
};

enum NexusInputActionSnapshotFlags : std::uint32_t {
    NexusInputActionSnapshotFlag_GameViewFocused = 1u << 0,
};

struct NexusInputActionStateSnapshot {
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

struct NexusInputActionSnapshotView {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    std::uint64_t ProjectUuidHash;
    std::uint64_t PlaySessionGeneration;
    std::uint64_t InputGeneration;
    std::uint64_t FrameSequence;
    std::uint64_t ActionAssetGeneration;
    const NexusInputActionStateSnapshot* States;
    std::uint32_t StateCount;
    std::uint32_t Flags;
    float LegacyMoveX;
    float LegacyMoveY;
};

using NexusManagedLogCallback = std::int32_t (NEXUS_MANAGED_ABI_CALL*)(
    const NexusNativeHandle* bridge_handle,
    std::uint32_t level,
    const NexusUtf8StringView* message,
    NexusManagedBridgeError* error);
using NexusValidateObjectCallback = std::int32_t (NEXUS_MANAGED_ABI_CALL*)(
    const NexusNativeHandle* bridge_handle,
    const NexusNativeHandle* object_handle,
    NexusManagedBridgeError* error);
using NexusSubmitRuntimeMutationCallback = std::int32_t (NEXUS_MANAGED_ABI_CALL*)(
    const NexusNativeHandle* bridge_handle,
    const NexusRuntimeMutation* mutation,
    NexusManagedBridgeError* error);
using NexusReadLocalTransformCallback = std::int32_t (NEXUS_MANAGED_ABI_CALL*)(
    const NexusNativeHandle* bridge_handle,
    const NexusNativeHandle* object_handle,
    NexusManagedTransformSnapshot* transform,
    NexusManagedBridgeError* error);
using NexusReadRigidbodyCallback = std::int32_t (NEXUS_MANAGED_ABI_CALL*)(
    const NexusNativeHandle*, const NexusNativeHandle*,
    NexusManagedRigidbodySnapshot*, NexusManagedBridgeError*);
using NexusSubmitPhysicsCommandCallback = std::int32_t (NEXUS_MANAGED_ABI_CALL*)(
    const NexusNativeHandle*, const NexusNativeHandle*,
    const NexusManagedPhysicsCommand*, NexusManagedBridgeError*);
using NexusPhysicsRaycastCallback = std::int32_t (NEXUS_MANAGED_ABI_CALL*)(
    const NexusNativeHandle*, const NexusManagedRaycastQuery*,
    NexusManagedRaycastHit*, NexusManagedBridgeError*);
using NexusValidatePhysicsObjectCallback = std::int32_t (NEXUS_MANAGED_ABI_CALL*)(
    const NexusNativeHandle*, const NexusUtf8StringView*,
    std::uint64_t, std::uint64_t, NexusManagedBridgeError*);

struct NexusNativeCallbackTable {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    NexusNativeHandle BridgeHandle;
    NexusManagedLogCallback Log;
    NexusValidateObjectCallback ValidateObject;
    NexusSubmitRuntimeMutationCallback SubmitRuntimeMutation;
    NexusReadLocalTransformCallback ReadLocalTransform;
    NexusReadRigidbodyCallback ReadRigidbody;
    NexusSubmitPhysicsCommandCallback SubmitPhysicsCommand;
    NexusPhysicsRaycastCallback PhysicsRaycast;
    NexusValidatePhysicsObjectCallback ValidatePhysicsObject;
};

using NexusManagedProbeUtf8Fn = std::int32_t (NEXUS_MANAGED_ABI_CALL*)(
    const NexusUtf8StringView* value,
    NexusManagedBridgeError* error);
using NexusManagedProbeExceptionFn = std::int32_t (NEXUS_MANAGED_ABI_CALL*)(
    NexusManagedBridgeError* error);
using NexusManagedBridgeShutdownFn = std::int32_t (NEXUS_MANAGED_ABI_CALL*)(
    NexusManagedBridgeError* error);
using NexusManagedLoadModuleFn = std::int32_t (NEXUS_MANAGED_ABI_CALL*)(
    const NexusUtf8StringView* assembly_path,
    std::uint64_t generation,
    NexusManagedBridgeError* error);
using NexusManagedCreateInstanceFn = std::int32_t (NEXUS_MANAGED_ABI_CALL*)(
    const NexusUtf8StringView* type_id,
    const NexusUtf8StringView* game_object_id,
    std::uint64_t runtime_handle,
    std::uint64_t play_session,
    std::uint32_t object_generation,
    std::uint64_t module_generation,
    std::uint64_t* instance_handle,
    NexusManagedBridgeError* error);
using NexusManagedInvokeFn = std::int32_t (NEXUS_MANAGED_ABI_CALL*)(
    std::uint64_t instance_handle,
    std::uint64_t module_generation,
    std::uint32_t callback,
    float delta_time,
    float fixed_delta_time,
    std::uint64_t tick,
    const NexusInputActionSnapshotView* input,
    const NexusManagedContactSnapshot* contact,
    const NexusManagedUiClickSnapshot* ui_click,
    NexusManagedBridgeError* error);
using NexusManagedReleaseInstanceFn = std::int32_t (NEXUS_MANAGED_ABI_CALL*)(
    std::uint64_t instance_handle,
    std::uint64_t module_generation,
    NexusManagedBridgeError* error);
using NexusManagedUnloadModuleFn = std::int32_t (NEXUS_MANAGED_ABI_CALL*)(
    std::uint64_t module_generation,
    std::uint32_t* load_context_collected,
    NexusManagedBridgeError* error);

struct NexusManagedExportTable {
    std::uint32_t Size;
    std::uint32_t AbiVersion;
    NexusManagedProbeUtf8Fn ProbeUtf8;
    NexusManagedProbeExceptionFn ProbeException;
    NexusManagedBridgeShutdownFn Shutdown;
    NexusManagedLoadModuleFn LoadModule;
    NexusManagedCreateInstanceFn CreateInstance;
    NexusManagedInvokeFn Invoke;
    NexusManagedReleaseInstanceFn ReleaseInstance;
    NexusManagedUnloadModuleFn UnloadModule;
};

using NexusManagedBridgeInitializeFn = std::int32_t (NEXUS_MANAGED_ABI_CALL*)(
    const NexusNativeCallbackTable* callbacks,
    NexusManagedExportTable* exports,
    NexusManagedBridgeError* error);

} // extern "C"

#ifdef __cplusplus

#include <memory>
#include <functional>
#include <string>
#include <string_view>

namespace nexus::runtime {

class ICSharpScriptHost;

using NativeManagedLogHandler = std::function<void(
    std::uint32_t level, std::string_view message)>;
void set_native_managed_log_handler(NativeManagedLogHandler handler);

struct NativeManagedBridgeResult {
    std::int32_t status = NexusManagedBridgeStatus_Success;
    std::string diagnostic;

    bool success() const noexcept {
        return status == NexusManagedBridgeStatus_Success;
    }
};

class NativeManagedBridge final {
public:
    NativeManagedBridge();
    ~NativeManagedBridge();
    NativeManagedBridge(const NativeManagedBridge&) = delete;
    NativeManagedBridge& operator=(const NativeManagedBridge&) = delete;

    NativeManagedBridgeResult initialize(
        NexusManagedBridgeInitializeFn initialize,
        std::uint32_t requested_abi_version =
            NEXUS_MANAGED_BRIDGE_ABI_VERSION) noexcept;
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

} // namespace nexus::runtime

#endif

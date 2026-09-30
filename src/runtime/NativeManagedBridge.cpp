#include "NativeManagedBridge.h"
#include "CSharpScriptRuntime.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstring>
#include <limits>
#include <mutex>
#include <map>
#include <atomic>
#include <type_traits>
#include <utility>
#include <cstddef>

namespace nexus::runtime {
namespace {

static_assert(sizeof(NexusInputActionStateSnapshot) ==
    sizeof(nexus::input::InputActionStateSnapshot));
static_assert(offsetof(NexusInputActionStateSnapshot, ActionUuidHash) ==
    offsetof(nexus::input::InputActionStateSnapshot, action_uuid_hash));
static_assert(offsetof(NexusInputActionStateSnapshot, ValueX) ==
    offsetof(nexus::input::InputActionStateSnapshot, value_x));

std::mutex managed_log_handler_mutex;
NativeManagedLogHandler managed_log_handler;
thread_local RuntimeBehaviorContext* managed_invocation_context = nullptr;
thread_local std::uint64_t managed_invocation_handle = 0;
thread_local std::uint32_t managed_invocation_generation = 0;

template <typename T>
bool valid_header(const T* value) noexcept {
    return value != nullptr && value->Size == sizeof(T) &&
        value->AbiVersion == NEXUS_MANAGED_BRIDGE_ABI_VERSION;
}

bool valid_utf8_bytes(const std::uint8_t* data, std::size_t length) noexcept {
    if (length == 0) return true;
    if (data == nullptr) return false;
    std::size_t index = 0;
    while (index < length) {
        const std::uint8_t lead = data[index++];
        std::uint32_t code_point = 0;
        std::size_t continuation_count = 0;
        if (lead <= 0x7F) continue;
        if (lead >= 0xC2 && lead <= 0xDF) {
            code_point = lead & 0x1F;
            continuation_count = 1;
        } else if (lead >= 0xE0 && lead <= 0xEF) {
            code_point = lead & 0x0F;
            continuation_count = 2;
        } else if (lead >= 0xF0 && lead <= 0xF4) {
            code_point = lead & 0x07;
            continuation_count = 3;
        } else {
            return false;
        }
        if (continuation_count > length - index) return false;
        for (std::size_t offset = 0; offset < continuation_count; ++offset) {
            const std::uint8_t continuation = data[index++];
            if ((continuation & 0xC0) != 0x80) return false;
            code_point = (code_point << 6) | (continuation & 0x3F);
        }
        if ((continuation_count == 1 && code_point < 0x80) ||
            (continuation_count == 2 && code_point < 0x800) ||
            (continuation_count == 3 && code_point < 0x10000) ||
            (code_point >= 0xD800 && code_point <= 0xDFFF) ||
            code_point > 0x10FFFF)
            return false;
    }
    return true;
}

void reset_error(NexusManagedBridgeError* error) noexcept {
    if (error == nullptr) return;
    *error = {};
    error->Size = sizeof(*error);
    error->AbiVersion = NEXUS_MANAGED_BRIDGE_ABI_VERSION;
}

void set_error(
    NexusManagedBridgeError* error,
    std::int32_t code,
    std::string_view message) noexcept {
    if (error == nullptr) return;
    reset_error(error);
    error->Code = code;
    const auto length = std::min<std::size_t>(
        message.size(), NEXUS_MANAGED_BRIDGE_ERROR_CAPACITY);
    if (length != 0)
        std::memcpy(error->Message, message.data(), length);
    error->MessageLength = static_cast<std::uint32_t>(length);
}

std::string error_message(
    const NexusManagedBridgeError& error,
    std::int32_t status) {
    const auto length = std::min<std::size_t>(
        error.MessageLength, NEXUS_MANAGED_BRIDGE_ERROR_CAPACITY);
    if (length != 0 && valid_utf8_bytes(error.Message, length))
        return std::string(
            reinterpret_cast<const char*>(error.Message), length);
    return native_managed_bridge_status_name(status);
}

std::int32_t NEXUS_MANAGED_ABI_CALL log_callback(
    const NexusNativeHandle* bridge_handle,
    std::uint32_t level,
    const NexusUtf8StringView* message,
    NexusManagedBridgeError* error) noexcept {
    try {
        reset_error(error);
        if (!valid_header(bridge_handle) || bridge_handle->Value == 0 ||
            bridge_handle->Generation == 0) {
            set_error(error, NexusManagedBridgeStatus_InvalidHandle,
                "Native bridge handle is invalid");
            return NexusManagedBridgeStatus_InvalidHandle;
        }
        if (!valid_header(message) ||
            message->Length > std::numeric_limits<std::size_t>::max() ||
            !valid_utf8_bytes(message->Data,
                static_cast<std::size_t>(message->Length))) {
            set_error(error, NexusManagedBridgeStatus_InvalidUtf8,
                "Log message is not valid UTF-8");
            return NexusManagedBridgeStatus_InvalidUtf8;
        }
        NativeManagedLogHandler handler;
        {
            std::scoped_lock lock(managed_log_handler_mutex);
            handler = managed_log_handler;
        }
        if (handler) handler(level, std::string_view(
            reinterpret_cast<const char*>(message->Data),
            static_cast<std::size_t>(message->Length)));
        return NexusManagedBridgeStatus_Success;
    } catch (...) {
        set_error(error, NexusManagedBridgeStatus_InternalError,
            "Native log callback failed");
        return NexusManagedBridgeStatus_InternalError;
    }
}

std::int32_t NEXUS_MANAGED_ABI_CALL validate_object_callback(
    const NexusNativeHandle* bridge_handle,
    const NexusNativeHandle* object_handle,
    NexusManagedBridgeError* error) noexcept {
    try {
        reset_error(error);
        if (!valid_header(bridge_handle) || !valid_header(object_handle) ||
            bridge_handle->Value == 0 || bridge_handle->Generation == 0 ||
            object_handle->Value == 0 || object_handle->Generation == 0) {
            set_error(error, NexusManagedBridgeStatus_InvalidHandle,
                "Stable native Handle + Generation is invalid");
            return NexusManagedBridgeStatus_InvalidHandle;
        }
        if (object_handle->Value != bridge_handle->Value &&
            (managed_invocation_context == nullptr ||
             object_handle->Value != managed_invocation_handle ||
             object_handle->Generation != managed_invocation_generation)) {
            set_error(error, NexusManagedBridgeStatus_InvalidHandle,
                "Native object Handle is outside the active Script callback");
            return NexusManagedBridgeStatus_InvalidHandle;
        }
        return NexusManagedBridgeStatus_Success;
    } catch (...) {
        set_error(error, NexusManagedBridgeStatus_InternalError,
            "Native object validation callback failed");
        return NexusManagedBridgeStatus_InternalError;
    }
}

std::int32_t NEXUS_MANAGED_ABI_CALL submit_mutation_callback(
    const NexusNativeHandle* bridge_handle,
    const NexusRuntimeMutation* mutation,
    NexusManagedBridgeError* error) noexcept {
    try {
        reset_error(error);
        if (!valid_header(bridge_handle) || !valid_header(mutation) ||
            !valid_header(&mutation->Target) ||
            !valid_header(&mutation->Payload)) {
            set_error(error, NexusManagedBridgeStatus_InvalidArgument,
                "Runtime Mutation request layout is invalid");
            return NexusManagedBridgeStatus_InvalidArgument;
        }
        if (managed_invocation_context == nullptr ||
            mutation->Target.Value != managed_invocation_handle ||
            mutation->Target.Generation != managed_invocation_generation) {
            set_error(error, NexusManagedBridgeStatus_InvalidHandle,
                "Runtime Mutation target is outside the active Script callback");
            return NexusManagedBridgeStatus_InvalidHandle;
        }
        if (mutation->Kind != NexusRuntimeMutationKind_SetProperty ||
            mutation->Payload.Length > std::numeric_limits<std::size_t>::max() ||
            !valid_utf8_bytes(mutation->Payload.Data,
                static_cast<std::size_t>(mutation->Payload.Length))) {
            set_error(error, NexusManagedBridgeStatus_InvalidArgument,
                "Runtime Mutation payload is invalid");
            return NexusManagedBridgeStatus_InvalidArgument;
        }
        const std::string_view json_text(
            reinterpret_cast<const char*>(mutation->Payload.Data),
            static_cast<std::size_t>(mutation->Payload.Length));
        const auto json = nlohmann::json::parse(json_text);
        auto transform = managed_invocation_context->local_transform();
        if (!transform) {
            set_error(error, NexusManagedBridgeStatus_InvalidHandle,
                "Runtime Transform is unavailable");
            return NexusManagedBridgeStatus_InvalidHandle;
        }
        const auto read_number = [](const nlohmann::json& value,
                                     const char* lower,
                                     const char* upper,
                                     float fallback) {
            if (value.contains(lower) && value[lower].is_number())
                return value[lower].get<float>();
            if (value.contains(upper) && value[upper].is_number())
                return value[upper].get<float>();
            return fallback;
        };
        if (json.contains("position") && !json["position"].is_null()) {
            const auto& value = json["position"];
            transform->position = {
                read_number(value, "x", "X", transform->position.x),
                read_number(value, "y", "Y", transform->position.y),
                read_number(value, "z", "Z", transform->position.z)};
        }
        if (json.contains("rotation") && !json["rotation"].is_null()) {
            const auto& value = json["rotation"];
            transform->rotation = {
                read_number(value, "w", "W", transform->rotation.w),
                read_number(value, "x", "X", transform->rotation.x),
                read_number(value, "y", "Y", transform->rotation.y),
                read_number(value, "z", "Z", transform->rotation.z)};
        }
        if (json.contains("scale") && !json["scale"].is_null()) {
            const auto& value = json["scale"];
            transform->scale = {
                read_number(value, "x", "X", transform->scale.x),
                read_number(value, "y", "Y", transform->scale.y),
                read_number(value, "z", "Z", transform->scale.z)};
        }
        const auto result = managed_invocation_context->set_runtime_transform(
            managed_invocation_context->game_object_id, *transform);
        if (!result.success()) {
            set_error(error, NexusManagedBridgeStatus_NativeCallbackFailed,
                result.diagnostic);
            return NexusManagedBridgeStatus_NativeCallbackFailed;
        }
        return NexusManagedBridgeStatus_Success;
    } catch (...) {
        set_error(error, NexusManagedBridgeStatus_InternalError,
            "Runtime Mutation callback failed");
        return NexusManagedBridgeStatus_InternalError;
    }
}

std::int32_t NEXUS_MANAGED_ABI_CALL read_local_transform_callback(
    const NexusNativeHandle* bridge_handle,
    const NexusNativeHandle* object_handle,
    NexusManagedTransformSnapshot* transform,
    NexusManagedBridgeError* error) noexcept {
    try {
        reset_error(error);
        if (!valid_header(bridge_handle) || !valid_header(object_handle) ||
            transform == nullptr ||
            transform->Size != sizeof(NexusManagedTransformSnapshot) ||
            transform->AbiVersion != NEXUS_MANAGED_BRIDGE_ABI_VERSION ||
            managed_invocation_context == nullptr ||
            object_handle->Value != managed_invocation_handle ||
            object_handle->Generation != managed_invocation_generation) {
            set_error(error, NexusManagedBridgeStatus_InvalidHandle,
                "Runtime Transform Handle is invalid");
            return NexusManagedBridgeStatus_InvalidHandle;
        }
        const auto current = managed_invocation_context->local_transform();
        if (!current) {
            set_error(error, NexusManagedBridgeStatus_InvalidHandle,
                "Runtime Transform is unavailable");
            return NexusManagedBridgeStatus_InvalidHandle;
        }
        transform->PositionX = current->position.x;
        transform->PositionY = current->position.y;
        transform->PositionZ = current->position.z;
        transform->RotationX = current->rotation.x;
        transform->RotationY = current->rotation.y;
        transform->RotationZ = current->rotation.z;
        transform->RotationW = current->rotation.w;
        transform->ScaleX = current->scale.x;
        transform->ScaleY = current->scale.y;
        transform->ScaleZ = current->scale.z;
        return NexusManagedBridgeStatus_Success;
    } catch (...) {
        set_error(error, NexusManagedBridgeStatus_InternalError,
            "Runtime Transform read failed");
        return NexusManagedBridgeStatus_InternalError;
    }
}

NativeManagedBridgeResult result_from(
    std::int32_t status,
    const NexusManagedBridgeError& error) {
    return {status, status == NexusManagedBridgeStatus_Success
        ? std::string{} : error_message(error, status)};
}

NexusUtf8StringView utf8_view(std::string_view value) noexcept {
    return {sizeof(NexusUtf8StringView), NEXUS_MANAGED_BRIDGE_ABI_VERSION,
        reinterpret_cast<const std::uint8_t*>(value.data()), value.size()};
}

std::string path_utf8(const std::filesystem::path& path) {
    const auto value = path.u8string();
    return {reinterpret_cast<const char*>(value.data()), value.size()};
}

class DotNetManagedScriptHost final : public ICSharpScriptHost {
public:
    explicit DotNetManagedScriptHost(NexusManagedExportTable exports)
        : exports_(exports) {}

    RuntimeBehaviorResult load_module(
        const std::filesystem::path& assembly_path,
        std::uint64_t generation) override {
        const auto path = path_utf8(assembly_path);
        const auto view = utf8_view(path);
        NexusManagedBridgeError error{};
        reset_error(&error);
        const auto status = exports_.LoadModule(&view, generation, &error);
        return status == NexusManagedBridgeStatus_Success
            ? RuntimeBehaviorResult::ok()
            : RuntimeBehaviorResult::failed(error_message(error, status));
    }

    CSharpHostInstanceResult create_instance(
        const std::string& script_type_id,
        const nexus::scene::ScriptComponent&,
        const RuntimeBehaviorContext& context,
        std::uint64_t module_generation) override {
        if (!context.valid())
            return {ScriptResultStatus::InstanceFailed, {},
                "RuntimeBehaviorContext is invalid"};
        const auto type = utf8_view(script_type_id);
        const auto object_id = utf8_view(context.game_object_id.value());
        const auto native_handle = next_native_handle_.fetch_add(1);
        const auto object_generation = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(context.runtime_epoch.value(),
                std::numeric_limits<std::uint32_t>::max()));
        std::uint64_t managed_handle = 0;
        NexusManagedBridgeError error{};
        reset_error(&error);
        const auto status = exports_.CreateInstance(
            &type, &object_id, native_handle,
            context.play_session_generation.value(),
            object_generation == 0 ? 1u : object_generation,
            module_generation, &managed_handle, &error);
        if (status != NexusManagedBridgeStatus_Success || managed_handle == 0)
            return {ScriptResultStatus::InstanceFailed, {},
                error_message(error, status)};
        {
            std::scoped_lock lock(mutex_);
            instances_[managed_handle] = {
                native_handle, object_generation == 0 ? 1u : object_generation,
                module_generation};
        }
        return {ScriptResultStatus::Success,
            {managed_handle, module_generation}, {}};
    }

    RuntimeBehaviorResult invoke(
        ManagedScriptInstanceHandle handle,
        ScriptLifecycleCallback callback,
        RuntimeBehaviorContext& context) override {
        InstanceIdentity identity;
        {
            std::scoped_lock lock(mutex_);
            const auto found = instances_.find(handle.value);
            if (found == instances_.end() ||
                found->second.module_generation != handle.generation)
                return RuntimeBehaviorResult::failed(
                    "Managed Script instance Handle + Generation is invalid");
            identity = found->second;
        }
        struct InvocationScope {
            RuntimeBehaviorContext* previous_context = managed_invocation_context;
            std::uint64_t previous_handle = managed_invocation_handle;
            std::uint32_t previous_generation = managed_invocation_generation;
            InvocationScope(RuntimeBehaviorContext& context,
                            const InstanceIdentity& identity) {
                managed_invocation_context = &context;
                managed_invocation_handle = identity.native_handle;
                managed_invocation_generation = identity.object_generation;
            }
            ~InvocationScope() {
                managed_invocation_context = previous_context;
                managed_invocation_handle = previous_handle;
                managed_invocation_generation = previous_generation;
            }
        } scope(context, identity);
        NexusManagedBridgeError error{};
        reset_error(&error);
        if (!context.input || !context.input->valid_for(
                context.project_uuid,
                context.play_session_generation.value()))
            return RuntimeBehaviorResult::failed(
                "Managed Script input snapshot is expired",
                RuntimeBehaviorStatus::AsyncResultExpired);
        const auto& input = *context.input;
        NexusInputActionSnapshotView input_view{
            sizeof(NexusInputActionSnapshotView),
            NEXUS_MANAGED_BRIDGE_ABI_VERSION,
            nexus::input::stable_input_identifier_hash(input.project_uuid),
            input.play_session_generation,
            input.input_generation,
            input.frame_sequence,
            input.action_asset_generation,
            reinterpret_cast<const NexusInputActionStateSnapshot*>(
                input.actions.data()),
            static_cast<std::uint32_t>(input.actions.size()),
            input.game_view_focused
                ? NexusInputActionSnapshotFlag_GameViewFocused : 0u,
            input.move_axis.x,
            input.move_axis.y};
        const auto status = exports_.Invoke(
            handle.value, handle.generation,
            static_cast<std::uint32_t>(callback),
            context.delta_time, context.fixed_delta_time,
            input.frame_sequence, &input_view, &error);
        if (status == NexusManagedBridgeStatus_Success)
            return RuntimeBehaviorResult::ok();
        auto result = RuntimeBehaviorResult::failed(error_message(error, status));
        result.managed_stack = result.diagnostic;
        return result;
    }

    void release_instance(ManagedScriptInstanceHandle handle) noexcept override {
        try {
            {
                std::scoped_lock lock(mutex_);
                if (instances_.erase(handle.value) == 0) return;
            }
            NexusManagedBridgeError error{};
            reset_error(&error);
            (void)exports_.ReleaseInstance(
                handle.value, handle.generation, &error);
        } catch (...) {}
    }

    CSharpHostUnloadResult unload_module(
        std::uint64_t generation) noexcept override {
        try {
            {
                std::scoped_lock lock(mutex_);
                for (auto it = instances_.begin(); it != instances_.end();) {
                    if (it->second.module_generation == generation)
                        it = instances_.erase(it);
                    else
                        ++it;
                }
            }
            std::uint32_t collected = 0;
            NexusManagedBridgeError error{};
            reset_error(&error);
            const auto status = exports_.UnloadModule(
                generation, &collected, &error);
            return {status == NexusManagedBridgeStatus_Success,
                collected != 0,
                status == NexusManagedBridgeStatus_Success
                    ? std::string{} : error_message(error, status)};
        } catch (...) {
            return {false, false, "Managed module unload failed"};
        }
    }

private:
    struct InstanceIdentity {
        std::uint64_t native_handle = 0;
        std::uint32_t object_generation = 0;
        std::uint64_t module_generation = 0;
    };
    NexusManagedExportTable exports_{};
    std::atomic_uint64_t next_native_handle_{2};
    std::mutex mutex_;
    std::map<std::uint64_t, InstanceIdentity> instances_;
};

static_assert(std::is_standard_layout_v<NexusUtf8StringView>);
static_assert(std::is_trivially_copyable_v<NexusUtf8StringView>);
static_assert(std::is_standard_layout_v<NexusNativeHandle>);
static_assert(std::is_trivially_copyable_v<NexusNativeHandle>);
static_assert(std::is_standard_layout_v<NexusManagedBridgeError>);
static_assert(std::is_trivially_copyable_v<NexusManagedBridgeError>);
static_assert(std::is_standard_layout_v<NexusRuntimeMutation>);
static_assert(std::is_trivially_copyable_v<NexusRuntimeMutation>);
static_assert(std::is_standard_layout_v<NexusNativeCallbackTable>);
static_assert(std::is_trivially_copyable_v<NexusNativeCallbackTable>);
static_assert(std::is_standard_layout_v<NexusManagedExportTable>);
static_assert(std::is_trivially_copyable_v<NexusManagedExportTable>);

} // namespace

void set_native_managed_log_handler(NativeManagedLogHandler handler) {
    std::scoped_lock lock(managed_log_handler_mutex);
    managed_log_handler = std::move(handler);
}

struct NativeManagedBridge::Impl {
    NexusNativeCallbackTable callbacks{};
    NexusManagedExportTable exports{};
    bool ready = false;

    void reset() noexcept {
        callbacks = {};
        exports = {};
        ready = false;
    }
};

NativeManagedBridge::NativeManagedBridge() : impl_(std::make_unique<Impl>()) {}
NativeManagedBridge::~NativeManagedBridge() { shutdown(); }

NativeManagedBridgeResult NativeManagedBridge::initialize(
    NexusManagedBridgeInitializeFn initialize,
    std::uint32_t requested_abi_version) noexcept {
    if (impl_->ready)
        return requested_abi_version == impl_->exports.AbiVersion
            ? NativeManagedBridgeResult{}
            : NativeManagedBridgeResult{
                NexusManagedBridgeStatus_AbiVersionMismatch,
                "NativeManagedBridge is already initialized with another ABI"};
    if (initialize == nullptr)
        return {NexusManagedBridgeStatus_InvalidArgument,
            "Managed bridge initializer is missing"};

    impl_->callbacks.Size = sizeof(impl_->callbacks);
    impl_->callbacks.AbiVersion = requested_abi_version;
    impl_->callbacks.BridgeHandle = {
        sizeof(NexusNativeHandle), requested_abi_version, 1, 1, 0};
    impl_->callbacks.Log = log_callback;
    impl_->callbacks.ValidateObject = validate_object_callback;
    impl_->callbacks.SubmitRuntimeMutation = submit_mutation_callback;
    impl_->callbacks.ReadLocalTransform = read_local_transform_callback;
    impl_->exports.Size = sizeof(impl_->exports);
    impl_->exports.AbiVersion = requested_abi_version;

    NexusManagedBridgeError error{};
    reset_error(&error);
    const std::int32_t status = initialize(
        &impl_->callbacks, &impl_->exports, &error);
    if (status != NexusManagedBridgeStatus_Success) {
        const auto result = result_from(status, error);
        impl_->reset();
        return result;
    }
    if (impl_->exports.Size != sizeof(impl_->exports) ||
        impl_->exports.AbiVersion != NEXUS_MANAGED_BRIDGE_ABI_VERSION ||
        impl_->exports.ProbeUtf8 == nullptr ||
        impl_->exports.ProbeException == nullptr ||
        impl_->exports.Shutdown == nullptr ||
        impl_->exports.LoadModule == nullptr ||
        impl_->exports.CreateInstance == nullptr ||
        impl_->exports.Invoke == nullptr ||
        impl_->exports.ReleaseInstance == nullptr ||
        impl_->exports.UnloadModule == nullptr) {
        impl_->reset();
        return {NexusManagedBridgeStatus_StructSizeMismatch,
            "Managed export table layout is incompatible"};
    }
    impl_->ready = true;
    return {};
}

NativeManagedBridgeResult NativeManagedBridge::probe_utf8(
    std::string_view value) noexcept {
    if (!impl_->ready)
        return {NexusManagedBridgeStatus_InvalidArgument,
            "NativeManagedBridge is not initialized"};
    NexusUtf8StringView view{
        sizeof(NexusUtf8StringView), NEXUS_MANAGED_BRIDGE_ABI_VERSION,
        reinterpret_cast<const std::uint8_t*>(value.data()), value.size()};
    NexusManagedBridgeError error{};
    reset_error(&error);
    return result_from(impl_->exports.ProbeUtf8(&view, &error), error);
}

NativeManagedBridgeResult NativeManagedBridge::probe_exception() noexcept {
    if (!impl_->ready)
        return {NexusManagedBridgeStatus_InvalidArgument,
            "NativeManagedBridge is not initialized"};
    NexusManagedBridgeError error{};
    reset_error(&error);
    return result_from(impl_->exports.ProbeException(&error), error);
}

NativeManagedBridgeResult NativeManagedBridge::shutdown() noexcept {
    NativeManagedBridgeResult result;
    if (impl_->ready && impl_->exports.Shutdown != nullptr) {
        NexusManagedBridgeError error{};
        reset_error(&error);
        result = result_from(impl_->exports.Shutdown(&error), error);
    }
    impl_->reset();
    return result;
}

bool NativeManagedBridge::initialized() const noexcept { return impl_->ready; }
std::uint32_t NativeManagedBridge::abi_version() const noexcept {
    return impl_->ready ? impl_->exports.AbiVersion : 0;
}

std::shared_ptr<ICSharpScriptHost> NativeManagedBridge::create_script_host() {
    if (!impl_->ready) return {};
    return std::make_shared<DotNetManagedScriptHost>(impl_->exports);
}

bool native_managed_bridge_layout_is_valid() noexcept {
    return offsetof(NexusUtf8StringView, Size) == 0 &&
        offsetof(NexusUtf8StringView, AbiVersion) == 4 &&
        offsetof(NexusNativeHandle, Size) == 0 &&
        offsetof(NexusNativeHandle, AbiVersion) == 4 &&
        offsetof(NexusManagedBridgeError, Size) == 0 &&
        offsetof(NexusManagedBridgeError, AbiVersion) == 4 &&
        offsetof(NexusRuntimeMutation, Size) == 0 &&
        offsetof(NexusRuntimeMutation, AbiVersion) == 4 &&
        offsetof(NexusInputActionStateSnapshot, ActionUuidHash) == 8 &&
        offsetof(NexusInputActionStateSnapshot, ActionNameHash) == 16 &&
        sizeof(NexusInputActionStateSnapshot) == 32 &&
        offsetof(NexusInputActionSnapshotView, States) == 48 &&
        offsetof(NexusInputActionSnapshotView, StateCount) == 56 &&
        sizeof(NexusInputActionSnapshotView) == 72 &&
        offsetof(NexusNativeCallbackTable, Size) == 0 &&
        offsetof(NexusNativeCallbackTable, AbiVersion) == 4 &&
        offsetof(NexusManagedExportTable, Size) == 0 &&
        offsetof(NexusManagedExportTable, AbiVersion) == 4 &&
        sizeof(NexusManagedBridgeError) ==
            16 + NEXUS_MANAGED_BRIDGE_ERROR_CAPACITY;
}

const char* native_managed_bridge_status_name(std::int32_t status) noexcept {
    switch (status) {
    case NexusManagedBridgeStatus_Success: return "Success";
    case NexusManagedBridgeStatus_InvalidArgument: return "InvalidArgument";
    case NexusManagedBridgeStatus_AbiVersionMismatch: return "AbiVersionMismatch";
    case NexusManagedBridgeStatus_StructSizeMismatch: return "StructSizeMismatch";
    case NexusManagedBridgeStatus_InvalidUtf8: return "InvalidUtf8";
    case NexusManagedBridgeStatus_InvalidHandle: return "InvalidHandle";
    case NexusManagedBridgeStatus_NativeCallbackFailed: return "NativeCallbackFailed";
    case NexusManagedBridgeStatus_ManagedException: return "ManagedException";
    case NexusManagedBridgeStatus_NotSupported: return "NotSupported";
    case NexusManagedBridgeStatus_InternalError: return "InternalError";
    default: return "Unknown";
    }
}

} // namespace nexus::runtime

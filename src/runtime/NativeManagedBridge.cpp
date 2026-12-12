#include "NativeManagedBridge.h"
#include "CSharpScriptRuntime.h"
#include "CameraQueryBridge.h"
#include "LocalLightBridge.h"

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

namespace sentwin::runtime {
namespace {

static_assert(sizeof(SenTwinInputActionStateSnapshot) ==
    sizeof(sentwin::input::InputActionStateSnapshot));
static_assert(offsetof(SenTwinInputActionStateSnapshot, ActionUuidHash) ==
    offsetof(sentwin::input::InputActionStateSnapshot, action_uuid_hash));
static_assert(offsetof(SenTwinInputActionStateSnapshot, ValueX) ==
    offsetof(sentwin::input::InputActionStateSnapshot, value_x));
static_assert(sizeof(SenTwinManagedRigidbodySnapshot) == 56);
static_assert(sizeof(SenTwinManagedPhysicsCommand) == 48);
static_assert(sizeof(SenTwinManagedRaycastQuery) == 56);
static_assert(sizeof(SenTwinManagedRaycastHit) == 88);
static_assert(sizeof(SenTwinManagedContactSnapshot) == 120);
static_assert(offsetof(SenTwinManagedContactSnapshot, GameObjectA) == 16);
static_assert(offsetof(SenTwinManagedContactSnapshot, ColliderA) == 64);
static_assert(offsetof(SenTwinManagedRaycastHit, GameObjectId) == 24);

std::mutex managed_log_handler_mutex;
NativeManagedLogHandler managed_log_handler;
thread_local RuntimeBehaviorContext* managed_invocation_context = nullptr;
thread_local std::uint64_t managed_invocation_handle = 0;
thread_local std::uint32_t managed_invocation_generation = 0;
SenTwinUtf8StringView utf8_view(std::string_view value) noexcept;

template <typename T>
bool valid_header(const T* value) noexcept {
    return value != nullptr && value->Size == sizeof(T) &&
        value->AbiVersion == SENTWIN_MANAGED_BRIDGE_ABI_VERSION;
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

void reset_error(SenTwinManagedBridgeError* error) noexcept {
    if (error == nullptr) return;
    *error = {};
    error->Size = sizeof(*error);
    error->AbiVersion = SENTWIN_MANAGED_BRIDGE_ABI_VERSION;
}

void set_error(
    SenTwinManagedBridgeError* error,
    std::int32_t code,
    std::string_view message) noexcept {
    if (error == nullptr) return;
    reset_error(error);
    error->Code = code;
    const auto length = std::min<std::size_t>(
        message.size(), SENTWIN_MANAGED_BRIDGE_ERROR_CAPACITY);
    if (length != 0)
        std::memcpy(error->Message, message.data(), length);
    error->MessageLength = static_cast<std::uint32_t>(length);
}

std::string error_message(
    const SenTwinManagedBridgeError& error,
    std::int32_t status) {
    const auto length = std::min<std::size_t>(
        error.MessageLength, SENTWIN_MANAGED_BRIDGE_ERROR_CAPACITY);
    if (length != 0 && valid_utf8_bytes(error.Message, length))
        return std::string(
            reinterpret_cast<const char*>(error.Message), length);
    return native_managed_bridge_status_name(status);
}

std::int32_t SENTWIN_MANAGED_ABI_CALL log_callback(
    const SenTwinNativeHandle* bridge_handle,
    std::uint32_t level,
    const SenTwinUtf8StringView* message,
    SenTwinManagedBridgeError* error) noexcept {
    try {
        reset_error(error);
        if (!valid_header(bridge_handle) || bridge_handle->Value == 0 ||
            bridge_handle->Generation == 0) {
            set_error(error, SenTwinManagedBridgeStatus_InvalidHandle,
                "Native bridge handle is invalid");
            return SenTwinManagedBridgeStatus_InvalidHandle;
        }
        if (!valid_header(message) ||
            message->Length > std::numeric_limits<std::size_t>::max() ||
            !valid_utf8_bytes(message->Data,
                static_cast<std::size_t>(message->Length))) {
            set_error(error, SenTwinManagedBridgeStatus_InvalidUtf8,
                "Log message is not valid UTF-8");
            return SenTwinManagedBridgeStatus_InvalidUtf8;
        }
        NativeManagedLogHandler handler;
        {
            std::scoped_lock lock(managed_log_handler_mutex);
            handler = managed_log_handler;
        }
        if (handler) handler(level, std::string_view(
            reinterpret_cast<const char*>(message->Data),
            static_cast<std::size_t>(message->Length)));
        return SenTwinManagedBridgeStatus_Success;
    } catch (...) {
        set_error(error, SenTwinManagedBridgeStatus_InternalError,
            "Native log callback failed");
        return SenTwinManagedBridgeStatus_InternalError;
    }
}

std::int32_t SENTWIN_MANAGED_ABI_CALL validate_object_callback(
    const SenTwinNativeHandle* bridge_handle,
    const SenTwinNativeHandle* object_handle,
    SenTwinManagedBridgeError* error) noexcept {
    try {
        reset_error(error);
        if (!valid_header(bridge_handle) || !valid_header(object_handle) ||
            bridge_handle->Value == 0 || bridge_handle->Generation == 0 ||
            object_handle->Value == 0 || object_handle->Generation == 0) {
            set_error(error, SenTwinManagedBridgeStatus_InvalidHandle,
                "Stable native Handle + Generation is invalid");
            return SenTwinManagedBridgeStatus_InvalidHandle;
        }
        if (object_handle->Value != bridge_handle->Value &&
            (managed_invocation_context == nullptr ||
             object_handle->Value != managed_invocation_handle ||
             object_handle->Generation != managed_invocation_generation)) {
            set_error(error, SenTwinManagedBridgeStatus_InvalidHandle,
                "Native object Handle is outside the active Script callback");
            return SenTwinManagedBridgeStatus_InvalidHandle;
        }
        return SenTwinManagedBridgeStatus_Success;
    } catch (...) {
        set_error(error, SenTwinManagedBridgeStatus_InternalError,
            "Native object validation callback failed");
        return SenTwinManagedBridgeStatus_InternalError;
    }
}

std::int32_t SENTWIN_MANAGED_ABI_CALL submit_mutation_callback(
    const SenTwinNativeHandle* bridge_handle,
    const SenTwinRuntimeMutation* mutation,
    SenTwinManagedBridgeError* error) noexcept {
    try {
        reset_error(error);
        if (!valid_header(bridge_handle) || !valid_header(mutation) ||
            !valid_header(&mutation->Target) ||
            !valid_header(&mutation->Payload)) {
            set_error(error, SenTwinManagedBridgeStatus_InvalidArgument,
                "Runtime Mutation request layout is invalid");
            return SenTwinManagedBridgeStatus_InvalidArgument;
        }
        if (managed_invocation_context == nullptr ||
            mutation->Target.Value != managed_invocation_handle ||
            mutation->Target.Generation != managed_invocation_generation) {
            set_error(error, SenTwinManagedBridgeStatus_InvalidHandle,
                "Runtime Mutation target is outside the active Script callback");
            return SenTwinManagedBridgeStatus_InvalidHandle;
        }
        if ((mutation->Kind != SenTwinRuntimeMutationKind_SetProperty &&
             mutation->Kind != SenTwinRuntimeMutationKind_SetUiProperty) ||
            mutation->Payload.Length > std::numeric_limits<std::size_t>::max() ||
            !valid_utf8_bytes(mutation->Payload.Data,
                static_cast<std::size_t>(mutation->Payload.Length))) {
            set_error(error, SenTwinManagedBridgeStatus_InvalidArgument,
                "Runtime Mutation payload is invalid");
            return SenTwinManagedBridgeStatus_InvalidArgument;
        }
        const std::string_view json_text(
            reinterpret_cast<const char*>(mutation->Payload.Data),
            static_cast<std::size_t>(mutation->Payload.Length));
        const auto json = nlohmann::json::parse(json_text);
        if (mutation->Kind == SenTwinRuntimeMutationKind_SetUiProperty) {
            if (!json.is_object() || !json.contains("target") ||
                !json["target"].is_string() || !json.contains("property") ||
                !json["property"].is_string() || !json.contains("value")) {
                set_error(error, SenTwinManagedBridgeStatus_InvalidArgument,
                    "Runtime UI mutation payload is malformed");
                return SenTwinManagedBridgeStatus_InvalidArgument;
            }
            const GameObjectId target = GameObjectId::from_string(
                json["target"].get<std::string>());
            const auto property = json["property"].get<std::string>();
            ComponentType type = ComponentType::Unknown;
            sentwin::scene::ComponentPropertyId property_id{};
            sentwin::scene::ComponentPropertyValue value;
            if (!target.valid()) {
                set_error(error, SenTwinManagedBridgeStatus_InvalidHandle,
                    "Runtime UI target GameObjectId is invalid");
                return SenTwinManagedBridgeStatus_InvalidHandle;
            }
            if(property=="active" && json["value"].is_boolean()) {
                const auto result=managed_invocation_context->set_runtime_active(target,json["value"].get<bool>());
                return result.success()?SenTwinManagedBridgeStatus_Success:SenTwinManagedBridgeStatus_NativeCallbackFailed;
            }
            if(property.starts_with("input:")) {
                const auto identity=json.value("instance",std::uint64_t{});
                const auto bound=managed_invocation_context->runtime_mutation->read_input_field(target,0);
                if(!identity||!bound||bound->component_identity!=identity)return SenTwinManagedBridgeStatus_InvalidHandle;
                RuntimeMutationRequest request;request.kind=RuntimeMutationRequest::Kind::EditInputField;
                request.target_id=target;request.component_identity=identity;
                const auto operation=property.substr(6);
                using Op=ui::RuntimeTextOperation;
                if(operation=="text"||operation=="silent") {
                    if(!json["value"].is_string())return SenTwinManagedBridgeStatus_InvalidArgument;
                    request.property_id=static_cast<std::uint32_t>(operation=="text"?Op::SetText:Op::SetTextSilent);
                    request.value=json["value"].get<std::string>();
                } else {
                    if(!json["value"].is_boolean())return SenTwinManagedBridgeStatus_InvalidArgument;
                    const auto op=operation=="focus"?Op::Focus:operation=="blur"?Op::Blur:operation=="interactable"?Op::Interactable:
                        operation=="readonly"?Op::ReadOnly:Op::Password;
                    if(operation!="focus"&&operation!="blur"&&operation!="interactable"&&operation!="readonly"&&operation!="password")return SenTwinManagedBridgeStatus_InvalidArgument;
                    request.property_id=static_cast<std::uint32_t>(op);request.value=json["value"].get<bool>();
                }
                return managed_invocation_context->submit_runtime_mutation(std::move(request)).success()?SenTwinManagedBridgeStatus_Success:SenTwinManagedBridgeStatus_NativeCallbackFailed;
            }
            if (property == "anchoredPosition" && json["value"].is_array() &&
                json["value"].size() == 2 && json["value"][0].is_number() && json["value"][1].is_number()) {
                type = ComponentType::UIRect;
                property_id = sentwin::scene::ComponentPropertyId::UIRectAnchoredPosition;
                value = glm::vec2(json["value"][0].get<float>(), json["value"][1].get<float>());
            } else if (property == "outline" && json["value"].is_array() &&
                       (json["value"].size() == 4 || json["value"].size() == 10)) {
                const auto& color = json["value"];
                if (!std::ranges::all_of(color, [](const auto& channel) { return channel.is_number(); }))
                    return SenTwinManagedBridgeStatus_InvalidArgument;
                RuntimeMutationRequest request;
                request.kind = RuntimeMutationRequest::Kind::SetOutline;
                request.target_id = target;
                RuntimeOutlineValue outline;
                outline.color = {color[0].get<float>(), color[1].get<float>(), color[2].get<float>(), color[3].get<float>()};
                if (color.size() == 10) {
                    outline.center = {color[4].get<float>(), color[5].get<float>(), color[6].get<float>()};
                    outline.half_size = {color[7].get<float>(), color[8].get<float>(), color[9].get<float>()};
                    if (glm::any(glm::lessThanEqual(outline.half_size, glm::vec3(0))))
                        return SenTwinManagedBridgeStatus_InvalidArgument;
                }
                request.value = outline;
                return managed_invocation_context->submit_runtime_mutation(std::move(request)).success()
                    ? SenTwinManagedBridgeStatus_Success : SenTwinManagedBridgeStatus_NativeCallbackFailed;
            } else if (property == "text" && json["value"].is_string()) {
                type = ComponentType::UIText;
                property_id = sentwin::scene::ComponentPropertyId::UITextContent;
                value = json["value"].get<std::string>();
            } else if (property == "imageColor" &&
                json["value"].is_array() && json["value"].size() == 4) {
                const auto& c = json["value"];
                if (!std::ranges::all_of(c, [](const auto& n) { return n.is_number(); })) {
                    set_error(error, SenTwinManagedBridgeStatus_InvalidArgument,
                        "Runtime UI color contains a non-number");
                    return SenTwinManagedBridgeStatus_InvalidArgument;
                }
                type = ComponentType::UIImage;
                property_id = sentwin::scene::ComponentPropertyId::UIImageColor;
                value = glm::vec4(c[0].get<float>(), c[1].get<float>(),
                    c[2].get<float>(), c[3].get<float>());
            } else if (property == "interactable" && json["value"].is_boolean()) {
                type = ComponentType::UIButton;
                property_id = sentwin::scene::ComponentPropertyId::UIButtonInteractable;
                value = json["value"].get<bool>();
            } else {
                set_error(error, SenTwinManagedBridgeStatus_InvalidArgument,
                    "Unsupported Runtime UI property or value");
                return SenTwinManagedBridgeStatus_InvalidArgument;
            }
            const auto result = managed_invocation_context->set_runtime_ui_property(
                target, type, property_id, std::move(value));
            if (!result.success()) {
                set_error(error, SenTwinManagedBridgeStatus_NativeCallbackFailed,
                    result.diagnostic);
                return SenTwinManagedBridgeStatus_NativeCallbackFailed;
            }
            return SenTwinManagedBridgeStatus_Success;
        }
        auto transform = managed_invocation_context->local_transform();
        if (!transform) {
            set_error(error, SenTwinManagedBridgeStatus_InvalidHandle,
                "Runtime Transform is unavailable");
            return SenTwinManagedBridgeStatus_InvalidHandle;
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
            set_error(error, SenTwinManagedBridgeStatus_NativeCallbackFailed,
                result.diagnostic);
            return SenTwinManagedBridgeStatus_NativeCallbackFailed;
        }
        return SenTwinManagedBridgeStatus_Success;
    } catch (...) {
        set_error(error, SenTwinManagedBridgeStatus_InternalError,
            "Runtime Mutation callback failed");
        return SenTwinManagedBridgeStatus_InternalError;
    }
}

std::int32_t SENTWIN_MANAGED_ABI_CALL read_local_transform_callback(
    const SenTwinNativeHandle* bridge_handle,
    const SenTwinNativeHandle* object_handle,
    SenTwinManagedTransformSnapshot* transform,
    SenTwinManagedBridgeError* error) noexcept {
    try {
        reset_error(error);
        if (!valid_header(bridge_handle) || !valid_header(object_handle) ||
            transform == nullptr ||
            transform->Size != sizeof(SenTwinManagedTransformSnapshot) ||
            transform->AbiVersion != SENTWIN_MANAGED_BRIDGE_ABI_VERSION ||
            managed_invocation_context == nullptr ||
            object_handle->Value != managed_invocation_handle ||
            object_handle->Generation != managed_invocation_generation) {
            set_error(error, SenTwinManagedBridgeStatus_InvalidHandle,
                "Runtime Transform Handle is invalid");
            return SenTwinManagedBridgeStatus_InvalidHandle;
        }
        const auto current = managed_invocation_context->local_transform();
        if (!current) {
            set_error(error, SenTwinManagedBridgeStatus_InvalidHandle,
                "Runtime Transform is unavailable");
            return SenTwinManagedBridgeStatus_InvalidHandle;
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
        return SenTwinManagedBridgeStatus_Success;
    } catch (...) {
        set_error(error, SenTwinManagedBridgeStatus_InternalError,
            "Runtime Transform read failed");
        return SenTwinManagedBridgeStatus_InternalError;
    }
}

std::int32_t SENTWIN_MANAGED_ABI_CALL read_input_field_callback(const SenTwinNativeHandle* bridge,const SenTwinNativeHandle* caller,
    const SenTwinUtf8StringView* id,std::uint64_t* instance,std::uint8_t* buffer,std::uint64_t capacity,std::uint64_t* written,SenTwinManagedBridgeError* error) noexcept {
    try {
        reset_error(error);
        if(!valid_header(bridge)||!valid_header(caller)||!valid_header(id)||!instance||!written||
            !managed_invocation_context||caller->Value!=managed_invocation_handle||caller->Generation!=managed_invocation_generation||
            id->Length>4096||!valid_utf8_bytes(id->Data,static_cast<std::size_t>(id->Length)))return SenTwinManagedBridgeStatus_InvalidHandle;
        const auto value=managed_invocation_context->runtime_mutation->read_input_field(
            GameObjectId::from_string(std::string(reinterpret_cast<const char*>(id->Data),static_cast<std::size_t>(id->Length))),*instance);
        if(!value)return SenTwinManagedBridgeStatus_InvalidHandle;
        *instance=value->component_identity;*written=value->text.size();
        if(value->text.size()>capacity || (!buffer&&!value->text.empty()))return SenTwinManagedBridgeStatus_InvalidArgument;
        if(!value->text.empty())std::memcpy(buffer,value->text.data(),value->text.size());
        return SenTwinManagedBridgeStatus_Success;
    } catch(...) {set_error(error,SenTwinManagedBridgeStatus_InternalError,"Runtime UI read rejected");return SenTwinManagedBridgeStatus_InternalError;}
}
template<std::size_t N> void scene_switch_text(std::uint8_t (&out)[N], std::string_view value) {
    auto length = std::min(value.size(), N - 1);
    while (length && !valid_utf8_bytes(reinterpret_cast<const std::uint8_t*>(value.data()), length)) --length;
    std::memcpy(out, value.data(), length);
}
std::int32_t SENTWIN_MANAGED_ABI_CALL scene_switch_callback(const SenTwinNativeHandle* bridge,
    const SenTwinNativeHandle* caller, const SenTwinSceneSwitchRequest* query,
    SenTwinSceneSwitchResponse* output, SenTwinManagedBridgeError* error) noexcept {
    try {
        reset_error(error);
        if (!valid_header(bridge) || !bridge->Value || !bridge->Generation || !valid_header(caller) ||
            !valid_header(query) || !valid_header(output) || !valid_header(&query->TargetUuid) || query->Operation > 2)
            return SenTwinManagedBridgeStatus_InvalidArgument;
        if (!managed_invocation_context || !managed_invocation_context->valid() ||
            caller->Value != managed_invocation_handle || caller->Generation != managed_invocation_generation)
            return SenTwinManagedBridgeStatus_InvalidHandle;
        if (query->TargetUuid.Length >= 128 || !valid_utf8_bytes(query->TargetUuid.Data, query->TargetUuid.Length))
            return SenTwinManagedBridgeStatus_InvalidUtf8;
        SceneSwitchCommand command{static_cast<SceneSwitchOperation>(query->Operation), {query->RequestId}, {}};
        if (query->TargetUuid.Length) command.target_scene_uuid.assign(reinterpret_cast<const char*>(query->TargetUuid.Data), query->TargetUuid.Length);
        const auto reply = managed_invocation_context->runtime_mutation->scene_switch(command);
        const auto& result = reply.result;
        *output = {}; output->Size = sizeof(*output); output->AbiVersion = SENTWIN_MANAGED_BRIDGE_ABI_VERSION;
        output->Phase = static_cast<std::uint32_t>(result.phase); output->Code = static_cast<std::uint32_t>(result.code);
        output->Flags = (result.required_data_ready ? 1u : 0u) | (result.streaming_resources_pending ? 2u : 0u) | (result.irreversible ? 4u : 0u);
        output->RequestId = result.request_id.value; output->CandidateObjectCount = result.candidate_object_count;
        output->CandidateBuildMilliseconds = result.candidate_build_milliseconds;
        output->CommitMilliseconds = result.commit_milliseconds; output->FirstValidFrameMilliseconds = result.first_valid_frame_milliseconds;
        scene_switch_text(output->TargetUuid, result.target_scene_uuid);
        scene_switch_text(output->ActiveUuid, reply.active_scene_uuid); scene_switch_text(output->Message, result.message);
        return SenTwinManagedBridgeStatus_Success;
    } catch (...) {
        set_error(error, SenTwinManagedBridgeStatus_InternalError, "Runtime Scene switch query failed");
        return SenTwinManagedBridgeStatus_InternalError;
    }
}

std::int32_t SENTWIN_MANAGED_ABI_CALL coordinate_query_callback(const SenTwinNativeHandle* bridge,
    const SenTwinNativeHandle* caller, const SenTwinCoordinateRequest* query,
    SenTwinCoordinateResponse* output, SenTwinManagedBridgeError* error) noexcept {
    try {
        reset_error(error);
        if (!valid_header(bridge) || !bridge->Value || !bridge->Generation || !valid_header(caller) ||
            !valid_header(query) || !valid_header(output)) return SenTwinManagedBridgeStatus_InvalidArgument;
        *output={}; output->Size=sizeof(*output); output->AbiVersion=SENTWIN_MANAGED_BRIDGE_ABI_VERSION;
        output->Status=static_cast<std::uint32_t>(math::QueryStatus::ScopeExpired);
        if (!managed_invocation_context || caller->Value != managed_invocation_handle ||
            caller->Generation != managed_invocation_generation) return SenTwinManagedBridgeStatus_InvalidHandle;
        execute_camera_query(*managed_invocation_context,*query,*output);
        return SenTwinManagedBridgeStatus_Success;
    } catch (...) {
        set_error(error,SenTwinManagedBridgeStatus_InternalError,"Coordinate query rejected");
        return SenTwinManagedBridgeStatus_InternalError;
    }
}

std::int32_t SENTWIN_MANAGED_ABI_CALL local_light_callback(const SenTwinNativeHandle* bridge,
    const SenTwinNativeHandle* caller,const SenTwinLocalLightRequest* query,SenTwinLocalLightResponse* output,
    SenTwinManagedBridgeError* error) noexcept {
    try {
        reset_error(error);
        if (!valid_header(bridge) || !bridge->Value || !bridge->Generation || !valid_header(caller) ||
            !valid_header(query) || !valid_header(output)) return SenTwinManagedBridgeStatus_InvalidArgument;
        *output={}; output->Size=sizeof(*output); output->AbiVersion=SENTWIN_MANAGED_BRIDGE_ABI_VERSION;
        if (!managed_invocation_context || caller->Value!=managed_invocation_handle || caller->Generation!=managed_invocation_generation)
            return SenTwinManagedBridgeStatus_InvalidHandle;
        const auto* end=std::find(std::begin(query->Token.ObjectId),std::end(query->Token.ObjectId),0);
        const auto length=static_cast<std::size_t>(end-std::begin(query->Token.ObjectId));
        if (length==128 || !valid_utf8_bytes(query->Token.ObjectId,length)) return SenTwinManagedBridgeStatus_InvalidUtf8;
        const auto result=execute_local_light_query(*managed_invocation_context,*query,*output);
        if(!result.success())set_error(error,result.status,result.diagnostic);
        return result.status;
    } catch(...) {
        set_error(error,SenTwinManagedBridgeStatus_InternalError,"Runtime local light query failed");
        return SenTwinManagedBridgeStatus_InternalError;
    }
}

bool active_physics_target(const SenTwinNativeHandle* bridge,
    const SenTwinNativeHandle* object, SenTwinManagedBridgeError* error) noexcept {
    if (!valid_header(bridge) || bridge->Value == 0 ||
        !valid_header(object) || object->Value == 0 ||
        managed_invocation_context == nullptr ||
        managed_invocation_context->runtime_physics == nullptr ||
        object->Value != managed_invocation_handle ||
        object->Generation != managed_invocation_generation ||
        managed_invocation_context->runtime_physics->scope().project_uuid !=
            managed_invocation_context->project_uuid ||
        managed_invocation_context->runtime_physics->scope().scene_identity !=
            managed_invocation_context->scene_identity ||
        managed_invocation_context->runtime_physics->scope().play_session_generation !=
            managed_invocation_context->play_session_generation ||
        managed_invocation_context->runtime_physics->scope().runtime_epoch !=
            managed_invocation_context->runtime_epoch) {
        set_error(error, SenTwinManagedBridgeStatus_InvalidHandle,
            "Physics Handle is outside an active Script callback");
        return false;
    }
    return true;
}

std::int32_t SENTWIN_MANAGED_ABI_CALL read_rigidbody_callback(
    const SenTwinNativeHandle* bridge, const SenTwinNativeHandle* object,
    SenTwinManagedRigidbodySnapshot* output,
    SenTwinManagedBridgeError* error) noexcept {
    try {
        reset_error(error);
        if (!active_physics_target(bridge, object, error))
            return SenTwinManagedBridgeStatus_InvalidHandle;
        if (!valid_header(output))
            return SenTwinManagedBridgeStatus_InvalidArgument;
        sentwin::physics::PhysicsRigidbodyState state;
        const auto result = managed_invocation_context->runtime_physics->read_rigidbody(
            managed_invocation_context->game_object_id, state);
        if (!result.success()) {
            set_error(error, SenTwinManagedBridgeStatus_InvalidHandle, result.diagnostic);
            return SenTwinManagedBridgeStatus_InvalidHandle;
        }
        output->PhysicsGeneration = state.generation.value;
        output->ColliderId = state.collider.value;
        output->Mass = state.mass;
        output->Flags = (state.use_gravity ? 1u : 0u) |
            (state.is_kinematic ? 2u : 0u);
        output->LinearX = state.velocity.linear[0];
        output->LinearY = state.velocity.linear[1];
        output->LinearZ = state.velocity.linear[2];
        output->AngularX = state.velocity.angular[0];
        output->AngularY = state.velocity.angular[1];
        output->AngularZ = state.velocity.angular[2];
        return SenTwinManagedBridgeStatus_Success;
    } catch (...) {
        set_error(error, SenTwinManagedBridgeStatus_InternalError, "Rigidbody read failed");
        return SenTwinManagedBridgeStatus_InternalError;
    }
}

std::int32_t SENTWIN_MANAGED_ABI_CALL submit_physics_command_callback(
    const SenTwinNativeHandle* bridge, const SenTwinNativeHandle* object,
    const SenTwinManagedPhysicsCommand* input,
    SenTwinManagedBridgeError* error) noexcept {
    try {
        reset_error(error);
        if (!active_physics_target(bridge, object, error))
            return SenTwinManagedBridgeStatus_InvalidHandle;
        if (!valid_header(input) || input->Kind > 10 || input->ForceMode > 3)
            return SenTwinManagedBridgeStatus_InvalidArgument;
        sentwin::physics::PhysicsScriptCommand command;
        command.game_object_id = managed_invocation_context->game_object_id;
        command.generation = {input->PhysicsGeneration};
        command.type = static_cast<sentwin::physics::PhysicsScriptCommandType>(input->Kind);
        command.force_mode = static_cast<sentwin::physics::PhysicsForceMode>(input->ForceMode);
        command.vector[0] = input->X; command.vector[1] = input->Y;
        command.vector[2] = input->Z; command.vector[3] = input->W;
        command.scalar = input->Scalar;
        command.flag = input->Flag != 0;
        const auto result = managed_invocation_context->runtime_physics->submit(command);
        if (!result.success()) {
            set_error(error, SenTwinManagedBridgeStatus_NativeCallbackFailed, result.diagnostic);
            return SenTwinManagedBridgeStatus_NativeCallbackFailed;
        }
        return SenTwinManagedBridgeStatus_Success;
    } catch (...) {
        set_error(error, SenTwinManagedBridgeStatus_InternalError, "Physics command failed");
        return SenTwinManagedBridgeStatus_InternalError;
    }
}

std::int32_t SENTWIN_MANAGED_ABI_CALL physics_raycast_callback(
    const SenTwinNativeHandle* bridge, const SenTwinManagedRaycastQuery* query,
    SenTwinManagedRaycastHit* output, SenTwinManagedBridgeError* error) noexcept {
    try {
        reset_error(error);
        const SenTwinNativeHandle caller{sizeof(SenTwinNativeHandle),
            SENTWIN_MANAGED_BRIDGE_ABI_VERSION, managed_invocation_handle,
            managed_invocation_generation, 0};
        if (!active_physics_target(bridge, &caller, error) ||
            !valid_header(query) || !valid_header(output))
            return SenTwinManagedBridgeStatus_InvalidHandle;
        if (query->PhysicsGeneration != 0 && query->PhysicsGeneration !=
            managed_invocation_context->runtime_physics->generation().value)
            return SenTwinManagedBridgeStatus_InvalidHandle;
        const float origin[3]{query->OriginX, query->OriginY, query->OriginZ};
        const float direction[3]{query->DirectionX, query->DirectionY, query->DirectionZ};
        if (query->QueryTriggerInteraction > 2) {
            set_error(error, SenTwinManagedBridgeStatus_NativeCallbackFailed,
                "Invalid QueryTriggerInteraction");
            return SenTwinManagedBridgeStatus_NativeCallbackFailed;
        }
        sentwin::physics::PhysicsRaycastHit hit;
        const auto result = managed_invocation_context->runtime_physics->raycast(
            origin, direction, query->MaxDistance,
            sentwin::physics::LayerMask{query->LayerMask},
            static_cast<sentwin::physics::QueryTriggerInteraction>(
                query->QueryTriggerInteraction), hit);
        if (!result.success()) {
            set_error(error, SenTwinManagedBridgeStatus_NativeCallbackFailed, result.diagnostic);
            return SenTwinManagedBridgeStatus_NativeCallbackFailed;
        }
        output->Hit = hit.hit ? 1u : 0u;
        output->IsTrigger = hit.is_trigger ? 1u : 0u;
        output->PhysicsGeneration =
            managed_invocation_context->runtime_physics->generation().value;
        output->ColliderId = hit.collider_id.value;
        output->PointX = hit.point[0]; output->PointY = hit.point[1];
        output->PointZ = hit.point[2];
        output->NormalX = hit.normal[0]; output->NormalY = hit.normal[1];
        output->NormalZ = hit.normal[2]; output->Distance = hit.distance;
        thread_local std::string hit_id;
        hit_id = hit.game_object_id.value();
        output->GameObjectId = utf8_view(hit_id);
        return SenTwinManagedBridgeStatus_Success;
    } catch (...) {
        set_error(error, SenTwinManagedBridgeStatus_InternalError, "Physics Raycast failed");
        return SenTwinManagedBridgeStatus_InternalError;
    }
}

std::int32_t SENTWIN_MANAGED_ABI_CALL validate_physics_object_callback(
    const SenTwinNativeHandle* bridge, const SenTwinUtf8StringView* id,
    std::uint64_t generation, std::uint64_t collider_id,
    SenTwinManagedBridgeError* error) noexcept {
    try {
        reset_error(error);
        const SenTwinNativeHandle caller{sizeof(SenTwinNativeHandle),
            SENTWIN_MANAGED_BRIDGE_ABI_VERSION, managed_invocation_handle,
            managed_invocation_generation, 0};
        if (!active_physics_target(bridge, &caller, error) || !valid_header(id) ||
            generation != managed_invocation_context->runtime_physics->generation().value ||
            id->Length > 128 || !valid_utf8_bytes(id->Data, id->Length))
            return SenTwinManagedBridgeStatus_InvalidHandle;
        const GameObjectId object{std::string(
            reinterpret_cast<const char*>(id->Data), id->Length)};
        return managed_invocation_context->runtime_physics->collider_exists(
            object, {collider_id})
            ? SenTwinManagedBridgeStatus_Success : SenTwinManagedBridgeStatus_InvalidHandle;
    } catch (...) {
        return SenTwinManagedBridgeStatus_InternalError;
    }
}

NativeManagedBridgeResult result_from(
    std::int32_t status,
    const SenTwinManagedBridgeError& error) {
    return {status, status == SenTwinManagedBridgeStatus_Success
        ? std::string{} : error_message(error, status)};
}

SenTwinUtf8StringView utf8_view(std::string_view value) noexcept {
    return {sizeof(SenTwinUtf8StringView), SENTWIN_MANAGED_BRIDGE_ABI_VERSION,
        reinterpret_cast<const std::uint8_t*>(value.data()), value.size()};
}

std::string path_utf8(const std::filesystem::path& path) {
    const auto value = path.u8string();
    return {reinterpret_cast<const char*>(value.data()), value.size()};
}

class DotNetManagedScriptHost final : public ICSharpScriptHost {
public:
    explicit DotNetManagedScriptHost(SenTwinManagedExportTable exports)
        : exports_(exports) {}

    RuntimeBehaviorResult load_module(
        const std::filesystem::path& assembly_path,
        std::uint64_t generation) override {
        const auto path = path_utf8(assembly_path);
        const auto view = utf8_view(path);
        SenTwinManagedBridgeError error{};
        reset_error(&error);
        const auto status = exports_.LoadModule(&view, generation, &error);
        return status == SenTwinManagedBridgeStatus_Success
            ? RuntimeBehaviorResult::ok()
            : RuntimeBehaviorResult::failed(error_message(error, status));
    }

    CSharpHostInstanceResult create_instance(
        const std::string& script_type_id,
        const sentwin::scene::ScriptComponent&,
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
        SenTwinManagedBridgeError error{};
        reset_error(&error);
        const auto status = exports_.CreateInstance(
            &type, &object_id, native_handle,
            context.play_session_generation.value(),
            object_generation == 0 ? 1u : object_generation,
            module_generation, &managed_handle, &error);
        if (status != SenTwinManagedBridgeStatus_Success || managed_handle == 0)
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
        SenTwinManagedBridgeError error{};
        reset_error(&error);
        if (!context.input || !context.input->valid_for(
                context.project_uuid,
                context.play_session_generation.value()))
            return RuntimeBehaviorResult::failed(
                "Managed Script input snapshot is expired",
                RuntimeBehaviorStatus::AsyncResultExpired);
        const auto& input = *context.input;
        SenTwinInputActionSnapshotView input_view{
            sizeof(SenTwinInputActionSnapshotView),
            SENTWIN_MANAGED_BRIDGE_ABI_VERSION,
            sentwin::input::stable_input_identifier_hash(input.project_uuid),
            input.play_session_generation,
            input.input_generation,
            input.frame_sequence,
            input.action_asset_generation,
            reinterpret_cast<const SenTwinInputActionStateSnapshot*>(
                input.actions.data()),
            static_cast<std::uint32_t>(input.actions.size()),
            input.game_view_focused
                ? SenTwinInputActionSnapshotFlag_GameViewFocused : 0u,
            input.move_axis.x,
            input.move_axis.y};
        SenTwinManagedContactSnapshot contact_view{};
        const SenTwinManagedContactSnapshot* contact = nullptr;
        if (const auto* event = context.physics_contact) {
            contact_view.Size = sizeof(contact_view);
            contact_view.AbiVersion = SENTWIN_MANAGED_BRIDGE_ABI_VERSION;
            contact_view.PhysicsGeneration = event->physics_generation.value;
            contact_view.GameObjectA = utf8_view(event->game_object_a.value());
            contact_view.GameObjectB = utf8_view(event->game_object_b.value());
            contact_view.ColliderA = event->collider_a.value;
            contact_view.ColliderB = event->collider_b.value;
            contact_view.PointX = event->contact_point[0];
            contact_view.PointY = event->contact_point[1];
            contact_view.PointZ = event->contact_point[2];
            contact_view.NormalX = event->normal[0];
            contact_view.NormalY = event->normal[1];
            contact_view.NormalZ = event->normal[2];
            contact_view.RelativeX = event->relative_velocity[0];
            contact_view.RelativeY = event->relative_velocity[1];
            contact_view.RelativeZ = event->relative_velocity[2];
            contact_view.IsTrigger = event->is_trigger ? 1u : 0u;
            contact = &contact_view;
        }
        SenTwinManagedUiClickSnapshot ui_click_view{};
        const SenTwinManagedUiClickSnapshot* ui_click = nullptr;
        if (const auto* event = context.ui_pointer_event) {
            ui_click_view.Size = sizeof(ui_click_view);
            ui_click_view.AbiVersion = SENTWIN_MANAGED_BRIDGE_ABI_VERSION;
            ui_click_view.TargetGameObjectId = utf8_view(event->target.value());
            ui_click_view.FrameSequence = event->frame_sequence;
            ui_click = &ui_click_view;
        }
        const auto status = exports_.Invoke(
            handle.value, handle.generation,
            static_cast<std::uint32_t>(callback),
            context.delta_time, context.fixed_delta_time,
            input.frame_sequence, &input_view, contact, ui_click, &error);
        if (status == SenTwinManagedBridgeStatus_Success)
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
            SenTwinManagedBridgeError error{};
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
            SenTwinManagedBridgeError error{};
            reset_error(&error);
            const auto status = exports_.UnloadModule(
                generation, &collected, &error);
            return {status == SenTwinManagedBridgeStatus_Success,
                collected != 0,
                status == SenTwinManagedBridgeStatus_Success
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
    SenTwinManagedExportTable exports_{};
    std::atomic_uint64_t next_native_handle_{2};
    std::mutex mutex_;
    std::map<std::uint64_t, InstanceIdentity> instances_;
};

static_assert(std::is_standard_layout_v<SenTwinUtf8StringView>);
static_assert(std::is_trivially_copyable_v<SenTwinUtf8StringView>);
static_assert(std::is_standard_layout_v<SenTwinNativeHandle>);
static_assert(std::is_trivially_copyable_v<SenTwinNativeHandle>);
static_assert(std::is_standard_layout_v<SenTwinManagedBridgeError>);
static_assert(std::is_trivially_copyable_v<SenTwinManagedBridgeError>);
static_assert(std::is_standard_layout_v<SenTwinRuntimeMutation>);
static_assert(std::is_trivially_copyable_v<SenTwinRuntimeMutation>);
static_assert(std::is_standard_layout_v<SenTwinNativeCallbackTable>);
static_assert(std::is_trivially_copyable_v<SenTwinNativeCallbackTable>);
static_assert(std::is_standard_layout_v<SenTwinManagedExportTable>);
static_assert(std::is_trivially_copyable_v<SenTwinManagedExportTable>);

} // namespace

void set_native_managed_log_handler(NativeManagedLogHandler handler) {
    std::scoped_lock lock(managed_log_handler_mutex);
    managed_log_handler = std::move(handler);
}

struct NativeManagedBridge::Impl {
    SenTwinNativeCallbackTable callbacks{};
    SenTwinManagedExportTable exports{};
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
    SenTwinManagedBridgeInitializeFn initialize,
    std::uint32_t requested_abi_version) noexcept {
    if (impl_->ready)
        return requested_abi_version == impl_->exports.AbiVersion
            ? NativeManagedBridgeResult{}
            : NativeManagedBridgeResult{
                SenTwinManagedBridgeStatus_AbiVersionMismatch,
                "NativeManagedBridge is already initialized with another ABI"};
    if (initialize == nullptr)
        return {SenTwinManagedBridgeStatus_InvalidArgument,
            "Managed bridge initializer is missing"};

    impl_->callbacks.Size = sizeof(impl_->callbacks);
    impl_->callbacks.AbiVersion = requested_abi_version;
    impl_->callbacks.BridgeHandle = {
        sizeof(SenTwinNativeHandle), requested_abi_version, 1, 1, 0};
    impl_->callbacks.Log = log_callback;
    impl_->callbacks.ValidateObject = validate_object_callback;
    impl_->callbacks.SubmitRuntimeMutation = submit_mutation_callback;
    impl_->callbacks.ReadLocalTransform = read_local_transform_callback;
    impl_->callbacks.ReadRigidbody = read_rigidbody_callback;
    impl_->callbacks.SubmitPhysicsCommand = submit_physics_command_callback;
    impl_->callbacks.PhysicsRaycast = physics_raycast_callback;
    impl_->callbacks.ValidatePhysicsObject = validate_physics_object_callback;
    impl_->callbacks.ReadInputField = read_input_field_callback;
    impl_->callbacks.CoordinateQuery = coordinate_query_callback;
    impl_->callbacks.LocalLightQuery = local_light_callback;
    impl_->callbacks.SceneSwitch = scene_switch_callback;
    impl_->exports.Size = sizeof(impl_->exports);
    impl_->exports.AbiVersion = requested_abi_version;

    SenTwinManagedBridgeError error{};
    reset_error(&error);
    const std::int32_t status = initialize(
        &impl_->callbacks, &impl_->exports, &error);
    if (status != SenTwinManagedBridgeStatus_Success) {
        const auto result = result_from(status, error);
        impl_->reset();
        return result;
    }
    if (impl_->exports.Size != sizeof(impl_->exports) ||
        impl_->exports.AbiVersion != SENTWIN_MANAGED_BRIDGE_ABI_VERSION ||
        impl_->exports.ProbeUtf8 == nullptr ||
        impl_->exports.ProbeException == nullptr ||
        impl_->exports.Shutdown == nullptr ||
        impl_->exports.LoadModule == nullptr ||
        impl_->exports.CreateInstance == nullptr ||
        impl_->exports.Invoke == nullptr ||
        impl_->exports.ReleaseInstance == nullptr ||
        impl_->exports.UnloadModule == nullptr) {
        impl_->reset();
        return {SenTwinManagedBridgeStatus_StructSizeMismatch,
            "Managed export table layout is incompatible"};
    }
    impl_->ready = true;
    return {};
}

NativeManagedBridgeResult NativeManagedBridge::probe_utf8(
    std::string_view value) noexcept {
    if (!impl_->ready)
        return {SenTwinManagedBridgeStatus_InvalidArgument,
            "NativeManagedBridge is not initialized"};
    SenTwinUtf8StringView view{
        sizeof(SenTwinUtf8StringView), SENTWIN_MANAGED_BRIDGE_ABI_VERSION,
        reinterpret_cast<const std::uint8_t*>(value.data()), value.size()};
    SenTwinManagedBridgeError error{};
    reset_error(&error);
    return result_from(impl_->exports.ProbeUtf8(&view, &error), error);
}

NativeManagedBridgeResult NativeManagedBridge::probe_exception() noexcept {
    if (!impl_->ready)
        return {SenTwinManagedBridgeStatus_InvalidArgument,
            "NativeManagedBridge is not initialized"};
    SenTwinManagedBridgeError error{};
    reset_error(&error);
    return result_from(impl_->exports.ProbeException(&error), error);
}

NativeManagedBridgeResult NativeManagedBridge::shutdown() noexcept {
    NativeManagedBridgeResult result;
    if (impl_->ready && impl_->exports.Shutdown != nullptr) {
        SenTwinManagedBridgeError error{};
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
    return offsetof(SenTwinUtf8StringView, Size) == 0 &&
        offsetof(SenTwinUtf8StringView, AbiVersion) == 4 &&
        offsetof(SenTwinNativeHandle, Size) == 0 &&
        offsetof(SenTwinNativeHandle, AbiVersion) == 4 &&
        offsetof(SenTwinManagedBridgeError, Size) == 0 &&
        offsetof(SenTwinManagedBridgeError, AbiVersion) == 4 &&
        offsetof(SenTwinRuntimeMutation, Size) == 0 &&
        offsetof(SenTwinRuntimeMutation, AbiVersion) == 4 &&
        offsetof(SenTwinInputActionStateSnapshot, ActionUuidHash) == 8 &&
        offsetof(SenTwinInputActionStateSnapshot, ActionNameHash) == 16 &&
        sizeof(SenTwinInputActionStateSnapshot) == 32 &&
        offsetof(SenTwinInputActionSnapshotView, States) == 48 &&
        offsetof(SenTwinInputActionSnapshotView, StateCount) == 56 &&
        sizeof(SenTwinInputActionSnapshotView) == 72 &&
        sizeof(SenTwinManagedRigidbodySnapshot) == 56 &&
        sizeof(SenTwinManagedPhysicsCommand) == 48 &&
        sizeof(SenTwinManagedRaycastQuery) == 56 &&
        sizeof(SenTwinSceneSwitchRequest) == 48 && sizeof(SenTwinSceneSwitchResponse) == 832 &&
        offsetof(SenTwinSceneSwitchResponse, TargetUuid) == 64 && offsetof(SenTwinNativeCallbackTable, SceneSwitch) == 120 &&
        sizeof(SenTwinCameraToken) == 152 && sizeof(SenTwinCoordinateRequest) == 216 &&
        sizeof(SenTwinCoordinateResponse) == 208 && sizeof(SenTwinNativeCallbackTable) == 128 &&
        sizeof(SenTwinLocalLightToken) == 168 && sizeof(SenTwinLocalLightRequest) == 200 && sizeof(SenTwinLocalLightResponse) == 216 &&
        offsetof(SenTwinLocalLightToken,ObjectId) == 40 && offsetof(SenTwinLocalLightRequest,Token) == 16 &&
        offsetof(SenTwinLocalLightResponse,R) == 184 && offsetof(SenTwinNativeCallbackTable,LocalLightQuery) == 112 &&
        offsetof(SenTwinNativeCallbackTable, CoordinateQuery) == 104 &&
        offsetof(SenTwinNativeCallbackTable, Size) == 0 &&
        offsetof(SenTwinNativeCallbackTable, AbiVersion) == 4 &&
        offsetof(SenTwinManagedExportTable, Size) == 0 &&
        offsetof(SenTwinManagedExportTable, AbiVersion) == 4 &&
        sizeof(SenTwinManagedBridgeError) ==
            16 + SENTWIN_MANAGED_BRIDGE_ERROR_CAPACITY;
}

const char* native_managed_bridge_status_name(std::int32_t status) noexcept {
    switch (status) {
    case SenTwinManagedBridgeStatus_Success: return "Success";
    case SenTwinManagedBridgeStatus_InvalidArgument: return "InvalidArgument";
    case SenTwinManagedBridgeStatus_AbiVersionMismatch: return "AbiVersionMismatch";
    case SenTwinManagedBridgeStatus_StructSizeMismatch: return "StructSizeMismatch";
    case SenTwinManagedBridgeStatus_InvalidUtf8: return "InvalidUtf8";
    case SenTwinManagedBridgeStatus_InvalidHandle: return "InvalidHandle";
    case SenTwinManagedBridgeStatus_NativeCallbackFailed: return "NativeCallbackFailed";
    case SenTwinManagedBridgeStatus_ManagedException: return "ManagedException";
    case SenTwinManagedBridgeStatus_NotSupported: return "NotSupported";
    case SenTwinManagedBridgeStatus_InternalError: return "InternalError";
    default: return "Unknown";
    }
}

} // namespace sentwin::runtime

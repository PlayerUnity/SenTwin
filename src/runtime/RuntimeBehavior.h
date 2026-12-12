#pragma once
#include "ui/RuntimeInputFieldAccess.h"

#include "RuntimeIdentity.h"
#include "RuntimeCameraQuery.h"
#include "../scene/ComponentProperty.h"
#include "../scene/GameObjectId.h"
#include "../scene/Transform.h"
#include "../input/InputActionSnapshot.h"
#include "ScriptDiagnostic.h"
#include "../physics/PhysicsContactEvent.h"
#include "../physics/PhysicsScriptApi.h"
#include "ui/RuntimeUIPointerEventSystem.h"
#include "RuntimeLocalLight.h"
#include "RuntimeSceneSwitch.h"

#include <cstdint>
#include <string>
#include <optional>
#include <memory>
#include <utility>
#include <variant>

namespace sentwin::runtime {

enum class RuntimeBehaviorStatus : std::uint8_t {
    Success,
    NoChange,
    InvalidContext,
    CallbackFailed,
    Destroyed,
    AsyncResultExpired,
};

struct RuntimeBehaviorResult {
    RuntimeBehaviorStatus status = RuntimeBehaviorStatus::Success;
    std::string diagnostic;
    std::string managed_stack;
    std::uint64_t interop_calls = 0;
    std::uint64_t managed_alloc_bytes = 0;
    std::optional<ScriptDiagnostic> script_diagnostic;

    bool success() const noexcept {
        return status == RuntimeBehaviorStatus::Success ||
            status == RuntimeBehaviorStatus::NoChange;
    }
    static RuntimeBehaviorResult ok() { return {}; }
    static RuntimeBehaviorResult no_change(std::string text = {}) {
        return {RuntimeBehaviorStatus::NoChange, std::move(text)};
    }
    static RuntimeBehaviorResult failed(
        std::string text,
        RuntimeBehaviorStatus status = RuntimeBehaviorStatus::CallbackFailed) {
        return {status, std::move(text)};
    }
};

struct RuntimeOutlineValue {
    glm::vec4 color{};
    glm::vec3 center{}, half_size{};
};
using RuntimeMutationValue = std::variant<
    Transform, bool, std::string, sentwin::scene::ComponentPropertyValue, RuntimeOutlineValue>;

struct RuntimeMutationRequest {
    enum class Kind : std::uint8_t {
        SetValue,
        CreateGameObject,
        RemoveGameObject,
        RemoveBehavior,
        SetActive,
        SetTransform,
        SetBehaviorEnabled,
        EditInputField,
        SetOutline,
    };

    Kind kind = Kind::SetValue;
    std::uint64_t sequence = 0;
    sentwin::runtime::PlaySessionGeneration play_session_generation;
    sentwin::runtime::RuntimeEpoch runtime_epoch;
    GameObjectId target_id;
    GameObjectId parent_id;
    std::string name;
    bool active = true;
    ComponentType component_type = ComponentType::Unknown;
    std::uint32_t property_id = 0;
    std::uint64_t component_identity = 0;
    std::uint64_t scene_scope = 0; // Required for local-light component mutations.
    RuntimeMutationValue value = false;
};

struct RuntimeGameObjectCreateRequest {
    std::string name = "GameObject";
    GameObjectId parent_id;
    Transform local_transform;
    bool active = true;
};

struct RuntimeGameObjectCreateResult {
    RuntimeBehaviorResult result;
    GameObjectId game_object_id;
};

using InputActionSnapshot = sentwin::input::InputActionSnapshot;
using RuntimeInputSnapshot [[deprecated(
    "Use immutable InputActionSnapshot")]] = InputActionSnapshot;

class IRuntimeInputProvider {
public:
    virtual ~IRuntimeInputProvider() = default;
    virtual bool capture_runtime_input(InputActionSnapshot& output) = 0;
};

class IRuntimeMutation {
public:
    virtual ~IRuntimeMutation() = default;
    // Callback-scoped host capability. A RequestId is a value record, never an object handle.
    virtual SceneSwitchReply scene_switch(const SceneSwitchCommand&) { return scene_switch_not_supported(); }
    virtual RuntimeBehaviorResult apply(
        const RuntimeMutationRequest& request) = 0;
    virtual RuntimeGameObjectCreateResult create_runtime_game_object(
        const RuntimeGameObjectCreateRequest&) {
        return {RuntimeBehaviorResult::failed(
            "Runtime GameObject creation is unavailable",
            RuntimeBehaviorStatus::InvalidContext), {}};
    }
    virtual std::optional<Transform> read_local_transform(
        const GameObjectId&) const { return std::nullopt; }
    virtual std::optional<ui::RuntimeTextRead> read_input_field(const GameObjectId&,std::uint64_t) const { return {}; }
    virtual std::optional<RuntimeLocalLightState> read_local_light(const RuntimeLocalLightIdentity&) const { return {}; }
};

// Callback-scoped, value-identity context. The mutation gateway is non-owning
// and must not be retained by a Behavior beyond the callback.
struct RuntimeBehaviorContext {
    std::string project_uuid;
    sentwin::runtime::SceneIdentity scene_identity;
    sentwin::runtime::PlaySessionGeneration play_session_generation;
    sentwin::runtime::RuntimeEpoch runtime_epoch;
    GameObjectId game_object_id;
    float delta_time = 0.0f;
    float fixed_delta_time = 0.0f;
    std::shared_ptr<const InputActionSnapshot> input;
    IRuntimeMutation* runtime_mutation = nullptr;
    sentwin::physics::IRuntimePhysics* runtime_physics = nullptr;
    const sentwin::physics::PhysicsContactEvent* physics_contact = nullptr;
    const ui::UIPointerEvent* ui_pointer_event = nullptr;
    const IRuntimeCameraQuery* camera_query = nullptr;

    bool valid() const noexcept {
        return !project_uuid.empty() && scene_identity.valid() &&
            play_session_generation.valid() && runtime_epoch.valid() &&
            game_object_id.valid() && runtime_mutation != nullptr;
    }

    RuntimeBehaviorResult submit_runtime_mutation(
        RuntimeMutationRequest request) {
        if (!valid())
            return RuntimeBehaviorResult::failed(
                "RuntimeBehaviorContext is invalid",
                RuntimeBehaviorStatus::InvalidContext);
        request.play_session_generation = play_session_generation;
        request.runtime_epoch = runtime_epoch;
        return runtime_mutation->apply(request);
    }
    std::optional<Transform> local_transform() const {
        return valid() ? runtime_mutation->read_local_transform(game_object_id)
                       : std::nullopt;
    }
    RuntimeGameObjectCreateResult create_runtime_game_object(
        RuntimeGameObjectCreateRequest request) {
        if (!valid()) return {RuntimeBehaviorResult::failed(
            "RuntimeBehaviorContext is invalid",
            RuntimeBehaviorStatus::InvalidContext), {}};
        return runtime_mutation->create_runtime_game_object(request);
    }
    RuntimeBehaviorResult destroy_runtime_game_object(GameObjectId id = {}) {
        RuntimeMutationRequest request;
        request.kind = RuntimeMutationRequest::Kind::RemoveGameObject;
        request.target_id = id.valid() ? std::move(id) : game_object_id;
        return submit_runtime_mutation(std::move(request));
    }
    RuntimeBehaviorResult set_runtime_active(
        GameObjectId id, bool active) {
        RuntimeMutationRequest request;
        request.kind = RuntimeMutationRequest::Kind::SetActive;
        request.target_id = id.valid() ? std::move(id) : game_object_id;
        request.value = active;
        return submit_runtime_mutation(std::move(request));
    }
    RuntimeBehaviorResult set_runtime_transform(
        GameObjectId id, Transform transform) {
        RuntimeMutationRequest request;
        request.kind = RuntimeMutationRequest::Kind::SetTransform;
        request.target_id = id.valid() ? std::move(id) : game_object_id;
        request.component_type = ComponentType::Transform;
        request.value = std::move(transform);
        return submit_runtime_mutation(std::move(request));
    }
    RuntimeBehaviorResult set_runtime_behavior_enabled(bool enabled) {
        RuntimeMutationRequest request;
        request.kind = RuntimeMutationRequest::Kind::SetBehaviorEnabled;
        request.target_id = game_object_id;
        request.component_type = ComponentType::Behavior;
        request.value = enabled;
        return submit_runtime_mutation(std::move(request));
    }
    RuntimeBehaviorResult set_runtime_ui_property(
        GameObjectId id, ComponentType type,
        sentwin::scene::ComponentPropertyId property,
        sentwin::scene::ComponentPropertyValue value) {
        RuntimeMutationRequest request;
        request.kind = RuntimeMutationRequest::Kind::SetValue;
        request.target_id = std::move(id);
        request.component_type = type;
        request.property_id = static_cast<std::uint32_t>(property);
        request.value = std::move(value);
        return submit_runtime_mutation(std::move(request));
    }
};

class IRuntimeBehavior {
public:
    virtual ~IRuntimeBehavior() = default;
    virtual RuntimeBehaviorResult on_awake(RuntimeBehaviorContext&) { return {}; }
    virtual RuntimeBehaviorResult on_enable(RuntimeBehaviorContext&) { return {}; }
    virtual RuntimeBehaviorResult on_start(RuntimeBehaviorContext&) { return {}; }
    virtual RuntimeBehaviorResult on_fixed_update(RuntimeBehaviorContext&) { return {}; }
    virtual RuntimeBehaviorResult on_update(RuntimeBehaviorContext&) { return {}; }
    virtual RuntimeBehaviorResult on_late_update(RuntimeBehaviorContext&) { return {}; }
    virtual RuntimeBehaviorResult on_ui_pointer_event(RuntimeBehaviorContext&,
        const ui::UIPointerEvent&) { return {}; }
    virtual RuntimeBehaviorResult on_collision_enter(RuntimeBehaviorContext&,
        const sentwin::physics::PhysicsContactEvent&) { return {}; }
    virtual RuntimeBehaviorResult on_collision_stay(RuntimeBehaviorContext&,
        const sentwin::physics::PhysicsContactEvent&) { return {}; }
    virtual RuntimeBehaviorResult on_collision_exit(RuntimeBehaviorContext&,
        const sentwin::physics::PhysicsContactEvent&) { return {}; }
    virtual RuntimeBehaviorResult on_trigger_enter(RuntimeBehaviorContext&,
        const sentwin::physics::PhysicsContactEvent&) { return {}; }
    virtual RuntimeBehaviorResult on_trigger_stay(RuntimeBehaviorContext&,
        const sentwin::physics::PhysicsContactEvent&) { return {}; }
    virtual RuntimeBehaviorResult on_trigger_exit(RuntimeBehaviorContext&,
        const sentwin::physics::PhysicsContactEvent&) { return {}; }
    virtual RuntimeBehaviorResult on_disable(RuntimeBehaviorContext&) { return {}; }
    virtual RuntimeBehaviorResult on_destroy(RuntimeBehaviorContext&) { return {}; }
};

struct RuntimeBehaviorLifecycleState {
    bool awake_called = false;
    bool enabled = false;
    bool start_called = false;
    bool destroy_called = false;
};

// Protects exactly-once callbacks for one Runtime Behavior instance. It owns
// neither the Behavior nor Scene data and can therefore be discarded safely
// when a PlaySessionGeneration expires.
class RuntimeBehaviorLifecycle {
public:
    explicit RuntimeBehaviorLifecycle(IRuntimeBehavior& behavior) noexcept
        : behavior_(behavior) {}

    RuntimeBehaviorResult synchronize_enabled(
        RuntimeBehaviorContext& context,
        bool game_object_active,
        bool behavior_enabled) noexcept;
    RuntimeBehaviorResult fixed_update(RuntimeBehaviorContext& context) noexcept;
    RuntimeBehaviorResult update(RuntimeBehaviorContext& context) noexcept;
    RuntimeBehaviorResult late_update(RuntimeBehaviorContext& context) noexcept;
    RuntimeBehaviorResult physics_event(RuntimeBehaviorContext& context,
        const sentwin::physics::PhysicsContactEvent& event) noexcept;
    RuntimeBehaviorResult ui_pointer_event(RuntimeBehaviorContext& context,
        const ui::UIPointerEvent& event) noexcept;
    RuntimeBehaviorResult destroy(RuntimeBehaviorContext& context) noexcept;

    const RuntimeBehaviorLifecycleState& state() const noexcept { return state_; }

private:
    using Callback = RuntimeBehaviorResult (IRuntimeBehavior::*)(RuntimeBehaviorContext&);
    RuntimeBehaviorResult invoke(
        Callback callback, RuntimeBehaviorContext& context,
        const char* callback_name) noexcept;
    RuntimeBehaviorResult ensure_started(RuntimeBehaviorContext& context) noexcept;

    IRuntimeBehavior& behavior_;
    RuntimeBehaviorLifecycleState state_;
};

} // namespace sentwin::runtime

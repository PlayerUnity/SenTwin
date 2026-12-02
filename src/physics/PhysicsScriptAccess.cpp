#include "PhysicsScriptAccess.h"
#include "PhysicsRuntimeSession.h"
#include "../scene/Scene.h"
#include "../scene/GameObject.h"
#include "../scene/RigidbodyComponent.h"
#include "../scene/ColliderComponent.h"

namespace sentwin::physics {

const PhysicsWorldScope& PhysicsScriptAccess::scope() const noexcept {
    return session_.scope();
}

PhysicsGeneration PhysicsScriptAccess::generation() const noexcept {
    return session_.generation();
}

bool PhysicsScriptAccess::object_exists(const GameObjectId& id) const {
    return id.valid() && scene_.game_object(id) != nullptr;
}

bool PhysicsScriptAccess::collider_exists(const GameObjectId& id,
    ColliderInstanceId collider) const {
    if (!object_exists(id) || !collider.valid() ||
        !scene_.game_object_active_in_hierarchy(id)) return false;
    const auto* object = scene_.game_object(id);
    const auto* box = object->component<BoxColliderComponent>();
    const auto* sphere = object->component<SphereColliderComponent>();
    if (!(box && box->enabled()) && !(sphere && sphere->enabled())) return false;
    const auto body = session_.world().find_body(collider);
    const auto identity = body ? session_.world().find_identity(*body) : std::nullopt;
    return identity && identity->game_object_id == id;
}

PhysicsResult PhysicsScriptAccess::read_rigidbody(
    const GameObjectId& id, PhysicsRigidbodyState& output) const {
    output = {};
    const auto* object = scene_.game_object(id);
    if (!object) return {PhysicsError::InvalidHandle, "GameObject is missing"};
    const auto* component = object->component<RigidbodyComponent>();
    if (!component || !component->enabled() ||
        !scene_.game_object_active_in_hierarchy(id))
        return {PhysicsError::InvalidHandle, "Rigidbody is missing or disabled"};
    const auto bodies = session_.world().find_bodies(id);
    if (bodies.empty())
        return {PhysicsError::InvalidHandle,
            "Rigidbody has no active Collider/Physics Body"};
    const auto body = bodies.front();
    const auto descriptor = session_.world().descriptor(body);
    const auto identity = session_.world().find_identity(body);
    if (!descriptor || !identity)
        return {PhysicsError::InvalidHandle, "Physics Body is expired"};
    output.body = body;
    output.collider = identity->collider_id;
    output.generation = session_.generation();
    output.mass = component->mass();
    output.use_gravity = component->use_gravity();
    output.is_kinematic = component->motion_type() == RigidbodyMotionType::Kinematic;
    return session_.world().get_velocity(body, output.velocity);
}

PhysicsResult PhysicsScriptAccess::submit(const PhysicsScriptCommand& command) {
    if (command.generation != session_.generation() || !command.generation.valid())
        return {PhysicsError::InvalidScope, "PhysicsGeneration is expired"};
    PhysicsRigidbodyState state;
    const auto found = read_rigidbody(command.game_object_id, state);
    if (!found.success()) return found;
    switch (command.type) {
    case PhysicsScriptCommandType::SetMass:
        return scene_.set_runtime_rigidbody_mass(command.game_object_id, command.scalar)
            ? PhysicsResult{} : PhysicsResult{PhysicsError::InvalidDescriptor, "Invalid Rigidbody mass"};
    case PhysicsScriptCommandType::SetUseGravity:
        return scene_.set_runtime_rigidbody_gravity(command.game_object_id, command.flag)
            ? PhysicsResult{} : PhysicsResult{PhysicsError::InvalidHandle, "Rigidbody no longer exists"};
    case PhysicsScriptCommandType::SetKinematic:
        return scene_.set_runtime_rigidbody_kinematic(command.game_object_id, command.flag)
            ? PhysicsResult{} : PhysicsResult{PhysicsError::InvalidHandle, "Rigidbody no longer exists"};
    default:
        return session_.queue_script_command(session_.scope(), session_.generation(),
            state.body, command);
    }
}

PhysicsResult PhysicsScriptAccess::raycast(const float origin[3],
    const float direction[3], float max_distance, LayerMask layer_mask,
    QueryTriggerInteraction trigger_interaction, PhysicsRaycastHit& output) const {
    if (!session_.generation().valid())
        return {PhysicsError::InvalidScope, "Physics Session is stopped"};
    const auto result = session_.world().raycast(origin, direction, max_distance,
        layer_mask, trigger_interaction, output);
    if (result.success() && output.hit && !object_exists(output.game_object_id))
        output = {};
    return result;
}

} // namespace sentwin::physics

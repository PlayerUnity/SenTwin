#include "PhysicsRuntimeSession.h"

#include <atomic>
#include <algorithm>
#include <cmath>

namespace sentwin::physics {
namespace {
std::atomic<std::uint64_t> next_physics_generation{1};
}

PhysicsRuntimeSession::PhysicsRuntimeSession(PhysicsWorldScope scope,
    std::unique_ptr<IPhysicsBackend> backend)
    : world_(std::move(scope), std::move(backend)) {}

PhysicsResult PhysicsRuntimeSession::initialize(const PhysicsSettings& settings) {
    if (accepting_) return {PhysicsError::NoChange, "Physics session already active"};
    auto result = world_.initialize(settings);
    if (!result.success()) return result;
    generation_ = PhysicsGeneration{next_physics_generation.fetch_add(1)};
    world_.bind_generation(generation_);
    accepting_ = true;
    return {};
}

bool PhysicsRuntimeSession::accepts(const PhysicsWorldScope& scope,
    PhysicsGeneration generation) const noexcept {
    return accepting_ && generation.valid() && generation == generation_ &&
        scope == world_.scope();
}

PhysicsResult PhysicsRuntimeSession::queue_velocity(
    const PhysicsWorldScope& scope, PhysicsGeneration generation,
    PhysicsBodyHandle body, const PhysicsVelocity& velocity) {
    if (!accepts(scope, generation))
        return {PhysicsError::InvalidScope, "Expired PhysicsGeneration or Play Session"};
    if (!world_.body_valid(body))
        return {PhysicsError::InvalidHandle, "Physics body is missing or expired"};
    for (float value : velocity.linear)
        if (!std::isfinite(value))
            return {PhysicsError::InvalidDescriptor, "Non-finite linear velocity"};
    for (float value : velocity.angular)
        if (!std::isfinite(value))
            return {PhysicsError::InvalidDescriptor, "Non-finite angular velocity"};
    pending_velocity_.push_back({body, velocity});
    return {};
}

PhysicsResult PhysicsRuntimeSession::queue_force(
    const PhysicsWorldScope& scope, PhysicsGeneration generation,
    PhysicsBodyHandle body, const float force[3]) {
    if (!accepts(scope, generation))
        return {PhysicsError::InvalidScope, "Expired PhysicsGeneration or Play Session"};
    if (!world_.body_valid(body))
        return {PhysicsError::InvalidHandle, "Physics body is missing or expired"};
    for (int axis = 0; axis < 3; ++axis)
        if (!std::isfinite(force[axis]))
            return {PhysicsError::InvalidDescriptor, "Non-finite force"};
    pending_force_.push_back({body, {force[0], force[1], force[2]}});
    return {};
}

PhysicsResult PhysicsRuntimeSession::queue_script_command(
    const PhysicsWorldScope& scope, PhysicsGeneration generation,
    PhysicsBodyHandle body, const PhysicsScriptCommand& command) {
    if (!accepts(scope, generation) || command.generation != generation)
        return {PhysicsError::InvalidScope, "Expired PhysicsGeneration or Play Session"};
    if (!world_.body_valid(body))
        return {PhysicsError::InvalidHandle, "Physics body is missing or expired"};
    const auto descriptor = world_.descriptor(body);
    if (!descriptor || descriptor->motion == PhysicsMotionType::Static)
        return {PhysicsError::InvalidDescriptor, "Rigidbody has no movable Body"};
    if ((command.type == PhysicsScriptCommandType::AddForce ||
         command.type == PhysicsScriptCommandType::AddTorque ||
         command.type == PhysicsScriptCommandType::WakeUp ||
         command.type == PhysicsScriptCommandType::Sleep) &&
        descriptor->motion != PhysicsMotionType::Dynamic)
        return {PhysicsError::InvalidDescriptor,
            "Force or Sleep requires a Dynamic Rigidbody"};
    if (command.type == PhysicsScriptCommandType::AddForce ||
        command.type == PhysicsScriptCommandType::AddTorque) {
        if (static_cast<std::uint32_t>(command.force_mode) > 3)
            return {PhysicsError::InvalidDescriptor, "Invalid ForceMode"};
    }
    if (command.type > PhysicsScriptCommandType::Sleep)
        return {PhysicsError::InvalidDescriptor,
            "Physics property command must use the Runtime Scene API"};
    for (float value : command.vector)
        if (!std::isfinite(value))
            return {PhysicsError::InvalidDescriptor, "Non-finite physics command"};
    if (command.type == PhysicsScriptCommandType::MoveRotation) {
        float length_squared = 0.0f;
        for (float value : command.vector) length_squared += value * value;
        if (length_squared < 1.0e-8f)
            return {PhysicsError::InvalidDescriptor, "Zero Rigidbody rotation"};
    }
    pending_script_.push_back({body, command});
    return {};
}

PhysicsResult PhysicsRuntimeSession::fixed_step(
    const PhysicsWorldScope& scope, PhysicsGeneration generation,
    float fixed_delta) {
    if (!accepts(scope, generation))
        return {PhysicsError::InvalidScope, "Expired PhysicsGeneration or Play Session"};
    if (!std::isfinite(fixed_delta) || fixed_delta <= 0.0f)
        return {PhysicsError::InvalidDescriptor, "Invalid fixed delta"};
    // The Play-owned PhysicsSceneBridge reconciles Static/Kinematic poses
    // before this flush/step and writes Dynamic poses back afterwards.
    // Contact/trigger samples are resolved after step on this same thread.
    for (const auto& command : pending_velocity_) {
        if (!world_.body_valid(command.body)) {
            pending_velocity_.clear();
            pending_force_.clear();
            return {PhysicsError::InvalidHandle, "Queued velocity body expired"};
        }
    }
    for (const auto& command : pending_force_) {
        if (!world_.body_valid(command.body)) {
            pending_velocity_.clear();
            pending_force_.clear();
            return {PhysicsError::InvalidHandle, "Queued force body expired"};
        }
    }
    for (const auto& command : pending_velocity_) {
        auto result = world_.set_velocity(command.body, command.velocity);
        if (!result.success()) {
            pending_velocity_.clear();
            pending_force_.clear();
            return result;
        }
    }
    pending_velocity_.clear();
    for (const auto& command : pending_force_) {
        auto result = world_.add_force(command.body, command.force);
        if (!result.success()) {
            pending_force_.clear();
            return result;
        }
    }
    pending_force_.clear();
    for (const auto& pending : pending_script_) {
        // Removal/replacement before the next fixed step invalidates the old
        // handle. Never apply that command to a newly created body.
        if (!world_.body_valid(pending.body)) continue;
        const auto& command = pending.command;
        PhysicsResult result;
        switch (command.type) {
        case PhysicsScriptCommandType::SetLinearVelocity:
        case PhysicsScriptCommandType::SetAngularVelocity: {
            PhysicsVelocity velocity;
            result = world_.get_velocity(pending.body, velocity);
            if (!result.success()) break;
            float* target = command.type == PhysicsScriptCommandType::SetLinearVelocity
                ? velocity.linear : velocity.angular;
            std::copy_n(command.vector, 3, target);
            result = world_.set_velocity(pending.body, velocity);
            break;
        }
        case PhysicsScriptCommandType::AddForce:
        case PhysicsScriptCommandType::AddTorque:
            result = world_.apply_force(pending.body, command.vector,
                command.force_mode,
                command.type == PhysicsScriptCommandType::AddTorque, fixed_delta);
            break;
        case PhysicsScriptCommandType::MovePosition:
        case PhysicsScriptCommandType::MoveRotation: {
            PhysicsPose pose;
            result = world_.get_body_pose(pending.body, pose);
            if (!result.success()) break;
            if (command.type == PhysicsScriptCommandType::MovePosition)
                std::copy_n(command.vector, 3, pose.position);
            else std::copy_n(command.vector, 4, pose.rotation);
            result = world_.set_body_pose(pending.body, pose);
            break;
        }
        case PhysicsScriptCommandType::WakeUp:
        case PhysicsScriptCommandType::Sleep:
            result = world_.set_awake(pending.body,
                command.type == PhysicsScriptCommandType::WakeUp);
            break;
        default:
            result = {PhysicsError::InvalidDescriptor, "Unsupported queued physics command"};
            break;
        }
        if (!result.success()) {
            pending_script_.clear();
            return result;
        }
    }
    pending_script_.clear();
    auto result = world_.step(fixed_delta);
    if (result.success()) ++completed_steps_;
    return result;
}

PhysicsResult PhysicsRuntimeSession::shutdown() {
    accepting_ = false;
    generation_ = {};
    pending_velocity_.clear();
    pending_force_.clear();
    pending_script_.clear();
    return world_.shutdown();
}

std::vector<PhysicsContactEvent> PhysicsRuntimeSession::take_contact_events(
    const PhysicsWorldScope& scope, PhysicsGeneration generation) {
    if (!accepts(scope, generation)) return {};
    return world_.take_contact_events();
}

} // namespace sentwin::physics

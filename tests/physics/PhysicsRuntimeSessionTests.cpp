#include "physics/PhysicsRuntimeSession.h"

#include <cstdlib>
#include <iostream>

using namespace nexus::physics;

namespace {
void require(bool condition, const char* message) {
    if (!condition) { std::cerr << message << '\n'; std::exit(1); }
}
PhysicsWorldScope scope(const char* project, const char* scene, std::uint64_t play) {
    return {project, {scene}, nexus::editor::PlaySessionGeneration(play),
        nexus::editor::RuntimeEpoch(play)};
}
}

int main() {
    PhysicsRuntimeSession a(scope("A", "scene-A", 1));
    PhysicsRuntimeSession b(scope("A", "scene-B", 2));
    require(a.initialize().success() && b.initialize().success(),
        "Play sessions failed to initialize independent PhysicsWorlds");
    require(a.generation().valid() && b.generation().valid() &&
        a.generation() != b.generation(), "PhysicsGeneration was reused");
    PhysicsBodyDescriptor descriptor;
    descriptor.motion = PhysicsMotionType::Dynamic;
    descriptor.shape = PhysicsShapeType::Sphere;
    descriptor.mass = 2.0f;
    descriptor.use_gravity = false;
    descriptor.pose.position[1] = 4.0f;
    auto body = a.world().create_body({GameObjectId("test-runtime-body"), {1}}, descriptor);
    require(body.result.success(), "Test descriptor body could not be created");
    PhysicsScriptCommand script_force;
    script_force.game_object_id = GameObjectId("test-runtime-body");
    script_force.generation = a.generation();
    script_force.type = PhysicsScriptCommandType::AddForce;
    script_force.force_mode = PhysicsForceMode::Impulse;
    script_force.vector[0] = 2.0f;
    require(a.queue_script_command(a.scope(), a.generation(), body.handle,
        script_force).success(), "Managed Impulse command was rejected");
    require(a.queue_script_command(b.scope(), a.generation(), body.handle,
        script_force).error == PhysicsError::InvalidScope,
        "Physics command crossed Scene scope");
    PhysicsVelocity before_impulse;
    require(a.world().get_velocity(body.handle, before_impulse).success() &&
        before_impulse.linear[0] == 0.0f,
        "Script command applied before the next fixed step");
    PhysicsVelocity velocity;
    velocity.linear[0] = 3.0f;
    const float force[3] = {1.0f, 0.0f, 0.0f};
    require(a.queue_velocity(a.scope(), a.generation(), body.handle, velocity).success(),
        "Velocity command was rejected");
    require(a.queue_force(a.scope(), a.generation(), body.handle, force).success(),
        "Force command was rejected");
    require(a.fixed_step(a.scope(), a.generation(), 0.0f).error ==
        PhysicsError::InvalidDescriptor && a.completed_steps() == 0,
        "Invalid fixed delta consumed queued commands or advanced Physics");
    require(a.fixed_step(b.scope(), a.generation(), 1.0f / 60.0f).error ==
        PhysicsError::InvalidScope && a.completed_steps() == 0,
        "Other Scene was allowed to advance this PhysicsWorld");
    require(a.fixed_step(scope("B", "scene-A", 1), a.generation(),
            1.0f / 60.0f).error == PhysicsError::InvalidScope,
        "Other Project was allowed to advance this PhysicsWorld");
    require(a.fixed_step(a.scope(), b.generation(), 1.0f / 60.0f).error ==
        PhysicsError::InvalidScope && a.completed_steps() == 0,
        "Expired PlaySession generation advanced PhysicsWorld");
    require(a.fixed_step(a.scope(), a.generation(), 1.0f / 60.0f).success() &&
        a.completed_steps() == 1 && b.completed_steps() == 0,
        "One fixed step advanced the wrong number of worlds");
    PhysicsPose pose;
    require(a.world().get_body_pose(body.handle, pose).success() &&
        pose.position[0] > 0.0f, "Queued velocity was not flushed before Physics step");
    PhysicsVelocity after_impulse;
    require(a.world().get_velocity(body.handle, after_impulse).success() &&
        after_impulse.linear[0] > 3.5f,
        "Impulse did not use mass at the fixed-step boundary");
    const float mode_vector[3]{2.0f, 0.0f, 0.0f};
    PhysicsVelocity reset_velocity{};
    require(a.world().set_velocity(body.handle, reset_velocity).success(),
        "Could not reset velocity for ForceMode test");
    require(a.world().apply_force(body.handle, mode_vector,
        PhysicsForceMode::Impulse, false, 1.0f / 60.0f).success(),
        "Impulse ForceMode failed");
    PhysicsVelocity impulse_velocity;
    require(a.world().get_velocity(body.handle, impulse_velocity).success() &&
        impulse_velocity.linear[0] > 0.9f && impulse_velocity.linear[0] < 1.1f,
        "Impulse must divide by mass");
    require(a.world().apply_force(body.handle, mode_vector,
        PhysicsForceMode::VelocityChange, false, 1.0f / 60.0f).success(),
        "VelocityChange ForceMode failed");
    PhysicsVelocity changed_velocity;
    require(a.world().get_velocity(body.handle, changed_velocity).success() &&
        changed_velocity.linear[0] > 2.9f && changed_velocity.linear[0] < 3.1f,
        "VelocityChange must ignore mass");
    PhysicsRaycastHit hit;
    const float ray_origin[3]{0.0f, 4.0f, -3.0f};
    const float ray_direction[3]{0.0f, 0.0f, 1.0f};
    require(a.world().raycast(ray_origin, ray_direction, 10.0f, hit).success() &&
        hit.hit && hit.game_object_id == GameObjectId("test-runtime-body") &&
        hit.collider_id == ColliderInstanceId{1},
        "Physics Raycast did not resolve stable object/Collider identity");
    PhysicsBodyDescriptor kinematic_descriptor = descriptor;
    kinematic_descriptor.motion = PhysicsMotionType::Kinematic;
    auto kinematic = a.world().create_body(
        {GameObjectId("kinematic"), {2}}, kinematic_descriptor);
    require(kinematic.result.success() &&
        a.queue_script_command(a.scope(), a.generation(), kinematic.handle,
            script_force).error == PhysicsError::InvalidDescriptor,
        "Kinematic Rigidbody accepted AddForce");
    const auto old_generation = a.generation();
    require(a.shutdown().success() &&
        a.fixed_step(a.scope(), old_generation, 1.0f / 60.0f).error ==
            PhysicsError::InvalidScope &&
        a.queue_velocity(a.scope(), old_generation, body.handle, velocity).error ==
            PhysicsError::InvalidScope,
        "Stop accepted an expired Physics callback or command");
    require(a.shutdown().success() && b.shutdown().success(),
        "Repeated Stop or second Scene shutdown failed");
    return 0;
}

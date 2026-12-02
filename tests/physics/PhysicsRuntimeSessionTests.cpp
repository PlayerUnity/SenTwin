#include "physics/PhysicsRuntimeSession.h"

#include <cstdlib>
#include <iostream>

using namespace sentwin::physics;

namespace {
void require(bool condition, const char* message) {
    if (!condition) { std::cerr << message << '\n'; std::exit(1); }
}
PhysicsWorldScope scope(const char* project, const char* scene, std::uint64_t play) {
    return {project, {scene}, sentwin::runtime::PlaySessionGeneration(play),
        sentwin::runtime::RuntimeEpoch(play)};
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
    require(a.world().raycast(ray_origin, ray_direction, 10.0f,
        LayerMask::all(), QueryTriggerInteraction::UseGlobal, hit).success() &&
        hit.hit && hit.game_object_id == GameObjectId("test-runtime-body") &&
        hit.collider_id == ColliderInstanceId{1},
        "Physics Raycast did not resolve stable object/Collider identity");
    PhysicsBodyDescriptor near_trigger;
    near_trigger.shape = PhysicsShapeType::Sphere;
    near_trigger.layer = 2;
    near_trigger.is_trigger = true;
    near_trigger.pose.position[0] = 10.0f;
    near_trigger.pose.position[2] = 2.0f;
    auto trigger_body = a.world().create_body(
        {GameObjectId("query-trigger"), {20}}, near_trigger);
    PhysicsBodyDescriptor far_solid = near_trigger;
    far_solid.layer = 3;
    far_solid.is_trigger = false;
    far_solid.pose.position[2] = 4.0f;
    auto solid_body = a.world().create_body(
        {GameObjectId("query-solid"), {21}}, far_solid);
    require(trigger_body.result.success() && solid_body.result.success(),
        "Query test bodies could not be created");
    const float query_origin[3]{10.0f, 0.0f, 0.0f};
    const float query_direction[3]{0.0f, 0.0f, 4.0f};
    require(a.world().raycast(query_origin, query_direction, 10.0f,
        LayerMask::all(), QueryTriggerInteraction::Collide, hit).success() &&
        hit.hit && hit.is_trigger && hit.collider_id == ColliderInstanceId{20} &&
        hit.distance > 1.0f && hit.distance < 2.0f,
        "Closest Trigger hit or direction normalization is wrong");
    require(a.world().raycast(query_origin, query_direction, 10.0f,
        LayerMask::all(), QueryTriggerInteraction::Ignore, hit).success() &&
        hit.hit && !hit.is_trigger && hit.collider_id == ColliderInstanceId{21},
        "Ignoring a Trigger did not reveal the farther solid Body");
    require(a.world().raycast(query_origin, query_direction, 10.0f,
        LayerMask::only(3), QueryTriggerInteraction::Collide, hit).success() &&
        hit.hit && hit.collider_id == ColliderInstanceId{21},
        "LayerMask did not filter in the backend before nearest-hit selection");
    require(a.world().raycast(query_origin, query_direction, 10.0f,
        LayerMask::none(), QueryTriggerInteraction::Collide, hit).success() &&
        !hit.hit, "Empty LayerMask returned a hit");
    require(a.world().raycast(query_origin, query_direction, -1.0f,
        LayerMask::all(), QueryTriggerInteraction::Collide, hit).error ==
        PhysicsError::InvalidDescriptor && !hit.hit,
        "Invalid maxDistance did not safely reject the query");
    const float zero_direction[3]{};
    require(a.world().raycast(query_origin, zero_direction, 10.0f,
        LayerMask::all(), QueryTriggerInteraction::Collide, hit).error ==
        PhysicsError::InvalidDescriptor && !hit.hit,
        "Zero Raycast direction was accepted");
    require(b.world().raycast(query_origin, query_direction, 10.0f,
        LayerMask::all(), QueryTriggerInteraction::Collide, hit).success() &&
        !hit.hit, "Physics query crossed Scene/Play World isolation");
    require(a.world().destroy_body(trigger_body.handle).success() &&
        !a.world().body_valid(trigger_body.handle),
        "Deleted query Body retained a valid handle");
    require(a.world().raycast(query_origin, query_direction, 10.0f,
        LayerMask::all(), QueryTriggerInteraction::Collide, hit).success() &&
        hit.hit && hit.collider_id == ColliderInstanceId{21},
        "Deleted Body remained queryable");
    PhysicsRuntimeSession global_ignore(scope("C", "scene-C", 3));
    PhysicsSettings ignore_settings;
    ignore_settings.queries_hit_triggers = false;
    require(global_ignore.initialize(ignore_settings).success(),
        "Global Trigger query policy World failed to initialize");
    require(global_ignore.world().create_body(
        {GameObjectId("global-trigger"), {30}}, near_trigger).result.success(),
        "Global Trigger query policy Body failed to create");
    require(global_ignore.world().raycast(query_origin, query_direction, 10.0f,
        LayerMask::all(), QueryTriggerInteraction::UseGlobal, hit).success() &&
        !hit.hit, "UseGlobal ignored the configured Trigger query policy");
    require(global_ignore.world().raycast(query_origin, query_direction, 10.0f,
        LayerMask::all(), QueryTriggerInteraction::Collide, hit).success() &&
        hit.hit && hit.is_trigger,
        "Explicit Collide did not override the global Trigger query policy");
    require(global_ignore.shutdown().success(),
        "Global Trigger query policy World failed to shut down");
    PhysicsBodyDescriptor kinematic_descriptor = descriptor;
    kinematic_descriptor.motion = PhysicsMotionType::Kinematic;
    auto kinematic = a.world().create_body(
        {GameObjectId("kinematic"), {2}}, kinematic_descriptor);
    require(kinematic.result.success() &&
        a.queue_script_command(a.scope(), a.generation(), kinematic.handle,
            script_force).error == PhysicsError::InvalidDescriptor,
        "Kinematic Rigidbody accepted AddForce");
    const auto debug_counts = a.world().debug_counters();
    require(debug_counts.total == a.world().body_count() &&
        debug_counts.kinematic_count == 1 &&
        debug_counts.static_count >= 1,
        "Physics diagnostics body counts are inconsistent");
    const auto debug = a.world().debug_snapshot(2);
    require(debug.scope == a.scope() && debug.generation == a.generation() &&
        debug.status == PhysicsWorldStatus::Ready &&
        debug.bodies.size() == 2 && debug.truncated &&
        debug.last_raycast.has_value(),
        "Physics debug values were not scoped or budgeted");
    require(debug.last_raycast->hit.game_object_id ==
            GameObjectId("query-solid") &&
        debug.last_raycast->end[2] > 3.0f,
        "Recent Raycast debug snapshot did not retain the last result");
    const auto old_generation = a.generation();
    require(a.shutdown().success() &&
        a.fixed_step(a.scope(), old_generation, 1.0f / 60.0f).error ==
            PhysicsError::InvalidScope &&
        a.queue_velocity(a.scope(), old_generation, body.handle, velocity).error ==
            PhysicsError::InvalidScope,
        "Stop accepted an expired Physics callback or command");
    require(a.world().debug_snapshot(2).bodies.empty() &&
        !a.world().debug_snapshot(2).last_raycast.has_value(),
        "Stopped PhysicsWorld retained transient debug values");
    require(a.shutdown().success() && b.shutdown().success(),
        "Repeated Stop or second Scene shutdown failed");

    PhysicsRuntimeSession stress(scope("stress-project", "stress-scene", 9));
    require(stress.initialize().success(), "Stress PhysicsWorld did not initialize");
    PhysicsBodyDescriptor static_box;
    static_box.motion = PhysicsMotionType::Static;
    static_box.shape = PhysicsShapeType::Box;
    for (int i = 0; i < 1000; ++i) {
        static_box.pose.position[0] = static_cast<float>(i % 40) * 2.0f;
        static_box.pose.position[2] = static_cast<float>(i / 40) * 2.0f;
        require(stress.world().create_body(
            {GameObjectId("static-" + std::to_string(i)),
                ColliderInstanceId{static_cast<std::uint64_t>(i + 1)}},
            static_box).result.success(), "Static stress Body creation failed");
    }
    PhysicsBodyDescriptor dynamic_box;
    dynamic_box.motion = PhysicsMotionType::Dynamic;
    dynamic_box.pose.position[1] = 10.0f;
    for (int i = 0; i < 100; ++i) {
        dynamic_box.pose.position[0] = static_cast<float>(i % 10) * 2.0f;
        dynamic_box.pose.position[2] = static_cast<float>(i / 10) * 2.0f;
        require(stress.world().create_body(
            {GameObjectId("dynamic-" + std::to_string(i)),
                ColliderInstanceId{static_cast<std::uint64_t>(1001 + i)}},
            dynamic_box).result.success(), "Dynamic stress Body creation failed");
    }
    require(stress.world().debug_counters().total == 1100,
        "Stress Body count is inconsistent");
    for (int i = 0; i < 60; ++i)
        require(stress.fixed_step(stress.scope(), stress.generation(),
            1.0f / 60.0f).success(), "Stress Physics step failed");
    require(stress.completed_steps() == 60 &&
        stress.world().body_count() == 1100 &&
        stress.shutdown().success() && stress.world().body_count() == 0,
        "1000 Static / 100 Dynamic stress Stop leaked or rebuilt Bodies");
    return 0;
}

#include "physics/PhysicsSceneBridge.h"
#include "physics/PhysicsScriptAccess.h"
#include "scene/Scene.h"
#include "scene/GameObject.h"
#include "scene/TransformComponent.h"
#include "scene/ColliderComponent.h"
#include "scene/RigidbodyComponent.h"
#include "scene/MeshRendererComponent.h"
#include "core/Log.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>

namespace {
bool require(bool condition, const char* diagnostic) {
    if (!condition) std::cerr << diagnostic << '\n';
    return condition;
}

bool fixed_step_protocol() {
    using namespace sentwin::physics;
    using namespace sentwin::runtime;
    bool passed = true;
    Scene scene;
    scene.create_empty_scene();
    auto& object = scene.create_game_object("Shared fixed-step protocol");
    auto* transform = object.add_component<TransformComponent>();
    transform->local_position().y = 10.0f;
    object.add_component<SphereColliderComponent>();
    object.add_component<RigidbodyComponent>();
    scene.notify_game_object_changed(object.id());
    scene.begin_play_runtime(1, 1);
    PhysicsRuntimeSession session({"protocol-project", {"protocol-scene"},
        PlaySessionGeneration{1}, RuntimeEpoch{1}});
    PhysicsSceneBridge bridge;

    auto step = bridge.advance_fixed_step(scene, session, 1.0f / 60.0f, true);
    passed &= require(!step.success() && step.phase == PhysicsSceneStepPhase::Reconcile &&
        step.result.error == PhysicsError::NotInitialized && session.completed_steps() == 0 &&
        bridge.body_count() == 0 && step.simulation_milliseconds == 0.0,
        "Unavailable Physics must fail before simulation/write-back");
    passed &= require(session.initialize().success(), "Protocol Physics initialization failed");
    step = bridge.advance_fixed_step(scene, session, 1.0f / 60.0f, true);
    passed &= require(step.success() && step.phase == PhysicsSceneStepPhase::Complete &&
        session.completed_steps() == 1 && bridge.body_count() == 1 &&
        transform->local_position().y < 10.0f &&
        std::isfinite(step.simulation_milliseconds) && step.simulation_milliseconds >= 0.0,
        "Shared step must reconcile, simulate once and write back before returning");

    const auto handle = session.world().find_bodies(object.id()).front();
    PhysicsVelocity velocity;
    velocity.linear[0] = 3.0f;
    passed &= require(session.queue_velocity(session.scope(), session.generation(), handle, velocity).success(),
        "Protocol queued velocity failed");
    step = bridge.advance_fixed_step(scene, session, 1.0f / 60.0f);
    passed &= require(step.success() && session.completed_steps() == 2 &&
        transform->local_position().x > 0.0f && step.simulation_milliseconds == 0.0,
        "Shared step must flush commands before simulation; Player does not request timing");

    const auto position = transform->local_position();
    step = bridge.advance_fixed_step(scene, session, 0.0f);
    passed &= require(!step.success() && step.phase == PhysicsSceneStepPhase::Simulation &&
        step.result.error == PhysicsError::InvalidDescriptor && session.completed_steps() == 2 &&
        transform->local_position() == position,
        "Simulation failure must not run write-back or advance the Scene");

    // Inject a rejected Scene write after successful simulation. This used to
    // be silently discarded by the Player host's handwritten protocol.
    scene.begin_stop_runtime(2);
    step = bridge.advance_fixed_step(scene, session, 1.0f / 60.0f);
    passed &= require(!step.success() && step.phase == PhysicsSceneStepPhase::WriteBack &&
        step.result.error == PhysicsError::InvalidScope && !step.result.diagnostic.empty() &&
        session.completed_steps() == 3 && transform->local_position() == position,
        "Rejected pose write-back must remain a failure with its original phase/error");
    const auto generation = session.generation();
    passed &= require(session.shutdown().success() && session.shutdown().success(),
        "Protocol shutdown must be idempotent after a partial step failure");
    bridge.clear();
    step = bridge.advance_fixed_step(scene, session, 1.0f / 60.0f);
    passed &= require(!step.success() && step.phase == PhysicsSceneStepPhase::Reconcile &&
        !session.queue_velocity(session.scope(), generation, handle, velocity).success(),
        "Stopped session must not simulate or accept old commands");
    scene.cleanup();
    return passed;
}
}

int main() {
    using namespace sentwin::physics;
    Log::init(std::filesystem::temp_directory_path() / "SenTwinPhysicsSceneBridgeTests");
    bool passed = fixed_step_protocol();
    Scene scene;
    scene.create_empty_scene();
    GameObject& ground = scene.create_game_object("Static Ground");
    auto* ground_transform = ground.add_component<TransformComponent>();
    ground_transform->local_position().y = -0.5f;
    auto* ground_box = ground.add_component<BoxColliderComponent>();
    passed &= require(ground_box && ground_box->set_size({20.0f, 1.0f, 20.0f}),
        "Static ground setup failed");

    GameObject& cube = scene.create_game_object("Dynamic Cube");
    auto* cube_transform = cube.add_component<TransformComponent>();
    cube_transform->local_position().y = 3.0f;
    cube.add_component<BoxColliderComponent>();
    cube.add_component<MeshRendererComponent>();
    auto* cube_body = cube.add_component<RigidbodyComponent>();
    passed &= require(cube_body && cube_body->mass() == 1.0f,
        "Dynamic Rigidbody defaults failed");
    const GameObjectId cube_id = cube.id();

    GameObject& floating = scene.create_game_object("No Gravity");
    auto* floating_transform = floating.add_component<TransformComponent>();
    floating_transform->local_position() = {3.0f, 4.0f, 0.0f};
    floating.add_component<SphereColliderComponent>();
    auto* floating_body = floating.add_component<RigidbodyComponent>();
    floating_body->set_use_gravity(false);
    const GameObjectId floating_id = floating.id();

    GameObject& shapeless = scene.create_game_object("No Shape");
    shapeless.add_component<TransformComponent>();
    shapeless.add_component<RigidbodyComponent>();
    const GameObjectId shapeless_id = shapeless.id();

    scene.notify_game_object_changed(cube_id);
    scene.notify_game_object_changed(floating_id);
    scene.begin_play_runtime(1, 1);
    PhysicsRuntimeSession session({"project", {"scene"},
        sentwin::runtime::PlaySessionGeneration{1}, sentwin::runtime::RuntimeEpoch{1}});
    passed &= require(session.initialize().success(), "Physics session did not start");
    PhysicsSceneBridge bridge;
    passed &= require(bridge.reconcile(scene, session).success() &&
        bridge.body_count() == 3 && session.world().find_bodies(shapeless_id).empty(),
        "Static, Dynamic, or shapeless body construction is wrong");
    passed &= require(bridge.created_body_count() == 3 &&
        bridge.retired_body_count() == 0 &&
        bridge.reconcile(scene, session).success() &&
        bridge.created_body_count() == 3,
        "Unchanged Collider configuration rebuilt Physics Bodies");
    const auto initial_cube_handle = session.world().find_bodies(cube_id).front();
    passed &= require(scene.set_game_object_layer(cube_id, 7) &&
        bridge.reconcile(scene, session).success() &&
        session.world().find_bodies(cube_id).front() == initial_cube_handle &&
        session.world().descriptor(initial_cube_handle)->layer == 7,
        "GameObject Layer did not update the existing Physics Body");
    PhysicsScriptAccess script_access(scene, session);
    PhysicsRaycastHit layer_hit;
    const float layer_origin[3]{0.0f, 3.0f, -3.0f};
    const float layer_direction[3]{0.0f, 0.0f, 1.0f};
    passed &= require(script_access.raycast(layer_origin, layer_direction, 10.0f,
        LayerMask::only(7), QueryTriggerInteraction::UseGlobal, layer_hit).success() &&
        layer_hit.hit && layer_hit.game_object_id == cube_id,
        "Runtime Script Raycast did not observe GameObject Layer");
    passed &= require(script_access.raycast(layer_origin, layer_direction, 10.0f,
        LayerMask::only(6), QueryTriggerInteraction::UseGlobal, layer_hit).success() &&
        !layer_hit.hit, "Runtime Script Raycast ignored LayerMask");
    PhysicsRigidbodyState script_state;
    passed &= require(script_access.read_rigidbody(cube_id, script_state).success() &&
        script_state.body == initial_cube_handle &&
        script_access.collider_exists(cube_id, script_state.collider) &&
        !script_access.read_rigidbody(shapeless_id, script_state).success(),
        "Script Rigidbody lookup did not enforce active Collider identity");
    PhysicsScriptCommand stale_command;
    stale_command.game_object_id = cube_id;
    stale_command.generation = {session.generation().value + 1};
    stale_command.type = PhysicsScriptCommandType::WakeUp;
    passed &= require(script_access.submit(stale_command).error ==
        PhysicsError::InvalidScope,
        "Script command accepted expired PhysicsGeneration");
    PhysicsScriptCommand mass_command = stale_command;
    mass_command.generation = session.generation();
    mass_command.type = PhysicsScriptCommandType::SetMass;
    mass_command.scalar = 3.0f;
    PhysicsScriptCommand gravity_command = mass_command;
    gravity_command.type = PhysicsScriptCommandType::SetUseGravity;
    gravity_command.flag = false;
    passed &= require(script_access.submit(mass_command).success() &&
        script_access.submit(gravity_command).success() &&
        bridge.reconcile(scene, session).success() &&
        session.world().find_bodies(cube_id).front() == initial_cube_handle &&
        session.world().descriptor(initial_cube_handle)->mass == 3.0f &&
        !session.world().descriptor(initial_cube_handle)->use_gravity,
        "Runtime Rigidbody mass/gravity edit recreated Body or failed to apply");
    passed &= require(scene.set_runtime_rigidbody_mass(cube_id, 1.0f) &&
        scene.set_runtime_rigidbody_gravity(cube_id, true) &&
        bridge.reconcile(scene, session).success(),
        "Runtime Rigidbody settings could not be restored");
    const auto& render_before = scene.extract_render_data();
    const auto mesh_before = std::find_if(render_before.mesh_renderers.begin(),
        render_before.mesh_renderers.end(), [&](const auto& item) {
            return item.game_object_id == cube_id;
        });
    const auto* stable_mesh_entry = mesh_before == render_before.mesh_renderers.end()
        ? nullptr : &*mesh_before;

    for (int i = 0; i < 90; ++i) {
        passed &= require(bridge.reconcile(scene, session).success() &&
            session.fixed_step(session.scope(), session.generation(), 1.0f / 60.0f).success() &&
            bridge.write_back_dynamic(scene, session).success(),
            "Physics bridge fixed step failed");
    }
    passed &= require(cube_transform->world_position().y < 3.0f &&
        cube_transform->world_position().y > 0.25f &&
        std::abs(floating_transform->world_position().y - 4.0f) < 0.01f,
        "Gravity, ground collision, or UseGravity=false failed");
    const auto& render_after = scene.extract_render_data();
    const auto mesh_after = std::find_if(render_after.mesh_renderers.begin(),
        render_after.mesh_renderers.end(), [&](const auto& item) {
            return item.game_object_id == cube_id;
        });
    passed &= require(stable_mesh_entry &&
        mesh_after != render_after.mesh_renderers.end() &&
        stable_mesh_entry == &*mesh_after &&
        std::abs(mesh_after->world_transform[3][1] -
            cube_transform->world_position().y) < 0.01f,
        "Physics pose did not patch the affected RenderData entry in place");
    for (int i = 0; i < 120; ++i) {
        passed &= require(bridge.reconcile(scene, session).success() &&
            session.fixed_step(session.scope(), session.generation(),
                1.0f / 60.0f).success() &&
            bridge.write_back_dynamic(scene, session).success(),
            "Settling fixed step failed");
    }
    bool sleeping = false;
    const auto cube_handle = session.world().find_bodies(cube_id).front();
    passed &= require(session.world().is_body_sleeping(cube_handle, sleeping).success() &&
        sleeping && cube_body->is_sleeping(),
        "Stationary Dynamic Rigidbody did not sleep");
    passed &= require(bridge.last_active_dynamic_count() == 0 &&
        bridge.last_transform_writeback_count() == 0,
        "Sleeping Dynamic Rigidbody still received Transform write-back");
    const auto stable_handle = session.world().find_bodies(cube_id).front();
    ground_box->set_friction(0.9f);
    cube_body->set_allow_sleep(false);
    cube_body->set_collision_detection(RigidbodyCollisionDetection::Continuous);
    cube_body->set_max_linear_velocity(2.0f);
    cube_body->set_max_angular_velocity(3.0f);
    passed &= require(bridge.reconcile(scene, session).success() &&
        session.world().find_bodies(cube_id).front() == stable_handle,
        "Live material, sleep, CCD, or speed change recreated a body");
    PhysicsVelocity wake_velocity;
    wake_velocity.linear[1] = 1000.0f;
    passed &= require(session.world().set_velocity(cube_handle, wake_velocity).success() &&
        session.world().is_body_sleeping(cube_handle, sleeping).success() &&
        !sleeping,
        "Velocity update did not wake a sleeping body");
    float force[3]{0.0f, 1.0f, 0.0f};
    passed &= require(session.world().add_force(cube_handle, force).success(),
        "Force update failed to wake or reach a Dynamic body");
    cube_body->set_interpolation(RigidbodyInterpolation::Interpolate);

    GameObject& kinematic = scene.create_game_object("Kinematic");
    auto* kinematic_transform = kinematic.add_component<TransformComponent>();
    kinematic_transform->local_position() = {6.0f, 2.0f, 0.0f};
    kinematic.add_component<SphereColliderComponent>();
    auto* kinematic_body = kinematic.add_component<RigidbodyComponent>();
    kinematic_body->set_motion_type(RigidbodyMotionType::Kinematic);
    scene.notify_game_object_changed(kinematic.id());
    passed &= require(bridge.reconcile(scene, session).success() &&
        session.world().find_bodies(kinematic.id()).size() == 1,
        "Kinematic Rigidbody did not create a body");
    Transform kinematic_target =
        static_cast<const TransformComponent&>(*kinematic_transform).local_transform();
    kinematic_target.position.x = 7.0f;
    passed &= require(scene.set_runtime_game_object_transform(
            kinematic.id(), kinematic_target) &&
            bridge.reconcile(scene, session).success(),
        "Kinematic Transform was not synchronized to Physics");
    PhysicsPose kinematic_pose;
    passed &= require(session.world().get_body_pose(
            session.world().find_bodies(kinematic.id()).front(),
            kinematic_pose).success() &&
            std::abs(kinematic_pose.position[0] - 7.0f) < 0.01f,
        "Kinematic target Pose differs from the Runtime Transform");

    Transform teleported =
        static_cast<const TransformComponent&>(*cube_transform).local_transform();
    teleported.position = {1.0f, 6.0f, 0.0f};
    passed &= require(scene.set_runtime_game_object_transform(cube_id, teleported) &&
        bridge.reconcile(scene, session).success(),
        "Explicit Dynamic Transform change did not reach Physics");
    PhysicsPose teleported_pose;
    passed &= require(session.world().get_body_pose(
            session.world().find_bodies(cube_id).front(), teleported_pose).success() &&
            std::abs(teleported_pose.position[1] - 6.0f) < 0.01f,
        "Dynamic Rigidbody did not teleport to explicit Runtime Transform");
    passed &= require(session.fixed_step(session.scope(), session.generation(),
            1.0f / 60.0f).success() &&
        bridge.write_back_dynamic(scene, session).success(),
        "Post-teleport fixed step failed");
    const float authoritative_y = cube_transform->world_position().y;
    passed &= require(std::abs(authoritative_y - 6.0f) < 0.05f,
        "Max Linear Velocity did not cap a 1000 m/s velocity request");
    bridge.apply_render_interpolation(scene, 0.0f);
    const auto& interpolated = scene.extract_render_data();
    const auto displayed = std::find_if(interpolated.mesh_renderers.begin(),
        interpolated.mesh_renderers.end(), [&](const auto& item) {
            return item.game_object_id == cube_id;
        });
    passed &= require(displayed != interpolated.mesh_renderers.end() &&
        std::abs(displayed->world_transform[3][1] - authoritative_y) > 1.0e-5f &&
        cube_transform->world_position().y == authoritative_y,
        "Interpolation changed authoritative Pose or failed to change RenderData");
    const float previous_y = displayed->world_transform[3][1];
    bridge.apply_render_interpolation(scene, 0.5f);
    const auto& half_render = scene.extract_render_data();
    const auto half_entry = std::find_if(half_render.mesh_renderers.begin(),
        half_render.mesh_renderers.end(), [&](const auto& item) {
            return item.game_object_id == cube_id;
        });
    passed &= require(half_entry != half_render.mesh_renderers.end() &&
        std::abs(half_entry->world_transform[3][1] -
            (previous_y + authoritative_y) * 0.5f) < 0.01f &&
        cube_transform->world_position().y == authoritative_y,
        "Interpolation did not blend fixed Physics poses at half alpha");
    bridge.restore_authoritative_render_pose(scene);
    passed &= require(std::abs(scene.extract_render_data().mesh_renderers.front().
        world_transform[3][1] - authoritative_y) < 0.01f,
        "Pause/Step interpolation reset did not restore authoritative render Pose");
    auto* cube_collider = cube.component<BoxColliderComponent>();
    const auto before_shape_change = session.world().find_bodies(cube_id).front();
    passed &= require(cube_collider->set_size({2.0f, 1.0f, 1.0f}) &&
        bridge.reconcile(scene, session).success() &&
        !session.world().body_valid(before_shape_change) &&
        session.world().find_bodies(cube_id).size() == 1,
        "Runtime Shape change was not replaced at the safe pre-step boundary");
    passed &= require(bridge.created_body_count() >= 4 &&
        bridge.retired_body_count() >= 1,
        "Shape replacement was not reflected in Physics diagnostics");

    GameObject& trigger = scene.create_game_object("Trigger Floor");
    auto* trigger_transform = trigger.add_component<TransformComponent>();
    trigger_transform->local_position() = {20.0f, 0.0f, 0.0f};
    auto* trigger_collider = trigger.add_component<BoxColliderComponent>();
    trigger_collider->set_size({10.0f, 1.0f, 10.0f});
    trigger_collider->set_is_trigger(true);
    GameObject& falling_through = scene.create_game_object("Trigger Visitor");
    auto* visitor_transform = falling_through.add_component<TransformComponent>();
    visitor_transform->local_position() = {20.0f, 2.0f, 0.0f};
    falling_through.add_component<BoxColliderComponent>();
    falling_through.add_component<RigidbodyComponent>();
    scene.notify_game_object_changed(trigger.id());
    scene.notify_game_object_changed(falling_through.id());
    passed &= require(bridge.reconcile(scene, session).success(),
        "Trigger and visitor body creation failed");
    for (int i = 0; i < 65; ++i) {
        passed &= require(bridge.reconcile(scene, session).success() &&
            session.fixed_step(session.scope(), session.generation(),
                1.0f / 60.0f).success() &&
            bridge.write_back_dynamic(scene, session).success(),
            "Trigger visitor fixed step failed");
    }
    passed &= require(visitor_transform->world_position().y < -0.5f,
        "Trigger generated an unwanted collision response");
    trigger_collider->set_enabled(false);
    passed &= require(bridge.reconcile(scene, session).success() &&
        session.world().find_bodies(trigger.id()).empty(),
        "Disabled Collider retained its Physics body");

    GameObject& parent = scene.create_game_object("Scaled Parent");
    auto* parent_transform = parent.add_component<TransformComponent>();
    parent_transform->local_position().x = 10.0f;
    parent_transform->local_scale() = {-2.0f, 3.0f, 2.0f};
    GameObject& child = scene.create_game_object("Dynamic Child");
    auto* child_transform = child.add_component<TransformComponent>();
    child_transform->local_position().y = 1.0f;
    child.add_component<SphereColliderComponent>();
    auto* child_body = child.add_component<RigidbodyComponent>();
    child_body->set_use_gravity(false);
    child_body->set_initial_linear_velocity({1.0f, 0.0f, 0.0f});
    passed &= require(scene.set_game_object_parent(child.id(), parent.id()) &&
            bridge.reconcile(scene, session).success() &&
            session.fixed_step(session.scope(), session.generation(),
                1.0f / 60.0f).success() &&
            bridge.write_back_dynamic(scene, session).success() &&
            std::isfinite(child_transform->local_position().x) &&
            std::isfinite(child_transform->world_position().x),
        "Negative/non-uniform parent scale corrupted Dynamic write-back");

    floating.set_active(false);
    passed &= require(bridge.reconcile(scene, session).success() &&
        session.world().find_bodies(floating_id).empty(),
        "Inactive GameObject retained its Physics body");
    floating.set_active(true);
    passed &= require(bridge.reconcile(scene, session).success() &&
        session.world().find_bodies(floating_id).size() == 1,
        "Re-enabled GameObject did not regain its body");
    floating_body->set_enabled(false);
    passed &= require(bridge.reconcile(scene, session).success() &&
        session.world().find_bodies(floating_id).empty(),
        "Disabled Rigidbody retained its body");
    floating_body->set_enabled(true);
    passed &= require(bridge.reconcile(scene, session).success() &&
        session.world().find_bodies(floating_id).size() == 1,
        "Re-enabled Rigidbody did not regain its body");

    auto stale = session.world().find_bodies(floating_id).front();
    passed &= require(scene.remove_game_object(floating_id) &&
        bridge.reconcile(scene, session).success() &&
        !session.world().body_valid(stale),
        "Deleted Runtime object retained a valid body handle");
    bridge.clear();
    scene.begin_stop_runtime(2);
    const auto& stopped_render = scene.extract_render_data();
    const auto stopped_cube = std::find_if(stopped_render.mesh_renderers.begin(),
        stopped_render.mesh_renderers.end(), [&](const auto& item) {
            return item.game_object_id == cube_id;
        });
    passed &= require(stopped_cube != stopped_render.mesh_renderers.end() &&
        std::abs(stopped_cube->world_transform[3][1] -
            cube_transform->world_position().y) < 0.01f,
        "Stop left an interpolated RenderData pose active");
    passed &= require(session.shutdown().success() &&
        session.world().body_count() == 0,
        "Stop did not destroy Scene Physics bodies");
    scene.cleanup();
    Log::shutdown();
    return passed ? 0 : 1;
}

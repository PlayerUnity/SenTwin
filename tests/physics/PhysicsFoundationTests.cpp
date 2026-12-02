#include "physics/PhysicsSceneBuilder.h"
#include "physics/jolt/JoltPhysicsBackend.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <memory>

using namespace sentwin::physics;

namespace {

void require(bool condition, const char* message) {
    if (!condition) { std::cerr << message << '\n'; std::exit(1); }
}

PhysicsWorldScope scope(const char* project, std::uint64_t play) {
    return {project, {"scene-document"},
        sentwin::runtime::PlaySessionGeneration(play), sentwin::runtime::RuntimeEpoch(play)};
}

PhysicsBodyDescriptor box() { return {}; }

void backend_lifecycle() {
    JoltPhysicsBackend backend;
    require(backend.initialize({}).success(), "Jolt initialize failed");
    require(backend.initialize({}).error == PhysicsError::NoChange,
        "Repeated Jolt initialize must be idempotent");
    auto body = backend.create_body(box());
    require(body.result.success() && backend.body_valid(body.handle),
        "Jolt body creation failed");
    PhysicsPose pose;
    require(backend.get_body_pose(body.handle, pose).success(), "Body pose query failed");
    require(backend.destroy_body(body.handle).success(), "Jolt body destroy failed");
    require(!backend.body_valid(body.handle), "Destroyed handle stayed valid");
    auto replacement = backend.create_body(box());
    require(replacement.result.success() && replacement.handle.index == body.handle.index &&
        replacement.handle.generation != body.handle.generation,
        "Reused slot did not advance handle generation");
    require(backend.destroy_body(body.handle).error == PhysicsError::InvalidHandle,
        "Stale handle destroyed replacement body");
    PhysicsBodyDescriptor moving;
    moving.motion = PhysicsMotionType::Dynamic;
    moving.shape = PhysicsShapeType::Sphere;
    moving.pose.position[1] = 4.0f;
    auto dynamic_body = backend.create_body(moving);
    require(dynamic_body.result.success(), "Dynamic Jolt body creation failed");
    PhysicsVelocity velocity;
    velocity.linear[0] = 2.0f;
    require(backend.set_velocity(dynamic_body.handle, velocity).success(),
        "Dynamic velocity update failed");
    require(backend.step(1.0f / 60.0f).success(), "Headless Jolt step failed");
    PhysicsPose moved;
    require(backend.get_body_pose(dynamic_body.handle, moved).success() &&
        moved.position[0] > 0.0f,
        "Headless Jolt body did not advance");
    require(backend.step(0.0f).error == PhysicsError::InvalidDescriptor,
        "Invalid fixed delta was accepted");
    require(backend.shutdown().success(), "Jolt shutdown failed");
    require(backend.shutdown().error == PhysicsError::NoChange,
        "Repeated Jolt shutdown must be idempotent");
    require(!backend.body_valid(replacement.handle), "Shutdown left handle valid");
    require(backend.initialize({}).success(), "Jolt reinitialize failed");
    auto after_restart = backend.create_body(box());
    require(after_restart.result.success() &&
        after_restart.handle.world_id != replacement.handle.world_id,
        "Backend restart reused old world identity");
    require(backend.shutdown().success(), "Jolt final shutdown failed");
}

void world_isolation_and_indices() {
    PhysicsWorld a(scope("project-A", 1));
    PhysicsWorld b(scope("project-B", 2));
    require(a.initialize().success() && b.initialize().success(),
        "Two independent worlds did not initialize");
    const PhysicsBodyIdentity first{GameObjectId("object-A"), {11}};
    const PhysicsBodyIdentity second{GameObjectId("object-B"), {22}};
    auto a_body = a.create_body(first, box());
    auto b_body = b.create_body(second, box());
    require(a_body.result.success() && b_body.result.success(), "World body create failed");
    require(a_body.handle.world_id != b_body.handle.world_id,
        "Worlds share the same body-handle identity");
    require(!b.body_valid(a_body.handle) && !a.body_valid(b_body.handle),
        "Cross-world handle was accepted");
    require(a.find_body({11}) == a_body.handle &&
        a.find_identity(a_body.handle)->game_object_id == first.game_object_id &&
        a.find_bodies(first.game_object_id).size() == 1,
        "World identity indices are inconsistent");
    require(a.create_body(first, box()).result.error == PhysicsError::DuplicateIdentity,
        "Duplicate collider identity was accepted");
    require(a.destroy_body(a_body.handle).success(), "World body destroy failed");
    require(!a.find_identity(a_body.handle) && !a.find_body({11}),
        "World retained destroyed identity");
    require(a.shutdown().success() && b.body_valid(b_body.handle),
        "Stopping one world invalidated the other");
    require(b.reset().success() && !b.body_valid(b_body.handle),
        "Reset did not expire world handles");
    require(b.shutdown().success(), "Second world shutdown failed");
    require(b.shutdown().error == PhysicsError::NoChange,
        "Repeated world shutdown was not idempotent");
}

void input_validation_and_builder() {
    PhysicsWorld invalid(scope("", 1));
    require(invalid.initialize().error == PhysicsError::InvalidScope,
        "Invalid runtime scope was accepted");
    PhysicsBodyDescriptor bad = box();
    bad.layer = 32;
    require(validate_body_descriptor(bad).error == PhysicsError::InvalidDescriptor,
        "Out-of-range PhysicsLayer was accepted");
    bad = box();
    bad.box_half_extent[0] = 0.0f;
    require(validate_body_descriptor(bad).error == PhysicsError::InvalidDescriptor,
        "Invalid box was accepted");
    PhysicsSceneBodySnapshot snapshots[] = {
        {{GameObjectId("object"), {31}}, box()},
        {{GameObjectId("other"), {32}}, box()}
    };
    auto plan = PhysicsSceneBuilder::prepare(snapshots);
    require(plan.result.success() && plan.bodies.size() == 2,
        "Value-only scene build plan failed");
    snapshots[1].identity.collider_id = {31};
    plan = PhysicsSceneBuilder::prepare(snapshots);
    require(plan.result.error == PhysicsError::DuplicateIdentity && plan.bodies.empty(),
        "Corrupt build plan left a partial result");
}

void material_and_sleep_stability() {
    JoltPhysicsBackend backend;
    require(backend.initialize({}).success(), "Stability backend failed to initialize");
    PhysicsBodyDescriptor dull_floor = box();
    dull_floor.pose.position[0] = -10.0f;
    dull_floor.pose.position[1] = -0.5f;
    dull_floor.box_half_extent[0] = 4.0f;
    dull_floor.box_half_extent[2] = 4.0f;
    auto dull_floor_body = backend.create_body(dull_floor);
    PhysicsBodyDescriptor spring_floor = dull_floor;
    spring_floor.pose.position[0] = 10.0f;
    spring_floor.restitution = 1.0f;
    auto spring_floor_body = backend.create_body(spring_floor);
    PhysicsBodyDescriptor dull_ball;
    dull_ball.motion = PhysicsMotionType::Dynamic;
    dull_ball.shape = PhysicsShapeType::Sphere;
    dull_ball.pose.position[0] = -10.0f;
    dull_ball.pose.position[1] = 2.0f;
    dull_ball.linear_damping = 0.0f;
    dull_ball.angular_damping = 0.0f;
    auto dull = backend.create_body(dull_ball);
    PhysicsBodyDescriptor spring_ball = dull_ball;
    spring_ball.pose.position[0] = 10.0f;
    spring_ball.restitution = 1.0f;
    auto spring = backend.create_body(spring_ball);
    require(dull_floor_body.result.success() && spring_floor_body.result.success() &&
        dull.result.success() && spring.result.success(),
        "Material response setup failed");
    for (int i = 0; i < 70; ++i)
        require(backend.step(1.0f / 60.0f).success(), "Material fixed step failed");
    PhysicsPose dull_pose, spring_pose;
    require(backend.get_body_pose(dull.handle, dull_pose).success() &&
        backend.get_body_pose(spring.handle, spring_pose).success() &&
        spring_pose.position[1] > dull_pose.position[1] + 0.5f,
        "Restitution did not affect the collision response");
    for (int i = 0; i < 100; ++i)
        require(backend.step(1.0f / 60.0f).success(), "Sleep fixed step failed");
    bool sleeping = false;
    require(backend.is_body_sleeping(dull.handle, sleeping).success() && sleeping,
        "Resting body did not enter Sleep");
    PhysicsVelocity wake;
    wake.linear[1] = 1.0f;
    require(backend.set_velocity(dull.handle, wake).success() &&
        backend.is_body_sleeping(dull.handle, sleeping).success() && !sleeping,
        "Velocity did not wake body");

    PhysicsBodyDescriptor slick_floor = dull_floor;
    slick_floor.pose.position[0] = 30.0f;
    slick_floor.friction = 0.0f;
    PhysicsBodyDescriptor rough_floor = slick_floor;
    rough_floor.pose.position[0] = 50.0f;
    rough_floor.friction = 1.0f;
    PhysicsBodyDescriptor slick_slider;
    slick_slider.motion = PhysicsMotionType::Dynamic;
    slick_slider.pose.position[0] = 30.0f;
    slick_slider.pose.position[1] = 0.5f;
    slick_slider.friction = 0.0f;
    slick_slider.freeze_rotation = true;
    slick_slider.linear_damping = 0.0f;
    slick_slider.allow_sleep = false;
    slick_slider.velocity.linear[0] = 2.0f;
    PhysicsBodyDescriptor rough_slider = slick_slider;
    rough_slider.pose.position[0] = 50.0f;
    rough_slider.friction = 1.0f;
    auto slick_ground_body = backend.create_body(slick_floor);
    auto rough_ground_body = backend.create_body(rough_floor);
    auto slick_body = backend.create_body(slick_slider);
    auto rough_body = backend.create_body(rough_slider);
    require(slick_ground_body.result.success() && rough_ground_body.result.success() &&
        slick_body.result.success() && rough_body.result.success(),
        "Friction body setup failed");
    for (int i = 0; i < 70; ++i)
        require(backend.step(1.0f / 60.0f).success(), "Friction fixed step failed");
    PhysicsPose slick_pose, rough_pose;
    require(backend.get_body_pose(slick_body.handle, slick_pose).success() &&
        backend.get_body_pose(rough_body.handle, rough_pose).success() &&
        slick_pose.position[0] - 30.0f > rough_pose.position[0] - 50.0f + 0.2f,
        "Friction did not slow the high-friction slider");
    require(backend.shutdown().success(), "Stability backend shutdown failed");
}

} // namespace

int main() {
    backend_lifecycle();
    world_isolation_and_indices();
    input_validation_and_builder();
    material_and_sleep_stability();
    return 0;
}

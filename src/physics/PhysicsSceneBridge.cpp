#include "PhysicsSceneBridge.h"
#include "../core/FrameDiagnostics.h"
#include "PhysicsSceneBuilder.h"

#include "../core/Log.h"
#include "../scene/Scene.h"
#include "../scene/GameObject.h"
#include "../scene/ColliderComponent.h"
#include "../scene/RigidbodyComponent.h"
#include "../scene/TransformComponent.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace sentwin::physics {
namespace {

bool safe_decompose(const glm::mat4& matrix, Transform& result) {
    if (!result.set_from_matrix(matrix)) return false;
    const glm::mat4 rebuilt = result.matrix();
    float scale = 1.0f;
    float error = 0.0f;
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            if (!std::isfinite(matrix[c][r]) || !std::isfinite(rebuilt[c][r])) return false;
            scale = std::max(scale, std::abs(matrix[c][r]));
            error = std::max(error, std::abs(matrix[c][r] - rebuilt[c][r]));
        }
    return error <= scale * 1.0e-4f;
}

PhysicsPose pose_of(const Transform& world) {
    PhysicsPose pose;
    pose.position[0] = world.position.x;
    pose.position[1] = world.position.y;
    pose.position[2] = world.position.z;
    pose.rotation[0] = world.rotation.x;
    pose.rotation[1] = world.rotation.y;
    pose.rotation[2] = world.rotation.z;
    pose.rotation[3] = world.rotation.w;
    return pose;
}

bool same_configuration(const PhysicsBodyDescriptor& a, const PhysicsBodyDescriptor& b) {
    if (a.motion != b.motion || a.shape != b.shape ||
        a.linear_damping != b.linear_damping ||
        a.angular_damping != b.angular_damping ||
        a.freeze_rotation != b.freeze_rotation || a.is_trigger != b.is_trigger ||
        a.sphere_radius != b.sphere_radius) return false;
    for (int axis = 0; axis < 3; ++axis)
        if (a.box_half_extent[axis] != b.box_half_extent[axis] ||
            a.shape_offset[axis] != b.shape_offset[axis]) return false;
    return true;
}

bool same_live_settings(const PhysicsBodyDescriptor& a, const PhysicsBodyDescriptor& b) {
    return a.layer == b.layer && a.mass == b.mass && a.use_gravity == b.use_gravity &&
        a.friction == b.friction && a.restitution == b.restitution &&
        a.allow_sleep == b.allow_sleep &&
        a.continuous_collision == b.continuous_collision &&
        a.max_linear_velocity == b.max_linear_velocity &&
        a.max_angular_velocity == b.max_angular_velocity;
}

bool near_pose(const PhysicsPose& a, const PhysicsPose& b) {
    for (int i = 0; i < 3; ++i)
        if (std::abs(a.position[i] - b.position[i]) > 1.0e-5f) return false;
    for (int i = 0; i < 4; ++i)
        if (std::abs(a.rotation[i] - b.rotation[i]) > 1.0e-5f) return false;
    return true;
}

std::array<float,13> query_source(const Scene& scene,const GameObject& object,const ColliderComponent& collider) {
    std::array<float,13> values{};
    values[0]=static_cast<float>(collider.type());
    if(const auto* box=object.component<BoxColliderComponent>())for(int i=0;i<3;++i)values[1+i]=box->size()[i];
    if(const auto* sphere=object.component<SphereColliderComponent>())values[1]=sphere->radius();
    for(int i=0;i<3;++i)values[4+i]=collider.center()[i];
    values[7]=collider.is_trigger();values[8]=collider.enabled();
    const auto* body=object.component<RigidbodyComponent>();
    values[9]=!body||body->enabled();values[10]=scene.game_object_active_in_hierarchy(object.id());
    values[11]=object.layer();values[12]=body?1+static_cast<float>(body->motion_type()):0;
    return values;
}

} // namespace

PhysicsSceneStepResult PhysicsSceneBridge::advance_fixed_step(Scene& scene,
    PhysicsRuntimeSession& session, float fixed_delta, bool measure_simulation) {
    core::diagnostics::Scope diagnostic_physics(core::diagnostics::Stage::Physics);
    PhysicsSceneStepResult step;
    step.phase = PhysicsSceneStepPhase::Reconcile;
    step.result = reconcile(scene, session);
    if (!step.success()) return step;

    step.phase = PhysicsSceneStepPhase::Simulation;
    const auto started = measure_simulation ? std::chrono::steady_clock::now()
        : std::chrono::steady_clock::time_point{};
    step.result = session.fixed_step(session.scope(), session.generation(), fixed_delta);
    if (measure_simulation)
        step.simulation_milliseconds = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - started).count();
    if (!step.success()) return step;

    step.phase = PhysicsSceneStepPhase::WriteBack;
    step.result = write_back_dynamic(scene, session);
    if (step.success()) step.phase = PhysicsSceneStepPhase::Complete;
    return step;
}

void PhysicsSceneBridge::warn_once(const GameObjectId& id, const char* diagnostic) {
    if (warned_.insert(id).second)
        SENTWIN_WARN("Physics body skipped or limited for GameObjectId '{}': {}",
            id.value(), diagnostic);
}

PhysicsResult PhysicsSceneBridge::reconcile(Scene& scene,
    PhysicsRuntimeSession& session) {
    if (session.world().status() != PhysicsWorldStatus::Ready)
        return {PhysicsError::NotInitialized, "PhysicsWorld is not ready"};

    std::unordered_set<GameObjectId> desired;
    for (const auto& holder : scene.game_objects()) {
        const GameObject& object = *holder;
        const auto* transform = object.component<TransformComponent>();
        const auto* box = object.component<BoxColliderComponent>();
        const auto* sphere = object.component<SphereColliderComponent>();
        const auto* collider = box ? static_cast<const ColliderComponent*>(box)
                                   : static_cast<const ColliderComponent*>(sphere);
        const auto* rigidbody = object.component<RigidbodyComponent>();
        if (!transform || !collider || !collider->enabled() ||
            !scene.game_object_active_in_hierarchy(object.id()) ||
            (rigidbody && !rigidbody->enabled())) continue;
        Transform world;
        if (!safe_decompose(transform->world_transform(), world)) {
            warn_once(object.id(), "World Transform is singular or contains shear");
            continue;
        }
        PhysicsBodyDescriptor descriptor;
        descriptor.layer = object.layer();
        descriptor.motion = !rigidbody ? PhysicsMotionType::Static :
            rigidbody->motion_type() == RigidbodyMotionType::Kinematic
                ? PhysicsMotionType::Kinematic : PhysicsMotionType::Dynamic;
        descriptor.pose = pose_of(world);
        descriptor.is_trigger = collider->is_trigger();
        descriptor.friction = collider->friction();
        descriptor.restitution = collider->restitution();
        for (int axis = 0; axis < 3; ++axis)
            descriptor.shape_offset[axis] = collider->center()[axis] * world.scale[axis];
        if (box) {
            const auto extents = box_world_half_extents(box->size(), world.scale);
            if (!extents) { warn_once(object.id(), "Invalid scaled Box size"); continue; }
            descriptor.shape = PhysicsShapeType::Box;
            for (int axis = 0; axis < 3; ++axis)
                descriptor.box_half_extent[axis] = (*extents)[axis];
        } else {
            const auto radius = sphere_world_radius(sphere->radius(), world.scale);
            if (!radius) { warn_once(object.id(), "Invalid scaled Sphere radius"); continue; }
            descriptor.shape = PhysicsShapeType::Sphere;
            descriptor.sphere_radius = *radius;
        }
        if (rigidbody) {
            descriptor.mass = rigidbody->mass();
            descriptor.use_gravity = rigidbody->use_gravity();
            descriptor.linear_damping = rigidbody->linear_damping();
            descriptor.angular_damping = rigidbody->angular_damping();
            descriptor.freeze_rotation = rigidbody->freeze_rotation();
            descriptor.allow_sleep = rigidbody->allow_sleep();
            descriptor.continuous_collision = rigidbody->collision_detection() ==
                RigidbodyCollisionDetection::Continuous;
            descriptor.max_linear_velocity = rigidbody->max_linear_velocity();
            descriptor.max_angular_velocity = rigidbody->max_angular_velocity();
            for (int axis = 0; axis < 3; ++axis) {
                descriptor.velocity.linear[axis] = rigidbody->initial_linear_velocity()[axis];
                descriptor.velocity.angular[axis] = rigidbody->initial_angular_velocity()[axis];
            }
            if (descriptor.motion == PhysicsMotionType::Dynamic &&
                object.parent_id().valid()) {
                if (const auto* parent = scene.game_object(object.parent_id())) {
                    if (const auto* parent_transform = parent->component<TransformComponent>()) {
                        Transform parent_world;
                        if (safe_decompose(parent_transform->world_transform(), parent_world)) {
                            const glm::vec3 s = glm::abs(parent_world.scale);
                            if (std::abs(s.x - s.y) > 1.0e-4f ||
                                std::abs(s.y - s.z) > 1.0e-4f)
                                warn_once(object.id(),
                                    "Dynamic Rigidbody below non-uniform scale may not support all rotations");
                        }
                    }
                }
            }
        }
        desired.insert(object.id());
        auto current = bodies_.find(object.id());
        if (current != bodies_.end() &&
            (!session.world().body_valid(current->second.handle) ||
             !same_configuration(current->second.descriptor, descriptor))) {
            if (session.world().body_valid(current->second.handle)) {
                (void)session.world().destroy_body(current->second.handle);
                ++retired_body_count_;
            }
            bodies_.erase(current);
            current = bodies_.end();
        }
        if (current == bodies_.end()) {
            const PhysicsBodyIdentity identity{object.id(),
                ColliderInstanceId{next_collider_id_++}};
            const PhysicsSceneBodySnapshot snapshot{identity, descriptor};
            const auto plan = PhysicsSceneBuilder::prepare(
                std::span<const PhysicsSceneBodySnapshot>(&snapshot, 1));
            if (!plan.result.success()) {
                warn_once(object.id(), "PhysicsSceneBuilder rejected the body descriptor");
                continue;
            }
            auto created = session.world().create_body(identity, plan.bodies[0].body);
            if (!created.result.success()) {
                warn_once(object.id(), "Jolt could not create a body for this Collider");
                continue;
            }
            bodies_.emplace(object.id(), Binding{
                created.handle, descriptor, transform->world_generation(),
                descriptor.pose, descriptor.pose});
            ++created_body_count_;
            if (rigidbody)
                if (auto* mutable_body = scene.game_object(object.id())->component<RigidbodyComponent>())
                    mutable_body->set_runtime_sleeping(false);
        } else {
            if (!same_live_settings(current->second.descriptor, descriptor)) {
                const auto updated = session.world().update_body_settings(
                    current->second.handle, descriptor);
                if (!updated.success()) return updated;
                current->second.descriptor.friction = descriptor.friction;
                current->second.descriptor.layer = descriptor.layer;
                current->second.descriptor.mass = descriptor.mass;
                current->second.descriptor.use_gravity = descriptor.use_gravity;
                current->second.descriptor.restitution = descriptor.restitution;
                current->second.descriptor.allow_sleep = descriptor.allow_sleep;
                current->second.descriptor.continuous_collision = descriptor.continuous_collision;
                current->second.descriptor.max_linear_velocity = descriptor.max_linear_velocity;
                current->second.descriptor.max_angular_velocity = descriptor.max_angular_velocity;
            }
            if (descriptor.motion != PhysicsMotionType::Dynamic ||
                   current->second.world_generation != transform->world_generation()) {
            if (!near_pose(current->second.descriptor.pose, descriptor.pose)) {
                const auto result = session.world().set_body_pose(
                    current->second.handle, descriptor.pose);
                if (!result.success()) return result;
                current->second.previous_fixed_pose = descriptor.pose;
                current->second.current_fixed_pose = descriptor.pose;
            }
            current->second.descriptor.pose = descriptor.pose;
            current->second.world_generation = transform->world_generation();
            }
        }
    }
    for(auto& [id,binding]:bodies_) {
        if(!desired.contains(id))continue;
        const auto* object=scene.game_object(id);
        const auto* collider=object->component<BoxColliderComponent>() ?
            static_cast<const ColliderComponent*>(object->component<BoxColliderComponent>()) :
            static_cast<const ColliderComponent*>(object->component<SphereColliderComponent>());
        binding.query_source=query_source(scene,*object,*collider);
    }
    for (auto it = bodies_.begin(); it != bodies_.end();) {
        if (desired.contains(it->first)) { ++it; continue; }
        if (session.world().body_valid(it->second.handle)) {
            (void)session.world().destroy_body(it->second.handle);
            ++retired_body_count_;
        }
        if (auto* removed = scene.game_object(it->first))
            if (auto* body = removed->component<RigidbodyComponent>())
                body->set_runtime_sleeping(false);
        it = bodies_.erase(it);
    }
    return {};
}

void PhysicsSceneBridge::restore_authoritative_render_pose(Scene& scene) {
    for (auto& [id, binding] : bodies_) {
        if (!binding.render_interpolated) continue;
        const GameObject* object = scene.game_object(id);
        const auto* transform = object ? object->component<TransformComponent>() : nullptr;
        if (transform)
            (void)scene.set_runtime_render_pose(id, transform->world_transform());
        binding.render_interpolated = false;
    }
}

void PhysicsSceneBridge::apply_render_interpolation(Scene& scene, float alpha) {
    alpha = std::clamp(alpha, 0.0f, 1.0f);
    for (auto& [id, binding] : bodies_) {
        if (binding.descriptor.motion != PhysicsMotionType::Dynamic) continue;
        const GameObject* object = scene.game_object(id);
        const auto* body = object ? object->component<RigidbodyComponent>() : nullptr;
        const auto* transform = object ? object->component<TransformComponent>() : nullptr;
        const auto* box = object ? object->component<BoxColliderComponent>() : nullptr;
        const auto* sphere = object ? object->component<SphereColliderComponent>() : nullptr;
        if (!body || !body->enabled() || !scene.game_object_active_in_hierarchy(id) ||
            !transform || (!(box && box->enabled()) &&
                !(sphere && sphere->enabled())) ||
            body->interpolation() != RigidbodyInterpolation::Interpolate) continue;
        Transform display;
        if (!safe_decompose(transform->world_transform(), display)) continue;
        const auto& old = binding.previous_fixed_pose;
        const auto& current = binding.current_fixed_pose;
        if (near_pose(old, current)) continue;
        display.position = glm::mix(glm::vec3(old.position[0], old.position[1], old.position[2]),
            glm::vec3(current.position[0], current.position[1], current.position[2]), alpha);
        const glm::quat old_rotation(old.rotation[3], old.rotation[0], old.rotation[1], old.rotation[2]);
        const glm::quat current_rotation(current.rotation[3], current.rotation[0],
            current.rotation[1], current.rotation[2]);
        display.set_rotation(glm::normalize(glm::slerp(old_rotation, current_rotation, alpha)));
        binding.render_interpolated = scene.set_runtime_render_pose(id, display.matrix());
    }
}

PhysicsResult PhysicsSceneBridge::write_back_dynamic(Scene& scene,
    PhysicsRuntimeSession& session) {
    last_active_dynamic_count_ = 0;
    last_transform_writeback_count_ = 0;
    writeback_order_.clear();
    writeback_order_.reserve(bodies_.size());
    for (const auto& [id, binding] : bodies_)
        if (binding.descriptor.motion == PhysicsMotionType::Dynamic)
            writeback_order_.push_back(id);
    const auto depth = [&](GameObjectId id) {
        std::size_t result = 0;
        while (const GameObject* object = scene.game_object(id)) {
            if (!object->parent_id().valid() || ++result > bodies_.size() +
                    scene.game_objects().size()) break;
            id = object->parent_id();
        }
        return result;
    };
    std::sort(writeback_order_.begin(), writeback_order_.end(), [&](const GameObjectId& a,
            const GameObjectId& b) {
        const auto da = depth(a), db = depth(b);
        return da != db ? da < db : a.value() < b.value();
    });
    for (const GameObjectId& id : writeback_order_) {
        auto& binding = bodies_.at(id);
        if (!session.world().body_valid(binding.handle)) continue;
        GameObject* object = scene.game_object(id);
        auto* transform = object ? object->component<TransformComponent>() : nullptr;
        if (!transform) continue;
        bool sleeping = false;
        auto result = session.world().is_body_sleeping(binding.handle, sleeping);
        if (!result.success()) return result;
        if (auto* body = object->component<RigidbodyComponent>())
            body->set_runtime_sleeping(sleeping);
        if (sleeping) continue;
        ++last_active_dynamic_count_;
        PhysicsPose pose;
        result = session.world().get_body_pose(binding.handle, pose);
        if (!result.success()) return result;
        binding.previous_fixed_pose = binding.current_fixed_pose;
        binding.current_fixed_pose = pose;
        if (near_pose(binding.descriptor.pose, pose)) continue;
        Transform world;
        if (!safe_decompose(transform->world_transform(), world)) {
            warn_once(id, "Dynamic world transform cannot be decomposed");
            continue;
        }
        world.position = {pose.position[0], pose.position[1], pose.position[2]};
        world.set_rotation(glm::quat(pose.rotation[3], pose.rotation[0],
            pose.rotation[1], pose.rotation[2]));
        glm::mat4 parent_world(1.0f);
        if (object->parent_id().valid()) {
            const GameObject* parent = scene.game_object(object->parent_id());
            const auto* parent_transform = parent
                ? parent->component<TransformComponent>() : nullptr;
            if (!parent_transform) {
                warn_once(id, "Dynamic Rigidbody parent is missing");
                continue;
            }
            parent_world = parent_transform->world_transform();
            if (!std::isfinite(glm::determinant(parent_world)) ||
                std::abs(glm::determinant(parent_world)) < 1.0e-7f) {
                warn_once(id, "Dynamic Rigidbody parent matrix is not invertible");
                continue;
            }
        }
        Transform local;
        if (!safe_decompose(glm::inverse(parent_world) * world.matrix(), local)) {
            warn_once(id, "Dynamic Rigidbody local transform cannot be safely decomposed");
            continue;
        }
        if (!scene.set_runtime_game_object_transform(id, local))
            return {PhysicsError::InvalidScope, "Runtime Scene rejected Physics Transform"};
        ++last_transform_writeback_count_;
        binding.descriptor.pose = pose;
        binding.world_generation = transform->world_generation();
    }
    return {};
}

void PhysicsSceneBridge::clear() noexcept {
    bodies_.clear();
    warned_.clear();
    writeback_order_.clear();
    last_active_dynamic_count_ = 0;
    last_transform_writeback_count_ = 0;
    created_body_count_ = 0;
    retired_body_count_ = 0;
    next_collider_id_ = 1;
}

bool PhysicsSceneBridge::query_sources_current(const Scene& scene,const PhysicsRuntimeSession& session,
    std::span<const GameObjectId> ids) const {
    if(session.world().status()!=PhysicsWorldStatus::Ready)return false;
    for(const auto& id:ids) {
        const auto* object=scene.game_object(id);if(!object)return false;
        const auto* collider=object->component<BoxColliderComponent>() ?
            static_cast<const ColliderComponent*>(object->component<BoxColliderComponent>()) :
            static_cast<const ColliderComponent*>(object->component<SphereColliderComponent>());
        if(!collider)return false;
        const auto source=query_source(scene,*object,*collider);
        const auto it=bodies_.find(id);
        if(!source[8]||!source[9]||!source[10]) { if(it!=bodies_.end())return false; continue; }
        const auto* transform=object->component<TransformComponent>();
        if(it==bodies_.end()||!transform||transform->local_dirty()||transform->world_dirty()||
            !session.world().body_valid(it->second.handle)||it->second.world_generation!=transform->world_generation()||
            it->second.query_source!=source)return false;
    }
    return true;
}

} // namespace sentwin::physics

#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/MotionProperties.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>

#include "JoltPhysicsBackend.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <mutex>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace sentwin::physics {
namespace {

std::mutex factory_mutex;
std::uint32_t factory_users = 0;
std::atomic<std::uint64_t> next_world_id{1};

void acquire_jolt_factory() {
    std::scoped_lock lock(factory_mutex);
    if (factory_users == 0) {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        try {
            JPH::RegisterTypes();
        } catch (...) {
            delete JPH::Factory::sInstance;
            JPH::Factory::sInstance = nullptr;
            throw;
        }
    }
    ++factory_users;
}

void release_jolt_factory() {
    std::scoped_lock lock(factory_mutex);
    if (factory_users == 0) return;
    if (--factory_users == 0) {
        JPH::UnregisterTypes();
        delete JPH::Factory::sInstance;
        JPH::Factory::sInstance = nullptr;
    }
}

constexpr JPH::ObjectLayer nonmoving_layer = 0;
constexpr JPH::ObjectLayer moving_layer = 1;
constexpr JPH::BroadPhaseLayer nonmoving_broadphase{0};
constexpr JPH::BroadPhaseLayer moving_broadphase{1};

class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface {
public:
    JPH::uint GetNumBroadPhaseLayers() const override { return 2; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override {
        return layer == nonmoving_layer ? nonmoving_broadphase : moving_broadphase;
    }
};

class ObjectVsBroadPhase final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer object, JPH::BroadPhaseLayer broadphase) const override {
        return object == moving_layer || broadphase == moving_broadphase;
    }
};

class ObjectPairs final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override {
        return a == moving_layer || b == moving_layer;
    }
};

// Query filtering happens inside Jolt's narrow-phase traversal, before the
// nearest accepted hit is selected. UserData holds only a numeric layer.
class RaycastBodyFilter final : public JPH::BodyFilter {
public:
    RaycastBodyFilter(LayerMask mask, bool include_triggers)
        : mask_(mask), include_triggers_(include_triggers) {}
    bool ShouldCollideLocked(const JPH::Body& body) const override {
        const auto layer = static_cast<PhysicsLayer>(body.GetUserData());
        return mask_.contains(layer) && (include_triggers_ || !body.IsSensor());
    }
private:
    LayerMask mask_;
    bool include_triggers_;
};

JPH::RVec3 position_of(const PhysicsPose& pose) {
    return {pose.position[0], pose.position[1], pose.position[2]};
}
JPH::Quat rotation_of(const PhysicsPose& pose) {
    JPH::Quat rotation(pose.rotation[0], pose.rotation[1], pose.rotation[2], pose.rotation[3]);
    return rotation.Normalized();
}
JPH::Vec3 linear_of(const float (&v)[3]) { return {v[0], v[1], v[2]}; }
JPH::Vec3 bounded(const float (&v)[3], float limit) {
    JPH::Vec3 result = linear_of(v);
    const float length = result.Length();
    return length > limit ? result * (limit / length) : result;
}

// Jolt calls this from worker threads while bodies are locked. The callbacks
// only reserve a slot and copy numeric data; no logging, allocation or Scene
// access is permitted here. Overflow is reported after the step on main.
class ContactCollector final : public JPH::ContactListener {
public:
    struct Raw {
        std::uint32_t body_a = 0, body_b = 0;
        std::uint32_t subshape_a = 0, subshape_b = 0;
        float point[3] = {}, normal[3] = {}, velocity[3] = {};
        bool removed = false, trigger = false;
    };
    static_assert(std::is_trivially_copyable_v<Raw>);
    static constexpr std::uint32_t capacity = 16384;
    void reset() noexcept { count_.store(0, std::memory_order_release); }
    std::uint32_t count() const noexcept { return count_.load(std::memory_order_acquire); }
    const Raw& at(std::uint32_t index) const noexcept { return values_[index]; }

    void OnContactAdded(const JPH::Body& a, const JPH::Body& b,
        const JPH::ContactManifold& manifold, JPH::ContactSettings& settings) override {
        record(a, b, manifold, settings);
    }
    void OnContactPersisted(const JPH::Body& a, const JPH::Body& b,
        const JPH::ContactManifold& manifold, JPH::ContactSettings& settings) override {
        record(a, b, manifold, settings);
    }
    void OnContactRemoved(const JPH::SubShapeIDPair& pair) override {
        const auto index = count_.fetch_add(1, std::memory_order_relaxed);
        if (index >= capacity) return;
        Raw& raw = values_[index];
        raw = {};
        raw.removed = true;
        raw.body_a = pair.GetBody1ID().GetIndexAndSequenceNumber();
        raw.body_b = pair.GetBody2ID().GetIndexAndSequenceNumber();
        raw.subshape_a = pair.GetSubShapeID1().GetValue();
        raw.subshape_b = pair.GetSubShapeID2().GetValue();
    }
private:
    void record(const JPH::Body& a, const JPH::Body& b,
        const JPH::ContactManifold& manifold, const JPH::ContactSettings& settings) {
        const auto index = count_.fetch_add(1, std::memory_order_relaxed);
        if (index >= capacity) return;
        Raw& raw = values_[index];
        raw = {};
        raw.body_a = a.GetID().GetIndexAndSequenceNumber();
        raw.body_b = b.GetID().GetIndexAndSequenceNumber();
        raw.subshape_a = manifold.mSubShapeID1.GetValue();
        raw.subshape_b = manifold.mSubShapeID2.GetValue();
        raw.trigger = settings.mIsSensor || a.IsSensor() || b.IsSensor();
        const JPH::RVec3 point = manifold.mRelativeContactPointsOn1.empty()
            ? manifold.mBaseOffset : manifold.GetWorldSpaceContactPointOn1(0);
        raw.point[0] = static_cast<float>(point.GetX());
        raw.point[1] = static_cast<float>(point.GetY());
        raw.point[2] = static_cast<float>(point.GetZ());
        const JPH::Vec3 normal = manifold.mWorldSpaceNormal;
        raw.normal[0] = normal.GetX(); raw.normal[1] = normal.GetY(); raw.normal[2] = normal.GetZ();
        const JPH::Vec3 relative = b.GetLinearVelocity() - a.GetLinearVelocity();
        raw.velocity[0] = relative.GetX(); raw.velocity[1] = relative.GetY();
        raw.velocity[2] = relative.GetZ();
    }
    std::array<Raw, capacity> values_{};
    std::atomic<std::uint32_t> count_{0};
};

} // namespace

struct JoltPhysicsBackend::Impl {
    struct Slot {
        JPH::BodyID body_id;
        std::uint32_t generation = 1;
        bool active = false;
        PhysicsMotionType motion = PhysicsMotionType::Static;
        float max_linear_velocity = 500.0f;
        float max_angular_velocity = 47.12389f;
        float mass = 1.0f;
        bool allow_sleep = true;
    };
    BroadPhaseLayers broadphase;
    ObjectVsBroadPhase object_vs_broadphase;
    ObjectPairs object_pairs;
    ContactCollector contacts;
    std::unique_ptr<JPH::TempAllocatorImpl> allocator;
    std::unique_ptr<JPH::JobSystemThreadPool> jobs;
    std::unique_ptr<JPH::PhysicsSystem> system;
    std::vector<Slot> slots;
    std::vector<std::uint32_t> free_slots;
    std::uint64_t world_id = 0;
    bool factory_acquired = false;

    Slot* lookup(PhysicsBodyHandle handle) {
        if (handle.world_id != world_id || handle.index >= slots.size()) return nullptr;
        Slot& slot = slots[handle.index];
        return slot.active && slot.generation == handle.generation ? &slot : nullptr;
    }
    const Slot* lookup(PhysicsBodyHandle handle) const {
        return const_cast<Impl*>(this)->lookup(handle);
    }
    void clear_bodies() {
        if (!system) return;
        JPH::BodyInterface& bodies = system->GetBodyInterface();
        for (std::uint32_t index = 0; index < slots.size(); ++index) {
            Slot& slot = slots[index];
            if (!slot.active) continue;
            bodies.RemoveBody(slot.body_id);
            bodies.DestroyBody(slot.body_id);
            slot.active = false;
            if (++slot.generation == 0) slot.generation = 1;
            free_slots.push_back(index);
        }
    }
};

JoltPhysicsBackend::JoltPhysicsBackend() : impl_(std::make_unique<Impl>()) {}
JoltPhysicsBackend::~JoltPhysicsBackend() { shutdown(); }

PhysicsResult JoltPhysicsBackend::initialize(const PhysicsSettings& settings) {
    if (impl_->system) return {PhysicsError::NoChange, "Jolt already initialized"};
    if (settings.max_bodies == 0 || settings.max_body_pairs == 0 ||
        settings.max_contact_constraints == 0 || settings.temp_allocator_bytes < 1024 ||
        settings.worker_threads == 0)
        return {PhysicsError::InvalidDescriptor, "Invalid physics settings"};
    try {
        acquire_jolt_factory();
        impl_->factory_acquired = true;
        impl_->allocator = std::make_unique<JPH::TempAllocatorImpl>(settings.temp_allocator_bytes);
        impl_->jobs = std::make_unique<JPH::JobSystemThreadPool>(
            JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers,
            static_cast<int>(settings.worker_threads));
        impl_->system = std::make_unique<JPH::PhysicsSystem>();
        impl_->system->Init(settings.max_bodies, 0, settings.max_body_pairs,
            settings.max_contact_constraints, impl_->broadphase,
            impl_->object_vs_broadphase, impl_->object_pairs);
        impl_->system->SetContactListener(&impl_->contacts);
        impl_->world_id = next_world_id.fetch_add(1, std::memory_order_relaxed);
        if (impl_->world_id == 0)
            impl_->world_id = next_world_id.fetch_add(1, std::memory_order_relaxed);
        return {};
    } catch (const std::exception& error) {
        shutdown();
        return {PhysicsError::BackendFailure, error.what()};
    }
}

PhysicsResult JoltPhysicsBackend::shutdown() {
    if (!impl_->factory_acquired) return {PhysicsError::NoChange, "Jolt already stopped"};
    // Stop callbacks before destroying bodies; jobs have already joined.
    if (impl_->system) impl_->system->SetContactListener(nullptr);
    // worker jobs and allocator must outlive it. Globals are released last.
    impl_->clear_bodies();
    impl_->system.reset();
    impl_->jobs.reset();
    impl_->allocator.reset();
    impl_->slots.clear();
    impl_->free_slots.clear();
    impl_->world_id = 0;
    impl_->factory_acquired = false;
    release_jolt_factory();
    return {};
}

PhysicsBodyCreateResult JoltPhysicsBackend::create_body(
    const PhysicsBodyDescriptor& descriptor) {
    if (!impl_->system) return {{PhysicsError::NotInitialized, "Jolt is not initialized"}, {}};
    PhysicsResult validation = validate_body_descriptor(descriptor);
    if (!validation.success()) return {std::move(validation), {}};
    JPH::RefConst<JPH::Shape> shape;
    if (descriptor.shape == PhysicsShapeType::Box) {
        shape = new JPH::BoxShape(JPH::Vec3(descriptor.box_half_extent[0],
            descriptor.box_half_extent[1], descriptor.box_half_extent[2]));
    } else {
        shape = new JPH::SphereShape(descriptor.sphere_radius);
    }
    if (descriptor.shape_offset[0] != 0.0f || descriptor.shape_offset[1] != 0.0f ||
        descriptor.shape_offset[2] != 0.0f) {
        JPH::RotatedTranslatedShapeSettings shifted(
            JPH::Vec3(descriptor.shape_offset[0], descriptor.shape_offset[1],
                descriptor.shape_offset[2]), JPH::Quat::sIdentity(), shape.GetPtr());
        const auto created = shifted.Create();
        if (created.HasError())
            return {{PhysicsError::InvalidDescriptor, created.GetError().c_str()}, {}};
        shape = created.Get();
    }
    JPH::EMotionType motion = JPH::EMotionType::Static;
    if (descriptor.motion == PhysicsMotionType::Dynamic) motion = JPH::EMotionType::Dynamic;
    if (descriptor.motion == PhysicsMotionType::Kinematic) motion = JPH::EMotionType::Kinematic;
    JPH::BodyCreationSettings body_settings(shape, position_of(descriptor.pose),
        rotation_of(descriptor.pose), motion,
        descriptor.motion == PhysicsMotionType::Static ? nonmoving_layer : moving_layer);
    body_settings.mIsSensor = descriptor.is_trigger;
    body_settings.mUserData = descriptor.layer;
    body_settings.mFriction = descriptor.friction;
    body_settings.mRestitution = descriptor.restitution;
    body_settings.mAllowSleeping = descriptor.allow_sleep;
    body_settings.mMotionQuality = descriptor.continuous_collision
        ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete;
    body_settings.mMaxLinearVelocity = descriptor.max_linear_velocity;
    body_settings.mMaxAngularVelocity = descriptor.max_angular_velocity;
    body_settings.mGravityFactor = descriptor.use_gravity ? 1.0f : 0.0f;
    body_settings.mLinearDamping = descriptor.linear_damping;
    body_settings.mAngularDamping = descriptor.angular_damping;
    if (descriptor.motion == PhysicsMotionType::Dynamic) {
        body_settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
        body_settings.mMassPropertiesOverride.mMass = descriptor.mass;
        if (descriptor.freeze_rotation)
            body_settings.mAllowedDOFs = JPH::EAllowedDOFs::TranslationX |
                JPH::EAllowedDOFs::TranslationY | JPH::EAllowedDOFs::TranslationZ;
    }
    JPH::BodyInterface& bodies = impl_->system->GetBodyInterface();
    JPH::BodyID body_id = bodies.CreateAndAddBody(body_settings,
        descriptor.motion == PhysicsMotionType::Static
            ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
    if (body_id.IsInvalid()) return {{PhysicsError::BackendFailure, "Jolt body allocation failed"}, {}};
    if (descriptor.motion != PhysicsMotionType::Static)
        bodies.SetLinearAndAngularVelocity(body_id,
            bounded(descriptor.velocity.linear, descriptor.max_linear_velocity),
            bounded(descriptor.velocity.angular, descriptor.max_angular_velocity));
    std::uint32_t index;
    try {
        if (impl_->free_slots.empty()) {
            index = static_cast<std::uint32_t>(impl_->slots.size());
            impl_->slots.emplace_back();
        } else {
            index = impl_->free_slots.back();
            impl_->free_slots.pop_back();
        }
    } catch (const std::exception& error) {
        bodies.RemoveBody(body_id);
        bodies.DestroyBody(body_id);
        return {{PhysicsError::InternalError, error.what()}, {}};
    }
    Impl::Slot& slot = impl_->slots[index];
    slot.body_id = body_id;
    slot.active = true;
    slot.mass = descriptor.mass;
    slot.allow_sleep = descriptor.allow_sleep;
    slot.motion = descriptor.motion;
    slot.max_linear_velocity = descriptor.max_linear_velocity;
    slot.max_angular_velocity = descriptor.max_angular_velocity;
    return {{}, {index, slot.generation, impl_->world_id}};
}

PhysicsResult JoltPhysicsBackend::destroy_body(PhysicsBodyHandle handle) {
    Impl::Slot* slot = impl_->lookup(handle);
    if (!impl_->system || !slot)
        return {PhysicsError::InvalidHandle, "Jolt body handle is missing or expired"};
    JPH::BodyInterface& bodies = impl_->system->GetBodyInterface();
    bodies.RemoveBody(slot->body_id);
    bodies.DestroyBody(slot->body_id);
    slot->active = false;
    if (++slot->generation == 0) slot->generation = 1;
    impl_->free_slots.push_back(handle.index);
    return {};
}

PhysicsResult JoltPhysicsBackend::set_body_pose(
    PhysicsBodyHandle handle, const PhysicsPose& pose) {
    Impl::Slot* slot = impl_->lookup(handle);
    if (!impl_->system || !slot)
        return {PhysicsError::InvalidHandle, "Jolt body handle is missing or expired"};
    PhysicsBodyDescriptor validation;
    validation.pose = pose;
    PhysicsResult result = validate_body_descriptor(validation);
    if (!result.success()) return result;
    impl_->system->GetBodyInterface().SetPositionAndRotation(slot->body_id,
        position_of(pose), rotation_of(pose),
        slot->motion == PhysicsMotionType::Static
            ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
    return {};
}

PhysicsResult JoltPhysicsBackend::get_body_pose(
    PhysicsBodyHandle handle, PhysicsPose& pose) const {
    const Impl::Slot* slot = impl_->lookup(handle);
    if (!impl_->system || !slot)
        return {PhysicsError::InvalidHandle, "Jolt body handle is missing or expired"};
    JPH::RVec3 position;
    JPH::Quat rotation;
    impl_->system->GetBodyInterface().GetPositionAndRotation(slot->body_id, position, rotation);
    pose.position[0] = static_cast<float>(position.GetX());
    pose.position[1] = static_cast<float>(position.GetY());
    pose.position[2] = static_cast<float>(position.GetZ());
    pose.rotation[0] = rotation.GetX();
    pose.rotation[1] = rotation.GetY();
    pose.rotation[2] = rotation.GetZ();
    pose.rotation[3] = rotation.GetW();
    return {};
}

PhysicsResult JoltPhysicsBackend::set_velocity(
    PhysicsBodyHandle handle, const PhysicsVelocity& velocity) {
    Impl::Slot* slot = impl_->lookup(handle);
    if (!impl_->system || !slot)
        return {PhysicsError::InvalidHandle, "Jolt body handle is missing or expired"};
    if (slot->motion == PhysicsMotionType::Static)
        return {PhysicsError::InvalidDescriptor, "Static body velocity cannot be set"};
    for (float value : velocity.linear) if (!std::isfinite(value))
        return {PhysicsError::InvalidDescriptor, "Non-finite linear velocity"};
    for (float value : velocity.angular) if (!std::isfinite(value))
        return {PhysicsError::InvalidDescriptor, "Non-finite angular velocity"};
    impl_->system->GetBodyInterface().SetLinearAndAngularVelocity(slot->body_id,
        bounded(velocity.linear, slot->max_linear_velocity),
        bounded(velocity.angular, slot->max_angular_velocity));
    impl_->system->GetBodyInterface().ActivateBody(slot->body_id);
    return {};
}

PhysicsResult JoltPhysicsBackend::get_velocity(
    PhysicsBodyHandle handle, PhysicsVelocity& velocity) const {
    const Impl::Slot* slot = impl_->lookup(handle);
    if (!impl_->system || !slot)
        return {PhysicsError::InvalidHandle, "Jolt body handle is missing or expired"};
    JPH::Vec3 linear, angular;
    impl_->system->GetBodyInterface().GetLinearAndAngularVelocity(slot->body_id, linear, angular);
    for (int i = 0; i < 3; ++i) {
        velocity.linear[i] = linear[i];
        velocity.angular[i] = angular[i];
    }
    return {};
}

PhysicsResult JoltPhysicsBackend::apply_force(PhysicsBodyHandle handle,
    const float vector[3], PhysicsForceMode mode, bool torque, float fixed_delta) {
    Impl::Slot* slot = impl_->lookup(handle);
    if (!impl_->system || !slot)
        return {PhysicsError::InvalidHandle, "Jolt body handle is missing or expired"};
    if (slot->motion != PhysicsMotionType::Dynamic)
        return {PhysicsError::InvalidDescriptor, "Force requires a Dynamic body"};
    if (!vector || !std::isfinite(fixed_delta) || fixed_delta <= 0.0f)
        return {PhysicsError::InvalidDescriptor, "Invalid force or fixed delta"};
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(vector[i]))
            return {PhysicsError::InvalidDescriptor, "Non-finite force"};
    if (static_cast<std::uint32_t>(mode) > static_cast<std::uint32_t>(PhysicsForceMode::VelocityChange))
        return {PhysicsError::InvalidDescriptor, "Invalid ForceMode"};
    auto& bodies = impl_->system->GetBodyInterface();
    const JPH::Vec3 value(vector[0], vector[1], vector[2]);
    switch (mode) {
    case PhysicsForceMode::Force:
        if (torque) bodies.AddTorque(slot->body_id, value);
        else bodies.AddForce(slot->body_id, value);
        break;
    case PhysicsForceMode::Acceleration:
        if (torque) {
            JPH::Vec3 angular = bodies.GetAngularVelocity(slot->body_id);
            bodies.SetAngularVelocity(slot->body_id,
                angular + value * fixed_delta);
        } else bodies.AddForce(slot->body_id, value * slot->mass);
        break;
    case PhysicsForceMode::Impulse:
        if (torque) bodies.AddAngularImpulse(slot->body_id, value);
        else bodies.AddImpulse(slot->body_id, value);
        break;
    case PhysicsForceMode::VelocityChange: {
        JPH::Vec3 linear, angular;
        bodies.GetLinearAndAngularVelocity(slot->body_id, linear, angular);
        if (torque) angular += value;
        else linear += value;
        bodies.SetLinearAndAngularVelocity(slot->body_id, linear, angular);
        break;
    }
    }
    bodies.ActivateBody(slot->body_id);
    return {};
}

PhysicsResult JoltPhysicsBackend::set_awake(PhysicsBodyHandle handle, bool awake) {
    Impl::Slot* slot = impl_->lookup(handle);
    if (!impl_->system || !slot)
        return {PhysicsError::InvalidHandle, "Jolt body handle is missing or expired"};
    if (slot->motion != PhysicsMotionType::Dynamic)
        return {PhysicsError::InvalidDescriptor, "Wake/Sleep requires a Dynamic body"};
    if (!awake && !slot->allow_sleep)
        return {PhysicsError::InvalidDescriptor, "Sleep is disabled for this body"};
    if (awake) impl_->system->GetBodyInterface().ActivateBody(slot->body_id);
    else impl_->system->GetBodyInterface().DeactivateBody(slot->body_id);
    return {};
}

PhysicsResult JoltPhysicsBackend::raycast(const float origin[3],
    const float direction[3], float max_distance, LayerMask layer_mask,
    bool include_triggers, PhysicsRaycastHit& hit) const {
    hit = {};
    if (!impl_->system) return {PhysicsError::NotInitialized, "Jolt is not initialized"};
    if (!origin || !direction || !std::isfinite(max_distance) || max_distance <= 0.0f)
        return {PhysicsError::InvalidDescriptor, "Invalid ray"};
    float length_squared = 0.0f;
    for (int i = 0; i < 3; ++i) {
        if (!std::isfinite(origin[i]) || !std::isfinite(direction[i]))
            return {PhysicsError::InvalidDescriptor, "Non-finite ray"};
        length_squared += direction[i] * direction[i];
    }
    if (!std::isfinite(length_squared) || length_squared <= 1.0e-12f)
        return {PhysicsError::InvalidDescriptor, "Zero ray direction"};
    const float scale = max_distance / std::sqrt(length_squared);
    const JPH::RRayCast ray(JPH::RVec3(origin[0], origin[1], origin[2]),
        JPH::Vec3(direction[0] * scale, direction[1] * scale, direction[2] * scale));
    JPH::RayCastResult result;
    const RaycastBodyFilter filter(layer_mask, include_triggers);
    if (!impl_->system->GetNarrowPhaseQuery().CastRay(ray, result, {}, {}, filter)) return {};
    for (std::uint32_t i = 0; i < impl_->slots.size(); ++i) {
        const auto& slot = impl_->slots[i];
        if (!slot.active || slot.body_id != result.mBodyID) continue;
        hit.hit = true;
        hit.is_trigger = !include_triggers ? false :
            impl_->system->GetBodyInterface().IsSensor(slot.body_id);
        hit.body = {i, slot.generation, impl_->world_id};
        hit.distance = result.mFraction * max_distance;
        const auto point = ray.GetPointOnRay(result.mFraction);
        for (int axis = 0; axis < 3; ++axis) hit.point[axis] = static_cast<float>(point[axis]);
        JPH::BodyLockRead lock(impl_->system->GetBodyLockInterface(), slot.body_id);
        if (lock.Succeeded()) {
            const auto normal = lock.GetBody().GetWorldSpaceSurfaceNormal(
                result.mSubShapeID2, point);
            for (int axis = 0; axis < 3; ++axis) hit.normal[axis] = normal[axis];
        }
        return {};
    }
    return {PhysicsError::InvalidHandle, "Raycast hit an untracked body"};
}

PhysicsResult JoltPhysicsBackend::add_force(
    PhysicsBodyHandle handle, const float force[3]) {
    Impl::Slot* slot = impl_->lookup(handle);
    if (!impl_->system || !slot)
        return {PhysicsError::InvalidHandle, "Jolt body handle is missing or expired"};
    if (slot->motion != PhysicsMotionType::Dynamic)
        return {PhysicsError::InvalidDescriptor, "Force requires a Dynamic body"};
    for (int axis = 0; axis < 3; ++axis)
        if (!std::isfinite(force[axis]))
            return {PhysicsError::InvalidDescriptor, "Non-finite force"};
    impl_->system->GetBodyInterface().AddForce(slot->body_id,
        JPH::Vec3(force[0], force[1], force[2]));
    impl_->system->GetBodyInterface().ActivateBody(slot->body_id);
    return {};
}

PhysicsResult JoltPhysicsBackend::update_body_settings(
    PhysicsBodyHandle handle, const PhysicsBodyDescriptor& descriptor) {
    Impl::Slot* slot = impl_->lookup(handle);
    if (!impl_->system || !slot)
        return {PhysicsError::InvalidHandle, "Jolt body handle is missing or expired"};
    const auto validation = validate_body_descriptor(descriptor);
    if (!validation.success()) return validation;
    auto& interface = impl_->system->GetBodyInterface();
    interface.SetUserData(slot->body_id, descriptor.layer);
    interface.SetFriction(slot->body_id, descriptor.friction);
    interface.SetRestitution(slot->body_id, descriptor.restitution);
    if (slot->motion != PhysicsMotionType::Static) {
        interface.SetMotionQuality(slot->body_id, descriptor.continuous_collision
            ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete);
        interface.SetMaxLinearVelocity(slot->body_id, descriptor.max_linear_velocity);
        interface.SetMaxAngularVelocity(slot->body_id, descriptor.max_angular_velocity);
        slot->max_linear_velocity = descriptor.max_linear_velocity;
        slot->max_angular_velocity = descriptor.max_angular_velocity;
        JPH::Vec3 linear_velocity, angular_velocity;
        interface.GetLinearAndAngularVelocity(slot->body_id,
            linear_velocity, angular_velocity);
        const auto clamp_vector = [](JPH::Vec3 value, float maximum) {
            const float length = value.Length();
            return length > maximum ? value * (maximum / length) : value;
        };
        if (linear_velocity.Length() > descriptor.max_linear_velocity ||
            angular_velocity.Length() > descriptor.max_angular_velocity)
            interface.SetLinearAndAngularVelocity(slot->body_id,
                clamp_vector(linear_velocity, descriptor.max_linear_velocity),
                clamp_vector(angular_velocity, descriptor.max_angular_velocity));
        {
            JPH::BodyLockWrite lock(impl_->system->GetBodyLockInterface(), slot->body_id);
            if (!lock.Succeeded())
                return {PhysicsError::InvalidHandle, "Jolt body vanished during settings update"};
            lock.GetBody().SetAllowSleeping(descriptor.allow_sleep);
            if (slot->motion == PhysicsMotionType::Dynamic) {
                lock.GetBody().GetMotionProperties()->SetGravityFactor(
                    descriptor.use_gravity ? 1.0f : 0.0f);
                if (slot->mass != descriptor.mass)
                    lock.GetBody().GetMotionProperties()->ScaleToMass(descriptor.mass);
            }
        }
        slot->mass = descriptor.mass;
        slot->allow_sleep = descriptor.allow_sleep;
        if (!descriptor.allow_sleep)
            interface.ActivateBody(slot->body_id);
    }
    return {};
}

PhysicsResult JoltPhysicsBackend::is_body_sleeping(
    PhysicsBodyHandle handle, bool& sleeping) const {
    const Impl::Slot* slot = impl_->lookup(handle);
    if (!impl_->system || !slot)
        return {PhysicsError::InvalidHandle, "Jolt body handle is missing or expired"};
    sleeping = slot->motion == PhysicsMotionType::Dynamic &&
        !impl_->system->GetBodyInterface().IsActive(slot->body_id);
    return {};
}

PhysicsResult JoltPhysicsBackend::step(float fixed_delta) {
    if (!impl_->system) return {PhysicsError::NotInitialized, "Jolt is not initialized"};
    if (!std::isfinite(fixed_delta) || fixed_delta <= 0.0f)
        return {PhysicsError::InvalidDescriptor, "Invalid fixed delta"};
    impl_->contacts.reset();
    const JPH::EPhysicsUpdateError update = impl_->system->Update(
        fixed_delta, 1, impl_->allocator.get(), impl_->jobs.get());
    if (update != JPH::EPhysicsUpdateError::None)
        return {PhysicsError::BackendFailure, "Jolt update capacity exceeded"};
    return {};
}

PhysicsContactSamples JoltPhysicsBackend::drain_contact_samples() {
    PhysicsContactSamples result;
    if (!impl_->system) return result;
    const std::uint32_t count = impl_->contacts.count();
    result.dropped = count > ContactCollector::capacity
        ? count - ContactCollector::capacity : 0;
    result.values.reserve(std::min(count, ContactCollector::capacity));
    std::unordered_map<std::uint32_t, PhysicsBodyHandle> handles;
    handles.reserve(impl_->slots.size());
    for (std::uint32_t index = 0; index < impl_->slots.size(); ++index) {
        const auto& slot = impl_->slots[index];
        if (slot.active)
            handles.emplace(slot.body_id.GetIndexAndSequenceNumber(),
                PhysicsBodyHandle{index, slot.generation, impl_->world_id});
    }
    for (std::uint32_t index = 0; index < std::min(count, ContactCollector::capacity); ++index) {
        const auto& raw = impl_->contacts.at(index);
        const auto a = handles.find(raw.body_a), b = handles.find(raw.body_b);
        if (a == handles.end() || b == handles.end()) continue;
        PhysicsContactSample sample;
        sample.kind = raw.removed ? PhysicsContactSampleKind::Removed
                                  : PhysicsContactSampleKind::Touch;
        sample.body_a = a->second; sample.body_b = b->second;
        sample.subshape_a = raw.subshape_a; sample.subshape_b = raw.subshape_b;
        std::copy_n(raw.point, 3, sample.contact_point);
        std::copy_n(raw.normal, 3, sample.normal);
        std::copy_n(raw.velocity, 3, sample.relative_velocity);
        sample.is_trigger = raw.trigger;
        result.values.push_back(sample);
    }
    return result;
}

PhysicsResult JoltPhysicsBackend::reset() {
    if (!impl_->system) return {PhysicsError::NotInitialized, "Jolt is not initialized"};
    impl_->clear_bodies();
    return {};
}

bool JoltPhysicsBackend::body_valid(PhysicsBodyHandle handle) const {
    return impl_->system && impl_->lookup(handle) != nullptr;
}

} // namespace sentwin::physics

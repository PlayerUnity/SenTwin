#include "PhysicsWorld.h"
#include "jolt/JoltPhysicsBackend.h"

#include <algorithm>

namespace nexus::physics {

PhysicsWorld::PhysicsWorld(PhysicsWorldScope scope,
    std::unique_ptr<IPhysicsBackend> backend)
    : scope_(std::move(scope)),
      backend_(backend ? std::move(backend) : std::make_unique<JoltPhysicsBackend>()) {}

PhysicsWorld::~PhysicsWorld() { shutdown(); }

PhysicsResult PhysicsWorld::initialize(const PhysicsSettings& settings) {
    if (status_ == PhysicsWorldStatus::Ready)
        return {PhysicsError::NoChange, "PhysicsWorld already initialized"};
    if (!scope_.valid()) return {PhysicsError::InvalidScope, "Invalid runtime physics scope"};
    PhysicsResult result = backend_->initialize(settings);
    if (result.success()) {
        status_ = PhysicsWorldStatus::Ready;
        generation_ = PhysicsGeneration{1};
        contacts_.clear();
    }
    return result;
}

PhysicsResult PhysicsWorld::shutdown() {
    if (status_ != PhysicsWorldStatus::Ready) {
        status_ = PhysicsWorldStatus::ShutDown;
        clear_indices();
        contacts_.clear();
        generation_ = {};
        return {PhysicsError::NoChange, "PhysicsWorld already stopped"};
    }
    PhysicsResult result = backend_->shutdown();
    clear_indices();
    contacts_.clear();
    generation_ = {};
    status_ = PhysicsWorldStatus::ShutDown;
    return result;
}

PhysicsWorldCreateResult PhysicsWorld::create_body(
    PhysicsBodyIdentity identity, const PhysicsBodyDescriptor& descriptor) {
    if (status_ != PhysicsWorldStatus::Ready)
        return {{PhysicsError::NotInitialized, "PhysicsWorld is not ready"}, {}};
    if (!identity.game_object_id.valid() || !identity.collider_id.valid())
        return {{PhysicsError::InvalidDescriptor, "Invalid GameObjectId or ColliderInstanceId"}, {}};
    if (by_collider_.contains(identity.collider_id))
        return {{PhysicsError::DuplicateIdentity, "ColliderInstanceId is already bound"}, {}};
    PhysicsResult validation = validate_body_descriptor(descriptor);
    if (!validation.success()) return {std::move(validation), {}};
    PhysicsBodyCreateResult created;
    try {
        created = backend_->create_body(descriptor);
    } catch (const std::exception& error) {
        return {{PhysicsError::InternalError, error.what()}, {}};
    }
    if (!created.result.success()) return {std::move(created.result), {}};
    const PhysicsBodyHandle handle = created.handle;
    try {
        by_collider_.emplace(identity.collider_id, Record{identity, handle, descriptor});
        by_handle_.emplace(handle, identity.collider_id);
        by_object_[identity.game_object_id].push_back(identity.collider_id);
    } catch (const std::exception& error) {
        by_handle_.erase(handle);
        by_collider_.erase(identity.collider_id);
        auto object_entry = by_object_.find(identity.game_object_id);
        if (object_entry != by_object_.end() && object_entry->second.empty())
            by_object_.erase(object_entry);
        backend_->destroy_body(handle);
        return {{PhysicsError::InternalError, error.what()}, {}};
    }
    return {{}, handle};
}

PhysicsResult PhysicsWorld::destroy_body(PhysicsBodyHandle handle) {
    auto found = by_handle_.find(handle);
    if (found == by_handle_.end() || !backend_->body_valid(handle))
        return {PhysicsError::InvalidHandle, "Body handle is missing or expired"};
    PhysicsResult result = backend_->destroy_body(handle);
    if (!result.success()) return result;
    contacts_.remove_body(handle);
    const ColliderInstanceId collider = found->second;
    const GameObjectId object = by_collider_.at(collider).identity.game_object_id;
    by_handle_.erase(found);
    by_collider_.erase(collider);
    auto object_entry = by_object_.find(object);
    if (object_entry != by_object_.end()) {
        auto& colliders = object_entry->second;
        std::erase(colliders, collider);
        if (colliders.empty()) by_object_.erase(object_entry);
    }
    return result;
}

PhysicsResult PhysicsWorld::set_body_pose(PhysicsBodyHandle handle, const PhysicsPose& pose) {
    if (!body_valid(handle)) return {PhysicsError::InvalidHandle, "Body handle is missing or expired"};
    return backend_->set_body_pose(handle, pose);
}
PhysicsResult PhysicsWorld::get_body_pose(PhysicsBodyHandle handle, PhysicsPose& pose) const {
    if (!body_valid(handle)) return {PhysicsError::InvalidHandle, "Body handle is missing or expired"};
    return backend_->get_body_pose(handle, pose);
}
PhysicsResult PhysicsWorld::set_velocity(PhysicsBodyHandle handle, const PhysicsVelocity& velocity) {
    if (!body_valid(handle)) return {PhysicsError::InvalidHandle, "Body handle is missing or expired"};
    return backend_->set_velocity(handle, velocity);
}
PhysicsResult PhysicsWorld::get_velocity(PhysicsBodyHandle handle, PhysicsVelocity& velocity) const {
    if (!body_valid(handle)) return {PhysicsError::InvalidHandle, "Body handle is missing or expired"};
    return backend_->get_velocity(handle, velocity);
}
PhysicsResult PhysicsWorld::apply_force(PhysicsBodyHandle handle,
    const float vector[3], PhysicsForceMode mode, bool torque, float fixed_delta) {
    if (!body_valid(handle)) return {PhysicsError::InvalidHandle, "Body handle is missing or expired"};
    return backend_->apply_force(handle, vector, mode, torque, fixed_delta);
}
PhysicsResult PhysicsWorld::set_awake(PhysicsBodyHandle handle, bool awake) {
    if (!body_valid(handle)) return {PhysicsError::InvalidHandle, "Body handle is missing or expired"};
    return backend_->set_awake(handle, awake);
}
PhysicsResult PhysicsWorld::raycast(const float origin[3], const float direction[3],
    float max_distance, PhysicsRaycastHit& hit) const {
    if (status_ != PhysicsWorldStatus::Ready)
        return {PhysicsError::NotInitialized, "PhysicsWorld is not ready"};
    auto result = backend_->raycast(origin, direction, max_distance, hit);
    if (!result.success() || !hit.hit) return result;
    const auto identity = find_identity(hit.body);
    if (!identity) { hit = {}; return {PhysicsError::InvalidHandle, "Raycast body expired"}; }
    hit.game_object_id = identity->game_object_id;
    hit.collider_id = identity->collider_id;
    return result;
}
std::optional<PhysicsBodyDescriptor> PhysicsWorld::descriptor(PhysicsBodyHandle handle) const {
    auto found = by_handle_.find(handle);
    if (found == by_handle_.end() || !body_valid(handle)) return std::nullopt;
    return by_collider_.at(found->second).descriptor;
}
PhysicsResult PhysicsWorld::add_force(PhysicsBodyHandle handle, const float force[3]) {
    if (!body_valid(handle)) return {PhysicsError::InvalidHandle, "Body handle is missing or expired"};
    return backend_->add_force(handle, force);
}
PhysicsResult PhysicsWorld::update_body_settings(PhysicsBodyHandle handle,
    const PhysicsBodyDescriptor& descriptor) {
    if (!body_valid(handle)) return {PhysicsError::InvalidHandle, "Body handle is missing or expired"};
    auto result = backend_->update_body_settings(handle, descriptor);
    if (result.success()) by_collider_.at(by_handle_.at(handle)).descriptor = descriptor;
    return result;
}
PhysicsResult PhysicsWorld::is_body_sleeping(PhysicsBodyHandle handle, bool& sleeping) const {
    if (!body_valid(handle)) return {PhysicsError::InvalidHandle, "Body handle is missing or expired"};
    return backend_->is_body_sleeping(handle, sleeping);
}
PhysicsResult PhysicsWorld::step(float fixed_delta) {
    if (status_ != PhysicsWorldStatus::Ready)
        return {PhysicsError::NotInitialized, "PhysicsWorld is not ready"};
    const auto result = backend_->step(fixed_delta);
    if (!result.success()) return result;
    auto samples = backend_->drain_contact_samples();
    contacts_.process(samples, scope_, generation_, this,
        [](void* context, PhysicsBodyHandle handle) -> std::optional<PhysicsBodyIdentity> {
            return static_cast<PhysicsWorld*>(context)->find_identity(handle);
        });
    return result;
}
PhysicsResult PhysicsWorld::reset() {
    if (status_ != PhysicsWorldStatus::Ready)
        return {PhysicsError::NotInitialized, "PhysicsWorld is not ready"};
    PhysicsResult result = backend_->reset();
    if (result.success()) { clear_indices(); contacts_.clear(); }
    return result;
}
bool PhysicsWorld::body_valid(PhysicsBodyHandle handle) const {
    return status_ == PhysicsWorldStatus::Ready && by_handle_.contains(handle) &&
        backend_->body_valid(handle);
}
std::optional<PhysicsBodyHandle> PhysicsWorld::find_body(ColliderInstanceId id) const {
    auto found = by_collider_.find(id);
    if (found == by_collider_.end() || !body_valid(found->second.handle)) return std::nullopt;
    return found->second.handle;
}
std::optional<PhysicsBodyIdentity> PhysicsWorld::find_identity(PhysicsBodyHandle handle) const {
    auto found = by_handle_.find(handle);
    if (found == by_handle_.end() || !body_valid(handle)) return std::nullopt;
    return by_collider_.at(found->second).identity;
}
std::vector<PhysicsBodyHandle> PhysicsWorld::find_bodies(const GameObjectId& id) const {
    std::vector<PhysicsBodyHandle> result;
    auto found = by_object_.find(id);
    if (found == by_object_.end()) return result;
    for (ColliderInstanceId collider : found->second)
        if (auto handle = find_body(collider)) result.push_back(*handle);
    return result;
}
void PhysicsWorld::clear_indices() noexcept {
    by_object_.clear();
    by_handle_.clear();
    by_collider_.clear();
}

} // namespace nexus::physics

#pragma once

#include "IPhysicsBackend.h"
#include "PhysicsContactTracker.h"

#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace sentwin::physics {

struct PhysicsWorldCreateResult {
    PhysicsResult result;
    PhysicsBodyHandle handle;
};

class PhysicsWorld final {
public:
    explicit PhysicsWorld(PhysicsWorldScope scope,
        std::unique_ptr<IPhysicsBackend> backend = {});
    ~PhysicsWorld();
    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    PhysicsResult initialize(const PhysicsSettings& settings = {});
    PhysicsResult shutdown();
    PhysicsWorldCreateResult create_body(
        PhysicsBodyIdentity identity, const PhysicsBodyDescriptor& descriptor);
    PhysicsResult destroy_body(PhysicsBodyHandle handle);
    PhysicsResult set_body_pose(PhysicsBodyHandle handle, const PhysicsPose& pose);
    PhysicsResult get_body_pose(PhysicsBodyHandle handle, PhysicsPose& pose) const;
    PhysicsResult set_velocity(PhysicsBodyHandle handle, const PhysicsVelocity& velocity);
    PhysicsResult get_velocity(PhysicsBodyHandle handle, PhysicsVelocity& velocity) const;
    PhysicsResult apply_force(PhysicsBodyHandle handle, const float vector[3],
        PhysicsForceMode mode, bool torque, float fixed_delta);
    PhysicsResult set_awake(PhysicsBodyHandle handle, bool awake);
    PhysicsResult raycast(const float origin[3], const float direction[3],
        float max_distance, LayerMask layer_mask,
        QueryTriggerInteraction trigger_interaction, PhysicsRaycastHit& hit,
        bool record_diagnostic = true) const;
    [[nodiscard]] PhysicsDebugSnapshot debug_snapshot(std::size_t max_bodies) const;
    [[nodiscard]] PhysicsDebugCounters debug_counters() const;
    std::optional<PhysicsBodyDescriptor> descriptor(PhysicsBodyHandle handle) const;
    PhysicsResult add_force(PhysicsBodyHandle handle, const float force[3]);
    PhysicsResult update_body_settings(PhysicsBodyHandle handle,
        const PhysicsBodyDescriptor& descriptor);
    PhysicsResult is_body_sleeping(PhysicsBodyHandle handle, bool& sleeping) const;
    PhysicsResult step(float fixed_delta);
    void bind_generation(PhysicsGeneration generation) noexcept { generation_ = generation; }
    std::vector<PhysicsContactEvent> take_contact_events() {
        return contacts_.take_events();
    }
    std::size_t active_contact_pairs() const noexcept { return contacts_.active_pairs(); }
    std::uint64_t dropped_contact_samples() const noexcept {
        return contacts_.dropped_samples();
    }
    PhysicsResult reset();
    [[nodiscard]] bool body_valid(PhysicsBodyHandle handle) const;
    [[nodiscard]] std::optional<PhysicsBodyHandle> find_body(
        ColliderInstanceId collider_id) const;
    [[nodiscard]] std::optional<PhysicsBodyIdentity> find_identity(
        PhysicsBodyHandle handle) const;
    [[nodiscard]] std::vector<PhysicsBodyHandle> find_bodies(
        const GameObjectId& game_object_id) const;
    [[nodiscard]] PhysicsWorldStatus status() const noexcept { return status_; }
    [[nodiscard]] const PhysicsWorldScope& scope() const noexcept { return scope_; }
    [[nodiscard]] std::size_t body_count() const noexcept { return by_collider_.size(); }

private:
    struct ColliderIdHash {
        std::size_t operator()(ColliderInstanceId id) const noexcept {
            return std::hash<std::uint64_t>{}(id.value);
        }
    };
    struct HandleHash {
        std::size_t operator()(PhysicsBodyHandle handle) const noexcept {
            std::size_t hash = std::hash<std::uint64_t>{}(handle.world_id);
            hash ^= std::hash<std::uint32_t>{}(handle.index) + 0x9e3779b9 + (hash << 6) + (hash >> 2);
            hash ^= std::hash<std::uint32_t>{}(handle.generation) + 0x9e3779b9 + (hash << 6) + (hash >> 2);
            return hash;
        }
    };
    struct Record {
        PhysicsBodyIdentity identity;
        PhysicsBodyHandle handle;
        PhysicsBodyDescriptor descriptor;
    };
    void clear_indices() noexcept;
    PhysicsWorldScope scope_;
    std::unique_ptr<IPhysicsBackend> backend_;
    PhysicsWorldStatus status_ = PhysicsWorldStatus::Uninitialized;
    std::unordered_map<ColliderInstanceId, Record, ColliderIdHash> by_collider_;
    std::unordered_map<PhysicsBodyHandle, ColliderInstanceId, HandleHash> by_handle_;
    std::unordered_map<GameObjectId, std::vector<ColliderInstanceId>> by_object_;
    PhysicsGeneration generation_;
    bool queries_hit_triggers_ = true;
    PhysicsContactTracker contacts_;
    mutable std::optional<PhysicsDebugRay> last_debug_raycast_;
};

} // namespace sentwin::physics

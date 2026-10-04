#pragma once

#include "PhysicsRuntimeSession.h"

#include <unordered_map>
#include <unordered_set>
#include <vector>

class Scene;

namespace nexus::physics {

// Play-session-only Scene adapter. It stores stable IDs and backend handles,
// never Scene, GameObject, Component, Jolt, or Renderer pointers.
class PhysicsSceneBridge final {
public:
    PhysicsResult reconcile(Scene& scene, PhysicsRuntimeSession& session);
    PhysicsResult write_back_dynamic(Scene& scene, PhysicsRuntimeSession& session);
    void restore_authoritative_render_pose(Scene& scene);
    void apply_render_interpolation(Scene& scene, float alpha);
    void clear() noexcept;
    [[nodiscard]] std::size_t body_count() const noexcept { return bodies_.size(); }
    [[nodiscard]] std::size_t last_active_dynamic_count() const noexcept {
        return last_active_dynamic_count_;
    }
    [[nodiscard]] std::size_t last_transform_writeback_count() const noexcept {
        return last_transform_writeback_count_;
    }
    [[nodiscard]] std::uint64_t created_body_count() const noexcept { return created_body_count_; }
    [[nodiscard]] std::uint64_t retired_body_count() const noexcept { return retired_body_count_; }

private:
    struct Binding {
        PhysicsBodyHandle handle;
        PhysicsBodyDescriptor descriptor;
        std::uint64_t world_generation = 0;
        PhysicsPose previous_fixed_pose;
        PhysicsPose current_fixed_pose;
        bool render_interpolated = false;
    };
    void warn_once(const GameObjectId& id, const char* diagnostic);
    std::unordered_map<GameObjectId, Binding> bodies_;
    std::unordered_set<GameObjectId> warned_;
    std::vector<GameObjectId> writeback_order_;
    std::size_t last_active_dynamic_count_ = 0;
    std::size_t last_transform_writeback_count_ = 0;
    std::uint64_t created_body_count_ = 0;
    std::uint64_t retired_body_count_ = 0;
    std::uint64_t next_collider_id_ = 1;
};

} // namespace nexus::physics

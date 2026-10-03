#pragma once

#include "PhysicsRuntimeSession.h"

#include <unordered_map>
#include <unordered_set>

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
    std::uint64_t next_collider_id_ = 1;
};

} // namespace nexus::physics

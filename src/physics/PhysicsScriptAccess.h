#pragma once

#include "PhysicsScriptApi.h"

class Scene;

namespace sentwin::physics {
class PhysicsRuntimeSession;

// Installed only for the duration of a RuntimeBehavior callback phase. It is
// never captured by a job or stored in a managed handle.
class PhysicsScriptAccess final : public IRuntimePhysics {
public:
    PhysicsScriptAccess(Scene& scene, PhysicsRuntimeSession& session)
        : scene_(scene), session_(session) {}
    const PhysicsWorldScope& scope() const noexcept override;
    PhysicsGeneration generation() const noexcept override;
    bool object_exists(const GameObjectId&) const override;
    bool collider_exists(const GameObjectId&, ColliderInstanceId) const override;
    PhysicsResult read_rigidbody(const GameObjectId&,
        PhysicsRigidbodyState&) const override;
    PhysicsResult submit(const PhysicsScriptCommand&) override;
    PhysicsResult raycast(const float origin[3], const float direction[3],
        float max_distance, LayerMask, QueryTriggerInteraction,
        PhysicsRaycastHit&) const override;
private:
    Scene& scene_;
    PhysicsRuntimeSession& session_;
};
} // namespace sentwin::physics

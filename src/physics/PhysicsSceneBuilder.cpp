#include "PhysicsSceneBuilder.h"

#include <unordered_set>

namespace sentwin::physics {

PhysicsSceneBuildPlan PhysicsSceneBuilder::prepare(
    std::span<const PhysicsSceneBodySnapshot> snapshots) {
    PhysicsSceneBuildPlan plan;
    std::unordered_set<std::uint64_t> collider_ids;
    for (const auto& snapshot : snapshots) {
        if (!snapshot.identity.game_object_id.valid() ||
            !snapshot.identity.collider_id.valid()) {
            plan.result = {PhysicsError::InvalidDescriptor,
                "Invalid GameObjectId or ColliderInstanceId"};
            return plan;
        }
        if (!collider_ids.insert(snapshot.identity.collider_id.value).second) {
            plan.result = {PhysicsError::DuplicateIdentity,
                "Duplicate ColliderInstanceId in physics build plan"};
            return plan;
        }
        plan.result = validate_body_descriptor(snapshot.body);
        if (!plan.result.success()) return plan;
    }
    plan.bodies.assign(snapshots.begin(), snapshots.end());
    return plan;
}

} // namespace sentwin::physics

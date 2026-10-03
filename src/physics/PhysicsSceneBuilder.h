#pragma once

#include "PhysicsWorld.h"

#include <span>
#include <vector>

namespace nexus::physics {

// Future Scene adapter boundary: callers provide resolved value snapshots,
// never a Scene or Component address. This stage prepares data only.
struct PhysicsSceneBodySnapshot {
    PhysicsBodyIdentity identity;
    PhysicsBodyDescriptor body;
};

struct PhysicsSceneBuildPlan {
    PhysicsResult result;
    std::vector<PhysicsSceneBodySnapshot> bodies;
};

class PhysicsSceneBuilder final {
public:
    static PhysicsSceneBuildPlan prepare(
        std::span<const PhysicsSceneBodySnapshot> snapshots);
};

} // namespace nexus::physics

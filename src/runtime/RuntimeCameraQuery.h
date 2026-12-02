#pragma once
#include "RuntimeIdentity.h"
#include "../math/CoordinateQuery.h"
#include "../scene/GameObjectId.h"

namespace sentwin::runtime {
struct CameraQueryScope {
    std::string project_uuid;
    SceneIdentity scene;
    PlaySessionGeneration play;
    RuntimeEpoch epoch;
    bool operator==(const CameraQueryScope&) const = default;
};
struct RuntimeCameraIdentity {
    GameObjectId object;
    std::uint64_t scene_lifetime = 0;
    std::uint64_t play = 0, epoch = 0;
};
// Synchronous value snapshot; never a retained component/Scene/RT pointer.
struct RuntimeCameraFrame {
    RuntimeCameraIdentity identity;
    math::PreparedCameraProjection projection;
    glm::vec2 extent{};
};
class IRuntimeCameraQuery {
public:
    virtual ~IRuntimeCameraQuery() = default;
    virtual math::QueryResult<RuntimeCameraFrame> read(const CameraQueryScope&,
        const RuntimeCameraIdentity* expected = nullptr) const = 0;
};
}

#pragma once

#include "GameObjectId.h"
#include "LocalLightData.h"
#include <cstdint>

namespace sentwin::scene {

// Published values only. No component/Scene/resource address may escape here.
// Scope and pose generation are carried by the containing SceneRenderData.
enum class LocalLightKind : std::uint32_t { Point = 0, Spot = 1 };

struct LocalLightRenderData {
    GameObjectId game_object_id;
    bool active = true;
    PointLightData light;
    glm::mat4 world_transform{1.0f};
    LocalLightKind kind = LocalLightKind::Point;
    // FULL angles in degrees; half-angle cosines belong to the shared builder.
    glm::vec2 spot_angles{20.0f, 30.0f};
    std::uint64_t component_identity = 0;
};

inline bool local_light_key_less(const LocalLightRenderData& a, const LocalLightRenderData& b) {
    return a.game_object_id != b.game_object_id ? a.game_object_id < b.game_object_id : a.kind < b.kind;
}

inline bool valid_local_light(const LocalLightRenderData& value) noexcept {
    if (value.kind == LocalLightKind::Point) return valid_local_light(value.light);
    if (value.kind != LocalLightKind::Spot) return false;
    return valid_local_light(SpotLightData{value.light.color, value.light.intensity, value.light.range,
        value.spot_angles.x, value.spot_angles.y, value.light.shadow});
}

} // namespace sentwin::scene

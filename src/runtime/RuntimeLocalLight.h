#pragma once
#include "../scene/ComponentProperty.h"
#include "../scene/LocalLightData.h"
#include "../scene/GameObjectId.h"
#include "../scene/Component.h"
#include <optional>

namespace sentwin::runtime {
// Value identities, never Component pointers. Scene scope is the same unique
// render extraction scope used by the existing camera-query bridge.
struct RuntimeLocalLightIdentity {
    GameObjectId object;
    ComponentType type = ComponentType::Unknown;
    std::uint64_t scene_scope = 0, play = 0, epoch = 0, component = 0;
    bool operator==(const RuntimeLocalLightIdentity&) const = default;
};
struct RuntimeLocalLightState {
    RuntimeLocalLightIdentity identity;
    scene::SpotLightData data; // Common RGB/intensity/range, angles unused for Point.
};
bool local_light_property(ComponentType type, scene::ComponentPropertyId property) noexcept;
// Applies a candidate to a value copy using the ORIGINAL component validator.
// Also used to overlay the existing pending mutation queue (read-your-writes).
bool preview_local_light_property(RuntimeLocalLightState&, scene::ComponentPropertyId,
    const scene::ComponentPropertyValue&);
}

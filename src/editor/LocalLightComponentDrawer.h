#pragma once

#include "InspectorPropertyEdit.h"
#include "../scene/LocalLightData.h"
#include <vector>

namespace sentwin::editor {
// Value-only controls. No Scene, component pointer, transaction or renderer ownership.
std::vector<InspectorPropertyEdit> draw_point_light_component_fields(
    const InspectorPropertyTarget&, sentwin::scene::PointLightData);
std::vector<InspectorPropertyEdit> draw_spot_light_component_fields(
    const InspectorPropertyTarget&, sentwin::scene::SpotLightData);
} // namespace sentwin::editor

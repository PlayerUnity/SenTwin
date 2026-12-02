#pragma once
#include "EditorInspectorModel.h"
#include "InspectorPropertyEdit.h"
#include <array>

namespace sentwin::editor {
std::array<InspectorPropertyEdit, 8> draw_directional_light_component_fields(
    const InspectorPropertyTarget& target, DirectionalLightDrawerData data);
}

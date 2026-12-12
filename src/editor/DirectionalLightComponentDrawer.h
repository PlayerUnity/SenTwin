#pragma once
#include "EditorInspectorModel.h"
#include "InspectorPropertyEdit.h"
#include <vector>

namespace sentwin::editor {
std::vector<InspectorPropertyEdit> draw_directional_light_component_fields(
    const InspectorPropertyTarget& target, DirectionalLightDrawerData data);
}

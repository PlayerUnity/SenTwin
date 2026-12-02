#pragma once
#include "EditorInspectorModel.h"
#include "InspectorPropertyEdit.h"
#include <array>

namespace sentwin::editor {
// No Scene, Component pointer, edit session, command stack or host callback.
std::array<InspectorPropertyEdit, 3> draw_camera_component_fields(
    const InspectorPropertyTarget& target, CameraDrawerData data);
}

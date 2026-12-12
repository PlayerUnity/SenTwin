#include "CameraComponentDrawer.h"
#include "EditorI18n.h"
#include "EditorTheme.h"
#include <imgui.h>

namespace sentwin::editor {
std::array<InspectorPropertyEdit, 3> draw_camera_component_fields(
    const InspectorPropertyTarget& target, CameraDrawerData data) {
    using sentwin::scene::ComponentPropertyId;
    const EditorTheme::InspectorRows rows;
    std::array<InspectorPropertyEdit, 3> edits;
    const bool fov = ImGui::DragFloat(rows.field(i18n::text("FOV")).c_str(), &data.field_of_view_degrees, 0.1f, 1.0f, 179.0f);
    edits[0] = capture_inspector_property_item(target, ComponentPropertyId::CameraFieldOfViewDegrees, data.field_of_view_degrees, fov);
    const bool near = ImGui::DragFloat(rows.field(i18n::text("Near")).c_str(), &data.near_plane, 0.01f, 0.001f, 10.0f);
    edits[1] = capture_inspector_property_item(target, ComponentPropertyId::CameraNearPlane, data.near_plane, near);
    const bool far = ImGui::DragFloat(rows.field(i18n::text("Far")).c_str(), &data.far_plane, 10.0f, 10.0f, 1000000.0f);
    edits[2] = capture_inspector_property_item(target, ComponentPropertyId::CameraFarPlane, data.far_plane, far);
    return edits;
}
}

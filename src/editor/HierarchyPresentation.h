#pragma once
#include <imgui.h>
#include <string_view>

namespace sentwin::editor {
enum class HierarchyRowKind { Object, ModelInstance, SourceNode, Camera, Light, UI, Scene };
enum class HierarchyRowState { None, Loading, Missing, Failed, Cancelled, Unassigned };
struct HierarchyRowView {
    const char* label = "GameObject";
    int depth = 0;
    HierarchyRowKind kind = HierarchyRowKind::Object;
    HierarchyRowState state = HierarchyRowState::None;
    bool has_children = false;
    bool open = false;
    bool selected = false;
    bool active = true;
    std::string_view icon_image;
};
struct HierarchyRowResult {
    bool open = false, arrow_clicked = false, name_clicked = false, double_clicked = false;
    ImVec2 min, max;
};
struct HierarchyRowGeometry { float stride, height, arrow_x, icon_x, label_x; };
HierarchyRowGeometry hierarchy_row_geometry(int depth);
bool hierarchy_row_mutable(HierarchyRowKind kind);
const char* hierarchy_state_label(HierarchyRowState state);
float hierarchy_row_stride();
// Leaves a single stable ImGui item for the existing drag/drop and context menu.
// Status text and icons are non-interactive draw commands, never extra items.
HierarchyRowResult draw_hierarchy_row(const HierarchyRowView& view);
}

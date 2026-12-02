#pragma once

#include <imgui.h>
#include "AssetGridLayout.h"

#include <algorithm>
#include <string>

namespace EditorTheme {

enum class ColorToken {
    Accent, Background, Surface, Raised, Hover, Text, TextMuted,
    Border, Selection, Warning, WarningBackground, Error, Info,
    Folder, Scene, Model, Material, Texture,
    // Semantic surfaces, independent of docking position or runtime rendering.
    Toolbar, TabBar, Control, ControlActive, Popup, RowAlternate, Count
};

struct Metrics {
    float dpi_scale = 1.0f;
    float menu_toolbar_height = 24.0f;
    float status_bar_height = 24.0f;
    float control_height = 22.0f;
    float icon_size = 18.0f;
    float scene_tool_size = 22.0f;
    float scene_tool_gap = 2.0f;
    float scene_overlay_rounding = 4.0f;
    float ui_resize_handle_radius = 4.0f;
    float ui_alignment_tolerance = 6.0f;
    float warning_height = 72.0f;
    float search_width = 220.0f;
    float hierarchy_indent = 14.0f;
    float hierarchy_row_height = 24.0f;
    float hierarchy_icon_size = 14.0f;
    float hierarchy_padding = 6.0f;
    float picker_width = 360.0f, picker_height = 440.0f;
    float asset_grid_padding = 5.0f;
    float asset_grid_column_spacing = 10.0f;
    float asset_grid_row_spacing = 10.0f;
    float asset_grid_name_height = 28.0f;
    float project_splitter_width = 5.0f, project_footer_height = 24.0f;
};

float sanitize_dpi_scale(float scale);
struct ProjectStyle {
    float tree_width, tree_indent, thumbnail_size, cell_gap, row_gap;
    float outline_width, outline_inset, rounding;
    ImVec2 grid_padding, tree_frame_padding, tree_item_spacing;
    ImVec4 background, hover, hover_tint, selection, accent, text, placeholder;
};
ProjectStyle project_style();
struct ProjectIconStyle {
    ImVec4 folder_back, folder_front, folder_highlight, file_surface;
};
ProjectIconStyle project_icon_style();
AssetGridLayout project_grid_layout(float available_width, std::size_t item_count, float text_height,
    float thumbnail_size = 64.0f);
void apply(float dpi_scale = 1.0f);
void apply_infernux_style(); // Compatibility entry point for older call sites.
const Metrics& metrics();
float px(float logical_pixels);
AssetGridLayoutInput asset_grid_layout_input(float available_width, std::size_t item_count,
    float logical_thumbnail_size = 64.0f);
ImVec2 size(float width, float height);
ImVec4 color(ColorToken token);
// Component sections are structural headers, not selected object rows.
bool section_header(const char* label, ImGuiTreeNodeFlags flags = 0);
void draw_missing_asset_warning(const char* asset_type, const std::string& uuid,
    const char* fallback);
const char* asset_icon(const char* extension, bool directory);

} // namespace EditorTheme

#pragma once

#include <imgui.h>

#include <algorithm>

namespace EditorTheme {

enum class ColorToken {
    Accent, Background, Surface, Raised, Hover, Text, TextMuted,
    Border, Selection, Warning, WarningBackground, Error, Info,
    Folder, Scene, Model, Material, Texture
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
    float warning_height = 72.0f;
    float search_width = 220.0f;
};

float sanitize_dpi_scale(float scale);
void apply(float dpi_scale = 1.0f);
void apply_infernux_style(); // Compatibility entry point for older call sites.
const Metrics& metrics();
float px(float logical_pixels);
ImVec2 size(float width, float height);
ImVec4 color(ColorToken token);
const char* asset_icon(const char* extension, bool directory);

} // namespace EditorTheme

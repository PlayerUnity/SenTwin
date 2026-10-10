#include "EditorTheme.h"

#include <array>
#include <cmath>
#include <cstring>

namespace {
EditorTheme::Metrics current_metrics;

ImVec4 mix(const ImVec4& a, const ImVec4& b, float amount) {
    return {a.x + (b.x - a.x) * amount, a.y + (b.y - a.y) * amount,
            a.z + (b.z - a.z) * amount, a.w + (b.w - a.w) * amount};
}
}

float EditorTheme::sanitize_dpi_scale(float scale) {
    if (!std::isfinite(scale)) return 1.0f;
    return std::clamp(scale, 1.0f, 2.0f);
}

EditorTheme::ProjectStyle EditorTheme::project_style() {
    return {px(200), px(14), px(64), px(10), px(18), px(2), px(2), px(3),
        size(12,8), size(2,3), size(0,2),
        color(ColorToken::Surface), {0.165f,0.165f,0.165f,0.90f},
        {0.165f,0.165f,0.165f,0.22f}, {0.922f,0.341f,0.341f,0.22f},
        {0.922f,0.341f,0.341f,1}, {0.84f,0.84f,0.84f,1}, {0.62f,0.63f,0.66f,1}};
}

AssetGridLayout EditorTheme::project_grid_layout(float available_width, std::size_t item_count, float text_height) {
    const auto style = project_style();
    const double width = std::isfinite(available_width) ? std::max(0.f, available_width) : 0;
    const auto columns = std::max(1.0, std::floor(width / (style.thumbnail_size + style.cell_gap)));
    const double column_width = std::max<double>(style.thumbnail_size, width / columns);
    return AssetGridLayout::calculate({width, item_count, style.thumbnail_size, 0, 0,
        column_width - style.thumbnail_size, style.row_gap,
        std::isfinite(text_height) ? std::max(text_height, px(14)) : px(14)});
}

ImVec4 EditorTheme::color(ColorToken token) {
    switch (token) {
    case ColorToken::Accent: return {0.22f, 0.48f, 0.82f, 1.0f};
    case ColorToken::Background: return {0.090f, 0.094f, 0.105f, 1.0f};
    case ColorToken::Surface: return {0.120f, 0.125f, 0.138f, 1.0f};
    case ColorToken::Raised: return {0.150f, 0.156f, 0.172f, 1.0f};
    case ColorToken::Hover: return {0.185f, 0.194f, 0.215f, 1.0f};
    case ColorToken::Text: return {0.84f, 0.86f, 0.89f, 1.0f};
    case ColorToken::TextMuted: return {0.48f, 0.51f, 0.56f, 1.0f};
    case ColorToken::Border: return {0.205f, 0.215f, 0.235f, 1.0f};
    case ColorToken::Selection: return {0.20f, 0.42f, 0.68f, 0.72f};
    case ColorToken::Warning: return {1.0f, 0.68f, 0.22f, 1.0f};
    case ColorToken::WarningBackground: return {0.34f, 0.16f, 0.04f, 0.72f};
    case ColorToken::Error: return {1.0f, 0.35f, 0.35f, 1.0f};
    case ColorToken::Info: return {0.70f, 0.86f, 1.0f, 1.0f};
    case ColorToken::Folder: return {0.88f, 0.70f, 0.30f, 1.0f};
    case ColorToken::Scene: return {0.45f, 0.78f, 0.95f, 1.0f};
    case ColorToken::Model: return {0.56f, 0.82f, 0.58f, 1.0f};
    case ColorToken::Material: return {0.78f, 0.58f, 0.92f, 1.0f};
    case ColorToken::Texture: return {0.94f, 0.56f, 0.42f, 1.0f};
    }
    return {1, 1, 1, 1};
}

void EditorTheme::apply(float dpi_scale) {
    current_metrics.dpi_scale = sanitize_dpi_scale(dpi_scale);
    const float scale = current_metrics.dpi_scale;
    current_metrics.menu_toolbar_height = 24.0f * scale;
    current_metrics.status_bar_height = 24.0f * scale;
    current_metrics.control_height = 22.0f * scale;
    current_metrics.icon_size = 16.0f * scale;
    current_metrics.scene_tool_size = 20.0f * scale;
    current_metrics.scene_tool_gap = 2.0f * scale;
    current_metrics.scene_overlay_rounding = 4.0f * scale;
    current_metrics.ui_resize_handle_radius = 4.0f * scale;
    current_metrics.ui_alignment_tolerance = 6.0f * scale;
    current_metrics.warning_height = 72.0f * scale;
    current_metrics.search_width = 220.0f * scale;
    current_metrics.asset_grid_padding = 5.0f * scale;
    current_metrics.asset_grid_column_spacing = 10.0f * scale;
    current_metrics.asset_grid_row_spacing = 10.0f * scale;
    current_metrics.asset_grid_name_height = 28.0f * scale;

    ImGuiStyle& style = ImGui::GetStyle();
    style = ImGuiStyle{};
    style.WindowPadding = {5 * scale, 5 * scale};
    style.FramePadding = {4 * scale, 2 * scale};
    style.CellPadding = {4 * scale, 2 * scale};
    style.ItemSpacing = {5 * scale, 3 * scale};
    style.ItemInnerSpacing = {4 * scale, 3 * scale};
    style.IndentSpacing = 13 * scale;
    style.ScrollbarSize = 10 * scale;
    style.GrabMinSize = 8 * scale;
    style.FrameRounding = 2 * scale;
    style.PopupRounding = 2 * scale;
    style.ScrollbarRounding = 2 * scale;
    style.GrabRounding = 2 * scale;
    style.TabRounding = 0.0f;
    style.TabBorderSize = 0.0f;
    style.DockingSeparatorSize = 1.0f * scale;
    style.WindowBorderSize = 1.0f;
    style.PopupBorderSize = 1.0f;

    const ImVec4 accent = color(ColorToken::Accent);
    const ImVec4 background = color(ColorToken::Background);
    const ImVec4 surface = color(ColorToken::Surface);
    const ImVec4 raised = color(ColorToken::Raised);
    const ImVec4 hover = color(ColorToken::Hover);
    const ImVec4 text = color(ColorToken::Text);
    const ImVec4 border = color(ColorToken::Border);
    const ImVec4 transparent{0, 0, 0, 0};
    ImVec4* colors = style.Colors;
    colors[ImGuiCol_Text] = text;
    colors[ImGuiCol_TextDisabled] = color(ColorToken::TextMuted);
    colors[ImGuiCol_WindowBg] = background;
    colors[ImGuiCol_ChildBg] = surface;
    colors[ImGuiCol_PopupBg] = {raised.x, raised.y, raised.z, 0.98f};
    colors[ImGuiCol_Border] = border;
    colors[ImGuiCol_BorderShadow] = transparent;
    colors[ImGuiCol_FrameBg] = surface;
    colors[ImGuiCol_FrameBgHovered] = hover;
    colors[ImGuiCol_FrameBgActive] = mix(surface, accent, 0.32f);
    colors[ImGuiCol_TitleBg] = background;
    colors[ImGuiCol_TitleBgActive] = raised;
    colors[ImGuiCol_TitleBgCollapsed] = background;
    colors[ImGuiCol_MenuBarBg] = background;
    colors[ImGuiCol_ScrollbarBg] = transparent;
    colors[ImGuiCol_ScrollbarGrab] = mix(surface, text, 0.14f);
    colors[ImGuiCol_ScrollbarGrabHovered] = mix(surface, text, 0.26f);
    colors[ImGuiCol_ScrollbarGrabActive] = accent;
    colors[ImGuiCol_CheckMark] = accent;
    colors[ImGuiCol_SliderGrab] = mix(surface, accent, 0.75f);
    colors[ImGuiCol_SliderGrabActive] = accent;
    colors[ImGuiCol_Button] = surface;
    colors[ImGuiCol_ButtonHovered] = hover;
    colors[ImGuiCol_ButtonActive] = mix(surface, accent, 0.45f);
    colors[ImGuiCol_Header] = color(ColorToken::Selection);
    colors[ImGuiCol_HeaderHovered] = mix(hover, accent, 0.28f);
    colors[ImGuiCol_HeaderActive] = mix(hover, accent, 0.42f);
    colors[ImGuiCol_Separator] = border;
    colors[ImGuiCol_SeparatorHovered] = accent;
    colors[ImGuiCol_SeparatorActive] = accent;
    colors[ImGuiCol_Tab] = background;
    colors[ImGuiCol_TabHovered] = hover;
    colors[ImGuiCol_TabSelected] = raised;
    colors[ImGuiCol_TabSelectedOverline] = accent;
    colors[ImGuiCol_TabDimmed] = background;
    colors[ImGuiCol_TabDimmedSelected] = surface;
    colors[ImGuiCol_DockingPreview] = {accent.x, accent.y, accent.z, 0.25f};
    colors[ImGuiCol_DockingEmptyBg] = background;
    colors[ImGuiCol_NavHighlight] = accent;
    colors[ImGuiCol_DragDropTarget] = accent;
    colors[ImGuiCol_ModalWindowDimBg] = {0, 0, 0, 0.62f};
}

void EditorTheme::apply_infernux_style() { apply(1.0f); }
const EditorTheme::Metrics& EditorTheme::metrics() { return current_metrics; }
float EditorTheme::px(float logical_pixels) { return logical_pixels * current_metrics.dpi_scale; }

AssetGridLayoutInput EditorTheme::asset_grid_layout_input(
    float available_width, std::size_t item_count, float logical_thumbnail_size) {
    return {available_width, item_count, px(logical_thumbnail_size),
        current_metrics.asset_grid_padding, current_metrics.asset_grid_padding,
        current_metrics.asset_grid_column_spacing, current_metrics.asset_grid_row_spacing,
        current_metrics.asset_grid_name_height};
}
ImVec2 EditorTheme::size(float width, float height) { return {px(width), px(height)}; }

const char* EditorTheme::asset_icon(const char* extension, bool directory) {
    if (directory) return "[D]";
    if (!extension) return "[F]";
    if (std::strcmp(extension, ".scene") == 0 ||
        std::strcmp(extension, ".nscene") == 0) return "[S]";
    if (std::strcmp(extension, ".mat") == 0 ||
        std::strcmp(extension, ".nmat") == 0) return "[MAT]";
    if (std::strcmp(extension, ".prefab") == 0 ||
        std::strcmp(extension, ".nprefab") == 0) return "[P]";
    if (std::strcmp(extension, ".input") == 0 ||
        std::strcmp(extension, ".ninput") == 0) return "[I]";
    if (std::strcmp(extension, ".fbx") == 0 || std::strcmp(extension, ".obj") == 0 ||
        std::strcmp(extension, ".gltf") == 0 || std::strcmp(extension, ".glb") == 0) return "[M]";
    if (std::strcmp(extension, ".texture") == 0 || std::strcmp(extension, ".png") == 0 ||
        std::strcmp(extension, ".jpg") == 0 || std::strcmp(extension, ".jpeg") == 0 ||
        std::strcmp(extension, ".tga") == 0) return "[T]";
    return "[F]";
}

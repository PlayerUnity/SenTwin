#include "EditorTheme.h"
#include "../math/ColorSpace.h"

#include <array>
#include <cmath>
#include <cstring>

namespace {
EditorTheme::Metrics current_metrics;

ImVec4 mix(const ImVec4& a, const ImVec4& b, float amount) {
    return {a.x + (b.x - a.x) * amount, a.y + (b.y - a.y) * amount,
            a.z + (b.z - a.z) * amount, a.w + (b.w - a.w) * amount};
}

// The existing Vulkan ImGui pass targets the sRGB swapchain. Theme hex values
// are designer-facing sRGB; decode once, not per control or per frame.
ImVec4 srgb(unsigned rgb, float alpha = 1.0f) {
    const auto linear = [](unsigned byte) {
        const float value = static_cast<float>(byte) / 255.0f;
        return sentwin::math::srgb_to_linear(value);
    };
    return {linear((rgb >> 16) & 255), linear((rgb >> 8) & 255), linear(rgb & 255), alpha};
}
}

float EditorTheme::sanitize_dpi_scale(float scale) {
    if (!std::isfinite(scale)) return 1.0f;
    return std::clamp(scale, 1.0f, 2.0f);
}

EditorTheme::ProjectStyle EditorTheme::project_style() {
    auto hover_tint = color(ColorToken::Hover);
    hover_tint.w = 0.22f;
    return {px(200), px(14), px(64), px(10), px(18), px(2), px(2), px(3),
        size(12,8), size(2,3), size(0,2),
        color(ColorToken::Surface), color(ColorToken::Hover),
        hover_tint,
        color(ColorToken::Selection), color(ColorToken::Accent),
        color(ColorToken::Text), color(ColorToken::TextMuted)};
}

EditorTheme::ProjectIconStyle EditorTheme::project_icon_style() {
    return {{0.83f,0.55f,0.16f,1}, {1.0f,0.77f,0.30f,1},
        {1.0f,0.90f,0.59f,1}, color(ColorToken::Raised)};
}

AssetGridLayout EditorTheme::project_grid_layout(float available_width, std::size_t item_count, float text_height,float thumbnail_size) {
    auto style = project_style();
    style.thumbnail_size=px(std::clamp(std::isfinite(thumbnail_size)?thumbnail_size:64.f,16.f,128.f));
    const double width = std::isfinite(available_width) ? std::max(0.f, available_width) : 0;
    if(thumbnail_size<=24.f) {
        auto list=AssetGridLayout::calculate({width,item_count,style.thumbnail_size,0,0,
            std::max(0.0,width-style.thumbnail_size),px(4),px(2)});
        list.cell_width=std::max(width,double(style.thumbnail_size));
        list.column_stride=list.cell_width; list.columns=1; list.rows=item_count;
        list.total_content_height=item_count?list.cell_height+double(item_count-1)*list.row_stride:0;
        return list;
    }
    const auto columns = std::max(1.0, std::floor(width / (style.thumbnail_size + style.cell_gap)));
    const double column_width = std::max<double>(style.thumbnail_size, width / columns);
    return AssetGridLayout::calculate({width, item_count, style.thumbnail_size, 0, 0,
        column_width - style.thumbnail_size, style.row_gap,
        std::isfinite(text_height) ? std::max(text_height, px(14)) : px(14)});
}

ImVec4 EditorTheme::color(ColorToken token) {
    static const std::array<ImVec4, static_cast<size_t>(ColorToken::Count)> palette{{
        srgb(0x3a79bb), // Accent: focus, checkmarks, docking target.
        srgb(0x202020), // Application base and dock separators.
        srgb(0x383838), // Panel content, including nested child regions.
        srgb(0x454545), // Section headers and raised surfaces.
        srgb(0x505050), // Neutral hover, not a second selection color.
        srgb(0xd2d2d2), srgb(0x999999),
        srgb(0x242424), srgb(0x2d5b87),
        srgb(0xf1b957), srgb(0x583817, 0.9f),
        srgb(0xf07878), srgb(0xa8c9e8),
        srgb(0xe0b34d), srgb(0x79bddf), srgb(0x8ac98f),
        srgb(0xc397dc), srgb(0xe69c7b),
        srgb(0x414141), // Toolbar/menu/status strip.
        srgb(0x2b2b2b), // Tab strip: selected tab joins its panel surface.
        srgb(0x2a2a2a), // Recessed editable fields and normal buttons.
        srgb(0x5b5b5b), // Pressed neutral control.
        srgb(0x424242), // Menus, tooltips, floating panels.
        srgb(0x3c3c3c)  // Subtle alternating content row.
    }};
    const auto index = static_cast<size_t>(token);
    return index < palette.size() ? palette[index] : ImVec4{1,1,1,1};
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
    style.FrameRounding = 1 * scale;
    style.PopupRounding = 2 * scale;
    style.ScrollbarRounding = 2 * scale;
    style.GrabRounding = 2 * scale;
    style.TabRounding = 0.0f;
    style.TabBorderSize = 0.0f;
    style.TabBarBorderSize = 1.0f * scale;
    style.TabBarOverlineSize = 1.0f * scale;
    style.WindowRounding = 0.0f;
    style.ChildRounding = 0.0f;
    style.ChildBorderSize = 1.0f;
    style.FrameBorderSize = 1.0f;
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
    const ImVec4 control = color(ColorToken::Control);
    const ImVec4 toolbar = color(ColorToken::Toolbar);
    const ImVec4 tab_bar = color(ColorToken::TabBar);
    const ImVec4 transparent{0, 0, 0, 0};
    ImVec4* colors = style.Colors;
    colors[ImGuiCol_Text] = text;
    colors[ImGuiCol_TextDisabled] = color(ColorToken::TextMuted);
    colors[ImGuiCol_WindowBg] = surface;
    colors[ImGuiCol_ChildBg] = surface;
    colors[ImGuiCol_PopupBg] = color(ColorToken::Popup);
    colors[ImGuiCol_Border] = border;
    colors[ImGuiCol_BorderShadow] = transparent;
    colors[ImGuiCol_FrameBg] = control;
    colors[ImGuiCol_FrameBgHovered] = hover;
    colors[ImGuiCol_FrameBgActive] = color(ColorToken::ControlActive);
    colors[ImGuiCol_TitleBg] = tab_bar;
    colors[ImGuiCol_TitleBgActive] = toolbar;
    colors[ImGuiCol_TitleBgCollapsed] = tab_bar;
    colors[ImGuiCol_MenuBarBg] = toolbar;
    colors[ImGuiCol_ScrollbarBg] = transparent;
    colors[ImGuiCol_ScrollbarGrab] = mix(surface, text, 0.14f);
    colors[ImGuiCol_ScrollbarGrabHovered] = mix(surface, text, 0.26f);
    colors[ImGuiCol_ScrollbarGrabActive] = accent;
    colors[ImGuiCol_CheckMark] = accent;
    colors[ImGuiCol_SliderGrab] = mix(surface, accent, 0.75f);
    colors[ImGuiCol_SliderGrabActive] = accent;
    colors[ImGuiCol_Button] = control;
    colors[ImGuiCol_ButtonHovered] = hover;
    colors[ImGuiCol_ButtonActive] = color(ColorToken::ControlActive);
    colors[ImGuiCol_Header] = color(ColorToken::Selection);
    colors[ImGuiCol_HeaderHovered] = hover;
    colors[ImGuiCol_HeaderActive] = color(ColorToken::Selection);
    colors[ImGuiCol_Separator] = border;
    colors[ImGuiCol_SeparatorHovered] = accent;
    colors[ImGuiCol_SeparatorActive] = accent;
    colors[ImGuiCol_Tab] = tab_bar;
    colors[ImGuiCol_TabHovered] = hover;
    colors[ImGuiCol_TabSelected] = surface;
    colors[ImGuiCol_TabSelectedOverline] = accent;
    colors[ImGuiCol_TabDimmed] = tab_bar;
    colors[ImGuiCol_TabDimmedSelected] = surface;
    colors[ImGuiCol_TabDimmedSelectedOverline] = border;
    colors[ImGuiCol_DockingPreview] = {accent.x, accent.y, accent.z, 0.25f};
    colors[ImGuiCol_DockingEmptyBg] = background;
    colors[ImGuiCol_NavHighlight] = accent;
    colors[ImGuiCol_TextSelectedBg] = color(ColorToken::Selection);
    colors[ImGuiCol_TableHeaderBg] = raised;
    colors[ImGuiCol_TableBorderStrong] = border;
    colors[ImGuiCol_TableBorderLight] = border;
    colors[ImGuiCol_TableRowBg] = transparent;
    colors[ImGuiCol_TableRowBgAlt] = color(ColorToken::RowAlternate);
    colors[ImGuiCol_DragDropTarget] = accent;
    colors[ImGuiCol_ModalWindowDimBg] = {0, 0, 0, 0.62f};
}

void EditorTheme::apply_infernux_style() { apply(1.0f); }
void EditorTheme::draw_missing_asset_warning(
    const char* asset_type,
    const std::string& uuid,
    const char* fallback) {
    ImGui::PushStyleColor(
        ImGuiCol_ChildBg,
        EditorTheme::color(EditorTheme::ColorToken::WarningBackground));
    ImGui::PushStyleColor(
        ImGuiCol_Border,
        EditorTheme::color(EditorTheme::ColorToken::Warning));


    ImGui::BeginChild(
        "MissingAssetWarning",
        ImVec2(0.0f, EditorTheme::metrics().warning_height),
        ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    ImGui::TextColored(
        EditorTheme::color(EditorTheme::ColorToken::Warning),
        "Missing %s",
        asset_type);
    ImGui::TextWrapped("UUID: %s", uuid.empty() ? "<empty>" : uuid.c_str());
    ImGui::TextWrapped("Fallback: %s", fallback);
    ImGui::EndChild();
    ImGui::PopStyleColor(2);
}

bool EditorTheme::section_header(const char* label, ImGuiTreeNodeFlags flags) {
    ImGui::PushStyleColor(ImGuiCol_Header, color(ColorToken::Raised));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, color(ColorToken::Hover));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, color(ColorToken::ControlActive));
    const bool expanded = ImGui::CollapsingHeader(label, flags);
    ImGui::PopStyleColor(3);
    return expanded;
}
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

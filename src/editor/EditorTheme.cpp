#include "EditorTheme.h"
#include "../math/ColorSpace.h"
#include <imgui_internal.h>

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
    return {px(200), px(14), px(64), px(10), px(18), px(2), px(2), px(3), px(12), px(4),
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
        srgb(0x3a6ea5), // Accent: focus, checkmarks, docking target.
        srgb(0x141518), // L0: dock gutters and inactive tabs.
        srgb(0x1e2024), // L1: workspace.
        srgb(0x282b30), // L2: raised surfaces and section headers.
        srgb(0x32363d),
        srgb(0xe2e5e9), srgb(0x8a919e),
        srgb(0x2b2f36), srgb(0x3a6ea5),
        srgb(0xf1b957), srgb(0x583817, 0.9f),
        srgb(0xf07878), srgb(0xa8c9e8),
        srgb(0xe0b34d), srgb(0x79bddf), srgb(0x8ac98f),
        srgb(0xc397dc), srgb(0xe69c7b),
        srgb(0x1e2024), // Toolbar/menu/status strip.
        srgb(0x141518), // Inactive tab strip.
        srgb(0x16181b), // L3: recessed input fields.
        srgb(0x22252b), // Pressed neutral control.
        srgb(0x1e2024), // Menus and tooltips.
        srgb(0x222429), // Alternating content row.
        srgb(0x4882bf), srgb(0x383d47),
        srgb(0xa63a3a), srgb(0x3a8e54), srgb(0x3a6ea5)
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
    current_metrics.scene_overlay_rounding = 6.0f * scale;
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
    style.WindowPadding = {10 * scale, 8 * scale};
    style.FramePadding = {8 * scale, 5 * scale};
    style.CellPadding = {4 * scale, 2 * scale};
    style.ItemSpacing = {8 * scale, 6 * scale};
    style.ItemInnerSpacing = {6 * scale, 4 * scale};
    style.IndentSpacing = 13 * scale;
    style.ScrollbarSize = 10 * scale;
    style.GrabMinSize = 8 * scale;
    style.FrameRounding = 4 * scale;
    style.PopupRounding = 4 * scale;
    style.ScrollbarRounding = 2 * scale;
    style.GrabRounding = 2 * scale;
    style.TabRounding = 3 * scale;
    style.TabBorderSize = 0.0f;
    style.TabBarBorderSize = 1.0f * scale;
    style.TabBarOverlineSize = 1.0f * scale;
    style.WindowRounding = 2 * scale;
    style.ChildRounding = 2 * scale;
    style.ChildBorderSize = 0.0f;
    style.FrameBorderSize = scale;
    style.DockingSeparatorSize = 1.0f * scale;
    style.WindowBorderSize = 0.0f;
    style.PopupBorderSize = scale;

    const ImVec4 accent = color(ColorToken::Accent);
    const ImVec4 accent_hover = color(ColorToken::AccentHover);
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
    colors[ImGuiCol_TitleBgActive] = tab_bar;
    colors[ImGuiCol_TitleBgCollapsed] = tab_bar;
    colors[ImGuiCol_MenuBarBg] = toolbar;
    colors[ImGuiCol_ScrollbarBg] = transparent;
    colors[ImGuiCol_ScrollbarGrab] = mix(surface, text, 0.14f);
    colors[ImGuiCol_ScrollbarGrabHovered] = mix(surface, text, 0.26f);
    colors[ImGuiCol_ScrollbarGrabActive] = accent;
    colors[ImGuiCol_CheckMark] = accent;
#if IMGUI_VERSION_NUM >= 19280
    colors[ImGuiCol_CheckboxSelectedBg] = control;
#endif
    colors[ImGuiCol_SliderGrab] = mix(surface, accent, 0.75f);
    colors[ImGuiCol_SliderGrabActive] = accent_hover;
    colors[ImGuiCol_Button] = raised;
    colors[ImGuiCol_ButtonHovered] = hover;
    colors[ImGuiCol_ButtonActive] = color(ColorToken::ControlActive);
    colors[ImGuiCol_Header] = color(ColorToken::Selection);
    colors[ImGuiCol_HeaderHovered] = hover;
    colors[ImGuiCol_HeaderActive] = color(ColorToken::Selection);
    colors[ImGuiCol_Separator] = background;
    colors[ImGuiCol_SeparatorHovered] = accent_hover;
    colors[ImGuiCol_SeparatorActive] = accent;
    colors[ImGuiCol_ResizeGrip] = hover;
    colors[ImGuiCol_ResizeGripHovered] = accent_hover;
    colors[ImGuiCol_ResizeGripActive] = accent;
    colors[ImGuiCol_Tab] = tab_bar;
    colors[ImGuiCol_TabHovered] = hover;
    colors[ImGuiCol_TabSelected] = raised;
    colors[ImGuiCol_TabSelectedOverline] = accent;
    colors[ImGuiCol_TabDimmed] = tab_bar;
    colors[ImGuiCol_TabDimmedSelected] = raised;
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
    colors[ImGuiCol_TextLink] = accent_hover;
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

EditorTheme::InspectorRows::InspectorRows() {
    const auto padding = ImGui::GetStyle().FramePadding;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(padding.x,
        std::max(padding.y, (metrics().control_height - ImGui::GetFontSize()) * 0.5f)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, size(6.0f, 4.0f));
}

EditorTheme::InspectorRows::~InspectorRows() { ImGui::PopStyleVar(2); }

float EditorTheme::InspectorRows::field_offset(float available_width) {
    return std::floor(std::clamp(available_width * 0.40f, 0.0f, px(144.0f)));
}

void EditorTheme::InspectorRows::label(const char* text, float width) {
    clipped_label(text, width);
}

void EditorTheme::clipped_label(const char* text, float width) {
    if (ImGui::GetCurrentWindow()->SkipItems) return;
    const auto start = ImGui::GetCursorScreenPos();
    const float padding = ImGui::GetStyle().FramePadding.y;
    const ImRect bounds(start, {start.x + width, start.y + ImGui::GetFrameHeight()});
    ImGui::ItemSize(bounds, padding);
    if (!ImGui::ItemAdd(bounds, 0)) return;
    const auto text_size = ImGui::CalcTextSize(text);
    ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), {start.x, start.y + padding}, bounds.Max,
        bounds.Max.x, text, text + std::strlen(text), &text_size);
    if (text_size.x > width) ImGui::SetItemTooltip("%s", text);
}

std::string EditorTheme::InspectorRows::field(const char* text, const char* widget_id) {
    auto start = ImGui::GetCursorScreenPos();
    start.x = std::floor(start.x);
    ImGui::SetCursorScreenPos(start);
    const float offset = field_offset(ImGui::GetContentRegionAvail().x);
    label(text, std::max(0.0f, offset - ImGui::GetStyle().ItemSpacing.x));
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::SetCursorScreenPos({start.x + offset, start.y});
    ImGui::SetNextItemWidth(-1.0f);
    // ImGui hashes the suffix after ### as if it were the original label.
    return std::string("###") + (widget_id ? widget_id : text);
}

bool EditorTheme::InspectorRows::section(const char* label) {
    const bool was_open = ImGui::GetStateStorage()->GetBool(ImGui::GetID(label));
    const bool open = section_header(label);
    // Submit the fields on the closing frame so they can report deactivation.
    return open || was_open;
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

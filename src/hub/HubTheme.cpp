#include "HubTheme.h"
#include <algorithm>
#include <cmath>

namespace sentwin::hub {
namespace {
constexpr ImVec4 rgb(unsigned hex) {
    return {float((hex >> 16) & 255) / 255, float((hex >> 8) & 255) / 255,
            float(hex & 255) / 255, 1};
}
ImVec4 mix(ImVec4 a, ImVec4 b, float t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t,
            a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t};
}
const HubThemeMetrics metrics_value{};
const HubThemePalette dark_palette{
    rgb(0x131313), rgb(0x202020), rgb(0x303030), rgb(0x193140), rgb(0x2f2f2f),
    rgb(0x191919), rgb(0x191919), rgb(0x303030), rgb(0x0054fe),
    rgb(0xffffff), rgb(0xcccccc), rgb(0xa6a6a6), rgb(0x909090), rgb(0xcccccc),
    rgb(0x0054fe), rgb(0x2670ff), rgb(0x0044cc), rgb(0xffffff),
    rgb(0x202020), rgb(0x383838), rgb(0x404040), rgb(0x282828), rgb(0x888888),
    rgb(0xf07178), rgb(0xae6200), rgb(0x0f922e)};
const HubThemePalette light_palette{
    rgb(0xf5f6fa), rgb(0xffffff), rgb(0xf5f6f8), rgb(0xd9e5ff), rgb(0xf5f5f5),
    rgb(0xffffff), rgb(0xffffff), rgb(0xf0f3fa), rgb(0x0054fe),
    rgb(0x252a2e), rgb(0x74798c), rgb(0x959ba8), rgb(0x9ba2ab), rgb(0x66738a),
    rgb(0x0054fe), rgb(0x2670ff), rgb(0x0044cc), rgb(0xffffff),
    rgb(0xffffff), rgb(0xf0f3fa), rgb(0xe3e9f5), rgb(0xf1f2f5), rgb(0x959ba8),
    rgb(0xc43d49), rgb(0xae6200), rgb(0x0f922e)};
}
float HubTheme::dpi_scale_ = 1;
bool HubTheme::dark_ = true;
const HubThemeMetrics& HubTheme::metrics() { return metrics_value; }
const HubThemePalette& HubTheme::palette(bool dark) { return dark ? dark_palette : light_palette; }
float HubTheme::sanitize_scale(float scale) {
    return std::isfinite(scale) && scale > 0 ? std::clamp(scale, 1.0f, 2.5f) : 1.0f;
}
HubTextStyle HubTheme::text_style(HubTextRole role, bool dark) {
    const auto& p = palette(dark);
    switch (role) {
    case HubTextRole::PageTitle: return {23, 500, p.text};
    case HubTextRole::Brand: return {32, 400, p.text};
    case HubTextRole::DialogTitle: return {22, 600, p.text};
    case HubTextRole::Navigation: return {16, 500, p.text_secondary};
    case HubTextRole::CardName: return {12, 400, p.text};
    case HubTextRole::CardPath: return {12, 400, p.text_secondary};
    case HubTextRole::Caption: return {11, 400, p.text_muted};
    case HubTextRole::Subtitle: return {17, 400, p.text_secondary};
    case HubTextRole::FieldLabel: return {13, 600, p.text_secondary};
    case HubTextRole::SectionTitle: return {15, 600, p.text};
    default: return {13, 400, p.text};
    }
}
HubControlStyle HubTheme::button_style(HubButtonKind kind, HubControlState state, bool dark) {
    const auto& p = palette(dark);
    if (state == HubControlState::Disabled) return {p.disabled, p.disabled_text, p.disabled};
    const bool primary = kind == HubButtonKind::Primary;
    ImVec4 bg = primary ? p.accent : p.button;
    if (state == HubControlState::Hovered) bg = primary ? p.accent_hover : p.button_hover;
    if (state == HubControlState::Pressed)
        bg = primary ? p.accent_pressed : p.button_pressed;
    if (state == HubControlState::Selected) bg = mix(p.button, p.accent, 0.25f);
    if (kind == HubButtonKind::Danger) {
        bg = mix(bg, p.danger, state == HubControlState::Pressed ? 0.4f : 0.16f);
    }
    return {bg, primary ? p.accent_text : (kind == HubButtonKind::Danger ? p.danger : p.text), bg};
}
HubControlStyle HubTheme::card_style(HubControlState state, bool dark) {
    const auto& p = palette(dark);
    if (state == HubControlState::Disabled) return {p.disabled, p.disabled_text, p.border};
    if (state == HubControlState::Selected) return {p.surface_selected, p.text, p.accent};
    if (state == HubControlState::Pressed) return {mix(p.surface_selected, p.accent, 0.1f), p.text, p.border_hover};
    if (state == HubControlState::Hovered) return {p.surface_hover, p.text, p.border_hover};
    return {p.surface, p.text, p.border};
}
HubControlStyle HubTheme::navigation_style(HubControlState state, bool dark) {
    const auto& p = palette(dark);
    if (state == HubControlState::Selected) return {p.navigation_selected, p.accent_text, p.accent};
    if (state == HubControlState::Hovered || state == HubControlState::Pressed)
        return {p.navigation_hover, p.text, p.sidebar_border};
    return {p.sidebar, p.text_secondary, p.sidebar_border};
}
HubControlStyle HubTheme::input_style(HubControlState state, bool dark) {
    const auto& p = palette(dark);
    if (state == HubControlState::Disabled) return {p.disabled, p.disabled_text, p.disabled};
    if (state == HubControlState::Selected) return {p.surface_selected, p.text, p.accent};
    if (state == HubControlState::Pressed) return {mix(p.surface, p.accent, 0.08f), p.text, p.accent};
    if (state == HubControlState::Hovered) return {p.surface_hover, p.text, p.border_hover};
    return {p.input, p.text, p.border};
}
ImGuiStyle HubTheme::make_style(float dpi, bool dark) {
    const auto& m = metrics(); const auto& p = palette(dark);
    ImGuiStyle s{};
    if (dark) ImGui::StyleColorsDark(&s); else ImGui::StyleColorsLight(&s);
    // Preserve existing page spacing until the separate layout migration.
    s.WindowPadding = {16, 14}; s.FramePadding = {10, 7};
    s.ItemSpacing = m.item_spacing; s.ItemInnerSpacing = m.inner_spacing;
    s.WindowRounding = s.ChildRounding = s.PopupRounding = m.surface_rounding;
    s.FrameRounding = m.button_rounding; s.ScrollbarRounding = m.scrollbar_rounding;
    s.GrabRounding = m.input_rounding; s.WindowBorderSize = 0;
    s.ChildBorderSize = 0; s.FrameBorderSize = 0;
    s.ScrollbarSize = m.scrollbar_width; s.GrabMinSize = m.scrollbar_min_grab;
    auto& c = s.Colors;
    c[ImGuiCol_Text] = p.text; c[ImGuiCol_TextDisabled] = p.disabled_text;
    c[ImGuiCol_WindowBg] = p.background; c[ImGuiCol_ChildBg] = p.surface;
    c[ImGuiCol_ModalWindowDimBg] = {0, 0, 0, 0.55f};
    c[ImGuiCol_PopupBg] = p.surface; c[ImGuiCol_Border] = p.border;
    c[ImGuiCol_FrameBg] = p.input; c[ImGuiCol_FrameBgHovered] = p.surface_hover;
    c[ImGuiCol_FrameBgActive] = p.surface_selected;
    c[ImGuiCol_Button] = p.button; c[ImGuiCol_ButtonHovered] = p.button_hover;
    c[ImGuiCol_ButtonActive] = p.button_pressed;
    c[ImGuiCol_Header] = p.navigation_selected; c[ImGuiCol_HeaderHovered] = p.navigation_hover;
    c[ImGuiCol_HeaderActive] = p.surface_selected;
    c[ImGuiCol_Separator] = p.border; c[ImGuiCol_SeparatorHovered] = p.border_hover;
    c[ImGuiCol_SeparatorActive] = p.accent; c[ImGuiCol_CheckMark] = p.accent;
    c[ImGuiCol_ScrollbarBg] = {0, 0, 0, 0}; c[ImGuiCol_ScrollbarGrab] = p.border;
    c[ImGuiCol_ScrollbarGrabHovered] = p.text_muted; c[ImGuiCol_ScrollbarGrabActive] = p.border_hover;
    c[ImGuiCol_NavHighlight] = p.accent; c[ImGuiCol_SliderGrab] = p.accent;
    c[ImGuiCol_SliderGrabActive] = p.accent_pressed;
    c[ImGuiCol_TableHeaderBg] = p.surface_selected;
    c[ImGuiCol_TableRowBg] = p.background; c[ImGuiCol_TableRowBgAlt] = p.surface;
    s.ScaleAllSizes(sanitize_scale(dpi)); // Always fresh baseline, no cumulative scaling.
    return s;
}
void HubTheme::apply(float dpi, bool dark) {
    dpi_scale_ = sanitize_scale(dpi); dark_ = dark;
    ImGui::GetStyle() = make_style(dpi, dark);
}
bool HubTheme::button(const char* label, HubButtonKind kind, bool enabled, ImVec2 size) {
    if (size.x <= 0) size.x = std::max(metrics().button_size.x,
        ImGui::CalcTextSize(label).x / scale() + 2 * metrics().frame_padding.x);
    if (size.y <= 0) size.y = metrics().button_size.y;
    const auto normal = button_style(kind, enabled ? HubControlState::Normal : HubControlState::Disabled, dark());
    ImGui::PushStyleColor(ImGuiCol_Text, normal.text);
    ImGui::PushStyleColor(ImGuiCol_Button, normal.background);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, button_style(kind, HubControlState::Hovered, dark()).background);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, button_style(kind, HubControlState::Pressed, dark()).background);
    ImGui::PushStyleVar(ImGuiStyleVar_DisabledAlpha, 1.0f);
    ImGui::BeginDisabled(!enabled);
    const bool clicked = ImGui::Button(label, px(size));
    ImGui::EndDisabled(); ImGui::PopStyleVar(); ImGui::PopStyleColor(4);
    return clicked;
}
} // namespace sentwin::hub

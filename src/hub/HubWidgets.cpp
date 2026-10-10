#include "HubWidgets.h"
#include <algorithm>

namespace nexus::hub::widgets {
namespace {
void push_text(HubTextRole role) {
    const auto spec = HubTheme::text_style(role, HubTheme::dark());
    ImGui::PushFont(nullptr, HubTheme::px(spec.size));
    ImGui::PushStyleColor(ImGuiCol_Text, spec.color);
}
void pop_text() { ImGui::PopStyleColor(); ImGui::PopFont(); }
bool button(const char* label, HubButtonKind kind, ImVec2 minimum, bool enabled, bool dialog = false) {
    push_text(HubTextRole::Body);
    auto size = ButtonSize(label, minimum);
    if (dialog) size.y = HubTheme::px(HubTheme::metrics().dialog_button_size.y);
    const auto normal = HubTheme::button_style(kind, enabled ? HubControlState::Normal : HubControlState::Disabled, HubTheme::dark());
    const auto hover = HubTheme::button_style(kind, enabled ? HubControlState::Hovered : HubControlState::Disabled, HubTheme::dark());
    const auto active = HubTheme::button_style(kind, enabled ? HubControlState::Pressed : HubControlState::Disabled, HubTheme::dark());
    ImGui::PushStyleColor(ImGuiCol_Text, normal.text);
    ImGui::PushStyleColor(ImGuiCol_Button, normal.background);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hover.background);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, active.background);
    ImGui::PushStyleVar(ImGuiStyleVar_DisabledAlpha, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, HubTheme::px(HubTheme::metrics().button_rounding));
    ImGui::BeginDisabled(!enabled);
    const bool clicked = ImGui::Button(label, size);
    ImGui::EndDisabled();
    ImGui::PopStyleVar(2); ImGui::PopStyleColor(4); pop_text();
    return clicked;
}
}
ImVec2 ButtonSize(const char* label, ImVec2 minimum) {
    ImGui::PushFont(nullptr, HubTheme::px(HubTheme::text_style(HubTextRole::Body, HubTheme::dark()).size));
    const auto text = ImGui::CalcTextSize(label, nullptr, true);
    ImGui::PopFont();
    const auto& m = HubTheme::metrics();
    return {std::max({minimum.x, HubTheme::px(m.button_size.x), text.x + HubTheme::px(2 * m.frame_padding.x)}),
            std::max({minimum.y, HubTheme::px(m.button_size.y), text.y + HubTheme::px(2 * m.frame_padding.y)})};
}
bool PrimaryButton(const char* text, ImVec2 size, bool enabled) { return button(text, HubButtonKind::Primary, size, enabled); }
bool NormalButton(const char* text, ImVec2 size, bool enabled) { return button(text, HubButtonKind::Secondary, size, enabled); }
bool DangerButton(const char* text, ImVec2 size, bool enabled) { return button(text, HubButtonKind::Danger, size, enabled); }
bool DialogButton(const char* text, HubButtonKind kind, bool enabled, ImVec2 minimum) { return button(text, kind, minimum, enabled, true); }
void ButtonContinuation(const char* label, ImVec2 minimum) {
    const float next_end = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + ButtonSize(label, minimum).x;
    if (next_end <= ImGui::GetWindowPos().x + ImGui::GetContentRegionMax().x) ImGui::SameLine();
}
void Text(const char* text, HubTextRole role, bool wrap) {
    push_text(role);
    if (wrap) ImGui::TextWrapped("%s", text); else ImGui::TextUnformatted(text);
    pop_text();
}
void PageHeader(const char* title, const char* subtitle) {
    Text(title, HubTextRole::PageTitle);
    if (subtitle && *subtitle) Text(subtitle, HubTextRole::Subtitle, true);
    ImGui::Dummy({0, HubTheme::px(HubTheme::metrics().section_gap)});
}
ProjectsHeaderResult ProjectsHeader(const char* title, const char* subtitle,
    const char* open, const char* create, const char* launch, bool can_launch,
    const char* search_hint, char* search, size_t capacity) {
    ProjectsHeaderResult result;
    const auto& m = HubTheme::metrics();
    const auto origin = ImGui::GetCursorPos();
    const float available = ImGui::GetContentRegionAvail().x;
    const float gap = HubTheme::px(m.projects_action_gap);
    const float actions_width = ButtonSize(open).x + ButtonSize(create).x + ButtonSize(launch).x + 2 * gap;
    const bool stacked = available < actions_width + HubTheme::px(m.projects_title_min_width + m.section_gap);
    const float title_width = stacked ? available : available - actions_width - HubTheme::px(m.section_gap);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{gap, HubTheme::px(m.projects_title_gap)});
    ImGui::BeginGroup();
    Text(title, HubTextRole::PageTitle);
    ImGui::PushTextWrapPos(origin.x + title_width);
    Text(subtitle, HubTextRole::Subtitle, true);
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    const float title_bottom = ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y;
    const float action_y = stacked ? title_bottom + HubTheme::px(m.section_gap) : origin.y;
    ImGui::SetCursorPos({origin.x + std::max(0.0f, available - actions_width), action_y});
    ImGui::BeginGroup();
    result.open = NormalButton(open);
    ButtonContinuation(create);
    result.create = PrimaryButton(create);
    ButtonContinuation(launch);
    result.launch = NormalButton(launch, {}, can_launch);
    ImGui::EndGroup();
    const float action_bottom = ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y;
    ImGui::PopStyleVar();
    const float search_width = std::min(available, HubTheme::px(m.search_size.x));
    ImGui::SetCursorPos({origin.x + available - search_width,
        std::max(title_bottom, action_bottom) + HubTheme::px(m.section_gap)});
    result.search_changed = SearchField("##ProjectSearch", search_hint, search, capacity, search_width);
    result.search_min = ImGui::GetItemRectMin();
    result.search_max = ImGui::GetItemRectMax();
    const float search_bottom = ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y;
    ImGui::SetCursorPos({origin.x, search_bottom});
    ImGui::Dummy({0, std::max(0.0f, HubTheme::px(m.projects_search_list_gap) - ImGui::GetStyle().ItemSpacing.y)});
    return result;
}
bool SearchField(const char* id, const char* hint, char* buffer, size_t capacity, float width, bool enabled) {
    push_text(HubTextRole::Body);
    const auto& m = HubTheme::metrics();
    const auto normal = HubTheme::input_style(enabled ? HubControlState::Normal : HubControlState::Disabled, HubTheme::dark());
    ImGui::PushStyleColor(ImGuiCol_Text, normal.text);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, normal.background);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, HubTheme::input_style(HubControlState::Hovered, HubTheme::dark()).background);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, HubTheme::input_style(HubControlState::Pressed, HubTheme::dark()).background);
    ImGui::PushStyleColor(ImGuiCol_Border, normal.border);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, HubTheme::px(m.border_width));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, HubTheme::px(m.input_rounding));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{HubTheme::px(m.frame_padding.x),
        (HubTheme::px(m.search_size.y) - ImGui::GetFontSize()) * 0.5f});
    ImGui::PushStyleVar(ImGuiStyleVar_DisabledAlpha, 1.0f);
    ImGui::BeginDisabled(!enabled);
    ImGui::SetNextItemWidth(std::max(1.0f, width));
    const bool changed = ImGui::InputTextWithHint(id, hint, buffer, capacity);
    const bool focused = ImGui::IsItemActive(), hovered = ImGui::IsItemHovered();
    if (enabled && (focused || hovered)) {
        const auto color = HubTheme::input_style(focused ? HubControlState::Pressed : HubControlState::Hovered, HubTheme::dark()).border;
        ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
            ImGui::ColorConvertFloat4ToU32(color), HubTheme::px(m.input_rounding), 0, HubTheme::px(m.border_width));
    }
    ImGui::EndDisabled(); ImGui::PopStyleVar(4); ImGui::PopStyleColor(5); pop_text();
    return changed;
}
HubControlStyle BadgeStyle(BadgeKind kind, bool dark) {
    const auto& p = HubTheme::palette(dark);
    ImVec4 color = p.text_secondary;
    switch (kind) {
    case BadgeKind::Success: color = p.success; break;
    case BadgeKind::Warning: color = p.warning; break;
    case BadgeKind::Error: color = p.danger; break;
    case BadgeKind::Active: color = p.accent; break;
    default: break;
    }
    return {{p.surface.x * 0.8f + color.x * 0.2f, p.surface.y * 0.8f + color.y * 0.2f,
             p.surface.z * 0.8f + color.z * 0.2f, 1}, color, color};
}
void StatusBadge(const char* text, BadgeKind kind) {
    push_text(HubTextRole::Caption);
    const auto style = BadgeStyle(kind, HubTheme::dark());
    const auto padding = HubTheme::px(HubTheme::metrics().badge_padding);
    const auto text_size = ImGui::CalcTextSize(text);
    const auto origin = ImGui::GetCursorScreenPos();
    const float width = std::min(text_size.x + 2 * padding.x, std::max(1.0f, ImGui::GetContentRegionAvail().x));
    const ImVec2 end{origin.x + width, origin.y + text_size.y + 2 * padding.y};
    auto* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(origin, end, ImGui::ColorConvertFloat4ToU32(style.background), HubTheme::px(HubTheme::metrics().badge_rounding));
    draw->PushClipRect({origin.x + padding.x, origin.y}, {std::max(origin.x + padding.x, end.x - padding.x), end.y}, true);
    draw->AddText({origin.x + padding.x, origin.y + padding.y}, ImGui::ColorConvertFloat4ToU32(style.text), text);
    draw->PopClipRect();
    ImGui::Dummy({end.x - origin.x, end.y - origin.y});
    if (text_size.x + 2 * padding.x > width && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text);
    pop_text();
}
HubControlState SurfaceState(bool enabled, bool selected, bool hovered, bool pressed) {
    if (!enabled) return HubControlState::Disabled;
    if (selected) return HubControlState::Selected;
    if (hovered && pressed) return HubControlState::Pressed;
    return hovered ? HubControlState::Hovered : HubControlState::Normal;
}
CardSurface::CardSurface(const char* id, ImVec2 size, bool selected, bool enabled) {
    const auto start = ImGui::GetCursorScreenPos();
    const auto available = ImGui::GetContentRegionAvail();
    const ImVec2 end{start.x + (size.x > 0 ? size.x : available.x), start.y + (size.y > 0 ? size.y : available.y)};
    const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && ImGui::IsMouseHoveringRect(start, end);
    const auto state = SurfaceState(enabled, selected, hovered, ImGui::IsMouseDown(ImGuiMouseButton_Left));
    const auto style = HubTheme::card_style(state, HubTheme::dark());
    const auto& m = HubTheme::metrics();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, style.background);
    ImGui::PushStyleColor(ImGuiCol_Border, style.border);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, HubTheme::px(m.surface_rounding));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, HubTheme::px(selected && enabled ? m.selection_border_width : m.border_width));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, HubTheme::px(m.project_card_padding));
    ImGui::BeginChild(id, size, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PushFont(nullptr, HubTheme::px(HubTheme::text_style(HubTextRole::Body, HubTheme::dark()).size));
    disabled_ = !enabled;
    if (disabled_) ImGui::BeginDisabled();
}
CardSurface::~CardSurface() {
    if (disabled_) ImGui::EndDisabled();
    ImGui::PopFont();
    ImGui::EndChild(); ImGui::PopStyleVar(3); ImGui::PopStyleColor(2);
}
void EmptyState(const char* title, const char* description) {
    CardSurface surface("##EmptyState", {0, HubTheme::px(HubTheme::metrics().empty_state_height)});
    Text(title, HubTextRole::SectionTitle, true);
    if (description && *description) Text(description, HubTextRole::Subtitle, true);
}
} // namespace nexus::hub::widgets

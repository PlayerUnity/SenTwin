#include "HubIcons.h"
#include "HubWidgets.h"
#include <cmath>
#include <algorithm>

namespace sentwin::hub::widgets {

void StartupSpinner() {
    const auto& metrics = HubTheme::metrics();
    const float diameter = HubTheme::px(metrics.startup_spinner_diameter);
    const float thickness = HubTheme::px(metrics.startup_spinner_thickness);
    const float radius = (diameter - thickness) * .5f;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const ImVec2 center{origin.x + width * .5f, origin.y + diameter * .5f};
    constexpr float tau = 6.28318530718f;
    const float angle = static_cast<float>(std::fmod(ImGui::GetTime(), metrics.startup_spinner_period) /
        metrics.startup_spinner_period) * tau;
    const float end = angle + tau * .75f;
    const auto color = ImGui::ColorConvertFloat4ToU32(HubTheme::palette().accent);
    auto* draw = ImGui::GetWindowDrawList();
    draw->PathArcTo(center, radius, angle, end, 48);
    draw->PathStroke(color, 0, thickness);
    draw->AddCircleFilled({center.x + std::cos(angle) * radius, center.y + std::sin(angle) * radius}, thickness * .5f, color);
    draw->AddCircleFilled({center.x + std::cos(end) * radius, center.y + std::sin(end) * radius}, thickness * .5f, color);
    ImGui::Dummy({width, diameter});
}
namespace {
void push_text(HubTextRole role) {
    const auto spec = HubTheme::text_style(role, HubTheme::dark());
    ImGui::PushFont(nullptr, HubTheme::px(spec.size));
    ImGui::PushStyleColor(ImGuiCol_Text, spec.color);
}
void pop_text() { ImGui::PopStyleColor(); ImGui::PopFont(); }
bool button(const char* label, HubButtonKind kind, ImVec2 minimum, bool enabled, bool dialog = false) {
    push_text(HubTextRole::Body);
    ImGui::PushFont(nullptr, HubTheme::px(15));
    auto size = ButtonSize(label, minimum);
    if (dialog) size.y = HubTheme::px(HubTheme::metrics().dialog_button_size.y);
    const auto normal = HubTheme::button_style(kind, enabled ? HubControlState::Normal : HubControlState::Disabled, HubTheme::dark());
    const auto hover = HubTheme::button_style(kind, enabled ? HubControlState::Hovered : HubControlState::Disabled, HubTheme::dark());
    const auto active = HubTheme::button_style(kind, enabled ? HubControlState::Pressed : HubControlState::Disabled, HubTheme::dark());
    ImGui::PushStyleColor(ImGuiCol_Text, normal.text);
    ImGui::PushStyleColor(ImGuiCol_Button, normal.background);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hover.background);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, active.background);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, kind == HubButtonKind::Secondary ? HubTheme::px(1) : 0);
    ImGui::PushStyleVar(ImGuiStyleVar_DisabledAlpha, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, HubTheme::px(HubTheme::metrics().button_rounding));
    ImGui::BeginDisabled(!enabled);
    const bool clicked = ImGui::Button(label, size);
    ImGui::EndDisabled();
    ImGui::PopStyleVar(3); ImGui::PopStyleColor(4); ImGui::PopFont(); pop_text();
    return clicked;
}
}
ImVec2 ButtonSize(const char* label, ImVec2 minimum) {
    ImGui::PushFont(nullptr, HubTheme::px(15));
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
bool Checkbox(const char* label, bool* value) {
    const bool changed = ImGui::Checkbox(label, value);
    if (*value) {
        const auto at = ImGui::GetItemRectMin();
        const float size = ImGui::GetFrameHeight();
        DrawHubIcon(ImGui::GetWindowDrawList(), HubIcon::Checked, at, {size, size},
            ImGui::ColorConvertFloat4ToU32({1, 1, 1, ImGui::GetStyle().Alpha}));
    }
    return changed;
}
bool BeginCombo(const char* id, const char* preview) {
    auto* draw = ImGui::GetWindowDrawList();
    const auto at = ImGui::GetCursorScreenPos();
    const float width = ImGui::CalcItemWidth(), height = ImGui::GetFrameHeight();
    const bool open = ImGui::BeginCombo(id, preview, ImGuiComboFlags_NoArrowButton);
    const auto ink = ImGui::ColorConvertFloat4ToU32(HubTheme::palette().text_muted);
    const ImVec2 center{at.x + width - HubTheme::px(17), at.y + height * 0.5f};
    DrawHubIcon(draw, HubIcon::Chevron, {center.x - HubTheme::px(5), center.y - HubTheme::px(2.5f)}, HubTheme::px(ImVec2{10, 5}), ink);
    return open;
}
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
ImVec2 ProjectOpenIconSize(ImVec2 native_pixel_size, float button_pixel_height) {
    const float reference_height = HubTheme::px(HubTheme::metrics().dialog_button_size.y);
    const float scale = std::isfinite(button_pixel_height) && reference_height > 0
        ? std::clamp(button_pixel_height / reference_height, 0.0f, 1.0f) : 0.0f;
    return {native_pixel_size.x * scale, native_pixel_size.y * scale};
}
namespace {
bool project_action(const char* label, HubButtonKind kind, int icon, bool enabled, ImVec2 size) {
    const auto& p = HubTheme::palette();
    const auto normal = HubTheme::button_style(kind, enabled ? HubControlState::Normal : HubControlState::Disabled, HubTheme::dark());
    ImGui::PushFont(nullptr, HubTheme::px(14));
    ImGui::PushID(label);
    ImGui::PushStyleColor(ImGuiCol_Button, icon == 2 ? p.success : normal.background);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, icon == 2 ? ImVec4{0.05f,0.68f,0.20f,1} : HubTheme::button_style(kind, HubControlState::Hovered, HubTheme::dark()).background);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, icon == 2 ? ImVec4{0.02f,0.45f,0.12f,1} : HubTheme::button_style(kind, HubControlState::Pressed, HubTheme::dark()).background);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, kind == HubButtonKind::Secondary && icon != 2 ? HubTheme::px(1) : 0);
    ImGui::BeginDisabled(!enabled);
    const bool clicked = ImGui::Button("##ProjectAction", size);
    const auto low = ImGui::GetItemRectMin();
    const auto text = ImGui::CalcTextSize(label);
    const float unit = HubTheme::scale();
    const auto image = icon == 0 ? (HubTheme::dark() ? HubIcon::Open : HubIcon::OpenLight)
        : icon == 1 ? HubIcon::Create : icon == 2 ? HubIcon::Launch
        : icon == 3 ? HubIcon::Scan : icon == 6 ? HubIcon::Manage : HubIcon::Import;
    // Launch uses the Create display footprint, not the uploaded PNG's 31px size.
    const auto native_glyph_size = HubIconNativeSize(icon == 2 ? HubIcon::Create : image);
    const auto glyph_size = icon == 0 ? ProjectOpenIconSize(native_glyph_size, size.y) : native_glyph_size;
    const float icon_space = icon < 0 ? 0 : glyph_size.x + 6 * unit;
    const float trailing_space = icon == 6 ? 10 * unit : 0;
    const float left = low.x + (size.x - text.x - icon_space - trailing_space) * 0.5f;
    const ImVec2 center{left + 7 * unit, low.y + size.y * 0.5f};
    auto ink_color = icon == 2 || kind == HubButtonKind::Primary ? p.accent_text : p.text;
    if (!enabled) ink_color.w *= ImGui::GetStyle().DisabledAlpha;
    const auto ink = ImGui::ColorConvertFloat4ToU32(ink_color);
    auto* draw = ImGui::GetWindowDrawList();
    if (icon >= 0) {
        DrawHubIcon(draw, image, {left, center.y - glyph_size.y * 0.5f}, glyph_size, ink);
        if (icon == 6)
            DrawHubIcon(draw, HubIcon::Chevron, {low.x + size.x - 13 * unit, center.y - 2.5f * unit}, {8 * unit, 5 * unit}, ink);
    }
    draw->AddText({left + icon_space, low.y + (size.y - text.y) * 0.5f}, ink, label);
    ImGui::EndDisabled(); ImGui::PopStyleVar(); ImGui::PopStyleColor(3); ImGui::PopID(); ImGui::PopFont();
    return clicked;
}
}
bool ProjectActionButton(const char* label, HubButtonKind kind, int icon, bool enabled, ImVec2 size) {
    return project_action(label, kind, icon, enabled, size);
}
ProjectsHeaderResult ProjectsHeader(const char* title, const char* subtitle,
    const char* open, const char* create, const char* launch, bool can_launch,
    const char* search_hint, char* search, size_t capacity) {
    ProjectsHeaderResult result;
    const auto origin = ImGui::GetCursorPos();
    const float available = ImGui::GetContentRegionAvail().x;
    const float gap = HubTheme::px(8), height = HubTheme::px(HubTheme::metrics().dialog_button_size.y);
    ImGui::PushFont(nullptr, HubTheme::px(14));
    const ImVec2 open_size{std::max(HubTheme::px(100), ImGui::CalcTextSize(open).x + HubTheme::px(43)), height};
    const ImVec2 create_size{std::max(HubTheme::px(100), ImGui::CalcTextSize(create).x + HubTheme::px(43)), height};
    const ImVec2 launch_size{std::max(HubTheme::px(74), ImGui::CalcTextSize(launch).x + HubTheme::px(43)), height};
    const float heading_width = std::max(HubTheme::px(160), ImGui::CalcTextSize(subtitle).x + HubTheme::px(12));
    ImGui::PopFont();
    const float actions_width = open_size.x + create_size.x + launch_size.x + 2 * gap;
    const bool stacked = available < heading_width + actions_width + HubTheme::px(180) + 3 * gap;
    const float search_width = stacked ? std::min(HubTheme::px(240), std::max(HubTheme::px(160), available - actions_width - gap))
        : std::min(HubTheme::px(240), available - actions_width - heading_width - 3 * gap);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{gap, HubTheme::px(6)});
    ImGui::BeginGroup();
    Text(title, HubTextRole::PageTitle);
    ImGui::PushFont(nullptr, HubTheme::px(14));
    ImGui::PushStyleColor(ImGuiCol_Text, HubTheme::palette().text_secondary);
    ImGui::TextUnformatted(subtitle);
    ImGui::PopStyleColor(); ImGui::PopFont();
    ImGui::EndGroup(); ImGui::PopStyleVar();
    result.title_min = ImGui::GetItemRectMin(); result.title_max = ImGui::GetItemRectMax();
    const float title_bottom = result.title_max.y - ImGui::GetWindowPos().y;
    const float row_y = stacked ? title_bottom + HubTheme::px(16) : origin.y + HubTheme::px(3);
    const bool separate_search = available < actions_width + HubTheme::px(168);
    const float rendered_search = std::min(search_width, available);
    ImGui::SetCursorPos({origin.x + (separate_search ? 0 : available - actions_width - gap - rendered_search), row_y});
    result.search_changed = SearchField("##ProjectSearch", search_hint, search, capacity,
        separate_search ? std::min(HubTheme::px(240), available) : rendered_search, true, height);
    result.search_min = ImGui::GetItemRectMin(); result.search_max = ImGui::GetItemRectMax();
    const float actions_y = separate_search ? row_y + height + gap : row_y;
    ImGui::SetCursorPos({origin.x + std::max(0.0f, available - actions_width), actions_y});
    result.open = project_action(open, HubButtonKind::Secondary, 0, true, open_size);
    ImGui::SameLine(0, gap); result.create = project_action(create, HubButtonKind::Primary, 1, true, create_size);
    ImGui::SameLine(0, gap); result.launch = project_action(launch, HubButtonKind::Primary, 2, can_launch, launch_size);
    ImGui::SetCursorPos({origin.x, std::max(title_bottom, actions_y + height) + HubTheme::px(20)});
    return result;
}
bool SearchField(const char* id, const char* hint, char* buffer, size_t capacity, float width, bool enabled, float pixel_height) {
    ImGui::PushFont(nullptr, HubTheme::px(14));
    ImGui::PushStyleColor(ImGuiCol_Text, HubTheme::palette().text);
    const auto& m = HubTheme::metrics();
    const auto normal = HubTheme::input_style(enabled ? HubControlState::Normal : HubControlState::Disabled, HubTheme::dark());
    const float height = pixel_height > 0 ? pixel_height : HubTheme::px(m.search_size.y);
    const float radius = height * 0.5f;
    const auto origin = ImGui::GetCursorScreenPos();
    const ImVec2 end{origin.x + width, origin.y + height};
    auto* draw = ImGui::GetWindowDrawList();
    const auto& palette = HubTheme::palette();
    draw->AddRectFilled(origin, end, ImGui::ColorConvertFloat4ToU32(enabled ? palette.surface : palette.disabled), radius);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4{0, 0, 0, 0});
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4{0, 0, 0, 0});
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4{0, 0, 0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{HubTheme::px(18), (height - ImGui::GetFontSize()) * 0.5f});
    ImGui::PushStyleVar(ImGuiStyleVar_DisabledAlpha, 1.0f);
    ImGui::BeginDisabled(!enabled);
    ImGui::BeginGroup();
    ImGui::SetNextItemWidth(std::max(1.0f, width - HubTheme::px(40)));
    const bool changed = ImGui::InputTextWithHint(id, hint, buffer, capacity);
    const bool focused = ImGui::IsItemActive();
    const auto border = focused ? palette.accent : (HubTheme::dark() ? palette.accent_text : normal.border);
    draw->AddRect(origin, end, ImGui::ColorConvertFloat4ToU32(border), radius, 0, HubTheme::px(1));
    const auto ink = ImGui::ColorConvertFloat4ToU32(HubTheme::dark() ? palette.text : palette.text_secondary);
    const ImVec2 center{end.x - HubTheme::px(26), origin.y + height * 0.5f - HubTheme::px(2)};
    DrawHubIcon(draw, HubIcon::Search, {center.x - HubTheme::px(7), center.y - HubTheme::px(7)}, HubTheme::px(ImVec2{16, 16}), ink);
    if (enabled && ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect({end.x - HubTheme::px(40), origin.y}, end) && ImGui::IsMouseClicked(0))
        ImGui::SetKeyboardFocusHere(-1);
    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy({width, height});
    ImGui::EndGroup();
    ImGui::EndDisabled(); ImGui::PopStyleVar(3); ImGui::PopStyleColor(3); pop_text();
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
    if (kind == BadgeKind::Active) return {dark ? ImVec4{0.78f, 0.79f, 0.81f, 1} : ImVec4{0.92f, 0.94f, 0.97f, 1}, color, color};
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
    const float height = HubTheme::px(HubTheme::metrics().empty_state_height);
    ImGui::PushStyleColor(ImGuiCol_Border, HubTheme::palette().border);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, HubTheme::palette().input);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, HubTheme::px(7));
    ImGui::BeginChild("##EmptyState", {0, height}, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar(); ImGui::PopStyleColor(2);
    ImGui::PushFont(nullptr, HubTheme::px(14));
    const auto origin = ImGui::GetWindowPos();
    const float width = ImGui::GetWindowWidth(), unit = HubTheme::scale();
    auto* draw = ImGui::GetWindowDrawList();
    const ImVec2 icon{origin.x + width * 0.5f - 30 * unit, origin.y + height * 0.5f - 60 * unit};
    DrawHubIcon(draw, HubIcon::Empty, {origin.x + width * 0.5f - 36 * unit, icon.y}, {72 * unit, 72 * unit});
    ImGui::SetCursorPosY(height * 0.5f + HubTheme::px(20));
    ImGui::PushStyleColor(ImGuiCol_Text, HubTheme::palette().text_muted);
    for (const char* value : {title, description}) if (value && *value) {
        const float extent = ImGui::CalcTextSize(value, nullptr, false, width - HubTheme::px(32)).x;
        ImGui::SetCursorPosX(std::max(HubTheme::px(16), (width - extent) * 0.5f));
        ImGui::PushTextWrapPos(width - HubTheme::px(16));
        ImGui::TextWrapped("%s", value);
        ImGui::PopTextWrapPos();
    }
    ImGui::PopStyleColor(); ImGui::PopFont();
    ImGui::EndChild();
}
} // namespace sentwin::hub::widgets

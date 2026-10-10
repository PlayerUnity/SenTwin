#include "HubProjectCard.h"
#include <algorithm>

namespace nexus::hub::widgets {
std::string ProjectCardEllipsis(std::string_view text, float width) {
    if (width <= 0) return {};
    if (ImGui::CalcTextSize(text.data(), text.data() + text.size()).x <= width) return std::string(text);
    constexpr std::string_view suffix = "...";
    const float budget = width - ImGui::CalcTextSize(suffix.data()).x;
    if (budget <= 0) return {};
    size_t low = 0, high = text.size();
    while (low < high) {
        const size_t mid = (low + high + 1) / 2;
        if (ImGui::CalcTextSize(text.data(), text.data() + mid).x <= budget) low = mid;
        else high = mid - 1;
    }
    while (low > 0 && low < text.size() && (static_cast<unsigned char>(text[low]) & 0xc0) == 0x80) --low;
    return std::string(text.substr(0, low)) + std::string(suffix);
}
ProjectCardResult ProjectCard(const ProjectCardData& data, const char* open_label) {
    ProjectCardResult result;
    const auto& m = HubTheme::metrics();
    const auto origin = ImGui::GetCursorScreenPos();
    const float width = std::max(1.0f, ImGui::GetContentRegionAvail().x - HubTheme::px(m.project_list_right_padding));
    const float height = HubTheme::px(m.project_card_height), gap = HubTheme::px(m.project_card_column_gap);
    const auto open_size = ButtonSize(open_label);
    const auto menu_size = HubTheme::px(m.icon_button_size);
    const float menu_x = origin.x + width - HubTheme::px(m.project_card_right_padding) - menu_size.x;
    const float open_x = menu_x - gap - open_size.x;
    const float body_width = std::max(1.0f, open_x - gap - origin.x);
    ImGui::InvisibleButton("##ProjectBody", {body_width, height}, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const bool body_hovered = ImGui::IsItemHovered();
    result.body_min = ImGui::GetItemRectMin(); result.body_max = ImGui::GetItemRectMax();
    result.select = body_hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    result.open = body_hovered && data.can_open && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    result.menu = body_hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
    if (body_hovered) ImGui::SetTooltip("%.*s\n%.*s\n%s: %.*s\n%.*s",
        static_cast<int>(data.name.size()), data.name.data(),
        static_cast<int>(data.path.size()), data.path.data(), "Editor",
        static_cast<int>(data.version.size()), data.version.data(),
        static_cast<int>(data.status.size()), data.status.data());
    const bool hovered = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(origin, {origin.x + width, origin.y + height});
    const auto state = SurfaceState(true, data.selected, hovered, ImGui::IsMouseDown(0));
    const auto style = HubTheme::card_style(state, HubTheme::dark());
    auto* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(origin, {origin.x + width, origin.y + height}, ImGui::ColorConvertFloat4ToU32(style.background), HubTheme::px(m.surface_rounding));
    draw->AddRect(origin, {origin.x + width, origin.y + height}, ImGui::ColorConvertFloat4ToU32(style.border), HubTheme::px(m.surface_rounding), 0,
        HubTheme::px(data.selected ? m.selection_border_width : m.border_width));
    const float left = origin.x + HubTheme::px(m.project_card_padding.x);
    const float metadata = std::min(HubTheme::px(m.project_card_metadata_width), body_width * 0.4f);
    const float metadata_x = origin.x + body_width - metadata;
    const float text_width = std::max(0.0f, metadata_x - gap - left);
    const auto text = [&](std::string_view value, HubTextRole role, ImVec2 position, float extent, ImVec4 color) {
        const auto spec = HubTheme::text_style(role, HubTheme::dark());
        ImGui::PushFont(nullptr, HubTheme::px(spec.size));
        const auto clipped = ProjectCardEllipsis(value, extent);
        draw->PushClipRect(position, {position.x + std::max(0.0f, extent), origin.y + height}, true);
        draw->AddText(position, ImGui::ColorConvertFloat4ToU32(color), clipped.c_str());
        draw->PopClipRect(); ImGui::PopFont();
    };
    const float name_size = HubTheme::px(HubTheme::text_style(HubTextRole::CardName, HubTheme::dark()).size);
    const float path_size = HubTheme::px(HubTheme::text_style(HubTextRole::CardPath, HubTheme::dark()).size);
    const float text_y = origin.y + (height - name_size - path_size - HubTheme::px(m.project_card_text_gap)) * 0.5f;
    text(data.name, HubTextRole::CardName, {left, text_y}, text_width, style.text);
    text(data.path, HubTextRole::CardPath, {left, text_y + name_size + HubTheme::px(m.project_card_text_gap)}, text_width, HubTheme::palette().text_secondary);
    text(data.version, HubTextRole::CardPath, {metadata_x, text_y}, metadata, style.text);
    text(data.status, HubTextRole::Caption, {metadata_x, text_y + name_size + HubTheme::px(m.project_card_text_gap)}, metadata, BadgeStyle(data.severity, HubTheme::dark()).text);
    ImGui::SetCursorScreenPos({open_x, origin.y + (height - open_size.y) * 0.5f});
    const bool open_clicked = NormalButton(open_label, {}, data.can_open);
    result.open_min = ImGui::GetItemRectMin(); result.open_max = ImGui::GetItemRectMax();
    // A double-click on Open is a single gesture, not two releases/two launches.
    auto* storage = ImGui::GetStateStorage();
    const auto gesture_id = ImGui::GetID("##OpenDoubleGesture");
    if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(0)) storage->SetInt(gesture_id, ImGui::IsMouseDoubleClicked(0) ? 1 : 0);
    if (open_clicked && storage->GetInt(gesture_id, 0) == 0) { result.open = true; result.select = true; }
    ImGui::SetCursorScreenPos({menu_x, origin.y + (height - menu_size.y) * 0.5f});
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{0, 0});
    if (ImGui::Button("...", menu_size)) result.menu = true;
    ImGui::PopStyleVar();
    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy({width, height});
    return result;
}
} // namespace nexus::hub::widgets

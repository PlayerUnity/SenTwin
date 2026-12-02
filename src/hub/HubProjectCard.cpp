#include "HubProjectCard.h"
#include <algorithm>

namespace sentwin::hub::widgets {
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
    const float width = std::max(1.0f, ImGui::GetContentRegionAvail().x - 0.0f);
    const float height = HubTheme::px(m.project_card_height), gap = HubTheme::px(m.project_card_column_gap);
    const ImVec2 open_size{HubTheme::px(74), HubTheme::px(30)};
    const auto menu_size = HubTheme::px(ImVec2{20, 32});
    const float menu_x = origin.x + width - HubTheme::px(16) - menu_size.x;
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
    draw->AddRectFilled(origin, {origin.x + width, origin.y + height}, ImGui::ColorConvertFloat4ToU32(!data.selected && !hovered && HubTheme::dark() ? ImVec4{47.0f/255,47.0f/255,47.0f/255,1} : style.background), 0);
    const float left = origin.x + HubTheme::px(16);
    const auto text = [&](std::string_view value, HubTextRole role, ImVec2 position, float extent, ImVec4 color) {
        const auto spec = HubTheme::text_style(role, HubTheme::dark());
        ImGui::PushFont(nullptr, HubTheme::px(spec.size));
        const auto clipped = ProjectCardEllipsis(value, extent);
        draw->PushClipRect(position, {position.x + std::max(0.0f, extent), origin.y + height}, true);
        draw->AddText(position, ImGui::ColorConvertFloat4ToU32(color), clipped.c_str());
        draw->PopClipRect(); ImGui::PopFont();
    };
    const float text_y = origin.y + (height - HubTheme::px(13)) * 0.5f;
    const float name_width = std::min(HubTheme::px(140), body_width * 0.22f);
    const float version_x = origin.x + body_width - HubTheme::px(170);
    const float status_x = origin.x + body_width - HubTheme::px(100);
    const auto row_text = HubTheme::dark() ? style.text : HubTheme::palette().text_secondary;
    text(data.name, HubTextRole::CardName, {left, text_y}, name_width - gap, row_text);
    text(data.path, HubTextRole::CardPath, {left + name_width + gap, text_y}, std::max(0.0f, version_x - left - name_width - 2 * gap), HubTheme::dark() ? ImVec4{178.0f/255,212.0f/255,254.0f/255,1} : HubTheme::palette().text_secondary);
    text(data.version, HubTextRole::CardPath, {version_x, text_y}, std::max(0.0f, status_x - version_x - gap), row_text);
    const auto status_color = data.severity == BadgeKind::Success ? HubTheme::palette().accent : BadgeStyle(data.severity, HubTheme::dark()).text;
    const auto dot_color = data.severity == BadgeKind::Success ? ImVec4{67.0f/255,191.0f/255,0,1} : status_color;
    draw->AddCircleFilled({status_x - HubTheme::px(8), origin.y + height * 0.5f}, HubTheme::px(4), ImGui::ColorConvertFloat4ToU32(dot_color));
    text(data.status, HubTextRole::CardPath, {status_x, text_y}, std::max(0.0f, origin.x + body_width - status_x), status_color);
    ImGui::SetCursorScreenPos({open_x, origin.y + (height - open_size.y) * 0.5f});
    const bool open_clicked = ProjectActionButton(open_label, HubButtonKind::Secondary, 0, data.can_open, open_size);
    result.open_min = ImGui::GetItemRectMin(); result.open_max = ImGui::GetItemRectMax();
    // A double-click on Open is a single gesture, not two releases/two launches.
    auto* storage = ImGui::GetStateStorage();
    const auto gesture_id = ImGui::GetID("##OpenDoubleGesture");
    if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(0)) storage->SetInt(gesture_id, ImGui::IsMouseDoubleClicked(0) ? 1 : 0);
    if (open_clicked && storage->GetInt(gesture_id, 0) == 0) { result.open = true; result.select = true; }
    ImGui::SetCursorScreenPos({menu_x, origin.y + (height - menu_size.y) * 0.5f});
    if (ImGui::InvisibleButton("##ProjectMenu", menu_size)) result.menu = true;
    const auto dots = ImGui::ColorConvertFloat4ToU32(HubTheme::palette().accent);
    for (int index = 0; index < 3; ++index)
        draw->AddCircleFilled({menu_x + HubTheme::px(3 + 7 * index), origin.y + height * 0.5f}, HubTheme::px(3), dots);
    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy({width, height});
    return result;
}
} // namespace sentwin::hub::widgets

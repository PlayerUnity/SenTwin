#pragma once
#include "HubWidgets.h"
#include <string>
#include <string_view>
#include <limits>
#include <algorithm>

namespace sentwin::hub::widgets {
struct ProjectCardData {
    std::string_view name, path, version, status;
    BadgeKind severity = BadgeKind::Neutral;
    bool selected = false, can_open = false;
};
struct ProjectCardResult {
    bool select = false, open = false, menu = false;
    ImVec2 body_min{}, body_max{}, open_min{}, open_max{};
};
// UTF-8 codepoints are never split; returned text fits the current font/width.
std::string ProjectCardEllipsis(std::string_view text, float width);
ProjectCardResult ProjectCard(const ProjectCardData& data, const char* open_label);

// Shared production/test clipping path. Callback must submit one fixed-height row.
template<class Draw> int VisibleProjectRows(size_t count, Draw&& draw) {
    const auto& m = HubTheme::metrics();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{0, HubTheme::px(m.project_card_gap)});
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(std::min(count, size_t(std::numeric_limits<int>::max()))),
        HubTheme::px(m.project_card_height + m.project_card_gap));
    int submitted = 0;
    while (clipper.Step()) for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index) {
        draw(static_cast<size_t>(index)); ++submitted;
    }
    ImGui::PopStyleVar();
    return submitted;
}
} // namespace sentwin::hub::widgets

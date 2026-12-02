#include "HubDiscussionPage.h"
#include "HubWidgets.h"

namespace sentwin::hub {
HubDiscussionGeometry draw_discussion_content(HubLanguage language) {
    const auto text = [language](HubTextId id) { return HubLocalizationCatalog::text(language, id).data(); };
    const auto& m = HubTheme::metrics();
    HubDiscussionGeometry result;
    widgets::PageHeader(text(HubTextId::Discussion), text(HubTextId::DiscussionSubtitle));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, HubTheme::px(m.discussion_hero_padding));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{HubTheme::px(m.discussion_brand_gap), HubTheme::px(m.discussion_copy_gap)});
    ImGui::PushStyleColor(ImGuiCol_ChildBg, HubTheme::palette().surface);
    ImGui::BeginChild("##DiscussionHero", {0, 0},
        ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysAutoResize | ImGuiChildFlags_AlwaysUseWindowPadding,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const float width = ImGui::GetContentRegionAvail().x;
    result.stacked = width < HubTheme::px(m.discussion_brand_width + m.discussion_brand_gap + m.discussion_copy_min_width);
    // SenTwin text, not Infernux's branded glyph or external image.
    ImGui::BeginGroup();
    widgets::Text("SenTwin", HubTextRole::Brand);
    ImGui::Dummy({HubTheme::px(m.discussion_brand_width), 0});
    ImGui::EndGroup();
    if (!result.stacked) ImGui::SameLine();
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);
    widgets::Text(text(HubTextId::DiscussionBrand), HubTextRole::Caption, true);
    widgets::Text(text(HubTextId::DiscussionHeading), HubTextRole::SectionTitle, true);
    widgets::Text(text(HubTextId::DiscussionUnavailableDescription), HubTextRole::CardPath, true);
    widgets::StatusBadge(text(HubTextId::DiscussionUnavailable), widgets::BadgeKind::Neutral);
    // This informational region reserves the future destination's place, not a fake button.
    widgets::Text(text(HubTextId::DiscussionLinkPending), HubTextRole::CardPath, true);
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    ImGui::EndChild();
    result.hero_min = ImGui::GetItemRectMin(); result.hero_max = ImGui::GetItemRectMax();
    ImGui::PopStyleColor(); ImGui::PopStyleVar(2);
    return result;
}
}

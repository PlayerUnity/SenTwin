#include "HubSettingsPage.h"
#include "HubWidgets.h"
#include "HubProjectCard.h"
#include "../core/Utf8Path.h"
#include <algorithm>

namespace sentwin::hub {
namespace {
void section_title(const char* title) {
    const auto at = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled({at.x, at.y + HubTheme::px(3)}, {at.x + HubTheme::px(3), at.y + HubTheme::px(17)}, ImGui::ColorConvertFloat4ToU32(HubTheme::palette().accent), HubTheme::px(1));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + HubTheme::px(9));
    widgets::Text(title, HubTextRole::SectionTitle);
}
template<class Draw> void control_row(const char* title, const char* description, float control_width, Draw&& draw_control) {
    const auto origin = ImGui::GetCursorPos();
    const float available = ImGui::GetContentRegionAvail().x;
    const float gap = HubTheme::px(HubTheme::metrics().settings_card_spacing);
    const bool stacked = available < control_width + HubTheme::px(HubTheme::metrics().projects_title_min_width) + gap;
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(origin.x + (stacked ? available : available - control_width - gap));
    section_title(title);
    widgets::Text(description, HubTextRole::CardPath, true);
    ImGui::PopTextWrapPos(); ImGui::EndGroup();
    const float label_bottom = ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y;
    ImGui::SetCursorPos({stacked ? origin.x : origin.x + available - control_width,
        stacked ? label_bottom + gap : origin.y});
    ImGui::SetNextItemWidth(std::min(control_width, available));
    draw_control();
    const float control_bottom = ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y;
    ImGui::SetCursorPos({origin.x, std::max(label_bottom, control_bottom)});
    ImGui::Dummy({0, 0});
}
void settings_path(const std::filesystem::path& path) {
    const auto value = core::path_to_utf8(path);
    ImGui::PushFont(nullptr, HubTheme::px(HubTheme::text_style(HubTextRole::CardPath, HubTheme::dark()).size));
    const auto display = widgets::ProjectCardEllipsis(value, ImGui::GetContentRegionAvail().x);
    widgets::Text(display.c_str(), HubTextRole::CardPath);
    ImGui::PopFont();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", value.c_str());
}
// Content-sized table rows keep wheel scrolling on the page itself.
class SettingsCard {
public:
    explicit SettingsCard(const char* id, bool inner = false) {
        const auto& m = HubTheme::metrics();
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, HubTheme::px(inner ? ImVec2{18, 14} : ImVec2{12, 12}));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{HubTheme::px(m.settings_card_spacing), HubTheme::px(m.settings_label_gap)});
        ImGui::BeginTable(id, 1, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_PadOuterX);
        ImGui::TableNextRow(); ImGui::TableNextColumn();
        ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ImGui::ColorConvertFloat4ToU32(inner ? HubTheme::palette().input : HubTheme::palette().surface));
    }
    ~SettingsCard() { ImGui::EndTable(); ImGui::PopStyleVar(2); }
};
}
HubSettingsPageGeometry draw_settings_content(const HubUiFrame& frame, HubUiActions& actions, HubLanguage language) {
    const bool zh = language == HubLanguage::ZhCN;
    const auto tr = [&](HubTextId id) { return HubLocalizationCatalog::text(language, id).data(); };
    const auto& m = HubTheme::metrics();
    HubSettingsPageGeometry geometry;
    ImGui::PushFont(nullptr, HubTheme::px(HubTheme::text_style(HubTextRole::Body, HubTheme::dark()).size));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{HubTheme::px(m.settings_card_spacing), HubTheme::px(m.settings_gap)});
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, HubTheme::px(ImVec2{12, 10}));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, HubTheme::px(1));
    {
        SettingsCard header("##SettingsHeading", false);
        widgets::Text(tr(HubTextId::Settings), HubTextRole::PageTitle);
        widgets::Text(tr(HubTextId::HubPreferencesUpdatesAndProjectIndependentInformation), HubTextRole::Subtitle, true);
    }
    {
        SettingsCard card("##LanguageSettings");
        {
            SettingsCard row("##LanguageRow", true);
            control_row(tr(HubTextId::Language), tr(HubTextId::ChooseTheSenTwinHubInterfaceLanguage), HubTheme::px(m.settings_language_width), [&] {
                if (widgets::BeginCombo("##Language", frame.language == "en" ? "English" : "简体中文")) {
                    if (ImGui::Selectable("简体中文", frame.language == "zh")) actions.language = "zh";
                    if (ImGui::Selectable("English", frame.language == "en")) actions.language = "en";
                    ImGui::EndCombo();
                }
            });
            widgets::Text(zh ? "语言切换将在下一帧生效。" : "Language changes apply on the next frame.", HubTextRole::Caption, true);
        }
        {
            SettingsCard row("##AppearanceRow", true);
            control_row(zh ? "外观" : "Appearance", zh ? "切换 Hub 的深色或浅色主题。" : "Switch between the dark and light Hub themes.", HubTheme::px(m.settings_theme_width), [&] {
                if (widgets::BeginCombo("##Theme", frame.dark_theme ? (zh ? "深色" : "Dark") : (zh ? "浅色" : "Light"))) {
                    if (ImGui::Selectable(zh ? "深色" : "Dark", frame.dark_theme)) actions.dark_theme = true;
                    if (ImGui::Selectable(zh ? "浅色" : "Light", !frame.dark_theme)) actions.dark_theme = false;
                    ImGui::EndCombo();
                }
                geometry.theme_min = ImGui::GetItemRectMin(); geometry.theme_max = ImGui::GetItemRectMax();
            });
        }
    }
    {
        SettingsCard card("##EditorSettings");
        {
            SettingsCard row("##RuntimeRow", true);
            control_row(zh ? "Editor 运行环境" : "Editor Runtime Environment", tr(HubTextId::ManagedEditorInstallationDirectoryReadOnly), HubTheme::px(110), [&] {
                if (widgets::ProjectActionButton(tr(HubTextId::Open), HubButtonKind::Primary, 0, true, HubTheme::px(ImVec2{88, 36}))) actions.open_editors_root_requested = true;
            });
            settings_path(frame.editors_root);
        }
        {
            SettingsCard row("##ScanRow", true);
            control_row(tr(HubTextId::AutomaticScan), tr(HubTextId::ScanManagedEditorsRootWhenHubStarts), HubTheme::px(190), [&] {
                bool enabled = frame.automatic_editor_scan;
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, HubTheme::px(ImVec2{3, 3}));
                if (widgets::Checkbox(tr(HubTextId::Enabled), &enabled)) actions.automatic_editor_scan = enabled;
                ImGui::PopStyleVar();
                ImGui::SameLine();
                if (widgets::ProjectActionButton(tr(HubTextId::Rescan), HubButtonKind::Secondary, 3, true, HubTheme::px(ImVec2{100, 36}))) actions.rescan_editors_requested = true;
            });
        }
        {
            SettingsCard row("##RegistryRow", true);
            section_title(tr(HubTextId::InstallationRegistry));
            widgets::Text(tr(HubTextId::PersistentEditorInstallationRecords), HubTextRole::CardPath, true);
            settings_path(frame.editor_registry_file);
            if (frame.development_editor_available) {
                widgets::Text(tr(HubTextId::DevelopmentEditor), HubTextRole::FieldLabel);
                widgets::Text(tr(HubTextId::ATemporaryDevelopmentEditorCandidateIsActive), HubTextRole::CardPath, true);
                widgets::StatusBadge(tr(HubTextId::DevelopmentMode), widgets::BadgeKind::Active);
        }
        }
    }
    {
        SettingsCard card("##UpdateInformation");
        SettingsCard row("##UpdateRow", true);
        section_title(tr(HubTextId::HubUpdate));
        widgets::Text(zh ? "尚未支持 Hub 在线更新。请使用正式发布包更新。" : "Hub online updates are not supported yet. Use an official release package.", HubTextRole::CardPath, true);
        // Deliberately no update button: SenTwin has no online Hub update service.
    }
    {
        SettingsCard card("##AboutSettings");
        SettingsCard row("##AboutRow", true);
        section_title(tr(HubTextId::AboutSenTwinHub));
        widgets::Text(tr(HubTextId::LocalProjectManagementAndEditorLauncherFor), HubTextRole::CardPath, true);
        ImGui::Text(tr(HubTextId::HubVersionValue), frame.hub_version.c_str());
        widgets::Text(zh ? "当前 Editor" : "Current Editor", HubTextRole::FieldLabel);
        settings_path(frame.editor_executable);
    }
    ImGui::PopStyleVar(3); ImGui::PopFont();
    return geometry;
}
} // namespace sentwin::hub

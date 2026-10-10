#include "HubSettingsPage.h"
#include "HubWidgets.h"
#include "HubProjectCard.h"
#include "../core/Utf8Path.h"
#include <algorithm>

namespace nexus::hub {
namespace {
template<class Draw> void control_row(const char* title, const char* description, float control_width, Draw&& draw_control) {
    const auto origin = ImGui::GetCursorPos();
    const float available = ImGui::GetContentRegionAvail().x;
    const float gap = HubTheme::px(HubTheme::metrics().settings_card_spacing);
    const bool stacked = available < control_width + HubTheme::px(HubTheme::metrics().projects_title_min_width) + gap;
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(origin.x + (stacked ? available : available - control_width - gap));
    widgets::Text(title, HubTextRole::SectionTitle);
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
// Content-sized surfaces avoid clipped text and nested scrollbars at narrow widths.
class SettingsCard {
public:
    explicit SettingsCard(const char* id) {
        const auto& m = HubTheme::metrics();
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, HubTheme::px(m.settings_card_padding));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{HubTheme::px(m.settings_card_spacing), HubTheme::px(m.settings_label_gap)});
        ImGui::PushStyleColor(ImGuiCol_ChildBg, HubTheme::palette().surface);
        ImGui::BeginChild(id, {0, 0}, ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysAutoResize | ImGuiChildFlags_AlwaysUseWindowPadding,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    }
    ~SettingsCard() { ImGui::EndChild(); ImGui::PopStyleColor(); ImGui::PopStyleVar(2); }
};
}
HubSettingsPageGeometry draw_settings_content(const HubUiFrame& frame, HubUiActions& actions, HubLanguage language) {
    const bool zh = language == HubLanguage::ZhCN;
    const auto tr = [&](HubTextId id) { return HubLocalizationCatalog::text(language, id).data(); };
    const auto& m = HubTheme::metrics();
    HubSettingsPageGeometry geometry;
    ImGui::PushFont(nullptr, HubTheme::px(HubTheme::text_style(HubTextRole::Body, HubTheme::dark()).size));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{HubTheme::px(m.settings_card_spacing), HubTheme::px(m.settings_gap)});
    widgets::Text(tr(HubTextId::Settings), HubTextRole::PageTitle);
    widgets::Text(tr(HubTextId::HubPreferencesUpdatesAndProjectIndependentInformation), HubTextRole::Subtitle, true);
    {
        SettingsCard card("##LanguageSettings");
        control_row(tr(HubTextId::Language), tr(HubTextId::ChooseTheNexusHubInterfaceLanguage), HubTheme::px(m.settings_language_width), [&] {
            if (ImGui::BeginCombo("##Language", frame.language == "en" ? "English" : "简体中文")) {
                if (ImGui::Selectable("简体中文", frame.language == "zh")) actions.language = "zh";
                if (ImGui::Selectable("English", frame.language == "en")) actions.language = "en";
                ImGui::EndCombo();
            }
        });
        widgets::Text(zh ? "语言切换将在下一帧生效。" : "Language changes apply on the next frame.", HubTextRole::Caption, true);
    }
    {
        SettingsCard card("##AppearanceSettings");
        control_row(zh ? "外观" : "Appearance", zh ? "切换 Hub 的深色或浅色主题。" : "Switch between the dark and light Hub themes.", HubTheme::px(m.settings_theme_width), [&] {
            if (ImGui::BeginCombo("##Theme", frame.dark_theme ? (zh ? "深色" : "Dark") : (zh ? "浅色" : "Light"))) {
                if (ImGui::Selectable(zh ? "深色" : "Dark", frame.dark_theme)) actions.dark_theme = true;
                if (ImGui::Selectable(zh ? "浅色" : "Light", !frame.dark_theme)) actions.dark_theme = false;
                ImGui::EndCombo();
            }
            geometry.theme_min = ImGui::GetItemRectMin(); geometry.theme_max = ImGui::GetItemRectMax();
        });
    }
    {
        SettingsCard card("##EditorSettings");
        widgets::Text(zh ? "Editor 安装" : "Editor Installations", HubTextRole::SectionTitle);
        widgets::Text(tr(HubTextId::ManagedEditorInstallationDirectoryReadOnly), HubTextRole::CardPath, true);
        settings_path(frame.editors_root);
        if (widgets::NormalButton(tr(HubTextId::Open))) actions.open_editors_root_requested = true;
        ImGui::Separator();
        widgets::Text(tr(HubTextId::AutomaticScan), HubTextRole::FieldLabel);
        widgets::Text(tr(HubTextId::ScanManagedEditorsRootWhenHubStarts), HubTextRole::CardPath, true);
        bool enabled = frame.automatic_editor_scan;
        if (ImGui::Checkbox(tr(HubTextId::Enabled), &enabled)) actions.automatic_editor_scan = enabled;
        widgets::ButtonContinuation(tr(HubTextId::Rescan));
        if (widgets::NormalButton(tr(HubTextId::Rescan))) actions.rescan_editors_requested = true;
        ImGui::Separator();
        widgets::Text(tr(HubTextId::InstallationRegistry), HubTextRole::FieldLabel);
        widgets::Text(tr(HubTextId::PersistentEditorInstallationRecords), HubTextRole::CardPath, true);
        settings_path(frame.editor_registry_file);
        if (frame.development_editor_available) {
            widgets::Text(tr(HubTextId::DevelopmentEditor), HubTextRole::FieldLabel);
            widgets::Text(tr(HubTextId::ATemporaryDevelopmentEditorCandidateIsActive), HubTextRole::CardPath, true);
            widgets::StatusBadge(tr(HubTextId::DevelopmentMode), widgets::BadgeKind::Active);
        }
    }
    {
        SettingsCard card("##UpdateInformation");
        widgets::Text(tr(HubTextId::HubUpdate), HubTextRole::SectionTitle);
        widgets::Text(zh ? "尚未支持 Hub 在线更新。请使用正式发布包更新。" : "Hub online updates are not supported yet. Use an official release package.", HubTextRole::CardPath, true);
        // Deliberately no update button: Nexus has no online Hub update service.
    }
    {
        SettingsCard card("##AboutSettings");
        widgets::Text(tr(HubTextId::AboutNexusHub), HubTextRole::SectionTitle);
        widgets::Text(tr(HubTextId::LocalProjectManagementAndEditorLauncherFor), HubTextRole::CardPath, true);
        ImGui::Text(tr(HubTextId::HubVersionValue), frame.hub_version.c_str());
        widgets::Text(zh ? "当前 Editor" : "Current Editor", HubTextRole::FieldLabel);
        settings_path(frame.editor_executable);
    }
    ImGui::PopStyleVar(); ImGui::PopFont();
    return geometry;
}
} // namespace nexus::hub

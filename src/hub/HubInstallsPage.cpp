#include "HubInstallsPage.h"
#include "HubWidgets.h"
#include "HubProjectCard.h"
#include "../core/Utf8Path.h"
#include <algorithm>
#include <limits>

namespace sentwin::hub {
namespace {
void clipped_text(const char* text, HubTextRole role, float width) {
    ImGui::PushFont(nullptr, HubTheme::px(HubTheme::text_style(role, HubTheme::dark()).size));
    const auto display = widgets::ProjectCardEllipsis(text, width);
    ImGui::TextUnformatted(display.c_str());
    ImGui::PopFont();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text);
}
bool install_task(const HubTaskViewModel& task) {
    return task.type == HubTaskType::EditorInstall || task.type == HubTaskType::EditorUninstall;
}
}
HubInstallsPageStats draw_installs_content(const HubUiFrame& frame, HubUiActions& actions, HubLanguage language) {
    HubInstallsPageStats stats;
    const bool zh = language == HubLanguage::ZhCN;
    const auto tr = [&](HubTextId id) { return HubLocalizationCatalog::text(language, id).data(); };
    const auto& m = HubTheme::metrics();
    const float gap = HubTheme::px(m.create_chooser_gap);
    ImGui::PushFont(nullptr, HubTheme::px(HubTheme::text_style(HubTextRole::Body, HubTheme::dark()).size));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{gap, HubTheme::px(m.projects_title_gap)});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, HubTheme::px(ImVec2{18, 20}));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, HubTheme::palette().surface);
    ImGui::BeginChild("##InstallsHeading", {0, 0}, ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysAutoResize | ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleColor(); ImGui::PopStyleVar();
    const auto origin = ImGui::GetCursorPos();
    const float available = ImGui::GetContentRegionAvail().x;
    const float locate = std::max(HubTheme::px(128), ImGui::CalcTextSize(tr(HubTextId::LocateEditor)).x + HubTheme::px(42));
    const float install = std::max(HubTheme::px(128), ImGui::CalcTextSize(tr(HubTextId::InstallLocalZIP)).x + HubTheme::px(42));
    const float actions_width = locate + install + gap;
    const bool stacked = available < actions_width + HubTheme::px(m.projects_title_min_width + m.section_gap);
    ImGui::SetCursorPosX(origin.x + HubTheme::px(m.install_header_left));
    ImGui::BeginGroup();
    widgets::Text(tr(HubTextId::Installs), HubTextRole::PageTitle);
    ImGui::PushTextWrapPos(origin.x + (stacked ? available : available - actions_width - HubTheme::px(m.section_gap)));
    widgets::Text(zh ? "管理 Editor 安装和运行环境。" : "Editor installations and runtime environment.", HubTextRole::Subtitle, true);
    ImGui::PopTextWrapPos(); ImGui::EndGroup();
    const float title_bottom = ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y;
    ImGui::SetCursorPos({origin.x + std::max(0.0f, available - actions_width), stacked ? title_bottom + gap : origin.y});
    if (widgets::ProjectActionButton(tr(HubTextId::InstallLocalZIP), HubButtonKind::Primary, 4, true, {install, HubTheme::px(36)})) actions.install_editor_package_requested = true;
    stats.install_min = ImGui::GetItemRectMin(); stats.install_max = ImGui::GetItemRectMax();
    ImGui::SameLine(0, gap);
    if (widgets::ProjectActionButton(tr(HubTextId::LocateEditor), HubButtonKind::Secondary, 4, true, {locate, HubTheme::px(36)})) actions.locate_editor_requested = true;
    stats.locate_min = ImGui::GetItemRectMin(); stats.locate_max = ImGui::GetItemRectMax();
    const float buttons_bottom = std::max(stats.install_max.y, stats.locate_max.y) - ImGui::GetWindowPos().y;
    ImGui::SetCursorPos({origin.x, std::max(title_bottom, buttons_bottom)});
    ImGui::Dummy({0, 0});
    ImGui::EndChild();
    ImGui::Dummy({0, HubTheme::px(6)});
    ImGui::PopStyleVar();
    int task_rows = 0;
    if (frame.tasks) for (const auto& task : *frame.tasks) if (install_task(task)) {
        if (task.state == HubTaskState::Running || task.state == HubTaskState::Queued) { ++stats.active_install_tasks; ++task_rows; }
        else if (task.state == HubTaskState::Failed) ++task_rows;
    }
    const float environment_height = HubTheme::px(m.install_environment_height + std::min(2, task_rows) * m.install_task_height);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, HubTheme::px(m.install_environment_padding));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, HubTheme::palette().surface);
    ImGui::BeginChild("##EditorEnvironment", {0, environment_height}, ImGuiChildFlags_AlwaysUseWindowPadding,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor(); ImGui::PopStyleVar();
    widgets::Text(zh ? "Editor 运行环境" : "Editor Runtime Environment", HubTextRole::CardName);
    size_t valid = 0;
    if (frame.editor_installations) for (const auto& value : *frame.editor_installations) valid += value.validation_state == EditorInstallationValidationState::Valid;
    const auto editor_count = std::string(zh ? "可用 Editor 安装：" : "Available Editors: ") + std::to_string(valid);
    const auto task_count = std::string(zh ? "安装/卸载任务：" : "Install/uninstall tasks: ") + std::to_string(stats.active_install_tasks);
    widgets::StatusBadge(editor_count.c_str(), widgets::BadgeKind::Active);
    ImGui::SameLine(); widgets::StatusBadge(task_count.c_str(), widgets::BadgeKind::Active);
    const auto root = core::path_to_utf8(frame.editors_root);
    const auto registry = core::path_to_utf8(frame.editor_registry_file);
    clipped_text(root.c_str(), HubTextRole::CardPath, ImGui::GetContentRegionAvail().x);
    clipped_text(registry.c_str(), HubTextRole::Caption, ImGui::GetContentRegionAvail().x);
    if (frame.tasks) {
        int shown = 0;
        for (int pass = 0; pass < 2; ++pass) for (const auto& task : *frame.tasks) {
            if ((task.state == HubTaskState::Failed) != (pass == 1)) continue;
            if (!install_task(task) || (task.state != HubTaskState::Running && task.state != HubTaskState::Queued && task.state != HubTaskState::Failed) || shown >= 2) continue;
            ++shown;
            ImGui::PushID(static_cast<int>(task.task_id));
            widgets::StatusBadge(task.display_name.c_str(), task.state == HubTaskState::Failed ? widgets::BadgeKind::Error : widgets::BadgeKind::Active);
            if (task.state == HubTaskState::Failed) clipped_text(task.error.c_str(), HubTextRole::Caption, ImGui::GetContentRegionAvail().x);
            else ImGui::ProgressBar(task.progress, {-1, HubTheme::px(m.install_progress_height)});
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    ImGui::Dummy({0, HubTheme::px(6)});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, HubTheme::px(ImVec2{18, 18}));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, HubTheme::palette().surface);
    const float list_height = HubTheme::px(80 + m.install_card_height * std::max(size_t(1), frame.editor_installations ? frame.editor_installations->size() : size_t(0)));
    ImGui::BeginChild("##InstalledVersionsSurface", {0, std::min(ImGui::GetContentRegionAvail().y, list_height)}, ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleColor(); ImGui::PopStyleVar();
    const auto heading = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled({heading.x, heading.y + HubTheme::px(3)}, {heading.x + HubTheme::px(3), heading.y + HubTheme::px(17)}, ImGui::ColorConvertFloat4ToU32(HubTheme::palette().accent));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + HubTheme::px(8));
    widgets::Text(tr(HubTextId::InstalledVersions), HubTextRole::SectionTitle);
    ImGui::BeginChild("##InstalledVersionList", {0, 0}, false);
    if (!frame.editor_installations || frame.editor_installations->empty()) {
        widgets::EmptyState(tr(HubTextId::NoEditorInstallationsFound), tr(HubTextId::InstallOrLocateSenTwinEditorBeforeOpening));
    } else {
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{0, HubTheme::px(m.install_row_gap)});
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(std::min(frame.editor_installations->size(), size_t(std::numeric_limits<int>::max()))), HubTheme::px(m.install_card_height + m.install_row_gap));
        while (clipper.Step()) for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index) {
            ++stats.drawn_rows;
            const auto& editor = (*frame.editor_installations)[index];
            ImGui::PushID(editor.editor_id.c_str());
            const auto row = ImGui::GetCursorScreenPos();
            const float width = std::max(1.0f, ImGui::GetContentRegionAvail().x - HubTheme::px(5));
            const float height = HubTheme::px(m.install_card_height), column_gap = HubTheme::px(m.install_column_gap);
            const auto menu = HubTheme::px(ImVec2{82, 30});
            const float menu_x = row.x + width - HubTheme::px(m.install_row_padding.x) - menu.x;
            ImGui::InvisibleButton("##VersionBody", {std::max(1.0f, menu_x - column_gap - row.x), height}, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
            const bool body_hover = ImGui::IsItemHovered();
            if (body_hover && ImGui::IsMouseClicked(0)) actions.selected_editor_installation_id = editor.editor_id;
            bool popup = body_hover && ImGui::IsMouseClicked(1);
            const bool selected = editor.editor_id == frame.selected_editor_installation_id;
            const auto surface = HubTheme::card_style(widgets::SurfaceState(true, selected, body_hover, ImGui::IsMouseDown(0)), HubTheme::dark());
            auto* draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(row, {row.x + width, row.y + height}, ImGui::ColorConvertFloat4ToU32(!selected && !body_hover && HubTheme::dark() ? HubTheme::palette().input : surface.background), 0);
            draw->AddLine({row.x, row.y + height}, {row.x + width, row.y + height}, ImGui::ColorConvertFloat4ToU32(HubTheme::palette().surface_hover));
            const float state_x = menu_x - column_gap - HubTheme::px(m.install_state_width);
            const float version_x = row.x + HubTheme::px(m.install_row_padding.x);
            const float info_x = version_x + HubTheme::px(m.install_version_width) + column_gap;
            const float info_width = std::max(1.0f, state_x - column_gap - info_x);
            const float text_y = row.y + (height - HubTheme::px(13)) * 0.5f;
            ImGui::SetCursorScreenPos({version_x, text_y});
            clipped_text(editor.version.empty() ? tr(HubTextId::NotDeclared) : editor.version.c_str(), HubTextRole::CardName, HubTheme::px(m.install_version_width));
            const auto details = editor.platform + " / " + editor.architecture + " / " + std::to_string(editor.installed_bytes / (1024 * 1024)) + " MB";
            const float details_width = std::min(HubTheme::px(160), info_width * 0.42f);
            ImGui::SetCursorScreenPos({info_x, text_y});
            clipped_text(details.c_str(), HubTextRole::CardPath, details_width);
            const auto path = core::path_to_utf8(editor.installation_root);
            ImGui::SetCursorScreenPos({info_x + details_width + column_gap, text_y});
            ImGui::PushStyleColor(ImGuiCol_Text, HubTheme::dark() ? ImVec4{0.70f,0.83f,1.0f,1} : HubTheme::palette().text_secondary);
            clipped_text(path.c_str(), HubTextRole::CardPath, std::max(1.0f, info_width - details_width - column_gap));
            ImGui::PopStyleColor();
            const auto state = installation_display_state(editor.validation_state);
            const char* state_text = state == HubInstallationDisplayState::Available ? tr(HubTextId::Valid) : state == HubInstallationDisplayState::Pending ? tr(HubTextId::PendingValidation) : state == HubInstallationDisplayState::Missing ? tr(HubTextId::Missing) : (zh ? "损坏" : "Damaged");
            const auto state_color = state == HubInstallationDisplayState::Available ? HubTheme::palette().success : state == HubInstallationDisplayState::Damaged ? HubTheme::palette().danger : state == HubInstallationDisplayState::Missing ? HubTheme::palette().warning : HubTheme::palette().text_muted;
            draw->AddCircleFilled({state_x - column_gap * 0.5f, row.y + height * 0.5f}, HubTheme::px(m.border_width * 2), ImGui::ColorConvertFloat4ToU32(state_color));
            ImGui::SetCursorScreenPos({state_x, row.y + (height - ImGui::GetTextLineHeight()) * 0.5f});
            ImGui::PushStyleColor(ImGuiCol_Text, state_color);
            clipped_text(state_text, HubTextRole::Caption, HubTheme::px(m.install_state_width));
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered() && !editor.error_message.empty()) ImGui::SetTooltip("%s", editor.error_message.c_str());
            ImGui::SetCursorScreenPos({menu_x, row.y + (height - menu.y) * 0.5f});
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{0, 0});
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, HubTheme::px(1));
            if (widgets::ProjectActionButton(zh ? "管理" : "Manage", HubButtonKind::Secondary, 6, true, menu)) popup = true;
            ImGui::PopStyleVar(2);
            if (popup) { actions.selected_editor_installation_id = editor.editor_id; ImGui::OpenPopup("VersionActions"); }
            if (ImGui::BeginPopup("VersionActions")) {
                if (ImGui::MenuItem(tr(HubTextId::ShowInExplorer))) actions.show_editor_installation_id = editor.editor_id;
                if (ImGui::MenuItem(tr(HubTextId::CopyPath))) actions.copy_editor_installation_path_id = editor.editor_id;
                if (editor.development_candidate && ImGui::MenuItem(tr(HubTextId::RegisterDevelopment))) actions.register_development_editor_installation_id = editor.editor_id;
                ImGui::Separator();
                if (ImGui::MenuItem(tr(HubTextId::RemoveFromList))) actions.remove_editor_installation_id = editor.editor_id;
                if (editor.managed_installation && ImGui::MenuItem(tr(HubTextId::Uninstall))) actions.uninstall_editor_installation_id = editor.editor_id;
                ImGui::EndPopup();
            }
            ImGui::SetCursorScreenPos(row); ImGui::Dummy({width, height}); ImGui::PopID();
        }
        ImGui::PopStyleVar();
    }
    ImGui::EndChild(); ImGui::EndChild(); ImGui::PopFont();
    return stats;
}
} // namespace sentwin::hub

#include "HubIcons.h"
#include "HubCreateProjectForm.h"
#include "HubWidgets.h"
#include "../core/Utf8Path.h"
#include <algorithm>

namespace sentwin::hub {
HubCreateProjectFormGeometry draw_create_project_form(const HubUiFrame& frame,
    HubUiActions& actions, char* name, size_t capacity, HubLanguage language) {
    const auto& data = frame.create_project;
    const auto& m = HubTheme::metrics();
    const auto tr = [&](HubTextId id) { return HubLocalizationCatalog::text(language, id).data(); };
    const bool zh = language == HubLanguage::ZhCN;
    ImGui::PushFont(nullptr, HubTheme::px(14));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{HubTheme::px(m.create_chooser_gap), HubTheme::px(m.create_header_gap)});
    ImGui::PushFont(nullptr, HubTheme::px(18));
    ImGui::PushStyleColor(ImGuiCol_Text, HubTheme::palette().accent);
    ImGui::TextUnformatted(zh ? "创建项目" : "Create Project");
    ImGui::PopStyleColor(); ImGui::PopFont();
    ImGui::SameLine(ImGui::GetContentRegionMax().x - HubTheme::px(20));
    ImGui::BeginDisabled(data.task_running);
    const auto close = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("##CloseCreate", HubTheme::px(ImVec2{20, 20}))) actions.close_create_project_requested = true;
    auto* draw = ImGui::GetWindowDrawList();
    const auto ink = ImGui::ColorConvertFloat4ToU32(HubTheme::palette().text_muted);
    DrawHubIcon(draw, HubIcon::Close, {close.x + HubTheme::px(1), close.y + HubTheme::px(1)}, HubTheme::px(ImVec2{18, 18}), ink);
    ImGui::EndDisabled();
    ImGui::Dummy({0, HubTheme::px(8)});
    widgets::Text(zh ? "创建新项目" : "Create New Project", HubTextRole::DialogTitle);
    widgets::Text(zh ? "设置模板、项目名称、保存位置和 Editor 版本。" : "Set the template, project name, location and Editor version.", HubTextRole::Subtitle, true);
    ImGui::Dummy({0, HubTheme::px(m.dialog_footer_gap - m.create_header_gap)});
    const float footer = HubTheme::px(m.dialog_button_size.y + m.dialog_footer_gap);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, HubTheme::px(m.create_form_padding));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, HubTheme::palette().surface);
    ImGui::BeginChild("##CreateForm", {0, std::max(HubTheme::px(80), ImGui::GetContentRegionAvail().y - footer)},
        ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleColor(); ImGui::PopStyleVar();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{HubTheme::px(m.create_chooser_gap), HubTheme::px(m.create_field_gap)});
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, HubTheme::px(1));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{HubTheme::px(m.frame_padding.x), (HubTheme::px(m.input_height) - ImGui::GetFontSize()) * 0.5f});
    const auto label = [&](const char* text) {
        widgets::Text(text, HubTextRole::FieldLabel);
        const auto at = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddCircleFilled({at.x - HubTheme::px(9), at.y + HubTheme::px(m.input_height * 0.5f)}, HubTheme::px(2), ImGui::ColorConvertFloat4ToU32(HubTheme::palette().danger));
        ImGui::SetNextItemWidth(-1);
    };
    const auto error = [&](HubCreateProjectField field) {
        if (!data.task_running && data.validation_field == field && !data.validation_message.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, data.can_create && field == HubCreateProjectField::Name ? HubTheme::palette().warning : HubTheme::palette().danger);
            ImGui::TextWrapped("%s", data.validation_message.c_str()); ImGui::PopStyleColor();
        }
    };
    const auto gap = [&] { ImGui::Dummy({0, HubTheme::px(std::max(0.0f, m.create_form_gap - 2 * m.create_field_gap))}); };
    ImGui::BeginDisabled(data.task_running);
    label(zh ? "项目名称" : "Project Name");
    if (ImGui::InputTextWithHint("##CreateProjectName", zh ? "输入项目名称" : "Enter a project name", name, capacity)) actions.create_project_name = std::string(name);
    error(HubCreateProjectField::Name); gap();
    label(zh ? "项目保存位置" : "Project Location");
    const auto parent = core::path_to_utf8(data.parent_directory);
    const float browse = HubTheme::px(m.create_browse_width);
    ImGui::SetNextItemWidth(std::max(1.0f, ImGui::GetContentRegionAvail().x - browse - HubTheme::px(m.create_chooser_gap)));
    // Read-only input retains horizontal scrolling/copying of long UTF-8 paths.
    std::string parent_buffer = parent;
    parent_buffer.push_back('\0');
    ImGui::InputText("##CreateParent", parent_buffer.data(), parent_buffer.size(), ImGuiInputTextFlags_ReadOnly);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", parent.c_str());
    ImGui::SameLine();
    if (widgets::ProjectActionButton(tr(HubTextId::Browse), HubButtonKind::Primary, -1, true, {browse, HubTheme::px(m.input_height)})) actions.browse_project_parent_requested = true;
    error(HubCreateProjectField::ParentDirectory); gap();
    label(tr(HubTextId::EditorVersion));
    const auto editor = std::find_if(data.available_editors.begin(), data.available_editors.end(), [&](const auto& value) { return value.editor_id == data.editor_installation_id; });
    const std::string editor_label = editor == data.available_editors.end() ? tr(HubTextId::NoAvailableEditor) : editor->version + " / " + editor->platform + " / " + editor->architecture;
    if (widgets::BeginCombo("##CreateProjectEditor", editor_label.c_str())) {
        for (const auto& value : data.available_editors) {
            ImGui::PushID(value.editor_id.c_str());
            const std::string text = value.version + " / " + value.platform + " / " + value.architecture;
            if (ImGui::Selectable(text.c_str(), value.editor_id == data.editor_installation_id)) actions.create_project_editor_installation_id = value.editor_id;
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    error(HubCreateProjectField::Editor);
    if (data.available_editors.empty()) widgets::Text(tr(HubTextId::ImportAValidEditorOnTheInstalls), HubTextRole::Subtitle, true);
    gap(); label(zh ? "项目模板" : "Project Template");
    const ProjectTemplateInfo* selected = nullptr;
    if (frame.project_templates) {
        const auto found = std::find_if(frame.project_templates->begin(), frame.project_templates->end(), [&](const auto& value) { return value.template_id == data.template_name; });
        if (found != frame.project_templates->end()) selected = &*found;
    }
    const auto template_name = [&](const ProjectTemplateInfo& value) {
        return zh && value.template_id == "Empty" ? std::string("空项目") : (value.display_name.empty() ? value.template_id : value.display_name);
    };
    const std::string template_label = selected ? template_name(*selected) : data.template_name;
    if (widgets::BeginCombo("##ProjectTemplate", template_label.c_str())) {
        if (frame.project_templates) for (const auto& value : *frame.project_templates) {
            ImGui::PushID(value.template_id.c_str()); ImGui::BeginDisabled(!value.available);
            if (ImGui::Selectable(template_name(value).c_str(), value.template_id == data.template_name)) actions.create_project_template = value.template_id;
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", value.available ? value.description.c_str() : value.error_message.c_str());
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (selected && selected->available) widgets::Text(selected->description.c_str(), HubTextRole::Caption, true);
    error(HubCreateProjectField::Template); gap();
    widgets::Text(zh ? "最终项目路径" : "Final Project Path", HubTextRole::FieldLabel);
    widgets::Text(core::path_to_utf8(data.project_root).c_str(), HubTextRole::CardPath, true);
    widgets::Text(core::path_to_utf8(data.project_file).c_str(), HubTextRole::CardPath, true);
    error(HubCreateProjectField::General);
    if (data.can_create && data.validation_field == HubCreateProjectField::None) widgets::Text(data.validation_message.c_str(), HubTextRole::Caption, true);
    bool launch = data.launch_editor_after_create;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, HubTheme::px(ImVec2{3, 3}));
    if (widgets::Checkbox(tr(HubTextId::OpenAfterCreate), &launch)) actions.launch_editor_after_create = launch;
    ImGui::PopStyleVar();
    ImGui::EndDisabled();
    if (data.task_running) { widgets::Text(data.task_state.c_str()); ImGui::ProgressBar(data.task_progress, {-1, HubTheme::px(18)}); }
    ImGui::PopStyleVar(3); ImGui::EndChild();
    ImGui::Dummy({0, HubTheme::px(m.dialog_footer_gap - 2 * m.create_header_gap)});
    const float buttons = widgets::ButtonSize(tr(HubTextId::Cancel)).x + widgets::ButtonSize(tr(HubTextId::Create)).x + HubTheme::px(m.create_chooser_gap);
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetContentRegionMax().x - buttons));
    HubCreateProjectFormGeometry geometry;
    if (widgets::DialogButton(tr(HubTextId::Cancel), HubButtonKind::Secondary, !data.task_running)) actions.close_create_project_requested = true;
    geometry.cancel_min = ImGui::GetItemRectMin(); geometry.cancel_max = ImGui::GetItemRectMax();
    ImGui::SameLine();
    // Editing sends a preview request this frame; wait for its validated result before Create.
    const bool pending_edit = actions.create_project_name || actions.create_project_template || actions.create_project_editor_installation_id || actions.browse_project_parent_requested;
    if (widgets::DialogButton(tr(HubTextId::Create), HubButtonKind::Primary, data.can_create && !data.task_running && !pending_edit && editor != data.available_editors.end())) actions.create_project_requested = true;
    geometry.create_min = ImGui::GetItemRectMin(); geometry.create_max = ImGui::GetItemRectMax();
    ImGui::PopStyleVar(); ImGui::PopFont();
    return geometry;
}
} // namespace sentwin::hub

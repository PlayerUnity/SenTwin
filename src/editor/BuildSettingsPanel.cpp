#include "BuildSettingsPanel.h"
#include "EditorI18n.h"
#include "../core/Utf8Path.h"
#include <imgui.h>
#include <algorithm>
#include <optional>

namespace sentwin::editor {
BuildSettingsPanelRequest draw_build_settings_panel(BuildSettingsWindowModel& model,
    BuildSettingsBuildController& build, std::array<char, 1024>& output_path,
    bool& open, bool edits_allowed) {
    namespace ui = i18n;
    BuildSettingsPanelRequest request = BuildSettingsPanelRequest::None;
    ImGui::SetNextWindowSize(ImVec2(780, 450), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(ui::text("Build Settings###BuildSettings"), &open)) {
        ImGui::End();
        return request;
    }
    ImGui::TextUnformatted("Windows x64");
    ImGui::SameLine();
    if (ImGui::Button(ui::text("Reload"))) request = BuildSettingsPanelRequest::Reload;
    const auto& error = model.last_result();
    if (!error.success()) {
        ImGui::TextWrapped("%s", error.message.c_str());
    }
    ImGui::BeginDisabled(!edits_allowed || !model.loaded() || build.active());
    if (ImGui::Button(ui::text("Add Scene..."))) ImGui::OpenPopup("BuildScenePicker");
    ImGui::SameLine();
    if (ImGui::Button(ui::text("Add Open Scene"))) request = BuildSettingsPanelRequest::AddOpenScene;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", ui::text("Untitled Scene must be saved before adding."));
    if (ImGui::BeginPopup("BuildScenePicker")) {
        if (model.available_scenes().empty())
            ImGui::TextUnformatted(ui::text("No saved Scenes in this project."));
        for (const auto& scene : model.available_scenes()) {
            const bool duplicate = std::any_of(model.settings().scenes.begin(), model.settings().scenes.end(),
                [&](const auto& entry) { return entry.asset_uuid == scene.asset_uuid; });
            ImGui::PushID(scene.asset_uuid.c_str());
            const auto path = core::path_to_utf8(scene.relative_path);
            if (ImGui::Selectable(path.c_str(), false, duplicate ? ImGuiSelectableFlags_Disabled : 0)) {
                model.add_scene(scene.asset_uuid);
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopID();
        }
        ImGui::EndPopup();
    }
    enum class Edit { Remove, Up, Down, Enabled, Startup };
    struct Operation { Edit type; std::size_t index; bool enabled = false; };
    std::optional<Operation> operation;
    if (ImGui::BeginTable("BuildSceneList", 5,
            ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupColumn(ui::text("Enabled"), ImGuiTableColumnFlags_WidthFixed, 65);
        ImGui::TableSetupColumn(ui::text("Scene"));
        ImGui::TableSetupColumn(ui::text("Status"), ImGuiTableColumnFlags_WidthFixed, 70);
        ImGui::TableSetupColumn(ui::text("Startup"), ImGuiTableColumnFlags_WidthFixed, 85);
        ImGui::TableSetupColumn(ui::text("Order / Remove"), ImGuiTableColumnFlags_WidthFixed, 160);
        ImGui::TableHeadersRow();
        for (std::size_t i = 0; i < model.settings().scenes.size(); ++i) {
            const auto& scene = model.settings().scenes[i];
            const auto& row = model.rows()[i];
            ImGui::PushID(scene.asset_uuid.c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            bool enabled = scene.enabled;
            if (ImGui::Checkbox("##Enabled", &enabled)) operation = Operation{Edit::Enabled, i, enabled};
            ImGui::TableNextColumn();
            ImGui::Text("%zu. %s", i + 1, row.name.c_str());
            ImGui::TextDisabled("%s", row.path.c_str());
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\nUUID: %s", row.path.c_str(), scene.asset_uuid.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(row.missing ? ui::text("Missing") : ui::text("Ready"));
            ImGui::TableNextColumn();
            const bool startup = scene.asset_uuid == model.settings().startup_scene_uuid;
            ImGui::BeginDisabled(!scene.enabled || row.missing);
            if (ImGui::RadioButton("##Startup", startup)) operation = Operation{Edit::Startup, i};
            ImGui::EndDisabled();
            ImGui::TableNextColumn();
            ImGui::BeginDisabled(i == 0);
            if (ImGui::SmallButton(ui::text("Up"))) operation = Operation{Edit::Up, i};
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(i + 1 == model.settings().scenes.size());
            if (ImGui::SmallButton(ui::text("Down"))) operation = Operation{Edit::Down, i};
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::SmallButton(ui::text("Remove"))) operation = Operation{Edit::Remove, i};
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    // No row references survive a mutation; at most one list edit per frame.
    if (operation) {
        switch (operation->type) {
        case Edit::Remove: model.remove_scene(operation->index); break;
        case Edit::Up: model.move_scene(operation->index, operation->index - 1); break;
        case Edit::Down: model.move_scene(operation->index, operation->index + 1); break;
        case Edit::Enabled: model.set_enabled(operation->index, operation->enabled); break;
        case Edit::Startup: model.set_startup(operation->index); break;
        }
    }
    ImGui::EndDisabled();
    if (model.loaded()) {
        ImGui::Separator();
        ImGui::Text("%s: %s", ui::text("Product"), model.settings().product_name.c_str());
        ImGui::Text("%s: %u x %u", ui::text("Initial Window Size"),
            model.settings().window_width, model.settings().window_height);
        ImGui::TextWrapped("%s", ui::text("Changes are saved automatically. Removing a row does not delete the Scene file."));
    }
    ImGui::Separator();
    ImGui::TextUnformatted(ui::text("Output directory (new, empty path):"));
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##PlayerBuildOutput", output_path.data(), output_path.size());
#ifdef _WIN32
    const bool can_build = edits_allowed && model.loaded() && output_path[0] && !build.active();
#else
    const bool can_build = false;
    ImGui::TextWrapped("%s", ui::locale() == ui::Locale::ChineseSimplified
        ? "当前平台暂不支持导出独立应用，可使用 Play 在编辑器内运行项目。"
        : "Standalone application export is unavailable on this platform. Use Play to run your project in the Editor.");
#endif
    ImGui::BeginDisabled(!can_build);
    if (ImGui::Button(ui::text("Build"))) request = BuildSettingsPanelRequest::Build;
    ImGui::SameLine();
    if (ImGui::Button(ui::text("Build & Run"))) request = BuildSettingsPanelRequest::BuildAndRun;
    ImGui::EndDisabled();
    if (build.active()) {
        const auto progress = build.progress();
        ImGui::SameLine();
        if (ImGui::Button(ui::text("Cancel Build"))) request = BuildSettingsPanelRequest::CancelBuild;
        ImGui::Text("%s — %.0f%% — %.1fs", player_build_stage_name(progress.stage),
            progress.fraction * 100.0f, build.elapsed_seconds());
        ImGui::ProgressBar(progress.fraction, ImVec2(-1, 0));
    } else if (const auto& completion = build.last_completion()) {
        if (completion->result.success())
            ImGui::TextWrapped("%s", ui::text("Build completed successfully."));
        else if (completion->result.status == build::PlayerBuildStatus::Cancelled)
            ImGui::TextWrapped("%s", ui::text("Build cancelled."));
        else
            ImGui::TextWrapped("%s: %s", ui::text("Build failed"), completion->result.message.c_str());
    }
    ImGui::End();
    return request;
}
} // namespace sentwin::editor

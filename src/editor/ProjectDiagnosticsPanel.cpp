#include "ProjectDiagnosticsPanel.h"
#include "EditorI18n.h"
#include "EditorTheme.h"

#include <imgui.h>
#include <utility>

namespace sentwin::editor {

void ProjectDiagnosticsPanel::reset_project() {
    clean_confirmation_scope_.reset();
}

void ProjectDiagnosticsPanel::draw(const DiagnosticsProjectScope& scope,
    const ViewProvider& visible_view, const OperationHandler& operation,
    const DebugOptionsHandler& debug_options) {
    if (!open_) return;
    if (!ImGui::Begin(i18n::window("Project Diagnostics"), &open_)) {
        ImGui::End();
        return;
    }
    const auto view = visible_view();
    if (view.scope != scope) {
        reset_project();
        ImGui::End();
        return;
    }
    auto status = view.status;
    const auto dispatch = [&](DiagnosticsOperationKind kind) {
        if (operation)
            if (auto feedback = operation({scope, kind})) status = std::move(*feedback);
    };

    const auto field = [](const char* label, const std::string& value) {
        ImGui::TextDisabled("%s", label);
        ImGui::SameLine(EditorTheme::px(128.0f));
        ImGui::TextWrapped("%s", value.empty() ? "-" : value.c_str());
    };
    const auto path_field = [&field](
        const char* label, const std::filesystem::path& value) {
        field(label, value.empty() ? std::string{} : value.string());
    };

    ImGui::SeparatorText("Project");
    field("Name", view.project.name);
    field("UUID", view.scope.project_uuid);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Project UUID is read-only and cannot be changed here.");
    path_field("Project File", view.project.project_file);
    path_field("Assets", view.project.assets);
    path_field("Library", view.project.library);
    path_field("Logs", view.project.logs);
    path_field("Temp", view.project.temp);
    path_field("Project Settings", view.project.project_settings);
    path_field("Current Scene", view.project.current_scene);

    ImGui::SeparatorText("Physics");
    auto options = view.physics_debug;
    bool options_changed = ImGui::Checkbox("Scene View Physics Debug Draw", &options.draw);
    if (options.draw) {
        options_changed |= ImGui::Checkbox("Contact Points and Normals", &options.contacts);
        options_changed |= ImGui::Checkbox("Last Raycast", &options.raycast);
        ImGui::TextDisabled("Static: yellow  Dynamic: green  Kinematic: blue");
        ImGui::TextDisabled("Trigger: magenta  Sleeping: dimmed");
    }
    if (options_changed && debug_options) debug_options(options);
    if (!view.physics) {
        ImGui::TextDisabled("PhysicsWorld: not running (Edit Mode shows authoring Colliders)");
    } else {
        const auto& counts = *view.physics;
        ImGui::Text("PhysicsWorld: Ready");
        ImGui::Text("Bodies: %zu  Static: %zu  Dynamic: %zu  Kinematic: %zu",
            counts.bodies, counts.statics, counts.dynamics, counts.kinematics);
        ImGui::Text("Sleeping: %zu  Contact Pairs: %zu",
            counts.sleeping, counts.contact_pairs);
        ImGui::Text("Fixed Steps: %llu  PhysicsStepMs: %.3f  Dropped Substeps: %llu",
            static_cast<unsigned long long>(counts.fixed_steps),
            counts.step_ms,
            static_cast<unsigned long long>(counts.dropped_substeps));
    }

    ImGui::SeparatorText("Registry");
    if (!view.registry) {
        ImGui::TextDisabled("Registry unavailable: no active Scene");
    } else {
        const auto& registry = *view.registry;
        const bool asset_valid = registry.asset_indices_valid;
        const bool artifact_valid = registry.artifact_indices_valid;
        const auto lifecycle_issues = registry.lifecycle_issues;
        const bool healthy = asset_valid && artifact_valid &&
            lifecycle_issues == 0;
        ImGui::TextColored(
            healthy ? ImVec4(0.45f, 0.85f, 0.50f, 1.0f)
                    : ImVec4(1.0f, 0.70f, 0.25f, 1.0f),
            "%s", healthy ? "Healthy" : "Needs Attention");
        ImGui::Text("Asset entries: %zu", registry.assets);
        ImGui::Text("Artifact entries: %zu", registry.artifacts);
        ImGui::Text("Persistent entries: %zu",
            registry.persistent);
        ImGui::Text("Lifecycle issues: %zu", lifecycle_issues);
        if (!asset_valid)
            ImGui::TextWrapped("Asset Registry: %s", registry.asset_error.c_str());
        if (!artifact_valid)
            ImGui::TextWrapped("Artifact Registry: %s",
                registry.artifact_error.c_str());
    }

    ImGui::SeparatorText("Actions");
    if (ImGui::Button("Open Project Folder"))
        dispatch(DiagnosticsOperationKind::OpenProjectDirectory);
    ImGui::SameLine();
    if (ImGui::Button("Open Logs"))
        dispatch(DiagnosticsOperationKind::OpenLogsDirectory);
    if (ImGui::Button("Rebuild Registry")) {
        dispatch(DiagnosticsOperationKind::RebuildRegistry);
    }
    ImGui::SameLine();
    if (ImGui::Button("Clean Cache")) {
        clean_confirmation_scope_ = scope;
        ImGui::OpenPopup("Clean Project Cache?");
    }

    if (ImGui::BeginPopupModal(
            "Clean Project Cache?", nullptr,
            ImGuiWindowFlags_AlwaysAutoResize)) {
        if (!clean_confirmation_scope_ ||
            *clean_confirmation_scope_ != scope) {
            ImGui::CloseCurrentPopup();
            clean_confirmation_scope_.reset();
        } else {
            ImGui::TextWrapped(
                "This removes project Temp contents and unused Artifacts.\n"
                "Assets and referenced Artifacts are preserved.");
            if (ImGui::Button("Clean")) {
                dispatch(DiagnosticsOperationKind::CleanCache);
                clean_confirmation_scope_.reset();
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) {
                clean_confirmation_scope_.reset();
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }
    if (!status.empty())
        ImGui::TextWrapped("%s", status.c_str());
    ImGui::End();
}

} // namespace sentwin::editor

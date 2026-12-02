#include "EditorBackgroundTasksPanel.h"
#include "EditorTheme.h"
#include "EditorI18n.h"

#include <imgui.h>

#include <algorithm>
#include <cstdio>

namespace sentwin::editor {
namespace {

enum class TaskGroup { Running, Completed, Failed, Cancelled };

bool belongs_to(EditorTaskState state, TaskGroup group) {
    switch (group) {
    case TaskGroup::Running: return editor_task_active(state);
    case TaskGroup::Completed: return state == EditorTaskState::Completed;
    case TaskGroup::Failed: return state == EditorTaskState::Failed;
    case TaskGroup::Cancelled: return state == EditorTaskState::Cancelled;
    }
    return false;
}

void draw_task_table(
    const char* id,
    const std::vector<EditorTaskViewModel>& tasks,
    TaskGroup group,
    const EditorBackgroundTasksPanel::CancelCallback& cancel,
    const EditorBackgroundTasksPanel::LocateCallback& locate) {
    if (!ImGui::BeginTable(id, 6,
            ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
            ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) return;
    ImGui::TableSetupColumn("Task", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Asset", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthFixed, EditorTheme::px(105.0f));
    ImGui::TableSetupColumn("Progress", ImGuiTableColumnFlags_WidthFixed, EditorTheme::px(105.0f));
    ImGui::TableSetupColumn("Elapsed", ImGuiTableColumnFlags_WidthFixed, EditorTheme::px(65.0f));
    ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthFixed, EditorTheme::px(190.0f));
    ImGui::TableHeadersRow();
    for (const EditorTaskViewModel& task : tasks) {
        if (!belongs_to(task.state, group)) continue;
        ImGui::PushID(task.task_id.c_str());
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(editor_task_type_name(task.task_type));
        if (!task.display_name.empty()) ImGui::TextDisabled("%s", task.display_name.c_str());
        ImGui::TableNextColumn();
        ImGui::TextWrapped("%s", task.asset_uuid.empty() ? "-" : task.asset_uuid.c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(editor_task_state_name(task.state));
        if (!task.error.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", task.error.c_str());
        ImGui::TableNextColumn();
        if (task.progress_known) {
            char label[16]{};
            std::snprintf(label, sizeof(label), "%.0f%%", std::clamp(task.progress, 0.0f, 1.0f) * 100.0f);
            ImGui::ProgressBar(std::clamp(task.progress, 0.0f, 1.0f), ImVec2(-1.0f, 0.0f), label);
        } else {
            ImGui::TextDisabled("%s", i18n::text("Working"));
        }
        ImGui::TableNextColumn();
        ImGui::Text("%.1fs", task.elapsed_seconds);
        ImGui::TableNextColumn();
        if (task.can_cancel && editor_task_active(task.state)) {
            if (ImGui::SmallButton(i18n::text("Cancel")) && cancel) cancel(task.task_id);
            ImGui::SameLine();
        }
        if (!task.asset_uuid.empty()) {
            if (ImGui::SmallButton(i18n::text("Locate")) && locate) locate(task.asset_uuid);
            ImGui::SameLine();
        }
        if (!task.error.empty() && ImGui::SmallButton(i18n::text("Copy Error")))
            ImGui::SetClipboardText(task.error.c_str());
        ImGui::PopID();
    }
    ImGui::EndTable();
}

const char* task_group_name(TaskGroup group) {
    switch (group) {
    case TaskGroup::Running: return "Running";
    case TaskGroup::Completed: return "Completed";
    case TaskGroup::Failed: return "Failed";
    case TaskGroup::Cancelled: return "Cancelled";
    }
    return "Tasks";
}

std::string bytes_text(uint64_t bytes) {
    char text[32]{};
    if (bytes >= 1024ull * 1024ull * 1024ull)
        std::snprintf(text, sizeof(text), "%.1fGB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
    else
        std::snprintf(text, sizeof(text), "%.1fMB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    return text;
}

} // namespace

void EditorBackgroundTasksPanel::draw(
    bool* open,
    const std::vector<EditorTaskViewModel>& tasks,
    const CancelCallback& cancel,
    const LocateCallback& locate,
    const OpenLogCallback& open_log) {
    if (!open || !*open) return;
    if (!ImGui::Begin(i18n::window("Background Tasks"), open)) { ImGui::End(); return; }
    if (ImGui::Button(i18n::text("Open Full Log")) && open_log) open_log();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", i18n::text("Finished task history is limited to 100 entries"));
    if (ImGui::BeginTabBar("BackgroundTaskGroups")) {
        for (TaskGroup group : {TaskGroup::Running, TaskGroup::Completed, TaskGroup::Failed, TaskGroup::Cancelled}) {
            const size_t count = static_cast<size_t>(std::count_if(tasks.begin(), tasks.end(), [group](const auto& task) { return belongs_to(task.state, group); }));
            char label[48]{};
            std::snprintf(label, sizeof(label), "%s (%zu)", i18n::text(task_group_name(group)), count);
            if (ImGui::BeginTabItem(label)) {
                if (count == 0) ImGui::TextDisabled("%s", i18n::text("No tasks"));
                else draw_task_table(task_group_name(group), tasks, group, cancel, locate);
                ImGui::EndTabItem();
            }
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

void EditorBackgroundTasksPanel::draw_status_bar(
    const std::vector<EditorTaskViewModel>& tasks,
    const EditorStatusMetrics& metrics,
    const std::string& recent_error,
    bool* tasks_open,
    const ScriptCompilationFeedback& script,
    const OpenLogCallback& open_console,
    const OpenLogCallback& open_source) {
    size_t active = 0;
    size_t measured = 0;
    double progress = 0.0;
    for (const auto& task : tasks) if (editor_task_active(task.state)) {
        ++active;
        if (task.progress_known) {
            progress += std::clamp(task.progress, 0.0f, 1.0f);
            ++measured;
        }
    }
    if (measured > 0) progress /= static_cast<double>(measured);
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float height = EditorTheme::metrics().status_bar_height;
    ImGui::SetNextWindowPos({viewport->WorkPos.x, viewport->WorkPos.y + viewport->WorkSize.y - height});
    ImGui::SetNextWindowSize({viewport->WorkSize.x, height});
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1.0f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, EditorTheme::size(8.0f, 3.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, EditorTheme::color(EditorTheme::ColorToken::Toolbar));
    ImGui::Begin("##EditorStatusBar", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleColor();
    const char* spinner[] = {"|", "/", "-", "\\"};
    char script_text[256]{};
    std::snprintf(script_text, sizeof(script_text), "%s%s%s###ScriptStatus",
        script.busy ? spinner[static_cast<int>(ImGui::GetTime() * 4.0) % 4] : "",
        script.busy ? " " : "", i18n::text(script.label));
    ImGui::PushStyleColor(ImGuiCol_Text, script.failed
        ? EditorTheme::color(EditorTheme::ColorToken::Error) : ImGui::GetStyleColorVec4(ImGuiCol_Text));
    if (ImGui::Selectable(script_text, false, 0,
            {std::min(EditorTheme::px(285.0f), viewport->WorkSize.x * 0.40f), 0.0f})) {
        if (script.failed && open_console) open_console();
        ImGui::OpenPopup("ScriptStatusDetails");
    }
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s", i18n::text(script.label), i18n::text("Click for compilation details"));
    ImGui::SetNextWindowPos({viewport->WorkPos.x + EditorTheme::px(8.0f),
        viewport->WorkPos.y + viewport->WorkSize.y - height - EditorTheme::px(4.0f)},
        ImGuiCond_Always, {0.0f, 1.0f});
    ImGui::SetNextWindowSizeConstraints({0.0f, 0.0f},
        {std::max(1.0f, viewport->WorkSize.x - EditorTheme::px(16.0f)),
         std::max(EditorTheme::px(100.0f), viewport->WorkSize.y - height - EditorTheme::px(16.0f))});
    if (ImGui::BeginPopup("ScriptStatusDetails")) {
        ImGui::TextUnformatted(i18n::text(script.label));
        ImGui::Text("%s: %.1fs | %s: %zu | %s: %zu", i18n::text("Elapsed"),
            script.elapsed_seconds, i18n::text("Errors"), script.errors, i18n::text("Warnings"), script.warnings);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + EditorTheme::px(480.0f));
        if (!script.detail.empty()) ImGui::TextWrapped("%s", script.detail.c_str());
        ImGui::TextWrapped("%s", i18n::text("Play is not queued. After checking or compiling, click Play again."));
        ImGui::PopTextWrapPos();
        if (ImGui::Button(i18n::text("Console")) && open_console) { open_console(); ImGui::CloseCurrentPopup(); }
        if (open_source) {
            ImGui::SameLine();
            if (ImGui::Button(i18n::text("Open Source"))) { open_source(); ImGui::CloseCurrentPopup(); }
        }
        ImGui::EndPopup();
    }
    if (script.errors || script.warnings) {
        ImGui::SameLine();
        char diagnostics[96]{};
        std::snprintf(diagnostics, sizeof(diagnostics), "%s %zu / %s %zu###ScriptDiagnostics",
            i18n::text("Errors"), script.errors, i18n::text("Warnings"), script.warnings);
        if (ImGui::SmallButton(diagnostics) && open_console) open_console();
        if (open_source) {
            ImGui::SameLine();
            if (ImGui::SmallButton(i18n::text("Open Source"))) open_source();
        }
    }
    ImGui::SameLine();
    char task_text[64]{};
    if (active > 0 && measured == 0)
        std::snprintf(task_text, sizeof(task_text), "Tasks %zu | Working", active);
    else
        std::snprintf(task_text, sizeof(task_text), "Tasks %zu | %.0f%%", active, progress * 100.0);
    if (ImGui::Selectable(task_text, false, ImGuiSelectableFlags_None, {EditorTheme::px(110.0f), 0.0f}) && tasks_open) *tasks_open = true;
    ImGui::SameLine(); ImGui::TextDisabled("| FPS %.1f | %.2f ms | Draw %llu | CPU %s | GPU %s | Chunk %llu/%llu",
        metrics.fps, metrics.frame_time_ms, static_cast<unsigned long long>(metrics.draw_calls),
        bytes_text(metrics.cpu_resident_bytes).c_str(), bytes_text(metrics.gpu_resident_bytes).c_str(),
        static_cast<unsigned long long>(metrics.resident_chunks), static_cast<unsigned long long>(metrics.requested_chunks));
    if (!recent_error.empty()) {
        ImGui::SameLine(); ImGui::TextColored(EditorTheme::color(EditorTheme::ColorToken::Error), "| Error");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", recent_error.c_str());
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

} // namespace sentwin::editor

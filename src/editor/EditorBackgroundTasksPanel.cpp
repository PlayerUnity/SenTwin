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
    if (requested_tab_ != RequestedTab::None) ImGui::SetNextWindowFocus();
    if (!ImGui::Begin(i18n::window("Background Tasks"), open)) { ImGui::End(); return; }
    if (ImGui::Button(i18n::text("Open Full Log")) && open_log) open_log();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", i18n::text("Finished task history is limited to 100 entries"));
    if (ImGui::BeginTabBar("BackgroundTaskGroups")) {
        for (TaskGroup group : {TaskGroup::Running, TaskGroup::Completed, TaskGroup::Failed, TaskGroup::Cancelled}) {
            const size_t count = static_cast<size_t>(std::count_if(tasks.begin(), tasks.end(), [group](const auto& task) { return belongs_to(task.state, group); }));
            char label[48]{};
            std::snprintf(label, sizeof(label), "%s (%zu)", i18n::text(task_group_name(group)), count);
            const bool requested = (requested_tab_ == RequestedTab::Running && group == TaskGroup::Running) ||
                (requested_tab_ == RequestedTab::Failed && group == TaskGroup::Failed);
            if (ImGui::BeginTabItem(label, nullptr, requested ? ImGuiTabItemFlags_SetSelected : 0)) {
                if (count == 0) ImGui::TextDisabled("%s", i18n::text("No tasks"));
                else draw_task_table(task_group_name(group), tasks, group, cancel, locate);
                ImGui::EndTabItem();
            }
        }
        ImGui::EndTabBar();
        requested_tab_ = RequestedTab::None;
    }
    ImGui::End();
}

void EditorBackgroundTasksPanel::draw_status_bar(
    std::span<const EditorTaskViewModel> live_tasks,
    const std::vector<EditorTaskViewModel>& tasks,
    const EditorStatusMetrics& metrics,
    const std::string& recent_error,
    bool* tasks_open,
    const ScriptCompilationFeedback& script,
    const OpenLogCallback& open_console,
    const OpenLogCallback& open_source) {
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
    using Color = EditorTheme::ColorToken;
    const auto show_tasks = [&](RequestedTab tab) {
        if (tasks_open) {
            *tasks_open = true;
            requested_tab_ = tab;
        }
    };
    const auto button_width = [](const char* text) {
        return ImGui::CalcTextSize(text, nullptr, true).x + 2.0f * ImGui::GetStyle().FramePadding.x;
    };
    const auto fit_button = [&](const char* label, const char* compact, const char* id) {
        const float available = std::max(1.0f, ImGui::GetContentRegionAvail().x);
        const char* text = button_width(label) <= available ? label : compact;
        const std::string button = std::string(text) + "###" + id;
        return ImGui::Button(button.c_str(), {std::min(button_width(text), available), 0.0f});
    };

    const auto latest = std::find_if(tasks.rbegin(), tasks.rend(), [&](const auto& task) {
        const bool transient_report = task.task_type == EditorTaskType::ArtifactLoad ||
            task.task_type == EditorTaskType::GpuUpload;
        return transient_report && task.state == EditorTaskState::Failed &&
            task.error == recent_error && !recent_error.empty();
    });
    const auto* failed_task = primary_status_failure(live_tasks);
    if (!failed_task && latest != tasks.rend()) failed_task = &*latest;
    const std::string error_key = failed_task ? failed_task->task_id + "\n" + failed_task->error : std::string{};
    if (error_key.empty()) opened_error_key_.clear();
    const bool show_error = script.failed || (failed_task && opened_error_key_ != error_key);
    if (show_error) {
        const auto summary = script.failed ? std::string(i18n::text("C# compile failed")) :
            std::string(i18n::text(editor_task_type_name(failed_task->task_type))) + " · " + i18n::text("Failed");
        const auto& detail = script.failed ? script.detail : failed_task->error;
        ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::color(Color::Error));
        const bool open_error = fit_button(summary.c_str(), i18n::text("Error"), "StatusError");
        ImGui::PopStyleColor();
        if (ImGui::BeginItemTooltip()) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + EditorTheme::px(400.0f));
            ImGui::TextUnformatted(summary.c_str());
            if (!detail.empty()) ImGui::TextWrapped("%s", detail.c_str());
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
        if (open_error) {
            if (script.failed && open_console) open_console();
            else {
                show_tasks(RequestedTab::Failed);
                opened_error_key_ = error_key;
            }
        }
    }

    const auto* task = primary_status_task(live_tasks);
    const bool script_activity = !script.failed && (script.busy || script.retry_play) &&
        (!task || task->task_type == EditorTaskType::ScriptCompilation);
    if (show_error && (task || script_activity)) ImGui::SameLine();
    const float available = ImGui::GetContentRegionAvail().x;
    if ((!show_error || available >= EditorTheme::px(105.0f)) && (task || script_activity)) {
        std::string summary;
        if (script_activity) {
            summary = i18n::text(script.label);
        } else {
            summary = i18n::text(editor_task_type_name(task->task_type));
            summary += " · ";
            if (const auto progress = measured_status_progress(*task)) {
                char value[16]{};
                std::snprintf(value, sizeof(value), "%.0f%%", *progress * 100.0f);
                summary += value;
            } else {
                summary += i18n::text("Working");
            }
        }
        const char* compact = i18n::text(script.retry_play && script_activity ? "Play again" : "Working");
        if (fit_button(summary.c_str(), compact, script_activity ? "ScriptStatus" : "StatusTask")) {
            if (script_activity) ImGui::OpenPopup("ScriptStatusDetails");
            else show_tasks(RequestedTab::Running);
        }
        if (ImGui::BeginItemTooltip()) {
            ImGui::TextUnformatted(summary.c_str());
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + EditorTheme::px(400.0f));
            if (task && !task->display_name.empty()) ImGui::TextWrapped("%s", task->display_name.c_str());
            if (script_activity && !script.detail.empty()) ImGui::TextWrapped("%s", script.detail.c_str());
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    } else if (!show_error) {
        ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::color(Color::TextMuted));
        if (fit_button(i18n::text("Background Tasks"), i18n::text("Tasks"), "StatusTask"))
            show_tasks(RequestedTab::Running);
        ImGui::PopStyleColor();
        ImGui::SetItemTooltip("FPS %.1f | %.2f ms | Draw %llu | CPU %s | GPU %s | Chunk %llu/%llu",
            metrics.fps, metrics.frame_time_ms, static_cast<unsigned long long>(metrics.draw_calls),
            bytes_text(metrics.cpu_resident_bytes).c_str(), bytes_text(metrics.gpu_resident_bytes).c_str(),
            static_cast<unsigned long long>(metrics.resident_chunks), static_cast<unsigned long long>(metrics.requested_chunks));
    }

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
        if (script.retry_play) ImGui::TextWrapped("%s", i18n::text("Play is not queued. After checking or compiling, click Play again."));
        ImGui::PopTextWrapPos();
        if (ImGui::Button(i18n::text("Console")) && open_console) { open_console(); ImGui::CloseCurrentPopup(); }
        if (open_source) {
            if (ImGui::CalcTextSize(i18n::text("Open Source")).x + ImGui::GetStyle().FramePadding.x * 2.0f <=
                ImGui::GetContentRegionAvail().x - button_width(i18n::text("Console")) - ImGui::GetStyle().ItemSpacing.x)
                ImGui::SameLine();
            if (ImGui::Button(i18n::text("Open Source"))) { open_source(); ImGui::CloseCurrentPopup(); }
        }
        ImGui::EndPopup();
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

} // namespace sentwin::editor

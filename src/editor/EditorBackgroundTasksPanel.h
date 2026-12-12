#pragma once

#include "EditorTaskViewModel.h"
#include "ScriptCompilationFeedback.h"

#include <functional>
#include <vector>

namespace sentwin::editor {

class EditorBackgroundTasksPanel {
public:
    using CancelCallback = std::function<void(const std::string&)>;
    using LocateCallback = std::function<void(const std::string&)>;
    using OpenLogCallback = std::function<void()>;

    void draw(
        bool* open,
        const std::vector<EditorTaskViewModel>& tasks,
        const CancelCallback& cancel,
        const LocateCallback& locate,
        const OpenLogCallback& open_log);
    void draw_status_bar(
        std::span<const EditorTaskViewModel> live_tasks,
        const std::vector<EditorTaskViewModel>& tasks,
        const EditorStatusMetrics& metrics,
        const std::string& recent_error,
        bool* tasks_open,
        const ScriptCompilationFeedback& script,
        const OpenLogCallback& open_console,
        const OpenLogCallback& open_source);

private:
    enum class RequestedTab { None, Running, Failed };
    RequestedTab requested_tab_ = RequestedTab::None;
    std::string opened_error_key_;
};

} // namespace sentwin::editor

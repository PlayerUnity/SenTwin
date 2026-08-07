#pragma once

#include "EditorTaskViewModel.h"

#include <functional>
#include <vector>

namespace nexus::editor {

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
        const std::vector<EditorTaskViewModel>& tasks,
        const EditorStatusMetrics& metrics,
        const std::string& recent_error,
        bool* tasks_open);
};

} // namespace nexus::editor

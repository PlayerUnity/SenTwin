#pragma once

#include "EditorInstallation.h"
#include "../core/ProjectContext.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace sentwin::hub {

enum class EditorLaunchError : uint8_t {
    None,
    InvalidProjectContext,
    InvalidEditorExecutable,
    LaunchFailed,
    AlreadyRunning,
    VersionWarning,
    VersionIncompatible,
};

enum class EditorProcessState : uint8_t {
    Running,
    Exited,
    Unknown,
};

struct EditorProcessRecord {
    std::string editor_installation_id;
    std::string editor_version;
    std::string project_uuid;
    uint64_t process_id = 0;
    int64_t start_time = 0;
    std::filesystem::path executable;
    EditorProcessState state = EditorProcessState::Unknown;
};

struct EditorLaunchResult {
    EditorLaunchError error = EditorLaunchError::None;
    std::filesystem::path editor_executable;
    std::vector<std::string> arguments;
    std::string message;
    std::string system_error;
    uint64_t process_id = 0;
    std::optional<EditorProcessRecord> existing_process;
    bool success = false;
};

class EditorLaunchService {
public:
    using NativeLauncher = std::function<EditorLaunchResult(
        const std::filesystem::path&,
        const std::vector<std::string>&)>;
    using ProcessRunningQuery = std::function<bool(uint64_t)>;
    using ProcessFocusOperation = std::function<bool(uint64_t, std::string*)>;

    explicit EditorLaunchService(NativeLauncher launcher = {},
        ProcessRunningQuery running_query = {},
        ProcessFocusOperation focus = {});
    EditorLaunchResult launch(
        const core::ProjectContext& project,
        const EditorInstallation& editor_installation,
        bool allow_new_instance = false,
        const std::filesystem::path& startup_status = {},
        const std::string& startup_token = {});
    bool focus_existing(std::string_view project_uuid, std::string* error = nullptr);
    void refresh_process_states();
    const std::vector<EditorProcessRecord>& processes() const { return processes_; }

private:
    NativeLauncher launcher_;
    ProcessRunningQuery running_query_;
    ProcessFocusOperation focus_;
    std::vector<EditorProcessRecord> processes_;
};

const char* editor_launch_error_name(EditorLaunchError error);

} // namespace sentwin::hub

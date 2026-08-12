#pragma once

#include "HubPlatform.h"
#include "HubProjectController.h"
#include "HubRuntimeContext.h"
#include "ProjectCreationJob.h"
#include "OpenExistingProjectJob.h"
#include "EditorLaunchService.h"
#include "HubTaskQueue.h"
#include "HubErrorPresenter.h"
#include "../core/ProjectCreationService.h"

#include <filesystem>

namespace nexus::hub {

struct HubApplicationOptions {
    std::filesystem::path hub_executable;
    core::EditorUserDataContext user_data;
    std::filesystem::path development_root;
    std::filesystem::path development_shader_root;
    std::filesystem::path development_editor_executable;
};

class HubApplication {
public:
    HubApplication(HubApplicationOptions options, IHubPlatform& platform);
    int run();

private:
    struct WindowSettings {
        uint32_t width = 1100;
        uint32_t height = 720;
        std::string language = "zh";
        bool dark_theme = true;
    };

    WindowSettings load_settings() const;
    bool save_settings(const WindowSettings& settings, std::string* error) const;
    void process_project_operations();
    void handle_ui_actions(const HubUiActions& actions);
    void safe_shutdown();
    int fail(const std::string& message, int exit_code);
    void add_notice(
        HubNoticeSeverity severity,
        std::string title,
        std::string message);
    void refresh_create_project_preview();
    struct PendingEditorLaunch {
        core::ProjectContext project;
        std::string engine_version;
    };

    bool launch_editor(const core::ProjectContext& project,
        std::string_view engine_version,
        bool allow_version_warning = false,
        bool allow_new_instance = false);

    HubApplicationOptions options_;
    IHubPlatform& platform_;
    HubRuntimeContext runtime_context_;
    HubProjectController project_controller_;
    bool log_initialized_ = false;
    bool window_created_ = false;
    bool ui_initialized_ = false;
    std::string status_text_ = "Ready";
    std::vector<HubUiNotice> notices_;
    uint64_t next_notice_id_ = 1;
    HubCreateProjectViewModel create_project_;
    ProjectCreationJob project_creation_job_;
    OpenExistingProjectJob open_existing_project_job_;
    HubLocateProjectMismatchViewModel locate_mismatch_;
    std::optional<core::ProjectLoadResult> located_candidate_;
    EditorLaunchService editor_launch_service_;
    HubTaskQueue task_queue_;
    HubErrorPresenter error_presenter_;
    uint64_t validation_task_id_ = 0;
    uint64_t creation_task_id_ = 0;
    uint64_t open_project_task_id_ = 0;
    HubEditorAlreadyRunningViewModel editor_already_running_;
    HubEngineVersionWarningViewModel engine_version_warning_;
    std::optional<PendingEditorLaunch> pending_duplicate_launch_;
    std::optional<PendingEditorLaunch> pending_version_warning_;
    WindowSettings settings_;
};

} // namespace nexus::hub

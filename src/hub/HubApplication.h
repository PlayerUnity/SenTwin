#pragma once

#include "HubPlatform.h"
#include "../core/EditorStartupProgress.h"
#include <chrono>
#include <future>
#include "HubProjectController.h"
#include "HubRuntimeContext.h"
#include "ProjectCreationJob.h"
#include "OpenExistingProjectJob.h"
#include "EditorLaunchService.h"
#include "HubTaskQueue.h"
#include "HubErrorPresenter.h"
#include "EditorInstallationRegistry.h"
#include "EditorInstallationScanner.h"
#include "EditorManifest.h"
#include "EditorVersionResolver.h"
#include "EditorUninstallService.h"
#include "EditorInstallationService.h"
#include "../core/ProjectCreationService.h"

#include <filesystem>
#include <mutex>

namespace nexus::hub {

struct HubApplicationOptions {
    std::filesystem::path hub_executable;
    core::HubUserDataContext user_data;
    std::filesystem::path development_root;
    std::filesystem::path development_shader_root;
    std::filesystem::path development_editor_executable;
    std::string development_build_type = "Debug";
};

class HubApplication {
public:
    HubApplication(HubApplicationOptions options, IHubPlatform& platform);
    int run();

private:
    void poll_editor_startup();
    struct StartupLaunch {
        bool active = false, failed = false, exit_rechecked = false;
        uint64_t pid = 0, task = 0;
        std::filesystem::path status_file;
        std::filesystem::path logs;
        std::string token, project, name, stage, detail;
        std::chrono::steady_clock::time_point started{}, next_poll{};
        double elapsed = 0;
    } startup_launch_;
    std::future<std::optional<core::startup::Status>> startup_read_;
    struct WindowSettings {
        uint32_t width = 1080;
        uint32_t height = 720;
        std::string language = "zh";
        bool dark_theme = true;
        bool automatic_editor_scan = true;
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
    void rebuild_editor_installation_view_models();
    const EditorInstallation* find_editor_installation(
        std::string_view editor_id) const;

    HubApplicationOptions options_;
    IHubPlatform& platform_;
    HubRuntimeContext runtime_context_;
    EditorInstallationRegistry editor_registry_;
    std::optional<EditorInstallation> selected_editor_;
    std::vector<HubEditorInstallationViewModel> editor_installation_views_;
    std::string selected_editor_installation_id_;
    HubEditorVersionConflictViewModel editor_version_conflict_;
    std::optional<EditorInstallation> pending_editor_installation_;
    std::string creation_editor_installation_id_;
    struct PendingUninstall {
        uint64_t task_id = 0;
        EditorInstallation installation;
    };
    std::vector<PendingUninstall> pending_uninstalls_;
    struct PendingInstall {
        uint64_t task_id = 0;
        std::filesystem::path package_file;
    };
    std::vector<PendingInstall> pending_installs_;
    std::filesystem::path pending_editor_package_;
    struct LocateEditorResult {
        std::mutex mutex;
        bool ready = false;
        std::optional<EditorInstallation> installation;
        std::string error;
    };
    uint64_t locate_editor_task_id_ = 0;
    std::shared_ptr<LocateEditorResult> locate_editor_result_;
    core::EditorRuntimeContext selected_editor_runtime_;
    std::vector<ProjectTemplateInfo> project_templates_;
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
    HubMissingEditorViewModel missing_editor_;
    std::filesystem::path pending_missing_editor_project_file_;
    std::optional<PendingEditorLaunch> pending_duplicate_launch_;
    std::optional<PendingEditorLaunch> pending_version_warning_;
    WindowSettings settings_;
};

} // namespace nexus::hub

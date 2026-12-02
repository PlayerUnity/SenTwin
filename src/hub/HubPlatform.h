#pragma once

#include "HubProjectViewModel.h"
#include "ProjectTemplateCatalog.h"
#include "HubPlatformShell.h"
#include "HubTaskQueue.h"
#include "HubErrorPresenter.h"
#include "EditorInstallation.h"
#include "HubShellLayout.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

namespace sentwin::hub {

class EditorStartupWatch;

struct HubUiInitialization {
    std::filesystem::path font_file;
    bool dark_theme = true;
};

enum class HubNoticeSeverity : uint8_t {
    Information,
    Warning,
    Error,
};

struct HubUiNotice {
    uint64_t notice_id = 0;
    HubNoticeSeverity severity = HubNoticeSeverity::Information;
    std::string title;
    std::string message;
};

struct HubEditorInstallationViewModel {
    std::string editor_id;
    std::string version;
    std::string platform;
    std::string architecture;
    std::filesystem::path installation_root;
    uintmax_t installed_bytes = 0;
    EditorInstallationValidationState validation_state =
        EditorInstallationValidationState::Unchecked;
    std::string error_message;
    std::string build_type;
    bool development_candidate = false;
    bool managed_installation = false;
};

enum class HubCreateProjectField { None, Name, ParentDirectory, Editor, Template, General };
struct HubCreateProjectViewModel {
    bool visible = false;
    std::string template_name = "Empty";
    std::string project_name;
    std::filesystem::path parent_directory;
    std::filesystem::path project_root;
    std::filesystem::path project_file;
    std::string validation_message;
    HubCreateProjectField validation_field = HubCreateProjectField::None;
    bool can_create = false;
    bool task_running = false;
    std::string task_state;
    float task_progress = 0.0f;
    bool launch_editor_after_create = true;
    std::string editor_installation_id;
    std::vector<HubEditorInstallationViewModel> available_editors;
};

struct HubLocateProjectMismatchViewModel {
    bool visible = false;
    std::string original_project_name;
    std::string original_project_uuid;
    std::string candidate_project_name;
    std::string candidate_project_uuid;
    std::filesystem::path candidate_project_file;
};

struct HubEditorAlreadyRunningViewModel {
    bool visible = false;
    std::string project_name;
    std::string project_uuid;
    uint64_t process_id = 0;
};

struct HubEngineVersionWarningViewModel {
    bool visible = false;
    std::string project_name;
    std::string project_version;
    std::string editor_version;
    std::string reason;
};

struct HubMissingEditorViewModel {
    bool visible = false;
    std::string project_name;
    std::string required_version;
    std::vector<std::string> installed_versions;
    std::string reason;
};

struct HubEditorVersionConflictViewModel {
    bool visible = false;
    std::string version;
    std::filesystem::path existing_path;
    std::filesystem::path candidate_path;
};

struct HubUiFrame {
    bool editor_starting = false;
    bool editor_startup_failed = false;
    std::string editor_startup_project, editor_startup_stage, editor_startup_detail;
    std::shared_ptr<const EditorStartupWatch> editor_startup_watch;
    double editor_startup_seconds = 0;
    const std::vector<HubProjectViewModel>* projects = nullptr;
    const std::vector<HubUiNotice>* notices = nullptr;
    const std::vector<HubPresentedError>* errors = nullptr;
    size_t total_project_count = 0;
    std::string selected_project_uuid;
    std::string search_query;
    std::string hub_version;
    std::string language = "zh";
    bool dark_theme = true;
    std::filesystem::path editor_executable;
    std::filesystem::path current_log_file;
    size_t active_task_count = 0;
    const std::vector<HubTaskViewModel>* tasks = nullptr;
    std::string status_text;
    HubCreateProjectViewModel create_project;
    const std::vector<ProjectTemplateInfo>* project_templates = nullptr;
    HubLocateProjectMismatchViewModel locate_mismatch;
    HubEditorAlreadyRunningViewModel editor_already_running;
    HubEngineVersionWarningViewModel engine_version_warning;
    HubMissingEditorViewModel missing_editor;
    const std::vector<HubEditorInstallationViewModel>* editor_installations = nullptr;
    std::string selected_editor_installation_id;
    HubEditorVersionConflictViewModel editor_version_conflict;
    std::filesystem::path editors_root;
    std::filesystem::path editor_registry_file;
    bool automatic_editor_scan = true;
    bool development_editor_available = false;
};

struct HubUiActions {
    bool dismiss_editor_startup = false;
    std::optional<std::string> search_query;
    std::optional<std::string> selected_project_uuid;
    bool new_project_requested = false;
    bool open_project_requested = false;
    bool refresh_requested = false;
    bool clear_search_requested = false;
    bool open_current_log_requested = false;
    std::optional<uint64_t> dismiss_notice_id;
    std::optional<uint64_t> dismiss_error_id;
    std::optional<uint64_t> open_error_log_id;
    std::optional<std::string> open_project_uuid;
    std::optional<std::string> show_in_explorer_uuid;
    std::optional<std::string> copy_project_path_uuid;
    std::optional<std::string> remove_from_list_uuid;
    std::optional<std::string> locate_project_uuid;
    bool close_create_project_requested = false;
    bool browse_project_parent_requested = false;
    bool create_project_requested = false;
    std::optional<std::string> create_project_name;
    std::optional<std::string> create_project_template;
    std::optional<std::string> create_project_editor_installation_id;
    bool open_installs_page_requested = false;
    std::optional<bool> launch_editor_after_create;
    bool add_located_as_new_requested = false;
    bool cancel_locate_mismatch_requested = false;
    bool focus_existing_editor_requested = false;
    bool launch_new_editor_requested = false;
    bool cancel_editor_launch_requested = false;
    bool confirm_version_warning_requested = false;
    bool cancel_version_warning_requested = false;
    std::optional<std::string> language;
    std::optional<bool> dark_theme;
    std::optional<bool> automatic_editor_scan;
    bool rescan_editors_requested = false;
    bool open_editors_root_requested = false;
    std::optional<std::string> selected_editor_installation_id;
    std::optional<std::string> show_editor_installation_id;
    std::optional<std::string> copy_editor_installation_path_id;
    std::optional<std::string> remove_editor_installation_id;
    std::optional<std::string> register_development_editor_installation_id;
    std::optional<std::string> uninstall_editor_installation_id;
    bool locate_editor_requested = false;
    bool install_editor_package_requested = false;
    bool replace_editor_version_requested = false;
    bool keep_both_editor_versions_requested = false;
    bool cancel_editor_version_conflict_requested = false;
    bool missing_editor_go_to_installs_requested = false;
    bool missing_editor_locate_requested = false;
    bool missing_editor_cancel_requested = false;
};

class IHubPlatform {
public:
    virtual ~IHubPlatform() = default;
    virtual bool create_window(
        uint32_t width, uint32_t height, std::string* error) = 0;
    virtual bool initialize_ui(
        const HubUiInitialization& initialization,
        std::string* error) = 0;
    virtual bool should_close() const = 0;
    virtual void process_events() = 0;
    virtual HubUiActions render_ui(const HubUiFrame& frame) = 0;
    virtual void framebuffer_size(uint32_t& width, uint32_t& height) const = 0;
    virtual void shutdown_ui() = 0;
    virtual void destroy_window() = 0;
    virtual void show_error(
        const std::string& title, const std::string& message) = 0;
    virtual HubShellResult show_in_file_manager(
        const std::filesystem::path& path) = 0;
    virtual HubShellResult copy_project_path(
        const std::filesystem::path& path) = 0;
    virtual HubShellResult reveal_log_file(
        const std::filesystem::path& path) = 0;
    virtual std::optional<std::filesystem::path> choose_project_file(
        std::string* error) = 0;
    virtual std::optional<std::filesystem::path> choose_directory(
        std::string* error) = 0;
    virtual std::optional<std::filesystem::path> choose_editor_directory(
        std::string* error) { return std::nullopt; }
    virtual std::optional<std::filesystem::path> choose_editor_package(
        std::string* error) { return std::nullopt; }
};

class GlfwHubPlatform final : public IHubPlatform {
public:
    bool create_window(
        uint32_t width, uint32_t height, std::string* error) override;
    bool initialize_ui(
        const HubUiInitialization& initialization,
        std::string* error) override;
    bool should_close() const override;
    void process_events() override;
    HubUiActions render_ui(const HubUiFrame& frame) override;
    void framebuffer_size(uint32_t& width, uint32_t& height) const override;
    void shutdown_ui() override;
    void destroy_window() override;
    void show_error(
        const std::string& title, const std::string& message) override;
    HubShellResult show_in_file_manager(
        const std::filesystem::path& path) override;
    HubShellResult copy_project_path(
        const std::filesystem::path& path) override;
    HubShellResult reveal_log_file(
        const std::filesystem::path& path) override;
    std::optional<std::filesystem::path> choose_project_file(
        std::string* error) override;
    std::optional<std::filesystem::path> choose_directory(
        std::string* error) override;
    std::optional<std::filesystem::path> choose_editor_directory(
        std::string* error) override;
    std::optional<std::filesystem::path> choose_editor_package(
        std::string* error) override;

private:
    using Page = HubPage;
    static void framebuffer_resize_callback(
        void* user_data, uint32_t width, uint32_t height);
    static void window_refresh_callback(void* user_data);
    void render_cached_frame_during_resize();

    class Impl;
    Impl* impl_ = nullptr;
    bool ui_initialized_ = false;
    HubNavigationState navigation_;
    char search_buffer_[256]{};
    char project_name_buffer_[256]{};
    float dpi_scale_ = 1.0f;
    HubPlatformShell platform_shell_;
};

} // namespace sentwin::hub

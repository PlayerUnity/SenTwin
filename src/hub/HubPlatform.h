#pragma once

#include "HubProjectViewModel.h"
#include "ProjectTemplateCatalog.h"
#include "HubPlatformShell.h"
#include "HubTaskQueue.h"
#include "HubErrorPresenter.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace nexus::hub {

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

struct HubCreateProjectViewModel {
    bool visible = false;
    std::string template_name = "Empty";
    std::string project_name;
    std::filesystem::path parent_directory;
    std::filesystem::path project_root;
    std::filesystem::path project_file;
    std::string validation_message;
    bool can_create = false;
    bool task_running = false;
    std::string task_state;
    float task_progress = 0.0f;
    bool launch_editor_after_create = true;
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

struct HubUiFrame {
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
};

struct HubUiActions {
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

private:
    enum class Page : uint8_t { Home, Projects, Installs, Settings };
    static void framebuffer_resize_callback(
        void* user_data, uint32_t width, uint32_t height);
    static void window_refresh_callback(void* user_data);
    void render_cached_frame_during_resize();

    class Impl;
    Impl* impl_ = nullptr;
    bool ui_initialized_ = false;
    Page current_page_ = Page::Home;
    char search_buffer_[256]{};
    char project_name_buffer_[256]{};
    float dpi_scale_ = 1.0f;
    HubPlatformShell platform_shell_;
};

} // namespace nexus::hub

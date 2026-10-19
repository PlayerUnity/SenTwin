#include "HubApplication.h"
#include "HubCreateProjectForm.h"
#include "EditorStartupMonitor.h"

#include "../core/Log.h"
#include "../core/Utf8Path.h"

#include <algorithm>
#include <fstream>
#include <random>
#include <nlohmann/json.hpp>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace nexus::hub {
namespace {

const char* platform_name(EditorPlatform value) {
    switch (value) {
    case EditorPlatform::Windows: return "Windows";
    case EditorPlatform::Linux: return "Linux";
    default: return "Unknown";
    }
}

const char* architecture_name(EditorArchitecture value) {
    switch (value) {
    case EditorArchitecture::X64: return "x64";
    case EditorArchitecture::Arm64: return "arm64";
    default: return "Unknown";
    }
}

uintmax_t directory_size(const std::filesystem::path& root) {
    std::error_code error;
    uintmax_t result = 0;
    for (std::filesystem::recursive_directory_iterator iterator(
             root, std::filesystem::directory_options::skip_permission_denied,
             error), end;
         !error && iterator != end; iterator.increment(error)) {
        if (iterator->is_regular_file(error)) {
            const auto size = iterator->file_size(error);
            if (!error) result += size;
            error.clear();
        }
    }
    return result;
}

} // namespace

HubApplication::HubApplication(
    HubApplicationOptions options, IHubPlatform& platform)
    : options_(std::move(options)), platform_(platform) {}

const EditorInstallation* HubApplication::find_editor_installation(
    std::string_view editor_id) const {
    return editor_registry_.find_by_id(editor_id);
}

void HubApplication::rebuild_editor_installation_view_models() {
    editor_installation_views_.clear();
    editor_installation_views_.reserve(editor_registry_.list().size());
    for (const auto& editor : editor_registry_.list()) {
        editor_installation_views_.push_back({
            editor.editor_id.value,
            editor.editor_version,
            platform_name(editor.platform),
            architecture_name(editor.architecture),
            editor.installation_root,
            directory_size(editor.installation_root),
            editor.validation_state,
            editor.error_message,
            editor.build_type,
            editor.development_candidate});
        editor_installation_views_.back().managed_installation =
            editor.managed_installation;
    }
    create_project_.available_editors.clear();
    for (const auto& editor : editor_installation_views_)
        if (editor.validation_state == EditorInstallationValidationState::Valid)
            create_project_.available_editors.push_back(editor);
}

int HubApplication::run() {
    try {
        runtime_context_ = HubRuntimeContext::discover(
            options_.hub_executable, options_.user_data,
            options_.development_root, options_.development_shader_root,
            options_.development_editor_executable,
            options_.development_build_type);
        std::string error;
        if (!runtime_context_.user_data.valid(&error) ||
            !runtime_context_.user_data.ensure_writable_directories(&error))
            return fail("Cannot initialize Hub user data: " + error, 1);
        const auto legacy_editor_data =
            runtime_context_.user_data.root.parent_path() / "Editor";
        if (!runtime_context_.user_data.migrate_recognized_legacy_files(
                legacy_editor_data, &error))
            return fail("Cannot migrate Hub user data: " + error, 1);
        std::error_code directory_error;
        std::filesystem::create_directories(
            runtime_context_.hub_logs_root, directory_error);
        if (directory_error)
            return fail("Cannot initialize Hub logs: " +
                directory_error.message(), 1);
        Log::init(runtime_context_.hub_logs_root, "NexusHub");
        log_initialized_ = true;
        error_presenter_.set_log_file(Log::trace_log_path());
        NEXUS_INFO("Hub.Startup: lifecycle started log='{}'",
            core::path_to_utf8(Log::trace_log_path()));
        if (!runtime_context_.valid(&error) ||
            !runtime_context_.ensure_writable_directories(&error))
            return fail("Cannot initialize Hub runtime: " + error, 1);

        settings_ = load_settings();

        auto registry_load = EditorInstallationRegistry::load(
            runtime_context_.editor_installation_registry_file);
        editor_registry_ = std::move(registry_load.registry);
        if (settings_.automatic_editor_scan) {
            const auto scanned = EditorInstallationScanner::scan(
                runtime_context_.editors_root);
            reconcile_editor_installations(editor_registry_, scanned);
        }
        if (runtime_context_.development_editor_candidate) {
            const auto& development = *runtime_context_.development_editor_candidate;
            if (!editor_registry_.find_by_id(development.editor_id.value) &&
                !editor_registry_.find_by_path(development.installation_root))
                editor_registry_.register_installation(development);
        }
        editor_registry_.save();
        const auto selected = std::find_if(editor_registry_.list().begin(),
            editor_registry_.list().end(), [&](const auto& installation) {
                return installation.validation_state ==
                    EditorInstallationValidationState::Valid;
            });
        if (selected != editor_registry_.list().end()) {
            selected_editor_ = *selected;
            selected_editor_installation_id_ = selected->editor_id.value;
            selected_editor_runtime_ = core::EditorRuntimeContext::discover(
                selected->editor_executable, options_.development_root,
                options_.development_shader_root);
            runtime_context_.project_template_catalog_root =
                selected_editor_runtime_.template_root;
        }
        rebuild_editor_installation_view_models();

        const auto recent_result = project_controller_.load(
            runtime_context_.user_data.recent_projects_file);
        if (recent_result.damaged) {
            NEXUS_WARN(
                "Hub.RecentProjects: damaged configuration ignored: {}",
                recent_result.error);
            add_notice(
                HubNoticeSeverity::Warning,
                "Recent projects could not be loaded",
                "The saved recent-project list is damaged. Hub started with an empty list.");
        }
        NEXUS_INFO("Hub.RecentProjects: loaded count={} file='{}'",
            project_controller_.projects().size(),
            core::path_to_utf8(runtime_context_.user_data.recent_projects_file));

        if (!platform_.create_window(settings_.width, settings_.height, &error))
            return fail("Cannot create Hub window: " + error, 2);
        window_created_ = true;
        HubUiInitialization ui_initialization;
        auto hub_font_root = runtime_context_.hub_resources_root / "fonts";
#ifdef NEXUS_DEVELOPMENT_ROOT
        if (runtime_context_.development_compatibility)
            hub_font_root = std::filesystem::path(NEXUS_DEVELOPMENT_ROOT) / "assets/hub/fonts";
#endif
        ui_initialization.font_file = hub_font_root / "SourceHanSansSC-Medium.otf";
        ui_initialization.dark_theme = settings_.dark_theme;
        if (!platform_.initialize_ui(ui_initialization, &error))
            return fail("Cannot initialize Hub UI: " + error, 3);
        ui_initialized_ = true;

        const auto template_root = runtime_context_.project_template_catalog_root;
        project_templates_ = ProjectTemplateCatalog::scan(template_root);
        task_queue_.submit(HubTaskType::TemplateScan,
            "Scan Project templates", true,
            [template_root](HubTaskContext& context) {
                NEXUS_INFO("Hub.TemplateScan: started root='{}'",
                    core::path_to_utf8(template_root));
                context.report_progress(0.1f);
                if (context.cancellation_requested()) {
                    NEXUS_INFO("Hub.TemplateScan: cancelled");
                    return HubTaskExecutionResult{false, "Cancelled"};
                }
                const auto templates = ProjectTemplateCatalog::scan(template_root);
                context.report_progress(1.0f);
                NEXUS_INFO("Hub.TemplateScan: completed templates={}",
                    templates.size());
                return templates.empty()
                    ? HubTaskExecutionResult{false, "No Project templates found"}
                    : HubTaskExecutionResult{};
            });

        NEXUS_INFO(
            "Hub.Startup: ready recentProjects={} templates={}",
            project_controller_.projects().size(),
            project_templates_.size());
        while (!platform_.should_close()) {
            platform_.process_events();
            process_project_operations();
            poll_editor_startup();
            HubUiFrame frame;
            frame.projects = &project_controller_.visible_projects();
            frame.notices = &notices_;
            frame.errors = &error_presenter_.errors();
            frame.total_project_count = project_controller_.projects().size();
            frame.selected_project_uuid =
                project_controller_.selected_project_uuid();
            frame.search_query = project_controller_.search_query();
            frame.hub_version = core::current_hub_version();
            frame.language = settings_.language;
            frame.dark_theme = settings_.dark_theme;
            frame.editor_executable = selected_editor_
                ? selected_editor_->editor_executable : std::filesystem::path{};
            frame.current_log_file = Log::trace_log_path();
            const auto task_snapshot = task_queue_.snapshot();
            frame.active_task_count = task_queue_.active_count();
            frame.tasks = &task_snapshot;
            frame.status_text = status_text_;
            frame.editor_starting = startup_launch_.active;
            frame.editor_startup_failed = startup_launch_.failed;
            frame.editor_startup_project = startup_launch_.name;
            frame.editor_startup_stage = startup_launch_.stage;
            frame.editor_startup_detail = startup_launch_.detail;
            frame.editor_startup_seconds = startup_launch_.elapsed;
            frame.create_project = create_project_;
            frame.project_templates = &project_templates_;
            frame.locate_mismatch = locate_mismatch_;
            frame.editor_already_running = editor_already_running_;
            frame.engine_version_warning = engine_version_warning_;
            frame.missing_editor = missing_editor_;
            frame.editor_installations = &editor_installation_views_;
            frame.selected_editor_installation_id =
                selected_editor_installation_id_;
            frame.editor_version_conflict = editor_version_conflict_;
            frame.editors_root = runtime_context_.editors_root;
            frame.editor_registry_file =
                runtime_context_.editor_installation_registry_file;
            frame.automatic_editor_scan = settings_.automatic_editor_scan;
            frame.development_editor_available =
                runtime_context_.development_editor_candidate.has_value();
            handle_ui_actions(platform_.render_ui(frame));
        }

        WindowSettings final_settings;
        platform_.framebuffer_size(
            final_settings.width, final_settings.height);
        final_settings.language = settings_.language;
        final_settings.dark_theme = settings_.dark_theme;
        final_settings.automatic_editor_scan = settings_.automatic_editor_scan;
        safe_shutdown();
        if (!save_settings(final_settings, &error))
            NEXUS_WARN("Hub.Settings: save failed: {}", error);
        NEXUS_INFO("Hub.Startup: lifecycle completed normally");
        Log::shutdown();
        log_initialized_ = false;
        return 0;
    } catch (const std::exception& exception) {
        return fail(
            "Hub encountered an unexpected error: " +
            std::string(exception.what()), 4);
    }
}

HubApplication::WindowSettings HubApplication::load_settings() const {
    WindowSettings settings;
    std::ifstream stream(runtime_context_.hub_settings_file, std::ios::binary);
    if (!stream) return settings;
    try {
        const auto document = nlohmann::json::parse(stream);
        if (document.value("FormatVersion", 1) != 1)
            throw std::runtime_error("unsupported Hub settings format version");
        settings.width = document.value("WindowWidth", settings.width);
        settings.height = document.value("WindowHeight", settings.height);
        if (document.value("WindowLayoutVersion", 0) < 3) { settings.width = 1080; settings.height = 720; }
        settings.language = document.value("Language", settings.language);
        settings.dark_theme = document.value("DarkTheme", settings.dark_theme);
        settings.automatic_editor_scan = document.value(
            "AutomaticEditorScan", settings.automatic_editor_scan);
        if (settings.language != "zh" && settings.language != "en")
            settings.language = "zh";
        if (settings.width < 640 || settings.height < 400)
            throw std::runtime_error("window size is outside the supported range");
    } catch (const std::exception& exception) {
        NEXUS_WARN("Hub.Settings: damaged settings; defaults used: {}",
            exception.what());
        return {};
    }
    return settings;
}

bool HubApplication::save_settings(
    const WindowSettings& settings, std::string* error) const {
    auto temporary = runtime_context_.hub_settings_file;
    temporary += ".tmp";
    try {
        nlohmann::json document{
            {"FormatVersion", 1},
            {"WindowLayoutVersion", 3},
            {"WindowWidth", settings.width},
            {"WindowHeight", settings.height},
            {"Language", settings.language},
            {"DarkTheme", settings.dark_theme},
            {"AutomaticEditorScan", settings.automatic_editor_scan}};
        {
            std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
            if (!stream) throw std::runtime_error("cannot open temporary file");
            stream << document.dump(2) << '\n';
            if (!stream) throw std::runtime_error("cannot write temporary file");
        }
        std::error_code filesystem_error;
#ifdef _WIN32
        if (!MoveFileExW(temporary.c_str(), runtime_context_.hub_settings_file.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            filesystem_error = std::error_code(static_cast<int>(GetLastError()), std::system_category());
#else
        std::filesystem::rename(
            temporary, runtime_context_.hub_settings_file, filesystem_error);
#endif
        if (filesystem_error) throw std::runtime_error(filesystem_error.message());
        return true;
    } catch (const std::exception& exception) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        if (error) *error = exception.what();
        return false;
    }
}

void HubApplication::process_project_operations() {
    task_queue_.poll(8);
    const auto tasks = task_queue_.snapshot();
    if (locate_editor_result_) {
        std::optional<EditorInstallation> installation;
        std::string validation_error;
        bool ready = false;
        {
            std::lock_guard lock(locate_editor_result_->mutex);
            ready = locate_editor_result_->ready;
            if (ready) {
                installation = locate_editor_result_->installation;
                validation_error = locate_editor_result_->error;
            }
        }
        if (ready) {
            locate_editor_task_id_ = 0;
            locate_editor_result_.reset();
            if (!installation) {
                add_notice(HubNoticeSeverity::Error,
                    "Editor installation is invalid", validation_error);
            } else if (editor_registry_.find_by_id(
                           installation->editor_id.value)) {
                editor_registry_.update_installation(*installation);
                editor_registry_.save();
                rebuild_editor_installation_view_models();
                status_text_ = "Editor installation path updated";
            } else if (const auto* same_version =
                           editor_registry_.find_by_version(
                               installation->editor_version);
                       same_version && same_version->installation_root !=
                           installation->installation_root) {
                pending_editor_installation_ = *installation;
                editor_version_conflict_ = {true,
                    installation->editor_version,
                    same_version->installation_root,
                    installation->installation_root};
            } else {
                std::string error;
                if (editor_registry_.register_installation(
                        *installation, &error) &&
                    editor_registry_.save(&error)) {
                    rebuild_editor_installation_view_models();
                    status_text_ = "Local Editor installation registered";
                } else {
                    add_notice(HubNoticeSeverity::Error,
                        "Could not register Editor", error);
                }
            }
        }
    }
    for (auto iterator = pending_uninstalls_.begin();
         iterator != pending_uninstalls_.end();) {
        const auto found = std::find_if(tasks.begin(), tasks.end(),
            [&](const auto& task) { return task.task_id == iterator->task_id; });
        if (found != tasks.end() && (found->state == HubTaskState::Queued ||
            found->state == HubTaskState::Running)) {
            ++iterator;
            continue;
        }
        if (found != tasks.end() && found->state == HubTaskState::Completed) {
            if (selected_editor_installation_id_ ==
                iterator->installation.editor_id.value) {
                selected_editor_installation_id_.clear();
                selected_editor_.reset();
                selected_editor_runtime_ = {};
            }
            editor_registry_.remove_record(iterator->installation.editor_id.value);
            editor_registry_.save();
            rebuild_editor_installation_view_models();
            status_text_ = "Editor uninstalled";
        } else {
            status_text_ = "Editor uninstall failed";
            add_notice(HubNoticeSeverity::Error,
                "Editor uninstall failed",
                found == tasks.end() ? "Uninstall task result was lost" :
                    found->error + " You can retry Uninstall.");
        }
        iterator = pending_uninstalls_.erase(iterator);
    }
    for (auto iterator = pending_installs_.begin();
         iterator != pending_installs_.end();) {
        const auto found = std::find_if(tasks.begin(), tasks.end(),
            [&](const auto& task) { return task.task_id == iterator->task_id; });
        if (found != tasks.end() && (found->state == HubTaskState::Queued ||
            found->state == HubTaskState::Running)) { ++iterator; continue; }
        if (found != tasks.end() && found->state == HubTaskState::Completed) {
            auto loaded = EditorInstallationRegistry::load(
                runtime_context_.editor_installation_registry_file);
            editor_registry_ = std::move(loaded.registry);
            rebuild_editor_installation_view_models();
            status_text_ = "Editor installation completed";
        } else {
            status_text_ = "Editor installation failed";
            add_notice(HubNoticeSeverity::Error, "Editor installation failed",
                found == tasks.end() ? "Installation task result was lost" :
                    found->error + " You can retry installation.");
        }
        iterator = pending_installs_.erase(iterator);
    }
    editor_launch_service_.refresh_process_states();
    project_controller_.poll_validation_results();
    const auto validation_count = project_controller_.active_validation_count();
    if (validation_count != 0 && validation_task_id_ == 0)
    {
        validation_task_id_ = task_queue_.begin_external(
            HubTaskType::ProjectValidation, "Validate Project", true,
            [this] { project_controller_.clear_selection(); });
        NEXUS_INFO("Hub.ProjectValidation: started activeJobs={}",
            validation_count);
    }
    else if (validation_count == 0 && validation_task_id_ != 0) {
        task_queue_.update_external(validation_task_id_,
            HubTaskState::Completed, 1.0f);
        validation_task_id_ = 0;
        NEXUS_INFO("Hub.ProjectValidation: completed");
    }
    if (auto relocation = project_controller_.take_relocation_result()) {
        switch (relocation->status) {
        case HubProjectRelocationStatus::Relocated:
            status_text_ = "Project location updated";
            break;
        case HubProjectRelocationStatus::UuidMismatch:
            locate_mismatch_.visible = true;
            locate_mismatch_.original_project_name =
                relocation->original_project_name;
            locate_mismatch_.original_project_uuid =
                relocation->original_project_uuid;
            locate_mismatch_.candidate_project_name =
                relocation->candidate.context.project_name;
            locate_mismatch_.candidate_project_uuid =
                relocation->candidate.context.project_uuid;
            locate_mismatch_.candidate_project_file =
                relocation->candidate.context.project_file;
            located_candidate_ = std::move(relocation->candidate);
            status_text_ = "Located file belongs to another Project";
            break;
        case HubProjectRelocationStatus::Failed: {
            const auto& failure = relocation->candidate;
            error_presenter_.present(failure);
            NEXUS_ERROR("Locate Project failed [{}]: {} path='{}' reason='{}'",
                core::project_load_error_name(failure.error),
                relocation->error_message,
                core::path_to_utf8(failure.related_path),
                failure.underlying_error);
            status_text_ = "Locate Project failed";
            break;
        }
        case HubProjectRelocationStatus::Cancelled:
            status_text_ = "Locate Project cancelled";
            break;
        }
    }
    if (open_existing_project_job_.active())
        status_text_ = "Validating existing Project";
    if (const auto opened = open_existing_project_job_.take_ready_result()) {
        if (open_project_task_id_ != 0) {
            task_queue_.update_external(open_project_task_id_,
                opened->load_result.success ? HubTaskState::Completed :
                    HubTaskState::Failed,
                1.0f, opened->load_result.success ? std::string{} :
                    opened->load_result.message);
            open_project_task_id_ = 0;
        }
        if (opened->load_result.success) {
            std::string error;
            if (project_controller_.add_project(opened->load_result, &error)) {
                status_text_ = "Project added: " +
                    opened->load_result.context.project_name;
                NEXUS_INFO("Hub.RecentProjects: updated uuid='{}' path='{}'",
                    opened->load_result.context.project_uuid,
                    core::path_to_utf8(
                        opened->load_result.context.project_file));
                launch_editor(opened->load_result.context,
                    opened->load_result.descriptor.engine_version);
            } else {
                add_notice(HubNoticeSeverity::Error,
                    "Recent Projects update failed", error);
            }
        } else {
            const auto& failure = opened->load_result;
            status_text_ = "Open Existing Project failed";
            error_presenter_.present(failure);
            NEXUS_ERROR("Project load failed [{}]: {} path='{}' reason='{}'",
                core::project_load_error_name(failure.error), failure.message,
                core::path_to_utf8(failure.related_path),
                failure.underlying_error);
        }
    }
    if (const auto ticket = project_creation_job_.ticket();
        ticket && project_creation_job_.active()) {
        create_project_.task_running = true;
        create_project_.task_state =
            hub_project_creation_state_name(ticket->state());
        switch (ticket->state()) {
        case HubProjectCreationState::Preparing: create_project_.task_progress = 0.15f; break;
        case HubProjectCreationState::CopyingTemplate: create_project_.task_progress = 0.40f; break;
        case HubProjectCreationState::Validating: create_project_.task_progress = 0.65f; break;
        case HubProjectCreationState::Publishing: create_project_.task_progress = 0.85f; break;
        default: break;
        }
        status_text_ = "Creating Project: " + create_project_.task_state;
        if (creation_task_id_ != 0)
            task_queue_.update_external(creation_task_id_, HubTaskState::Running,
                create_project_.task_progress);
    }
    const auto completed = project_creation_job_.take_ready_result();
    if (!completed) return;
    if (creation_task_id_ != 0) {
        task_queue_.update_external(creation_task_id_,
            completed->creation.success ? HubTaskState::Completed :
                HubTaskState::Failed,
            completed->creation.success ? 1.0f : 0.0f,
            completed->creation.success ? std::string{} :
                completed->creation.message);
        creation_task_id_ = 0;
    }
    create_project_.task_running = false;
    create_project_.task_state =
        hub_project_creation_state_name(completed->state);
    create_project_.task_progress = completed->state ==
        HubProjectCreationState::Completed ? 1.0f : 0.0f;
    if (completed->creation.success) {
        core::ProjectLoadResult loaded;
        loaded.success = true;
        loaded.descriptor = completed->creation.descriptor;
        loaded.context = completed->creation.context;
        std::string error;
        if (!project_controller_.add_project(loaded, &error))
            add_notice(HubNoticeSeverity::Warning, "Project created",
                "The Project was created, but could not be added to Recent Projects: " + error);
        status_text_ = "Project created: " +
            completed->creation.context.project_name;
        NEXUS_INFO("Hub.ProjectCreation: transaction committed project='{}'",
            core::path_to_utf8(completed->creation.context.project_file));
        if (create_project_.launch_editor_after_create) {
            if (const auto* creation_editor = editor_registry_.find_by_id(
                    creation_editor_installation_id_)) {
                selected_editor_ = *creation_editor;
                selected_editor_installation_id_ =
                    creation_editor->editor_id.value;
            }
            launch_editor(completed->creation.context,
                completed->creation.descriptor.engine_version);
        }
        creation_editor_installation_id_.clear();
        create_project_.visible = false;
    } else {
        const auto& failure = completed->creation;
        std::string detail = failure.message;
        if (!failure.related_path.empty())
            detail += "\nPath: " + core::path_to_utf8(failure.related_path);
        if (!failure.underlying_error.empty())
            detail += "\nReason: " + failure.underlying_error;
        create_project_.validation_message = detail;
        create_project_.validation_field = creation_error_field(failure.error);
        create_project_.can_create = true;
        status_text_ = "Project creation failed";
        error_presenter_.present(failure);
        NEXUS_ERROR("Hub.ProjectCreation: transaction failed stage={} error={} path='{}' reason='{}'",
            hub_project_creation_stage_name(failure.stage),
            static_cast<unsigned>(failure.error),
            core::path_to_utf8(failure.related_path), failure.underlying_error);
    }
}

void HubApplication::handle_ui_actions(const HubUiActions& actions) {
    if (actions.dismiss_editor_startup && !startup_launch_.active)
        startup_launch_.failed = false;
    if (actions.automatic_editor_scan) {
        settings_.automatic_editor_scan = *actions.automatic_editor_scan;
        std::string error;
        if (!save_settings(settings_, &error)) add_notice(
            HubNoticeSeverity::Error, "Could not save Hub settings", error);
    }
    if (actions.rescan_editors_requested) {
        const auto scanned = EditorInstallationScanner::scan(
            runtime_context_.editors_root);
        reconcile_editor_installations(editor_registry_, scanned);
        editor_registry_.save();
        rebuild_editor_installation_view_models();
        status_text_ = "Editor installations rescanned";
    }
    if (actions.open_editors_root_requested) {
        const auto result = platform_.show_in_file_manager(
            runtime_context_.editors_root);
        if (!result.success) add_notice(HubNoticeSeverity::Error,
            "Could not open Editors directory", result.message);
    }
    const auto start_package_install = [&](const std::filesystem::path& package,
        EditorVersionConflictPolicy policy) {
        const auto root = runtime_context_.editors_root;
        const auto registry = editor_registry_;
        const auto task_id = task_queue_.submit(HubTaskType::EditorInstall,
            "Verifying Editor package", true,
            [package, root, registry, policy](HubTaskContext& task) {
                const auto result = EditorInstallationService::install_local_package(
                    package, root, registry, policy,
                    [&](EditorInstallationStage stage, float progress) {
                        task.report_status(editor_installation_stage_name(stage), progress);
                    }, [&] { return task.cancellation_requested(); });
                return HubTaskExecutionResult{result.success, result.message};
            });
        pending_installs_.push_back({task_id, package});
        status_text_ = "Installing Editor in background";
    };
    if (actions.install_editor_package_requested) {
        std::string error;
        if (const auto package = platform_.choose_editor_package(&error)) {
            const auto verified = EditorDistributionPackageService::validate(*package);
            if (!verified.success()) {
                add_notice(HubNoticeSeverity::Error,
                    "Editor package validation failed", verified.message);
            } else if (editor_registry_.find_by_version(
                           verified.manifest.editor_version)) {
                pending_editor_package_ = *package;
                editor_version_conflict_ = {true, verified.manifest.editor_version,
                    editor_registry_.find_by_version(verified.manifest.editor_version)
                        ->installation_root, *package};
            } else start_package_install(*package,
                EditorVersionConflictPolicy::Cancel);
        } else if (!error.empty()) add_notice(HubNoticeSeverity::Error,
            "Editor package selection failed", error);
    }
    if (actions.uninstall_editor_installation_id) {
        if (const auto* editor = find_editor_installation(
                *actions.uninstall_editor_installation_id)) {
            editor_launch_service_.refresh_process_states();
            const bool unique_match = std::any_of(
                project_controller_.projects().begin(),
                project_controller_.projects().end(), [&](const auto& project) {
                    if (project.engine_version != editor->editor_version) return false;
                    return std::count_if(editor_registry_.list().begin(),
                        editor_registry_.list().end(), [&](const auto& candidate) {
                            return candidate.editor_version == project.engine_version &&
                                candidate.validation_state ==
                                    EditorInstallationValidationState::Valid;
                        }) == 1;
                });
            const auto validation = EditorUninstallService::validate(*editor,
                runtime_context_.editors_root,
                editor_launch_service_.processes(), unique_match);
            if (!validation.success) {
                add_notice(HubNoticeSeverity::Warning,
                    "Editor cannot be uninstalled", validation.message);
            } else {
                const auto installation = *editor;
                const auto editors_root = runtime_context_.editors_root;
                const auto task_id = task_queue_.submit(
                    HubTaskType::EditorUninstall,
                    "Uninstall Editor " + editor->editor_version, false,
                    [installation, editors_root](HubTaskContext&) {
                        const auto result = EditorUninstallService::uninstall_validated(
                            installation, editors_root);
                        return HubTaskExecutionResult{result.success, result.message};
                    });
                pending_uninstalls_.push_back({task_id, installation});
                status_text_ = "Uninstalling Editor in background";
            }
        }
    }
    if (actions.register_development_editor_installation_id) {
        if (const auto* existing = editor_registry_.find_by_id(
                *actions.register_development_editor_installation_id)) {
            auto persistent = *existing;
            persistent.development_candidate = false;
            persistent.editor_id.value = "registered-" +
                persistent.editor_id.value;
            std::string error;
            editor_registry_.remove_record(
                *actions.register_development_editor_installation_id);
            if (editor_registry_.register_installation(persistent, &error) &&
                editor_registry_.save(&error)) {
                rebuild_editor_installation_view_models();
                status_text_ = "Development Editor registered permanently";
            } else add_notice(HubNoticeSeverity::Error,
                "Could not register Development Editor", error);
        }
    }
    if (actions.missing_editor_go_to_installs_requested) {
        missing_editor_ = {};
        status_text_ = "Open the Installs page to repair the required Editor";
    }
    if (actions.missing_editor_locate_requested) {
        HubUiActions locate;
        locate.locate_editor_requested = true;
        missing_editor_ = {};
        handle_ui_actions(locate);
    }
    if (actions.missing_editor_cancel_requested) {
        missing_editor_ = {};
        pending_missing_editor_project_file_.clear();
        status_text_ = "Project open cancelled";
    }
    if (actions.locate_editor_requested) {
        std::string selection_error;
        const auto root = platform_.choose_editor_directory(
            &selection_error);
        if (root) {
#ifdef _WIN32
            constexpr auto required_platform = EditorPlatform::Windows;
            constexpr auto required_architecture = EditorArchitecture::X64;
#else
            constexpr auto required_platform = EditorPlatform::Linux;
            constexpr auto required_architecture = EditorArchitecture::Unknown;
#endif
            if (locate_editor_task_id_ != 0) {
                status_text_ = "Editor validation is already running";
            } else {
                auto result = std::make_shared<LocateEditorResult>();
                locate_editor_result_ = result;
                const auto selected_root = *root;
                locate_editor_task_id_ = task_queue_.submit(
                    HubTaskType::EditorInstall, "Validate local Editor", true,
                    [selected_root, result](HubTaskContext& context) {
                        context.report_progress(0.1f);
                        const auto loaded = EditorManifestLoader::load(
                            selected_root, required_platform,
                            required_architecture);
                        std::optional<EditorInstallation> installation;
                        std::string error;
                        if (!loaded.success()) {
                            error = loaded.message + "\nPath: " +
                                core::path_to_utf8(loaded.manifest_file);
                        } else if (!context.cancellation_requested()) {
                            EditorInstallation candidate;
                            candidate.editor_id.value = loaded.manifest.editor_id;
                            candidate.editor_version = loaded.manifest.editor_version;
                            candidate.installation_root = selected_root;
                            candidate.editor_executable = loaded.resolved_executable;
                            candidate.platform = loaded.manifest.platform;
                            candidate.architecture = loaded.manifest.architecture;
                            candidate.installed_time =
                                std::chrono::system_clock::now();
                            const auto validation = validate_editor_installation(
                                candidate, required_platform,
                                required_architecture);
                            if (validation.valid()) installation = candidate;
                            else error = validation.error_message;
                        }
                        context.report_progress(1.0f);
                        const bool success = installation.has_value();
                        const std::string task_error = error;
                        {
                            std::lock_guard lock(result->mutex);
                            result->installation = std::move(installation);
                            result->error = std::move(error);
                            result->ready = true;
                        }
                        return success
                            ? HubTaskExecutionResult{}
                            : HubTaskExecutionResult{false, task_error};
                    });
                status_text_ = "Validating local Editor";
            }
        } else if (!selection_error.empty()) {
            add_notice(HubNoticeSeverity::Error,
                "Editor directory selection failed", selection_error);
        }
    }
    if (!pending_editor_package_.empty() &&
        actions.keep_both_editor_versions_requested) {
        start_package_install(pending_editor_package_,
            EditorVersionConflictPolicy::InstallAlongside);
        pending_editor_package_.clear();
        editor_version_conflict_ = {};
    } else if (!pending_editor_package_.empty() &&
        (actions.replace_editor_version_requested ||
         actions.cancel_editor_version_conflict_requested)) {
        pending_editor_package_.clear();
        editor_version_conflict_ = {};
    } else if ((actions.replace_editor_version_requested ||
            actions.keep_both_editor_versions_requested) &&
        pending_editor_installation_) {
        std::string error;
        if (actions.replace_editor_version_requested) {
            if (const auto* existing = editor_registry_.find_by_version(
                    pending_editor_installation_->editor_version))
                editor_registry_.remove_record(existing->editor_id.value);
        }
        if (!editor_registry_.register_installation(
                *pending_editor_installation_, &error) ||
            !editor_registry_.save(&error))
            add_notice(HubNoticeSeverity::Error,
                "Could not register Editor", error);
        else {
            rebuild_editor_installation_view_models();
            status_text_ = "Local Editor installation registered";
        }
        pending_editor_installation_.reset();
        editor_version_conflict_ = {};
    }
    if (actions.cancel_editor_version_conflict_requested) {
        pending_editor_installation_.reset();
        editor_version_conflict_ = {};
    }
    if (actions.selected_editor_installation_id) {
        if (const auto* editor = find_editor_installation(
                *actions.selected_editor_installation_id)) {
            if (editor->validation_state !=
                EditorInstallationValidationState::Valid) {
                status_text_ = "Damaged or missing Editor cannot be selected";
            } else {
            selected_editor_installation_id_ = editor->editor_id.value;
            selected_editor_ = *editor;
            selected_editor_runtime_ = core::EditorRuntimeContext::discover(
                editor->editor_executable, options_.development_root,
                options_.development_shader_root);
            rebuild_editor_installation_view_models();
            }
        }
    }
    if (actions.show_editor_installation_id) {
        if (const auto* editor = find_editor_installation(
                *actions.show_editor_installation_id)) {
            const auto result = platform_.show_in_file_manager(
                editor->editor_executable);
            if (!result.success)
                add_notice(HubNoticeSeverity::Error,
                    "Editor path operation failed", result.message);
        }
    }
    if (actions.copy_editor_installation_path_id) {
        if (const auto* editor = find_editor_installation(
                *actions.copy_editor_installation_path_id)) {
            const auto result = platform_.copy_project_path(
                editor->installation_root);
            status_text_ = result.success
                ? "Editor installation path copied"
                : "Copy Editor installation path failed";
        }
    }
    if (actions.remove_editor_installation_id) {
        const auto removed_id = *actions.remove_editor_installation_id;
        if (editor_registry_.remove_record(removed_id)) {
            editor_registry_.save();
            if (selected_editor_installation_id_ == removed_id) {
                selected_editor_installation_id_.clear();
                selected_editor_.reset();
                selected_editor_runtime_ = {};
            }
            rebuild_editor_installation_view_models();
            status_text_ = "Editor installation removed from list";
        }
    }
    if (actions.language || actions.dark_theme) {
        if (actions.language) settings_.language = *actions.language;
        if (actions.dark_theme) settings_.dark_theme = *actions.dark_theme;
        platform_.framebuffer_size(settings_.width, settings_.height);
        std::string settings_error;
        if (!save_settings(settings_, &settings_error))
            add_notice(HubNoticeSeverity::Error,
                settings_.language == "zh" ? "设置保存失败" : "Settings save failed",
                settings_error);
    }
    if (actions.focus_existing_editor_requested && pending_duplicate_launch_) {
        std::string error;
        if (editor_launch_service_.focus_existing(
                pending_duplicate_launch_->project.project_uuid, &error))
            status_text_ = "Focused existing Editor";
        else
            add_notice(HubNoticeSeverity::Error,
                "Could not focus Editor", error);
        pending_duplicate_launch_.reset();
        editor_already_running_ = {};
    }
    if (actions.launch_new_editor_requested && pending_duplicate_launch_) {
        const auto pending = *pending_duplicate_launch_;
        pending_duplicate_launch_.reset();
        editor_already_running_ = {};
        launch_editor(pending.project, pending.engine_version, true, true);
    }
    if (actions.cancel_editor_launch_requested) {
        pending_duplicate_launch_.reset();
        editor_already_running_ = {};
        status_text_ = "Editor launch cancelled";
    }
    if (actions.confirm_version_warning_requested && pending_version_warning_) {
        const auto pending = *pending_version_warning_;
        pending_version_warning_.reset();
        engine_version_warning_ = {};
        launch_editor(pending.project, pending.engine_version, true);
    }
    if (actions.cancel_version_warning_requested) {
        pending_version_warning_.reset();
        engine_version_warning_ = {};
        status_text_ = "Editor launch cancelled";
    }
    if (actions.add_located_as_new_requested && located_candidate_) {
        std::string error;
        if (project_controller_.add_project(*located_candidate_, &error))
            status_text_ = "Project added: " +
                located_candidate_->context.project_name;
        else
            add_notice(HubNoticeSeverity::Error,
                "Could not add Project", error);
        located_candidate_.reset();
        locate_mismatch_ = {};
    }
    if (actions.cancel_locate_mismatch_requested) {
        located_candidate_.reset();
        locate_mismatch_ = {};
        status_text_ = "Locate Project cancelled; original record unchanged";
    }
    if (actions.search_query)
        project_controller_.set_search_query(*actions.search_query);
    if (actions.clear_search_requested)
        project_controller_.set_search_query({});
    if (actions.dismiss_notice_id) {
        notices_.erase(std::remove_if(notices_.begin(), notices_.end(),
            [&](const HubUiNotice& notice) {
                return notice.notice_id == *actions.dismiss_notice_id;
            }), notices_.end());
    }
    if (actions.dismiss_error_id)
        error_presenter_.dismiss(*actions.dismiss_error_id);
    if (actions.open_error_log_id) {
        const auto found = std::find_if(error_presenter_.errors().begin(),
            error_presenter_.errors().end(), [&](const HubPresentedError& error) {
                return error.error_id == *actions.open_error_log_id;
            });
        if (found != error_presenter_.errors().end()) {
            const auto result = platform_.reveal_log_file(found->log_file);
            if (!result.success)
                add_notice(HubNoticeSeverity::Warning,
                    "Could not open Hub log", result.message);
        }
    }
    if (actions.open_current_log_requested) {
        const auto result = platform_.reveal_log_file(Log::trace_log_path());
        if (!result.success)
            add_notice(HubNoticeSeverity::Warning,
                "Could not open Hub log", result.message);
    }
    if (actions.selected_project_uuid) {
        project_controller_.select_project(*actions.selected_project_uuid);
        status_text_ = "Validating selected project";
    }
    if (actions.refresh_requested) {
        std::string error;
        status_text_ = project_controller_.refresh(&error)
            ? "Project list refreshed"
            : "Refresh failed: " + error;
    }
    if (actions.new_project_requested) {
        create_project_.visible = true;
        create_project_.template_name = "Empty";
        create_project_.editor_installation_id.clear();
        refresh_create_project_preview();
        status_text_ = "Create a new Project";
    }
    if (actions.close_create_project_requested &&
        !create_project_.task_running) {
        create_project_.visible = false;
        status_text_ = "Project creation cancelled";
    }
    if (actions.create_project_name) {
        create_project_.project_name = *actions.create_project_name;
        refresh_create_project_preview();
    }
    if (actions.create_project_template) {
        create_project_.template_name = *actions.create_project_template;
        refresh_create_project_preview();
    }
    if (actions.create_project_editor_installation_id) {
        create_project_.editor_installation_id =
            *actions.create_project_editor_installation_id;
        refresh_create_project_preview();
    }
    if (actions.launch_editor_after_create)
        create_project_.launch_editor_after_create =
            *actions.launch_editor_after_create;
    if (actions.browse_project_parent_requested) {
        std::string error;
        const auto directory = platform_.choose_directory(&error);
        if (directory) {
            create_project_.parent_directory = *directory;
            refresh_create_project_preview();
        } else if (!error.empty()) {
            create_project_.validation_message = error;
            create_project_.validation_field = HubCreateProjectField::ParentDirectory;
            create_project_.can_create = false;
        }
    }
    if (actions.create_project_requested && create_project_.can_create) {
        const auto* creation_editor = editor_registry_.find_by_id(
            create_project_.editor_installation_id);
        if (!creation_editor) {
            create_project_.can_create = false;
            create_project_.validation_message = "Select a valid Editor version";
            create_project_.validation_field = HubCreateProjectField::Editor;
            return;
        }
        core::ProjectCreationRequest request;
        request.parent_directory = create_project_.parent_directory;
        request.project_name = create_project_.project_name;
        request.template_name = create_project_.template_name;
        request.editor_version = creation_editor->editor_version;
        auto creation_runtime = core::EditorRuntimeContext::discover(
            creation_editor->editor_executable, options_.development_root,
            options_.development_shader_root);
        if (project_creation_job_.start(request, creation_runtime)) {
            creation_editor_installation_id_ = creation_editor->editor_id.value;
            creation_task_id_ = task_queue_.begin_external(
                HubTaskType::ProjectCreation,
                "Create Project: " + request.project_name);
            create_project_.task_running = true;
            create_project_.task_state = "Preparing";
            create_project_.task_progress = 0.10f;
            create_project_.can_create = false;
            status_text_ = "Creating Project: Preparing";
        }
    }
    if (actions.open_project_requested) {
        std::string error;
        const auto selected_file = platform_.choose_project_file(&error);
        if (selected_file) {
            if (selected_file->extension() != ".project") {
                add_notice(HubNoticeSeverity::Error,
                    "Invalid Project selection",
                    "Open Existing Project requires an explicit .project file.");
            } else if (open_existing_project_job_.start(*selected_file)) {
                open_project_task_id_ = task_queue_.begin_external(
                    HubTaskType::ProjectValidation,
                    "Open Existing Project");
                status_text_ = "Validating existing Project";
            } else {
                add_notice(HubNoticeSeverity::Warning,
                    "Project validation already running",
                    "Wait for the current Open Existing Project task to finish.");
            }
        } else if (!error.empty()) {
            add_notice(HubNoticeSeverity::Error,
                "Project file selection failed", error);
        }
    }
    if (actions.open_project_uuid) {
        const auto project = std::find_if(
            project_controller_.projects().begin(),
            project_controller_.projects().end(),
            [&](const HubProjectViewModel& value) {
                return value.project_uuid == *actions.open_project_uuid;
            });
        if (project != project_controller_.projects().end() &&
            project->path_available &&
            open_existing_project_job_.start(project->project_file)) {
            open_project_task_id_ = task_queue_.begin_external(
                HubTaskType::ProjectValidation,
                "Validate Project before launch");
            status_text_ = "Validating Project before Editor launch";
        }
    }
    if (actions.show_in_explorer_uuid) {
        const auto project = std::find_if(
            project_controller_.projects().begin(),
            project_controller_.projects().end(),
            [&](const HubProjectViewModel& value) {
                return value.project_uuid == *actions.show_in_explorer_uuid;
            });
        if (project != project_controller_.projects().end()) {
            const auto result = platform_.show_in_file_manager(
                project->project_file);
            if (!result.success) {
                status_text_ = "Show In Explorer failed";
                add_notice(HubNoticeSeverity::Error,
                    "Path operation failed",
                    std::string(hub_shell_error_name(result.error)) +
                        ": " + result.message + "\nPath: " +
                        core::path_to_utf8(result.related_path));
            }
        }
    }
    if (actions.copy_project_path_uuid) {
        const auto project = std::find_if(
            project_controller_.projects().begin(),
            project_controller_.projects().end(),
            [&](const HubProjectViewModel& value) {
                return value.project_uuid == *actions.copy_project_path_uuid;
            });
        if (project != project_controller_.projects().end()) {
            const auto result = platform_.copy_project_path(
                project->project_file);
            if (result.success) {
                status_text_ = "Project path copied";
            } else {
                status_text_ = "Copy Project path failed";
                add_notice(HubNoticeSeverity::Error,
                    "Path operation failed",
                    std::string(hub_shell_error_name(result.error)) +
                        ": " + result.message + "\nPath: " +
                        core::path_to_utf8(result.related_path));
            }
        }
    }
    if (actions.remove_from_list_uuid) {
        std::string error;
        status_text_ = project_controller_.remove_from_list(
            *actions.remove_from_list_uuid, &error)
            ? "Project removed from Recent Projects"
            : "Remove From List failed: " + error;
    }
    if (actions.locate_project_uuid) {
        std::string error;
        const auto selected_file = platform_.choose_project_file(&error);
        if (selected_file) {
            status_text_ = project_controller_.request_relocation(
                *actions.locate_project_uuid, *selected_file, &error)
                ? "Validating relocated Project"
                : "Locate Project failed: " + error;
        } else if (!error.empty()) {
            status_text_ = "Locate Project failed: " + error;
        }
    }
}

bool HubApplication::launch_editor(const core::ProjectContext& project,
    std::string_view engine_version,
    bool allow_version_warning,
    bool allow_new_instance) {
    if (startup_launch_.active) {
        status_text_ = "An Editor is still starting; please wait";
        return false;
    }
    const auto launch_task = task_queue_.begin_external(
        HubTaskType::EditorLaunch, "Launch Editor: " + project.project_name);
    core::ProjectDescriptor descriptor;
    descriptor.engine_version = std::string(engine_version);
    const auto resolution = EditorVersionResolver::resolve(
        descriptor, editor_registry_);
    const EditorInstallation* launch_editor = resolution.selected;
    if (resolution.resolution == EditorVersionResolution::CompatibleMatch &&
        !allow_version_warning && launch_editor) {
        pending_version_warning_ = PendingEditorLaunch{
            project, std::string(engine_version)};
        engine_version_warning_.visible = true;
        engine_version_warning_.project_name = project.project_name;
        engine_version_warning_.project_version = std::string(engine_version);
        engine_version_warning_.editor_version = launch_editor->editor_version;
        engine_version_warning_.reason = resolution.reason;
        status_text_ = "Compatible Editor confirmation required";
        return false;
    }
    if (!launch_editor || resolution.resolution ==
            EditorVersionResolution::VersionMissing ||
        resolution.resolution == EditorVersionResolution::InstallationMissing ||
        resolution.resolution == EditorVersionResolution::InstallationDamaged ||
        resolution.resolution == EditorVersionResolution::Incompatible) {
        status_text_ = resolution.reason;
        missing_editor_.visible = true;
        missing_editor_.project_name = project.project_name;
        missing_editor_.required_version = std::string(engine_version);
        missing_editor_.reason = resolution.reason;
        missing_editor_.installed_versions.clear();
        for (const auto& editor : editor_registry_.list())
            missing_editor_.installed_versions.push_back(
                editor.editor_version + " (" +
                (editor.validation_state == EditorInstallationValidationState::Valid
                    ? "Valid" : "Damaged") + ")");
        pending_missing_editor_project_file_ = project.project_file;
        return false;
    }
    // Unique request identity, never a shared fixed ready-file from an old run.
    std::string token;
    std::random_device random;
    for (int i = 0; i < 32; ++i) token += "0123456789abcdef"[random() & 15];
    const auto status_file = runtime_context_.user_data.root / "Startup" / token / "startup.json";
    std::error_code channel_error;
    std::filesystem::create_directories(status_file.parent_path(), channel_error);
    if (channel_error || !core::startup::write(status_file, {token, project.project_uuid})) {
        task_queue_.update_external(launch_task, HubTaskState::Failed, 0, "Cannot create startup status channel");
        add_notice(HubNoticeSeverity::Error, "Editor launch failed", "Cannot create startup status channel: " + core::path_to_utf8(status_file));
        return false;
    }
    const auto result = editor_launch_service_.launch(project, *launch_editor,
        allow_new_instance, status_file, token);
    task_queue_.update_external(launch_task,
        result.success ? HubTaskState::Running : HubTaskState::Failed,
        0.0f,
        result.success ? std::string{} : result.message);
    if (result.success) {
        startup_launch_ = {};
        startup_launch_.active = true;
        startup_launch_.pid = result.process_id;
        startup_launch_.task = launch_task;
        startup_launch_.status_file = status_file;
        startup_launch_.logs = project.logs_root;
        startup_launch_.token = token;
        startup_launch_.project = project.project_uuid;
        startup_launch_.name = project.project_name;
        startup_launch_.stage = "Starting Editor";
        startup_launch_.started = std::chrono::steady_clock::now();
        status_text_ = "Starting Editor: " + project.project_name;
        NEXUS_INFO("Hub.EditorProcess: launched pid={} executable='{}' project='{}'",
            result.process_id,
            core::path_to_utf8(result.editor_executable),
            core::path_to_utf8(project.project_file));
        return true;
    }
    // No child owns this request on spawn failure / duplicate detection.
    std::filesystem::remove(status_file, channel_error);
    std::filesystem::remove(status_file.parent_path(), channel_error);
    if (result.error == EditorLaunchError::AlreadyRunning &&
        result.existing_process) {
        pending_duplicate_launch_ = PendingEditorLaunch{
            project, std::string(engine_version)};
        editor_already_running_.visible = true;
        editor_already_running_.project_name = project.project_name;
        editor_already_running_.project_uuid = project.project_uuid;
        editor_already_running_.process_id =
            result.existing_process->process_id;
        status_text_ = "Project is already open";
        return false;
    }
    if (result.error == EditorLaunchError::VersionWarning) {
        const auto compatibility = core::check_engine_version_compatibility(
            engine_version);
        pending_version_warning_ = PendingEditorLaunch{
            project, std::string(engine_version)};
        engine_version_warning_.visible = true;
        engine_version_warning_.project_name = project.project_name;
        engine_version_warning_.project_version =
            compatibility.project_version.empty() ? "Not specified" :
                compatibility.project_version;
        engine_version_warning_.editor_version = compatibility.editor_version;
        engine_version_warning_.reason = compatibility.reason;
        status_text_ = "Engine version confirmation required";
        return false;
    }
    std::string detail = std::string(editor_launch_error_name(result.error)) +
        ": " + result.message + "\nExecutable: " +
        core::path_to_utf8(result.editor_executable);
    if (!result.arguments.empty()) {
        detail += "\nArguments:";
        for (const auto& argument : result.arguments)
            detail += " " + argument;
    }
    if (!result.system_error.empty())
        detail += "\nSystem error: " + result.system_error;
    const bool incompatible = result.error ==
        EditorLaunchError::VersionIncompatible;
    error_presenter_.present(result);
    status_text_ = incompatible ? "Project cannot be opened by this Editor" :
        "Editor launch failed";
    NEXUS_ERROR("Hub.EditorProcess: launch failed [{}] executable='{}' project='{}' systemError='{}'",
        editor_launch_error_name(result.error),
        core::path_to_utf8(result.editor_executable),
        core::path_to_utf8(project.project_file), result.system_error);
    return false;
}

void HubApplication::refresh_create_project_preview() {
    create_project_.validation_field = HubCreateProjectField::None;
    core::ProjectCreationRequest request;
    request.parent_directory = create_project_.parent_directory;
    request.project_name = create_project_.project_name;
    request.template_name = create_project_.template_name;
    const auto* creation_editor = editor_registry_.find_by_id(
        create_project_.editor_installation_id);
    if (!creation_editor || creation_editor->validation_state !=
            EditorInstallationValidationState::Valid) {
        create_project_.can_create = false;
        create_project_.validation_message =
            "No valid Editor version is selected";
        create_project_.validation_field = HubCreateProjectField::Editor;
        return;
    }
    request.editor_version = creation_editor->editor_version;
    const auto* project_template = ProjectTemplateCatalog::find(
        project_templates_, request.template_name);
    if (project_template == nullptr || !project_template->available) {
        create_project_.can_create = false;
        create_project_.validation_message = project_template == nullptr
            ? "The selected Project template is not installed"
            : project_template->error_message;
        create_project_.validation_field = HubCreateProjectField::Template;
        if (project_template != nullptr) {
            error_presenter_.present(*project_template);
            NEXUS_ERROR("Hub.TemplateScan: template unavailable id='{}' root='{}' reason='{}'",
                project_template->template_id,
                core::path_to_utf8(project_template->template_root),
                project_template->error_message);
        }
        create_project_.project_root.clear();
        create_project_.project_file.clear();
        return;
    }
    const auto template_compatibility =
        ProjectTemplateCatalog::check_compatibility(
            *project_template, creation_editor->editor_version);
    if (template_compatibility.compatibility ==
        core::EngineVersionCompatibility::Incompatible) {
        create_project_.can_create = false;
        create_project_.validation_message = template_compatibility.reason;
        create_project_.validation_field = HubCreateProjectField::Template;
        return;
    }
    const auto creation_runtime = core::EditorRuntimeContext::discover(
        creation_editor->editor_executable, options_.development_root,
        options_.development_shader_root);
    const auto preview = core::ProjectCreationService::validate_request(
        request, creation_runtime);
    create_project_.can_create = preview.success;
    create_project_.validation_field = preview.success
        ? (preview.sanitized_project_name == request.project_name ? HubCreateProjectField::None : HubCreateProjectField::Name)
        : creation_error_field(preview.error);
    create_project_.validation_message = preview.success
        ? (preview.sanitized_project_name == request.project_name
            ? "Ready to create"
            : "The project name will be normalized to '" +
                preview.sanitized_project_name + "'.")
        : preview.message;
    create_project_.project_root = preview.success
        ? preview.context.project_root
        : (create_project_.parent_directory /
            std::filesystem::u8path(core::ProjectCreationService::sanitize_project_name(
                request.project_name))).lexically_normal();
    const std::string final_name =
        core::ProjectCreationService::sanitize_project_name(request.project_name);
    create_project_.project_file = final_name.empty()
        ? std::filesystem::path{}
        : create_project_.project_root /
            std::filesystem::u8path(final_name + ".project");
}

void HubApplication::add_notice(
    HubNoticeSeverity severity,
    std::string title,
    std::string message) {
    notices_.push_back({
        next_notice_id_++, severity, std::move(title), std::move(message)});
}

void HubApplication::poll_editor_startup() {
    if (!startup_launch_.active) return;
    auto& launch = startup_launch_;
    const auto now = std::chrono::steady_clock::now();
    launch.elapsed = std::chrono::duration<double>(now - launch.started).count();
    std::optional<core::startup::Status> status;
    if (startup_read_.valid()) {
        if (startup_read_.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
            try { status = startup_read_.get(); } catch (...) {}
    } else if (now < launch.next_poll) return;
    const bool running = std::any_of(editor_launch_service_.processes().begin(),
        editor_launch_service_.processes().end(), [&](const auto& p) {
            return p.process_id == launch.pid && p.state == EditorProcessState::Running;
        });
    // Process exit can race an older async snapshot. Re-read once AFTER exit
    // before removing the channel, so a final diagnostic is not discarded.
    const bool has_failure = status && core::startup::matches(*status, launch.token, launch.project, launch.pid) &&
        status->state == "failed";
    if (!running && !has_failure) {
        if (startup_read_.valid()) return;
        if (!launch.exit_rechecked) {
            launch.exit_rechecked = true;
            const auto path = launch.status_file;
            startup_read_ = std::async(std::launch::async, [path]() -> std::optional<core::startup::Status> {
                core::startup::Status result;
                if (core::startup::read(path, result)) return result;
                return std::nullopt;
            });
            return;
        }
    }
    if (status && core::startup::matches(*status, launch.token, launch.project, launch.pid)) {
        if (launch.stage != status->stage) {
            launch.stage = status->stage;
            NEXUS_INFO("Hub.EditorStartup: pid={} project='{}' phase='{}' elapsed={:.2f}s",
                launch.pid, launch.project, launch.stage, launch.elapsed);
        }
        launch.detail = status->detail;
    }
    const auto outcome = startup_outcome(status, launch.token, launch.project, launch.pid, running, launch.elapsed);
    if (outcome != StartupOutcome::Waiting) {
        launch.active = false;
        launch.failed = outcome != StartupOutcome::Ready;
        if (outcome == StartupOutcome::Exited)
            launch.detail = "Editor exited before its first frame was ready. Check the Editor log and that Hub and Editor are updated together.";
        if (outcome == StartupOutcome::TimedOut)
            launch.detail = "Editor did not become ready within 180 seconds. Last phase: " + launch.stage +
                ". The process has NOT been terminated and may still finish; do not launch another instance blindly.";
        if (launch.failed) launch.detail += "\nEditor logs: " + core::path_to_utf8(launch.logs);
        status_text_ = launch.failed ? "Editor startup failed: " + launch.name : "Editor ready: " + launch.name;
        task_queue_.update_external(launch.task, launch.failed ? HubTaskState::Failed : HubTaskState::Completed,
            launch.failed ? 0.f : 1.f, launch.detail);
        if (launch.failed) {
            add_notice(HubNoticeSeverity::Error, "Editor startup failed", launch.detail);
            NEXUS_ERROR("Hub.EditorStartup: pid={} phase='{}' reason='{}' status='{}'",
                launch.pid, launch.stage, launch.detail, core::path_to_utf8(launch.status_file));
        } else NEXUS_INFO("Hub.EditorStartup: ready pid={} elapsed={:.2f}s", launch.pid, launch.elapsed);
        if (Log::core()) Log::core()->flush();
        // Only remove exact files owned by this request after no writer remains,
        // or after its terminal ready/failure record has been consumed.
        if (outcome != StartupOutcome::TimedOut) {
            std::error_code ec;
            std::filesystem::remove(launch.status_file, ec);
            auto temporary = launch.status_file; temporary += ".tmp";
            std::filesystem::remove(temporary, ec);
            std::filesystem::remove(launch.status_file.parent_path(), ec);
        }
        return;
    }
    if (startup_read_.valid() || now < launch.next_poll) return;
    launch.next_poll = now + std::chrono::milliseconds(200);
    const auto path = launch.status_file;
    startup_read_ = std::async(std::launch::async, [path]() -> std::optional<core::startup::Status> {
        core::startup::Status result;
        if (core::startup::read(path, result)) return result;
        return std::nullopt;
    });
}

void HubApplication::safe_shutdown() {
    // Editor owns its startup and will show itself even when the Hub closes.
    // Do not delete its live channel or terminate its process.
    if (startup_read_.valid()) startup_read_.wait();
    task_queue_.shutdown();
    if (ui_initialized_) {
        platform_.shutdown_ui();
        ui_initialized_ = false;
    }
    if (window_created_) {
        platform_.destroy_window();
        window_created_ = false;
    }
}

int HubApplication::fail(const std::string& message, int exit_code) {
    if (log_initialized_) NEXUS_ERROR("Hub.Startup: fatal error: {}", message);
    safe_shutdown();
    if (log_initialized_) {
        Log::shutdown();
        log_initialized_ = false;
    }
    platform_.show_error("Hub", message);
    return exit_code;
}

} // namespace nexus::hub

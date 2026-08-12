#include "HubApplication.h"

#include "../core/Log.h"
#include "../core/Utf8Path.h"

#include <algorithm>
#include <fstream>
#include <nlohmann/json.hpp>

namespace nexus::hub {

HubApplication::HubApplication(
    HubApplicationOptions options, IHubPlatform& platform)
    : options_(std::move(options)), platform_(platform) {}

int HubApplication::run() {
    try {
        runtime_context_ = HubRuntimeContext::discover(
            options_.hub_executable, options_.user_data,
            options_.development_root, options_.development_shader_root,
            options_.development_editor_executable);
        std::string error;
        if (!runtime_context_.user_data.valid(nullptr, nullptr, &error) ||
            !runtime_context_.user_data.ensure_writable_directories(&error))
            return fail("Cannot initialize Nexus Hub user data: " + error, 1);
        std::error_code directory_error;
        std::filesystem::create_directories(
            runtime_context_.hub_logs_root, directory_error);
        if (directory_error)
            return fail("Cannot initialize Nexus Hub logs: " +
                directory_error.message(), 1);
        Log::init(runtime_context_.hub_logs_root, "NexusHub");
        log_initialized_ = true;
        error_presenter_.set_log_file(Log::trace_log_path());
        NEXUS_INFO("Hub.Startup: lifecycle started log='{}'",
            core::path_to_utf8(Log::trace_log_path()));
        if (!runtime_context_.valid(&error) ||
            !runtime_context_.ensure_writable_directories(&error))
            return fail("Cannot initialize Nexus Hub runtime: " + error, 1);

        const auto recent_result = project_controller_.load(
            runtime_context_.recent_projects_file);
        if (recent_result.damaged) {
            NEXUS_WARN(
                "Hub.RecentProjects: damaged configuration ignored: {}",
                recent_result.error);
            add_notice(
                HubNoticeSeverity::Warning,
                "Recent projects could not be loaded",
                "The saved recent-project list is damaged. Nexus Hub started with an empty list.");
        }
        NEXUS_INFO("Hub.RecentProjects: loaded count={} file='{}'",
            project_controller_.projects().size(),
            core::path_to_utf8(runtime_context_.recent_projects_file));

        settings_ = load_settings();
        if (!platform_.create_window(settings_.width, settings_.height, &error))
            return fail("Cannot create Nexus Hub window: " + error, 2);
        window_created_ = true;
        HubUiInitialization ui_initialization;
        ui_initialization.font_file =
            runtime_context_.editor.font_root / "Inter-Regular.otf";
        ui_initialization.dark_theme = settings_.dark_theme;
        if (!platform_.initialize_ui(ui_initialization, &error))
            return fail("Cannot initialize Nexus Hub UI: " + error, 3);
        ui_initialized_ = true;

        const auto template_root = runtime_context_.editor.template_root;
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
            runtime_context_.project_templates.size());
        while (!platform_.should_close()) {
            platform_.process_events();
            process_project_operations();
            HubUiFrame frame;
            frame.projects = &project_controller_.visible_projects();
            frame.notices = &notices_;
            frame.errors = &error_presenter_.errors();
            frame.total_project_count = project_controller_.projects().size();
            frame.selected_project_uuid =
                project_controller_.selected_project_uuid();
            frame.search_query = project_controller_.search_query();
            frame.hub_version = "0.1.0";
            frame.language = settings_.language;
            frame.dark_theme = settings_.dark_theme;
            frame.editor_executable =
                runtime_context_.nexus_editor_executable;
            frame.current_log_file = Log::trace_log_path();
            const auto task_snapshot = task_queue_.snapshot();
            frame.active_task_count = task_queue_.active_count();
            frame.tasks = &task_snapshot;
            frame.status_text = status_text_;
            frame.create_project = create_project_;
            frame.project_templates = &runtime_context_.project_templates;
            frame.locate_mismatch = locate_mismatch_;
            frame.editor_already_running = editor_already_running_;
            frame.engine_version_warning = engine_version_warning_;
            handle_ui_actions(platform_.render_ui(frame));
        }

        WindowSettings final_settings;
        platform_.framebuffer_size(
            final_settings.width, final_settings.height);
        final_settings.language = settings_.language;
        final_settings.dark_theme = settings_.dark_theme;
        safe_shutdown();
        if (!save_settings(final_settings, &error))
            NEXUS_WARN("Hub.Settings: save failed: {}", error);
        NEXUS_INFO("Hub.Startup: lifecycle completed normally");
        Log::shutdown();
        log_initialized_ = false;
        return 0;
    } catch (const std::exception& exception) {
        return fail(
            "Nexus Hub encountered an unexpected error: " +
            std::string(exception.what()), 4);
    }
}

HubApplication::WindowSettings HubApplication::load_settings() const {
    WindowSettings settings;
    std::ifstream stream(runtime_context_.hub_settings_file, std::ios::binary);
    if (!stream) return settings;
    try {
        const auto document = nlohmann::json::parse(stream);
        settings.width = document.value("WindowWidth", settings.width);
        settings.height = document.value("WindowHeight", settings.height);
        settings.language = document.value("Language", settings.language);
        settings.dark_theme = document.value("DarkTheme", settings.dark_theme);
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
    const auto temporary = runtime_context_.hub_settings_file.string() + ".tmp";
    try {
        nlohmann::json document{
            {"FormatVersion", 1},
            {"WindowWidth", settings.width},
            {"WindowHeight", settings.height},
            {"Language", settings.language},
            {"DarkTheme", settings.dark_theme}};
        {
            std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
            if (!stream) throw std::runtime_error("cannot open temporary file");
            stream << document.dump(2) << '\n';
            if (!stream) throw std::runtime_error("cannot write temporary file");
        }
        std::error_code filesystem_error;
        std::filesystem::remove(
            runtime_context_.hub_settings_file, filesystem_error);
        filesystem_error.clear();
        std::filesystem::rename(
            temporary, runtime_context_.hub_settings_file, filesystem_error);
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
            launch_editor(completed->creation.context,
                completed->creation.descriptor.engine_version);
        }
        create_project_.visible = false;
    } else {
        const auto& failure = completed->creation;
        std::string detail = failure.message;
        if (!failure.related_path.empty())
            detail += "\nPath: " + core::path_to_utf8(failure.related_path);
        if (!failure.underlying_error.empty())
            detail += "\nReason: " + failure.underlying_error;
        create_project_.validation_message = detail;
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
            status_text_ = "Focused existing NexusEditor";
        else
            add_notice(HubNoticeSeverity::Error,
                "Could not focus NexusEditor", error);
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
        refresh_create_project_preview();
        status_text_ = "Create a new Nexus Project";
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
            create_project_.can_create = false;
        }
    }
    if (actions.create_project_requested && create_project_.can_create) {
        core::ProjectCreationRequest request;
        request.parent_directory = create_project_.parent_directory;
        request.project_name = create_project_.project_name;
        request.template_name = create_project_.template_name;
        if (project_creation_job_.start(request, runtime_context_.editor)) {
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
            if (selected_file->extension() != ".nproject") {
                add_notice(HubNoticeSeverity::Error,
                    "Invalid Project selection",
                    "Open Existing Project requires an explicit .nproject file.");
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
    const auto launch_task = task_queue_.begin_external(
        HubTaskType::EditorLaunch, "Launch Editor: " + project.project_name);
    const auto result = editor_launch_service_.launch(project, runtime_context_,
        engine_version, allow_new_instance, allow_version_warning);
    task_queue_.update_external(launch_task,
        result.success ? HubTaskState::Completed : HubTaskState::Failed,
        result.success ? 1.0f : 0.0f,
        result.success ? std::string{} : result.message);
    if (result.success) {
        status_text_ = "NexusEditor started: " + project.project_name;
        NEXUS_INFO("Hub.EditorProcess: launched pid={} executable='{}' project='{}'",
            result.process_id,
            core::path_to_utf8(result.editor_executable),
            core::path_to_utf8(project.project_file));
        return true;
    }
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
    core::ProjectCreationRequest request;
    request.parent_directory = create_project_.parent_directory;
    request.project_name = create_project_.project_name;
    request.template_name = create_project_.template_name;
    const auto* project_template = ProjectTemplateCatalog::find(
        runtime_context_.project_templates, request.template_name);
    if (project_template == nullptr || !project_template->available) {
        create_project_.can_create = false;
        create_project_.validation_message = project_template == nullptr
            ? "The selected Project template is not installed"
            : project_template->error_message;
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
    const auto preview = core::ProjectCreationService::validate_request(
        request, runtime_context_.editor);
    create_project_.can_create = preview.success;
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
            std::filesystem::u8path(final_name + ".nproject");
}

void HubApplication::add_notice(
    HubNoticeSeverity severity,
    std::string title,
    std::string message) {
    notices_.push_back({
        next_notice_id_++, severity, std::move(title), std::move(message)});
}

void HubApplication::safe_shutdown() {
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
    platform_.show_error("Nexus Hub", message);
    return exit_code;
}

} // namespace nexus::hub

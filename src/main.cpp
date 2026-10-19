#include "core/Log.h"
#include "core/EditorStartupProgress.h"
#include "core/EditorRuntimeContext.h"
#include "core/ProjectContext.h"
#include "core/ProjectLoader.h"
#include "core/ProjectSettingsService.h"
#include "core/EditorCommandLine.h"
#include "core/EditorStartupProjectSelector.h"
#include "core/EditorUserDataContext.h"
#include "core/EditorStartupValidator.h"
#include "core/EngineVersionCompatibility.h"
#include "core/RecentProjectsStore.h"
#include "core/Utf8Path.h"
#include "editor/EditorProjectLifecycle.h"
#include "runtime/DotNetHost.h"
#include "VulkanApp.h"

#include <exception>
#include <array>
#include <filesystem>
#include <iostream>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#endif

namespace {

struct NativeCommandLine {
    std::filesystem::path executable_path;
    std::vector<std::string> arguments;
};

NativeCommandLine native_command_line(int argc, char** argv) {
    NativeCommandLine result;
#ifdef _WIN32
    std::array<wchar_t, 32768> executable_buffer{};
    const DWORD executable_length = GetModuleFileNameW(
        nullptr, executable_buffer.data(),
        static_cast<DWORD>(executable_buffer.size()));
    if (executable_length > 0 &&
        executable_length < executable_buffer.size())
        result.executable_path = std::filesystem::path(
            executable_buffer.data(), executable_buffer.data() + executable_length);

    int wide_count = 0;
    wchar_t** wide_arguments = CommandLineToArgvW(
        GetCommandLineW(), &wide_count);
    if (wide_arguments != nullptr) {
        for (int index = 1; index < wide_count; ++index)
            result.arguments.push_back(nexus::core::path_to_utf8(
                std::filesystem::path(wide_arguments[index])));
        LocalFree(wide_arguments);
    }
#else
    if (argc > 0 && argv != nullptr && argv[0] != nullptr)
        result.executable_path = argv[0];
    for (int index = 1; index < argc; ++index)
        result.arguments.emplace_back(argv[index] == nullptr ? "" : argv[index]);
#endif
    if (result.executable_path.empty()) {
        const char* fallback = argc > 0 && argv != nullptr && argv[0] != nullptr
            ? argv[0] : "NexusEditor.exe";
        result.executable_path = fallback;
    }
    return result;
}

void print_project_load_error(
    const nexus::core::ProjectLoadResult& result) {
    std::cerr << "Cannot open Nexus Project ["
              << nexus::core::project_load_error_name(result.error)
              << "]: " << result.message;
    if (!result.related_path.empty())
        std::cerr << "\nPath: "
                  << nexus::core::path_to_utf8(result.related_path);
    if (!result.underlying_error.empty())
        std::cerr << "\nDetails: " << result.underlying_error;
    std::cerr << '\n';
}

int startup_error(const std::string& message) {
    nexus::core::startup::report("Startup failed", "failed", message);
    std::cerr << message << '\n';
#ifdef _WIN32
    MessageBoxW(nullptr, std::filesystem::u8path(message).c_str(),
        L"Nexus Editor Startup Error", MB_OK | MB_ICONERROR);
#endif
    return 1;
}

} // namespace

int main(int argc, char** argv) {
    const NativeCommandLine native = native_command_line(argc, argv);
    const auto command_line = nexus::core::EditorCommandLine::parse_arguments(native.arguments);
    if (!command_line.success()) {
        std::cerr << command_line.message << '\n';
        return 2;
    }
    if (!nexus::core::startup::configure(command_line.startup_status, command_line.startup_token))
        return startup_error("Invalid or unavailable Hub startup channel");
    nexus::core::startup::ExitGuard startup_guard;
    nexus::core::startup::report("Validating installation and project");
    const auto executable_path_absolute = std::filesystem::absolute(
        native.executable_path).lexically_normal();
#ifdef NEXUS_DEVELOPMENT_ROOT
    const std::filesystem::path development_root = NEXUS_DEVELOPMENT_ROOT;
#else
    const std::filesystem::path development_root;
#endif
#ifdef NEXUS_DEVELOPMENT_SHADER_DIR
    const std::filesystem::path development_shader_root =
        NEXUS_DEVELOPMENT_SHADER_DIR;
#else
    const std::filesystem::path development_shader_root;
#endif
#ifdef NEXUS_DEVELOPMENT_DOTNET_ROOT
    const std::filesystem::path development_dotnet_root =
        NEXUS_DEVELOPMENT_DOTNET_ROOT;
    const std::filesystem::path development_managed_assemblies_root =
        NEXUS_DEVELOPMENT_MANAGED_ASSEMBLIES_DIR;
    const std::filesystem::path development_script_compiler =
        NEXUS_DEVELOPMENT_SCRIPT_COMPILER;
#else
    const std::filesystem::path development_dotnet_root;
    const std::filesystem::path development_managed_assemblies_root;
    const std::filesystem::path development_script_compiler;
#endif
    const auto editor_context = nexus::core::EditorRuntimeContext::discover(
        executable_path_absolute, development_root, development_shader_root,
        development_dotnet_root, development_managed_assemblies_root,
        development_script_compiler);
#ifdef NEXUS_DEVELOPMENT_ROOT
    constexpr bool development_binary = true;
#else
    constexpr bool development_binary = false;
#endif
    const auto installation_validation =
        nexus::core::EditorStartupValidator::validate_installation(
            editor_context, development_binary,
            development_binary ? nexus::core::current_editor_version() :
                std::string_view{});
    if (!installation_validation.success())
        return startup_error(installation_validation.message +
            (installation_validation.related_path.empty() ? std::string{} :
                "\nPath: " + nexus::core::path_to_utf8(
                    installation_validation.related_path)));
    nexus::runtime::DotNetHost dotnet_host;
    if (command_line.help_requested) {
        std::cout << nexus::core::EditorCommandLine::help_text();
        return 0;
    }

    const auto user_data_context =
        nexus::core::EditorUserDataContext::discover();
    std::string user_data_error;
    if (!user_data_context.valid(&editor_context, nullptr, &user_data_error) ||
        !user_data_context.ensure_writable_directories(&user_data_error)) {
        nexus::core::startup::report("Startup failed", "failed", "Cannot initialize Editor user data: " + user_data_error);
        std::cerr << "Cannot initialize Editor user data: "
                  << user_data_error << '\n';
        return 4;
    }
    nexus::core::EditorStartupProjectRequest selection_request;
    if (command_line.project_specified)
        selection_request.command_line_project = command_line.project_file;
    selection_request.recent_project = nexus::core::LastProjectStore::load(
        user_data_context.last_project_file());
#ifdef NEXUS_DEVELOPMENT_PROJECT_FALLBACK
    selection_request.development_root = development_root;
    selection_request.allow_development_compatibility = true;
#endif
    const auto selection =
        nexus::core::EditorStartupProjectSelector::select(selection_request);
    if (!selection.success) {
        nexus::core::startup::report("Startup failed", "failed", selection.error.empty()
            ? selection.load_failure.message : selection.error);
        if (command_line.project_specified)
            print_project_load_error(selection.load_failure);
        else
            std::cerr << selection.error << '\n';
        return 3;
    }
    if (selection.source !=
        nexus::core::EditorProjectSource::DevelopmentCompatibility) {
        const auto project_validation =
            nexus::core::EditorStartupValidator::validate_project(
                selection.loaded_project,
                nexus::core::current_editor_version());
        if (!project_validation.success())
            return startup_error(project_validation.message +
                "\nPath: " + nexus::core::path_to_utf8(
                    project_validation.related_path));
    }
    nexus::core::ProjectContext project_context = selection.context;
    if (nexus::core::startup::pending() && nexus::core::startup::current.project != project_context.project_uuid)
        return startup_error("Hub startup project identity does not match selected project");
    const auto legacy_session_file = project_context.editor_session_path();
    project_context.editor_session_file =
        user_data_context.project_session_file(project_context.project_uuid);
    std::error_code session_migration_error;
    if (std::filesystem::is_regular_file(
            legacy_session_file, session_migration_error) &&
        !std::filesystem::exists(
            project_context.editor_session_file, session_migration_error)) {
        std::filesystem::create_directories(
            project_context.editor_session_file.parent_path(),
            session_migration_error);
        if (!session_migration_error)
            std::filesystem::copy_file(legacy_session_file,
                project_context.editor_session_file,
                std::filesystem::copy_options::none,
                session_migration_error);
    }
    const bool development_compatibility = selection.source ==
        nexus::core::EditorProjectSource::DevelopmentCompatibility;

    try {
        std::string context_error;
        if (!editor_context.required_resources_available(&context_error))
            throw std::runtime_error(context_error);
        if (!user_data_context.valid(
                &editor_context, &project_context, &context_error))
            throw std::runtime_error(context_error);
    }
    catch (const std::exception& error) {
        nexus::core::startup::report("Startup failed", "failed", error.what());
        std::cerr << "Cannot initialize Nexus runtime root '"
                  << project_context.project_root.string()
                  << "': " << error.what() << '\n';
        return 1;
    }

    nexus::editor::EditorProjectLifecycle project_lifecycle;
    project_lifecycle.bind_editor_dotnet_host(&dotnet_host);
    std::string lifecycle_error;
    if (development_compatibility) {
        if (!project_lifecycle.accept_development_project(
                project_context, &lifecycle_error)) {
            nexus::core::startup::report("Startup failed", "failed", lifecycle_error);
            std::cerr << "Cannot begin Project lifecycle: "
                      << lifecycle_error << '\n';
            return 3;
        }
    } else {
        const auto lifecycle_load =
            project_lifecycle.accept_loaded_project(selection.loaded_project);
        if (!lifecycle_load.success) {
            nexus::core::startup::report("Startup failed", "failed", lifecycle_load.project_load.message);
            print_project_load_error(lifecycle_load.project_load);
            return 3;
        }
    }

    Log::init(project_context.logs_root);
    nexus::runtime::set_native_managed_log_handler(
        [](std::uint32_t level, std::string_view message) {
            auto logger = Log::core();
            if (!logger) return;
            if (level >= NexusManagedLogLevel_Error)
                logger->error("Script: {}", message);
            else if (level >= NexusManagedLogLevel_Warning)
                logger->warn("Script: {}", message);
            else
                logger->info("Script: {}", message);
        });
    if (!project_lifecycle.mark_initialized(
            nexus::editor::EditorProjectInitializationStage::ProjectLog,
            &lifecycle_error)) {
        Log::shutdown();
        std::cerr << "Cannot initialize Project lifecycle: "
                  << lifecycle_error << '\n';
        return 1;
    }
    const auto project_settings =
        nexus::core::ProjectSettingsService::load(project_context);
    if (project_settings.status ==
        nexus::core::ProjectSettingsLoadStatus::DamagedUsingDefaults) {
        NEXUS_WARN("{}", project_settings.warning);
    } else if (project_settings.status ==
               nexus::core::ProjectSettingsLoadStatus::MissingUsingDefaults) {
        NEXUS_INFO("{}", project_settings.warning);
    } else {
        NEXUS_INFO(
            "Project Settings loaded: '{}'",
            project_settings.file.string());
    }
    if (!selection.warning.empty())
        NEXUS_WARN("{}", selection.warning);
    if (development_compatibility)
        NEXUS_WARN(
            "Development Compatibility Project active: '{}'; all runtime paths remain explicitly context-bound",
            project_context.project_root.string());
    if (installation_validation.development_compatibility)
        NEXUS_WARN(
            "Development Compatibility Editor manifest active: version='{}' root='{}'",
            nexus::core::current_editor_version(),
            editor_context.installation_root.string());
    else
        NEXUS_INFO("Nexus Project opened: '{}' uuid='{}' file='{}'",
            project_context.project_name, project_context.project_uuid,
            project_context.project_file.string());
    try {
        VulkanApp app(editor_context, project_context, &project_lifecycle);
        if (!development_compatibility) {
            std::string save_error;
            if (!nexus::core::LastProjectStore::save(
                    user_data_context.last_project_file(),
                    project_context.project_file, &save_error))
                NEXUS_WARN("Cannot save last Editor Project: {}", save_error);
        }
        app.run();
        if (!project_lifecycle.complete_close(&lifecycle_error)) {
            Log::shutdown();
            std::cerr << "Cannot close Project lifecycle: "
                      << lifecycle_error << '\n';
            return 1;
        }
        const auto dotnet_shutdown = dotnet_host.shutdown();
        if (!dotnet_shutdown.success())
            NEXUS_ERROR("Cannot shut down .NET Runtime: {}",
                dotnet_shutdown.diagnostic);
        Log::shutdown();
        return 0;
    }
    catch (const std::exception& error) {
        project_lifecycle.fail(error.what());
        nexus::core::startup::report("Startup failed", "failed", error.what());
        NEXUS_ERROR("Fatal error: {}", error.what());
        if (project_lifecycle.begin_close()) {
            project_lifecycle.begin_script_close();
            const auto scripts = project_lifecycle.release_script_services();
            if (!scripts.success)
                NEXUS_ERROR("Project Script shutdown retained safe state: {}",
                    scripts.diagnostic);
            project_lifecycle.complete_close();
        }
        const auto dotnet_shutdown = dotnet_host.shutdown();
        if (!dotnet_shutdown.success())
            NEXUS_ERROR("Cannot shut down .NET Runtime: {}",
                dotnet_shutdown.diagnostic);
        Log::shutdown();
        return 1;
    }
}

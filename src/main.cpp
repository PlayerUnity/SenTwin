#include "core/Log.h"
#include "core/EditorRuntimeContext.h"
#include "core/ProjectContext.h"
#include "core/ProjectLoader.h"
#include "core/ProjectSettingsService.h"
#include "core/EditorCommandLine.h"
#include "core/EditorStartupProjectSelector.h"
#include "core/EditorUserDataContext.h"
#include "core/RecentProjectsStore.h"
#include "core/Utf8Path.h"
#include "editor/EditorProjectLifecycle.h"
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

} // namespace

int main(int argc, char** argv) {
    const NativeCommandLine native = native_command_line(argc, argv);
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
    const auto editor_context = nexus::core::EditorRuntimeContext::discover(
        executable_path_absolute, development_root, development_shader_root);
    const auto command_line =
        nexus::core::EditorCommandLine::parse_arguments(native.arguments);
    if (!command_line.success()) {
        std::cerr << command_line.message << '\n'
                  << nexus::core::EditorCommandLine::help_text();
        return 2;
    }
    if (command_line.help_requested) {
        std::cout << nexus::core::EditorCommandLine::help_text();
        return 0;
    }

    const auto user_data_context =
        nexus::core::EditorUserDataContext::discover();
    std::string user_data_error;
    if (!user_data_context.valid(&editor_context, nullptr, &user_data_error) ||
        !user_data_context.ensure_writable_directories(&user_data_error)) {
        std::cerr << "Cannot initialize Editor user data: "
                  << user_data_error << '\n';
        return 4;
    }
    auto recent_projects_result = nexus::core::RecentProjectsStore::load(
        user_data_context.recent_projects_file);
    auto recent_projects = std::move(recent_projects_result.store);
    nexus::core::EditorStartupProjectRequest selection_request;
    if (command_line.project_specified)
        selection_request.command_line_project = command_line.project_file;
    selection_request.recent_project =
        recent_projects.last_successful_project_file();
#ifdef NEXUS_DEVELOPMENT_PROJECT_FALLBACK
    selection_request.development_root = development_root;
    selection_request.allow_development_compatibility = true;
#endif
    const auto selection =
        nexus::core::EditorStartupProjectSelector::select(selection_request);
    if (!selection.success) {
        if (command_line.project_specified)
            print_project_load_error(selection.load_failure);
        else
            std::cerr << selection.error << '\n';
        return 3;
    }
    nexus::core::ProjectContext project_context = selection.context;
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
        std::cerr << "Cannot initialize Nexus runtime root '"
                  << project_context.project_root.string()
                  << "': " << error.what() << '\n';
        return 1;
    }

    nexus::editor::EditorProjectLifecycle project_lifecycle;
    std::string lifecycle_error;
    if (development_compatibility) {
        if (!project_lifecycle.accept_development_project(
                project_context, &lifecycle_error)) {
            std::cerr << "Cannot begin Project lifecycle: "
                      << lifecycle_error << '\n';
            return 3;
        }
    } else {
        const auto lifecycle_load =
            project_lifecycle.accept_loaded_project(selection.loaded_project);
        if (!lifecycle_load.success) {
            print_project_load_error(lifecycle_load.project_load);
            return 3;
        }
    }

    Log::init(project_context.logs_root);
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
    if (recent_projects_result.damaged)
        NEXUS_WARN("Recent Projects configuration is damaged and was ignored: {}",
            recent_projects_result.error);
    if (!selection.warning.empty())
        NEXUS_WARN("{}", selection.warning);
    if (development_compatibility)
        NEXUS_WARN(
            "Development Compatibility Project active: '{}'; all runtime paths remain explicitly context-bound",
            project_context.project_root.string());
    else
        NEXUS_INFO("Nexus Project opened: '{}' uuid='{}' file='{}'",
            project_context.project_name, project_context.project_uuid,
            project_context.project_file.string());
    try {
        VulkanApp app(editor_context, project_context, &project_lifecycle);
        if (!development_compatibility) {
            std::string save_error;
            if (!recent_projects.record_successful_load(
                    selection.loaded_project)) {
                NEXUS_WARN("Cannot add Project to Recent Projects: successful loader result is required");
            } else if (!recent_projects.save(
                    user_data_context.recent_projects_file, &save_error)) {
                NEXUS_WARN("Cannot save Recent Projects: {}", save_error);
            }
        }
        app.run();
        if (!project_lifecycle.complete_close(&lifecycle_error)) {
            Log::shutdown();
            std::cerr << "Cannot close Project lifecycle: "
                      << lifecycle_error << '\n';
            return 1;
        }
        Log::shutdown();
        return 0;
    }
    catch (const std::exception& error) {
        project_lifecycle.fail(error.what());
        NEXUS_ERROR("Fatal error: {}", error.what());
        if (project_lifecycle.begin_close())
            project_lifecycle.complete_close();
        Log::shutdown();
        return 1;
    }
}

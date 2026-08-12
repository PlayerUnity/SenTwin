#include "HubRuntimeContext.h"
#include "../core/Utf8Path.h"

#include <fstream>

namespace nexus::hub {
namespace {

std::filesystem::path normalized_absolute(
    const std::filesystem::path& path) {
    if (path.empty()) return {};
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error);
    return (error ? path : absolute).lexically_normal();
}

std::filesystem::path editor_executable_name() {
#ifdef _WIN32
    return "NexusEditor.exe";
#else
    return "NexusEditor";
#endif
}

bool path_within(
    const std::filesystem::path& root,
    const std::filesystem::path& candidate) {
    if (root.empty() || candidate.empty()) return false;
    const auto relative = candidate.lexically_normal().lexically_relative(
        root.lexically_normal());
    return !relative.empty() && *relative.begin() != "..";
}

bool ensure_writable_directory(
    const std::filesystem::path& path,
    std::string* error) {
    std::error_code filesystem_error;
    std::filesystem::create_directories(path, filesystem_error);
    if (filesystem_error || !std::filesystem::is_directory(path)) {
        if (error) *error = "Cannot create Hub directory '" +
            path.string() + "': " + filesystem_error.message();
        return false;
    }
    const auto probe = path / ".nexus-hub-write-probe.tmp";
    {
        std::ofstream stream(probe, std::ios::binary | std::ios::trunc);
        if (!stream) {
            if (error) *error = "Hub directory is not writable: " +
                path.string();
            return false;
        }
    }
    std::filesystem::remove(probe, filesystem_error);
    if (filesystem_error) {
        if (error) *error = "Cannot remove Hub write probe: " +
            filesystem_error.message();
        return false;
    }
    return true;
}

} // namespace

HubRuntimeContext HubRuntimeContext::discover(
    const std::filesystem::path& hub_executable,
    const core::EditorUserDataContext& user_data_context,
    const std::filesystem::path& development_root,
    const std::filesystem::path& development_shader_root,
    const std::filesystem::path& development_editor_executable) {
    HubRuntimeContext result;
    const auto absolute_hub_executable = normalized_absolute(hub_executable);
    result.editor = core::EditorRuntimeContext::discover(
        absolute_hub_executable, development_root, development_shader_root);
    result.user_data = user_data_context;

    const auto installed_editor = normalized_absolute(
        result.editor.installation_root / editor_executable_name());
    result.nexus_editor_executable = installed_editor;
    if (!std::filesystem::is_regular_file(installed_editor) &&
        !development_editor_executable.empty()) {
        result.nexus_editor_executable = normalized_absolute(
            development_editor_executable);
        result.development_compatibility = true;
    }

    result.hub_resources_root = normalized_absolute(
        result.editor.editor_resources_root / "hub");
    result.hub_settings_file = normalized_absolute(
        result.user_data.user_settings_root / "HubSettings.json");
    result.recent_projects_file = normalized_absolute(
        result.user_data.recent_projects_file);
    result.hub_logs_root = normalized_absolute(
        result.user_data.editor_logs_root / "Hub");
    result.project_templates = ProjectTemplateCatalog::scan(
        result.editor.template_root);
    return result;
}

bool HubRuntimeContext::valid(std::string* error) const {
    std::string nested_error;
    if (!editor.required_resources_available(&nested_error)) {
        if (error) *error = "Invalid EditorRuntimeContext: " + nested_error;
        return false;
    }
    if (!user_data.valid(&editor, nullptr, &nested_error)) {
        if (error) *error = "Invalid EditorUserDataContext: " + nested_error;
        return false;
    }
    if (nexus_editor_executable.empty() || hub_resources_root.empty() ||
        hub_settings_file.empty() || recent_projects_file.empty() ||
        hub_logs_root.empty() || !nexus_editor_executable.is_absolute() ||
        !hub_resources_root.is_absolute() ||
        !hub_settings_file.is_absolute() ||
        !recent_projects_file.is_absolute() || !hub_logs_root.is_absolute()) {
        if (error) *error = "Hub runtime paths are incomplete";
        return false;
    }
    if (!std::filesystem::is_regular_file(nexus_editor_executable)) {
        if (error) *error = "NexusEditor executable does not exist: " +
            nexus_editor_executable.string();
        return false;
    }
    if (!path_within(user_data.user_settings_root, hub_settings_file) ||
        !path_within(user_data.user_settings_root, recent_projects_file) ||
        !path_within(user_data.user_settings_root, hub_logs_root)) {
        if (error) *error = "Hub user data path escapes UserSettingsRoot";
        return false;
    }
    for (const auto& project_template : project_templates) {
        if (!project_template.template_root.is_absolute() ||
            !path_within(editor.template_root, project_template.template_root)) {
            if (error) *error = "Project template escapes TemplateRoot";
            return false;
        }
    }
    return true;
}

bool HubRuntimeContext::ensure_writable_directories(
    std::string* error) const {
    if (!valid(error)) return false;
    return user_data.ensure_writable_directories(error) &&
        ensure_writable_directory(hub_logs_root, error);
}

} // namespace nexus::hub

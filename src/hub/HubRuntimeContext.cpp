#include "HubRuntimeContext.h"

#include "../core/EngineVersionCompatibility.h"

#include <chrono>
#include <fstream>

namespace sentwin::hub {
namespace {

std::filesystem::path normalized_absolute(const std::filesystem::path& path) {
    if (path.empty()) return {};
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error);
    return (error ? path : absolute).lexically_normal();
}

bool within(const std::filesystem::path& root,
    const std::filesystem::path& candidate) {
    if (root.empty() || candidate.empty()) return false;
    const auto relative = candidate.lexically_normal().lexically_relative(
        root.lexically_normal());
    return !relative.empty() && *relative.begin() != "..";
}

bool ensure_writable(const std::filesystem::path& path, std::string* error) {
    std::error_code filesystem_error;
    std::filesystem::create_directories(path, filesystem_error);
    if (filesystem_error || !std::filesystem::is_directory(path)) {
        if (error) *error = "Cannot create Hub directory: " + path.string();
        return false;
    }
    const auto probe = path / ".sentwin-hub-write-probe.tmp";
    std::ofstream stream(probe, std::ios::binary | std::ios::trunc);
    if (!stream) {
        if (error) *error = "Hub directory is not writable: " + path.string();
        return false;
    }
    stream.close();
    std::filesystem::remove(probe, filesystem_error);
    return !filesystem_error;
}

} // namespace

HubRuntimeContext HubRuntimeContext::discover(
    const std::filesystem::path& hub_executable,
    const core::HubUserDataContext& user_data_context,
    const std::filesystem::path& development_root,
    const std::filesystem::path&,
    const std::filesystem::path& development_editor_executable,
    std::string development_build_type) {
    HubRuntimeContext result;
    result.user_data = user_data_context;
    result.hub_installation_root =
        normalized_absolute(hub_executable).parent_path();
    result.hub_resources_root = normalized_absolute(
        result.hub_installation_root / "Resources");
    if ((!std::filesystem::is_directory(
             result.hub_resources_root / "fonts") ||
         !std::filesystem::is_directory(
             result.hub_resources_root / "icons")) &&
        !development_root.empty()) {
        const auto development_resources = normalized_absolute(
            development_root / "assets" / "editor");
        if (std::filesystem::is_directory(
                development_resources / "fonts") &&
            std::filesystem::is_directory(
                development_resources / "icons")) {
            result.hub_resources_root = development_resources;
            result.development_compatibility = true;
        }
    }
    result.editors_root = normalized_absolute(
        result.hub_installation_root.parent_path() / "Editors");
    result.hub_settings_file = normalized_absolute(
        result.user_data.settings_file);
    result.hub_logs_root = normalized_absolute(
        result.user_data.logs_root);
    result.editor_installation_registry_file = normalized_absolute(
        result.user_data.installed_editors_file);

    if (!development_editor_executable.empty() &&
        std::filesystem::is_regular_file(development_editor_executable) &&
        std::filesystem::is_directory(development_root)) {
        EditorInstallation candidate;
        candidate.editor_id.value = "development-editor-" +
            std::string(core::current_editor_version()) + "-" +
            development_build_type;
        candidate.editor_version = std::string(core::current_editor_version());
        candidate.installation_root = normalized_absolute(
            development_editor_executable).parent_path();
        candidate.editor_executable = normalized_absolute(
            development_editor_executable);
#ifdef _WIN32
        candidate.platform = EditorPlatform::Windows;
#else
        candidate.platform = EditorPlatform::Linux;
#endif
#if defined(_M_ARM64) || defined(__aarch64__)
        candidate.architecture = EditorArchitecture::Arm64;
#else
        candidate.architecture = EditorArchitecture::X64;
#endif
        candidate.installed_time = std::chrono::system_clock::now();
        candidate.build_type = std::move(development_build_type);
        candidate.development_candidate = true;
        validate_editor_installation(candidate);
        result.development_editor_candidate = std::move(candidate);
        result.development_compatibility = true;
        result.project_template_catalog_root = normalized_absolute(
            development_root / "Templates");
    }
    return result;
}

bool HubRuntimeContext::valid(std::string* error) const {
    if (hub_installation_root.empty() || hub_resources_root.empty() ||
        hub_settings_file.empty() || hub_logs_root.empty() ||
        editors_root.empty() || editor_installation_registry_file.empty() ||
        !hub_installation_root.is_absolute() ||
        !hub_resources_root.is_absolute() || !hub_settings_file.is_absolute() ||
        !hub_logs_root.is_absolute() || !editors_root.is_absolute() ||
        !editor_installation_registry_file.is_absolute()) {
        if (error) *error = "Hub runtime paths are incomplete";
        return false;
    }
    if (!std::filesystem::is_directory(hub_resources_root / "fonts") ||
        !std::filesystem::is_directory(hub_resources_root / "icons")) {
        if (error) *error = "Hub Resources directory is incomplete";
        return false;
    }
    if (!within(user_data.root, hub_settings_file) ||
        !within(user_data.root, hub_logs_root) ||
        !within(user_data.root,
            editor_installation_registry_file)) {
        if (error) *error = "Hub user data path escapes Hub User Data Root";
        return false;
    }
    if (development_editor_candidate &&
        development_editor_candidate->validation_state !=
            EditorInstallationValidationState::Valid) {
        if (error) *error = "Development Editor Candidate is invalid";
        return false;
    }
    return true;
}

bool HubRuntimeContext::ensure_writable_directories(std::string* error) const {
    if (!valid(error)) return false;
    return user_data.ensure_writable_directories(error) &&
        ensure_writable(hub_logs_root, error);
}

} // namespace sentwin::hub

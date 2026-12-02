#include "EditorInstallation.h"
#include "../core/EngineVersionCompatibility.h"

#include <charconv>
#include <system_error>

namespace sentwin::hub {
namespace {

std::filesystem::path normalized_absolute(const std::filesystem::path& path) {
    if (path.empty()) return {};
    std::error_code error;
    auto absolute = std::filesystem::absolute(path, error);
    return error ? std::filesystem::path{} : absolute.lexically_normal();
}

bool is_within(const std::filesystem::path& root,
    const std::filesystem::path& candidate) {
    auto root_it = root.begin();
    auto candidate_it = candidate.begin();
    for (; root_it != root.end(); ++root_it, ++candidate_it) {
        if (candidate_it == candidate.end() || *root_it != *candidate_it)
            return false;
    }
    return true;
}

EditorInstallationValidationResult fail(EditorInstallation& installation,
    EditorInstallationValidationState state, std::string message) {
    installation.validation_state = state;
    installation.error_message = std::move(message);
    installation.last_validated_time = std::chrono::system_clock::now();
    return {state, installation.error_message};
}

} // namespace

bool is_valid_semantic_version(std::string_view version) noexcept {
    return core::is_valid_semantic_version(version);
}

EditorInstallationValidationResult validate_editor_installation(
    EditorInstallation& installation,
    EditorPlatform required_platform,
    EditorArchitecture required_architecture) {
    if (installation.editor_id.empty())
        return fail(installation,
            EditorInstallationValidationState::InvalidId,
            "EditorInstallationId is empty");
    if (!is_valid_semantic_version(installation.editor_version))
        return fail(installation,
            EditorInstallationValidationState::InvalidVersion,
            "EditorVersion must use major.minor.patch semantic version format");

    installation.installation_root =
        normalized_absolute(installation.installation_root);
    installation.editor_executable =
        normalized_absolute(installation.editor_executable);
    if (installation.installation_root.empty() ||
        installation.editor_executable.empty())
        return fail(installation,
            EditorInstallationValidationState::InvalidPath,
            "InstallationRoot and EditorExecutable must be valid absolute paths");
    if (!is_within(installation.installation_root,
            installation.editor_executable))
        return fail(installation,
            EditorInstallationValidationState::ExecutableOutsideInstallation,
            "EditorExecutable must be located inside InstallationRoot");

    std::error_code error;
    if (!std::filesystem::is_regular_file(
            installation.editor_executable, error) || error)
        return fail(installation,
            EditorInstallationValidationState::ExecutableMissing,
            "Editor executable does not exist or is not a regular file");
    if (required_platform != EditorPlatform::Unknown &&
        installation.platform != required_platform)
        return fail(installation,
            EditorInstallationValidationState::PlatformMismatch,
            "Editor platform does not match the required platform");
#ifdef __linux__
    const auto executable_permissions = std::filesystem::status(installation.editor_executable, error).permissions();
    constexpr auto executable_bits = std::filesystem::perms::owner_exec |
        std::filesystem::perms::group_exec | std::filesystem::perms::others_exec;
    if (error || (executable_permissions & executable_bits) == std::filesystem::perms::none)
        return fail(installation, EditorInstallationValidationState::ExecutableMissing,
            "Editor executable is missing Linux execute permissions");
#endif
    if (required_architecture != EditorArchitecture::Unknown &&
        installation.architecture != required_architecture)
        return fail(installation,
            EditorInstallationValidationState::ArchitectureMismatch,
            "Editor architecture does not match the required architecture");

    installation.validation_state =
        EditorInstallationValidationState::Valid;
    installation.error_message.clear();
    installation.last_validated_time = std::chrono::system_clock::now();
    return {installation.validation_state, {}};
}

} // namespace sentwin::hub

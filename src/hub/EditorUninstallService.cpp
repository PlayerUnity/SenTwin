#include "EditorUninstallService.h"

#include <algorithm>

namespace sentwin::hub {
namespace {
std::filesystem::path normalized_absolute(const std::filesystem::path& path) {
    std::error_code error;
    return std::filesystem::weakly_canonical(
        std::filesystem::absolute(path, error), error).lexically_normal();
}
bool within(const std::filesystem::path& root,
    const std::filesystem::path& path) {
    const auto relative = path.lexically_relative(root);
    return !relative.empty() && *relative.begin() != ".." && relative != ".";
}
EditorUninstallResult fail(EditorUninstallError error, std::string message,
    const std::filesystem::path& path) {
    return {error, std::move(message), path, false};
}
}

EditorUninstallResult EditorUninstallService::validate(
    const EditorInstallation& installation,
    const std::filesystem::path& editors_root,
    const std::vector<EditorProcessRecord>& processes,
    bool unique_project_match) {
    const auto root = normalized_absolute(editors_root);
    const auto target = normalized_absolute(installation.installation_root);
    if (!installation.managed_installation)
        return fail(EditorUninstallError::ExternalInstallation,
            "External Editor installations can only be removed from the list", target);
    if (!within(root, target))
        return fail(EditorUninstallError::PathOutsideEditorsRoot,
            "Editor installation is outside the managed EditorsRoot", target);
    const auto marker = normalized_absolute(target / installation.integrity_marker);
    if (installation.integrity_marker.empty() ||
        installation.integrity_marker.is_absolute() || !within(target, marker) ||
        !std::filesystem::is_regular_file(marker))
        return fail(EditorUninstallError::MarkerMissing,
            "Managed Editor installation marker is missing", target);
    if (std::any_of(processes.begin(), processes.end(), [&](const auto& process) {
            return process.editor_installation_id == installation.editor_id.value &&
                process.state == EditorProcessState::Running;
        }))
        return fail(EditorUninstallError::EditorRunning,
            "Close all running instances of this Editor before uninstalling", target);
    if (unique_project_match)
        return fail(EditorUninstallError::UniqueProjectVersion,
            "This Editor is the only matching version for a known Project", target);
    return {EditorUninstallError::None, {}, target, true};
}

EditorUninstallResult EditorUninstallService::uninstall_validated(
    const EditorInstallation& installation,
    const std::filesystem::path& editors_root,
    RemoveTreeOperation remove_tree) {
    const auto validation = validate(installation, editors_root, {}, false);
    if (!validation.success) return validation;
    std::string delete_error;
    bool removed = false;
    if (remove_tree) {
        removed = remove_tree(validation.installation_root, delete_error);
    } else {
        std::error_code error;
        std::filesystem::remove_all(validation.installation_root, error);
        removed = !error && !std::filesystem::exists(validation.installation_root);
        if (error) delete_error = error.message();
    }
    if (!removed)
        return fail(EditorUninstallError::DeleteFailed,
            delete_error.empty() ? "Editor directory still exists" : delete_error,
            validation.installation_root);
    return {EditorUninstallError::None, {}, validation.installation_root, true};
}

} // namespace sentwin::hub

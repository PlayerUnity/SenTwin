#pragma once

#include "EditorInstallation.h"
#include "EditorLaunchService.h"

#include <filesystem>
#include <functional>
#include <string>

namespace sentwin::hub {

enum class EditorUninstallError : uint8_t {
    None,
    ExternalInstallation,
    PathOutsideEditorsRoot,
    MarkerMissing,
    EditorRunning,
    UniqueProjectVersion,
    DeleteFailed,
};

struct EditorUninstallResult {
    EditorUninstallError error = EditorUninstallError::None;
    std::string message;
    std::filesystem::path installation_root;
    bool success = false;
};

class EditorUninstallService {
public:
    using RemoveTreeOperation = std::function<bool(
        const std::filesystem::path&, std::string&)>;
    static EditorUninstallResult validate(
        const EditorInstallation& installation,
        const std::filesystem::path& editors_root,
        const std::vector<EditorProcessRecord>& processes,
        bool unique_project_match);
    static EditorUninstallResult uninstall_validated(
        const EditorInstallation& installation,
        const std::filesystem::path& editors_root,
        RemoveTreeOperation remove_tree = {});
};

} // namespace sentwin::hub

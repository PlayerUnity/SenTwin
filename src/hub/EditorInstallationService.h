#pragma once

#include "EditorDistributionPackage.h"
#include "EditorInstallationRegistry.h"

#include <functional>

namespace sentwin::hub {

enum class EditorInstallationStage : uint8_t {
    Verifying,
    Extracting,
    Validating,
    Publishing,
    Registering,
    Completed,
};

enum class EditorVersionConflictPolicy : uint8_t {
    Cancel,
    InstallAlongside,
};

struct EditorInstallationResult {
    EditorPackageError error = EditorPackageError::None;
    std::string message;
    EditorInstallationStage stage = EditorInstallationStage::Verifying;
    EditorInstallation installation;
    bool success = false;
};

class EditorInstallationService {
public:
    using Progress = std::function<void(EditorInstallationStage, float)>;
    using CancelCheck = EditorDistributionPackageService::CancelCheck;

    static EditorInstallationResult install_local_package(
        const std::filesystem::path& package_file,
        const std::filesystem::path& editors_root,
        const EditorInstallationRegistry& registry_snapshot,
        EditorVersionConflictPolicy conflict_policy,
        Progress progress = {}, CancelCheck cancelled = {});
};

const char* editor_installation_stage_name(EditorInstallationStage stage);

} // namespace sentwin::hub

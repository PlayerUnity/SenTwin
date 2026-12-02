#pragma once

#include "EditorInstallation.h"
#include "EditorInstallationRegistry.h"

#include <filesystem>
#include <string>
#include <vector>

namespace sentwin::hub {

enum class EditorInstallationCandidateState : uint8_t {
    Valid,
    ManifestMissing,
    ManifestInvalid,
    InstallationInvalid,
    RequiredResourceMissing,
    IntegrityMarkerMissing,
    DuplicateVersion,
};

struct EditorInstallationCandidate {
    std::filesystem::path discovered_root;
    std::filesystem::path manifest_file;
    EditorInstallation installation;
    EditorInstallationCandidateState state =
        EditorInstallationCandidateState::ManifestMissing;
    std::string error_message;

    bool valid() const noexcept {
        return state == EditorInstallationCandidateState::Valid;
    }
};

struct EditorInstallationScanResult {
    std::filesystem::path editors_root;
    std::vector<EditorInstallationCandidate> candidates;
    std::string error_message;
};

struct EditorInstallationReconcileResult {
    size_t added = 0;
    size_t updated = 0;
    size_t marked_invalid = 0;
    std::vector<std::string> errors;
};

class EditorInstallationScanner {
public:
    static EditorInstallationScanResult scan(
        const std::filesystem::path& editors_root,
        EditorPlatform required_platform = EditorPlatform::Unknown,
        EditorArchitecture required_architecture = EditorArchitecture::Unknown);
};

EditorInstallationReconcileResult reconcile_editor_installations(
    EditorInstallationRegistry& registry,
    const EditorInstallationScanResult& scan_result);

} // namespace sentwin::hub

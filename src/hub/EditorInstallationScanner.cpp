#include "EditorInstallationScanner.h"  
#include "EditorManifest.h"

#include "../core/Utf8Path.h"

#include <algorithm>
#include <chrono>
#include <unordered_map>

namespace sentwin::hub {
namespace {

std::filesystem::path normalized_absolute(const std::filesystem::path& path) {
    if (path.empty()) return {};
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error);
    if (error) return {};
    const auto canonical = std::filesystem::weakly_canonical(absolute, error);
    return (error ? absolute : canonical).lexically_normal();
}

void fail(EditorInstallationCandidate& candidate,
    EditorInstallationCandidateState state, std::string message) {
    candidate.state = state;
    candidate.error_message = std::move(message);
}

EditorInstallationCandidate inspect(const std::filesystem::path& root,
    EditorPlatform required_platform, EditorArchitecture required_architecture) {
    EditorInstallationCandidate candidate;
    candidate.discovered_root = normalized_absolute(root);
    candidate.manifest_file = candidate.discovered_root / "EditorManifest.json";
    const auto loaded = EditorManifestLoader::load(candidate.discovered_root,
        required_platform, required_architecture);
    if (loaded.error == EditorManifestLoadError::FileMissing) {
        fail(candidate, EditorInstallationCandidateState::ManifestMissing,
            loaded.message);
        return candidate;
    }
    if (!loaded.success()) {
        fail(candidate, EditorInstallationCandidateState::ManifestInvalid,
            loaded.message);
        return candidate;
    }
    const auto& manifest = loaded.manifest;
    auto& installation = candidate.installation;
        installation.editor_id.value = manifest.editor_id.empty()
            ? "sentwin-editor-" + manifest.editor_version
            : manifest.editor_id;
        installation.editor_version = manifest.editor_version;
        installation.installation_root = candidate.discovered_root;
        installation.editor_executable = loaded.resolved_executable;
        installation.platform = manifest.platform;
        installation.architecture = manifest.architecture;
        installation.installed_time = std::chrono::system_clock::now();
        installation.build_type = manifest.build_type;
        installation.integrity_marker = manifest.integrity_marker;
        installation.managed_installation = !manifest.integrity_marker.empty();

        const auto validation = validate_editor_installation(
            installation, required_platform, required_architecture);
        if (!validation.valid()) {
            fail(candidate, EditorInstallationCandidateState::InstallationInvalid,
                validation.error_message);
            return candidate;
        }
        for (const auto& relative : manifest.required_directories) {
            if (!std::filesystem::is_directory(candidate.discovered_root / relative)) {
                fail(candidate,
                    EditorInstallationCandidateState::RequiredResourceMissing,
                    "Required Editor resource directory is missing: " +
                        core::path_to_utf8(relative));
                return candidate;
            }
        }
        if (!manifest.integrity_marker.empty() &&
            !std::filesystem::is_regular_file(
                candidate.discovered_root / manifest.integrity_marker)) {
            fail(candidate,
                EditorInstallationCandidateState::IntegrityMarkerMissing,
                "Editor installation integrity marker is missing");
            return candidate;
        }
        candidate.state = EditorInstallationCandidateState::Valid;
    return candidate;
}

} // namespace

EditorInstallationScanResult EditorInstallationScanner::scan(
    const std::filesystem::path& editors_root,
    EditorPlatform required_platform,
    EditorArchitecture required_architecture) {
    EditorInstallationScanResult result;
    result.editors_root = normalized_absolute(editors_root);
    std::error_code error;
    if (!std::filesystem::is_directory(result.editors_root, error)) {
        result.error_message = "EditorsRoot does not exist or is not a directory";
        return result;
    }
    for (std::filesystem::directory_iterator iterator(result.editors_root, error);
         !error && iterator != std::filesystem::directory_iterator{};
         iterator.increment(error)) {
        if (iterator->is_directory())
            result.candidates.push_back(inspect(iterator->path(),
                required_platform, required_architecture));
    }
    if (error) result.error_message = error.message();
    std::sort(result.candidates.begin(), result.candidates.end(),
        [](const auto& left, const auto& right) {
            return left.discovered_root.native() < right.discovered_root.native();
        });
    std::unordered_map<std::string, size_t> versions;
    for (size_t index = 0; index < result.candidates.size(); ++index) {
        auto& candidate = result.candidates[index];
        if (!candidate.valid()) continue;
        const auto [found, inserted] = versions.emplace(
            candidate.installation.editor_version, index);
        if (!inserted) {
            auto& first = result.candidates[found->second];
            fail(first, EditorInstallationCandidateState::DuplicateVersion,
                "Multiple installations declare the same Editor version");
            fail(candidate, EditorInstallationCandidateState::DuplicateVersion,
                "Multiple installations declare the same Editor version");
        }
    }
    return result;
}

EditorInstallationReconcileResult reconcile_editor_installations(
    EditorInstallationRegistry& registry,
    const EditorInstallationScanResult& scan_result) {
    EditorInstallationReconcileResult result;
    for (const auto& candidate : scan_result.candidates) {
        if (!candidate.valid()) continue;
        std::string error;
        if (registry.find_by_id(candidate.installation.editor_id.value)) {
            if (registry.update_installation(candidate.installation, &error))
                ++result.updated;
            else
                result.errors.push_back(std::move(error));
        } else if (!registry.find_by_version(candidate.installation.editor_version) &&
            !registry.find_by_path(candidate.installation.installation_root)) {
            if (registry.register_installation(candidate.installation, &error))
                ++result.added;
            else
                result.errors.push_back(std::move(error));
        }
    }
    registry.validate_all();
    for (const auto& installation : registry.list()) {
        if (installation.validation_state !=
            EditorInstallationValidationState::Valid)
            ++result.marked_invalid;
    }
    return result;
}

} // namespace sentwin::hub

#include "ArtifactRegistryScanner.h"

#include "../artifact/ArtifactHeader.h"
#include "../RegistryDiagnostics.h"

#include <algorithm>

namespace sentwin::assets {

AssetRegistryScanResult scan_artifact_registry(
    const std::filesystem::path& artifact_root) {
    AssetRegistryScanResult result;
    std::error_code error;
    if (!std::filesystem::exists(artifact_root, error)) {
        if (error) result.issues.push_back({artifact_root,
            "ArtifactRegistry.RootAccessFailed", error.message()});
        return result;
    }
    if (!std::filesystem::is_directory(artifact_root, error) || error) {
        result.issues.push_back({artifact_root,
            "ArtifactRegistry.RootNotDirectory",
            error ? error.message() : "Artifact root is not a directory"});
        return result;
    }

    std::vector<std::filesystem::path> candidates;
    std::filesystem::recursive_directory_iterator iterator(
        artifact_root,
        std::filesystem::directory_options::skip_permission_denied,
        error);
    const std::filesystem::recursive_directory_iterator end;
    while (!error && iterator != end) {
        std::error_code entry_error;
        if (iterator->is_regular_file(entry_error)) {
            ++result.visited_file_count;
            diagnostics::count(diagnostics::Work::ArtifactFilesVisited);
            const AssetType type =
                asset_type_from_extension(iterator->path().extension().string());
            if (type == AssetType::Model || type == AssetType::Mesh ||
                type == AssetType::Material || (type == AssetType::Texture &&
                    (iterator->path().extension()==".texture" || iterator->path().extension()==".ntexture")) ||
                type == AssetType::Skeleton || type == AssetType::Animation || type == AssetType::Environment) {
                candidates.push_back(iterator->path());
            }
        } else if (entry_error) {
            result.issues.push_back({iterator->path(),
                "ArtifactRegistry.EntryAccessFailed", entry_error.message()});
        }
        iterator.increment(error);
    }
    if (error) result.issues.push_back({artifact_root,
        "ArtifactRegistry.ScanFailed", error.message()});
    std::sort(candidates.begin(), candidates.end(),
        [](const auto& left, const auto& right) {
            return left.generic_string() < right.generic_string();
        });
    result.candidate_asset_count = candidates.size();

    for (const std::filesystem::path& path : candidates) {
        ArtifactIdentity identity;
        std::string read_error;
        if (!read_artifact_identity(path, identity, &read_error)) {
            result.issues.push_back({path,
                "ArtifactRegistry.InvalidArtifact", std::move(read_error)});
            continue;
        }
        AssetRegistryEntry entry;
        entry.handle.uuid = identity.uuid;
        entry.type = identity.header.asset_type;
        entry.relative_path = std::filesystem::relative(path, artifact_root, error);
        entry.file_size = std::filesystem::file_size(path, error);
        if (!error) entry.last_write_time = std::filesystem::last_write_time(path, error);
        if (error) {
            result.issues.push_back({path,
                "ArtifactRegistry.MetadataFailed", error.message()});
            error.clear();
            continue;
        }
        std::string registration_error;
        const AssetRegistrationResult registration =
            result.registry.register_asset(std::move(entry), &registration_error);
        if (registration != AssetRegistrationResult::Added) {
            result.issues.push_back({path,
                registration == AssetRegistrationResult::DuplicateUuid
                    ? "ArtifactRegistry.DuplicateUuid"
                    : registration == AssetRegistrationResult::ReservedUuid
                        ? "ArtifactRegistry.ReservedUuid"
                        : "ArtifactRegistry.RegistrationFailed",
                std::move(registration_error)});
            continue;
        }
        ++result.registered_asset_count;
    }
    return result;
}

} // namespace sentwin::assets

#include "AssetRegistryScanner.h"

#include "../MaterialAssetSerializer.h"

#include <algorithm>
#include <system_error>
#include <utility>

namespace nexus::assets {

AssetRegistryScanResult scan_asset_registry(
    const std::filesystem::path& asset_root) {
    AssetRegistryScanResult result;
    std::error_code error;
    if (!std::filesystem::exists(asset_root, error)) {
        if (error) {
            result.issues.push_back({
                asset_root,
                "AssetRegistry.RootAccessFailed",
                error.message(),
            });
        }
        return result;
    }
    if (!std::filesystem::is_directory(asset_root, error) || error) {
        result.issues.push_back({
            asset_root,
            "AssetRegistry.RootNotDirectory",
            error ? error.message() : "Asset root is not a directory",
        });
        return result;
    }

    std::vector<std::filesystem::path> candidates;
    std::filesystem::recursive_directory_iterator iterator(
        asset_root,
        std::filesystem::directory_options::skip_permission_denied,
        error);
    const std::filesystem::recursive_directory_iterator end;
    while (!error && iterator != end) {
        const std::filesystem::directory_entry& entry = *iterator;
        std::error_code entry_error;
        if (entry.is_regular_file(entry_error)) {
            ++result.visited_file_count;
            if (entry.path().extension() == MaterialAssetSerializer::kFileExtension) {
                candidates.push_back(entry.path());
            }
        } else if (entry_error) {
            result.issues.push_back({
                entry.path(),
                "AssetRegistry.EntryAccessFailed",
                entry_error.message(),
            });
        }
        iterator.increment(error);
    }
    if (error) {
        result.issues.push_back({
            asset_root,
            "AssetRegistry.ScanFailed",
            error.message(),
        });
    }

    std::sort(candidates.begin(), candidates.end(),
        [](const std::filesystem::path& left, const std::filesystem::path& right) {
            return left.generic_string() < right.generic_string();
        });
    result.candidate_asset_count = candidates.size();

    for (const std::filesystem::path& path : candidates) {
        MaterialAsset material;
        std::string load_error;
        if (!MaterialAssetSerializer::load(path, material, &load_error)) {
            result.issues.push_back({
                path,
                load_error.find("uuid cannot be empty") != std::string::npos
                    ? "AssetRegistry.EmptyUuid"
                    : "AssetRegistry.InvalidMaterial",
                std::move(load_error),
            });
            continue;
        }

        AssetRegistryEntry registry_entry;
        registry_entry.handle = material.handle;
        registry_entry.type = AssetType::Material;
        registry_entry.relative_path = std::filesystem::relative(path, asset_root, error);
        if (error) {
            result.issues.push_back({
                path,
                "AssetRegistry.RelativePathFailed",
                error.message(),
            });
            error.clear();
            continue;
        }
        registry_entry.file_size = std::filesystem::file_size(path, error);
        if (error) {
            result.issues.push_back({
                path,
                "AssetRegistry.FileSizeFailed",
                error.message(),
            });
            error.clear();
            continue;
        }
        registry_entry.last_write_time = std::filesystem::last_write_time(path, error);
        if (error) {
            result.issues.push_back({
                path,
                "AssetRegistry.WriteTimeFailed",
                error.message(),
            });
            error.clear();
            continue;
        }

        std::string registration_error;
        const AssetRegistrationResult registration =
            result.registry.register_asset(std::move(registry_entry), &registration_error);
        if (registration != AssetRegistrationResult::Added) {
            result.issues.push_back({
                path,
                registration == AssetRegistrationResult::DuplicateUuid
                    ? "AssetRegistry.DuplicateUuid"
                    : registration == AssetRegistrationResult::ReservedUuid
                        ? "AssetRegistry.ReservedUuid"
                    : registration == AssetRegistrationResult::DuplicatePath
                        ? "AssetRegistry.DuplicatePath"
                        : "AssetRegistry.RegistrationFailed",
                std::move(registration_error),
            });
            continue;
        }
        ++result.registered_asset_count;
    }
    return result;
}

} // namespace nexus::assets

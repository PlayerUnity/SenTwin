#pragma once

#include "AssetRegistryEntry.h"

#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace nexus::assets {

enum class AssetRegistrationResult : uint8_t {
    Added,
    Updated,
    Unchanged,
    InvalidEntry,
    ReservedUuid,
    DuplicateUuid,
    DuplicatePath,
};

class AssetRegistry {
public:
    AssetRegistrationResult register_asset(
        AssetRegistryEntry entry,
        std::string* error = nullptr);

    bool remove_by_uuid(const std::string& uuid);
    bool remove_by_path(const std::filesystem::path& relative_path);
    void clear();

    const AssetRegistryEntry* find_by_uuid(const std::string& uuid) const;
    const AssetRegistryEntry* find_by_path(
        const std::filesystem::path& relative_path) const;
    std::optional<std::filesystem::path> relative_path_for_uuid(
        const std::string& uuid) const;
    std::optional<std::string> uuid_for_relative_path(
        const std::filesystem::path& relative_path) const;

    bool contains_uuid(const std::string& uuid) const;
    bool contains_path(const std::filesystem::path& relative_path) const;
    size_t size() const;
    bool empty() const;
    std::vector<AssetRegistryEntry> entries() const;

private:
    static std::filesystem::path normalize_relative_path(
        const std::filesystem::path& relative_path);
    static std::string path_key(const std::filesystem::path& relative_path);

    std::map<std::string, AssetRegistryEntry> entries_by_uuid_;
    std::map<std::string, std::string> uuid_by_path_;
};

} // namespace nexus::assets

#pragma once

#include "AssetRegistryEntry.h"

#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace sentwin::assets {

enum class AssetRegistrationResult : uint8_t {
    Added,
    Updated,
    Unchanged,
    InvalidEntry,
    ReservedUuid,
    DuplicateUuid,
    DuplicatePath,
    NotFound,
};

class AssetRegistry {
public:
    AssetRegistrationResult register_asset(
        AssetRegistryEntry entry,
        std::string* error = nullptr);
    AssetRegistrationResult apply_created(
        AssetRegistryEntry entry,
        std::string* error = nullptr);
    AssetRegistrationResult apply_modified(
        AssetRegistryEntry entry,
        std::string* error = nullptr);
    AssetRegistrationResult apply_moved(
        AssetRegistryEntry entry,
        std::string* error = nullptr);
    AssetRegistrationResult apply_moved(
        const std::filesystem::path& source,
        const std::filesystem::path& destination,
        std::string* error = nullptr);
    bool apply_deleted(const std::string& uuid);
    bool remove_uuid(const std::string& uuid);
    bool remove_path(const std::filesystem::path& relative_path);
    bool mark_missing(const std::string& uuid, bool missing = true);
    bool validate_indices(std::string* error = nullptr) const;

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
    // Main-thread owned snapshot preparation; caller checks generation across slices.
    bool copy_slice_to(AssetRegistry& destination, std::string& after, size_t limit, size_t& copied) const;
    uint64_t generation() const { return generation_; }
    void advance_generation_past(uint64_t previous) { if(generation_<=previous)generation_=previous==UINT64_MAX?previous:previous+1; }

private:
    static std::filesystem::path normalize_relative_path(
        const std::filesystem::path& relative_path);
    static std::string path_key(const std::filesystem::path& relative_path);
    AssetRegistrationResult validate_mutation_entry(
        AssetRegistryEntry& entry,
        std::string* error) const;

    std::map<std::string, AssetRegistryEntry> entries_by_uuid_;
    std::map<std::string, std::string> uuid_by_path_;
    uint64_t generation_ = 1;
    void changed() { if (generation_ != UINT64_MAX) ++generation_; }
};

} // namespace sentwin::assets

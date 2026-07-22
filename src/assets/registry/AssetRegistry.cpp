#include "AssetRegistry.h"

#include <algorithm>
#include <cctype>
#include <utility>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) {
        *error = message;
    }
}

bool entries_equal(
    const nexus::assets::AssetRegistryEntry& left,
    const nexus::assets::AssetRegistryEntry& right) {
    return left.handle == right.handle &&
        left.type == right.type &&
        left.relative_path == right.relative_path &&
        left.file_size == right.file_size &&
        left.last_write_time == right.last_write_time;
}

} // namespace

namespace nexus::assets {

AssetRegistrationResult AssetRegistry::register_asset(
    AssetRegistryEntry entry,
    std::string* error) {
    entry.relative_path = normalize_relative_path(entry.relative_path);
    if (is_reserved_asset_uuid(entry.handle.uuid)) {
        set_error(error,
            "Asset UUID '" + entry.handle.uuid + "' is reserved for a built-in engine asset");
        return AssetRegistrationResult::ReservedUuid;
    }
    std::string validation_error;
    if (!entry.validate(&validation_error)) {
        set_error(error, validation_error);
        return AssetRegistrationResult::InvalidEntry;
    }

    const std::string key = path_key(entry.relative_path);
    const auto path_owner = uuid_by_path_.find(key);
    if (path_owner != uuid_by_path_.end() && path_owner->second != entry.handle.uuid) {
        set_error(error,
            "Asset path '" + entry.relative_path.generic_string() +
            "' is already registered to UUID '" + path_owner->second + "'");
        return AssetRegistrationResult::DuplicatePath;
    }

    const auto existing = entries_by_uuid_.find(entry.handle.uuid);
    if (existing != entries_by_uuid_.end()) {
        const std::string old_key = path_key(existing->second.relative_path);
        if (old_key != key) {
            set_error(error,
                "Asset UUID '" + entry.handle.uuid + "' is already registered at path '" +
                existing->second.relative_path.generic_string() + "'");
            return AssetRegistrationResult::DuplicateUuid;
        }
        if (entries_equal(existing->second, entry)) {
            return AssetRegistrationResult::Unchanged;
        }
        existing->second = std::move(entry);
        return AssetRegistrationResult::Updated;
    }

    uuid_by_path_.emplace(key, entry.handle.uuid);
    entries_by_uuid_.emplace(entry.handle.uuid, std::move(entry));
    return AssetRegistrationResult::Added;
}

bool AssetRegistry::remove_by_uuid(const std::string& uuid) {
    const auto found = entries_by_uuid_.find(uuid);
    if (found == entries_by_uuid_.end()) {
        return false;
    }
    uuid_by_path_.erase(path_key(found->second.relative_path));
    entries_by_uuid_.erase(found);
    return true;
}

bool AssetRegistry::remove_by_path(const std::filesystem::path& relative_path) {
    const auto found = uuid_by_path_.find(path_key(relative_path));
    if (found == uuid_by_path_.end()) {
        return false;
    }
    const std::string uuid = found->second;
    uuid_by_path_.erase(found);
    entries_by_uuid_.erase(uuid);
    return true;
}

void AssetRegistry::clear() {
    entries_by_uuid_.clear();
    uuid_by_path_.clear();
}

const AssetRegistryEntry* AssetRegistry::find_by_uuid(const std::string& uuid) const {
    const auto found = entries_by_uuid_.find(uuid);
    return found == entries_by_uuid_.end() ? nullptr : &found->second;
}

const AssetRegistryEntry* AssetRegistry::find_by_path(
    const std::filesystem::path& relative_path) const {
    const auto path = uuid_by_path_.find(path_key(relative_path));
    return path == uuid_by_path_.end() ? nullptr : find_by_uuid(path->second);
}

std::optional<std::filesystem::path> AssetRegistry::relative_path_for_uuid(
    const std::string& uuid) const {
    const AssetRegistryEntry* entry = find_by_uuid(uuid);
    if (!entry) {
        return std::nullopt;
    }
    return entry->relative_path;
}

std::optional<std::string> AssetRegistry::uuid_for_relative_path(
    const std::filesystem::path& relative_path) const {
    const auto found = uuid_by_path_.find(path_key(relative_path));
    if (found == uuid_by_path_.end()) {
        return std::nullopt;
    }
    return found->second;
}

bool AssetRegistry::contains_uuid(const std::string& uuid) const {
    return find_by_uuid(uuid) != nullptr;
}

bool AssetRegistry::contains_path(const std::filesystem::path& relative_path) const {
    return find_by_path(relative_path) != nullptr;
}

size_t AssetRegistry::size() const {
    return entries_by_uuid_.size();
}

bool AssetRegistry::empty() const {
    return entries_by_uuid_.empty();
}

std::vector<AssetRegistryEntry> AssetRegistry::entries() const {
    std::vector<AssetRegistryEntry> result;
    result.reserve(entries_by_uuid_.size());
    for (const auto& [uuid, entry] : entries_by_uuid_) {
        (void)uuid;
        result.push_back(entry);
    }
    return result;
}

std::filesystem::path AssetRegistry::normalize_relative_path(
    const std::filesystem::path& relative_path) {
    return relative_path.lexically_normal();
}

std::string AssetRegistry::path_key(const std::filesystem::path& relative_path) {
    std::string key = normalize_relative_path(relative_path).generic_string();
#ifdef _WIN32
    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
#endif
    return key;
}

} // namespace nexus::assets

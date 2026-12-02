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
    const sentwin::assets::AssetRegistryEntry& left,
    const sentwin::assets::AssetRegistryEntry& right) {
    return left.handle == right.handle &&
        left.type == right.type &&
        left.relative_path == right.relative_path &&
        left.file_size == right.file_size &&
        left.last_write_time == right.last_write_time &&
        left.missing == right.missing;
}

} // namespace

namespace sentwin::assets {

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
        changed();
        return AssetRegistrationResult::Updated;
    }

    uuid_by_path_.emplace(key, entry.handle.uuid);
    entries_by_uuid_.emplace(entry.handle.uuid, std::move(entry));
    changed();
    return AssetRegistrationResult::Added;
}

AssetRegistrationResult AssetRegistry::validate_mutation_entry(
    AssetRegistryEntry& entry,
    std::string* error) const {
    entry.relative_path = normalize_relative_path(entry.relative_path);
    if (is_reserved_asset_uuid(entry.handle.uuid)) {
        set_error(
            error, "Asset UUID '" + entry.handle.uuid +
            "' is reserved for a built-in engine asset");
        return AssetRegistrationResult::ReservedUuid;
    }
    std::string validation_error;
    if (!entry.validate(&validation_error)) {
        set_error(error, validation_error);
        return AssetRegistrationResult::InvalidEntry;
    }
    return AssetRegistrationResult::Unchanged;
}

AssetRegistrationResult AssetRegistry::apply_created(
    AssetRegistryEntry entry,
    std::string* error) {
    const auto validation = validate_mutation_entry(entry, error);
    if (validation != AssetRegistrationResult::Unchanged)
        return validation;
    return register_asset(std::move(entry), error);
}

AssetRegistrationResult AssetRegistry::apply_modified(
    AssetRegistryEntry entry,
    std::string* error) {
    const auto validation = validate_mutation_entry(entry, error);
    if (validation != AssetRegistrationResult::Unchanged)
        return validation;
    const auto existing = entries_by_uuid_.find(entry.handle.uuid);
    if (existing == entries_by_uuid_.end()) {
        set_error(error, "Cannot modify an unregistered Asset UUID");
        return AssetRegistrationResult::NotFound;
    }
    if (path_key(existing->second.relative_path) !=
        path_key(entry.relative_path)) {
        set_error(error, "Asset modification cannot change its path");
        return AssetRegistrationResult::DuplicateUuid;
    }
    if (entries_equal(existing->second, entry))
        return AssetRegistrationResult::Unchanged;
    existing->second = std::move(entry);
    changed();
    return AssetRegistrationResult::Updated;
}

AssetRegistrationResult AssetRegistry::apply_moved(
    AssetRegistryEntry entry,
    std::string* error) {
    const auto validation = validate_mutation_entry(entry, error);
    if (validation != AssetRegistrationResult::Unchanged)
        return validation;
    const auto existing = entries_by_uuid_.find(entry.handle.uuid);
    if (existing == entries_by_uuid_.end()) {
        set_error(error, "Cannot move an unregistered Asset UUID");
        return AssetRegistrationResult::NotFound;
    }
    const std::string old_key =
        path_key(existing->second.relative_path);
    const std::string new_key = path_key(entry.relative_path);
    if (old_key == new_key)
        return apply_modified(std::move(entry), error);
    const auto destination = uuid_by_path_.find(new_key);
    if (destination != uuid_by_path_.end() &&
        destination->second != entry.handle.uuid) {
        set_error(error, "Move destination belongs to another Asset UUID");
        return AssetRegistrationResult::DuplicatePath;
    }
    // All validation is complete. Update both indexes as one mutation.
    uuid_by_path_.erase(old_key);
    uuid_by_path_[new_key] = entry.handle.uuid;
    existing->second = std::move(entry);
    changed();
    return AssetRegistrationResult::Updated;
}

AssetRegistrationResult AssetRegistry::apply_moved(
    const std::filesystem::path& source,
    const std::filesystem::path& destination,
    std::string* error) {
    const AssetRegistryEntry* existing = find_by_path(source);
    if (!existing) {
        set_error(error, "Cannot move an unregistered Asset path");
        return AssetRegistrationResult::NotFound;
    }
    AssetRegistryEntry moved = *existing;
    moved.relative_path = destination;
    return apply_moved(std::move(moved), error);
}

bool AssetRegistry::apply_deleted(const std::string& uuid) {
    return remove_uuid(uuid);
}

bool AssetRegistry::remove_uuid(const std::string& uuid) {
    return remove_by_uuid(uuid);
}

bool AssetRegistry::remove_path(
    const std::filesystem::path& relative_path) {
    return remove_by_path(relative_path);
}

bool AssetRegistry::mark_missing(
    const std::string& uuid,
    bool missing) {
    const auto found = entries_by_uuid_.find(uuid);
    if (found == entries_by_uuid_.end()) return false;
    if (found->second.missing != missing) { found->second.missing = missing; changed(); }
    return true;
}

bool AssetRegistry::validate_indices(std::string* error) const {
    if (entries_by_uuid_.size() != uuid_by_path_.size()) {
        set_error(error, "Asset Registry indexes have different sizes");
        return false;
    }
    for (const auto& [uuid, entry] : entries_by_uuid_) {
        const auto path = uuid_by_path_.find(
            path_key(entry.relative_path));
        if (path == uuid_by_path_.end() || path->second != uuid) {
            set_error(
                error, "Asset Registry UUID-to-path index is inconsistent");
            return false;
        }
    }
    for (const auto& [path, uuid] : uuid_by_path_) {
        const auto entry = entries_by_uuid_.find(uuid);
        if (entry == entries_by_uuid_.end() ||
            path_key(entry->second.relative_path) != path) {
            set_error(
                error, "Asset Registry path-to-UUID index is inconsistent");
            return false;
        }
    }
    return true;
}

bool AssetRegistry::remove_by_uuid(const std::string& uuid) {
    const auto found = entries_by_uuid_.find(uuid);
    if (found == entries_by_uuid_.end()) {
        return false;
    }
    uuid_by_path_.erase(path_key(found->second.relative_path));
    entries_by_uuid_.erase(found);
    changed();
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
    changed();
    return true;
}

void AssetRegistry::clear() {
    if (!entries_by_uuid_.empty()) changed();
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
bool AssetRegistry::copy_slice_to(AssetRegistry& destination,std::string& after,size_t limit,size_t& copied) const {
    auto it=after.empty()?entries_by_uuid_.begin():entries_by_uuid_.upper_bound(after);
    for(;it!=entries_by_uuid_.end() && copied<limit;++it,++copied) {
        destination.register_asset(it->second);after=it->first;
    }
    return it==entries_by_uuid_.end();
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

} // namespace sentwin::assets

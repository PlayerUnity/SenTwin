#include "AssetRegistryDiff.h"

#include <algorithm>
#include <stdexcept>
#include <unordered_set>

namespace {

bool content_metadata_changed(
    const sentwin::assets::AssetRegistryEntry& previous,
    const sentwin::assets::AssetRegistryEntry& current) {
    return previous.type != current.type ||
        previous.file_size != current.file_size ||
        previous.last_write_time != current.last_write_time ||
        previous.missing != current.missing;
}

} // namespace

namespace sentwin::assets {

const std::string& AssetRegistryChange::uuid() const {
    if (current) {
        return current->handle.uuid;
    }
    if (previous) {
        return previous->handle.uuid;
    }
    throw std::logic_error("AssetRegistryChange has neither previous nor current entry");
}

std::vector<AssetRegistryChange> diff_asset_registries(
    const AssetRegistry& previous,
    const AssetRegistry& current) {
    std::vector<AssetRegistryChange> changes;
    std::unordered_set<std::string> visited;

    for (const AssetRegistryEntry& current_entry : current.entries()) {
        visited.insert(current_entry.handle.uuid);
        const AssetRegistryEntry* previous_entry =
            previous.find_by_uuid(current_entry.handle.uuid);
        if (!previous_entry) {
            changes.push_back({
                AssetRegistryChangeType::Added,
                std::nullopt,
                current_entry,
                false,
            });
            continue;
        }

        const bool moved = previous_entry->relative_path != current_entry.relative_path;
        const bool modified = content_metadata_changed(*previous_entry, current_entry);
        if (moved) {
            changes.push_back({
                AssetRegistryChangeType::Moved,
                *previous_entry,
                current_entry,
                modified,
            });
        } else if (modified) {
            changes.push_back({
                AssetRegistryChangeType::Modified,
                *previous_entry,
                current_entry,
                true,
            });
        }
    }

    for (const AssetRegistryEntry& previous_entry : previous.entries()) {
        if (visited.contains(previous_entry.handle.uuid)) {
            continue;
        }
        changes.push_back({
            AssetRegistryChangeType::Removed,
            previous_entry,
            std::nullopt,
            false,
        });
    }

    std::sort(changes.begin(), changes.end(),
        [](const AssetRegistryChange& left, const AssetRegistryChange& right) {
            if (left.uuid() != right.uuid()) {
                return left.uuid() < right.uuid();
            }
            return left.type < right.type;
        });
    return changes;
}

const char* asset_registry_change_type_name(AssetRegistryChangeType type) {
    switch (type) {
    case AssetRegistryChangeType::Added: return "Added";
    case AssetRegistryChangeType::Modified: return "Modified";
    case AssetRegistryChangeType::Moved: return "Moved";
    case AssetRegistryChangeType::Removed: return "Removed";
    }
    return "Unknown";
}

} // namespace sentwin::assets

#pragma once

#include "AssetRegistry.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace sentwin::assets {

enum class AssetRegistryChangeType : uint8_t {
    Added,
    Modified,
    Moved,
    Removed,
};

struct AssetRegistryChange {
    AssetRegistryChangeType type = AssetRegistryChangeType::Added;
    std::optional<AssetRegistryEntry> previous;
    std::optional<AssetRegistryEntry> current;
    bool content_modified = false;

    const std::string& uuid() const;
};

std::vector<AssetRegistryChange> diff_asset_registries(
    const AssetRegistry& previous,
    const AssetRegistry& current);

const char* asset_registry_change_type_name(AssetRegistryChangeType type);

} // namespace sentwin::assets

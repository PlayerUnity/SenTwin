#pragma once

#include <filesystem>
#include <string>

namespace sentwin::assets {

// Lightweight Registry probe. The full typed component document is validated
// by PrefabAssetSerializer::load, not by the directory scanner.
bool read_prefab_asset_identity(const std::filesystem::path& path,
    std::string& uuid, std::string* error = nullptr);

} // namespace sentwin::assets

#pragma once

#include "../AssetHandle.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace sentwin::assets {

enum class AssetType : uint8_t {
    Unknown,
    Material,
    Model,
    Mesh,
    Texture,
    Skeleton,
    Animation,
    Scene,
    Prefab,
    CSharpScript,
    ScriptAssembly,
    InputAction,
    Font,
    Environment,
};

struct AssetRegistryEntry {
    AssetHandle handle;
    AssetType type = AssetType::Unknown;
    std::filesystem::path relative_path;
    uint64_t file_size = 0;
    std::filesystem::file_time_type last_write_time{};
    bool missing = false;

    bool validate(std::string* error = nullptr) const;
};

const char* asset_type_name(AssetType type);
AssetType asset_type_from_extension(std::string_view extension);
bool is_reserved_asset_uuid(std::string_view uuid);

} // namespace sentwin::assets

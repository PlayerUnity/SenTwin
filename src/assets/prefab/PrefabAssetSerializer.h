#pragma once

#include "../../scene/PrefabData.h"

#include <filesystem>
#include <string>

namespace nexus::assets {

class PrefabAssetSerializer {
public:
    static constexpr const char* kFileExtension = ".prefab";
    static constexpr const char* kLegacyFileExtension = ".nprefab";
    static bool save(const nexus::scene::PrefabData& data,
        const std::filesystem::path& path, std::string* error = nullptr);
    static bool load(const std::filesystem::path& path,
        nexus::scene::PrefabData& data, std::string* error = nullptr);
    static bool serialize_to_utf8(const nexus::scene::PrefabData& data,
        std::string& bytes, std::string* error = nullptr);
    static bool deserialize_from_utf8(std::string_view bytes,
        nexus::scene::PrefabData& data, std::string* error = nullptr);
};

} // namespace nexus::assets

#pragma once

#include "../../scene/PrefabData.h"
#include "ModelPrefabVariantJson.h"

#include <filesystem>
#include <string>

namespace sentwin::assets {

class PrefabAssetSerializer {
public:
    static constexpr const char* kFileExtension = ".prefab";
    static constexpr const char* kLegacyFileExtension = ".nprefab";
    static bool save(const sentwin::scene::PrefabData& data,
        const std::filesystem::path& path, std::string* error = nullptr);
    static bool load(const std::filesystem::path& path,
        sentwin::scene::PrefabData& data, std::string* error = nullptr);
    // The planner must reject data a later canonical rewrite could discard.
    static bool load_for_apply_plan(const std::filesystem::path& path,
        sentwin::scene::PrefabData& data, std::string* error = nullptr, std::string* source_bytes = nullptr);
    static bool supports_apply_transaction(const std::filesystem::path& path);
    // The caller supplies serialized, validated snapshots of the same asset.
    // Compare and publish under the same filesystem transaction.
    static bool replace_apply_source(const std::filesystem::path& path, std::string_view expected,
        std::string_view replacement, std::string& error);
    static bool serialize_to_utf8(const sentwin::scene::PrefabData& data,
        std::string& bytes, std::string* error = nullptr, int indent = -1);
    static bool deserialize_from_utf8(std::string_view bytes,
        sentwin::scene::PrefabData& data, std::string* error = nullptr);
    static bool load_variant(const std::filesystem::path&, ModelPrefabVariant&, std::string* error = nullptr,
        std::string* source_bytes = nullptr);
    static bool create_variant(const ModelPrefabVariant&, const std::filesystem::path&, std::string* error);
};

} // namespace sentwin::assets

#pragma once

#include "../AssetHandle.h"
#include "../core/AssetBounds.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <map>
#include <vector>

namespace sentwin::assets {

inline constexpr uint32_t kInvalidModelNodeIndex = UINT32_MAX;

struct ModelNode {
    std::string name;
    uint32_t parent_index = kInvalidModelNodeIndex;
    std::vector<uint32_t> children;
    glm::mat4 local_transform{1.0f};
    std::vector<AssetHandle> mesh_refs;
    std::string source_node_path;
    Aabb local_bounds;
    Aabb hierarchy_bounds;
};

struct ModelAsset {
    AssetHandle handle;
    std::string name;
    std::filesystem::path source_path;
    uint32_t root_node = kInvalidModelNodeIndex;
    std::vector<ModelNode> nodes;
    std::vector<AssetHandle> mesh_refs;
    std::vector<AssetHandle> material_refs;
    bool use_imported_materials = true;
    std::map<std::string, std::string> material_remaps;
    AssetHandle skeleton_ref;
    std::vector<AssetHandle> animation_refs;
    Aabb bounds;

    bool validate(std::string* error = nullptr) const;
    bool validate_hierarchy(std::string* error = nullptr) const;
    void recalculate_hierarchy_bounds();
};

} // namespace sentwin::assets

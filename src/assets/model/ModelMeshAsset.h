#pragma once

#include "../AssetHandle.h"
#include "../core/AssetBounds.h"
#include "MeshVertexStreams.h"

#include <cstdint>
#include <string>
#include <vector>

namespace nexus::assets {

struct SubMesh {
    uint32_t first_index = 0;
    uint32_t index_count = 0;
    int32_t base_vertex = 0;
    AssetHandle material_ref;
    Aabb bounds;

    bool validate(size_t total_index_count, std::string* error = nullptr) const;
};

struct MeshAsset {
    AssetHandle handle;
    std::string name;
    CpuMeshGeometry geometry;
    std::vector<SubMesh> submeshes;
    Aabb bounds;

    void recalculate_bounds();
    bool validate(std::string* error = nullptr) const;
};

} // namespace nexus::assets

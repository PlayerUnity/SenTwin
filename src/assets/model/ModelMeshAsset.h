#pragma once

#include "../AssetHandle.h"
#include "../core/AssetBounds.h"
#include "MeshVertexStreams.h"

#include <cstdint>
#include <string>
#include <vector>

namespace sentwin::assets {

struct SubMesh {
    uint32_t first_index = 0;
    uint32_t index_count = 0;
    int32_t base_vertex = 0;
    AssetHandle material_ref;
    Aabb bounds;

    bool validate(size_t total_index_count, std::string* error = nullptr) const;
};

struct MeshChunk {
    struct Meshlet {
        uint32_t vertex_offset = 0;
        uint32_t vertex_count = 0;
        uint32_t primitive_offset = 0;
        uint32_t primitive_count = 0;
        glm::vec3 center{0.0f};
        float radius = 0.0f;
        glm::vec3 cone_apex{0.0f};
        glm::vec3 cone_axis{0.0f, 0.0f, 1.0f};
        float cone_cutoff = 1.0f;
    };
    uint32_t first_index = 0;
    uint32_t index_count = 0;
    uint32_t submesh_index = 0;
    uint32_t unique_vertex_count = 0;
    AssetHandle material_ref;
    Aabb bounds;
    struct Lod {
        uint32_t level = 0;
        uint32_t first_index = 0;
        uint32_t index_count = 0;
        float geometric_error = 0.0f;
        std::vector<Meshlet> meshlets;
        std::vector<uint32_t> meshlet_vertices;
        std::vector<uint8_t> meshlet_primitives;
    };
    std::vector<Lod> lods;

    bool validate(
        size_t total_index_count,
        size_t total_lod_index_count,
        const std::vector<SubMesh>& submeshes,
        std::string* error = nullptr) const;
};

struct MeshAsset {
    AssetHandle handle;
    std::string name;
    CpuMeshGeometry geometry;
    std::vector<uint32_t> lod_indices;
    std::vector<SubMesh> submeshes;
    std::vector<MeshChunk> chunks;
    Aabb bounds;
    uint32_t gpu_layout_version = 4;
    // Set only by a validated versioned skin binding.
    bool skin_enabled = false;

    void recalculate_bounds();
    bool validate(std::string* error = nullptr) const;
};

} // namespace sentwin::assets

#include "ModelMeshAsset.h"

#include <limits>
#include <cmath>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) {
        *error = message;
    }
}

} // namespace

namespace sentwin::assets {

bool SubMesh::validate(size_t total_index_count, std::string* error) const {
    if (index_count == 0 || index_count % 3 != 0) {
        set_error(error, "SubMesh index_count must be non-zero and divisible by three");
        return false;
    }

    const uint64_t range_end =
        static_cast<uint64_t>(first_index) + static_cast<uint64_t>(index_count);
    if (range_end > total_index_count) {
        set_error(error, "SubMesh index range is outside the MeshAsset index buffer");
        return false;
    }

    if (!bounds.valid()) {
        set_error(error, "SubMesh bounds are invalid");
        return false;
    }

    return true;
}

bool MeshChunk::validate(
    size_t total_index_count,
    size_t total_lod_index_count,
    const std::vector<SubMesh>& submeshes,
    std::string* error) const {
    if (index_count == 0 || index_count % 3 != 0) {
        set_error(error, "MeshChunk index_count must be non-zero and divisible by three");
        return false;
    }
    if (submesh_index >= submeshes.size()) {
        set_error(error, "MeshChunk references an invalid SubMesh");
        return false;
    }
    const uint64_t range_end =
        static_cast<uint64_t>(first_index) + index_count;
    if (range_end > total_index_count) {
        set_error(error, "MeshChunk index range is outside the MeshAsset index buffer");
        return false;
    }
    const SubMesh& submesh = submeshes[submesh_index];
    const uint64_t submesh_end =
        static_cast<uint64_t>(submesh.first_index) + submesh.index_count;
    if (first_index < submesh.first_index || range_end > submesh_end) {
        set_error(error, "MeshChunk must remain inside its source SubMesh");
        return false;
    }
    if (unique_vertex_count == 0 || !bounds.valid()) {
        set_error(error, "MeshChunk must contain vertices and valid bounds");
        return false;
    }
    if (material_ref != submesh.material_ref) {
        set_error(error, "MeshChunk material must match its source SubMesh");
        return false;
    }
    uint32_t expected_level = 0;
    uint32_t previous_index_count = index_count;
    for (const Lod& lod : lods) {
        if (lod.level != expected_level++ ||
            lod.index_count == 0 || lod.index_count % 3 != 0 ||
            static_cast<uint64_t>(lod.first_index) + lod.index_count >
                total_lod_index_count ||
            lod.index_count > previous_index_count ||
            !std::isfinite(lod.geometric_error) ||
            lod.geometric_error < 0.0f) {
            set_error(error, "MeshChunk contains an invalid LOD range");
            return false;
        }
        for (const Meshlet& meshlet : lod.meshlets) {
            if (meshlet.vertex_count == 0 ||
                meshlet.primitive_count == 0 ||
                static_cast<uint64_t>(meshlet.vertex_offset) +
                    meshlet.vertex_count > lod.meshlet_vertices.size() ||
                static_cast<uint64_t>(meshlet.primitive_offset) +
                    static_cast<uint64_t>(meshlet.primitive_count) * 3 >
                        lod.meshlet_primitives.size() ||
                !std::isfinite(meshlet.radius) || meshlet.radius < 0.0f ||
                !std::isfinite(meshlet.cone_cutoff)) {
                set_error(error, "MeshChunk LOD contains invalid Meshlet data");
                return false;
            }
        }
        previous_index_count = lod.index_count;
    }
    if (!lods.empty() && lods.front().index_count != index_count) {
        set_error(error, "MeshChunk LOD0 must preserve the complete Chunk");
        return false;
    }
    return true;
}

void MeshAsset::recalculate_bounds() {
    bounds.reset();
    for (const glm::vec3& position : geometry.vertices.positions) {
        bounds.expand(position);
    }
}

bool MeshAsset::validate(std::string* error) const {
    if (gpu_layout_version == 0 || gpu_layout_version > 4) {
        set_error(error, "MeshAsset GPU layout version is unsupported");
        return false;
    }
    if (!handle.valid()) {
        set_error(error, "MeshAsset handle cannot be empty");
        return false;
    }

    if (name.empty()) {
        set_error(error, "MeshAsset name cannot be empty");
        return false;
    }

    if (!geometry.validate(error)) {
        return false;
    }

    if (!bounds.valid()) {
        set_error(error, "MeshAsset bounds are invalid");
        return false;
    }

    if (submeshes.empty()) {
        set_error(error, "MeshAsset must contain at least one SubMesh");
        return false;
    }

    uint64_t expected_first_index = 0;
    for (const SubMesh& submesh : submeshes) {
        if (!submesh.validate(geometry.indices.size(), error)) {
            return false;
        }
        if (submesh.first_index != expected_first_index) {
            set_error(error, "SubMesh ranges must be ordered and contiguous");
            return false;
        }

        const uint64_t range_end =
            static_cast<uint64_t>(submesh.first_index) + submesh.index_count;
        for (uint64_t index_offset = submesh.first_index;
             index_offset < range_end;
             ++index_offset) {
            const int64_t effective_vertex =
                static_cast<int64_t>(geometry.indices[index_offset]) + submesh.base_vertex;
            if (effective_vertex < 0 ||
                effective_vertex >= static_cast<int64_t>(geometry.vertices.vertex_count())) {
                set_error(error, "SubMesh index plus base_vertex is outside the vertex range");
                return false;
            }
        }
        expected_first_index = range_end;
    }

    if (expected_first_index != geometry.indices.size()) {
        set_error(error, "SubMesh ranges must cover the complete MeshAsset index buffer");
        return false;
    }

    uint64_t expected_chunk_first_index = 0;
    for (const MeshChunk& chunk : chunks) {
        if (!chunk.validate(
                geometry.indices.size(),
                lod_indices.size(),
                submeshes,
                error)) {
            return false;
        }
        if (chunk.first_index != expected_chunk_first_index) {
            set_error(error, "MeshChunk ranges must be ordered and contiguous");
            return false;
        }
        expected_chunk_first_index =
            static_cast<uint64_t>(chunk.first_index) + chunk.index_count;
    }
    for (uint32_t index : lod_indices) {
        if (index >= geometry.vertices.vertex_count()) {
            set_error(error, "Mesh LOD index is outside the vertex range");
            return false;
        }
    }
    if (!chunks.empty() &&
        expected_chunk_first_index != geometry.indices.size()) {
        set_error(error, "MeshChunk ranges must cover the complete index buffer");
        return false;
    }

    return true;
}

} // namespace sentwin::assets

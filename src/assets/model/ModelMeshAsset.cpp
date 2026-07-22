#include "ModelMeshAsset.h"

#include <limits>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) {
        *error = message;
    }
}

} // namespace

namespace nexus::assets {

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

void MeshAsset::recalculate_bounds() {
    bounds.reset();
    for (const glm::vec3& position : geometry.vertices.positions) {
        bounds.expand(position);
    }
}

bool MeshAsset::validate(std::string* error) const {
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

    return true;
}

} // namespace nexus::assets

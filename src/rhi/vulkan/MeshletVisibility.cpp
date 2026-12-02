#include "MeshletVisibility.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace sentwin::rhi::vulkan {
namespace {

void set_error(std::string* error, const std::string& value) {
    if (error) *error = value;
}

bool finite(const glm::vec3& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) &&
        std::isfinite(value.z);
}

bool finite(const glm::mat4& value) {
    for (glm::length_t column = 0; column < 4; ++column)
        for (glm::length_t row = 0; row < 4; ++row)
            if (!std::isfinite(value[column][row])) return false;
    return true;
}

bool checked_end(uint32_t first, uint32_t count, uint64_t limit) {
    return count > 0 &&
        static_cast<uint64_t>(first) + count <= limit;
}

} // namespace

bool validate_meshlet_draw_ranges(
    const GpuMeshChunk& chunk,
    size_t lod_level,
    std::string* error) {
    if (chunk.residency != GpuMeshChunk::ResidencyState::Resident) {
        set_error(error, "Chunk is not Resident");
        return false;
    }
    if (lod_level >= chunk.lods.size()) {
        set_error(error, "LOD index is out of range");
        return false;
    }
    const GpuMeshChunk::Lod& lod = chunk.lods[lod_level];
    if (lod.meshlets.empty()) return true;
    if (!chunk.vertex_range.valid() || !chunk.index_range.valid() ||
        !chunk.meshlet_range.valid() ||
        !chunk.meshlet_vertex_remap_range.valid() ||
        !chunk.meshlet_primitive_range.valid()) {
        set_error(error, "Meshlet GPU Buffer Range is invalid");
        return false;
    }
    const uint64_t index_capacity =
        chunk.index_range.size / sizeof(uint32_t);
    if (!checked_end(lod.first_index, lod.index_count, index_capacity)) {
        set_error(error, "LOD Index Range exceeds the Chunk Index Range");
        return false;
    }
    for (const GpuMeshChunk::Meshlet& meshlet : lod.meshlets) {
        if (!checked_end(
                meshlet.first_index,
                meshlet.index_count,
                index_capacity)) {
            set_error(error, "Meshlet Index Range exceeds the GPU Index Range");
            return false;
        }
        if (meshlet.index_count % 3 != 0) {
            set_error(error, "Meshlet Index Count is not triangular");
            return false;
        }
        if (!finite(meshlet.center) || !finite(meshlet.cone_apex) ||
            !finite(meshlet.cone_axis) ||
            !std::isfinite(meshlet.radius) || meshlet.radius < 0.0f ||
            !std::isfinite(meshlet.cone_cutoff) ||
            meshlet.cone_cutoff < -1.0f ||
            meshlet.cone_cutoff > 1.0f) {
            set_error(error, "Meshlet Bounds or Cone contains invalid values");
            return false;
        }
        if (meshlet.cone_cutoff < 1.0f &&
            glm::dot(meshlet.cone_axis, meshlet.cone_axis) < 1.0e-10f) {
            set_error(error, "Meshlet Cone Axis is degenerate");
            return false;
        }
    }
    return true;
}

MeshletVisibilityResult evaluate_meshlet_visibility(
    const GpuMeshChunk::Meshlet& meshlet,
    const glm::mat4& model,
    const glm::vec3& camera_position,
    const Frustum* frustum,
    bool double_sided) {
    if (!finite(model) || !finite(camera_position) ||
        !finite(meshlet.center) || !finite(meshlet.cone_apex) ||
        !finite(meshlet.cone_axis) || !std::isfinite(meshlet.radius) ||
        meshlet.radius < 0.0f || !std::isfinite(meshlet.cone_cutoff) ||
        meshlet.cone_cutoff < -1.0f || meshlet.cone_cutoff > 1.0f)
        return MeshletVisibilityResult::InvalidFallback;

    const glm::vec3 basis_scale{
        glm::length(glm::vec3(model[0])),
        glm::length(glm::vec3(model[1])),
        glm::length(glm::vec3(model[2]))};
    const float maximum_scale =
        std::max({basis_scale.x, basis_scale.y, basis_scale.z});
    if (!finite(basis_scale) || maximum_scale <= 1.0e-8f)
        return MeshletVisibilityResult::InvalidFallback;

    const glm::vec3 center =
        glm::vec3(model * glm::vec4(meshlet.center, 1.0f));
    const float radius = meshlet.radius * maximum_scale;
    if (!finite(center) || !std::isfinite(radius))
        return MeshletVisibilityResult::InvalidFallback;
    if (frustum) {
        Aabb bounds;
        bounds.expand(center - glm::vec3(radius));
        bounds.expand(center + glm::vec3(radius));
        if (!frustum->intersects(bounds))
            return MeshletVisibilityResult::Culled;
    }

    const float minimum_scale =
        std::min({basis_scale.x, basis_scale.y, basis_scale.z});
    const bool non_uniform =
        maximum_scale - minimum_scale >
        std::max(1.0e-5f, maximum_scale * 1.0e-4f);
    const float determinant = glm::determinant(glm::mat3(model));
    const bool mirrored = determinant < 0.0f;
    // Cone backface culling is deliberately disabled for double-sided,
    // mirrored and non-uniform transforms. The transformed cone is not
    // conservative in those cases, while the sphere/frustum test remains so.
    if (!double_sided && !mirrored && !non_uniform &&
        meshlet.cone_cutoff < 1.0f) {
        const float axis_length = glm::length(meshlet.cone_axis);
        if (!std::isfinite(axis_length) || axis_length <= 1.0e-5f)
            return MeshletVisibilityResult::InvalidFallback;
        const glm::vec3 transformed_axis =
            glm::mat3(glm::transpose(glm::inverse(model))) *
            (meshlet.cone_axis / axis_length);
        const float transformed_length = glm::length(transformed_axis);
        if (!std::isfinite(transformed_length) ||
            transformed_length <= 1.0e-5f)
            return MeshletVisibilityResult::InvalidFallback;
        const glm::vec3 axis = transformed_axis / transformed_length;
        const glm::vec3 apex =
            glm::vec3(model * glm::vec4(meshlet.cone_apex, 1.0f));
        const glm::vec3 view = apex - camera_position;
        const float view_length = glm::length(view);
        if (!finite(apex) || !std::isfinite(view_length))
            return MeshletVisibilityResult::InvalidFallback;
        if (view_length > 1.0e-5f &&
            glm::dot(view / view_length, axis) >= meshlet.cone_cutoff)
            return MeshletVisibilityResult::Culled;
    }
    return MeshletVisibilityResult::Visible;
}

} // namespace sentwin::rhi::vulkan

#pragma once

#include "GpuMesh.h"
#include "../../scene/Frustum.h"

#include <string>

namespace sentwin::rhi::vulkan {

enum class MeshletVisibilityResult : uint8_t {
    Visible,
    Culled,
    InvalidFallback,
};

bool validate_meshlet_draw_ranges(
    const GpuMeshChunk& chunk,
    size_t lod_level,
    std::string* error = nullptr);

MeshletVisibilityResult evaluate_meshlet_visibility(
    const GpuMeshChunk::Meshlet& meshlet,
    const glm::mat4& model,
    const glm::vec3& camera_position,
    const Frustum* frustum,
    bool double_sided);

} // namespace sentwin::rhi::vulkan

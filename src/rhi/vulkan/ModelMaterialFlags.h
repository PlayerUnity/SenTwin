#pragma once

#include "../../scene/ModelInstance.h"

namespace sentwin::rhi::vulkan {

// Shared by instanced/indirect and direct model submission. Bit 3 belongs to
// the draw's instancing mode; material flags must never set it.
inline constexpr unsigned kIgnoreModelVertexColors = 2048;
inline float model_material_flags(const ModelInstanceMaterial& material, bool double_sided) {
    return static_cast<float>(material.alpha_mode) +
        (double_sided ? 4.0f : 0.0f) +
        (material.base_color_texture_ref.valid() ? 16.0f : 0.0f) +
        (material.normal_texture_ref.valid() ? 32.0f : 0.0f) +
        (material.metallic_texture_ref.valid() ? 64.0f : 0.0f) +
        (material.roughness_texture_ref.valid() ? 128.0f : 0.0f) +
        (material.occlusion_texture_ref.valid() ? 256.0f : 0.0f) +
        (material.emissive_texture_ref.valid() ? 512.0f : 0.0f) +
        (material.packed_metallic_roughness ? 1024.0f : 0.0f) +
        (material.use_vertex_colors ? 0.0f : static_cast<float>(kIgnoreModelVertexColors));
}

} // namespace sentwin::rhi::vulkan

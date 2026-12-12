#pragma once
#include "VulkanVisibilitySystem.h"
#include "../../scene/MeshRendererComponent.h"
#include "../../core/FrameDiagnostics.h"

namespace sentwin::rhi::vulkan {
namespace visibility_key_detail {
inline void hash_combine(uint64_t& seed, uint64_t value) {
    seed ^= value + 0x9e3779b97f4a7c15ull + (seed << 6) + (seed >> 2);
}
inline void hash_matrix(uint64_t& seed, const glm::mat4& matrix) {
    for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 4; ++row)
            hash_combine(seed, std::hash<float>{}(matrix[column][row]));
}
}
struct VisibilityFrameCacheKey {
    uint64_t candidate_membership = 0;
    uint64_t camera_view_projection = 0;
    uint32_t viewport_width = 0;
    uint32_t viewport_height = 0;
    uint64_t model_transform_generation = 0;
    uint64_t chunk_residency_generation = 0;
    uint64_t lod_generation = 0;
    uint64_t material_generation = 0;
    bool hi_z_valid = false;

    bool operator==(const VisibilityFrameCacheKey&) const = default;
};


inline void append_visibility_chunk_key(VisibilityFrameCacheKey& key,
    const GpuMeshChunk& chunk, size_t index) {
    using visibility_key_detail::hash_combine;
    hash_combine(key.chunk_residency_generation, index);
    hash_combine(key.chunk_residency_generation, static_cast<uint64_t>(chunk.residency));
    const auto range = [&](const GpuBufferRange& value) {
        hash_combine(key.chunk_residency_generation, value.page_id.value);
        hash_combine(key.chunk_residency_generation, value.generation);
        hash_combine(key.chunk_residency_generation, reinterpret_cast<uintptr_t>(value.buffer));
        hash_combine(key.chunk_residency_generation, value.offset);
        hash_combine(key.chunk_residency_generation, value.size);
    };
    range(chunk.vertex_range);
    range(chunk.index_range);
    range(chunk.meshlet_range);
    range(chunk.meshlet_vertex_remap_range);
    range(chunk.meshlet_primitive_range);
    hash_combine(key.chunk_residency_generation, chunk.lods.size());
    hash_combine(key.material_generation, std::hash<std::string>{}(chunk.material_ref.uuid));
}

inline VisibilityFrameCacheKey make_visibility_cache_key(
    const SceneRenderData& scene,
    const VulkanVisibilityViewInput& input,
    uint64_t lod_generation) {
    using visibility_key_detail::hash_combine;
    using visibility_key_detail::hash_matrix;
    namespace fd = sentwin::core::diagnostics;
    VisibilityFrameCacheKey key;
    // Candidate identity, not the Scene's camera/lighting/general generation.
    // Primitive component replacement remains guarded by its local generation.
    key.candidate_membership = 1469598103934665603ull;
    hash_combine(key.candidate_membership, scene.extraction_scope);
    hash_combine(key.candidate_membership, scene.mesh_renderer_generation);
    hash_combine(key.candidate_membership, scene.mesh_renderers.size());
    hash_combine(key.candidate_membership, scene.models.size());
    key.viewport_width = input.camera.viewport_width;
    key.viewport_height = input.camera.viewport_height;
    key.hi_z_valid = input.depth_history_valid;
    key.lod_generation = lod_generation;
    key.camera_view_projection = 1469598103934665603ull;
    hash_matrix(
        key.camera_view_projection,
        input.camera.view_projection);
    key.model_transform_generation = 1469598103934665603ull;
    key.chunk_residency_generation = 1469598103934665603ull;
    key.material_generation = 1469598103934665603ull;
    for (const SceneMeshRenderData& mesh :
         scene.mesh_renderers) {
        hash_combine(key.candidate_membership, std::hash<std::string>{}(mesh.game_object_id.value()));
        hash_combine(key.candidate_membership, mesh.mesh_ready);
        hash_combine(key.candidate_membership, std::hash<std::string>{}(mesh.mesh_ref.uuid));
        for (int axis = 0; axis < 3; ++axis) {
            hash_combine(key.model_transform_generation, std::hash<float>{}(mesh.world_bounds.min[axis]));
            hash_combine(key.model_transform_generation, std::hash<float>{}(mesh.world_bounds.max[axis]));
        }
        hash_combine(
            key.model_transform_generation,
            std::hash<std::string>{}(
                mesh.game_object_id.value()));
        hash_matrix(
            key.model_transform_generation,
            mesh.world_transform);
        hash_combine(
            key.material_generation,
            mesh.active ? 1 : 0);
        if (mesh.component) {
            const Material& material = mesh.component->material();
            hash_combine(
                key.material_generation,
                std::hash<float>{}(material.base_color.r));
            hash_combine(
                key.material_generation,
                std::hash<float>{}(material.base_color.g));
            hash_combine(
                key.material_generation,
                std::hash<float>{}(material.base_color.b));
            hash_combine(
                key.material_generation,
                std::hash<float>{}(material.metallic));
            hash_combine(
                key.material_generation,
                std::hash<float>{}(material.roughness));
            hash_combine(
                key.material_generation,
                std::hash<std::string>{}(
                    material.texture_slot));
            hash_combine(
                key.material_generation,
                std::hash<std::string>{}(
                    mesh.component->material_ref().handle.uuid));
        }
    }
    for (const SceneModelRenderData& model : scene.models) {
        hash_combine(key.candidate_membership, std::hash<std::string>{}(model.game_object_id.value()));
        hash_combine(key.candidate_membership, model.nodes.size());
        hash_combine(key.candidate_membership, model.mesh_ranges.size());
        hash_combine(
            key.model_transform_generation,
            std::hash<std::string>{}(
                model.game_object_id.value()));
        hash_combine(
            key.model_transform_generation,
            model.active ? 1 : 0);
        const ModelInstance* instance = model.runtime_instance;
        if (!instance) continue;
        hash_combine(key.candidate_membership, instance->resource_binding_version());
        hash_combine(key.material_generation, instance->visibility_material_signature());
        if (!model.embedded_generation.empty())
            hash_combine(key.material_generation, model.embedded_material_generation);
        hash_combine(
            key.model_transform_generation,
            instance->active() ? 1 : 0);
        hash_combine(
            key.model_transform_generation,
            instance->render_ready() ? 1 : 0);
        hash_combine(
            key.model_transform_generation,
            static_cast<uint64_t>(
                instance->initial_load_state()));
        for (const RenderProxyNode& node : model.nodes) {
            hash_combine(key.candidate_membership, node.node_index);
            hash_combine(key.candidate_membership, node.mesh_range_begin);
            hash_combine(key.candidate_membership, node.mesh_range_count);
            if (!node.world_transform_generation || !node.bounds_generation)
                hash_matrix(key.model_transform_generation, node.transform);
            if (!node.bounds_generation) {
                for (int axis = 0; axis < 3; ++axis) {
                    hash_combine(key.model_transform_generation, std::hash<float>{}(node.world_bounds.min[axis]));
                    hash_combine(key.model_transform_generation, std::hash<float>{}(node.world_bounds.max[axis]));
                    hash_combine(key.model_transform_generation, std::hash<float>{}(node.hierarchy_world_bounds.min[axis]));
                    hash_combine(key.model_transform_generation, std::hash<float>{}(node.hierarchy_world_bounds.max[axis]));
                }
            }
            hash_combine(
                key.model_transform_generation,
                node.world_transform_generation);
            hash_combine(
                key.model_transform_generation,
                node.bounds_generation);
            uint32_t previous_binding = UINT32_MAX;
            for (uint32_t range_index = node.mesh_range_begin;
                 range_index < node.mesh_range_begin +
                     node.mesh_range_count;
                 ++range_index) {
                const RenderProxyMeshRange& binding =
                    model.mesh_ranges[range_index];
                if (binding.mesh_binding_index == previous_binding)
                    continue;
                previous_binding = binding.mesh_binding_index;
                if (!binding.gpu_mesh) continue;
                hash_combine(key.candidate_membership, binding.mesh_binding_index);
                hash_combine(key.candidate_membership, binding.gpu_mesh->resource_identity());
                hash_combine(
                    key.chunk_residency_generation,
                    std::hash<std::string>{}(
                        binding.gpu_mesh->source_handle().uuid));
                for (size_t chunk_index = 0;
                     chunk_index <
                         binding.gpu_mesh->chunks().size();
                     ++chunk_index) {
                    fd::count(fd::Counter::VisibilityKeyChunkVisit);
                    const auto& chunk =
                        binding.gpu_mesh->chunks()[chunk_index];
                    append_visibility_chunk_key(key, chunk, chunk_index);
                }
            }
        }
    }
    return key;
}
} // namespace sentwin::rhi::vulkan

#pragma once

#include "VulkanHiZPyramid.h"
#include "../../core/GpuPassDiagnostics.h"
#include "InstanceBufferUpdateCache.h"
#include "IndexedCommandPreparation.h"
#include "BatchSplitDiagnostics.h"
#include "VulkanTextureSystem.h"
#include "VulkanVisibilitySystem.h"
#include "../../VulkanCommon.h"
#include "../../VulkanOffscreenRenderTarget.h"
#include "../../scene/Frustum.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <filesystem>
#include <optional>
#include <memory>
#include <string>
#include <cstdint>
#include <unordered_map>
#include <vector>

struct PushConstantObject {
    glm::mat4 model;
    glm::mat4 normal_matrix;
    glm::vec4 base_color;
    glm::vec4 material_factors;
};

struct GpuInstanceData {
    glm::mat4 model;
    glm::mat4 normal_matrix;
    glm::vec4 base_color;
    glm::vec4 material_factors;
};

struct alignas(16) GpuOcclusionCandidate {
    glm::vec4 center_radius;
    glm::vec4 cone_apex_cutoff;
    glm::vec4 cone_axis_flags;
    glm::uvec4 draw_a;
    glm::uvec4 draw_b;
};

struct OcclusionPushConstants {
    glm::mat4 view_projection;
    glm::uvec4 ranges;
    glm::vec4 viewport;
    glm::vec4 camera_position;
};

namespace sentwin::rhi::vulkan {

inline VulkanMaterialTextureDemand model_texture_demand(const ModelInstanceMaterial& material) {
    VulkanMaterialTextureDemand result;
    result.emissive_factor={material.emissive,1};
    result.normal_scale=material.normal_scale;result.occlusion_strength=material.occlusion_strength;
    result.texture_refs={material.base_color_texture_ref,material.normal_texture_ref,material.metallic_texture_ref,
        material.roughness_texture_ref,material.occlusion_texture_ref,material.emissive_texture_ref};
    const std::array<ModelInstanceTextureUv,6> uv{material.base_color_uv,material.normal_uv,material.metallic_uv,
        material.roughness_uv,material.occlusion_uv,material.emissive_uv};
    for(size_t i=0;i<uv.size();++i){result.texcoord_sets[i]=uv[i].texcoord_set;result.uv_transforms[i]=uv[i].transform;}
    return result;
}

inline constexpr uint32_t kMaximumGpuInstances = 65536;
inline constexpr uint32_t kMaximumMeshletDrawCommands = 262144;

inline bool transform_reverses_winding(const glm::mat4& transform) {
    const float determinant = glm::determinant(glm::mat3(transform));
    // Degenerate/non-finite transforms cannot provide a reliable winding
    // orientation. Use the conservative no-cull pipeline for them as well.
    return !std::isfinite(determinant) || determinant <= 0.0f;
}

enum class VulkanModelDrawPath : uint8_t {
    Indexed,
    MeshletIndirect,
};

constexpr VulkanModelDrawPath select_model_draw_path(
    bool meshlets_available,
    bool meshlet_ranges_valid,
    bool indirect_buffer_valid,
    bool hi_z_requested,
    bool hi_z_result_valid) {
    return meshlets_available &&
        meshlet_ranges_valid &&
        indirect_buffer_valid &&
        (!hi_z_requested || hi_z_result_valid)
        ? VulkanModelDrawPath::MeshletIndirect
        : VulkanModelDrawPath::Indexed;
}

constexpr uint32_t indirect_batch_vulkan_draw_calls(
    uint32_t command_count,
    bool multi_draw_indirect_enabled) {
    if (command_count == 0) return 0;
    return multi_draw_indirect_enabled ? 1u : command_count;
}

constexpr uint64_t gpu_meshlet_candidate_count(
    uint32_t meshlet_count,
    uint32_t instance_count) {
    return instance_count == 0 ? 0 : meshlet_count;
}

constexpr uint32_t clamp_indirect_count(
    uint32_t gpu_count,
    uint32_t maximum_count) {
    return std::min(gpu_count, maximum_count);
}

enum class LargeModelDrawGuardReason : uint8_t {
    None,
    EstimatedDrawLimit,
    MeshletBatchInflation,
};

struct LargeModelDrawGuardDecision {
    bool fallback_to_chunk_indexed = false;
    LargeModelDrawGuardReason reason =
        LargeModelDrawGuardReason::None;
};

constexpr LargeModelDrawGuardDecision
evaluate_large_model_draw_guard(
    uint32_t estimated_draw_calls,
    uint32_t meshlet_indirect_batches,
    uint32_t indexed_chunk_batches) {
    if (estimated_draw_calls > 1000) {
        return {
            true,
            LargeModelDrawGuardReason::EstimatedDrawLimit,
        };
    }
    const uint32_t normal_meshlet_batch_limit =
        std::max<uint32_t>(
            128,
            indexed_chunk_batches > 0
                ? indexed_chunk_batches * 8
                : 128);
    if (meshlet_indirect_batches >
        normal_meshlet_batch_limit) {
        return {
            true,
            LargeModelDrawGuardReason::MeshletBatchInflation,
        };
    }
    return {};
}

// Uses the guard's existing candidate count, not another scan of all chunks.
// Late range failures still run the conservative preparation path.
constexpr bool needs_meshlet_cull_preparation(bool resources_available,
    size_t batch_count, uint32_t meshlet_batches, bool forced_indexed,
    bool diagnostic_keep_empty = false) {
    return resources_available && batch_count != 0 &&
        (diagnostic_keep_empty || (!forced_indexed && meshlet_batches != 0));
}

struct ChunkDrawItemKey {
    GameObjectId game_object_id;
    uintptr_t node_identity = 0;
    uintptr_t binding_identity = 0;
    size_t chunk = 0;
    size_t lod = 0;

    bool operator==(const ChunkDrawItemKey& other) const {
        // LOD is diagnostic state, not identity. One instance/node/chunk may
        // submit exactly one LOD through exactly one draw path per view.
        return game_object_id == other.game_object_id &&
            node_identity == other.node_identity &&
            binding_identity == other.binding_identity &&
            chunk == other.chunk;
    }
};

struct ChunkDrawItemKeyHash {
    size_t operator()(const ChunkDrawItemKey& key) const noexcept {
        size_t result = std::hash<GameObjectId>{}(key.game_object_id);
        const auto combine = [&result](size_t value) {
            result ^= value + 0x9e3779b97f4a7c15ull +
                (result << 6) + (result >> 2);
        };
        combine(std::hash<uintptr_t>{}(key.node_identity));
        combine(std::hash<uintptr_t>{}(key.binding_identity));
        combine(std::hash<size_t>{}(key.chunk));
        return result;
    }
};

enum class ChunkSubmissionPath : uint8_t {
    MeshletIndirect,
    ChunkIndexedIndirect,
    DirectFallback,
};

struct ChunkSubmissionRecord {
    size_t lod = 0;
    ChunkSubmissionPath path =
        ChunkSubmissionPath::DirectFallback;
};

class ChunkSubmissionRegistry {
public:
    bool reserve(
        const ChunkDrawItemKey& key,
        size_t lod,
        ChunkSubmissionPath path,
        ChunkSubmissionRecord* previous = nullptr) {
        const auto [found, inserted] = submitted_.emplace(
            key, ChunkSubmissionRecord{lod, path});
        if (!inserted && previous)
            *previous = found->second;
        return inserted;
    }

    const ChunkSubmissionRecord* find(
        const ChunkDrawItemKey& key) const {
        const auto found = submitted_.find(key);
        return found == submitted_.end()
            ? nullptr : &found->second;
    }

    size_t size() const { return submitted_.size(); }

private:
    std::unordered_map<
        ChunkDrawItemKey,
        ChunkSubmissionRecord,
        ChunkDrawItemKeyHash> submitted_;
};

struct ChunkIndexedBatchKey {
    uintptr_t pipeline = 0;
    uintptr_t texture_descriptor = 0;
    uint32_t vertex_page = 0;
    uint32_t index_page = 0;
    size_t lod = 0;
    std::string material_uuid;
    sentwin::assets::AlphaMode alpha_mode =
        sentwin::assets::AlphaMode::Opaque;

    bool operator==(const ChunkIndexedBatchKey&) const = default;
};

struct ChunkIndexedBatchKeyHash {
    size_t operator()(const ChunkIndexedBatchKey& key) const noexcept {
        size_t result = std::hash<uintptr_t>{}(key.pipeline);
        const auto combine = [&result](size_t value) {
            result ^= value + 0x9e3779b97f4a7c15ull +
                (result << 6) + (result >> 2);
        };
        combine(std::hash<uintptr_t>{}(key.texture_descriptor));
        combine(std::hash<uint32_t>{}(key.vertex_page));
        combine(std::hash<uint32_t>{}(key.index_page));
        combine(std::hash<size_t>{}(key.lod));
        combine(std::hash<std::string>{}(key.material_uuid));
        combine(std::hash<uint8_t>{}(
            static_cast<uint8_t>(key.alpha_mode)));
        return result;
    }
};

// First-level grouping key. Draws with the same geometry and material
// binding become one indirect command whose instanceCount can be greater
// than one. GameObject identity is intentionally not part of this key.
struct ChunkGeometryInstanceBatchKey {
    uintptr_t mesh = 0;
    size_t chunk = 0;
    size_t lod = 0;
    uintptr_t pipeline = 0;
    std::string material_uuid;
    std::array<std::string, 6> texture_uuids;
    sentwin::assets::AlphaMode alpha_mode =
        sentwin::assets::AlphaMode::Opaque;

    bool operator==(
        const ChunkGeometryInstanceBatchKey&) const = default;
};

struct ChunkGeometryInstanceBatchKeyHash {
    size_t operator()(
        const ChunkGeometryInstanceBatchKey& key) const noexcept {
        size_t result = std::hash<uintptr_t>{}(key.mesh);
        const auto combine = [&result](size_t value) {
            result ^= value + 0x9e3779b97f4a7c15ull +
                (result << 6) + (result >> 2);
        };
        combine(std::hash<size_t>{}(key.chunk));
        combine(std::hash<size_t>{}(key.lod));
        combine(std::hash<uintptr_t>{}(key.pipeline));
        combine(std::hash<std::string>{}(key.material_uuid));
        for (const std::string& texture_uuid : key.texture_uuids)
            combine(std::hash<std::string>{}(texture_uuid));
        combine(std::hash<uint8_t>{}(
            static_cast<uint8_t>(key.alpha_mode)));
        return result;
    }
};

struct VulkanModelDrawPassInput {
    VkCommandBuffer command_buffer = VK_NULL_HANDLE;
    uint32_t image_index = 0;
    const VisibleDrawList* visible_draws = nullptr;
    VulkanTextureSystem* texture_system = nullptr;
    VulkanVisibilitySystem* visibility_system = nullptr;
    VulkanHiZPyramid* hi_z = nullptr;
    std::optional<Frustum> render_frustum;
    glm::vec3 camera_position{0.0f};
    glm::mat4 view_projection{1.0f};
    VkExtent2D extent{0, 0};
    bool scene_view = true;
    bool hi_z_requested = false;
    bool hi_z_result_valid = false;
    bool occlusion_enabled = false;
    bool occlusion_resource_invalid = false;

    VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
    VkPipeline graphics_pipeline = VK_NULL_HANDLE;
    VkPipeline double_sided_pipeline = VK_NULL_HANDLE;
    VkPipeline blend_pipeline = VK_NULL_HANDLE;
    VkPipeline blend_double_sided_pipeline = VK_NULL_HANDLE;
    VkDescriptorSet camera_descriptor = VK_NULL_HANDLE;
    VkDescriptorSet fallback_texture_descriptor = VK_NULL_HANDLE;

    VkRenderPassBeginInfo load_render_pass_info{};
    VkViewport viewport{};
    VkRect2D scissor{};
    std::function<void(const ModelInstance*)> mark_first_frame;
    std::function<void(sentwin::core::diagnostics::GpuPass, bool, bool)> gpu_pass;
    bool diagnostic_disable_meshlet = false;
    bool diagnostic_keep_empty_cull = false;
    uint64_t material_publication_generation = 0;
    VkPipeline skinned_pipeline = VK_NULL_HANDLE;
    VkPipeline skinned_blend_pipeline = VK_NULL_HANDLE;
    VkPipeline mirrored_pipeline = VK_NULL_HANDLE;
    VkPipeline blend_mirrored_pipeline = VK_NULL_HANDLE;
};

struct VulkanModelDrawPassResult {
    bool gpu_work_recorded = false;
    uint32_t draw_calls = 0;
    uint32_t visible_chunks = 0;
    uint32_t indexed_fallback_draws = 0;
    uint64_t visible_meshlets = 0;
    uint64_t indirect_commands = 0;
    uint64_t indirect_count = 0;
    uint64_t indirect_batches = 0;
    uint64_t indexed_indirect_commands = 0;
    uint64_t indexed_indirect_batches = 0;
    uint32_t skinned_draw_calls = 0;
};

class VulkanModelDrawPass {
public:
    void init(
        VkPhysicalDevice physical_device,
        VkDevice device,
          size_t frame_count,
          VulkanHiZPyramid* scene_hiz,
          VulkanHiZPyramid* game_hiz,
          const std::filesystem::path& shader_root,
          bool multi_draw_indirect_enabled,
        bool draw_indirect_count_enabled,
        bool draw_indirect_count_uses_khr,uint32_t queue_family=UINT32_MAX);
    void cleanup();
    VkDescriptorSetLayout skin_palette_layout() const { return skin_palette_layout_; }
    void recreate_frame_resources(size_t frame_count);
    void update_hi_z_descriptors();
    bool reset_hi_z_confirmation(
        VkCommandBuffer command_buffer,
        uint32_t image_index,
        bool scene_view) const;
    bool occlusion_resources_valid(
        uint32_t image_index,
        bool scene_view) const;

    void begin_frame(uint32_t image_index = UINT32_MAX);
    void record_primitive_draw(
        std::string mesh_uuid,
        bool scene_view);
    void record_selection_highlight_draw();
    void finish_frame();
    uint64_t submitted_indexed_instances() const { return frame_statistics_.submitted_indexed_instances; }
    bool bind_compatibility_instance_buffer(
        VkCommandBuffer command_buffer,
        uint32_t image_index) const;
    VulkanModelDrawPassResult execute(
        const VulkanModelDrawPassInput& input);

private:
    struct DrawCallStatistics {
        uint64_t primitive_draws = 0;
        uint64_t legacy_model_draws = 0;
        uint64_t chunk_indexed_draws = 0;
        uint64_t meshlet_indirect_draws = 0;
        uint64_t fallback_draws = 0;
        uint64_t selection_highlight_draws = 0;
        uint64_t scene_view_draws = 0;
        uint64_t game_view_draws = 0;
        uint64_t draw_batches = 0;
        uint64_t instances = 0;
        uint64_t material_switches = 0;
        uint64_t pipeline_switches = 0;
        uint64_t visible_meshlets = 0;
        uint64_t indirect_commands = 0;
        uint64_t indirect_count = 0;
        uint64_t indirect_batches = 0;
        uint64_t indexed_indirect_commands = 0;
        uint64_t indexed_indirect_batches = 0;
        uint64_t submitted_indexed_instances = 0;
        uint64_t draw_batch_cache_hits = 0;
        uint64_t draw_batch_cache_misses = 0;
        double draw_batch_build_ms = 0.0;
        double static_batch_build_ms = 0.0;
        double dynamic_instance_update_ms = 0.0;
        double cpu_visibility_ms = 0.0;
        double gpu_cull_dispatch_ms = 0.0;
        double indirect_compact_ms = 0.0;
        double draw_submit_ms = 0.0;
        double depth_pyramid_build_ms = 0.0;
        double hi_z_total_cost_ms = 0.0;
        uint64_t hi_z_candidates = 0;
        uint64_t hi_z_visible = 0;
        uint64_t hi_z_occluded = 0;
        std::unordered_map<std::string, uint64_t>
            mesh_submissions;

        uint64_t primary_draws() const {
            return primitive_draws + legacy_model_draws +
                chunk_indexed_draws + meshlet_indirect_draws +
                selection_highlight_draws;
        }
    };
    struct ChunkInstanceBatch {
        std::shared_ptr<sentwin::rhi::vulkan::GpuMesh> mesh;
        size_t chunk = 0;
        size_t lod = 0;
        std::string material_uuid;
        sentwin::assets::AlphaMode alpha_mode =
            sentwin::assets::AlphaMode::Opaque;
        VkPipeline pipeline = VK_NULL_HANDLE;
        VkDescriptorSet texture_descriptor = VK_NULL_HANDLE;
        VkBuffer vertex_buffer = VK_NULL_HANDLE;
        VkBuffer index_buffer = VK_NULL_HANDLE;
        GpuPageId vertex_page;
        GpuPageId index_page;
        uint32_t meshlet_count = 0;
        GpuInstanceData instance_template{};
        std::vector<GpuInstanceData> instances;
        std::vector<uint64_t> instance_revisions;
        std::vector<ChunkDrawItemKey> draw_item_keys;
        uint32_t occlusion_first_command = 0;
        uint32_t occlusion_command_count = 0;
        uint32_t gpu_instance_first = 0;
        bool gpu_instances_written = false;
        bool force_indexed_fallback = false;
        size_t indexed_group = 0;
        // Allocated only when diagnostics is enabled at static build time.
        std::unique_ptr<std::array<std::string, 6>> diagnostic_textures;
    };
    struct IndexedFallbackBatch {
        VkPipeline pipeline = VK_NULL_HANDLE;
        VkDescriptorSet texture_descriptor = VK_NULL_HANDLE;
        VkBuffer vertex_buffer = VK_NULL_HANDLE, index_buffer = VK_NULL_HANDLE;
        GpuPageId vertex_page, index_page;
        size_t lod = 0;
        std::string material_uuid;
        sentwin::assets::AlphaMode alpha_mode = sentwin::assets::AlphaMode::Opaque;
        std::string mesh_uuid;
        uint32_t diagnostic_raster_variant = 0;
        bool guard_seen = false, guard_current_seen = false;
    };
    struct DrawBatchLayoutCache {
        uint64_t key = 0;
        uint64_t model_transform_generation = 0;
        std::vector<size_t> draw_to_batch;
        std::vector<size_t> draw_to_instance;
        std::vector<ChunkInstanceBatch> batches;
        std::vector<IndexedFallbackBatch> indexed_groups;
        std::vector<VkDescriptorSet> material_descriptors;
        IndexedCommandPreparation indexed_commands;
        BatchSplitSnapshot geometry_splits, indexed_splits;
        bool geometry_splits_valid = false, indexed_splits_valid = false;
        uint64_t last_split_trace_frame = 0;
        bool valid = false;
    };
    struct GpuCullReadbackBatch {
        uint32_t count_offset = 0;
        uint32_t candidate_count = 0;
    };
    void record_draw(
        bool scene_view,
        const std::string& mesh_uuid,
        bool legacy,
        bool chunk_indexed,
        bool meshlet_indirect,
        bool fallback,
        uint32_t draw_count = 1);
    static void accumulate(
        DrawCallStatistics& destination,
        const DrawCallStatistics& source);
    uint32_t submit_indirect_batch(
        VkCommandBuffer command_buffer,
        VkBuffer indirect_buffer,
        VkDeviceSize indirect_offset,
        uint32_t command_count,
        VkBuffer count_buffer = VK_NULL_HANDLE,
        VkDeviceSize count_offset = 0);
    void create_frame_resources(size_t frame_count);
    void create_instance_buffers(size_t frame_count);
    void create_indirect_buffers(size_t frame_count);
    void create_occlusion_resources(size_t frame_count);
    void cleanup_instance_buffers();
    void cleanup_indirect_buffers();
    void cleanup_occlusion_resources();

    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    std::filesystem::path shader_root_;
    VulkanHiZPyramid* scene_hiz_ = nullptr;
    VulkanHiZPyramid* game_hiz_ = nullptr;
    bool multi_draw_indirect_enabled_ = false;
    bool draw_indirect_count_enabled_ = false;
    bool draw_indirect_count_uses_khr_ = false;
    PFN_vkCmdDrawIndexedIndirectCountKHR
        draw_indexed_indirect_count_khr_ = nullptr;
    bool meshlet_compute_supported_ = false;

    std::vector<VkBuffer> instance_buffers_;
    std::vector<VkDeviceMemory> instance_buffer_memories_;
    std::vector<void*> instance_buffers_mapped_;
    VkDescriptorSetLayout skin_palette_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool skin_palette_pool_ = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> skin_palette_sets_;
    bool skin_budget_reported_ = false;
    InstanceBufferUpdateCache instance_updates_;
    MappedIndirectCommandUpdates indirect_updates_;
    std::vector<VkBuffer> indirect_buffers_;
    std::vector<VkDeviceMemory> indirect_buffer_memories_;
    std::vector<void*> indirect_buffers_mapped_;
    std::vector<VkBuffer> occlusion_candidate_buffers_;
    std::vector<VkDeviceMemory> occlusion_candidate_memories_;
    std::vector<void*> occlusion_candidate_mapped_;
    std::vector<VkBuffer> occlusion_visibility_buffers_;
    std::vector<VkDeviceMemory> occlusion_visibility_memories_;
    std::vector<VkBuffer> occlusion_count_buffers_;
    std::vector<VkDeviceMemory> occlusion_count_memories_;
    std::vector<void*> occlusion_count_mapped_;
    std::vector<VkBuffer> occlusion_mask_buffers_;
    std::vector<VkDeviceMemory> occlusion_mask_memories_;
    std::vector<std::vector<GpuCullReadbackBatch>>
        scene_cull_readback_batches_;
    std::vector<std::vector<GpuCullReadbackBatch>>
        game_cull_readback_batches_;
    VkDescriptorSetLayout occlusion_descriptor_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool occlusion_descriptor_pool_ = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> scene_occlusion_descriptor_sets_;
    std::vector<VkDescriptorSet> game_occlusion_descriptor_sets_;
    VkPipelineLayout occlusion_pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline occlusion_pipeline_ = VK_NULL_HANDLE;
    VkQueryPool cull_timestamp_query_pool_ = VK_NULL_HANDLE;
    float timestamp_period_nanoseconds_ = 1.0f;
    unsigned timestamp_bits_=0;
    std::vector<bool> scene_cull_timestamp_pending_;
    std::vector<bool> game_cull_timestamp_pending_;
    std::vector<bool> scene_previous_hi_z_enabled_;
    std::vector<bool> game_previous_hi_z_enabled_;

    uint32_t instance_write_cursor_ = 0;
    uint32_t indirect_write_cursor_ = 0;
    uint32_t occlusion_candidate_cursor_ = 0;
    mutable bool missing_instance_binding_logged_ = false;
    DrawCallStatistics frame_statistics_;
    DrawCallStatistics window_statistics_;
    uint32_t statistics_frame_count_ = 0;
    uint64_t frame_serial_ = 0;
    uint64_t last_draw_guard_warning_frame_ = 0;
    DrawBatchLayoutCache scene_draw_batch_cache_;
    DrawBatchLayoutCache game_draw_batch_cache_;
};

} // namespace sentwin::rhi::vulkan

#pragma once

#include "ChunkResidencyManager.h"
#include "GpuMesh.h"
#include "GpuMeshCache.h"
#include "GpuUploadQueue.h"
#include "HiZOcclusionController.h"
#include "MeshletVisibility.h"
#include "../../scene/ChunkDemandSet.h"
#include "../../scene/ChunkPriorityCalculator.h"
#include "../../scene/LodResidencyController.h"
#include "../../scene/SceneRenderData.h"
#include "../../scene/ModelInstance.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace sentwin::rhi::vulkan {

enum class VisibilityViewKind : uint8_t {
    Scene,
    Game,
};

struct VisibilityView {
    bool enabled = true;
    glm::mat4 view_projection{1.0f};
    glm::vec3 camera_position{0.0f};
    glm::vec3 camera_velocity{0.0f};
    uint32_t viewport_width = 1;
    uint32_t viewport_height = 1;
};

struct VisibilityMeshDemand {
    std::shared_ptr<GpuMesh> mesh;
    ChunkDemandSource source = ChunkDemandSource::SceneInstance;
    bool active = true;
    bool initial_coverage_required = false;
};

struct VulkanVisibilityFrameInput {
    const SceneRenderData* scene = nullptr;
    VisibilityView scene_view;
    VisibilityView game_view;
    GameObjectId selected_game_object;
    std::vector<VisibilityMeshDemand> external_demands;
    uint64_t warm_cache_meshes = 0;
    uint64_t runtime_detached_models = 0;
    uint64_t frame = 0;
};

struct VulkanVisibilityViewInput {
    VisibilityViewKind view = VisibilityViewKind::Scene;
    VisibilityView camera;
    bool hi_z_requested = false;
    bool depth_history_valid = false;
    uint64_t scene_generation = 0;
};

struct VisibleChunkDraw {
    GameObjectId game_object_id;
    RenderProxySelectionId selection_id;
    const ModelInstance* instance = nullptr;
    uint32_t node_index = kInvalidRenderProxyNodeIndex;
    glm::mat4 transform{1.0f};
    std::shared_ptr<GpuMesh> gpu_mesh;
    size_t chunk = 0;
    size_t lod = 0;
    Aabb world_bounds;
    bool selected = false;
    std::shared_ptr<const ModelRenderMaterialOverrides> embedded_materials;
};

struct VisibleLegacyModelDraw {
    GameObjectId game_object_id;
    RenderProxySelectionId selection_id;
    const ModelInstance* instance = nullptr;
    uint32_t node_index = kInvalidRenderProxyNodeIndex;
    glm::mat4 transform{1.0f};
    std::shared_ptr<GpuMesh> gpu_mesh;
    bool selected = false;
    std::shared_ptr<const ModelRenderMaterialOverrides> embedded_materials;
    std::shared_ptr<const std::vector<glm::mat4>> skin_palette;
};

struct VisibleDrawList {
    std::vector<SceneMeshRenderData> mesh_renderers;
    std::vector<VisibleChunkDraw> chunk_models;
    std::vector<VisibleLegacyModelDraw> legacy_models;
    HiZOcclusionDecision hi_z;
    bool model_loading = false;
    uint64_t content_signature = 0;
    uint64_t cache_key_hash = 0;
    uint64_t draw_layout_signature = 0;
    uint64_t model_transform_generation = 0;
    bool visibility_cache_hit = false;
};

struct VulkanVisibilityStatistics {
    ChunkDemandSetStatistics demand;
    ChunkBudgetStatistics residency;
    std::vector<LodLevelStatistics> lods;
    uint64_t meshlet_candidates = 0;
    uint64_t meshlet_visible = 0;
    uint64_t meshlet_culled = 0;
    uint64_t meshlet_occluded = 0;
    uint64_t meshlet_fallback = 0;
    uint64_t meshlet_submitted = 0;
    uint64_t visibility_history_entries = 0;
    uint64_t request_history_entries = 0;
    uint64_t runtime_detached_models = 0;
    uint64_t visibility_cache_hits = 0;
    uint64_t visibility_cache_misses = 0;
    uint64_t chunk_demand_cache_hits = 0;
    uint64_t chunk_demand_cache_misses = 0;
    double visibility_build_ms = 0.0;
};

class VulkanVisibilitySystem {
public:
    bool init(
        VkPhysicalDevice physical_device,
        VkDevice device,
        GpuUploadQueue& upload_queue);
    void shutdown();
    // CPU integration tests use the existing upload queue/page-pool test backend.
    void init_for_testing(GpuUploadQueue& upload_queue);

    ChunkResidencyManager& chunk_residency_manager() {
        return chunk_residency_manager_;
    }
    const ChunkResidencyManager& chunk_residency_manager() const {
        return chunk_residency_manager_;
    }

    void update(const VulkanVisibilityFrameInput& input);
    void register_preload(std::shared_ptr<GpuMesh> mesh, uint64_t scene_scope = 0);
    void unregister_preload(const std::string& mesh_uuid);
    const VisibleDrawList& build_visible_draw_list(
        const SceneRenderData& scene,
        const VulkanVisibilityViewInput& input);
    void end_view(VisibilityViewKind view, bool depth_written);
    void report_hi_z_performance(
        VisibilityViewKind view,
        uint64_t candidates,
        uint64_t visible,
        double total_cost_milliseconds);
    void invalidate_depth_history();
    void reset();

    MeshletVisibilityResult evaluate_meshlet(
        const GpuMeshChunk::Meshlet& meshlet,
        const glm::mat4& model,
        const glm::vec3& camera_position,
        const Frustum* frustum,
        bool double_sided) const;
    bool validate_meshlet_ranges(
        const GpuMesh& mesh,
        size_t chunk,
        size_t lod,
        std::string* error = nullptr) const;

    void begin_render_frame();
    void record_meshlet_candidates(uint64_t count);
    void record_meshlet_visible(uint64_t count);
    void record_meshlet_culled(uint64_t count);
    void record_meshlet_occluded(uint64_t count);
    void record_meshlet_fallback(uint64_t count = 1);
    void record_meshlet_submitted(uint64_t count);
    void finish_render_frame(
        bool automatic_lod,
        bool meshlet_culling,
        bool hi_z);

    const VulkanVisibilityStatistics& statistics() const {
        return statistics_;
    }
    float camera_speed(VisibilityViewKind view) const;

private:
    struct Candidate;
    struct VisibilityCacheEntry;
    struct DemandCacheEntry;

    static ChunkDemandMeshKey demand_key(
        const std::shared_ptr<GpuMesh>& mesh);
    HiZOcclusionController& controller(VisibilityViewKind view);

    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    GpuUploadQueue* upload_queue_ = nullptr;
    uint64_t frame_ = 0;

    ChunkResidencyManager chunk_residency_manager_;
    ChunkPriorityCalculator chunk_priority_calculator_;
    ChunkDemandSet chunk_demand_set_;
    LodResidencyController lod_residency_controller_;
    HiZOcclusionController scene_hi_z_controller_;
    HiZOcclusionController game_hi_z_controller_;
    std::unordered_map<std::string, uint64_t>
        chunk_last_visible_frames_;
    std::unordered_map<std::string, uint64_t>
        chunk_load_requested_frames_;
    struct PreloadRequest {
        std::shared_ptr<GpuMesh> mesh;
        uint64_t scene_scope = 0;
    };
    std::unordered_map<std::string, PreloadRequest>
        preload_requests_;
    float scene_camera_speed_ = 0.0f;
    float game_camera_speed_ = 0.0f;
    glm::vec3 previous_scene_camera_position_{0.0f};
    glm::vec3 previous_game_camera_position_{0.0f};
    bool camera_history_valid_ = false;
    GameObjectId selected_game_object_;
    VulkanVisibilityStatistics statistics_;
    VulkanVisibilityStatistics accumulated_statistics_;
    uint32_t statistics_frame_count_ = 0;
    std::shared_ptr<VisibilityCacheEntry> scene_visibility_cache_;
    std::shared_ptr<VisibilityCacheEntry> game_visibility_cache_;
    std::shared_ptr<DemandCacheEntry> demand_cache_;
    uint64_t visibility_cache_hits_ = 0;
    uint64_t visibility_cache_misses_ = 0;
    // Scene, camera, viewport, transform, residency, LOD, material, Hi-Z.
    std::array<uint64_t, 8> visibility_miss_reasons_{};
    uint64_t chunk_demand_cache_hits_ = 0;
    uint64_t chunk_demand_cache_misses_ = 0;
    double visibility_build_ms_ = 0.0;
};

} // namespace sentwin::rhi::vulkan

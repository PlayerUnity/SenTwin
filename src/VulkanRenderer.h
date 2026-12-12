#pragma once
#include "core/ResourceCommitBudget.h"
#include <functional>
#include "rhi/vulkan/VulkanViewTargets.h"

#include "VulkanCommon.h"
#include "core/GpuPassDiagnostics.h"
#include "rhi/vulkan/GpuTimestampRecorder.h"
#include "VulkanContext.h"
#include "VulkanOffscreenRenderTarget.h"
#include "VulkanSwapchain.h"
#include "editor/EditorCamera.h"
#include "rhi/vulkan/VulkanSelectionOutline.h"
#ifndef SENTWIN_STANDALONE_RENDERER
#include "editor/ImGuiLayer.h"
#include "../tests/editor/ResourceMaintenanceAcceptance.h"
#endif
#include "editor/EditorTaskViewModel.h"
#include "runtime/RuntimeResourcePaths.h"
#ifndef SENTWIN_STANDALONE_RENDERER
#include "editor/preview/TexturePreviewGpuBridge.h"
#include "rhi/vulkan/preview/VulkanAssetPreviewRenderer.h"
#endif
#include "rhi/vulkan/GpuUploadQueue.h"
#include "rhi/vulkan/GpuMeshCache.h"
#include "rhi/vulkan/VulkanModelBindings.h"
#include "rhi/vulkan/ChunkGpuUploadScheduler.h"
#include "rhi/vulkan/VulkanBufferPagePool.h"
#include "rhi/vulkan/VulkanTextureSystem.h"
#include "rhi/vulkan/VulkanVisibilitySystem.h"
#include "rhi/vulkan/VulkanModelDrawPass.h"
#include "rhi/vulkan/ResizeDebounce.h"
#include "assets/artifact/ModelArtifact.h"
#include "assets/AssetLoadJob.h"
#include "assets/AsyncRequestIdentity.h"
#include "rhi/vulkan/VulkanHiZPyramid.h"
#include "rhi/vulkan/VulkanDirectionalShadowSystem.h"
#include "rhi/vulkan/VulkanLocalShadowResources.h"
#include "rhi/vulkan/VulkanSpotShadowSystem.h"
#include "rhi/vulkan/VulkanPointShadowSystem.h"
#include "rhi/vulkan/VulkanLocalLightSystem.h"
#include "rhi/vulkan/VulkanSceneLightingBindings.h"
#include "rhi/vulkan/VulkanEnvironmentSystem.h"
#include "rhi/vulkan/ui/RuntimeUIRenderPass.h"
#include "runtime/ui/RuntimeFont.h"
#include "runtime/ui/UIRuntimeLayoutSystem.h"
#include "runtime/ui/UIVisibilityDiagnostics.h"
#include "scene/Scene.h"
#include "scene/DirectionalShadowViewBuilder.h"
#include "scene/DirectionalShadowMaterial.h"
#include "scene/ModelRuntimeResourceReferences.h"
#include "core/EditorRuntimeContext.h"
#include "core/ProjectContext.h"
#include "editor/EditorProjectLifecycle.h"

#include <glm/glm.hpp>
#include <array>
#include <chrono>
#include <filesystem>
#include <memory>
#include <list>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct UniformBufferObject {
    glm::mat4 view;
    glm::mat4 projection;
    glm::vec4 light_direction;
    glm::vec4 light_color;
    sentwin::scene::DirectionalShadowUniform directional_shadow;
    // xyz: world position (perspective), or direction toward camera (w=1).
    glm::vec4 camera_position;
};
static_assert(sizeof(UniformBufferObject)==288);
static_assert(offsetof(UniformBufferObject,camera_position)==272);
namespace sentwin::tests { class ResourceMaintenanceAcceptance; struct MainViewValidationAccess; }
namespace sentwin::rhi::vulkan { struct MainViewPassOptions; }

// Frame orchestration boundary.
//
// Keep this class limited to frame lifetime, render targets, graphics
// pipeline/pass scheduling, command-buffer submission and presentation.
// Texture residency belongs to VulkanTextureSystem, visibility/LOD/Chunk/Hi-Z
// policy belongs to VulkanVisibilitySystem, and model draw resources and
// submission belong to VulkanModelDrawPass. New feature state must be added to
// the owning subsystem instead of being stored directly in VulkanRenderer.
class VulkanRenderer {
    friend class sentwin::tests::ResourceMaintenanceAcceptance;
    friend struct sentwin::tests::MainViewValidationAccess;
public:
#ifdef SENTWIN_STANDALONE_RENDERER
    struct PlayerResourceObservation {
        uint64_t asset_jobs=0, model_plans=0, queue_uploads=0, cleanup_chunks=0;
        uint64_t cpu_payload_bytes=0, mesh_estimated_bytes=0, retired_mesh_estimated_bytes=0;
        uint64_t texture_payload_bytes=0, buffer_page_bytes=0, staging_bytes=0;
        uint64_t texture_entries=0, texture_references=0, retired_textures=0, mesh_entries=0, mesh_uploads=0;
        uint64_t instance_owners=0, pending_owners=0, in_flight_owners=0, warm_mesh_owners=0, warm_texture_owners=0;
        bool accounting_valid=true;
    };
    // Read-only owner gauges for explicit acceptance diagnostics. These are
    // separate payload/allocation domains, not a total VRAM/RSS estimate.
    PlayerResourceObservation player_resource_observation() const;
    explicit VulkanRenderer(Scene& scene) : scene_(scene) {}
    void set_player_scene_frame_boundary(std::function<void()> pump) { player_scene_frame_boundary_ = std::move(pump); }
    void set_player_frame_presented(std::function<void(std::uint64_t)> notify) { player_frame_presented_ = std::move(notify); }
    void retire_player_scene_publication();
    auto player_gpu_cache_statistics() const { return gpu_mesh_cache_.statistics(); }
    auto player_texture_statistics() const { return texture_system_.statistics(); }
    const std::string& player_environment_uuid() const { return environment_system_.active_uuid(); }
    void init_player(GLFWwindow*, VulkanContext*, VulkanSwapchain*,
        const sentwin::runtime::RuntimeResourcePaths&, const sentwin::core::ProjectContext&);
#else
    VulkanRenderer() : scene_(owned_scene_) {}
    void init(
        GLFWwindow* window,
        VulkanContext* context,
        VulkanSwapchain* swapchain,
        const sentwin::core::EditorRuntimeContext& editor_context,
        const sentwin::core::ProjectContext& project_context,
        sentwin::editor::EditorProjectLifecycle* project_lifecycle = nullptr);
#endif
    void cleanup();
    void begin_project_close();
    void wait_for_project_close();
    void prepare_shutdown_ui() { shutdown_ui_requested_ = true; }
    void draw_frame(bool& framebuffer_resized);
    VkExtent2D game_output_extent() const { return game_targets_.extent(); }
    // Zero unless a camera image of the current Scene and output generation
    // was actually sampled by a successful Player present. Clear-only is not a camera image.
    std::uint64_t last_presented_scene_scope() const noexcept {
        const auto& stamp = player_presented_camera_;
        return stamp.scene_scope == scene_.runtime_scene_scope() &&
            stamp.camera_generation == scene_.camera_generation() &&
            stamp.display_generation == game_targets_.generation() &&
            stamp.swapchain_generation == gpu_swapchain_generation_ ? stamp.scene_scope : 0;
    }
    bool game_output_ready() const { return game_targets_.ready(); }
    // Read-only development diagnostics: view 0 = Scene, 1 = Game/Player.
    const sentwin::scene::LocalLightStatistics& local_light_statistics(std::size_t view) const {
        return local_light_system_.statistics(view);
    }
    const sentwin::rhi::vulkan::PointShadowGenerationStatistics& point_shadow_statistics() const {
        return point_shadow_system_.statistics();
    }
    void recreate_swapchain();
    void register_mesh_preload(
        std::shared_ptr<sentwin::rhi::vulkan::GpuMesh> mesh);
    void unregister_mesh_preload(const std::string& mesh_uuid);
    // Frame-local authoring/runtime visual input; no Scene or GPU pointer is retained.
    void submit_runtime_ui_solid_rect(
        sentwin::runtime::ui::UiSolidRectVisual visual);

private:
    const SceneRenderData& render_scene_data() {
        return model_bindings_.resolve(scene_.extract_render_data(),gpu_mesh_cache_);
    }
    struct PendingModelUpload;
    void create_command_pool();
    void create_command_buffers();
    void create_sync_objects();
    void create_render_finished_semaphores();
    void cleanup_render_finished_semaphores();
    void create_descriptor_set_layout();
    void log_residency_statistics();
    void log_model_instance_deletion_lifecycle(
        bool before,
        Scene::ModelInstanceDeletionContext& context,
        double elapsed_milliseconds);
    void create_graphics_pipeline();
    void cleanup_graphics_pipeline();
    VkShaderModule create_shader_module(const std::vector<char>& code);
    void create_uniform_buffers();
    void cleanup_uniform_buffers();
    void create_descriptor_pool();
    void cleanup_descriptor_pool();
    void create_descriptor_sets();
    void resize_offscreen_render_target_if_needed();
    void resize_game_render_target_if_needed();
    bool resize_view_targets(sentwin::rhi::vulkan::RenderView, VkExtent2D, bool swapchain_drained);
    void wait_for_view_texture_users();
    const sentwin::rhi::vulkan::ShadowMapResources& shadow_fallback() const;
    void write_directional_shadow_descriptor(VkDescriptorSet,
        const sentwin::rhi::vulkan::ShadowMapResources&);
    struct DirectionalLighting {
        glm::vec3 direction{0.0f, -1.0f, 0.0f};
        glm::vec3 color{0.0f};
        sentwin::scene::DirectionalShadowView shadow_view;
    };
    DirectionalLighting prepare_directional_lighting(const SceneRenderData&, bool scene_lit, bool game_required);
    void publish_scene_lighting_view(const sentwin::rhi::vulkan::SceneLightingViewBinding&,
        const SceneRenderData&, const DirectionalLighting&, const sentwin::scene::DirectionalShadowUniform&,
        const sentwin::rhi::vulkan::ShadowMapResources& directional_map, bool neutral_scene_preview);
    void create_camera_uniform_buffers(
        std::vector<VkBuffer>& buffers,
        std::vector<VkDeviceMemory>& memories,
        std::vector<void*>& mapped);
    void cleanup_camera_uniform_buffers(
        std::vector<VkBuffer>& buffers,
        std::vector<VkDeviceMemory>& memories,
        std::vector<void*>& mapped);
    void create_camera_descriptor_sets(
        std::vector<VkDescriptorSet>& descriptor_sets,
        const std::vector<VkBuffer>& buffers, sentwin::rhi::vulkan::RenderView view);
    void free_command_buffers();
    struct PlayerCameraPresentation {
        std::uint64_t scene_scope = 0, camera_generation = 0;
        std::uint64_t display_generation = 0, swapchain_generation = 0;
    };
    PlayerCameraPresentation record_command_buffer(VkCommandBuffer command_buffer, uint32_t image_index);
    void record_scene_lighting(VkCommandBuffer, const SceneRenderData&,
        const std::array<sentwin::rhi::vulkan::SceneLightingViewBinding, 2>&,
        bool scene_required, bool game_required);
    bool record_directional_shadow_pass(VkCommandBuffer, const SceneRenderData&,
        const sentwin::scene::DirectionalShadowView&, sentwin::rhi::vulkan::ShadowGeometrySnapshot&);
    sentwin::rhi::vulkan::RecordedViewDisplay record_scene_view_pass(VkCommandBuffer, const SceneRenderData&,
        const sentwin::rhi::vulkan::SceneLightingViewBinding&);
    sentwin::rhi::vulkan::RecordedViewDisplay record_game_view_pass(VkCommandBuffer, const SceneRenderData&,
        const sentwin::rhi::vulkan::SceneLightingViewBinding&);
    void record_runtime_ui_pass(VkCommandBuffer command_buffer, sentwin::rhi::vulkan::RenderView view,
        const VulkanOffscreenRenderTarget& target,
        const sentwin::rhi::vulkan::RuntimeUIWorldView* world_view = nullptr);
    void initialize_world_ui_passes();
    void report_runtime_ui_diagnostics(sentwin::runtime::ui::UiRenderStage stage,
        std::size_t images = 0, std::size_t glyphs = 0, std::size_t draws = 0);
    void record_view_render_statistics(
        bool scene_required,
        bool game_required);
    sentwin::rhi::vulkan::RecordedViewDisplay record_main_view(
        VkCommandBuffer command_buffer,
        const SceneRenderData&,
        const sentwin::rhi::vulkan::SceneLightingViewBinding&,
        const sentwin::rhi::vulkan::MainViewPassOptions&, float grid_size = 1.0f);
    void record_main_view_background(VkCommandBuffer, uint32_t image_index,
        bool scene_view, VkDescriptorSet, std::span<const SceneMeshRenderData>);
    void record_swapchain_imgui_pass(VkCommandBuffer command_buffer, uint32_t image_index,
        const sentwin::rhi::vulkan::RecordedViewDisplay& scene,
        const sentwin::rhi::vulkan::RecordedViewDisplay& game);
    bool instantiate_project_model(const std::filesystem::path& source_path);
    bool instantiate_artifact_model(
        const AssetHandle& model_ref,
        const Transform& transform,
        const std::string& instance_name,
        bool active = true,
        GameObjectId game_object_id = {},
        GameObjectId parent_id = {},
        bool transform_is_local = false,
        uint64_t runtime_generation = 0,
        bool embedded = false);
    bool commit_artifact_model(
        const AssetHandle& model_ref,
        const Transform& transform,
        const std::string& instance_name,
        bool active,
        GameObjectId game_object_id,
        GameObjectId parent_id,
        bool transform_is_local,
        uint64_t runtime_generation,
        std::shared_ptr<const sentwin::assets::ModelAssetLoadResult> loaded_result,
        std::chrono::steady_clock::time_point asset_load_queued_at = {},
        bool embedded = false);
    void queue_embedded_model_loads();
    bool prepare_model_mesh(PendingModelUpload& pending);
    void process_asset_load_jobs();
    void process_model_uploads();
    void ensure_primitive_gpu_resources();
    void update_chunk_streaming();
    void sync_runtime_resource_references();
    size_t detach_model_runtime_resources(
        Scene::ModelInstanceDeletionContext& context);
    void process_runtime_resource_cleanup();
    void update_model_delete_performance(float delta_time);
    void retain_renderer_in_flight_references(uint32_t frame_slot);
    std::vector<ModelRuntimeResourceKey> model_runtime_resources(
        const ModelRenderProxy& proxy) const;
    std::vector<ModelRuntimeResourceKey> pending_runtime_resources(
        const PendingModelUpload& pending) const;
    void update_model_initial_coverage();
    void mark_model_first_frame(const ModelInstance* instance);
    void finish_performance_baselines(float delta_time);
    void publish_editor_background_tasks(float delta_time);
    double profiler_model_preparation_ms_=0,profiler_model_preparation_budget_ms_=-1;
    sentwin::core::ResourceCommitBudget resource_commit_budget_;
    std::function<void()> player_scene_frame_boundary_;
    std::function<void(std::uint64_t)> player_frame_presented_;
    PlayerCameraPresentation player_presented_camera_;
    uint64_t profiler_model_preparation_overruns_=0;

    struct PendingModelUpload {
        // Logical membership is the complete immutable CPU load plan.
        uint64_t reference_version = next_model_resource_binding_version();
        std::shared_ptr<const sentwin::assets::ModelAssetLoadResult> loaded_result;
        size_t next_mesh = 0;
        size_t next_texture = 0;
        bool preparation_complete = false;
        double preparation_ms = 0;
        uint64_t preparation_frames = 0, preparation_overruns = 0;
        ModelInstanceCreateInfo create_info;
        std::unordered_map<std::string,std::shared_ptr<sentwin::rhi::vulkan::GpuMesh>> gpu_meshes;
        std::string display_name;
        std::string source_label;
        AssetHandle model_ref;
        uint64_t upload_bytes = 0;
        uint64_t retained_cpu_payload_bytes = 0;
        std::chrono::steady_clock::time_point cpu_ready_at{};
        uint32_t chunk_count = 0;
        uint32_t lod_count = 0;
        uint32_t meshlet_count = 0;
        uint32_t node_count = 0;
        uint32_t mesh_count = 0;
        uint32_t material_count = 0;
        uint32_t artifact_file_count = 0;
        uint64_t vertex_count = 0;
        uint64_t index_count = 0;
        uint64_t triangle_count = 0;
        double cpu_load_milliseconds = 0.0;
        sentwin::assets::ArtifactLoadStatistics cpu_statistics;
        sentwin::rhi::vulkan::GpuUploadStatistics gpu_statistics_begin;
        std::string artifact_path;
        bool cache_hit = false;
        std::chrono::steady_clock::time_point started_at;
        std::chrono::steady_clock::time_point asset_load_queued_at;
        std::chrono::steady_clock::time_point queued_at;
        bool restore = false;
        bool cancelled = false;
        std::string error;
        bool embedded = false;
        std::string model_generation;
        std::map<std::string, std::vector<std::string>> embedded_slots;
        uint64_t runtime_generation = 0;
        std::string project_uuid;
        uint64_t scene_generation = 0;
        uint64_t registry_generation = 0;
        sentwin::assets::AsyncRequestIdentity request_identity;
    };

    struct PendingAssetLoad {
        std::unique_ptr<sentwin::assets::AssetLoadJob> job;
        std::optional<sentwin::assets::ModelAssetLoadRequest> deferred_request;
        AssetHandle model_ref;
        Transform transform;
        std::string instance_name;
        bool active = true;
        GameObjectId game_object_id;
        GameObjectId parent_id;
        bool transform_is_local = false;
        bool embedded = false;
        uint64_t registry_generation = 0;
        uint64_t runtime_generation = 0;
        std::string project_uuid;
        uint64_t scene_generation = 0;
        sentwin::assets::AsyncRequestIdentity request_identity;
        std::chrono::steady_clock::time_point queued_at;
    };
    std::set<std::uint64_t> failed_embedded_model_requests_;
    std::map<std::string, std::string> detached_embedded_model_generations_;

    struct PendingFirstFrame {
        ModelInstance* instance = nullptr;
        GameObjectId owner;
        std::uint64_t binding_version = 0;
        std::string source_label;
        std::string model_uuid;
        std::string artifact_path;
        bool cache_hit = false;
        sentwin::rhi::vulkan::GpuUploadStatistics gpu_statistics_begin;
        std::chrono::steady_clock::time_point started_at;
        std::chrono::steady_clock::time_point asset_load_queued_at;
        std::chrono::steady_clock::time_point upload_started_at;
        std::chrono::steady_clock::time_point gpu_ready_at;
        sentwin::assets::ArtifactLoadStatistics cpu_statistics;
        uint64_t upload_bytes = 0;
        uint32_t total_chunks = 0;
        uint32_t total_lods = 0;
        uint32_t total_meshlets = 0;
        uint32_t total_nodes = 0;
        uint32_t total_meshes = 0;
        uint32_t total_materials = 0;
        uint32_t artifact_file_count = 0;
        uint64_t total_vertices = 0;
        uint64_t total_indices = 0;
        uint64_t total_triangles = 0;
        bool first_frame_recorded = false;
        bool first_frame_seen = false;
        std::chrono::steady_clock::time_point first_frame_at;
        bool outline_reported = false;
        bool full_lod_ready_seen = false;
        std::chrono::steady_clock::time_point full_lod_ready_at;
        double stable_sample_seconds = 0.0;
        uint64_t stable_sample_frames = 0;
        uint64_t stable_sample_draw_calls = 0;
        uint64_t stable_scene_sample_frames = 0;
        uint64_t stable_scene_draw_calls = 0;
        uint64_t stable_visible_chunks = 0;
    };

    struct HiZBenchmarkAccumulator {
        double seconds = 0.0;
        uint64_t frames = 0;
        uint64_t draw_calls = 0;
    };

    struct HiZBenchmarkResult {
        double fps = 0.0;
        double frame_milliseconds = 0.0;
        double draw_calls = 0.0;
    };

    struct PendingChunkCleanup {
        std::weak_ptr<sentwin::rhi::vulkan::GpuMesh> mesh;
        std::string mesh_uuid;
        uint32_t chunk_index = 0;
        uint64_t release_after_epoch = 0;
    };

    struct RuntimeResourceCleanupStatistics {
        uint64_t inspected_chunks_last_frame = 0;
        uint64_t pending_chunks = 0;
        uint64_t chunk_ranges_released = 0;
        uint64_t vulkan_resources_released = 0;
        uint64_t bytes_released = 0;
        uint64_t cpu_resources_released = 0;
    };
    struct ModelDeletePerformanceSession {
        std::string model_uuid;
        uint64_t cleanup_queued_bytes = 0;
        uint64_t gpu_released_bytes = 0;
        uint64_t chunk_candidate_after_delete = 0;
        double during_seconds = 0.0;
        double during_max_milliseconds = 0.0;
        uint64_t during_frames = 0;
        double after_seconds = 0.0;
        double after_max_milliseconds = 0.0;
        uint64_t after_frames = 0;
        bool cleaning = true;
        bool active = false;
    };

private:
    VulkanContext* context_ = nullptr;
    VulkanSwapchain* swapchain_ = nullptr;
    GLFWwindow* window_ = nullptr;
    bool shutting_down_ = false;
    bool project_closing_ = false;
    bool shutdown_ui_requested_ = false;

    VkCommandPool command_pool_ = VK_NULL_HANDLE;
    bool view_readback_for_validation_ = false; // Set only by the GPU test before initialization.
    std::vector<VkCommandBuffer> command_buffers_;
    std::unique_ptr<sentwin::rhi::vulkan::GpuUploadQueue> gpu_upload_queue_;
    sentwin::rhi::vulkan::VulkanBufferPagePool gpu_buffer_page_pool_;
    std::unique_ptr<sentwin::rhi::vulkan::ChunkGpuUploadScheduler>
        chunk_upload_scheduler_;
    sentwin::rhi::vulkan::GpuMeshCache gpu_mesh_cache_;
    sentwin::rhi::vulkan::VulkanModelBindings model_bindings_;
    uint64_t gpu_cache_epoch_ = 0;
    uint64_t processed_artifact_registry_generation_ = 0;
    ModelRuntimeResourceReferenceTracker
        model_runtime_resource_references_;
    std::vector<std::unique_ptr<PendingModelUpload>> pending_model_uploads_;
    std::vector<std::unique_ptr<PendingAssetLoad>> pending_asset_loads_;
    std::vector<PendingFirstFrame> pending_first_frames_;
    std::unordered_set<std::string> runtime_detached_model_uuids_;
    std::list<PendingChunkCleanup> pending_chunk_cleanup_;
    RuntimeResourceCleanupStatistics runtime_cleanup_statistics_;
    ModelDeletePerformanceSession model_delete_performance_;
    std::unordered_map<std::string, std::chrono::steady_clock::time_point>
        editor_task_started_at_;
    std::vector<sentwin::editor::EditorTaskViewModel>
        terminal_editor_task_events_;
    uint32_t frame_draw_calls_ = 0;
    uint32_t frame_skinned_draw_calls_ = 0;
    uint32_t previous_frame_draw_calls_ = 0;
    uint32_t scene_frame_draw_calls_ = 0;
    uint32_t scene_visible_chunks_ = 0;
    bool scene_frame_rendered_ = false;
    struct ViewRenderStatistics {
        uint64_t frames = 0;
        uint64_t scene_only = 0;
        uint64_t game_only = 0;
        uint64_t dual_view = 0;
        uint64_t hidden_view = 0;
        uint64_t scene_draw_list_builds = 0;
        uint64_t game_draw_list_builds = 0;
    } view_render_statistics_;
    bool hi_z_requested_ = false;
    bool previous_hi_z_requested_ = false;
    uint32_t hi_z_benchmark_warmup_frames_ = 0;
    HiZBenchmarkAccumulator hi_z_off_samples_;
    HiZBenchmarkAccumulator hi_z_on_samples_;
    std::optional<HiZBenchmarkResult> hi_z_off_result_;
    std::optional<HiZBenchmarkResult> hi_z_on_result_;

    VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
    struct MainViewPipelines {
        VkPipeline opaque = VK_NULL_HANDLE;
        VkPipeline double_sided = VK_NULL_HANDLE;
        VkPipeline mirrored = VK_NULL_HANDLE;
        VkPipeline blend = VK_NULL_HANDLE;
        VkPipeline blend_double_sided = VK_NULL_HANDLE;
        VkPipeline blend_mirrored = VK_NULL_HANDLE;
        VkPipeline skinned = VK_NULL_HANDLE;
        VkPipeline skinned_blend = VK_NULL_HANDLE;
        VkPipeline sky = VK_NULL_HANDLE;
    };
    const MainViewPipelines& main_view_pipelines(bool scene_view) const {
        return scene_view && scene_pipelines_.sky ? scene_pipelines_ : single_sample_pipelines_;
    }
    MainViewPipelines single_sample_pipelines_;
    MainViewPipelines scene_pipelines_;
    VkPipeline procedural_grid_pipeline_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout descriptor_set_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptor_pool_ = VK_NULL_HANDLE;
    sentwin::rhi::vulkan::VulkanTextureSystem texture_system_;
    sentwin::rhi::vulkan::VulkanVisibilitySystem visibility_system_;
    sentwin::rhi::vulkan::VulkanModelDrawPass model_draw_pass_;
    sentwin::rhi::vulkan::RuntimeUIRenderPass runtime_ui_render_pass_;
    // Per-view GPU atlas uploads cannot retire resources referenced by another
    // view recorded earlier in this same command buffer. CPU faces/atlas are shared.
    std::array<sentwin::rhi::vulkan::RuntimeUIRenderPass,2> world_ui_render_passes_;
    sentwin::runtime::ui::UIRuntimeLayoutSystem world_ui_layout_;
    sentwin::runtime::ui::UITextDrawCache world_ui_text_cache_;
    std::unordered_map<GameObjectId,std::pair<std::uint64_t,std::string>> world_ui_failures_;
    std::shared_ptr<sentwin::runtime::ui::RuntimeFontFace> runtime_ui_font_primary_;
    std::shared_ptr<sentwin::runtime::ui::RuntimeFontFace> runtime_ui_font_fallback_;
    std::unique_ptr<sentwin::runtime::ui::RuntimeGlyphAtlas> runtime_ui_glyph_atlas_;
    sentwin::runtime::ui::UITextDrawCache runtime_ui_text_cache_;
    struct RuntimeUiFontAsset {
        std::uint32_t font_index = 0;
        std::filesystem::path relative_path;
        std::filesystem::file_time_type modified{};
        bool missing = true;
        bool load_failed = false;
    };
    std::unordered_map<std::string, RuntimeUiFontAsset> runtime_ui_font_assets_;
    std::string runtime_ui_font_project_uuid_;
    std::uint64_t runtime_ui_font_atlas_epoch_ = 1;
    sentwin::runtime::ui::UIRuntimeLayoutSystem runtime_ui_layout_;
    std::vector<sentwin::runtime::ui::UiSolidRectVisual> runtime_ui_visuals_;
    bool runtime_ui_validation_visual_ = false;
    sentwin::runtime::ui::UiDiagnosticsThrottle runtime_ui_diagnostics_throttle_;
    // Shadow image ownership and retirement stay inside the subsystem.
    sentwin::rhi::vulkan::VulkanDirectionalShadowSystem directional_shadow_system_;
    sentwin::rhi::vulkan::VulkanLocalShadowResources local_shadow_resources_;
    sentwin::rhi::vulkan::VulkanSpotShadowSystem spot_shadow_system_;
    sentwin::rhi::vulkan::VulkanPointShadowSystem point_shadow_system_;
    bool point_shadow_sampling_supported_=false;
    sentwin::rhi::vulkan::VulkanLocalLightSystem local_light_system_;
    sentwin::rhi::vulkan::VulkanEnvironmentSystem environment_system_;
    sentwin::scene::DirectionalShadowMainPassStatistics
        directional_shadow_main_pass_statistics_;
    std::string directional_shadow_diagnostic_;
    uint64_t directional_shadow_diagnostic_scope_=0;
    std::vector<VkDescriptorSet> descriptor_sets_;
    std::vector<VkDescriptorSet> game_descriptor_sets_;
    std::vector<VkBuffer> uniform_buffers_;
    std::vector<VkDeviceMemory> uniform_buffer_memories_;
    std::vector<void*> uniform_buffers_mapped_;
    std::vector<VkBuffer> game_uniform_buffers_;
    std::vector<VkDeviceMemory> game_uniform_buffer_memories_;
    std::vector<void*> game_uniform_buffers_mapped_;

    EditorCamera editor_camera_;
    glm::mat4 diagnostic_view_projection_[2]{glm::mat4(1.0f), glm::mat4(1.0f)};
    bool diagnostic_camera_initialized_[2]{false, false};
    bool diagnostic_model_present_ = false;
    bool diagnostic_model_ready_ = false;
    VkQueryPool frame_timestamp_pool_ = VK_NULL_HANDLE;
    bool gpu_legacy_log_enabled_ = false;
    sentwin::rhi::vulkan::GpuTimestampRecorder gpu_timestamps_;
    uint64_t gpu_render_frame_ = 0, gpu_submission_ = 0, gpu_swapchain_generation_ = 1;
    const uint64_t gpu_renderer_id_ = sentwin::core::diagnostics::gpu_recording_sequence.fetch_add(1);
    uint32_t gpu_queue_family_ = UINT32_MAX;
    sentwin::core::diagnostics::GpuPassIdentity gpu_view_identity_{};
    std::array<sentwin::core::diagnostics::GpuQueryToken, sentwin::core::diagnostics::gpu_pass_count> gpu_active_tokens_{};
    struct FrameTimestampTag {
        uint64_t id = 0;
        unsigned context = 0, flags = 0;
    };
    struct GpuFrameSample {
        FrameTimestampTag tag;
        double milliseconds = 0;
        std::array<double, sentwin::core::diagnostics::gpu_pass_count> passes{};
    };
    std::array<GpuFrameSample, 128> gpu_frame_samples_{};
    size_t gpu_frame_sample_count_ = 0;
    void flush_gpu_frame_samples();
    void gpu_pass(VkCommandBuffer, sentwin::core::diagnostics::GpuPass, bool end, bool executed = true);
    void collect_gpu_timestamps(uint32_t slot);
    bool performance_baseline_enabled_ = false;
#ifndef SENTWIN_STANDALONE_RENDERER
    std::unique_ptr<sentwin::tests::ResourceMaintenanceAcceptance> resource_acceptance_;
#endif
    bool performance_no_hiz_ = false, performance_no_meshlet_ = false;
    bool performance_no_shadow_ = false, performance_selection_ = false;
    bool performance_keep_empty_cull_ = false;
    glm::vec3 performance_camera_position_{0.0f, 2.0f, 8.0f};
    float performance_camera_yaw_ = 0, performance_camera_pitch_ = -0.15f;
    bool performance_camera_motion_ = false;
    double performance_ready_seconds_ = 0, performance_exit_seconds_ = 0;
#ifndef SENTWIN_STANDALONE_RENDERER
    std::chrono::steady_clock::time_point performance_scene_load_started_;
    bool performance_first_model_presented_ = false, performance_steady_model_recorded_ = false;
    bool performance_warm_reopen_ = false;
    unsigned performance_pass_ = 0;
#endif
    std::filesystem::path performance_baseline_scene_;
#ifdef SENTWIN_STANDALONE_RENDERER
    sentwin::runtime::RuntimeResourcePaths editor_runtime_context_;
#else
    sentwin::core::EditorRuntimeContext editor_runtime_context_;
#endif
    sentwin::core::ProjectContext project_context_;
    VkExtent2D performance_baseline_extent_{1280, 720};
    Scene owned_scene_;
    Scene& scene_;
    sentwin::rhi::vulkan::VulkanViewTargets scene_targets_{sentwin::rhi::vulkan::RenderView::Scene};
    sentwin::rhi::vulkan::VulkanViewTargets game_targets_{sentwin::rhi::vulkan::RenderView::Game};
    sentwin::rhi::vulkan::VulkanSelectionOutline game_outline_;
    bool game_outline_unavailable_ = false;
#ifndef SENTWIN_STANDALONE_RENDERER
    sentwin::rhi::vulkan::VulkanSelectionOutline selection_outline_;
#endif
    sentwin::rhi::vulkan::ResizeDebounce
        scene_resize_debounce_{0};
    sentwin::rhi::vulkan::ResizeDebounce
        game_resize_debounce_{0};
    sentwin::rhi::vulkan::VulkanHiZPyramid scene_hiz_;
    sentwin::rhi::vulkan::VulkanHiZPyramid game_hiz_;
#ifndef SENTWIN_STANDALONE_RENDERER
    ImGuiLayer imgui_layer_;
    struct SpotDepthTicket {sentwin::rhi::vulkan::LocalShadowToken token;uint64_t descriptor=0,last_use=0;};
    std::vector<SpotDepthTicket> spot_depth_tickets_;
#endif
    double last_frame_time_ = 0.0;

    std::vector<VkSemaphore> image_available_semaphores_;
    std::vector<VkSemaphore> render_finished_semaphores_;
    std::vector<VkFence> in_flight_fences_;
#ifndef SENTWIN_STANDALONE_RENDERER
    std::unique_ptr<sentwin::editor::preview::TexturePreviewGpuBridge> texture_preview_gpu_;
    std::unique_ptr<sentwin::rhi::vulkan::preview::VulkanAssetPreviewRenderer> model_preview_gpu_;
    std::vector<std::pair<sentwin::editor::preview::AssetPreviewCpuResult,uint64_t>> model_preview_requests_;
    struct ModelPreviewTicket {
        sentwin::editor::preview::AssetPreviewKey key;
        uint64_t generation{},session{},serial{},ticket{},descriptor{},last_use{};
        sentwin::editor::preview::AssetPreviewHandle handle;
        bool published=false,retired=false;
    };
    std::vector<ModelPreviewTicket> model_preview_tickets_;
    std::vector<uint32_t> model_preview_vertex_shader_,model_preview_fragment_shader_;
    std::vector<uint32_t> material_preview_vertex_shader_,material_preview_fragment_shader_;
    std::vector<uint32_t> material_preview_display_vertex_shader_,material_preview_display_fragment_shader_;
    std::array<std::shared_ptr<sentwin::assets::TextureAsset>,4> preview_environment_assets_;
    uint64_t next_model_preview_ticket_=1;
    void pump_model_previews();
    void record_model_previews(VkCommandBuffer);
#else
    void create_player_present_resources(const sentwin::rhi::vulkan::ViewDisplaySource&);
    void cleanup_player_present_resources();
    bool record_player_present_pass(VkCommandBuffer, uint32_t, const sentwin::rhi::vulkan::RecordedViewDisplay&);
    void capture_skin_validation_frame();
    std::filesystem::path skin_validation_capture_;
    std::filesystem::path animation_validation_capture_;
    std::optional<double> animation_validation_start_;
    VkDescriptorSetLayout player_present_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool player_present_pool_ = VK_NULL_HANDLE;
    sentwin::rhi::vulkan::ViewDisplayBinding player_present_binding_;
    VkPipelineLayout player_present_pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline player_present_pipeline_ = VK_NULL_HANDLE;
    std::uint64_t player_presented_frames_ = 0;
    std::uint64_t player_model_draw_calls_ = 0;
    std::uint64_t player_skinned_draw_calls_ = 0;
    std::uint64_t player_ui_draw_calls_ = 0;
#endif
    std::array<uint64_t, kMaxFramesInFlight> preview_fence_frames_{};
    uint64_t preview_completed_frame_=0;
    std::vector<VkFence> images_in_flight_;
    uint32_t current_frame_ = 0;
    uint32_t startup_presented_frames_ = 0;
#ifndef SENTWIN_STANDALONE_RENDERER
    sentwin::editor::EditorProjectLifecycle* registry_project_lifecycle_ = nullptr; // host outlives renderer
#endif
    bool is_drawing_ = false;
    uint64_t warm_mesh_reference_generation_ = 0;
    uint64_t warm_texture_reference_generation_ = 0;
    struct ReferenceCollectionEntry {
        uint64_t material_generation = 0;
        uint64_t embedded_material_generation = 0;
        uint64_t version = 0;
        ModelRuntimeResourceCollection resources;
    };
    std::map<std::string, ReferenceCollectionEntry> instance_reference_collections_;
    std::map<std::string, ReferenceCollectionEntry> pending_reference_collections_;
    std::vector<uint64_t> submitted_reference_versions_;
    ModelRuntimeResourceCollection submitted_reference_collection_;
    std::set<std::string> warm_mesh_reference_owners_;
    std::map<std::string, uint64_t> warm_mesh_reference_versions_;
    std::set<std::string> warm_texture_reference_owners_;
    std::chrono::steady_clock::time_point next_resource_diagnostic_{};
};

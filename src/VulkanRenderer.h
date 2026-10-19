#pragma once

#include "VulkanCommon.h"
#include "VulkanContext.h"
#include "VulkanOffscreenRenderTarget.h"
#include "VulkanSwapchain.h"
#include "editor/EditorCamera.h"
#ifndef NEXUS_STANDALONE_RENDERER
#include "editor/ImGuiLayer.h"
#include "rhi/vulkan/VulkanSelectionOutline.h"
#endif
#include "editor/EditorTaskViewModel.h"
#include "runtime/RuntimeResourcePaths.h"
#ifndef NEXUS_STANDALONE_RENDERER
#include "editor/preview/TexturePreviewGpuBridge.h"
#include "rhi/vulkan/preview/VulkanAssetPreviewRenderer.h"
#endif
#include "rhi/vulkan/GpuUploadQueue.h"
#include "rhi/vulkan/GpuMeshCache.h"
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
    nexus::scene::DirectionalShadowUniform directional_shadow;
};

// Frame orchestration boundary.
//
// Keep this class limited to frame lifetime, render targets, graphics
// pipeline/pass scheduling, command-buffer submission and presentation.
// Texture residency belongs to VulkanTextureSystem, visibility/LOD/Chunk/Hi-Z
// policy belongs to VulkanVisibilitySystem, and model draw resources and
// submission belong to VulkanModelDrawPass. New feature state must be added to
// the owning subsystem instead of being stored directly in VulkanRenderer.
class VulkanRenderer {
public:
#ifdef NEXUS_STANDALONE_RENDERER
    explicit VulkanRenderer(Scene& scene) : scene_(scene) {}
    void init_player(GLFWwindow*, VulkanContext*, VulkanSwapchain*,
        const nexus::runtime::RuntimeResourcePaths&, const nexus::core::ProjectContext&);
#else
    VulkanRenderer() : scene_(owned_scene_) {}
    void init(
        GLFWwindow* window,
        VulkanContext* context,
        VulkanSwapchain* swapchain,
        const nexus::core::EditorRuntimeContext& editor_context,
        const nexus::core::ProjectContext& project_context,
        nexus::editor::EditorProjectLifecycle* project_lifecycle = nullptr);
#endif
    void cleanup();
    void begin_project_close();
    void wait_for_project_close();
    void prepare_shutdown_ui() { shutdown_ui_requested_ = true; }
    void draw_frame(bool& framebuffer_resized);
    void recreate_swapchain();
    void register_mesh_preload(
        std::shared_ptr<nexus::rhi::vulkan::GpuMesh> mesh);
    void unregister_mesh_preload(const std::string& mesh_uuid);
    // Frame-local authoring/runtime visual input; no Scene or GPU pointer is retained.
    void submit_runtime_ui_solid_rect(
        nexus::runtime::ui::UiSolidRectVisual visual);

private:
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
    void update_uniform_buffer(uint32_t image_index, float delta_time);
    void resize_offscreen_render_target_if_needed();
    void resize_game_render_target_if_needed();
    void wait_for_view_texture_users();
    nexus::rhi::vulkan::RenderTargetPipelineCompatibility
        render_target_pipeline_compatibility(
            const VulkanOffscreenRenderTarget& target) const;
    void update_camera_uniform_buffers(uint32_t image_index);
    void update_shadow_descriptor(VkDescriptorSet descriptor_set);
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
        const std::vector<VkBuffer>& buffers);
    void free_command_buffers();
    void record_command_buffer(VkCommandBuffer command_buffer, uint32_t image_index);
    void record_directional_shadow_pass(
        VkCommandBuffer command_buffer, uint32_t image_index);
    void record_scene_view_pass(VkCommandBuffer command_buffer, uint32_t image_index);
    void record_game_view_pass(VkCommandBuffer command_buffer, uint32_t image_index);
    void record_runtime_ui_pass(VkCommandBuffer command_buffer);
    void report_runtime_ui_diagnostics(nexus::runtime::ui::UiRenderStage stage,
        std::size_t images = 0, std::size_t glyphs = 0, std::size_t draws = 0);
    void record_view_render_statistics(
        bool scene_required,
        bool game_required);
    void record_scene_objects_pass(
        VkCommandBuffer command_buffer,
        uint32_t image_index,
        VulkanOffscreenRenderTarget& render_target,
        VkDescriptorSet descriptor_set,
        bool scene_view,
        bool draw_editor_grid);
    void record_swapchain_imgui_pass(VkCommandBuffer command_buffer, uint32_t image_index);
    bool instantiate_project_model(const std::filesystem::path& source_path);
    bool instantiate_artifact_model(
        const AssetHandle& model_ref,
        const Transform& transform,
        const std::string& instance_name,
        bool active = true,
        GameObjectId game_object_id = {},
        GameObjectId parent_id = {},
        bool transform_is_local = false,
        uint64_t runtime_generation = 0);
    bool commit_artifact_model(
        const AssetHandle& model_ref,
        const Transform& transform,
        const std::string& instance_name,
        bool active,
        GameObjectId game_object_id,
        GameObjectId parent_id,
        bool transform_is_local,
        uint64_t runtime_generation,
        const nexus::assets::ModelAssetLoadResult* loaded_result = nullptr,
        std::chrono::steady_clock::time_point asset_load_queued_at = {});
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

    struct PendingModelUpload {
        // Membership is complete before this upload is queued, then immutable.
        uint64_t reference_version = next_model_resource_binding_version();
        ModelInstanceCreateInfo create_info;
        std::string display_name;
        std::string source_label;
        AssetHandle model_ref;
        uint64_t upload_bytes = 0;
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
        nexus::assets::ArtifactLoadStatistics cpu_statistics;
        nexus::rhi::vulkan::GpuUploadStatistics gpu_statistics_begin;
        std::string artifact_path;
        bool cache_hit = false;
        std::chrono::steady_clock::time_point started_at;
        std::chrono::steady_clock::time_point asset_load_queued_at;
        std::chrono::steady_clock::time_point queued_at;
        bool restore = false;
        bool cancelled = false;
        std::string error;
        uint64_t runtime_generation = 0;
        std::string project_uuid;
        uint64_t scene_generation = 0;
        uint64_t registry_generation = 0;
        nexus::assets::AsyncRequestIdentity request_identity;
    };

    struct PendingAssetLoad {
        std::unique_ptr<nexus::assets::AssetLoadJob> job;
        AssetHandle model_ref;
        Transform transform;
        std::string instance_name;
        bool active = true;
        GameObjectId game_object_id;
        GameObjectId parent_id;
        bool transform_is_local = false;
        uint64_t registry_generation = 0;
        uint64_t runtime_generation = 0;
        std::string project_uuid;
        uint64_t scene_generation = 0;
        nexus::assets::AsyncRequestIdentity request_identity;
        std::chrono::steady_clock::time_point queued_at;
    };

    struct PendingFirstFrame {
        ModelInstance* instance = nullptr;
        std::string source_label;
        std::string model_uuid;
        std::string artifact_path;
        bool cache_hit = false;
        nexus::rhi::vulkan::GpuUploadStatistics gpu_statistics_begin;
        std::chrono::steady_clock::time_point started_at;
        std::chrono::steady_clock::time_point asset_load_queued_at;
        std::chrono::steady_clock::time_point upload_started_at;
        std::chrono::steady_clock::time_point gpu_ready_at;
        nexus::assets::ArtifactLoadStatistics cpu_statistics;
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
        std::weak_ptr<nexus::rhi::vulkan::GpuMesh> mesh;
        std::string mesh_uuid;
        uint32_t chunk_index = 0;
        uint64_t release_after_epoch = 0;
    };

    struct RuntimeResourceCleanupStatistics {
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
    std::vector<VkCommandBuffer> command_buffers_;
    std::unique_ptr<nexus::rhi::vulkan::GpuUploadQueue> gpu_upload_queue_;
    nexus::rhi::vulkan::VulkanBufferPagePool gpu_buffer_page_pool_;
    std::unique_ptr<nexus::rhi::vulkan::ChunkGpuUploadScheduler>
        chunk_upload_scheduler_;
    nexus::rhi::vulkan::GpuMeshCache gpu_mesh_cache_;
    uint64_t gpu_cache_epoch_ = 0;
    uint64_t processed_artifact_registry_generation_ = 0;
    ModelRuntimeResourceReferenceTracker
        model_runtime_resource_references_;
    std::vector<std::unique_ptr<PendingModelUpload>> pending_model_uploads_;
    std::vector<std::unique_ptr<PendingAssetLoad>> pending_asset_loads_;
    std::vector<PendingFirstFrame> pending_first_frames_;
    std::unordered_set<std::string> runtime_detached_model_uuids_;
    std::vector<PendingChunkCleanup> pending_chunk_cleanup_;
    RuntimeResourceCleanupStatistics runtime_cleanup_statistics_;
    ModelDeletePerformanceSession model_delete_performance_;
    std::unordered_map<std::string, std::chrono::steady_clock::time_point>
        editor_task_started_at_;
    std::vector<nexus::editor::EditorTaskViewModel>
        terminal_editor_task_events_;
    uint32_t frame_draw_calls_ = 0;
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
    VkPipeline graphics_pipeline_ = VK_NULL_HANDLE;
    VkPipeline procedural_sky_pipeline_ = VK_NULL_HANDLE;
    VkPipeline procedural_grid_pipeline_ = VK_NULL_HANDLE;
    VkPipeline double_sided_pipeline_ = VK_NULL_HANDLE;
    VkPipeline blend_pipeline_ = VK_NULL_HANDLE;
    VkPipeline blend_double_sided_pipeline_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout descriptor_set_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptor_pool_ = VK_NULL_HANDLE;
    nexus::rhi::vulkan::VulkanTextureSystem texture_system_;
    nexus::rhi::vulkan::VulkanVisibilitySystem visibility_system_;
    nexus::rhi::vulkan::VulkanModelDrawPass model_draw_pass_;
    nexus::rhi::vulkan::RuntimeUIRenderPass runtime_ui_render_pass_;
    std::shared_ptr<nexus::runtime::ui::RuntimeFontFace> runtime_ui_font_primary_;
    std::shared_ptr<nexus::runtime::ui::RuntimeFontFace> runtime_ui_font_fallback_;
    std::unique_ptr<nexus::runtime::ui::RuntimeGlyphAtlas> runtime_ui_glyph_atlas_;
    nexus::runtime::ui::UITextDrawCache runtime_ui_text_cache_;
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
    nexus::runtime::ui::UIRuntimeLayoutSystem runtime_ui_layout_;
    std::vector<nexus::runtime::ui::UiSolidRectVisual> runtime_ui_visuals_;
    bool runtime_ui_validation_visual_ = false;
    nexus::runtime::ui::UiDiagnosticsThrottle runtime_ui_diagnostics_throttle_;
    // Shadow image ownership and retirement stay inside the subsystem.
    nexus::rhi::vulkan::VulkanDirectionalShadowSystem directional_shadow_system_;
    nexus::scene::DirectionalShadowView current_directional_shadow_view_;
    nexus::scene::DirectionalShadowMainPassStatistics
        directional_shadow_main_pass_statistics_;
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
    bool performance_baseline_enabled_ = false;
    std::filesystem::path performance_baseline_scene_;
#ifdef NEXUS_STANDALONE_RENDERER
    nexus::runtime::RuntimeResourcePaths editor_runtime_context_;
#else
    nexus::core::EditorRuntimeContext editor_runtime_context_;
#endif
    nexus::core::ProjectContext project_context_;
    VkExtent2D performance_baseline_extent_{1280, 720};
    Scene owned_scene_;
    Scene& scene_;
    VulkanOffscreenRenderTarget offscreen_render_target_;
#ifndef NEXUS_STANDALONE_RENDERER
    nexus::rhi::vulkan::VulkanSelectionOutline selection_outline_;
#endif
    VulkanOffscreenRenderTarget game_render_target_;
    nexus::rhi::vulkan::ResizeDebounce
        scene_resize_debounce_{0};
    nexus::rhi::vulkan::ResizeDebounce
        game_resize_debounce_{0};
    nexus::rhi::vulkan::VulkanHiZPyramid scene_hiz_;
    nexus::rhi::vulkan::VulkanHiZPyramid game_hiz_;
#ifndef NEXUS_STANDALONE_RENDERER
    ImGuiLayer imgui_layer_;
#endif
    double last_frame_time_ = 0.0;

    std::vector<VkSemaphore> image_available_semaphores_;
    std::vector<VkSemaphore> render_finished_semaphores_;
    std::vector<VkFence> in_flight_fences_;
#ifndef NEXUS_STANDALONE_RENDERER
    std::unique_ptr<nexus::editor::preview::TexturePreviewGpuBridge> texture_preview_gpu_;
    std::unique_ptr<nexus::rhi::vulkan::preview::VulkanAssetPreviewRenderer> model_preview_gpu_;
    std::vector<std::pair<nexus::editor::preview::AssetPreviewCpuResult,uint64_t>> model_preview_requests_;
    struct ModelPreviewTicket {
        nexus::editor::preview::AssetPreviewKey key;
        uint64_t generation{},session{},serial{},ticket{},descriptor{},last_use{};
        nexus::editor::preview::AssetPreviewHandle handle;
        bool published=false,retired=false;
    };
    std::vector<ModelPreviewTicket> model_preview_tickets_;
    std::vector<uint32_t> model_preview_vertex_shader_,model_preview_fragment_shader_;
    uint64_t next_model_preview_ticket_=1;
    void pump_model_previews();
    void record_model_previews(VkCommandBuffer);
#else
    void create_player_present_resources();
    void cleanup_player_present_resources();
    void record_player_present_pass(VkCommandBuffer, uint32_t);
    VkDescriptorSetLayout player_present_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool player_present_pool_ = VK_NULL_HANDLE;
    VkDescriptorSet player_present_set_ = VK_NULL_HANDLE;
    VkPipelineLayout player_present_pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline player_present_pipeline_ = VK_NULL_HANDLE;
    std::uint64_t player_presented_frames_ = 0;
    std::uint64_t player_model_draw_calls_ = 0;
    std::uint64_t player_ui_draw_calls_ = 0;
#endif
    std::array<uint64_t, kMaxFramesInFlight> preview_fence_frames_{};
    uint64_t preview_completed_frame_=0;
    std::vector<VkFence> images_in_flight_;
    uint32_t current_frame_ = 0;
    uint32_t startup_presented_frames_ = 0;
    bool is_drawing_ = false;
    uint64_t warm_mesh_reference_generation_ = 0;
    uint64_t warm_texture_reference_generation_ = 0;
    struct ReferenceCollectionEntry {
        uint64_t version = 0;
        ModelRuntimeResourceCollection resources;
    };
    std::map<std::string, ReferenceCollectionEntry> instance_reference_collections_;
    std::map<std::string, ReferenceCollectionEntry> pending_reference_collections_;
    std::vector<uint64_t> submitted_reference_versions_;
    ModelRuntimeResourceCollection submitted_reference_collection_;
    std::set<std::string> warm_mesh_reference_owners_;
    std::set<std::string> warm_texture_reference_owners_;
};

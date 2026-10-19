#include "VulkanRenderer.h"
#ifndef NEXUS_STANDALONE_RENDERER
#include "core/EditorStartupProgress.h"
#endif
#include "core/FrameDiagnostics.h"
#include "core/Utf8Path.h"

namespace fd = nexus::core::diagnostics;
#include "runtime/ui/SceneUILayoutSnapshot.h"
#include "runtime/ui/SceneUIImageVisuals.h"
#include "runtime/ui/SceneUITextVisuals.h"
#include "runtime/ui/SceneUIVisibilityDiagnostics.h"
#ifndef NEXUS_STANDALONE_RENDERER
#include "editor/preview/TexturePreviewProvider.h"
#endif
#include "rhi/vulkan/ViewRenderPolicy.h"
#include "VulkanBufferUtils.h"
#include "PrimitiveMeshFactory.h"
#ifndef NEXUS_STANDALONE_RENDERER
#include "editor/EditorSceneSession.h"
#include "editor/EditorProjectScriptServices.h"
#endif
#include "assets/artifact/ModelArtifact.h"
#include "assets/import/ModelSourceMeta.h"
#include "core/Log.h"
#include "rhi/vulkan/GpuMesh.h"
#include "rhi/vulkan/VulkanDirectionalShadowDepthPass.h"
#include "scene/Frustum.h"
#include "scene/ShadowCasterCollector.h"
#include "rhi/vulkan/MeshletVisibility.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <optional>
#include <set>
#include <sstream>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>
#include <GLFW/glfw3.h>

namespace {

nexus::assets::AsyncRequestIdentity model_async_request_identity(
    const std::string& project_uuid,
    const Scene& scene,
    const GameObjectId& object_id,
    const std::string& model_uuid,
    std::uint64_t request_generation) {
    return {
        project_uuid,
        "scene-runtime:" + std::to_string(scene.lifetime_generation()),
        scene.lifetime_generation(),
        scene.runtime_epoch(),
        scene.play_session_generation(),
        object_id.value(),
        static_cast<std::uint16_t>(ComponentType::Model),
        static_cast<std::uint32_t>(
            nexus::scene::ComponentPropertyId::ModelReference),
        model_uuid,
        request_generation,
        scene.asset_manager().artifact_registry_generation()};
}

// These paths are preserved for continued validation, but must remain
// opt-in until they are proven conservative across real imported models.
// Incorrect visibility results are worse than the performance they save.
constexpr bool kEnableAutomaticModelLod = true;
constexpr bool kEnableMeshletVisibility = true;
// Chunk resources use page-backed ranges and are now governed by the
// Residency Manager's priority, hysteresis and budget policy.
constexpr bool kEnableChunkStreaming = true;

void accumulate_mesh_topology(
    const nexus::assets::MeshAsset& mesh,
    uint32_t& chunks,
    uint32_t& lods,
    uint32_t& meshlets) {
    chunks += static_cast<uint32_t>(mesh.chunks.size());
    for (const nexus::assets::MeshChunk& chunk : mesh.chunks) {
        lods += static_cast<uint32_t>(chunk.lods.size());
        for (const nexus::assets::MeshChunk::Lod& lod : chunk.lods) {
            meshlets += static_cast<uint32_t>(lod.meshlets.size());
        }
    }
}

void hash_combine(uint64_t& seed, uint64_t value) {
    seed ^= value + 0x9e3779b97f4a7c15ull + (seed << 6) + (seed >> 2);
}

nexus::rhi::vulkan::GpuUploadStatistics upload_statistics_delta(
    const nexus::rhi::vulkan::GpuUploadStatistics& current,
    const nexus::rhi::vulkan::GpuUploadStatistics& begin) {
    nexus::rhi::vulkan::GpuUploadStatistics result;
    result.buffer_allocate_milliseconds =
        current.buffer_allocate_milliseconds -
        begin.buffer_allocate_milliseconds;
    result.staging_copy_milliseconds =
        current.staging_copy_milliseconds -
        begin.staging_copy_milliseconds;
    result.command_record_milliseconds =
        current.command_record_milliseconds -
        begin.command_record_milliseconds;
    result.queue_submit_milliseconds =
        current.queue_submit_milliseconds -
        begin.queue_submit_milliseconds;
    result.fence_or_timeline_wait_milliseconds =
        current.fence_or_timeline_wait_milliseconds -
        begin.fence_or_timeline_wait_milliseconds;
    result.buffer_count = current.buffer_count - begin.buffer_count;
    result.submission_count =
        current.submission_count - begin.submission_count;
    result.memory_allocation_count =
        current.memory_allocation_count -
        begin.memory_allocation_count;
    result.data_copy_bytes =
        current.data_copy_bytes - begin.data_copy_bytes;
    result.data_copy_count =
        current.data_copy_count - begin.data_copy_count;
    result.payload_prepare_copy_bytes =
        current.payload_prepare_copy_bytes -
        begin.payload_prepare_copy_bytes;
    result.payload_prepare_copy_count =
        current.payload_prepare_copy_count -
        begin.payload_prepare_copy_count;
    result.staging_copy_bytes =
        current.staging_copy_bytes - begin.staging_copy_bytes;
    result.staging_copy_count =
        current.staging_copy_count - begin.staging_copy_count;
    return result;
}

class DrawingScope {
public:
    explicit DrawingScope(bool& is_drawing)
        : is_drawing_(is_drawing) {
        is_drawing_ = true;
    }

    ~DrawingScope() {
        is_drawing_ = false;
    }

private:
    bool& is_drawing_;
};

std::vector<char> read_file(const std::string& filename) {
    std::ifstream file(filename, std::ios::ate | std::ios::binary);

    if (!file.is_open()) {
        throw std::runtime_error("Failed to open file: " + filename);
    }

    size_t file_size = static_cast<size_t>(file.tellg());
    std::vector<char> buffer(file_size);

    file.seekg(0);
    file.read(buffer.data(), file_size);
    file.close();

    return buffer;
}

/* Legacy mesh-grid implementation removed. The editor grid is generated by
 * the fullscreen grid shaders and owns no vertex/index GPU resources. */
#if 0
MeshData create_editor_grid_mesh_data() {
    constexpr int grid_extent = 60;
    constexpr float line_width = 0.012f;
    constexpr float half_width = line_width * 0.5f;
    constexpr float y = 0.0f;

    MeshData mesh{};

    auto add_quad = [&mesh](
        const glm::vec3& a,
        const glm::vec3& b,
        const glm::vec3& c,
        const glm::vec3& d,
        const glm::vec3& color) {
        const uint16_t base = static_cast<uint16_t>(mesh.vertices.size());
        mesh.vertices.push_back({{a.x, a.y, a.z}, {color.r, color.g, color.b}, {0.0f, 1.0f, 0.0f}});
        mesh.vertices.push_back({{b.x, b.y, b.z}, {color.r, color.g, color.b}, {0.0f, 1.0f, 0.0f}});
        mesh.vertices.push_back({{c.x, c.y, c.z}, {color.r, color.g, color.b}, {0.0f, 1.0f, 0.0f}});
        mesh.vertices.push_back({{d.x, d.y, d.z}, {color.r, color.g, color.b}, {0.0f, 1.0f, 0.0f}});

        mesh.indices.insert(mesh.indices.end(), {
            static_cast<uint16_t>(base + 0),
            static_cast<uint16_t>(base + 1),
            static_cast<uint16_t>(base + 2),
            static_cast<uint16_t>(base + 2),
            static_cast<uint16_t>(base + 3),
            static_cast<uint16_t>(base + 0),
            static_cast<uint16_t>(base + 0),
            static_cast<uint16_t>(base + 2),
            static_cast<uint16_t>(base + 1),
            static_cast<uint16_t>(base + 2),
            static_cast<uint16_t>(base + 0),
            static_cast<uint16_t>(base + 3)
        });
    };

    const glm::vec3 grid_color{0.42f, 0.46f, 0.52f};
    const glm::vec3 x_axis_color{0.85f, 0.24f, 0.24f};
    const glm::vec3 z_axis_color{0.24f, 0.42f, 0.95f};
    const float min_value = -static_cast<float>(grid_extent);
    const float max_value = static_cast<float>(grid_extent);

    for (int line = -grid_extent; line <= grid_extent; ++line) {
        const float value = static_cast<float>(line);

        const glm::vec3 x_line_color = line == 0 ? x_axis_color : grid_color;
        add_quad(
            glm::vec3(min_value, y, value - half_width),
            glm::vec3(max_value, y, value - half_width),
            glm::vec3(max_value, y, value + half_width),
            glm::vec3(min_value, y, value + half_width),
            x_line_color);

        const glm::vec3 z_line_color = line == 0 ? z_axis_color : grid_color;
        add_quad(
            glm::vec3(value - half_width, y, min_value),
            glm::vec3(value + half_width, y, min_value),
            glm::vec3(value + half_width, y, max_value),
            glm::vec3(value - half_width, y, max_value),
            z_line_color);
    }

    return mesh;
}

float choose_editor_grid_cell_size(float camera_height, float base_size) {
    const float base = std::max(base_size, 0.1f);
    const float height = std::abs(camera_height);
    if (height >= 80.0f) {
        return base * 100.0f;
    }

    if (height >= 8.0f) {
        return base * 10.0f;
    }

    return base;
}

glm::mat4 editor_grid_model_matrix(const glm::vec3& camera_position, float base_size) {
    const float cell_size = choose_editor_grid_cell_size(camera_position.y, base_size);
    const float center_x = std::floor(camera_position.x / cell_size) * cell_size;
    const float center_z = std::floor(camera_position.z / cell_size) * cell_size;

    glm::mat4 model = glm::mat4(1.0f);
    model = glm::translate(model, glm::vec3(center_x, 0.0f, center_z));
    model = glm::scale(model, glm::vec3(cell_size, 1.0f, cell_size));
    return model;
}
#endif

} // namespace

void VulkanRenderer::register_mesh_preload(
    std::shared_ptr<nexus::rhi::vulkan::GpuMesh> mesh) {
    if (shutting_down_) return;
    visibility_system_.register_preload(std::move(mesh));
}

void VulkanRenderer::unregister_mesh_preload(
    const std::string& mesh_uuid) {
    visibility_system_.unregister_preload(mesh_uuid);
}

#ifdef NEXUS_STANDALONE_RENDERER
void VulkanRenderer::init_player(GLFWwindow* window, VulkanContext* context, VulkanSwapchain* swapchain,
    const nexus::runtime::RuntimeResourcePaths& editor_context,
    const nexus::core::ProjectContext& project_context) {
#else
void VulkanRenderer::init(
    GLFWwindow* window,
    VulkanContext* context,
    VulkanSwapchain* swapchain,
    const nexus::core::EditorRuntimeContext& editor_context,
    const nexus::core::ProjectContext& project_context,
    nexus::editor::EditorProjectLifecycle* project_lifecycle) {
#endif
    shutting_down_ = false;
    project_closing_ = false;
    window_ = window;
    context_ = context;
    swapchain_ = swapchain;
    editor_runtime_context_ = editor_context;
    project_context_ = project_context;
    const auto shadow_resources = directional_shadow_system_.initialize(
        context_->physical_device(), context_->device(), 2048,
        kMaxFramesInFlight);
    if (!shadow_resources.success()) {
        NEXUS_WARN(
            "Directional shadows disabled: {}",
            shadow_resources.diagnostic);
    } else {
        const auto shadow_pass =
            directional_shadow_system_.initialize_depth_pass(
                editor_runtime_context_.shader_root);
        if (!shadow_pass.success()) {
            NEXUS_WARN(
                "Directional shadow depth pass disabled: {}",
                shadow_pass.diagnostic);
        }
    }
    performance_baseline_scene_ =
        project_context_.assets_root / "scenes/performance-baseline.scene";

    create_command_pool();
    gpu_upload_queue_ =
        std::make_unique<nexus::rhi::vulkan::GpuUploadQueue>();
    std::string upload_queue_error;
    if (!gpu_upload_queue_->init(
            context_->physical_device(),
            context_->device(),
            command_pool_,
            context_->graphics_queue(),
            nexus::rhi::vulkan::GpuUploadQueue::kDefaultFrameBudget,
            &upload_queue_error,
            context_->timeline_semaphore_enabled())) {
        throw std::runtime_error(
            "Failed to initialize Vulkan upload queue: " +
            upload_queue_error);
    }
    std::string page_pool_error;
    if (!gpu_buffer_page_pool_.init(
            context_->physical_device(),
            context_->device(),
            nexus::rhi::vulkan::VulkanBufferPagePool::default_config(),
            &page_pool_error)) {
        throw std::runtime_error(
            "Failed to initialize Vulkan Buffer Page Pool: " +
            page_pool_error);
    }
    if (!visibility_system_.init(
            context_->physical_device(),
            context_->device(),
            *gpu_upload_queue_)) {
        throw std::runtime_error(
            "Failed to initialize Vulkan Visibility System");
    }
    chunk_upload_scheduler_ = std::make_unique<
        nexus::rhi::vulkan::ChunkGpuUploadScheduler>(
            *gpu_upload_queue_,
            gpu_buffer_page_pool_,
            visibility_system_.chunk_residency_manager(),
            gpu_upload_queue_->frame_budget());
    create_descriptor_set_layout();
#ifndef NEXUS_STANDALONE_RENDERER
    scene_.set_project_context(project_context_);
    const auto advance_project_stage =
        [&](nexus::editor::EditorProjectInitializationStage stage) {
            if (project_lifecycle == nullptr) return;
            std::string lifecycle_error;
            if (!project_lifecycle->mark_initialized(
                    stage, &lifecycle_error))
                throw std::runtime_error(lifecycle_error);
        };
    scene_.initialize_asset_manager();
    advance_project_stage(
        nexus::editor::EditorProjectInitializationStage::AssetManager);
    nexus::core::startup::report("Indexing project assets");
    scene_.initialize_asset_registry();
    advance_project_stage(
        nexus::editor::EditorProjectInitializationStage::AssetRegistry);
    nexus::core::startup::report("Loading artifact registry");
    scene_.initialize_artifact_registry();
    advance_project_stage(
        nexus::editor::EditorProjectInitializationStage::ArtifactRegistry);
    if (project_lifecycle != nullptr) {
        nexus::core::startup::report("Initializing C# services");
        auto* dotnet_host = project_lifecycle->editor_dotnet_host();
        if (dotnet_host == nullptr)
            throw std::runtime_error(
                "Editor DotNetHost is not bound to Project lifecycle");
        std::string script_error;
        auto script_services =
            nexus::editor::EditorProjectScriptServices::create(
                editor_runtime_context_, project_context_,
                project_lifecycle->operation_token(), *dotnet_host,
                [manager = &scene_.asset_manager()](
                    const nexus::editor::ScriptCompileResult& result,
                    std::string* error) {
                    return manager &&
                        manager->apply_script_compilation_completed(
                            result.project_uuid,
                            result.compile_generation,
                            result.assembly_path, error);
                }, {}, &script_error);
        if (!script_services ||
            !project_lifecycle->install_script_services(
                std::move(script_services), &script_error))
            throw std::runtime_error(script_error.empty()
                ? "Cannot initialize Project Script services"
                : script_error);
    }
    scene_.create_default_scene(
        context_->physical_device(), context_->device());
#endif
    std::string texture_system_error;
    if (!texture_system_.init(
            context_->physical_device(),
            context_->device(),
            *gpu_upload_queue_,
            scene_.asset_manager(),
            &texture_system_error)) {
        throw std::runtime_error(
            "Failed to initialize Vulkan Texture System: " +
            texture_system_error);
    }
    scene_.set_model_instance_deletion_observer(
        [this](
            bool before,
            Scene::ModelInstanceDeletionContext& deletion,
            double elapsed_milliseconds) {
            log_model_instance_deletion_lifecycle(
                before, deletion, elapsed_milliseconds);
        });
#ifndef NEXUS_STANDALONE_RENDERER
    const char* baseline_environment = std::getenv("NEXUS_PERF_BASELINE");
    performance_baseline_enabled_ =
        baseline_environment != nullptr &&
        std::string(baseline_environment) == "1";
    if (performance_baseline_enabled_) {
        if (const char* scene_environment =
                std::getenv("NEXUS_PERF_SCENE");
            scene_environment != nullptr &&
            *scene_environment != '\0') {
            std::filesystem::path requested_scene = scene_environment;
            if (requested_scene.is_relative()) {
                const auto project_relative =
                    project_context_.project_root / requested_scene;
                requested_scene = nexus::editor::EditorSceneSession::
                        is_scene_path_in_assets(
                            project_relative,
                            project_context_.assets_root)
                    ? project_relative
                    : project_context_.assets_root / requested_scene;
            }
            requested_scene = std::filesystem::absolute(requested_scene).
                lexically_normal();
            if (nexus::editor::EditorSceneSession::is_scene_path_in_assets(
                    requested_scene, project_context_.assets_root)) {
                performance_baseline_scene_ = requested_scene;
            } else {
                NEXUS_WARN(
                    "NEXUS_PERF_SCENE ignored because it is outside the "
                    "current Project Assets: '{}'",
                    requested_scene.string());
            }
        }
        editor_camera_.set_pose(
            glm::vec3(0.0f, 2.0f, 8.0f), 0.0f, -0.15f);
        if (!scene_.load_from_file(performance_baseline_scene_)) {
            NEXUS_ERROR(
                "Performance Baseline scene is missing or invalid: '{}'",
                performance_baseline_scene_.string());
        }
#ifdef NDEBUG
        constexpr const char* build_configuration = "Release";
#else
        constexpr const char* build_configuration = "Debug";
#endif
        const nlohmann::json configuration{
            {"event", "PerformanceBaselineConfig"},
            {"schemaVersion", 1},
            {"build", build_configuration},
            {"scene", performance_baseline_scene_.generic_string()},
            {"sceneViewWidth", performance_baseline_extent_.width},
            {"sceneViewHeight", performance_baseline_extent_.height},
            {"cameraPosition", {0.0f, 2.0f, 8.0f}},
            {"cameraYawRadians", 0.0f},
            {"cameraPitchRadians", -0.15f},
        };
        NEXUS_INFO("NEXUS_PERF_JSON {}", configuration.dump());
    }
    std::filesystem::path editor_scene_path;
    nexus::core::startup::report("Loading startup scene");
    if (performance_baseline_enabled_) {
        editor_scene_path = performance_baseline_scene_;
    } else {
        const auto initial_scene =
            nexus::editor::EditorSceneSession::resolve_initial_scene(
                project_context_);
        if (!initial_scene.scene_path.empty()) {
            if (scene_.load_from_file(initial_scene.scene_path)) {
                editor_scene_path = initial_scene.scene_path;
                NEXUS_INFO(
                    "Opened initial Scene: '{}' (source={})",
                    editor_scene_path.string(),
                    initial_scene.source == nexus::editor::
                        EditorInitialSceneSource::Session
                        ? "Session"
                        : initial_scene.source == nexus::editor::
                              EditorInitialSceneSource::ProjectSettingsDefault
                            ? "ProjectSettings"
                            : "ProjectAssets");
            } else {
                scene_.create_empty_scene();
                NEXUS_WARN(
                    "Initial Scene is invalid: '{}'; opened in-memory "
                    "Untitled Scene",
                    initial_scene.scene_path.string());
            }
        } else {
            scene_.create_empty_scene();
            if (initial_scene.diagnostic.empty()) {
                NEXUS_INFO(
                    "No project Scene or valid session; opened in-memory "
                    "Untitled Scene");
            } else {
                NEXUS_WARN(
                    "Cannot restore previous Scene session: {}; opened "
                    "in-memory Untitled Scene",
                    initial_scene.diagnostic);
            }
        }
    }
    advance_project_stage(
        nexus::editor::EditorProjectInitializationStage::SceneSession);
#endif
#ifndef NEXUS_STANDALONE_RENDERER
    nexus::core::startup::report("Creating render resources and pipelines");
#endif
    offscreen_render_target_.init(
        context_,
        swapchain_->extent().width,
        swapchain_->extent().height);
    game_render_target_.init(
        context_,
        swapchain_->extent().width,
        swapchain_->extent().height);
    scene_hiz_.init(
        context_, offscreen_render_target_.extent(),
        offscreen_render_target_.depth_image_view(),
        editor_runtime_context_.shader_root);
    game_hiz_.init(
        context_, game_render_target_.extent(),
        game_render_target_.depth_image_view(),
        editor_runtime_context_.shader_root);
    create_uniform_buffers();
    model_draw_pass_.init(
        context_->physical_device(),
        context_->device(),
        swapchain_->framebuffers().size(),
        &scene_hiz_,
        &game_hiz_,
        editor_runtime_context_.shader_root,
        context_->multi_draw_indirect_enabled(),
        context_->draw_indirect_count_enabled(),
        context_->draw_indirect_count_uses_khr());
    create_descriptor_pool();
    create_descriptor_sets();
    create_graphics_pipeline();
    {
        std::string ui_error;
        if (!runtime_ui_render_pass_.initialize(context_->physical_device(), context_->device(),
                game_render_target_.load_render_pass(),
                editor_runtime_context_.shader_root, &ui_error,
                texture_system_.descriptor_set_layout()))
            NEXUS_WARN("Runtime UI solid-rect overlay unavailable: {}", ui_error);
        const auto font_sources = nexus::runtime::ui::runtime_font_sources(
            #ifdef NEXUS_STANDALONE_RENDERER
            editor_runtime_context_);
#else
            editor_runtime_context_.runtime_resources());
#endif
        std::string font_error;
        runtime_ui_font_primary_ = nexus::runtime::ui::RuntimeFontFace::load(
            font_sources.primary, &font_error);
        if (!runtime_ui_font_primary_)
            NEXUS_WARN("Runtime UI default font unavailable: {}", font_error);
        if (!font_sources.cjk_fallback.empty())
            runtime_ui_font_fallback_ = nexus::runtime::ui::RuntimeFontFace::load(
                font_sources.cjk_fallback);
        if (runtime_ui_font_primary_)
            runtime_ui_glyph_atlas_ = std::make_unique<nexus::runtime::ui::RuntimeGlyphAtlas>(
                runtime_ui_font_primary_, runtime_ui_font_fallback_, 1024, 8);
        runtime_ui_font_project_uuid_ = project_context_.project_uuid;
        runtime_ui_validation_visual_ =
            std::getenv("NEXUS_VALIDATE_UI_OVERLAY") != nullptr;
    }
    create_command_buffers();
    create_sync_objects();
#ifndef NEXUS_STANDALONE_RENDERER
    nexus::core::startup::report("Initializing fonts and editor interface");
    imgui_layer_.init(
        window_, context_, swapchain_, editor_runtime_context_, project_context_,
        project_lifecycle);
    // init establishes ProjectContext and clears old command scope. Bind the
    // authoring Scene afterwards so startup commands have a valid document ID
    // and Generation rather than being locked by an empty scope.
    imgui_layer_.set_scene(&scene_, editor_scene_path);
    imgui_layer_.restore_editor_session();
    nexus::core::startup::report("Preparing first frame");
    using namespace nexus::editor::preview;
    texture_preview_gpu_=std::make_unique<TexturePreviewGpuBridge>(PreviewGpuBackend{
        [this](AssetPreviewCpuResult result,std::string& error)->PreviewGpuUpload {
            if(result.rgba8_pixels.size()!=size_t(result.width)*result.height*4 ||
               !result.width || !result.height) {error="Invalid preview RGBA8 payload";return {};}
            nexus::assets::TextureAsset asset;
            asset.handle.uuid=result.key.asset_uuid;
            asset.name="TexturePreview:"+result.key.asset_uuid;
            asset.width=result.width;asset.height=result.height;
            const auto metadata=std::dynamic_pointer_cast<const TexturePreviewMetadata>(result.render_payload);
            asset.color_space=metadata?metadata->color_space:nexus::assets::ColorSpace::Linear;
            asset.format=asset.color_space==nexus::assets::ColorSpace::Srgb?
                nexus::assets::PixelFormat::Rgba8Srgb:nexus::assets::PixelFormat::Rgba8Unorm;
            asset.sampler.address_u=asset.sampler.address_v=nexus::assets::TextureAddressMode::ClampToEdge;
            asset.data=std::move(result.rgba8_pixels);
            asset.mip_levels.push_back({asset.width,asset.height,1,0,0,0,asset.data.size()});
            auto texture=std::make_shared<nexus::rhi::vulkan::GpuTexture>();
            auto ticket=texture->enqueue_upload(context_->physical_device(),context_->device(),*gpu_upload_queue_,asset,&error);
            if(!ticket) return {};
            return {texture,[ticket]{return ticket->complete();},[ticket]{return ticket->failed();},
                ticket,[ticket]{return ticket->timeline_value();}};
        },
        [this](const std::shared_ptr<void>& resource) {
            const auto texture=std::static_pointer_cast<nexus::rhi::vulkan::GpuTexture>(resource);
            return imgui_layer_.register_preview_texture(texture->sampler(),texture->image_view());
        },
        [this](uint64_t descriptor){imgui_layer_.remove_preview_texture(descriptor);},
        [](const AssetPreviewKey& key,uint64_t generation,size_t bytes,uint64_t timeline,
            std::string_view event,std::string_view detail) {
            NEXUS_TRACE("AssetPreview GPU {} Project={} Asset={} RequestGeneration={} "
                "ArtifactGeneration={} Bytes={} TimelineTarget={} (0=shared Fence batch) Detail={}",
                event,key.project_uuid,key.asset_uuid,generation,key.artifact_generation,bytes,timeline,detail);
        }
    });
    imgui_layer_.set_asset_preview_gpu_consumer([this](AssetPreviewCpuResult result) {
        auto* service=imgui_layer_.asset_preview_session().service();
        if(result.key.preview_type==AssetPreviewType::Model){model_preview_requests_.emplace_back(std::move(result),service?service->gpu_session_id():0);return;}
        texture_preview_gpu_->enqueue(std::move(result),service?service->gpu_session_id():0);
    });
    imgui_layer_.set_asset_preview_bridge({},[this](AssetPreviewHandle handle) {
        if(handle.id&(uint64_t{1}<<63))for(auto& ticket:model_preview_tickets_)
            if(ticket.handle==handle && ticket.published && !ticket.retired){
                ticket.last_use=std::max(ticket.last_use,gpu_cache_epoch_);
                model_preview_gpu_->mark_used(handle,gpu_cache_epoch_);return ticket.descriptor;
            }
        return texture_preview_gpu_?texture_preview_gpu_->resolve(handle,gpu_cache_epoch_):0;
    },0);
    model_preview_gpu_=std::make_unique<nexus::rhi::vulkan::preview::VulkanAssetPreviewRenderer>();
    model_preview_gpu_->initialize(context_->physical_device(),context_->device());
    const auto load_preview_shader=[&](const char* name){
        auto bytes=read_file((editor_runtime_context_.shader_root/name).string());
        if(bytes.size()%4)throw std::runtime_error("Invalid Model Preview shader size");
        std::vector<uint32_t> words(bytes.size()/4);std::memcpy(words.data(),bytes.data(),bytes.size());return words;
    };
    try{model_preview_vertex_shader_=load_preview_shader("asset_preview_model.vert.spv");
        model_preview_fragment_shader_=load_preview_shader("asset_preview_model.frag.spv");}
    catch(const std::exception& error){NEXUS_TRACE("ModelPreview shader unavailable: {}",error.what());}
    if (!performance_baseline_enabled_) {
        if (const auto camera = imgui_layer_.restored_scene_camera()) {
            editor_camera_.set_pose(
                glm::vec3(
                    camera->position[0], camera->position[1],
                    camera->position[2]),
                camera->yaw_radians,
                camera->pitch_radians);
        }
    }
    imgui_layer_.set_scene_texture(
        offscreen_render_target_.sampler(),
        offscreen_render_target_.color_image_view(),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    imgui_layer_.set_game_texture(
        game_render_target_.sampler(),
        game_render_target_.color_image_view(),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
#else
    create_player_present_resources();
    NEXUS_INFO("Player Vulkan renderer initialized: packaged Scene, streaming, shadows and Runtime UI; no ImGui.");
#endif
}

void VulkanRenderer::begin_project_close() {
    if (project_closing_ || shutting_down_) return;
    project_closing_ = true;
    runtime_ui_visuals_.clear();
    runtime_ui_layout_.invalidate();
    runtime_ui_text_cache_.clear();
    shutdown_ui_requested_ = true;
#ifndef NEXUS_STANDALONE_RENDERER
    imgui_layer_.begin_project_close();
#endif

    if (gpu_upload_queue_) gpu_upload_queue_->begin_shutdown();
    texture_system_.begin_shutdown();
    for (auto& pending : pending_asset_loads_) {
        if (pending && pending->job) pending->job->cancel();
    }
    for (auto& pending : pending_model_uploads_) {
        if (!pending) continue;
        pending->cancelled = true;
        pending->error = "ProjectClosing";
    }
    const auto close_texture_statistics = texture_system_.statistics();
    NEXUS_TRACE(
        "Project close started: new Import, Chunk, Texture and GPU Upload "
        "requests are disabled; PendingAssetLoads={} PendingModelUploads={} "
        "PendingTextureUploads={} RuntimeOwners={} CacheWarmOwners={}",
        pending_asset_loads_.size(), pending_model_uploads_.size(),
        close_texture_statistics.pending_uploads,
        model_runtime_resource_references_.owner_count(
            ModelRuntimeReferenceClass::Instance),
        model_runtime_resource_references_.owner_count(
            ModelRuntimeReferenceClass::CacheWarm));
}

void VulkanRenderer::wait_for_project_close() {
    if (!project_closing_) begin_project_close();
    if (!gpu_upload_queue_) return;
    const auto drain = gpu_upload_queue_->drain();
    if (!drain.success) {
        NEXUS_ERROR("Project close GPU Upload drain failed: {}", drain.error);
    } else {
        NEXUS_INFO(
            "Project close GPU Upload drain completed: timeline={} "
            "waitMs={:.3f}",
            gpu_upload_queue_->statistics().timeline_value,
            gpu_upload_queue_->statistics().fence_or_timeline_wait_milliseconds);
    }
}

void VulkanRenderer::cleanup() {
#ifdef NEXUS_STANDALONE_RENDERER
    const auto texture_summary = texture_system_.statistics();
    NEXUS_INFO("Player render summary: Frames={} ModelDrawCalls={} UiDrawCalls={} TextureGpuEntries={} PendingTextureUploads={}",
        player_presented_frames_, player_model_draw_calls_, player_ui_draw_calls_,
        texture_summary.gpu_cache_entries, texture_summary.pending_uploads);
#endif
    if (shutting_down_) return;
    begin_project_close();
    shutting_down_ = true;
    VkDevice device = context_->device();
    for (auto& pending : pending_asset_loads_) {
        if (pending && pending->job) pending->job->cancel();
    }
    pending_asset_loads_.clear();
    texture_system_.begin_shutdown();
    if (chunk_upload_scheduler_) {
        chunk_upload_scheduler_->shutdown();
    } else if (gpu_upload_queue_) {
        const auto drain = gpu_upload_queue_->drain();
        if (!drain.success)
            NEXUS_ERROR("Renderer upload drain failed: {}", drain.error);
    }
    chunk_upload_scheduler_.reset();
    pending_model_uploads_.clear();
    pending_first_frames_.clear();
    const VkResult preview_shutdown_completion=vkDeviceWaitIdle(device);
#ifndef NEXUS_STANDALONE_RENDERER
    NEXUS_TRACE("AssetPreview Shutdown GPU barrier Result={} ModelTickets={} QueuedModelRequests={} PreviewOwners={}",
        static_cast<int>(preview_shutdown_completion),model_preview_tickets_.size(),model_preview_requests_.size(),
        model_runtime_resource_references_.owner_count(ModelRuntimeReferenceClass::Preview));
    if(model_preview_gpu_) {
        for(auto& ticket:model_preview_tickets_) {
            if(ticket.descriptor)imgui_layer_.remove_preview_texture(ticket.descriptor);
            model_runtime_resource_references_.remove_owner(ModelRuntimeReferenceClass::Preview,"preview-"+std::to_string(ticket.handle.id));
        }
        model_preview_tickets_.clear();model_preview_requests_.clear();model_preview_gpu_->shutdown(true);model_preview_gpu_.reset();
    }
    if(texture_preview_gpu_) {
        texture_preview_gpu_->shutdown_after_gpu_idle();
        texture_preview_gpu_.reset();
    }
    NEXUS_TRACE("AssetPreview Shutdown resources released before ImGui/Device: ModelTickets={} QueuedModelRequests={} PreviewOwners={}",
        model_preview_tickets_.size(),model_preview_requests_.size(),
        model_runtime_resource_references_.owner_count(ModelRuntimeReferenceClass::Preview));
#endif
    directional_shadow_system_.shutdown(true);

    for (VkFence fence : in_flight_fences_) {
        if (fence != VK_NULL_HANDLE) {
            vkDestroyFence(device, fence, nullptr);
        }
    }
    in_flight_fences_.clear();
    images_in_flight_.clear();

    cleanup_render_finished_semaphores();

    for (VkSemaphore semaphore : image_available_semaphores_) {
        if (semaphore != VK_NULL_HANDLE) {
            vkDestroySemaphore(device, semaphore, nullptr);
        }
    }
    image_available_semaphores_.clear();

    free_command_buffers();
#ifndef NEXUS_STANDALONE_RENDERER
    imgui_layer_.update_session_scene_camera(
        editor_camera_.position(), editor_camera_.yaw_radians(),
        editor_camera_.pitch_radians());
    imgui_layer_.cleanup();
#endif
    model_draw_pass_.cleanup();
    runtime_ui_render_pass_.cleanup();
    runtime_ui_visuals_.clear();
    runtime_ui_glyph_atlas_.reset();
    runtime_ui_text_cache_.clear();
    runtime_ui_font_assets_.clear();
    runtime_ui_font_project_uuid_.clear();
    runtime_ui_font_primary_.reset();
    runtime_ui_font_fallback_.reset();
    runtime_ui_layout_.invalidate();
    game_hiz_.cleanup();
    scene_hiz_.cleanup();
    game_render_target_.cleanup();
    offscreen_render_target_.cleanup();
    cleanup_graphics_pipeline();
    cleanup_descriptor_pool();
    cleanup_uniform_buffers();
    texture_system_.shutdown();
    visibility_system_.shutdown();
#ifdef NEXUS_STANDALONE_RENDERER
    // Runtime ModelInstances own GpuMesh references. Drop them before the
    // cache releases its final references, while the page pool still exists.
    scene_.set_model_instance_deletion_observer({});
    scene_.cleanup();
    const auto remaining_meshes = gpu_mesh_cache_.statistics();
    NEXUS_TRACE("Player GPU cleanup before mesh cache clear: Active={} Retired={} ExternalReferences={}",
        remaining_meshes.active_entries, remaining_meshes.retired_entries,
        remaining_meshes.reference_count);
#endif
    gpu_mesh_cache_.clear();
    model_runtime_resource_references_.clear();
    instance_reference_collections_.clear();
    pending_reference_collections_.clear();
    submitted_reference_versions_.clear();
    submitted_reference_collection_.reset();
    warm_mesh_reference_generation_ = warm_texture_reference_generation_ = 0;
    warm_mesh_reference_owners_.clear();
    warm_texture_reference_owners_.clear();
#ifndef NEXUS_STANDALONE_RENDERER
    scene_.cleanup();
#else
    cleanup_player_present_resources();
#endif
    if (!gpu_buffer_page_pool_.shutdown()) {
        const auto pages = gpu_buffer_page_pool_.statistics();
        NEXUS_ERROR(
            "Vulkan Buffer Page Pool shutdown rejected: "
            "active Range, Pending Upload or GPU use remains; "
            "Pages={} Allocations={} UsedBytes={}",
            pages.page_count, pages.allocation_count, pages.used_bytes);
    }
    if (gpu_upload_queue_) {
        gpu_upload_queue_->shutdown();
        gpu_upload_queue_.reset();
    }

    if (descriptor_set_layout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device, descriptor_set_layout_, nullptr);
        descriptor_set_layout_ = VK_NULL_HANDLE;
    }
    if (command_pool_ != VK_NULL_HANDLE) {
        vkDestroyCommandPool(device, command_pool_, nullptr);
        command_pool_ = VK_NULL_HANDLE;
    }
}

void VulkanRenderer::draw_frame(bool& framebuffer_resized) {
    if (shutting_down_ || is_drawing_) {
        return;
    }

    DrawingScope drawing_scope(is_drawing_);
    fd::Scope frame_tail(fd::Stage::Tail);
#ifndef NEXUS_STANDALONE_RENDERER
    if (window_ != nullptr && glfwWindowShouldClose(window_)) {
        if (!imgui_layer_.request_close())
            glfwSetWindowShouldClose(window_, GLFW_FALSE);
    }
#endif
    visibility_system_.begin_render_frame();
    previous_frame_draw_calls_ = frame_draw_calls_;
    frame_draw_calls_ = 0;
    scene_frame_draw_calls_ = 0;
    scene_visible_chunks_ = 0;
    scene_frame_rendered_ = false;

    VkDevice device = context_->device();
    VkFence current_fence = in_flight_fences_[current_frame_];
    VkSemaphore image_available_semaphore =
        image_available_semaphores_[current_frame_];

    fd::Scope gpu_wait(fd::Stage::GpuWait);
    check_vk(vkWaitForFences(device, 1, &current_fence, VK_TRUE, UINT64_MAX),
        "Failed to wait for in-flight fence");
    gpu_wait.finish();
    preview_completed_frame_=std::max(preview_completed_frame_,preview_fence_frames_[current_frame_]);
    {
        fd::Scope reference_profile(fd::Stage::InFlightReferences);
        model_runtime_resource_references_.remove_owner(
            ModelRuntimeReferenceClass::RendererInFlight,
            "frame:" + std::to_string(current_frame_));
    }
    ++gpu_cache_epoch_;
    // Shadow resolution changes are staged and committed only after a full
    // replacement exists. Old descriptor/image state remains retired for the
    // in-flight frame window; no vkDeviceWaitIdle is used for resizing.
    const std::uint32_t requested_shadow_resolution =
        scene_.extract_render_data().directional_light.shadow_resolution;
    const auto shadow_request =
        directional_shadow_system_.request_resolution(
            requested_shadow_resolution);
    if (shadow_request.status == nexus::rhi::vulkan::
            ShadowMapResourceStatus::Success) {
        const auto shadow_commit =
            directional_shadow_system_.commit_pending(gpu_cache_epoch_);
        if (!shadow_commit.success()) {
            NEXUS_WARN(
                "Directional shadows disabled after resource resize: {}",
                shadow_commit.diagnostic);
        }
    }
    directional_shadow_system_.collect_retired(
        gpu_cache_epoch_ > kMaxFramesInFlight
            ? gpu_cache_epoch_ - kMaxFramesInFlight
            : 0);
    {
        fd::Scope cleanup_profile(fd::Stage::ResourceCleanup);
        process_runtime_resource_cleanup();
    }
    fd::Scope texture_profile(fd::Stage::TextureMaintenance);
    scene_.asset_manager().cpu_asset_cache().set_current_frame(
        gpu_cache_epoch_);
    const uint64_t texture_lifetime_generation =
        scene_.lifetime_generation();
    texture_system_.notify_scene_changed(
        texture_lifetime_generation);
    const uint64_t registry_generation =
        scene_.asset_manager().artifact_registry_generation();
    if (registry_generation != processed_artifact_registry_generation_) {
        for (const auto& change :
             scene_.asset_manager().last_artifact_registry_changes()) {
            if (change.type !=
                    nexus::assets::AssetRegistryChangeType::Removed &&
                change.type !=
                    nexus::assets::AssetRegistryChangeType::Modified &&
                !change.content_modified) {
                continue;
            }
            const std::string uuid = change.uuid();
            gpu_mesh_cache_.invalidate(uuid, gpu_cache_epoch_);
            if (uuid != "texture:white")
                texture_system_.invalidate(
                    uuid,
                    "Texture upload cancelled because the Asset changed");
        }
        processed_artifact_registry_generation_ = registry_generation;
    }
    texture_system_.begin_frame(gpu_cache_epoch_);
    if (gpu_cache_epoch_ % 300 == 0)
        log_residency_statistics();
    texture_profile.finish();
    if (!project_closing_) {
        fd::Scope asset_profile(fd::Stage::AssetCommit);
        process_asset_load_jobs();
        asset_profile.finish();
        fd::Scope upload_profile(fd::Stage::UploadMaintenance);
        process_model_uploads();
    }
    ensure_primitive_gpu_resources();

    if (framebuffer_resized) {
        framebuffer_resized = false;
        recreate_swapchain();
        return;
    }

#ifndef NEXUS_STANDALONE_RENDERER
    resize_offscreen_render_target_if_needed();
    resize_game_render_target_if_needed();

#endif
    uint32_t image_index = 0;
    fd::Scope acquire_profile(fd::Stage::GpuWait);
    VkResult acquire_result = vkAcquireNextImageKHR(
        device,
        swapchain_->swapchain(),
        UINT64_MAX,
        image_available_semaphore,
        VK_NULL_HANDLE,
        &image_index);
    acquire_profile.finish();

    if (acquire_result == VK_ERROR_OUT_OF_DATE_KHR) {
        NEXUS_INFO("vkAcquireNextImageKHR returned {}; recreating swapchain",
            vk_result_to_string(acquire_result));
        recreate_swapchain();
        return;
    }

    if (acquire_result == VK_SUBOPTIMAL_KHR) {
#ifndef NEXUS_STANDALONE_RENDERER
        NEXUS_INFO("vkAcquireNextImageKHR returned {}; recreating swapchain",
            vk_result_to_string(acquire_result));
        recreate_swapchain();
        return;
#else
        // The acquire semaphore is already signalled: consume it by submitting
        // this image before rebuilding, rather than reusing a signalled semaphore.
        framebuffer_resized = true;
#endif
    }

    if (acquire_result != VK_SUCCESS && acquire_result != VK_SUBOPTIMAL_KHR) {
        NEXUS_ERROR("vkAcquireNextImageKHR failed: {}", vk_result_to_string(acquire_result));
        throw std::runtime_error("Failed to acquire Vulkan swapchain image");
    }

    if (images_in_flight_[image_index] != VK_NULL_HANDLE) {
        fd::Scope image_wait_profile(fd::Stage::GpuWait);
        check_vk(vkWaitForFences(
            device,
            1,
            &images_in_flight_[image_index],
            VK_TRUE,
            UINT64_MAX),
            "Failed to wait for swapchain image in-flight fence");
    }

    VkSemaphore render_finished_semaphore =
        render_finished_semaphores_[image_index];

    check_vk(vkResetFences(device, 1, &current_fence),
        "Failed to reset in-flight fence");
    images_in_flight_[image_index] = current_fence;

    check_vk(vkResetCommandBuffer(command_buffers_[image_index], 0),
        "Failed to reset Vulkan command buffer");

    double current_time = glfwGetTime();
    if (last_frame_time_ == 0.0) {
        last_frame_time_ = current_time;
    }
    float delta_time = static_cast<float>(current_time - last_frame_time_);
    last_frame_time_ = current_time;
#ifndef NEXUS_STANDALONE_RENDERER
    hi_z_requested_ = imgui_layer_.hi_z_occlusion_enabled();
#endif
    if (hi_z_requested_ != previous_hi_z_requested_) {
        previous_hi_z_requested_ = hi_z_requested_;
        hi_z_benchmark_warmup_frames_ = 30;
        if (hi_z_requested_) {
            scene_hiz_.invalidate();
            game_hiz_.invalidate();
        }
        visibility_system_.invalidate_depth_history();
        NEXUS_INFO(
            "Hi-Z benchmark mode changed: {} (30 warm-up frames)",
            hi_z_requested_ ? "Enabled" : "Disabled");
    }

#ifndef NEXUS_STANDALONE_RENDERER
    std::optional<glm::vec3> focus_position = imgui_layer_.scene_focus_position();
    const bool scene_camera_input_enabled =
        imgui_layer_.is_scene_viewport_hovered() &&
        !imgui_layer_.is_scene_camera_input_blocked();

    if (!performance_baseline_enabled_) {
        editor_camera_.update(
            window_,
            scene_camera_input_enabled,
            delta_time,
            scene_camera_input_enabled
                ? imgui_layer_.scene_viewport_mouse_wheel_delta() : 0.0f,
            imgui_layer_.is_scene_hand_tool_active(),
            imgui_layer_.scene_focus_requested(),
            focus_position ? &(*focus_position) : nullptr,
            imgui_layer_.scene_focus_radius());
    }

    VkExtent2D scene_extent = offscreen_render_target_.extent();
    imgui_layer_.set_scene_camera_speed(editor_camera_.fly_speed());
    float scene_aspect_ratio =
        static_cast<float>(scene_extent.width) / static_cast<float>(scene_extent.height);
    imgui_layer_.set_scene_camera_matrices(
        editor_camera_.view_matrix(),
        editor_camera_.projection_matrix(scene_aspect_ratio));

#endif
    {
        fd::Scope scene_profile(fd::Stage::SceneUpdate);
        update_uniform_buffer(image_index, delta_time);
    }
    fd::Scope editor_profile(fd::Stage::EditorUi);
#ifndef NEXUS_STANDALONE_RENDERER
    publish_editor_background_tasks(delta_time);
    imgui_layer_.set_view_texture_sizes(
        ImVec2(static_cast<float>(offscreen_render_target_.extent().width),
               static_cast<float>(offscreen_render_target_.extent().height)),
        ImVec2(static_cast<float>(game_render_target_.extent().width),
               static_cast<float>(game_render_target_.extent().height)));
    imgui_layer_.begin_frame();
    pump_model_previews();
    if(texture_preview_gpu_) {
        auto& previews=imgui_layer_.asset_preview_session();
        texture_preview_gpu_->pump(previews.service(),previews.service()?previews.service()->gpu_session_id():0,preview_completed_frame_);
    }
    if (const auto restored =
            imgui_layer_.take_scene_restore_notification()) {
        scene_hiz_.invalidate();
        game_hiz_.invalidate();
        visibility_system_.invalidate_depth_history();
        const auto texture_statistics = texture_system_.statistics();
        NEXUS_TRACE(
            "Renderer accepted Scene restore Scene='{}' RuntimeEpoch={} "
            "RenderGeneration={} TransformGeneration={} "
            "MaterialGeneration={} ResidencyGeneration={} "
            "PendingAssetLoads={} PendingModelUploads={} "
            "PendingTextureUploads={} RuntimeInstanceOwners={} "
            "RuntimePendingOwners={}",
            restored->scene_identity.value,
            restored->runtime_epoch.value(),
            restored->render_generation.value(),
            restored->transform_generation,
            restored->material_generation,
            restored->residency_generation,
            pending_asset_loads_.size(), pending_model_uploads_.size(),
            texture_statistics.pending_uploads,
            model_runtime_resource_references_.owner_count(
                ModelRuntimeReferenceClass::Instance),
            model_runtime_resource_references_.owner_count(
                ModelRuntimeReferenceClass::PendingUpload));
    }
#endif
    if (!project_closing_) {
#ifndef NEXUS_STANDALONE_RENDERER
        if (const auto model_path = imgui_layer_.take_pending_model_drop()) {
            instantiate_project_model(*model_path);
        }
#endif
        for (const Scene::PendingModelInstance& pending :
             scene_.take_pending_model_instances()) {
            if (!instantiate_artifact_model(
                    pending.model_ref,
                    pending.transform,
                    pending.name,
                    pending.active,
                    pending.game_object_id,
                    pending.parent_id,
                    pending.transform_is_local,
                    pending.runtime_generation)) {
                scene_.mark_model_missing(pending);
            }
        }
    }
#ifndef NEXUS_STANDALONE_RENDERER
    imgui_layer_.end_frame();
    if (window_ != nullptr && imgui_layer_.take_close_confirmed())
        glfwSetWindowShouldClose(window_, GLFW_TRUE);
#endif
    editor_profile.finish();
    {
        fd::Scope reference_profile(fd::Stage::References);
        sync_runtime_resource_references();
    }
    {
        fd::Scope record_profile(fd::Stage::CommandRecord);
        record_command_buffer(command_buffers_[image_index], image_index);
    }
    {
        fd::Scope reference_profile(fd::Stage::References);
        retain_renderer_in_flight_references(current_frame_);
    }

    VkSemaphore wait_semaphores[] = {
        image_available_semaphore
    };
    VkPipelineStageFlags wait_stages[] = {
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
    };
    VkSemaphore signal_semaphores[] = {
        render_finished_semaphore
    };

    VkSubmitInfo submit_info{};
    submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit_info.waitSemaphoreCount = 1;
    submit_info.pWaitSemaphores = wait_semaphores;
    submit_info.pWaitDstStageMask = wait_stages;
    submit_info.commandBufferCount = 1;
    submit_info.pCommandBuffers = &command_buffers_[image_index];
    submit_info.signalSemaphoreCount = 1;
    submit_info.pSignalSemaphores = signal_semaphores;

    fd::Scope submit_profile(fd::Stage::SubmitPresent);
    check_vk(vkQueueSubmit(
        context_->graphics_queue(), 1, &submit_info, current_fence),
        "Failed to submit Vulkan draw command buffer");
    preview_fence_frames_[current_frame_]=gpu_cache_epoch_;

    VkSwapchainKHR swapchains[] = {
        swapchain_->swapchain()
    };

    VkPresentInfoKHR present_info{};
    present_info.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    present_info.waitSemaphoreCount = 1;
    present_info.pWaitSemaphores = signal_semaphores;
    present_info.swapchainCount = 1;
    present_info.pSwapchains = swapchains;
    present_info.pImageIndices = &image_index;

    VkResult present_result =
        vkQueuePresentKHR(context_->present_queue(), &present_info);
    submit_profile.finish();

    if (present_result == VK_ERROR_OUT_OF_DATE_KHR ||
        present_result == VK_SUBOPTIMAL_KHR ||
        framebuffer_resized) {
        NEXUS_INFO("vkQueuePresentKHR returned {}; framebuffer_resized={}",
            vk_result_to_string(present_result),
            framebuffer_resized);
        framebuffer_resized = false;
        recreate_swapchain();
        return;
    }

    if (present_result != VK_SUCCESS) {
        NEXUS_ERROR("vkQueuePresentKHR failed: {}", vk_result_to_string(present_result));
        throw std::runtime_error("Failed to present Vulkan swapchain image");
    }
#ifndef NEXUS_STANDALONE_RENDERER
    if (nexus::core::startup::pending() && ++startup_presented_frames_ >= 2) {
        // The first UI frame establishes dock/viewport sizes. Present the next
        // complete frame while hidden, then drain that one-time startup work.
        check_vk(vkQueueWaitIdle(context_->graphics_queue()), "Cannot complete Editor startup frame");
        check_vk(vkQueueWaitIdle(context_->present_queue()), "Cannot complete Editor startup presentation");
        glfwShowWindow(window_);
        glfwFocusWindow(window_);
        nexus::core::startup::report("Ready", "ready");
        NEXUS_INFO("Editor startup ready: first frame prepared and window shown");
    }
#else
    ++player_presented_frames_;
    player_model_draw_calls_ += frame_draw_calls_;
#endif
    finish_performance_baselines(delta_time);

    current_frame_ = (current_frame_ + 1) % kMaxFramesInFlight;

    visibility_system_.finish_render_frame(
        kEnableAutomaticModelLod,
        kEnableMeshletVisibility,
        hi_z_requested_);
    update_model_delete_performance(delta_time);

    if (hi_z_benchmark_warmup_frames_ > 0) {
        --hi_z_benchmark_warmup_frames_;
    } else if (delta_time > 0.0f && delta_time < 1.0f) {
        HiZBenchmarkAccumulator& samples =
            hi_z_requested_ ? hi_z_on_samples_ : hi_z_off_samples_;
        samples.seconds += delta_time;
        ++samples.frames;
        samples.draw_calls += frame_draw_calls_;
        if (samples.seconds >= 5.0) {
            HiZBenchmarkResult result;
            result.fps = samples.frames / samples.seconds;
            result.frame_milliseconds =
                samples.seconds * 1000.0 / samples.frames;
            result.draw_calls =
                static_cast<double>(samples.draw_calls) / samples.frames;
            if (hi_z_requested_) hi_z_on_result_ = result;
            else hi_z_off_result_ = result;
            NEXUS_INFO(
                "Hi-Z Benchmark [{}]: samples={}, FPS={:.2f}, "
                "Frame={:.3f} ms, DrawCalls/frame={:.2f}",
                hi_z_requested_ ? "Enabled" : "Disabled",
                samples.frames,
                result.fps,
                result.frame_milliseconds,
                result.draw_calls);























            samples = {};
            if (hi_z_off_result_ && hi_z_on_result_) {
                const double fps_change =
                    (hi_z_on_result_->fps / hi_z_off_result_->fps - 1.0) *
                    100.0;
                const double draw_change =
                    (hi_z_on_result_->draw_calls /
                        std::max(hi_z_off_result_->draw_calls, 0.001) -
                     1.0) * 100.0;
                NEXUS_INFO(
                    "Hi-Z Benchmark [Comparison]: FPS {:+.2f}%, "
                    "DrawCalls {:+.2f}% | Off {:.2f} FPS/{:.2f} draws, "
                    "On {:.2f} FPS/{:.2f} draws",
                    fps_change,
                    draw_change,
                    hi_z_off_result_->fps,
                    hi_z_off_result_->draw_calls,
                    hi_z_on_result_->fps,
                    hi_z_on_result_->draw_calls);

            }
        }
    }
}















bool VulkanRenderer::instantiate_project_model(
    const std::filesystem::path& source_path) {
    if (shutting_down_) return false;
    nexus::assets::ModelSourceMeta source_meta;
    std::string metadata_error;
    const std::filesystem::path meta_path =
        nexus::assets::model_meta_path(source_path);
    if (!nexus::assets::load_model_source_meta(
            meta_path,
            source_meta,
            &metadata_error)) {
        NEXUS_ERROR(
            "Cannot instantiate Project model '{}': Model .meta is "
            "missing or invalid: {}. Use Reimport to rebuild Artifacts.",
            source_path.string(),
            metadata_error);
        return false;
    }
    if (source_meta.model_artifact_uuid.empty()) {
        NEXUS_ERROR(
            "Cannot instantiate Project model '{}': Model .meta has no "
            "Model Artifact UUID. Use Reimport to rebuild Artifacts.",
            source_path.string());
        return false;
    }

    AssetHandle model_ref;
    model_ref.uuid = source_meta.model_artifact_uuid;
    return instantiate_artifact_model(
        model_ref,
        Transform{},
        nexus::core::path_to_utf8(source_path.stem()),
        true);
}

bool VulkanRenderer::instantiate_artifact_model(
    const AssetHandle& model_ref,
    const Transform& transform,
    const std::string& instance_name,
    bool active,
    GameObjectId game_object_id,
    GameObjectId parent_id,
    bool transform_is_local,
    uint64_t runtime_generation) {
    if (shutting_down_ || project_closing_) return false;
    const std::filesystem::path artifact_root =
        project_context_.artifact_root();
    const auto& registry = scene_.asset_manager().artifact_registry();
    const auto model_relative_path =
        registry.relative_path_for_uuid(model_ref.uuid);
    if (!model_relative_path) {
        NEXUS_ERROR(
            "Missing Asset: type=Model uuid='{}' object='{}' fallback=None",
            model_ref.uuid,
            instance_name);
        return false;
    }

    // RuntimeDetached describes instances which existed when deletion was
    // requested; it must not permanently blacklist the Model Asset UUID.
    // A later explicit instantiate request creates a new lifetime and is
    // allowed to reuse the CPU/GPU warm cache.
    runtime_detached_model_uuids_.erase(model_ref.uuid);

    nexus::assets::ModelAssetLoadRequest request;
    request.model_uuid = model_ref.uuid;
    request.model_artifact_path =
        std::filesystem::path(artifact_root) / *model_relative_path;
    request.registry_generation =
        scene_.asset_manager().artifact_registry_generation();
    for (const auto& entry : registry.entries()) {
        request.artifact_paths.emplace(
            entry.handle.uuid,
            std::filesystem::path(artifact_root) / entry.relative_path);
    }

    auto pending = std::make_unique<PendingAssetLoad>();
    pending->job = std::make_unique<nexus::assets::AssetLoadJob>();
    pending->model_ref = model_ref;
    pending->transform = transform;
    pending->instance_name = instance_name;
    pending->active = active;
    pending->game_object_id = std::move(game_object_id);
    pending->parent_id = std::move(parent_id);
    pending->transform_is_local = transform_is_local;
    pending->registry_generation = request.registry_generation;
    pending->runtime_generation = runtime_generation;
    pending->project_uuid = project_context_.project_uuid;
    pending->scene_generation = scene_.lifetime_generation();
    pending->request_identity = model_async_request_identity(
        project_context_.project_uuid, scene_, pending->game_object_id,
        pending->model_ref.uuid, pending->runtime_generation);
    pending->queued_at = std::chrono::steady_clock::now();
    std::string start_error;
    if (!pending->job->start_model(
            scene_.asset_manager().cpu_asset_cache(),
            std::move(request),
            &start_error)) {
        NEXUS_ERROR(
            "Cannot queue Model Artifact load uuid='{}': {}",
            model_ref.uuid,
            start_error);
        return false;
    }
    NEXUS_INFO(
        "Model Artifact background load queued: uuid='{}' object='{}' "
        "registryGeneration={}",
        model_ref.uuid,
        instance_name,
        pending->registry_generation);
    pending_asset_loads_.push_back(std::move(pending));
    return true;
}

bool VulkanRenderer::commit_artifact_model(
    const AssetHandle& model_ref,
    const Transform& transform,
    const std::string& instance_name,
    bool active,
    GameObjectId game_object_id,
    GameObjectId parent_id,
    bool transform_is_local,
    uint64_t runtime_generation,
    const nexus::assets::ModelAssetLoadResult* loaded_result,
    std::chrono::steady_clock::time_point asset_load_queued_at) {
    if (shutting_down_ || project_closing_) return false;
    const std::filesystem::path artifact_root =
        project_context_.artifact_root();
    const auto total_begin = std::chrono::steady_clock::now();
    double artifact_read_milliseconds = 0.0;
    uint64_t uploaded_bytes = 0;
    const nexus::assets::AssetRegistry& registry =
        scene_.asset_manager().artifact_registry();
    const auto model_relative_path =
        registry.relative_path_for_uuid(model_ref.uuid);
    if (!model_relative_path) {
        NEXUS_ERROR(
            "Missing Asset: type=Model uuid='{}' object='{}' fallback=None",
            model_ref.uuid,
            instance_name);
        return false;
    }
    runtime_detached_model_uuids_.erase(model_ref.uuid);

    const std::filesystem::path model_artifact_path =
        std::filesystem::path(artifact_root) / *model_relative_path;
    nexus::assets::ArtifactLoadStatistics artifact_statistics;
    std::string read_error;
    auto read_begin = std::chrono::steady_clock::now();
    bool model_cache_hit = loaded_result
        ? loaded_result->cache_hit
        : false;
    auto model = loaded_result
        ? loaded_result->model
        : scene_.asset_manager().load_cpu_model_asset(
            model_artifact_path,
            &artifact_statistics,
            &model_cache_hit,
            &read_error);
    if (loaded_result) artifact_statistics = loaded_result->statistics;
    if (!model) {
        NEXUS_ERROR(
            "Cannot load Model Artifact uuid='{}': {}",
            model_ref.uuid,
            read_error);
        return false;
    }
    artifact_read_milliseconds +=
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - read_begin).count();

    auto pending = std::make_unique<PendingModelUpload>();
    pending->create_info.model = model;
    pending->create_info.transform = transform;
    pending->create_info.active = active;
    pending->create_info.game_object_id =
        std::move(game_object_id);
    pending->create_info.parent_id = std::move(parent_id);
    pending->create_info.transform_is_local =
        transform_is_local;
    pending->display_name = instance_name;
    pending->source_label = model_ref.uuid;
    pending->model_ref = model_ref;
    pending->restore = true;
    pending->runtime_generation = runtime_generation;
    pending->project_uuid = project_context_.project_uuid;
    pending->scene_generation = scene_.lifetime_generation();
    pending->registry_generation =
        scene_.asset_manager().artifact_registry_generation();
    pending->request_identity = model_async_request_identity(
        project_context_.project_uuid, scene_,
        pending->create_info.game_object_id, pending->model_ref.uuid,
        pending->runtime_generation);
    pending->started_at = total_begin;
    pending->asset_load_queued_at =
        asset_load_queued_at ==
            std::chrono::steady_clock::time_point{}
        ? total_begin
        : asset_load_queued_at;
    pending->queued_at = std::chrono::steady_clock::now();
    pending->gpu_statistics_begin = gpu_upload_queue_->statistics();
    pending->artifact_path = model_artifact_path.string();
    pending->cache_hit = model_cache_hit;
    pending->node_count = static_cast<uint32_t>(model->nodes.size());
    pending->mesh_count = static_cast<uint32_t>(model->mesh_refs.size());
    pending->material_count =
        static_cast<uint32_t>(model->material_refs.size());
    for (const AssetHandle& mesh_ref : model->mesh_refs) {
        const auto relative_path = loaded_result
            ? std::optional<std::filesystem::path>{}
            : registry.relative_path_for_uuid(mesh_ref.uuid);
        if (!loaded_result && !relative_path) {
            NEXUS_ERROR(
                "Missing Asset: type=Mesh uuid='{}' model='{}' fallback=None",
                mesh_ref.uuid,
                instance_name);
            pending->cancelled = true;
            pending->error = "Missing Mesh Artifact uuid='" + mesh_ref.uuid + "'";
            pending_model_uploads_.push_back(std::move(pending));
            return false;
        }
        bool mesh_cache_hit = loaded_result != nullptr;
        read_begin = std::chrono::steady_clock::now();
        std::shared_ptr<nexus::assets::MeshAsset> cpu_mesh;
        if (loaded_result) {
            const auto found = std::find_if(
                loaded_result->meshes.begin(),
                loaded_result->meshes.end(),
                [&mesh_ref](const auto& candidate) {
                    return candidate &&
                        candidate->handle.uuid == mesh_ref.uuid;
                });
            if (found != loaded_result->meshes.end()) cpu_mesh = *found;
        } else {
            cpu_mesh = scene_.asset_manager().load_cpu_mesh_asset(
                std::filesystem::path(artifact_root) / *relative_path,
                &artifact_statistics,
                &mesh_cache_hit,
                &read_error);
        }
        if (!cpu_mesh) {
            NEXUS_ERROR(
                "Cannot load Mesh Artifact uuid='{}': {}",
                mesh_ref.uuid,
                read_error);
            pending->cancelled = true;
            pending->error = read_error;
            pending_model_uploads_.push_back(std::move(pending));
            return false;
        }
        artifact_read_milliseconds +=
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - read_begin).count();
        pending->cache_hit = pending->cache_hit && mesh_cache_hit;
        accumulate_mesh_topology(
            *cpu_mesh,
            pending->chunk_count,
            pending->lod_count,
            pending->meshlet_count);
        pending->vertex_count +=
            cpu_mesh->geometry.vertices.positions.size();
        pending->index_count += cpu_mesh->geometry.indices.size();
        pending->triangle_count +=
            cpu_mesh->geometry.indices.size() / 3;
        const auto& streams = cpu_mesh->geometry.vertices;
        uint64_t mesh_gpu_bytes =
            streams.positions.size() * sizeof(glm::vec3);
        mesh_gpu_bytes += streams.normals.size() * sizeof(glm::vec3);
        mesh_gpu_bytes += streams.tangents.size() * sizeof(glm::vec4);
        mesh_gpu_bytes += streams.texcoord0.size() * sizeof(glm::vec2);
        mesh_gpu_bytes += streams.texcoord1.size() * sizeof(glm::vec2);
        mesh_gpu_bytes += streams.colors0.size() * sizeof(glm::vec4);
        mesh_gpu_bytes += streams.bone_indices.size() * sizeof(glm::uvec4);
        mesh_gpu_bytes += streams.bone_weights.size() * sizeof(glm::vec4);
        mesh_gpu_bytes +=
            cpu_mesh->geometry.indices.size() * sizeof(uint32_t);
        std::string artifact_version =
            std::to_string(nexus::assets::kMeshArtifactFormatVersion);
        if (loaded_result) {
            const auto key = loaded_result->mesh_keys.find(mesh_ref.uuid);
            if (key != loaded_result->mesh_keys.end()) {
                artifact_version =
                    std::to_string(
                        key->second.artifact_format_version) +
                    ":" + key->second.content_hash;
            }
        }
        const nexus::rhi::vulkan::GpuMeshCacheKey gpu_key{
            mesh_ref.uuid,
            artifact_version,
            nexus::rhi::vulkan::kGpuMeshLayoutVersion};
        bool gpu_cache_hit = false;
        auto uploaded = gpu_mesh_cache_.acquire(
            gpu_key,
            mesh_gpu_bytes,
            gpu_cache_epoch_,
            [&]() -> std::shared_ptr<nexus::rhi::vulkan::GpuMesh> {
                auto created =
                    std::make_shared<nexus::rhi::vulkan::GpuMesh>();
                if (!created->enqueue_upload(
                        context_->physical_device(),
                        context_->device(),
                        *gpu_upload_queue_,
                        gpu_buffer_page_pool_,
                        *cpu_mesh,
                        &read_error))
                    return nullptr;
                return created;
            },
            &gpu_cache_hit);
        if (!uploaded) {
            NEXUS_ERROR(
                "Cannot queue Mesh Artifact uuid='{}' for Vulkan upload: {}",
                mesh_ref.uuid,
                read_error);
            pending->cancelled = true;
            pending->error = read_error;
            pending_model_uploads_.push_back(std::move(pending));
            return false;
        }
        if (!gpu_cache_hit)
            uploaded_bytes += uploaded->complete_gpu_payload_bytes();
        pending->create_info.gpu_meshes.emplace(
            mesh_ref.uuid,
            std::move(uploaded));
    }

    if (loaded_result) {
        pending->create_info.materials = loaded_result->materials;
        pending->create_info.textures = loaded_result->textures;
    }
    for (const AssetHandle& material_ref :
         loaded_result
             ? std::vector<AssetHandle>{}
             : model->material_refs) {
        const auto relative_path =
            registry.relative_path_for_uuid(material_ref.uuid);
        if (!relative_path) {
            NEXUS_WARN(
                "Missing Asset: type=Material uuid='{}' model='{}' "
                "fallback='material:default'",
                material_ref.uuid,
                instance_name);
            continue;
        }
        auto material =
            std::make_shared<nexus::assets::MaterialAsset>();
        read_begin = std::chrono::steady_clock::now();
        if (!nexus::assets::ModelArtifactReader::read(
                std::filesystem::path(artifact_root) / *relative_path,
                *material,
                &read_error)) {
            NEXUS_WARN(
                "Cannot load Material Artifact uuid='{}': {}; "
                "using default material",
                material_ref.uuid,
                read_error);
            continue;
        }
        artifact_read_milliseconds +=
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - read_begin).count();
        for (const nexus::assets::MaterialTextureBinding& binding :
             material->textures) {
            const bool already_loaded = std::any_of(
                pending->create_info.textures.begin(),
                pending->create_info.textures.end(),
                [&binding](const auto& texture) {
                    return texture &&
                        texture->handle.uuid == binding.texture_ref.uuid;
                });
            if (already_loaded) continue;
            const auto texture_path =
                registry.relative_path_for_uuid(binding.texture_ref.uuid);
            if (!texture_path) {
                NEXUS_WARN(
                    "Missing Asset: type=Texture uuid='{}' material='{}' "
                    "fallback='texture:white'",
                    binding.texture_ref.uuid,
                    material->name);
                continue;
            }
            auto texture =
                std::make_shared<nexus::assets::TextureAsset>();
            if (!nexus::assets::ModelArtifactReader::read(
                    std::filesystem::path(artifact_root) / *texture_path,
                    *texture,
                    &read_error)) {
                NEXUS_WARN(
                    "Cannot load Texture Artifact uuid='{}': {}; "
                    "using white texture",
                    binding.texture_ref.uuid,
                    read_error);
                continue;
            }
            pending->create_info.textures.push_back(std::move(texture));
        }
        pending->create_info.materials.push_back(std::move(material));
    }

    pending->upload_bytes = uploaded_bytes;
    pending->artifact_file_count =
        1u + pending->mesh_count + pending->material_count +
        static_cast<uint32_t>(pending->create_info.textures.size());
    if (!loaded_result) {
        artifact_statistics.cpu_load_total_milliseconds =
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - total_begin).count();
    }
    pending->cpu_load_milliseconds =
        artifact_statistics.cpu_load_total_milliseconds;
    pending->cpu_statistics = artifact_statistics;
    pending_model_uploads_.push_back(std::move(pending));
    const PendingModelUpload& queued_model =
        *pending_model_uploads_.back();
    constexpr uint32_t kHighFragmentationMeshThreshold = 500;
    constexpr uint32_t kHighFragmentationNodeThreshold = 2000;
    const bool high_fragmentation =
        queued_model.mesh_count > kHighFragmentationMeshThreshold ||
        queued_model.node_count > kHighFragmentationNodeThreshold;
    const double average_mesh_triangles =
        queued_model.mesh_count > 0
        ? static_cast<double>(queued_model.triangle_count) /
            queued_model.mesh_count
        : 0.0;
    if (high_fragmentation) {
        NEXUS_WARN(
            "High Fragmentation Model: name='{}' uuid='{}' "
            "nodes={} meshes={} averageMeshTriangles={:.2f}; "
            "thresholds meshes>{} or nodes>{}. Preserve hierarchy but "
            "prefer Artifact range batching and render submission batching.",
            instance_name,
            model_ref.uuid,
            queued_model.node_count,
            queued_model.mesh_count,
            average_mesh_triangles,
            kHighFragmentationMeshThreshold,
            kHighFragmentationNodeThreshold);
    }
    NEXUS_INFO(
        "NEXUS_PERF_JSON {}",
        nlohmann::json{
            {"event", "ModelComplexityBaseline"},
            {"schemaVersion", 1},
            {"modelUuid", model_ref.uuid},
            {"name", instance_name},
            {"nodes", queued_model.node_count},
            {"meshes", queued_model.mesh_count},
            {"materials", queued_model.material_count},
            {"chunks", queued_model.chunk_count},
            {"lods", queued_model.lod_count},
            {"meshlets", queued_model.meshlet_count},
            {"vertices", queued_model.vertex_count},
            {"indices", queued_model.index_count},
            {"triangles", queued_model.triangle_count},
            {"averageMeshTriangles", average_mesh_triangles},
            {"artifactFileCount", queued_model.artifact_file_count},
            {"fileOpenCount", artifact_statistics.file_open_count},
            {"highFragmentation", high_fragmentation},
            {"meshThreshold", kHighFragmentationMeshThreshold},
            {"nodeThreshold", kHighFragmentationNodeThreshold},
        }.dump());
    const auto cpu_cache_statistics =
        scene_.asset_manager().cpu_asset_cache_statistics();
    NEXUS_INFO(
        "Model GPU upload queued [Artifact]: name='{}', uuid='{}', "
        "artifact='{}', cacheHit={}, "
        "meshes={}, chunks={}, lods={}, meshlets={}, uploadBytes={}, "
        "FileOpenCount={}, ReadCallCount={}, ReadBytes={}, "
        "FileReadMs={:.2f}, DeserializeMs={:.2f}, "
        "MetadataParse={:.2f} ms, "
        "ModelDeserialize={:.2f} ms, MeshDeserialize={:.2f} ms, "
        "ChunkDeserialize={:.2f} ms, LodDeserialize={:.2f} ms, "
        "MeshletDeserialize={:.2f} ms, BoundsBuild={:.2f} ms, "
        "CpuLoadTotal={:.2f} ms",
        instance_name,
        model_ref.uuid,
        model_artifact_path.string(),
        pending_model_uploads_.back()->cache_hit,
        model->mesh_refs.size(),
        pending_model_uploads_.back()->chunk_count,
        pending_model_uploads_.back()->lod_count,
        pending_model_uploads_.back()->meshlet_count,
        uploaded_bytes,
        artifact_statistics.file_open_count,
        artifact_statistics.read_call_count,
        artifact_statistics.read_bytes,
        artifact_statistics.file_read_milliseconds,
        artifact_statistics.deserialize_milliseconds(),
        artifact_statistics.metadata_parse_milliseconds,
        artifact_statistics.model_deserialize_milliseconds,
        artifact_statistics.mesh_deserialize_milliseconds,
        artifact_statistics.chunk_deserialize_milliseconds,
        artifact_statistics.lod_deserialize_milliseconds,
        artifact_statistics.meshlet_deserialize_milliseconds,
        artifact_statistics.bounds_build_milliseconds,
        artifact_statistics.cpu_load_total_milliseconds);
    NEXUS_INFO(
        "CPU Asset Cache: hits={}, misses={}, loads={}, residentBytes={}, "
        "evictions={}, models={}, meshes={}",
        cpu_cache_statistics.cache_hits,
        cpu_cache_statistics.cache_misses,
        cpu_cache_statistics.load_count,
        cpu_cache_statistics.resident_bytes,
        cpu_cache_statistics.eviction_count,
        cpu_cache_statistics.model_entries,
        cpu_cache_statistics.mesh_entries);
    const auto gpu_cache_statistics = gpu_mesh_cache_.statistics();
    NEXUS_INFO(
        "GPU Mesh Cache: hits={}, misses={}, references={}, "
        "residentBytes={}, uploads={}, evictions={}, active={}, retired={}",
        gpu_cache_statistics.cache_hits,
        gpu_cache_statistics.cache_misses,
        gpu_cache_statistics.reference_count,
        gpu_cache_statistics.resident_bytes,
        gpu_cache_statistics.upload_count,
        gpu_cache_statistics.eviction_count,
        gpu_cache_statistics.active_entries,
        gpu_cache_statistics.retired_entries);
    return true;
}

void VulkanRenderer::process_asset_load_jobs() {
    if (shutting_down_) return;
#ifndef NEXUS_STANDALONE_RENDERER
    if (pending_asset_loads_.empty()) {
        imgui_layer_.set_asset_load_progress(false, 0.0f, {});
    } else {
        const auto ticket = pending_asset_loads_.front()->job->ticket();
        imgui_layer_.set_asset_load_progress(
            true,
            ticket ? ticket->progress() : 0.0f,
            ticket
                ? std::string("Loading ") +
                    pending_asset_loads_.front()->instance_name
                : "Loading Asset");
    }
#endif
    auto iterator = pending_asset_loads_.begin();
    while (iterator != pending_asset_loads_.end()) {
        PendingAssetLoad& pending = **iterator;
        const auto record_terminal_task =
            [this, &pending](nexus::editor::EditorTaskState state,
                             std::string error = {}) {
                terminal_editor_task_events_.push_back({
                    "runtime:artifact:" + pending.model_ref.uuid,
                    nexus::editor::EditorTaskType::ArtifactLoad,
                    pending.model_ref.uuid, pending.instance_name,
                    state, state == nexus::editor::EditorTaskState::Completed
                        ? 1.0f : 0.0f,
                    std::chrono::duration<double>(
                        std::chrono::steady_clock::now() - pending.queued_at)
                        .count(),
                    std::move(error), false});
            };
        const auto ticket = pending.job
            ? pending.job->ticket() : nullptr;
        if (ticket && ticket->state() ==
                nexus::assets::AssetLoadState::Cancelled) {
            // Do not destroy a job while its worker is still running because
            // AssetLoadJob's destructor joins the future. Wait until the
            // worker observes cancellation, then discard it without creating
            // a Missing Model placeholder for an intentionally deleted
            // instance.
            if (!pending.job->result_ready()) {
                ++iterator;
                continue;
            }
            (void)pending.job->take_result();
            record_terminal_task(
                nexus::editor::EditorTaskState::Cancelled,
                "Asset load cancelled");
            iterator = pending_asset_loads_.erase(iterator);
            continue;
        }
        if (runtime_detached_model_uuids_.contains(pending.model_ref.uuid)) {
            if (pending.job) pending.job->cancel();
            NEXUS_WARN(
                "Model Artifact background load cancelled after "
                "RuntimeDetached: uuid='{}' object='{}'",
                pending.model_ref.uuid,
                pending.instance_name);
            // Keep ownership until the worker observes cancellation. Erasing
            // here would run AssetLoadJob::~AssetLoadJob() and synchronously
            // join the future on the render/UI thread.
            ++iterator;
            continue;
        }
        if (pending.registry_generation !=
            scene_.asset_manager().artifact_registry_generation()) {
            pending.job->cancel();
        }
        const GameObject* pending_object =
            scene_.game_object(pending.game_object_id);
        const ModelComponent* pending_component = pending_object
            ? pending_object->component<ModelComponent>() : nullptr;
        const auto current_identity = model_async_request_identity(
            project_context_.project_uuid, scene_, pending.game_object_id,
            pending_component ? pending_component->model_ref().uuid
                              : pending.model_ref.uuid,
            scene_.model_runtime_generation(pending.game_object_id));
        const auto identity_validation =
            nexus::assets::validate_async_request_identity(
                pending.request_identity, current_identity);
        if (!identity_validation.success()) {
            pending.job->cancel();
            NEXUS_TRACE(
                "Model AssetLoadJob result rejected: {}",
                identity_validation.diagnostic);
        }
        if (pending.project_uuid != project_context_.project_uuid ||
            pending.scene_generation != scene_.lifetime_generation() ||
            !pending_component ||
            pending_component->model_ref().uuid != pending.model_ref.uuid) {
            pending.job->cancel();
        }
        if (pending.runtime_generation != 0 &&
            pending.runtime_generation != scene_.model_runtime_generation(
                pending.game_object_id)) {
            pending.job->cancel();
        }
        if (!pending.job || !pending.job->result_ready()) {
            ++iterator;
            continue;
        }
        auto result = pending.job->take_result();
        bool accepted = result.has_value() && result->model &&
            identity_validation.success() && pending_component != nullptr;
        std::string rejection;
        if (!identity_validation.success()) {
            rejection = identity_validation.diagnostic;
        } else if (!pending_component) {
            rejection = "AsyncResultExpired: ModelComponent was removed";
        } else if (!result) {
            accepted = false;
            rejection = "Background load returned no result";
        } else if (!result->error.empty()) {
            accepted = false;
            rejection = result->error;
        } else if (
            result->registry_generation !=
            scene_.asset_manager().artifact_registry_generation()) {
            accepted = false;
            rejection = "Registry generation changed while loading";
        } else if (result->model_key.uuid != pending.model_ref.uuid) {
            accepted = false;
            rejection = "Loaded resource UUID changed while loading";
        } else {
            nexus::assets::CpuAssetCacheKey current_key;
            std::string key_error;
            const auto relative_path =
                scene_.asset_manager().artifact_registry()
                    .relative_path_for_uuid(pending.model_ref.uuid);
            const std::filesystem::path current_path =
                relative_path
                    ? project_context_.artifact_root() /
                        *relative_path
                    : std::filesystem::path{};
            if (!relative_path ||
                !scene_.asset_manager().cpu_artifact_key(
                    current_path,
                    nexus::assets::AssetType::Model,
                    current_key,
                    &key_error) ||
                current_key.uuid != result->model_key.uuid ||
                current_key.artifact_format_version !=
                    result->model_key.artifact_format_version ||
                current_key.content_hash != result->model_key.content_hash) {
                accepted = false;
                rejection = relative_path
                    ? "Artifact content or format changed while loading: " +
                        key_error
                    : "Model Artifact was deleted while loading";
            }
        }

        if (accepted) {
            if (commit_artifact_model(
                    pending.model_ref,
                    pending.transform,
                    pending.instance_name,
                    pending.active,
                    pending.game_object_id,
                    pending.parent_id,
                    pending.transform_is_local,
                    pending.runtime_generation,
                    &*result,
                    pending.queued_at)) {
                pending.job->mark_completed();
                record_terminal_task(
                    nexus::editor::EditorTaskState::Completed);
            } else {
                pending.job->mark_failed();
                record_terminal_task(
                    nexus::editor::EditorTaskState::Failed,
                    "Model Artifact commit failed");
            }
        } else {
            pending.job->mark_failed();
            record_terminal_task(
                nexus::editor::EditorTaskState::Failed, rejection);
            NEXUS_WARN(
                "Model Artifact background result rejected: uuid='{}' "
                "object='{}' reason='{}'",
                pending.model_ref.uuid,
                pending.instance_name,
                rejection);
            Scene::PendingModelInstance missing;
            missing.model_ref = pending.model_ref;
            missing.name = pending.instance_name;
            missing.transform = pending.transform;
            missing.active = pending.active;
            missing.game_object_id = pending.game_object_id;
            missing.parent_id = pending.parent_id;
            missing.transform_is_local = pending.transform_is_local;
            missing.runtime_generation = pending.runtime_generation;
            scene_.mark_model_missing(std::move(missing));
        }
        iterator = pending_asset_loads_.erase(iterator);
    }
}

void VulkanRenderer::process_model_uploads() {
    if (shutting_down_ || !gpu_upload_queue_) return;
    if (scene_.runtime_requests_allowed()) update_chunk_streaming();
    if (chunk_upload_scheduler_)
        chunk_upload_scheduler_->process_frame();
    else
        gpu_upload_queue_->process_frame();

    auto pending = pending_model_uploads_.begin();
    while (pending != pending_model_uploads_.end()) {
        PendingModelUpload& model_upload = **pending;
        const GameObject* upload_object = scene_.game_object(
            model_upload.create_info.game_object_id);
        const ModelComponent* upload_component = upload_object
            ? upload_object->component<ModelComponent>() : nullptr;
        const auto current_identity = model_async_request_identity(
            project_context_.project_uuid, scene_,
            model_upload.create_info.game_object_id,
            upload_component ? upload_component->model_ref().uuid
                             : model_upload.model_ref.uuid,
            scene_.model_runtime_generation(
                model_upload.create_info.game_object_id));
        const auto identity_validation =
            nexus::assets::validate_async_request_identity(
                model_upload.request_identity, current_identity);
        if (model_upload.project_uuid != project_context_.project_uuid ||
            model_upload.scene_generation != scene_.lifetime_generation() ||
            model_upload.registry_generation !=
                scene_.asset_manager().artifact_registry_generation() ||
            !identity_validation.success() || !upload_component ||
            upload_component->model_ref().uuid !=
                model_upload.model_ref.uuid) {
            model_upload.cancelled = true;
            model_upload.error = identity_validation.success()
                ? "RuntimeDetached" : identity_validation.diagnostic;
        }
        if (runtime_detached_model_uuids_.contains(
                model_upload.model_ref.uuid)) {
            model_upload.cancelled = true;
            model_upload.error = "RuntimeDetached";
        }
        if (model_upload.runtime_generation != 0 &&
            model_upload.runtime_generation != scene_.model_runtime_generation(
                model_upload.create_info.game_object_id)) {
            model_upload.cancelled = true;
            model_upload.error = "RuntimeDetached";
        }
        bool complete = true;
        bool failed = model_upload.cancelled;
        std::string failure = model_upload.error;
        for (const auto& [uuid, mesh] :
             model_upload.create_info.gpu_meshes) {
            if (!mesh) {
                failed = true;
                failure = "Queued GPU Mesh is null: " + uuid;
                continue;
            }
            complete = complete && mesh->upload_complete();
            if (mesh->upload_failed()) {
                failed = true;
                failure = mesh->upload_error();
            }
        }
        if (!complete) {
            ++pending;
            continue;
        }
        if (failed) {
            if (failure == "RuntimeDetached") {
                NEXUS_WARN(
                    "Model asynchronous GPU upload cancelled after "
                    "RuntimeDetached: '{}'",
                    model_upload.source_label);
            } else {
                NEXUS_ERROR(
                    "Model asynchronous GPU upload failed: '{}': {}",
                    model_upload.source_label,
                    failure);
            }
            model_runtime_resource_references_.remove_owner(
                ModelRuntimeReferenceClass::PendingUpload,
                "pending:" + std::to_string(
                    (*pending)->reference_version));
            pending = pending_model_uploads_.erase(pending);
            continue;
        }
        for (const auto& texture : model_upload.create_info.textures) {
            texture_system_.register_texture(texture);
        }

        std::string create_error;
        const auto instance_build_started =
            std::chrono::steady_clock::now();
        ModelInstance* instance = scene_.create_model_instance(
            std::move(model_upload.create_info), &create_error);
        model_upload.cpu_statistics.model_instance_build_milliseconds +=
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() -
                instance_build_started).count();
        if (!instance) {
            NEXUS_ERROR(
                "Cannot create Model Instance for '{}': {}",
                model_upload.source_label,
                create_error);
            pending = pending_model_uploads_.erase(pending);
            continue;
        }
        if (!model_upload.display_name.empty()) {
            instance->set_name(model_upload.display_name);
            scene_.sync_game_object_from_model_instance(*instance);
        }
        if (model_upload.restore) {
            NEXUS_INFO(
                "Model Instance restored from Artifact: '{}' uuid='{}'",
                instance->name(),
                model_upload.model_ref.uuid);
        } else {
            NEXUS_INFO(
                "Model added to Scene: '{}' ({} nodes)",
                instance->name(),
                instance->nodes().size());
        }
        const auto gpu_statistics = upload_statistics_delta(
            gpu_upload_queue_->statistics(),
            model_upload.gpu_statistics_begin);
        const double gpu_upload_total =
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() -
                model_upload.queued_at).count();
        NEXUS_INFO(
            "Model Load Baseline [Async GPU]: source='{}', uuid='{}', "
            "artifact='{}', cacheHit={}, "
            "uploadBytes={}, chunks={}, lods={}, meshlets={}, "
            "ModelInstanceBuild={:.2f} ms, "
            "BufferAllocate={:.2f} ms, StagingCopy={:.2f} ms, "
            "CommandRecord={:.2f} ms, QueueSubmit={:.2f} ms, "
            "FenceOrTimelineWait={:.2f} ms, GpuUploadTotal={:.2f} ms, "
            "BufferCount={}, SubmitCount={}, MemoryAllocationCount={}, "
            "DataCopyBytes={}, DataCopyCount={}, "
            "PayloadPrepareCopyBytes={}, PayloadPrepareCopyCount={}, "
            "StagingCopyBytes={}, StagingCopyCount={}, "
            "CopyToUploadRatio={:.3f}, CpuLoadTotal={:.2f} ms, "
            "LoadToGpuReady={:.2f} ms, EndToEndGpuReady={:.2f} ms",
            model_upload.source_label,
            model_upload.model_ref.uuid,
            model_upload.artifact_path,
            model_upload.cache_hit,
            model_upload.upload_bytes,
            model_upload.chunk_count,
            model_upload.lod_count,
            model_upload.meshlet_count,
            model_upload.cpu_statistics.model_instance_build_milliseconds,
            gpu_statistics.buffer_allocate_milliseconds,
            gpu_statistics.staging_copy_milliseconds,
            gpu_statistics.command_record_milliseconds,
            gpu_statistics.queue_submit_milliseconds,
            gpu_statistics.fence_or_timeline_wait_milliseconds,
            gpu_upload_total,
            gpu_statistics.buffer_count,
            gpu_statistics.submission_count,
            gpu_statistics.memory_allocation_count,
            gpu_statistics.data_copy_bytes,
            gpu_statistics.data_copy_count,
            gpu_statistics.payload_prepare_copy_bytes,
            gpu_statistics.payload_prepare_copy_count,
            gpu_statistics.staging_copy_bytes,
            gpu_statistics.staging_copy_count,
            model_upload.upload_bytes > 0
                ? static_cast<double>(
                    gpu_statistics.data_copy_bytes) /
                    model_upload.upload_bytes
                : 0.0,
            model_upload.cpu_load_milliseconds,
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() -
                model_upload.started_at).count(),
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() -
                model_upload.asset_load_queued_at).count());
        PendingFirstFrame first_frame;
        first_frame.instance = instance;
        first_frame.source_label = model_upload.source_label;
        first_frame.model_uuid = model_upload.model_ref.uuid;
        first_frame.artifact_path = model_upload.artifact_path;
        first_frame.cache_hit = model_upload.cache_hit;
        first_frame.gpu_statistics_begin =
            model_upload.gpu_statistics_begin;
        first_frame.started_at = model_upload.started_at;
        first_frame.asset_load_queued_at =
            model_upload.asset_load_queued_at;
        first_frame.upload_started_at = model_upload.queued_at;
        first_frame.gpu_ready_at = std::chrono::steady_clock::now();
        first_frame.cpu_statistics = model_upload.cpu_statistics;
        first_frame.upload_bytes = model_upload.upload_bytes;
        first_frame.total_chunks = model_upload.chunk_count;
        first_frame.total_lods = model_upload.lod_count;
        first_frame.total_meshlets = model_upload.meshlet_count;
        first_frame.total_nodes = model_upload.node_count;
        first_frame.total_meshes = model_upload.mesh_count;
        first_frame.total_materials = model_upload.material_count;
        first_frame.artifact_file_count =
            model_upload.artifact_file_count;
        first_frame.total_vertices = model_upload.vertex_count;
        first_frame.total_indices = model_upload.index_count;
        first_frame.total_triangles = model_upload.triangle_count;
        pending_first_frames_.push_back(std::move(first_frame));
        pending = pending_model_uploads_.erase(pending);
    }
    update_model_initial_coverage();
    uint32_t detail_upgrade_budget =
        scene_.runtime_requests_allowed() ? 2u : 0u;
    std::unordered_set<nexus::rhi::vulkan::GpuMesh*> upgraded_meshes;
    const SceneRenderData& render_data = scene_.extract_render_data();
    for (const ModelRenderProxy& proxy : render_data.models) {
        const ModelInstance* instance = proxy.runtime_instance;
        if (!instance || !instance->render_ready()) continue;
        for (const RenderProxyMeshRange& binding :
             proxy.mesh_ranges) {
                if (binding.submesh_index != 0) continue;
                if (detail_upgrade_budget == 0 || !binding.gpu_mesh ||
                    !binding.gpu_mesh->staged_outline() ||
                    !upgraded_meshes.insert(
                        binding.gpu_mesh.get()).second)
                    continue;
                std::string upgrade_error;
                const uint32_t started =
                    binding.gpu_mesh->request_full_detail(
                        detail_upgrade_budget,
                        *gpu_upload_queue_,
                        &upgrade_error);
                detail_upgrade_budget -=
                    std::min(detail_upgrade_budget, started);
                if (!upgrade_error.empty()) {
                    NEXUS_WARN(
                        "Full LOD background upgrade deferred: mesh='{}' "
                        "reason='{}'",
                        binding.mesh_ref.uuid, upgrade_error);
                }
        }
    }
}

void VulkanRenderer::ensure_primitive_gpu_resources() {
    if (!scene_.runtime_requests_allowed()) return;
    const SceneRenderData& render_data = scene_.extract_render_data();
    for (const SceneMeshRenderData& mesh_data :
         render_data.mesh_renderers) {
        if (!mesh_data.component ||
            !mesh_data.component->mesh().asset ||
            mesh_data.component->mesh().asset->vulkan_mesh())
            continue;
        mesh_data.component->mesh().asset->create_gpu_resources(
            context_->physical_device(), context_->device());
    }
}

void VulkanRenderer::update_model_initial_coverage() {
    const SceneRenderData& render_data = scene_.extract_render_data();
    for (const ModelRenderProxy& proxy : render_data.models) {
        ModelInstance* instance = const_cast<ModelInstance*>(
            proxy.runtime_instance);
        if (!instance ||
            instance->initial_load_state() !=
                ModelInitialLoadState::Loading)
            continue;
        const float progress_before =
            instance->initial_load_progress();
        for (const RenderProxyMeshRange& binding :
             proxy.mesh_ranges) {
                if (binding.submesh_index != 0) continue;
                if (!binding.gpu_mesh) continue;
                const auto& chunks = binding.gpu_mesh->chunks();
                for (size_t chunk_index = 0;
                     chunk_index < chunks.size();
                     ++chunk_index) {
                    if (chunks[chunk_index].residency ==
                        nexus::rhi::vulkan::GpuMeshChunk::
                            ResidencyState::Failed) {
                        instance->fail_initial_load(
                            "Initial Chunk GPU upload failed: mesh='" +
                            binding.mesh_ref.uuid + "' chunk=" +
                            std::to_string(chunk_index));
                        break;
                    }
                    if (!binding.gpu_mesh->chunk_resident(chunk_index))
                        continue;
                    uint32_t resident_lod = 0;
                    if (instance->initial_coverage_mode() ==
                        InitialCoverageMode::VisibleLowLodOutline) {
                        for (const auto& lod : chunks[chunk_index].lods)
                            resident_lod =
                                std::max(resident_lod, lod.level);
                    }
                    instance->mark_initial_chunk_resident(
                        binding.mesh_ref.uuid,
                        static_cast<uint32_t>(chunk_index),
                        resident_lod);
                }
                if (instance->initial_load_state() !=
                    ModelInitialLoadState::Loading)
                    break;
        }
        if (instance->render_ready()) {
            NEXUS_INFO(
                "Model InitialCoverage ready: object='{}' progress=100%",
                instance->name());
        } else if (instance->initial_load_state() ==
                       ModelInitialLoadState::Failed) {
            NEXUS_ERROR(
                "Model InitialCoverage failed: object='{}'",
                instance->name());
        } else if (instance->initial_load_progress() >
                   progress_before) {
            NEXUS_TRACE(
                "Model InitialCoverage progress: object='{}' {:.0f}%",
                instance->name(),
                instance->initial_load_progress() * 100.0f);
        }
    }
}

void VulkanRenderer::mark_model_first_frame(
    const ModelInstance* instance) {
    if (!instance) return;
    const auto found = std::find_if(
        pending_first_frames_.begin(),
        pending_first_frames_.end(),
        [instance](const PendingFirstFrame& pending) {
            return pending.instance == instance;
        });
    if (found == pending_first_frames_.end()) return;
    if (found->first_frame_seen || found->first_frame_recorded) return;
    // Recording a draw does not mean it has reached presentation yet.
    found->first_frame_recorded = true;
}

#ifndef NEXUS_STANDALONE_RENDERER
void VulkanRenderer::publish_editor_background_tasks(float delta_time) {
    using namespace nexus::editor;
    const auto now = std::chrono::steady_clock::now();
    std::vector<EditorTaskViewModel> tasks;
    tasks.insert(
        tasks.end(),
        std::make_move_iterator(terminal_editor_task_events_.begin()),
        std::make_move_iterator(terminal_editor_task_events_.end()));
    terminal_editor_task_events_.clear();
    std::unordered_set<std::string> active_ids;
    const auto elapsed = [&](const std::string& id) {
        active_ids.insert(id);
        auto [found, inserted] = editor_task_started_at_.try_emplace(id, now);
        return std::chrono::duration<double>(now - found->second).count();
    };

    if (shutdown_ui_requested_) {
        const std::string id = "runtime:editor-shutdown";
        tasks.push_back({
            id, EditorTaskType::EditorShutdown, {},
            "Safely finishing background tasks",
            EditorTaskState::Waiting, 0.0f, elapsed(id), {}, false});
        tasks.back().progress_known = false;
    }

    for (const std::unique_ptr<PendingAssetLoad>& pending :
         pending_asset_loads_) {
        if (!pending || !pending->job) continue;
        const std::shared_ptr<nexus::assets::AssetLoadTicket> ticket =
            pending->job->ticket();
        if (!ticket) continue;
        const std::string id = "runtime:artifact:" + ticket->asset_uuid();
        const nexus::assets::AssetLoadState state = ticket->state();
        EditorTaskState view_state = EditorTaskState::Running;
        if (state == nexus::assets::AssetLoadState::Queued)
            view_state = EditorTaskState::Queued;
        else if (state == nexus::assets::AssetLoadState::ReadyToCommit)
            view_state = EditorTaskState::Waiting;
        else if (state == nexus::assets::AssetLoadState::Failed)
            view_state = EditorTaskState::Failed;
        else if (state == nexus::assets::AssetLoadState::Cancelled)
            view_state = EditorTaskState::Cancelled;
        tasks.push_back({
            id, EditorTaskType::ArtifactLoad, ticket->asset_uuid(),
            pending->instance_name, view_state, ticket->progress(),
            elapsed(id), {}, false});
    }

    const auto chunk =
        visibility_system_.chunk_residency_manager().statistics();
    const uint64_t chunk_loading = chunk.queued_for_read +
        chunk.reading_artifact + chunk.ready_for_upload + chunk.uploading;
    if (chunk_loading > 0) {
        const std::string id = "runtime:chunk-load";
        tasks.push_back({
            id, EditorTaskType::ChunkLoad, {},
            std::to_string(chunk_loading) + " Chunk(s)",
            EditorTaskState::Running,
            static_cast<float>(chunk.resident) /
                static_cast<float>(std::max<uint64_t>(
                    chunk.resident + chunk_loading, 1)),
            elapsed(id),
            chunk.failed > 0
                ? std::to_string(chunk.failed) + " Chunk(s) failed" : "",
            false});
    }

    const size_t gpu_pending = gpu_upload_queue_
        ? gpu_upload_queue_->pending_upload_count() : 0;
    if (gpu_pending > 0 || !pending_model_uploads_.empty()) {
        const std::string id = "runtime:gpu-upload";
        tasks.push_back({
            id, EditorTaskType::GpuUpload, {},
            std::to_string(gpu_pending) + " upload request(s)",
            EditorTaskState::Running, 0.5f, elapsed(id), {}, false});
        tasks.back().progress_known = false;
    }

    const auto texture = texture_system_.statistics();
    if (texture.pending_uploads > 0 || texture.residency.pending_count > 0) {
        const std::string id = "runtime:texture-upload";
        tasks.push_back({
            id, EditorTaskType::TextureUpload, {},
            std::to_string(std::max(
                texture.pending_uploads,
                texture.residency.pending_count)) + " Texture(s)",
            EditorTaskState::Running, 0.5f, elapsed(id), {}, false});
        tasks.back().progress_known = false;
    }

    const uint64_t cleanup_count = pending_chunk_cleanup_.size() +
        texture.cleanup_resources;
    if (cleanup_count > 0) {
        const std::string id = "runtime:resource-cleanup";
        tasks.push_back({
            id, EditorTaskType::RuntimeResourceCleanup, {},
            std::to_string(cleanup_count) + " resource(s)",
            EditorTaskState::Running, 0.5f, elapsed(id), {}, false});
        tasks.back().progress_known = false;
    }

    for (auto iterator = editor_task_started_at_.begin();
         iterator != editor_task_started_at_.end();) {
        if (!active_ids.contains(iterator->first))
            iterator = editor_task_started_at_.erase(iterator);
        else
            ++iterator;
    }
    imgui_layer_.set_runtime_background_tasks(std::move(tasks));
    const auto cpu = scene_.asset_manager().cpu_asset_cache_statistics();
    const auto gpu = gpu_mesh_cache_.statistics();
    nexus::editor::EditorStatusMetrics metrics;
    if (delta_time > 0.0f && delta_time < 1.0f) {
        metrics.fps = 1.0 / static_cast<double>(delta_time);
        metrics.frame_time_ms = static_cast<double>(delta_time) * 1000.0;
    }
    metrics.draw_calls = previous_frame_draw_calls_;
    metrics.cpu_resident_bytes = cpu.resident_bytes;
    metrics.gpu_resident_bytes = gpu.resident_bytes +
        texture.residency.resident_bytes;
    metrics.resident_chunks = chunk.resident;
    metrics.requested_chunks = chunk.resident + chunk_loading;
    imgui_layer_.set_status_metrics(metrics);
}

#endif
void VulkanRenderer::finish_performance_baselines(float delta_time) {
    const auto now = std::chrono::steady_clock::now();
    const SceneRenderData& render_data = scene_.extract_render_data();
    const auto full_detail_ready =
        [&render_data](const ModelInstance* instance) {
            if (!instance) return false;
            const auto found = std::find_if(
                render_data.models.begin(),
                render_data.models.end(),
                [instance](const ModelRenderProxy& proxy) {
                    return proxy.runtime_instance == instance;
                });
            if (found == render_data.models.end()) return false;
            for (const RenderProxyMeshRange& range :
                 found->mesh_ranges) {
                if (range.submesh_index != 0) continue;
                if (!range.gpu_mesh ||
                    !range.gpu_mesh->full_detail_ready())
                    return false;
            }
            return true;
        };
    // This function runs only after vkQueuePresentKHR succeeds, so the first
    // frame timestamp includes command submission and presentation queuing.
    for (PendingFirstFrame& pending : pending_first_frames_) {
        if (pending.first_frame_recorded && !pending.first_frame_seen) {
            pending.first_frame_seen = true;
            pending.first_frame_at = now;
        }
    }
    bool all_loaded_models_full_detail =
        pending_asset_loads_.empty() && pending_model_uploads_.empty() &&
        !pending_first_frames_.empty();
    for (const PendingFirstFrame& pending : pending_first_frames_) {
        const bool ready = full_detail_ready(pending.instance);
        all_loaded_models_full_detail =
            all_loaded_models_full_detail && ready;
    }
    for (auto iterator = pending_first_frames_.begin();
         iterator != pending_first_frames_.end();) {
        if (!iterator->first_frame_seen) {
            ++iterator;
            continue;
        }
        const bool full_lod_ready =
            full_detail_ready(iterator->instance);
        if (!iterator->outline_reported) {
            NEXUS_INFO(
                "Model FirstCompleteOutline: uuid='{}' "
                "HeaderRead={:.2f} ms, LowLodRead={:.2f} ms, "
                "LowLodUpload={:.2f} ms, "
                "FirstCompleteOutline={:.2f} ms, "
                "FirstCompleteOutlineEndToEnd={:.2f} ms",
                iterator->model_uuid,
                iterator->cpu_statistics.header_read_milliseconds,
                iterator->cpu_statistics.low_lod_read_milliseconds,
                std::chrono::duration<double, std::milli>(
                    iterator->gpu_ready_at -
                    iterator->upload_started_at).count(),
                std::chrono::duration<double, std::milli>(
                    iterator->first_frame_at -
                    iterator->started_at).count(),
                std::chrono::duration<double, std::milli>(
                    iterator->first_frame_at -
                    iterator->asset_load_queued_at).count());
            iterator->outline_reported = true;
        }
        if (!full_lod_ready) {
            ++iterator;
            continue;
        }
        if (!iterator->full_lod_ready_seen) {
            iterator->full_lod_ready_seen = true;
            iterator->full_lod_ready_at = now;
            NEXUS_INFO(
                "Model FullLodReady: uuid='{}' FullLodReady={:.2f} ms",
                iterator->model_uuid,
                std::chrono::duration<double, std::milli>(
                    iterator->full_lod_ready_at -
                    iterator->started_at).count());
        }
        if (!all_loaded_models_full_detail) {
            ++iterator;
            continue;
        }
        if (delta_time > 0.0f && delta_time < 1.0f) {
            iterator->stable_sample_seconds += delta_time;
            ++iterator->stable_sample_frames;
            iterator->stable_sample_draw_calls +=
                scene_frame_draw_calls_;
            if (scene_frame_rendered_) {
                ++iterator->stable_scene_sample_frames;
                iterator->stable_scene_draw_calls +=
                    scene_frame_draw_calls_;
                iterator->stable_visible_chunks +=
                    scene_visible_chunks_;
            }
        }
        constexpr double kStableSampleDurationSeconds = 5.0;
        if (iterator->stable_sample_seconds <
                kStableSampleDurationSeconds ||
            iterator->stable_scene_sample_frames == 0) {
            ++iterator;
            continue;
        }
        const auto gpu = upload_statistics_delta(
            gpu_upload_queue_->statistics(),
            iterator->gpu_statistics_begin);
        const auto cpu =
            scene_.asset_manager().cpu_asset_cache_statistics();
        const auto page_residency =
            gpu_buffer_page_pool_.statistics();
#ifdef NDEBUG
        constexpr const char* build_configuration = "Release";
#else
        constexpr const char* build_configuration = "Debug";
#endif
        const auto& load = iterator->cpu_statistics;
        const nlohmann::json result{
            {"event", "LargeModelPerformanceBaseline"},
            {"schemaVersion", 1},
            {"build", build_configuration},
            {"scene", performance_baseline_scene_.generic_string()},
            {"sceneViewWidth", offscreen_render_target_.extent().width},
            {"sceneViewHeight", offscreen_render_target_.extent().height},
            {"modelUuid", iterator->model_uuid},
            {"artifactPath", iterator->artifact_path},
            {"cacheHit", iterator->cache_hit},
            {"artifactFileReadMs", load.file_read_milliseconds},
            {"fileOpenCount", load.file_open_count},
            {"readCallCount", load.read_call_count},
            {"readBytes", load.read_bytes},
            {"payloadRangeRequestCount",
                load.payload_range_request_count},
            {"mergedPayloadReadCount",
                load.merged_payload_read_count},
            {"payloadReadBytes", load.payload_read_bytes},
            {"deserializeMs", load.deserialize_milliseconds()},
            {"artifactFileCacheHit", load.file_cache_hit},
            {"contentHashValidationCacheHit",
                load.content_hash_validation_cache_hit},
            {"headerReadMs", load.header_read_milliseconds},
            {"lowLodReadMs", load.low_lod_read_milliseconds},
            {"metadataParseMs", load.metadata_parse_milliseconds},
            {"modelDeserializeMs", load.model_deserialize_milliseconds},
            {"meshDeserializeMs", load.mesh_deserialize_milliseconds},
            {"chunkDeserializeMs", load.chunk_deserialize_milliseconds},
            {"lodDeserializeMs", load.lod_deserialize_milliseconds},
            {"meshletDeserializeMs", load.meshlet_deserialize_milliseconds},
            {"boundsBuildMs", load.bounds_build_milliseconds},
            {"cpuLoadTotalMs", load.cpu_load_total_milliseconds},
            {"modelInstanceBuildMs",
                load.model_instance_build_milliseconds},
            {"gpuBufferAllocateMs", gpu.buffer_allocate_milliseconds},
            {"gpuStagingCopyMs", gpu.staging_copy_milliseconds},
            {"gpuCommandRecordMs", gpu.command_record_milliseconds},
            {"gpuQueueSubmitMs", gpu.queue_submit_milliseconds},
            {"gpuWaitMs", gpu.fence_or_timeline_wait_milliseconds},
            {"gpuUploadMs", std::chrono::duration<double, std::milli>(
                iterator->gpu_ready_at -
                iterator->upload_started_at).count()},
            {"firstFrameMs", std::chrono::duration<double, std::milli>(
                iterator->first_frame_at -
                iterator->started_at).count()},
            {"assetLoadQueueToCommitMs",
                std::chrono::duration<double, std::milli>(
                    iterator->started_at -
                    iterator->asset_load_queued_at).count()},
            {"gpuReadyEndToEndMs",
                std::chrono::duration<double, std::milli>(
                    iterator->gpu_ready_at -
                    iterator->asset_load_queued_at).count()},
            {"firstFrameEndToEndMs",
                std::chrono::duration<double, std::milli>(
                    iterator->first_frame_at -
                    iterator->asset_load_queued_at).count()},
            {"firstCompleteOutlineMs",
                std::chrono::duration<double, std::milli>(
                    iterator->first_frame_at -
                    iterator->started_at).count()},
            {"firstCompleteOutlineEndToEndMs",
                std::chrono::duration<double, std::milli>(
                    iterator->first_frame_at -
                    iterator->asset_load_queued_at).count()},
            {"fullLodReadyMs",
                std::chrono::duration<double, std::milli>(
                    iterator->full_lod_ready_at -
                    iterator->started_at).count()},
            {"stableSampleSeconds", iterator->stable_sample_seconds},
            {"stableSampleFrames", iterator->stable_sample_frames},
            {"stableFps",
                iterator->stable_sample_frames /
                    iterator->stable_sample_seconds},
            {"stableFrameMs",
                iterator->stable_sample_seconds * 1000.0 /
                    iterator->stable_sample_frames},
            {"stableDrawCalls",
                static_cast<double>(
                    iterator->stable_sample_draw_calls) /
                    iterator->stable_sample_frames},
            {"stableSampleScope", "combined-baseline-scene"},
            {"gpuUploadBytes", iterator->upload_bytes},
            {"cpuResidentBytes", cpu.resident_bytes},
            {"gpuResidentBytes", page_residency.used_bytes},
            {"gpuPageAllocatedBytes", page_residency.allocated_bytes},
            {"gpuPageCount", page_residency.page_count},
            {"gpuPageFragmentedBytes",
                page_residency.fragmented_bytes},
            {"bufferCount", gpu.buffer_count},
            {"allocationCount", gpu.memory_allocation_count},
            {"queueSubmitCount", gpu.submission_count},
            {"dataCopyBytes", gpu.data_copy_bytes},
            {"dataCopyCount", gpu.data_copy_count},
            {"payloadPrepareCopyBytes",
                gpu.payload_prepare_copy_bytes},
            {"payloadPrepareCopyCount",
                gpu.payload_prepare_copy_count},
            {"stagingCopyBytes", gpu.staging_copy_bytes},
            {"stagingCopyCount", gpu.staging_copy_count},
            {"copyToUploadRatio",
                iterator->upload_bytes > 0
                    ? static_cast<double>(gpu.data_copy_bytes) /
                        iterator->upload_bytes
                    : 0.0},
            {"sceneDrawCalls",
                static_cast<double>(
                    iterator->stable_scene_draw_calls) /
                    iterator->stable_scene_sample_frames},
            {"visibleChunks",
                static_cast<double>(
                    iterator->stable_visible_chunks) /
                    iterator->stable_scene_sample_frames},
            {"sceneMetricSampleFrames",
                iterator->stable_scene_sample_frames},
            {"totalChunks", iterator->total_chunks},
            {"totalLods", iterator->total_lods},
            {"totalMeshlets", iterator->total_meshlets},
            {"totalNodes", iterator->total_nodes},
            {"totalMeshes", iterator->total_meshes},
            {"totalMaterials", iterator->total_materials},
            {"artifactFileCount", iterator->artifact_file_count},
            {"totalVertices", iterator->total_vertices},
            {"totalIndices", iterator->total_indices},
            {"totalTriangles", iterator->total_triangles},
            {"averageMeshTriangles",
                iterator->total_meshes > 0
                    ? static_cast<double>(
                        iterator->total_triangles) /
                        iterator->total_meshes
                    : 0.0},
        };
        NEXUS_INFO("NEXUS_PERF_JSON {}", result.dump());
        iterator = pending_first_frames_.erase(iterator);
    }
}

std::vector<ModelRuntimeResourceKey>
VulkanRenderer::model_runtime_resources(
    const ModelRenderProxy& proxy) const {
    std::vector<ModelRuntimeResourceKey> resources;
    std::unordered_set<std::string> visited_meshes;
    for (const RenderProxyMeshRange& binding : proxy.mesh_ranges) {
            if (binding.mesh_ref.uuid.empty()) continue;
            if (!visited_meshes.insert(binding.mesh_ref.uuid).second)
                continue;
            resources.push_back({
                ModelRuntimeResourceType::Mesh,
                binding.mesh_ref.uuid});
            if (!binding.gpu_mesh) continue;
            for (size_t chunk = 0;
                 chunk < binding.gpu_mesh->chunks().size();
                 ++chunk) {
                resources.push_back({
                    ModelRuntimeResourceType::Chunk,
                    binding.mesh_ref.uuid,
                    static_cast<uint32_t>(chunk)});
            }
    }
    if (!proxy.runtime_instance) return resources;
    for (const auto& texture : proxy.runtime_instance->textures()) {
        if (texture && texture->handle.valid()) {
            resources.push_back({
                ModelRuntimeResourceType::Texture,
                texture->handle.uuid});
        }
    }
    return resources;
}

std::vector<ModelRuntimeResourceKey>
VulkanRenderer::pending_runtime_resources(
    const PendingModelUpload& pending) const {
    std::vector<ModelRuntimeResourceKey> resources;
    for (const auto& [mesh_uuid, mesh] :
         pending.create_info.gpu_meshes) {
        if (mesh_uuid.empty()) continue;
        resources.push_back({
            ModelRuntimeResourceType::Mesh, mesh_uuid});
        if (!mesh) continue;
        for (size_t chunk = 0;
             chunk < mesh->chunks().size();
             ++chunk) {
            resources.push_back({
                ModelRuntimeResourceType::Chunk,
                mesh_uuid,
                static_cast<uint32_t>(chunk)});
        }
    }
    for (const auto& texture : pending.create_info.textures) {
        if (texture && texture->handle.valid()) {
            resources.push_back({
                ModelRuntimeResourceType::Texture,
                texture->handle.uuid});
        }
    }
    return resources;
}

void VulkanRenderer::sync_runtime_resource_references() {
    const auto started = std::chrono::steady_clock::now();
    std::set<std::string> instance_owners;
    const SceneRenderData& render_data = scene_.extract_render_data();
    if (fd::state.active) {
        diagnostic_model_present_ = !render_data.models.empty();
        diagnostic_model_ready_ = diagnostic_model_present_ && std::all_of(
            render_data.models.begin(), render_data.models.end(), [](const auto& model) {
                return model.runtime_instance && model.runtime_instance->render_ready();
            });
    }
    for (const SceneModelRenderData& model : render_data.models) {
        if (!model.runtime_instance) continue;
        const std::string owner = model.game_object_id.value();
        instance_owners.insert(owner);
        auto& cached = instance_reference_collections_[owner];
        const auto version = model.runtime_instance->resource_binding_version();
        if (cached.version != version) {
            cached.resources = ModelRuntimeResourceReferenceTracker::prepare(model_runtime_resources(model));
            cached.version = version;
            model_runtime_resource_references_.set_prepared_owner_references(
                ModelRuntimeReferenceClass::Instance, "instance:" + owner, cached.resources);
            fd::count(fd::Counter::ReferenceRebuild);
        } else fd::count(fd::Counter::ReferenceReuse);
    }
    // Keep tracker owner spelling compatible with explicit deletion paths.
    std::set<std::string> tracker_instance_owners;
    for (const auto& owner : instance_owners) tracker_instance_owners.insert("instance:" + owner);
    model_runtime_resource_references_.retain_owners(
        ModelRuntimeReferenceClass::Instance,
        tracker_instance_owners);
    std::erase_if(instance_reference_collections_, [&](const auto& entry) { return !instance_owners.contains(entry.first); });

    std::set<std::string> pending_owners;
    for (const auto& pending : pending_model_uploads_) {
        if (!pending || pending->cancelled) continue;
        const std::string owner =
            "pending:" +
            std::to_string(pending->reference_version);
        pending_owners.insert(owner);
        auto& cached = pending_reference_collections_[owner];
        if (cached.version != pending->reference_version) {
            cached.resources = ModelRuntimeResourceReferenceTracker::prepare(pending_runtime_resources(*pending));
            cached.version = pending->reference_version;
            model_runtime_resource_references_.set_prepared_owner_references(
                ModelRuntimeReferenceClass::PendingUpload, owner, cached.resources);
            fd::count(fd::Counter::ReferenceRebuild);
        } else fd::count(fd::Counter::ReferenceReuse);
    }
    model_runtime_resource_references_.retain_owners(
        ModelRuntimeReferenceClass::PendingUpload,
        pending_owners);
    std::erase_if(pending_reference_collections_, [&](const auto& entry) { return !pending_owners.contains(entry.first); });

    std::vector<uint64_t> submitted_versions;
    for (const auto& model : render_data.models) {
        if (model.active && model.runtime_instance && model.runtime_instance->active() && model.runtime_instance->render_ready())
            submitted_versions.push_back(model.runtime_instance->resource_binding_version());
    }
    if (!submitted_reference_collection_ || submitted_versions != submitted_reference_versions_) {
        std::vector<ModelRuntimeResourceKey> submitted;
        for (const auto& model : render_data.models) {
            if (!model.active || !model.runtime_instance || !model.runtime_instance->active() || !model.runtime_instance->render_ready()) continue;
            const auto& collection = instance_reference_collections_.at(model.game_object_id.value()).resources;
            submitted.insert(submitted.end(), collection->begin(), collection->end());
        }
        submitted_reference_collection_ = ModelRuntimeResourceReferenceTracker::prepare(std::move(submitted));
        submitted_reference_versions_ = std::move(submitted_versions);
        fd::count(fd::Counter::ReferenceRebuild);
    } else fd::count(fd::Counter::ReferenceReuse);

    const auto warm_generation = gpu_mesh_cache_.topology_generation();
    const bool warm_meshes_changed = warm_mesh_reference_generation_ != warm_generation;
    if (warm_meshes_changed) {
        warm_mesh_reference_owners_.clear();
        for (const auto& mesh : gpu_mesh_cache_.snapshot()) {
            if (!mesh) continue;
            const std::string uuid = mesh->source_handle().uuid.empty()
                ? "ptr:" + std::to_string(
                      reinterpret_cast<uintptr_t>(mesh.get()))
                : mesh->source_handle().uuid;
            const std::string owner = "warm-mesh:" + uuid;
            warm_mesh_reference_owners_.insert(owner);
            std::vector<ModelRuntimeResourceKey> resources{{
                ModelRuntimeResourceType::Mesh, uuid}};
            for (size_t chunk = 0; chunk < mesh->chunks().size(); ++chunk) {
                resources.push_back({
                    ModelRuntimeResourceType::Chunk,
                    uuid,
                    static_cast<uint32_t>(chunk)});
            }
            model_runtime_resource_references_.set_owner_references(
                ModelRuntimeReferenceClass::CacheWarm,
                owner,
                std::move(resources));
        }
        warm_mesh_reference_generation_ = warm_generation;
        NEXUS_TRACE("Warm Mesh references rebuilt: Generation={} Owners={}",
            warm_generation, warm_mesh_reference_owners_.size());
    }
    const auto texture_generation = texture_system_.binding_generation();
    const bool warm_textures_changed = warm_texture_reference_generation_ != texture_generation;
    if (warm_textures_changed) {
    warm_texture_reference_owners_.clear();
    for (const std::string& uuid :
         texture_system_.resident_texture_uuids()) {
        if (uuid.empty()) continue;
        const std::string owner = "warm-texture:" + uuid;
        warm_texture_reference_owners_.insert(owner);
        model_runtime_resource_references_.set_owner_references(
            ModelRuntimeReferenceClass::CacheWarm,
            owner,
            {{ModelRuntimeResourceType::Texture, uuid}});
    }
    warm_texture_reference_generation_ = texture_generation;
    }
    if (warm_meshes_changed || warm_textures_changed) {
        model_runtime_resource_references_.retain_owners(
            ModelRuntimeReferenceClass::CacheWarm,
            warm_mesh_reference_owners_, warm_texture_reference_owners_);
    }
    if (gpu_cache_epoch_ % 120 == 0) {
        NEXUS_TRACE("Model reference maintenance: Frame={} LiveModels={} WarmOwners={} WarmRebuilt={} CpuMs={}",
            gpu_cache_epoch_, render_data.models.size(), warm_mesh_reference_owners_.size(), warm_meshes_changed,
            std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count());
    }
}

void VulkanRenderer::retain_renderer_in_flight_references(
    uint32_t frame_slot) {
    fd::Scope profile(fd::Stage::InFlightReferences);
    model_runtime_resource_references_.set_prepared_owner_references(
        ModelRuntimeReferenceClass::RendererInFlight,
        "frame:" + std::to_string(frame_slot),
        submitted_reference_collection_);
}

void VulkanRenderer::update_chunk_streaming() {
    fd::Scope profile(fd::Stage::DemandLod);
    fd::Scope source_profile(fd::Stage::DemandSources);
    if (!gpu_upload_queue_ || !kEnableChunkStreaming) return;
    const SceneRenderData& render_data = scene_.extract_render_data();
    const VkExtent2D scene_extent = offscreen_render_target_.extent();
    const VkExtent2D game_extent = game_render_target_.extent();

    const glm::vec3 scene_position = editor_camera_.position();
    glm::vec3 game_position{0.0f};

    nexus::rhi::vulkan::VulkanVisibilityFrameInput input;
    input.scene = &render_data;
    input.frame = gpu_cache_epoch_;
    input.warm_cache_meshes =
        gpu_mesh_cache_.statistics().active_entries;
    input.runtime_detached_models =
        runtime_detached_model_uuids_.size();
#ifndef NEXUS_STANDALONE_RENDERER
    input.selected_game_object = imgui_layer_.selected_game_object_id();
#endif

    input.scene_view.enabled =
#ifdef NEXUS_STANDALONE_RENDERER
        false &&
#else
        imgui_layer_.scene_view_render_required() &&
#endif
        scene_extent.width > 0 && scene_extent.height > 0;
    if (input.scene_view.enabled) {
        const float aspect =
            static_cast<float>(scene_extent.width) /
            static_cast<float>(scene_extent.height);
        input.scene_view.view_projection =
            editor_camera_.projection_matrix(aspect) *
            editor_camera_.view_matrix();
    }
    input.scene_view.camera_position = scene_position;
    input.scene_view.viewport_width = scene_extent.width;
    input.scene_view.viewport_height = scene_extent.height;

    input.game_view.enabled =
#ifndef NEXUS_STANDALONE_RENDERER
        imgui_layer_.game_view_render_required() &&
#endif
        render_data.camera.game_object_id.valid() &&
        game_extent.width > 0 && game_extent.height > 0;
    if (input.game_view.enabled) {
        game_position = render_data.camera.transform.position;
        const float aspect =
            static_cast<float>(game_extent.width) /
            static_cast<float>(game_extent.height);
        input.game_view.view_projection =
            render_data.camera.projection_matrix(aspect) *
            render_data.camera.view_matrix();
    }
    input.game_view.camera_position = game_position;
    input.game_view.viewport_width = game_extent.width;
    input.game_view.viewport_height = game_extent.height;

    for (const auto& pending : pending_model_uploads_) {
        if (!pending || pending->cancelled) continue;
        if (runtime_detached_model_uuids_.contains(
                pending->model_ref.uuid)) {
            pending->cancelled = true;
            model_runtime_resource_references_.remove_owner(
                ModelRuntimeReferenceClass::PendingUpload,
                "pending:" + std::to_string(
                    pending->reference_version));
            continue;
        }
        for (const auto& [mesh_uuid, mesh] :
             pending->create_info.gpu_meshes) {
            (void)mesh_uuid;
            input.external_demands.push_back({
                mesh,
                ChunkDemandSource::PendingUpload,
                true,
                true,
            });
        }
    }
    source_profile.finish();
    visibility_system_.update(input);
}

void VulkanRenderer::recreate_swapchain() {
    NEXUS_INFO("Recreating Vulkan swapchain and dependent renderer resources");

    vkDeviceWaitIdle(context_->device());
#ifdef NEXUS_STANDALONE_RENDERER
    cleanup_player_present_resources();
#endif
    scene_resize_debounce_.reset();
    game_resize_debounce_.reset();

    free_command_buffers();
    runtime_ui_render_pass_.cleanup(); // vkDeviceWaitIdle above retired all uses.
    runtime_ui_layout_.invalidate();
    runtime_ui_text_cache_.clear();
    cleanup_graphics_pipeline();
    cleanup_render_finished_semaphores();
    cleanup_descriptor_pool();
    cleanup_uniform_buffers();
    model_draw_pass_.cleanup();
#ifndef NEXUS_STANDALONE_RENDERER
    imgui_layer_.retire_scene_texture(gpu_cache_epoch_);
    imgui_layer_.retire_game_texture(gpu_cache_epoch_);
    imgui_layer_.collect_retired_textures(gpu_cache_epoch_);
#endif
    swapchain_->recreate();
    offscreen_render_target_.recreate(
        swapchain_->extent().width,
        swapchain_->extent().height);
    game_render_target_.recreate(
        swapchain_->extent().width,
        swapchain_->extent().height);
    scene_hiz_.recreate(
        offscreen_render_target_.extent(),
        offscreen_render_target_.depth_image_view());
    game_hiz_.recreate(
        game_render_target_.extent(),
        game_render_target_.depth_image_view());
    visibility_system_.invalidate_depth_history();
    create_uniform_buffers();
    model_draw_pass_.init(
        context_->physical_device(),
        context_->device(),
        swapchain_->framebuffers().size(),
        &scene_hiz_,
        &game_hiz_,
        editor_runtime_context_.shader_root,
        context_->multi_draw_indirect_enabled(),
        context_->draw_indirect_count_enabled(),
        context_->draw_indirect_count_uses_khr());
    create_descriptor_pool();
    create_descriptor_sets();
    create_graphics_pipeline();
    {
        std::string ui_error;
        if (!runtime_ui_render_pass_.initialize(context_->physical_device(), context_->device(),
                game_render_target_.load_render_pass(),
                editor_runtime_context_.shader_root, &ui_error,
                texture_system_.descriptor_set_layout()))
            NEXUS_WARN("Runtime UI overlay unavailable after swapchain rebuild: {}", ui_error);
    }
    create_command_buffers();
    create_render_finished_semaphores();
#ifndef NEXUS_STANDALONE_RENDERER
    imgui_layer_.on_swapchain_recreated();
    imgui_layer_.set_scene_texture(
        offscreen_render_target_.sampler(),
        offscreen_render_target_.color_image_view(),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    imgui_layer_.set_game_texture(
        game_render_target_.sampler(),
        game_render_target_.color_image_view(),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

#endif
#ifdef NEXUS_STANDALONE_RENDERER
    create_player_present_resources();
#endif
    current_frame_ = 0;
    images_in_flight_.assign(swapchain_->framebuffers().size(), VK_NULL_HANDLE);
    NEXUS_INFO("Vulkan swapchain and dependent renderer resources recreated");
}

void VulkanRenderer::create_command_pool() {
    QueueFamilyIndices queue_family_indices =
        context_->find_queue_families(context_->physical_device());

    VkCommandPoolCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    create_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    create_info.queueFamilyIndex = queue_family_indices.graphics_family.value();

    check_vk(vkCreateCommandPool(
        context_->device(), &create_info, nullptr, &command_pool_),
        "Failed to create Vulkan command pool");

    NEXUS_INFO("Command pool created successfully");
}

void VulkanRenderer::create_command_buffers() {
    command_buffers_.resize(swapchain_->framebuffers().size());

    VkCommandBufferAllocateInfo allocate_info{};
    allocate_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocate_info.commandPool = command_pool_;
    allocate_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocate_info.commandBufferCount = static_cast<uint32_t>(command_buffers_.size());

    check_vk(vkAllocateCommandBuffers(
        context_->device(), &allocate_info, command_buffers_.data()),
        "Failed to allocate Vulkan command buffers");

    NEXUS_INFO("Command buffers allocated successfully");
}

void VulkanRenderer::create_sync_objects() {
    image_available_semaphores_.assign(
        kMaxFramesInFlight, VK_NULL_HANDLE);
    in_flight_fences_.assign(kMaxFramesInFlight, VK_NULL_HANDLE);
    images_in_flight_.assign(swapchain_->framebuffers().size(), VK_NULL_HANDLE);

    VkSemaphoreCreateInfo semaphore_info{};
    semaphore_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

    VkFenceCreateInfo fence_info{};
    fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    for (uint32_t i = 0; i < kMaxFramesInFlight; ++i) {
        VkSemaphore image_available = VK_NULL_HANDLE;
        VkFence in_flight = VK_NULL_HANDLE;
        try {
            check_vk(vkCreateSemaphore(
                context_->device(), &semaphore_info, nullptr,
                &image_available),
                "Failed to create image available semaphore");
            check_vk(vkCreateFence(
                context_->device(), &fence_info, nullptr, &in_flight),
                "Failed to create in-flight fence");
        } catch (...) {
            if (in_flight != VK_NULL_HANDLE)
                vkDestroyFence(context_->device(), in_flight, nullptr);
            if (image_available != VK_NULL_HANDLE)
                vkDestroySemaphore(
                    context_->device(), image_available, nullptr);
            for (uint32_t created = 0; created < i; ++created) {
                vkDestroyFence(
                    context_->device(), in_flight_fences_[created], nullptr);
                vkDestroySemaphore(
                    context_->device(),
                    image_available_semaphores_[created], nullptr);
                in_flight_fences_[created] = VK_NULL_HANDLE;
                image_available_semaphores_[created] = VK_NULL_HANDLE;
            }
            throw;
        }
        image_available_semaphores_[i] = image_available;
        in_flight_fences_[i] = in_flight;
    }

    create_render_finished_semaphores();

    NEXUS_INFO("Sync objects created successfully");
}

void VulkanRenderer::create_render_finished_semaphores() {
    render_finished_semaphores_.assign(
        swapchain_->framebuffers().size(), VK_NULL_HANDLE);

    VkSemaphoreCreateInfo semaphore_info{};
    semaphore_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

    for (size_t i = 0; i < render_finished_semaphores_.size(); ++i) {
        VkSemaphore semaphore = VK_NULL_HANDLE;
        try {
            check_vk(vkCreateSemaphore(
                context_->device(), &semaphore_info, nullptr, &semaphore),
                "Failed to create render finished semaphore");
        } catch (...) {
            for (size_t created = 0; created < i; ++created) {
                vkDestroySemaphore(
                    context_->device(),
                    render_finished_semaphores_[created], nullptr);
                render_finished_semaphores_[created] = VK_NULL_HANDLE;
            }
            throw;
        }
        render_finished_semaphores_[i] = semaphore;
    }
}

void VulkanRenderer::cleanup_render_finished_semaphores() {
    for (VkSemaphore semaphore : render_finished_semaphores_) {
        if (semaphore != VK_NULL_HANDLE) {
            vkDestroySemaphore(context_->device(), semaphore, nullptr);
        }
    }

    render_finished_semaphores_.clear();
}

void VulkanRenderer::create_descriptor_set_layout() {
    std::array<VkDescriptorSetLayoutBinding, 3> bindings{};
    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags =
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[2].binding = 2;
    bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[2].descriptorCount = 1;
    bindings[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layout_info.bindingCount = static_cast<uint32_t>(bindings.size());
    layout_info.pBindings = bindings.data();

    check_vk(vkCreateDescriptorSetLayout(
        context_->device(),
        &layout_info,
        nullptr,
        &descriptor_set_layout_),
        "Failed to create Vulkan descriptor set layout");

    NEXUS_INFO("Descriptor set layout created successfully");
}

void VulkanRenderer::log_residency_statistics() {
    const auto cpu =
        scene_.asset_manager().cpu_asset_cache_statistics();
    const auto gpu = gpu_mesh_cache_.statistics();
    const auto staging = gpu_upload_queue_
        ? gpu_upload_queue_->staging_pool_statistics()
        : nexus::rhi::vulkan::StagingBufferPoolStatistics{};
    const auto pages = gpu_buffer_page_pool_.statistics();
    const auto chunk_uploads = chunk_upload_scheduler_
        ? chunk_upload_scheduler_->statistics()
        : nexus::rhi::vulkan::ChunkGpuUploadStatistics{};
    const auto texture =
        texture_system_.statistics().residency;
    NEXUS_TRACE(
        "Memory Residency: frame={}, "
        "CpuMesh={}/{} bytes refs={} pending={} evictions={} reloads={}; "
        "GpuMesh={}/{} bytes refs={} pending={} evictions={} reloads={}; "
        "Texture={}/{} bytes entries={} pending={} evictions={} "
        "mipEvictions={} reloads={} failed={}; "
        "Staging={}/{} bytes peak={} allocations={} reuse={} discard={}; "
        "BufferPages={} pages allocated={} used={} free={} "
        "largestFree={} fragmented={} allocations={} reuse={}; "
        "ChunkUploads={} bytes={} pageAllocations={} submits={} "
        "timeline={} waitMs={:.3f} failed={}; "
        "TextureUploads={} bytes={} cancelled={}",
        gpu_cache_epoch_,
        cpu.mesh_resident_bytes, cpu.budget_bytes, cpu.reference_count,
        pending_model_uploads_.size() + pending_asset_loads_.size(),
        cpu.eviction_count, cpu.reload_count,
        gpu.resident_bytes, gpu.budget_bytes, gpu.reference_count,
        gpu.pending_upload_count, gpu.eviction_count, gpu.reload_count,
        texture.resident_bytes, texture.budget_bytes,
        texture.entry_count, texture.pending_count,
        texture.eviction_count, texture.mip_eviction_count,
        texture.reload_count, texture.failed_count,
        staging.current_bytes,
        nexus::rhi::vulkan::kDefaultStagingPoolBudget,
        staging.peak_bytes,
        staging.allocation_count, staging.reuse_count,
        staging.discard_count,
        pages.page_count, pages.allocated_bytes, pages.used_bytes,
        pages.free_bytes, pages.largest_free_range,
        pages.fragmented_bytes, pages.allocation_count,
        pages.reuse_count,
        chunk_uploads.chunk_upload_count,
        chunk_uploads.upload_bytes,
        chunk_uploads.page_allocation_count,
        chunk_uploads.queue_submit_count,
        chunk_uploads.timeline_value,
        chunk_uploads.wait_milliseconds,
        chunk_uploads.failed_upload_count,
        gpu_upload_queue_
            ? gpu_upload_queue_->statistics().image_upload_count : 0,
        gpu_upload_queue_
            ? gpu_upload_queue_->statistics().image_upload_bytes : 0,
        gpu_upload_queue_
            ? gpu_upload_queue_->statistics().image_upload_cancel_count : 0);
}

void VulkanRenderer::log_model_instance_deletion_lifecycle(
    bool before,
    Scene::ModelInstanceDeletionContext& context,
    double elapsed_milliseconds) {
    if (before)
        context.cleanup_queued =
            detach_model_runtime_resources(context);
    if (!before) sync_runtime_resource_references();
    const SceneRenderData& render_data = scene_.extract_render_data();
    const auto gpu_cache = gpu_mesh_cache_.statistics();
    const auto chunks =
        visibility_system_.chunk_residency_manager().statistics();
    const auto visibility = visibility_system_.statistics();
    const auto pages = gpu_buffer_page_pool_.statistics();
    const auto textures =
        texture_system_.statistics().residency;
    const uint64_t hi_z_history_entries =
        static_cast<uint64_t>(scene_hiz_.depth_history_valid()) +
        static_cast<uint64_t>(game_hiz_.depth_history_valid());
    uint64_t runtime_instance_references = 0;
    uint64_t runtime_pending_references = 0;
    uint64_t runtime_in_flight_references = 0;
    uint64_t runtime_warm_references = 0;
    const std::set<std::string> deleted_meshes(
        context.mesh_uuids.begin(), context.mesh_uuids.end());
    for (const auto& reference :
         model_runtime_resource_references_.snapshot()) {
        if (reference.key.type !=
                ModelRuntimeResourceType::Mesh ||
            !deleted_meshes.contains(reference.key.uuid)) {
            continue;
        }
        runtime_instance_references += reference.instance_references;
        runtime_pending_references +=
            reference.pending_upload_references;
        runtime_in_flight_references +=
            reference.renderer_in_flight_references;
        runtime_warm_references += reference.cache_warm_references;
    }

    nlohmann::json mesh_uuids = nlohmann::json::array();
    for (const std::string& mesh_uuid : context.mesh_uuids)
        mesh_uuids.push_back(mesh_uuid);

    const nlohmann::json diagnostic{
        {"event", "ModelInstanceDeletionLifecycle"},
        {"phase", before ? "Before" : "After"},
        {"gameObjectId", context.game_object_id.value()},
        {"modelUuid", context.model_uuid},
        {"meshUuids", std::move(mesh_uuids)},
        {"instanceName", context.instance_name},
        {"sceneModelInstances", scene_.model_instances().size()},
        {"sceneRenderDataModels", render_data.models.size()},
        {"pendingModelUploads", pending_model_uploads_.size()},
        {"assetLoadJobs", pending_asset_loads_.size()},
        {"gpuMeshCacheActive", gpu_cache.active_entries},
        {"gpuMeshCacheRetired", gpu_cache.retired_entries},
        {"gpuMeshCacheReferences", gpu_cache.reference_count},
        {"chunkStates",
         {{"unloaded", chunks.unloaded},
          {"queuedForRead", chunks.queued_for_read},
          {"readingArtifact", chunks.reading_artifact},
          {"readyForUpload", chunks.ready_for_upload},
          {"uploading", chunks.uploading},
          {"resident", chunks.resident},
          {"queuedForEviction", chunks.queued_for_eviction},
          {"failed", chunks.failed}}},
        {"residentChunks", chunks.resident},
        {"chunkResidentBytes", chunks.resident_bytes},
        {"chunkReferences", chunks.reference_count},
        {"gpuPageUsedBytes", pages.used_bytes},
        {"textureReferences", textures.reference_count},
        {"runtimeInstanceReferences", runtime_instance_references},
        {"runtimePendingReferences", runtime_pending_references},
        {"runtimeInFlightReferences", runtime_in_flight_references},
        {"runtimeWarmReferences", runtime_warm_references},
        {"meshletHistoryEntries",
         visibility.visibility_history_entries},
        {"chunkRequestHistoryEntries",
         visibility.request_history_entries},
        {"hiZHistoryEntries", hi_z_history_entries},
        {"deleteElapsedMs", elapsed_milliseconds},
    };
    // This diagnostic contains per-Mesh UUID detail and can be very large for
    // industrial models. Keep it in the full Trace log instead of blocking
    // the editor console and UI thread.
    NEXUS_TRACE("MODEL_DELETE_DIAGNOSTIC {}", diagnostic.dump());
}

size_t VulkanRenderer::detach_model_runtime_resources(
    Scene::ModelInstanceDeletionContext& context) {
    if (context.model_uuid.empty()) return 0;
    if (context.detach_all_model_instances)
        runtime_detached_model_uuids_.insert(context.model_uuid);

    if (context.game_object_id.valid()) {
        instance_reference_collections_.erase(context.game_object_id.value());
        model_runtime_resource_references_.remove_owner(
            ModelRuntimeReferenceClass::Instance,
            "instance:" + context.game_object_id.value());
    }

    size_t cancelled_pending_uploads = 0;
    for (const auto& pending : pending_model_uploads_) {
        if (!pending || pending->model_ref.uuid != context.model_uuid ||
            (!context.detach_all_model_instances &&
             pending->create_info.game_object_id != context.game_object_id))
            continue;
        pending->cancelled = true;
        pending->error = "RuntimeDetached";
        model_runtime_resource_references_.remove_owner(
            ModelRuntimeReferenceClass::PendingUpload,
            "pending:" + std::to_string(
                pending->reference_version));
        ++cancelled_pending_uploads;
    }

    size_t cancelled_asset_loads = 0;
    for (const auto& pending : pending_asset_loads_) {
        if (!pending || pending->model_ref.uuid != context.model_uuid ||
            (!context.detach_all_model_instances &&
             pending->game_object_id != context.game_object_id))
            continue;
        if (pending->job) pending->job->cancel();
        ++cancelled_asset_loads;
    }

    std::unordered_set<std::string> deleted_meshes(
        context.mesh_uuids.begin(), context.mesh_uuids.end());
    size_t cleanup_chunks_queued = 0;
    uint64_t cleanup_bytes_queued = 0;
    for (const auto& mesh : gpu_mesh_cache_.snapshot()) {
        if (!mesh ||
            !deleted_meshes.contains(mesh->source_handle().uuid))
            continue;
        const auto reference = model_runtime_resource_references_.find({
            ModelRuntimeResourceType::Mesh,
            mesh->source_handle().uuid});
        if (!context.detach_all_model_instances &&
            reference.instance_references > 1)
            continue;
        for (uint32_t chunk = 0;
             chunk < mesh->chunks().size();
             ++chunk) {
            const auto duplicate = std::find_if(
                pending_chunk_cleanup_.begin(),
                pending_chunk_cleanup_.end(),
                [&](const PendingChunkCleanup& pending) {
                    return pending.mesh_uuid ==
                            mesh->source_handle().uuid &&
                        pending.chunk_index == chunk;
                });
            if (duplicate != pending_chunk_cleanup_.end())
                continue;
            pending_chunk_cleanup_.push_back({
                mesh,
                mesh->source_handle().uuid,
                chunk,
                gpu_cache_epoch_ + kMaxFramesInFlight});
            ++cleanup_chunks_queued;
            cleanup_bytes_queued += mesh->chunk_gpu_bytes(chunk);
        }
    }
    runtime_cleanup_statistics_.pending_chunks =
        pending_chunk_cleanup_.size();
    if (!model_delete_performance_.active ||
        model_delete_performance_.model_uuid != context.model_uuid) {
        model_delete_performance_ = {};
        model_delete_performance_.model_uuid = context.model_uuid;
        model_delete_performance_.active = true;
    }
    model_delete_performance_.cleanup_queued_bytes +=
        cleanup_bytes_queued;
    context.cleanup_queued_bytes = cleanup_bytes_queued;

    NEXUS_INFO(
        "Model RuntimeDetached: model_uuid='{}' gameObjectId='{}' "
        "instance='{}' meshes={} cancelledAssetLoads={} "
        "cancelledPendingUploads={} cleanupChunksQueued={}",
        context.model_uuid,
        context.game_object_id.value(),
        context.instance_name,
        context.mesh_uuids.size(),
        cancelled_asset_loads,
        cancelled_pending_uploads,
        cleanup_chunks_queued);
    return cleanup_chunks_queued;
}

void VulkanRenderer::update_model_delete_performance(
    float delta_time) {
    if (!model_delete_performance_.active ||
        delta_time <= 0.0f || delta_time >= 1.0f)
        return;
    auto& performance = model_delete_performance_;
    const double frame_ms =
        static_cast<double>(delta_time) * 1000.0;
    const auto visibility = visibility_system_.statistics();
    performance.chunk_candidate_after_delete =
        visibility.demand.chunk_candidates;
    if (performance.cleaning) {
        performance.during_seconds += delta_time;
        ++performance.during_frames;
        performance.during_max_milliseconds = std::max(
            performance.during_max_milliseconds, frame_ms);
        if (pending_chunk_cleanup_.empty() &&
            visibility.demand.chunk_candidates == 0) {
            performance.cleaning = false;
            NEXUS_INFO(
                "MODEL_DELETE_PERF phase=RuntimeClean "
                "model_uuid='{}' ChunkCandidateAfterDelete={} "
                "FrameTimeDuringDeleteAvg={:.3f} ms "
                "FrameTimeDuringDeleteMax={:.3f} ms",
                performance.model_uuid,
                performance.chunk_candidate_after_delete,
                performance.during_frames > 0
                    ? performance.during_seconds * 1000.0 /
                        performance.during_frames : 0.0,
                performance.during_max_milliseconds);
        }
        return;
    }
    performance.after_seconds += delta_time;
    ++performance.after_frames;
    performance.after_max_milliseconds = std::max(
        performance.after_max_milliseconds, frame_ms);
    if (performance.after_frames < 120) return;
    const nlohmann::json result{
        {"event", "ModelDeletePerformance"},
        {"modelUuid", performance.model_uuid},
        {"cleanupQueuedBytes", performance.cleanup_queued_bytes},
        {"gpuResourceReleasedBytes", performance.gpu_released_bytes},
        {"chunkCandidateAfterDelete",
            performance.chunk_candidate_after_delete},
        {"frameTimeDuringDeleteMs",
            performance.during_frames > 0
                ? performance.during_seconds * 1000.0 /
                    performance.during_frames : 0.0},
        {"frameTimeDuringDeleteMaxMs",
            performance.during_max_milliseconds},
        {"frameTimeAfterDeleteMs",
            performance.after_seconds * 1000.0 /
                performance.after_frames},
        {"frameTimeAfterDeleteMaxMs",
            performance.after_max_milliseconds},
        {"afterSampleFrames", performance.after_frames},
    };
    NEXUS_INFO("MODEL_DELETE_PERF_JSON {}", result.dump());
    performance.active = false;
}

void VulkanRenderer::process_runtime_resource_cleanup() {
    constexpr uint64_t kMaximumChunkRangesPerFrame = 32;
    constexpr uint64_t kMaximumVulkanResourcesPerFrame = 16;
    constexpr uint64_t kMaximumBytesPerFrame =
        64ull * 1024ull * 1024ull;

    uint64_t frame_ranges = 0;
    uint64_t frame_vulkan_resources = 0;
    uint64_t frame_bytes = 0;

    for (auto iterator = pending_chunk_cleanup_.begin();
         iterator != pending_chunk_cleanup_.end();) {
        if (iterator->release_after_epoch > gpu_cache_epoch_) {
            ++iterator;
            continue;
        }
        const ModelRuntimeResourceKey key{
            ModelRuntimeResourceType::Chunk,
            iterator->mesh_uuid,
            iterator->chunk_index};
        const auto references =
            model_runtime_resource_references_.find(key);
        if (references.instance_references > 0 ||
            references.pending_upload_references > 0) {
            iterator = pending_chunk_cleanup_.erase(iterator);
            continue;
        }
        if (references.renderer_in_flight_references > 0) {
            ++iterator;
            continue;
        }
        const auto mesh = iterator->mesh.lock();
        if (!mesh || iterator->chunk_index >= mesh->chunks().size()) {
            iterator = pending_chunk_cleanup_.erase(iterator);
            continue;
        }
        const uint64_t chunk_bytes =
            mesh->chunk_gpu_bytes(iterator->chunk_index);
        const uint32_t range_count =
            mesh->chunk_allocation_count(iterator->chunk_index);
        if (range_count == 0) {
            iterator = pending_chunk_cleanup_.erase(iterator);
            continue;
        }
        if (frame_ranges + range_count >
                kMaximumChunkRangesPerFrame ||
            frame_vulkan_resources + range_count >
                kMaximumVulkanResourcesPerFrame ||
            frame_bytes + chunk_bytes > kMaximumBytesPerFrame)
            break;

        nexus::rhi::vulkan::GpuMeshChunkReleaseResult released;
        std::string error;
        if (!mesh->set_chunk_resident(
                iterator->chunk_index,
                false,
                context_->physical_device(),
                context_->device(),
                *gpu_upload_queue_,
                &error,
                &released)) {
            NEXUS_WARN(
                "Runtime cleanup deferred: mesh_uuid='{}' chunk={} {}",
                iterator->mesh_uuid,
                iterator->chunk_index,
                error);
            ++iterator;
            continue;
        }
        if (!released.released_anything()) {
            ++iterator;
            continue;
        }
        frame_ranges += released.range_count;
        frame_vulkan_resources += released.range_count;
        frame_bytes += released.bytes;
        iterator = pending_chunk_cleanup_.erase(iterator);
    }

    const auto cpu_before =
        scene_.asset_manager().cpu_asset_cache_statistics();
    const uint64_t cpu_released =
        scene_.asset_manager().cpu_asset_cache().collect_unused(
            gpu_cache_epoch_,
            kMaximumVulkanResourcesPerFrame -
                std::min(
                    frame_vulkan_resources,
                    kMaximumVulkanResourcesPerFrame),
            kMaximumBytesPerFrame - frame_bytes);
    const auto cpu_after =
        scene_.asset_manager().cpu_asset_cache_statistics();
    const uint64_t cpu_bytes =
        cpu_before.resident_bytes > cpu_after.resident_bytes
        ? cpu_before.resident_bytes - cpu_after.resident_bytes : 0;
    frame_bytes += cpu_bytes;

    const uint64_t remaining_resources =
        kMaximumVulkanResourcesPerFrame -
        std::min(
            frame_vulkan_resources,
            kMaximumVulkanResourcesPerFrame);
    const uint64_t remaining_bytes =
        kMaximumBytesPerFrame -
        std::min(frame_bytes, kMaximumBytesPerFrame);
    const auto gpu_retired = gpu_mesh_cache_.collect_garbage(
        gpu_cache_epoch_, remaining_resources, remaining_bytes);
    frame_vulkan_resources += gpu_retired.resources;
    frame_bytes += gpu_retired.bytes;

    const auto gpu_unused = gpu_mesh_cache_.collect_unused(
        gpu_cache_epoch_,
        kMaximumVulkanResourcesPerFrame -
            std::min(
                frame_vulkan_resources,
                kMaximumVulkanResourcesPerFrame),
        kMaximumBytesPerFrame -
            std::min(frame_bytes, kMaximumBytesPerFrame));
    frame_vulkan_resources += gpu_unused.resources;
    frame_bytes += gpu_unused.bytes;

    runtime_cleanup_statistics_.pending_chunks =
        pending_chunk_cleanup_.size();
    runtime_cleanup_statistics_.chunk_ranges_released += frame_ranges;
    runtime_cleanup_statistics_.vulkan_resources_released +=
        frame_vulkan_resources;
    runtime_cleanup_statistics_.bytes_released += frame_bytes;
    runtime_cleanup_statistics_.cpu_resources_released += cpu_released;
    if (model_delete_performance_.active && frame_bytes > 0) {
        model_delete_performance_.gpu_released_bytes += frame_bytes;
        NEXUS_TRACE(
            "MODEL_DELETE_PERF GpuResourceReleasedPerFrame: "
            "frame={} model_uuid='{}' resources={} bytes={}",
            gpu_cache_epoch_,
            model_delete_performance_.model_uuid,
            frame_vulkan_resources,
            frame_bytes);
    }

    if (frame_ranges > 0 || frame_vulkan_resources > 0 ||
        cpu_released > 0 || gpu_cache_epoch_ % 300 == 0) {
        const auto texture = texture_system_.statistics();
        NEXUS_TRACE(
            "RuntimeResourceCleanup: frame={} PendingChunk={} "
            "ChunkRangeReleased={} VulkanResourceReleased={} "
            "CpuResourceReleased={} BytesReleased={} "
            "TextureRetired={} TextureCleanupResources={} "
            "TextureCleanupBytes={}",
            gpu_cache_epoch_,
            pending_chunk_cleanup_.size(),
            frame_ranges,
            frame_vulkan_resources,
            cpu_released,
            frame_bytes,
            texture.retired_textures,
            texture.cleanup_resources,
            texture.cleanup_bytes);
    }
}

void VulkanRenderer::create_graphics_pipeline() {
    const std::string vertex_shader_path =
        (editor_runtime_context_.shader_root / "mesh.vert.spv").string();
    const std::string fragment_shader_path =
        (editor_runtime_context_.shader_root / "mesh.frag.spv").string();
    const std::string sky_vertex_shader_path =
        (editor_runtime_context_.shader_root /
            "procedural_sky.vert.spv").string();
    const std::string sky_fragment_shader_path =
        (editor_runtime_context_.shader_root /
            "procedural_sky.frag.spv").string();
    const std::string grid_vertex_shader_path =
        (editor_runtime_context_.shader_root / "grid.vert.spv").string();
    const std::string grid_fragment_shader_path =
        (editor_runtime_context_.shader_root / "grid.frag.spv").string();

    std::vector<char> vertex_shader_code = read_file(vertex_shader_path);
    std::vector<char> fragment_shader_code = read_file(fragment_shader_path);
    std::vector<char> sky_vertex_shader_code =
        read_file(sky_vertex_shader_path);
    std::vector<char> sky_fragment_shader_code =
        read_file(sky_fragment_shader_path);
    std::vector<char> grid_vertex_shader_code =
        read_file(grid_vertex_shader_path);
    std::vector<char> grid_fragment_shader_code =
        read_file(grid_fragment_shader_path);

    VkShaderModule vertex_shader_module =
        create_shader_module(vertex_shader_code);
    VkShaderModule fragment_shader_module =
        create_shader_module(fragment_shader_code);
    VkShaderModule sky_vertex_shader_module =
        create_shader_module(sky_vertex_shader_code);
    VkShaderModule sky_fragment_shader_module =
        create_shader_module(sky_fragment_shader_code);
    VkShaderModule grid_vertex_shader_module =
        create_shader_module(grid_vertex_shader_code);
    VkShaderModule grid_fragment_shader_module =
        create_shader_module(grid_fragment_shader_code);

    VkPipelineShaderStageCreateInfo vertex_stage{};
    vertex_stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    vertex_stage.stage = VK_SHADER_STAGE_VERTEX_BIT;
    vertex_stage.module = vertex_shader_module;
    vertex_stage.pName = "main";

    VkPipelineShaderStageCreateInfo fragment_stage{};
    fragment_stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    fragment_stage.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    fragment_stage.module = fragment_shader_module;
    fragment_stage.pName = "main";

    VkPipelineShaderStageCreateInfo shader_stages[] = {
        vertex_stage,
        fragment_stage
    };

    std::array<VkVertexInputBindingDescription, 2> binding_descriptions{};
    binding_descriptions[0].binding = 0;
    binding_descriptions[0].stride = sizeof(Vertex);
    binding_descriptions[0].inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    binding_descriptions[1].binding = 1;
    binding_descriptions[1].stride = sizeof(GpuInstanceData);
    binding_descriptions[1].inputRate = VK_VERTEX_INPUT_RATE_INSTANCE;

    std::array<VkVertexInputAttributeDescription, 15> attribute_descriptions{};
    attribute_descriptions[0].binding = 0;
    attribute_descriptions[0].location = 0;
    attribute_descriptions[0].format = VK_FORMAT_R32G32B32_SFLOAT;
    attribute_descriptions[0].offset = offsetof(Vertex, position);

    attribute_descriptions[1].binding = 0;
    attribute_descriptions[1].location = 1;
    attribute_descriptions[1].format = VK_FORMAT_R32G32B32_SFLOAT;
    attribute_descriptions[1].offset = offsetof(Vertex, color);

    attribute_descriptions[2].binding = 0;
    attribute_descriptions[2].location = 2;
    attribute_descriptions[2].format = VK_FORMAT_R32G32B32_SFLOAT;
    attribute_descriptions[2].offset = offsetof(Vertex, normal);
    attribute_descriptions[3].binding = 0;
    attribute_descriptions[3].location = 3;
    attribute_descriptions[3].format = VK_FORMAT_R32G32_SFLOAT;
    attribute_descriptions[3].offset = offsetof(Vertex, texcoord0);
    attribute_descriptions[4].binding = 0;
    attribute_descriptions[4].location = 4;
    attribute_descriptions[4].format = VK_FORMAT_R32G32_SFLOAT;
    attribute_descriptions[4].offset = offsetof(Vertex, texcoord1);
    for (uint32_t column = 0; column < 4; ++column) {
        attribute_descriptions[5 + column] = {
            5 + column,
            1,
            VK_FORMAT_R32G32B32A32_SFLOAT,
            static_cast<uint32_t>(
                offsetof(GpuInstanceData, model) +
                column * sizeof(glm::vec4)),
        };
        attribute_descriptions[9 + column] = {
            9 + column,
            1,
            VK_FORMAT_R32G32B32A32_SFLOAT,
            static_cast<uint32_t>(
                offsetof(GpuInstanceData, normal_matrix) +
                column * sizeof(glm::vec4)),
        };
    }
    attribute_descriptions[13] = {
        13, 1, VK_FORMAT_R32G32B32A32_SFLOAT,
        offsetof(GpuInstanceData, base_color)};
    attribute_descriptions[14] = {
        14, 1, VK_FORMAT_R32G32B32A32_SFLOAT,
        offsetof(GpuInstanceData, material_factors)};

    VkPipelineVertexInputStateCreateInfo vertex_input{};
    vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertex_input.vertexBindingDescriptionCount =
        static_cast<uint32_t>(binding_descriptions.size());
    vertex_input.pVertexBindingDescriptions = binding_descriptions.data();
    vertex_input.vertexAttributeDescriptionCount = static_cast<uint32_t>(std::size(attribute_descriptions));
    vertex_input.pVertexAttributeDescriptions = attribute_descriptions.data();

    VkPipelineInputAssemblyStateCreateInfo input_assembly{};
    input_assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    input_assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    input_assembly.primitiveRestartEnable = VK_FALSE;

    VkPipelineViewportStateCreateInfo viewport_state{};
    viewport_state.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport_state.viewportCount = 1;
    viewport_state.pViewports = nullptr;
    viewport_state.scissorCount = 1;
    viewport_state.pScissors = nullptr;

    VkDynamicState dynamic_states[] = {
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR
    };

    VkPipelineDynamicStateCreateInfo dynamic_state{};
    dynamic_state.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic_state.dynamicStateCount = static_cast<uint32_t>(std::size(dynamic_states));
    dynamic_state.pDynamicStates = dynamic_states;

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.depthClampEnable = VK_FALSE;
    rasterizer.rasterizerDiscardEnable = VK_FALSE;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.lineWidth = 1.0f;
    rasterizer.cullMode = VK_CULL_MODE_BACK_BIT;
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterizer.depthBiasEnable = VK_FALSE;

    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.sampleShadingEnable = VK_FALSE;
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo depth_stencil{};
    depth_stencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth_stencil.depthTestEnable = VK_TRUE;
    depth_stencil.depthWriteEnable = VK_TRUE;
    depth_stencil.depthCompareOp = VK_COMPARE_OP_LESS;
    depth_stencil.depthBoundsTestEnable = VK_FALSE;
    depth_stencil.stencilTestEnable = VK_FALSE;

    VkPipelineColorBlendAttachmentState color_blend_attachment{};
    color_blend_attachment.colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT |
        VK_COLOR_COMPONENT_G_BIT |
        VK_COLOR_COMPONENT_B_BIT |
        VK_COLOR_COMPONENT_A_BIT;
    color_blend_attachment.blendEnable = VK_FALSE;

    VkPipelineColorBlendStateCreateInfo color_blending{};
    color_blending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    color_blending.logicOpEnable = VK_FALSE;
    color_blending.attachmentCount = 1;
    color_blending.pAttachments = &color_blend_attachment;

    VkPipelineLayoutCreateInfo pipeline_layout_info{};
    pipeline_layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    const std::array<VkDescriptorSetLayout, 2> descriptor_layouts{
        descriptor_set_layout_,
        texture_system_.descriptor_set_layout()};
    pipeline_layout_info.setLayoutCount =
        static_cast<uint32_t>(descriptor_layouts.size());
    pipeline_layout_info.pSetLayouts = descriptor_layouts.data();

    VkPushConstantRange push_constant_range{};
    push_constant_range.stageFlags =
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    push_constant_range.offset = 0;
    push_constant_range.size = sizeof(PushConstantObject);
    pipeline_layout_info.pushConstantRangeCount = 1;
    pipeline_layout_info.pPushConstantRanges = &push_constant_range;

    check_vk(vkCreatePipelineLayout(
        context_->device(),
        &pipeline_layout_info,
        nullptr,
        &pipeline_layout_),
        "Failed to create Vulkan pipeline layout");

    VkGraphicsPipelineCreateInfo pipeline_info{};
    pipeline_info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipeline_info.stageCount = 2;
    pipeline_info.pStages = shader_stages;
    pipeline_info.pVertexInputState = &vertex_input;
    pipeline_info.pInputAssemblyState = &input_assembly;
    pipeline_info.pViewportState = &viewport_state;
    pipeline_info.pRasterizationState = &rasterizer;
    pipeline_info.pMultisampleState = &multisampling;
    pipeline_info.pDepthStencilState = &depth_stencil;
    pipeline_info.pColorBlendState = &color_blending;
    pipeline_info.pDynamicState = &dynamic_state;
    pipeline_info.layout = pipeline_layout_;
    pipeline_info.renderPass = offscreen_render_target_.render_pass();
    pipeline_info.subpass = 0;
    pipeline_info.basePipelineHandle = VK_NULL_HANDLE;

    const auto create_pipeline = [&](VkCullModeFlags cull_mode,
                                     bool alpha_blend,
                                     VkPipeline* pipeline,
                                     const char* failure_message) {
        rasterizer.cullMode = cull_mode;
        depth_stencil.depthWriteEnable = alpha_blend ? VK_FALSE : VK_TRUE;
        color_blend_attachment.blendEnable =
            alpha_blend ? VK_TRUE : VK_FALSE;
        color_blend_attachment.srcColorBlendFactor =
            VK_BLEND_FACTOR_SRC_ALPHA;
        color_blend_attachment.dstColorBlendFactor =
            VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        color_blend_attachment.colorBlendOp = VK_BLEND_OP_ADD;
        color_blend_attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        color_blend_attachment.dstAlphaBlendFactor =
            VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        color_blend_attachment.alphaBlendOp = VK_BLEND_OP_ADD;
        check_vk(vkCreateGraphicsPipelines(
            context_->device(),
            VK_NULL_HANDLE,
            1,
            &pipeline_info,
            nullptr,
            pipeline),
            failure_message);
    };

    create_pipeline(
        VK_CULL_MODE_BACK_BIT,
        false,
        &graphics_pipeline_,
        "Failed to create opaque Vulkan graphics pipeline");
    create_pipeline(
        VK_CULL_MODE_NONE,
        false,
        &double_sided_pipeline_,
        "Failed to create double-sided Vulkan graphics pipeline");
    create_pipeline(
        VK_CULL_MODE_BACK_BIT,
        true,
        &blend_pipeline_,
        "Failed to create alpha-blend Vulkan graphics pipeline");
    create_pipeline(
        VK_CULL_MODE_NONE,
        true,
        &blend_double_sided_pipeline_,
        "Failed to create double-sided alpha-blend Vulkan graphics pipeline");

    VkPipelineShaderStageCreateInfo sky_vertex_stage = vertex_stage;
    sky_vertex_stage.module = sky_vertex_shader_module;
    VkPipelineShaderStageCreateInfo sky_fragment_stage = fragment_stage;
    sky_fragment_stage.module = sky_fragment_shader_module;
    const VkPipelineShaderStageCreateInfo sky_stages[] = {
        sky_vertex_stage, sky_fragment_stage};
    VkPipelineVertexInputStateCreateInfo sky_vertex_input{};
    sky_vertex_input.sType =
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    pipeline_info.pStages = sky_stages;
    pipeline_info.pVertexInputState = &sky_vertex_input;
    rasterizer.cullMode = VK_CULL_MODE_NONE;
    depth_stencil.depthTestEnable = VK_FALSE;
    depth_stencil.depthWriteEnable = VK_FALSE;
    color_blend_attachment.blendEnable = VK_FALSE;
    check_vk(vkCreateGraphicsPipelines(
        context_->device(), VK_NULL_HANDLE, 1, &pipeline_info, nullptr,
        &procedural_sky_pipeline_),
        "Failed to create procedural sky Vulkan graphics pipeline");

    VkPipelineShaderStageCreateInfo grid_vertex_stage = vertex_stage;
    grid_vertex_stage.module = grid_vertex_shader_module;
    VkPipelineShaderStageCreateInfo grid_fragment_stage = fragment_stage;
    grid_fragment_stage.module = grid_fragment_shader_module;
    const VkPipelineShaderStageCreateInfo grid_stages[] = {
        grid_vertex_stage, grid_fragment_stage};
    pipeline_info.pStages = grid_stages;
    pipeline_info.pVertexInputState = &sky_vertex_input;
    rasterizer.cullMode = VK_CULL_MODE_NONE;
    depth_stencil.depthTestEnable = VK_TRUE;
    depth_stencil.depthWriteEnable = VK_FALSE;
    depth_stencil.depthCompareOp = VK_COMPARE_OP_LESS;
    color_blend_attachment.blendEnable = VK_TRUE;
    color_blend_attachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    color_blend_attachment.dstColorBlendFactor =
        VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    color_blend_attachment.colorBlendOp = VK_BLEND_OP_ADD;
    color_blend_attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    color_blend_attachment.dstAlphaBlendFactor =
        VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    color_blend_attachment.alphaBlendOp = VK_BLEND_OP_ADD;
    check_vk(vkCreateGraphicsPipelines(
        context_->device(), VK_NULL_HANDLE, 1, &pipeline_info, nullptr,
        &procedural_grid_pipeline_),
        "Failed to create procedural grid Vulkan graphics pipeline");

    vkDestroyShaderModule(
        context_->device(), grid_fragment_shader_module, nullptr);
    vkDestroyShaderModule(
        context_->device(), grid_vertex_shader_module, nullptr);
    vkDestroyShaderModule(
        context_->device(), sky_fragment_shader_module, nullptr);
    vkDestroyShaderModule(
        context_->device(), sky_vertex_shader_module, nullptr);
    vkDestroyShaderModule(context_->device(), fragment_shader_module, nullptr);
    vkDestroyShaderModule(context_->device(), vertex_shader_module, nullptr);

    NEXUS_INFO("Graphics pipeline created successfully");
#ifndef NEXUS_STANDALONE_RENDERER
    selection_outline_.initialize(context_, offscreen_render_target_,
        descriptor_set_layout_, texture_system_.descriptor_set_layout(),
        editor_runtime_context_.shader_root);
#endif
}

void VulkanRenderer::cleanup_graphics_pipeline() {
#ifndef NEXUS_STANDALONE_RENDERER
    selection_outline_.cleanup();
#endif
    if (procedural_grid_pipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(
            context_->device(), procedural_grid_pipeline_, nullptr);
        procedural_grid_pipeline_ = VK_NULL_HANDLE;
    }
    if (procedural_sky_pipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(
            context_->device(), procedural_sky_pipeline_, nullptr);
        procedural_sky_pipeline_ = VK_NULL_HANDLE;
    }
    if (blend_double_sided_pipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(
            context_->device(), blend_double_sided_pipeline_, nullptr);
        blend_double_sided_pipeline_ = VK_NULL_HANDLE;
    }
    if (blend_pipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(context_->device(), blend_pipeline_, nullptr);
        blend_pipeline_ = VK_NULL_HANDLE;
    }
    if (double_sided_pipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(
            context_->device(), double_sided_pipeline_, nullptr);
        double_sided_pipeline_ = VK_NULL_HANDLE;
    }
    if (graphics_pipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(context_->device(), graphics_pipeline_, nullptr);
        graphics_pipeline_ = VK_NULL_HANDLE;
    }

    if (pipeline_layout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(context_->device(), pipeline_layout_, nullptr);
        pipeline_layout_ = VK_NULL_HANDLE;
    }
}

/* Legacy entry points retained out of compilation only for a focused diff. */
#if 0
void VulkanRenderer::create_editor_grid() {
    MeshData grid_mesh_data = create_editor_grid_mesh_data();
    editor_grid_mesh_ = std::make_unique<VulkanMesh>();
    editor_grid_mesh_->create(
        context_->physical_device(),
        context_->device(),
        grid_mesh_data.vertices,
        grid_mesh_data.indices);

    NEXUS_INFO("Editor ground grid created successfully");
}

void VulkanRenderer::cleanup_editor_grid() {
    if (editor_grid_mesh_) {
        editor_grid_mesh_->destroy();
        editor_grid_mesh_.reset();
    }
}
#endif

VkShaderModule VulkanRenderer::create_shader_module(const std::vector<char>& code) {
    VkShaderModuleCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    create_info.codeSize = code.size();
    create_info.pCode = reinterpret_cast<const uint32_t*>(code.data());

    VkShaderModule shader_module = VK_NULL_HANDLE;
    check_vk(vkCreateShaderModule(
        context_->device(),
        &create_info,
        nullptr,
        &shader_module),
        "Failed to create Vulkan shader module");

    return shader_module;
}

void VulkanRenderer::create_uniform_buffers() {
    create_camera_uniform_buffers(
        uniform_buffers_,
        uniform_buffer_memories_,
        uniform_buffers_mapped_);
    create_camera_uniform_buffers(
        game_uniform_buffers_,
        game_uniform_buffer_memories_,
        game_uniform_buffers_mapped_);

    NEXUS_INFO("Uniform buffers created successfully");
}

void VulkanRenderer::cleanup_uniform_buffers() {
    cleanup_camera_uniform_buffers(
        uniform_buffers_,
        uniform_buffer_memories_,
        uniform_buffers_mapped_);
    cleanup_camera_uniform_buffers(
        game_uniform_buffers_,
        game_uniform_buffer_memories_,
        game_uniform_buffers_mapped_);
}

void VulkanRenderer::create_descriptor_pool() {
    const uint32_t count =
        static_cast<uint32_t>(swapchain_->framebuffers().size() * 2);
    std::array<VkDescriptorPoolSize, 2> pool_sizes{{
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, count},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, count * 2}}};

    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.poolSizeCount = static_cast<uint32_t>(pool_sizes.size());
    pool_info.pPoolSizes = pool_sizes.data();
    pool_info.maxSets = static_cast<uint32_t>(swapchain_->framebuffers().size() * 2);

    check_vk(vkCreateDescriptorPool(
        context_->device(),
        &pool_info,
        nullptr,
        &descriptor_pool_),
        "Failed to create Vulkan descriptor pool");

    NEXUS_INFO("Descriptor pool created successfully");
}

void VulkanRenderer::cleanup_descriptor_pool() {
    if (descriptor_pool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(context_->device(), descriptor_pool_, nullptr);
        descriptor_pool_ = VK_NULL_HANDLE;
    }

    descriptor_sets_.clear();
    game_descriptor_sets_.clear();
}

void VulkanRenderer::create_descriptor_sets() {
    create_camera_descriptor_sets(descriptor_sets_, uniform_buffers_);
    create_camera_descriptor_sets(game_descriptor_sets_, game_uniform_buffers_);
    NEXUS_INFO("Descriptor sets created successfully");
}

void VulkanRenderer::create_camera_descriptor_sets(
    std::vector<VkDescriptorSet>& descriptor_sets,
    const std::vector<VkBuffer>& buffers) {
    std::vector<VkDescriptorSetLayout> layouts(
        swapchain_->framebuffers().size(),
        descriptor_set_layout_);

    VkDescriptorSetAllocateInfo allocate_info{};
    allocate_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocate_info.descriptorPool = descriptor_pool_;
    allocate_info.descriptorSetCount = static_cast<uint32_t>(layouts.size());
    allocate_info.pSetLayouts = layouts.data();

    descriptor_sets.resize(layouts.size());
    check_vk(vkAllocateDescriptorSets(
        context_->device(),
        &allocate_info,
        descriptor_sets.data()),
        "Failed to allocate Vulkan descriptor sets");

    for (size_t i = 0; i < descriptor_sets.size(); ++i) {
        VkDescriptorBufferInfo buffer_info{};
        buffer_info.buffer = buffers[i];
        buffer_info.offset = 0;
        buffer_info.range = sizeof(UniformBufferObject);

        VkWriteDescriptorSet descriptor_write{};
        descriptor_write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descriptor_write.dstSet = descriptor_sets[i];
        descriptor_write.dstBinding = 0;
        descriptor_write.dstArrayElement = 0;
        descriptor_write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        descriptor_write.descriptorCount = 1;
        descriptor_write.pBufferInfo = &buffer_info;

        vkUpdateDescriptorSets(context_->device(), 1, &descriptor_write, 0, nullptr);
        update_shadow_descriptor(descriptor_sets[i]);
    }
}

void VulkanRenderer::update_shadow_descriptor(VkDescriptorSet descriptor_set) {
    const VkDescriptorImageInfo* image =
        directional_shadow_system_.descriptor_image_info();
    const VkDescriptorImageInfo* raw_image =
        directional_shadow_system_.raw_descriptor_image_info();
    if (descriptor_set == VK_NULL_HANDLE || image == nullptr ||
        raw_image == nullptr) return;
    std::array<VkWriteDescriptorSet, 2> writes{};
    for (std::uint32_t i = 0; i < writes.size(); ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = descriptor_set;
        writes[i].dstBinding = i + 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[i].descriptorCount = 1;
    }
    writes[0].pImageInfo = image;
    writes[1].pImageInfo = raw_image;
    vkUpdateDescriptorSets(context_->device(),
        static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
}

void VulkanRenderer::update_uniform_buffer(
    uint32_t image_index,
    float delta_time) {
    // One authoritative Runtime Tick occurs before either Scene View or Game
    // View consumes SceneRenderData. View rendering never advances Runtime.
#ifndef NEXUS_STANDALONE_RENDERER
    if (!imgui_layer_.update_play_runtime(delta_time)) scene_.update(delta_time);
#endif
    update_camera_uniform_buffers(image_index);
}

void VulkanRenderer::update_camera_uniform_buffers(uint32_t image_index) {
    const SceneRenderData& render_data = scene_.extract_render_data();
    glm::vec3 light_direction(0.0f, -1.0f, 0.0f);
    glm::vec3 light_color(0.0f);
    const SceneDirectionalLightRenderData& directional_light =
        render_data.directional_light;
    if (directional_light.game_object_id.valid() && directional_light.active) {
        light_direction = glm::normalize(
            directional_light.transform.rotation *
            glm::vec3(0.0f, 0.0f, -1.0f));
        light_color = directional_light.color * directional_light.intensity;
    }

    current_directional_shadow_view_ = {};
    const bool shadow_resource_ready =
        directional_shadow_system_.enabled() &&
        directional_shadow_system_.depth_pass() != nullptr;
    if (directional_light.game_object_id.valid() &&
        directional_light.active && directional_light.cast_shadows &&
        shadow_resource_ready) {
        SceneCameraRenderData scene_shadow_camera;
        scene_shadow_camera.game_object_id = GameObjectId::from_string(
            "editor:scene-view-camera");
        scene_shadow_camera.active = true;
        scene_shadow_camera.transform.position = editor_camera_.position();
        scene_shadow_camera.transform.rotation = glm::quat_cast(
            glm::inverse(editor_camera_.view_matrix()));
        scene_shadow_camera.field_of_view_degrees =
            editor_camera_.field_of_view_degrees();
        scene_shadow_camera.near_plane = editor_camera_.near_plane();
        scene_shadow_camera.far_plane = editor_camera_.far_plane();
        std::optional<SceneCameraRenderData> game_shadow_camera;
        if (render_data.camera.game_object_id.valid() &&
            render_data.camera.active)
            game_shadow_camera = render_data.camera;
#ifdef NEXUS_STANDALONE_RENDERER
        scene_shadow_camera = render_data.camera;
        game_shadow_camera.reset();
#endif
        current_directional_shadow_view_ =
            nexus::scene::DirectionalShadowViewBuilder::build({
                directional_light,
                scene_shadow_camera,
                game_shadow_camera,
                Aabb::invalid(),
                std::max(offscreen_render_target_.extent().width,
                         game_render_target_.extent().width),
                std::max(offscreen_render_target_.extent().height,
                         game_render_target_.extent().height),
                directional_light.shadow_distance,
                directional_light.shadow_resolution});
    }

    VkExtent2D scene_extent = offscreen_render_target_.extent();
    float scene_aspect_ratio =
        static_cast<float>(scene_extent.width) / static_cast<float>(scene_extent.height);

    UniformBufferObject scene_ubo{};
    scene_ubo.view = editor_camera_.view_matrix();
    scene_ubo.projection = editor_camera_.projection_matrix(scene_aspect_ratio);
    scene_ubo.light_direction = glm::vec4(light_direction, 0.0f);
    scene_ubo.light_color = glm::vec4(light_color, 1.0f);
    scene_ubo.directional_shadow =
        nexus::scene::build_directional_shadow_uniform(
            current_directional_shadow_view_, directional_light,
            light_direction, shadow_resource_ready,
            directional_shadow_system_.resources().hardware_compare);
    directional_shadow_main_pass_statistics_ =
        nexus::scene::directional_shadow_main_pass_statistics(
            scene_ubo.directional_shadow);
    std::memcpy(uniform_buffers_mapped_[image_index], &scene_ubo, sizeof(scene_ubo));

    VkExtent2D game_extent = game_render_target_.extent();
    float game_aspect_ratio =
        static_cast<float>(game_extent.width) / static_cast<float>(game_extent.height);

    if (render_data.camera.game_object_id.valid()) {
        const SceneCameraRenderData& game_camera = render_data.camera;
        UniformBufferObject game_ubo{};
        game_ubo.view = game_camera.view_matrix();
        game_ubo.projection = game_camera.projection_matrix(game_aspect_ratio);
        game_ubo.light_direction = glm::vec4(light_direction, 0.0f);
        game_ubo.light_color = glm::vec4(light_color, 1.0f);
        game_ubo.directional_shadow = scene_ubo.directional_shadow;
        std::memcpy(
            game_uniform_buffers_mapped_[image_index], &game_ubo,
            sizeof(game_ubo));
    }
    update_shadow_descriptor(descriptor_sets_[image_index]);
    update_shadow_descriptor(game_descriptor_sets_[image_index]);
}

void VulkanRenderer::create_camera_uniform_buffers(
    std::vector<VkBuffer>& buffers,
    std::vector<VkDeviceMemory>& memories,
    std::vector<void*>& mapped) {
    VkDeviceSize buffer_size = sizeof(UniformBufferObject);
    size_t buffer_count = swapchain_->framebuffers().size();

    buffers.resize(buffer_count);
    memories.resize(buffer_count);
    mapped.resize(buffer_count);

    for (size_t i = 0; i < buffer_count; ++i) {
        create_vulkan_buffer(
            context_->physical_device(),
            context_->device(),
            buffer_size,
            VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            buffers[i],
            memories[i]);

        check_vk(vkMapMemory(
            context_->device(),
            memories[i],
            0,
            buffer_size,
            0,
            &mapped[i]),
            "Failed to map Vulkan uniform buffer memory");
    }
}

void VulkanRenderer::cleanup_camera_uniform_buffers(
    std::vector<VkBuffer>& buffers,
    std::vector<VkDeviceMemory>& memories,
    std::vector<void*>& mapped) {
    VkDevice device = context_->device();

    for (size_t i = 0; i < buffers.size(); ++i) {
        if (memories[i] != VK_NULL_HANDLE) {
            vkUnmapMemory(device, memories[i]);
        }

        if (buffers[i] != VK_NULL_HANDLE) {
            vkDestroyBuffer(device, buffers[i], nullptr);
        }

        if (memories[i] != VK_NULL_HANDLE) {
            vkFreeMemory(device, memories[i], nullptr);
        }
    }

    buffers.clear();
    memories.clear();
    mapped.clear();
}

#ifndef NEXUS_STANDALONE_RENDERER
void VulkanRenderer::resize_offscreen_render_target_if_needed() {
    if (!imgui_layer_.scene_view_render_required()) {
        scene_resize_debounce_.reset();
        return;
    }
    ImVec2 viewport_size = imgui_layer_.scene_viewport_size();
    if (performance_baseline_enabled_) {
        viewport_size = ImVec2(
            static_cast<float>(performance_baseline_extent_.width),
            static_cast<float>(performance_baseline_extent_.height));
    }
    const VkExtent2D current_extent =
        offscreen_render_target_.extent();
    const uint64_t now_milliseconds =
        static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now()
                    .time_since_epoch())
                .count());
    const auto ready = scene_resize_debounce_.update(
        {
            viewport_size.x > 0.0f
                ? static_cast<uint32_t>(viewport_size.x)
                : 0,
            viewport_size.y > 0.0f
                ? static_cast<uint32_t>(viewport_size.y)
                : 0,
        },
        {current_extent.width, current_extent.height},
        now_milliseconds);
    if (!ready) return;
    const auto previous_compatibility =
        render_target_pipeline_compatibility(
            offscreen_render_target_);
    imgui_layer_.retire_scene_texture(gpu_cache_epoch_);
    wait_for_view_texture_users();
    imgui_layer_.collect_retired_textures(gpu_cache_epoch_);
    offscreen_render_target_.recreate_after_gpu_completion(
        ready->width, ready->height);
    selection_outline_.resize_after_gpu_completion(offscreen_render_target_);
    scene_hiz_.recreate(
        offscreen_render_target_.extent(),
        offscreen_render_target_.depth_image_view());
    visibility_system_.invalidate_depth_history();
    model_draw_pass_.update_hi_z_descriptors();
    const auto current_compatibility =
        render_target_pipeline_compatibility(
            offscreen_render_target_);
    if (!(previous_compatibility ==
          current_compatibility)) {
        cleanup_graphics_pipeline();
        create_graphics_pipeline();
        NEXUS_INFO(
            "Graphics pipeline recreated after incompatible "
            "Scene Render Target format/sample change");
    }
    imgui_layer_.set_scene_texture(
        offscreen_render_target_.sampler(),
        offscreen_render_target_.color_image_view(),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void VulkanRenderer::resize_game_render_target_if_needed() {
    if (!imgui_layer_.game_view_render_required()) {
        game_resize_debounce_.reset();
        return;
    }
    ImVec2 viewport_size = imgui_layer_.game_viewport_size();
    const VkExtent2D current_extent =
        game_render_target_.extent();
    const uint64_t now_milliseconds =
        static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now()
                    .time_since_epoch())
                .count());
    const auto ready = game_resize_debounce_.update(
        {
            viewport_size.x > 0.0f
                ? static_cast<uint32_t>(viewport_size.x)
                : 0,
            viewport_size.y > 0.0f
                ? static_cast<uint32_t>(viewport_size.y)
                : 0,
        },
        {current_extent.width, current_extent.height},
        now_milliseconds);
    if (!ready) return;
    const auto previous_compatibility =
        render_target_pipeline_compatibility(
            game_render_target_);
    imgui_layer_.retire_game_texture(gpu_cache_epoch_);
    wait_for_view_texture_users();
    imgui_layer_.collect_retired_textures(gpu_cache_epoch_);
    game_render_target_.recreate_after_gpu_completion(
        ready->width, ready->height);
    runtime_ui_layout_.invalidate();
    runtime_ui_text_cache_.clear();
    game_hiz_.recreate(
        game_render_target_.extent(),
        game_render_target_.depth_image_view());
    visibility_system_.invalidate_depth_history();
    model_draw_pass_.update_hi_z_descriptors();
    const auto current_compatibility =
        render_target_pipeline_compatibility(
            game_render_target_);
    if (!(previous_compatibility ==
          current_compatibility)) {
        runtime_ui_render_pass_.cleanup(); // All target users completed their Frame Fences.
        cleanup_graphics_pipeline();
        create_graphics_pipeline();
        std::string ui_error;
        if (!runtime_ui_render_pass_.initialize(context_->physical_device(), context_->device(),
                game_render_target_.load_render_pass(),
                editor_runtime_context_.shader_root, &ui_error,
                texture_system_.descriptor_set_layout()))
            NEXUS_WARN("Runtime UI overlay unavailable after Game View format change: {}", ui_error);
        NEXUS_INFO(
            "Graphics pipeline recreated after incompatible "
            "Game Render Target format/sample change");
    }
    imgui_layer_.set_game_texture(
        game_render_target_.sampler(),
        game_render_target_.color_image_view(),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void VulkanRenderer::wait_for_view_texture_users() {
    std::vector<VkFence> fences;
    fences.reserve(in_flight_fences_.size());
    for (const VkFence fence : in_flight_fences_) {
        if (fence != VK_NULL_HANDLE) fences.push_back(fence);
    }
    if (fences.empty()) return;
    check_vk(
        vkWaitForFences(
            context_->device(),
            static_cast<uint32_t>(fences.size()),
            fences.data(),
            VK_TRUE,
            UINT64_MAX),
        "Failed to wait for Scene/Game texture users");
}

nexus::rhi::vulkan::RenderTargetPipelineCompatibility
VulkanRenderer::render_target_pipeline_compatibility(
    const VulkanOffscreenRenderTarget& target) const {
    return {
        static_cast<uint32_t>(target.color_format()),
        static_cast<uint32_t>(target.depth_format()),
        static_cast<uint32_t>(target.sample_count()),
        1,
    };
}

#endif // Editor viewport resize helpers

void VulkanRenderer::free_command_buffers() {
    if (command_pool_ != VK_NULL_HANDLE && !command_buffers_.empty()) {
        vkFreeCommandBuffers(
            context_->device(),
            command_pool_,
            static_cast<uint32_t>(command_buffers_.size()),
            command_buffers_.data());
        command_buffers_.clear();
    }
}

#ifndef NEXUS_STANDALONE_RENDERER
void VulkanRenderer::pump_model_previews() {
    if(!model_preview_gpu_)return;
    using namespace nexus::editor::preview;
    auto* service=imgui_layer_.asset_preview_session().service();
    const uint64_t session=service?service->gpu_session_id():0;
    if(service)for(auto handle:service->take_retired_gpu_handles(true))
        for(auto& ticket:model_preview_tickets_)if(ticket.handle==handle)ticket.retired=true;
    for(auto& ticket:model_preview_tickets_) {
        if(!service || ticket.session!=session)ticket.retired=true;
        if(!ticket.published && !ticket.retired && ticket.serial<=preview_completed_frame_) {
            nexus::rhi::vulkan::preview::PreviewGpuOutput output;
            const auto ready=model_preview_gpu_->completed_output(ticket.handle,preview_completed_frame_,output);
            if(ready.success() && service->gpu_request_current(ticket.key,ticket.generation)) {
                ticket.descriptor=imgui_layer_.register_preview_texture(output.descriptor.sampler,output.descriptor.imageView);
                auto published=ticket.descriptor?model_preview_gpu_->publish_completed_output(*service,ticket.key,ticket.generation,ticket.handle,preview_completed_frame_):
                    nexus::rhi::vulkan::preview::PreviewRenderResult{nexus::rhi::vulkan::preview::PreviewRenderStatus::CreationFailed,"ImGui descriptor unavailable"};
                ticket.published=published.success();ticket.retired=!ticket.published;
                if(!ticket.published)service->fail_gpu_request(ticket.key,ticket.generation,{AssetPreviewErrorType::InternalError,"Model preview publication failed.",ticket.key.asset_uuid,published.diagnostic});
            } else ticket.retired=true;
            NEXUS_TRACE("ModelPreview RenderTicket={} Asset={} RequestGeneration={} Serial={} Completed={} Published={} Handle={}",
                ticket.ticket,ticket.key.asset_uuid,ticket.generation,ticket.serial,preview_completed_frame_,ticket.published,ticket.handle.id);
        }
        if(ticket.retired)model_preview_gpu_->retire(ticket.handle,std::max(ticket.serial,ticket.last_use));
    }
    size_t preview_released=0;
    for(auto it=model_preview_tickets_.begin();it!=model_preview_tickets_.end();)
        if(it->retired && std::max(it->serial,it->last_use)<=preview_completed_frame_ && preview_released<32){
            if(it->descriptor)imgui_layer_.remove_preview_texture(it->descriptor);
            model_runtime_resource_references_.remove_owner(ModelRuntimeReferenceClass::Preview,"preview-"+std::to_string(it->handle.id));
            it=model_preview_tickets_.erase(it);
            ++preview_released;
        }else ++it;
    model_preview_gpu_->collect_retired(preview_completed_frame_);
}

void VulkanRenderer::record_model_previews(VkCommandBuffer command) {
    // Direct GPU output: redraw only generation-current, visible requests.
    if(!model_preview_gpu_)return;
    using namespace nexus::editor::preview;
    auto* service=imgui_layer_.asset_preview_session().service();
    model_preview_gpu_->begin_frame();
    for(auto& [result,session]:model_preview_requests_) {
        if(!service || session!=service->gpu_session_id() || !service->gpu_request_current(result.key,result.request_generation))continue;
        const auto payload=std::dynamic_pointer_cast<const ModelPreviewPayload>(result.render_payload);
        nexus::rhi::vulkan::preview::PreviewGpuOutput target;
        auto status=model_preview_gpu_->acquire(result.key.width,false,target);
        nexus::rhi::vulkan::preview::PreviewDrawReport report;
        if(status.success() && payload)status=model_preview_gpu_->record_model(command,target.handle,*payload,
            model_preview_vertex_shader_,model_preview_fragment_shader_,gpu_cache_epoch_,report,session,result.model_camera);
        else if(!payload)status={nexus::rhi::vulkan::preview::PreviewRenderStatus::ResourceNotResident,"Missing Model preview geometry payload."};
        if(status.success()) {
            std::vector<ModelRuntimeResourceKey> references;
            for(const auto& draw:payload->draws) {
                references.push_back({ModelRuntimeResourceType::Mesh,draw.mesh_uuid,0});
                references.push_back({ModelRuntimeResourceType::Chunk,draw.mesh_uuid,draw.chunk_index});
            }
            model_runtime_resource_references_.set_owner_references(ModelRuntimeReferenceClass::Preview,
                "preview-"+std::to_string(target.handle.id),std::move(references));
            ModelPreviewTicket ticket;ticket.key=result.key;ticket.generation=result.request_generation;ticket.session=session;
            ticket.serial=gpu_cache_epoch_;ticket.ticket=next_model_preview_ticket_++;ticket.handle=target.handle;model_preview_tickets_.push_back(std::move(ticket));
            NEXUS_TRACE("ModelPreview Recorded Asset={} RequestGeneration={} RenderTicket={} Draws={} Triangles={} Serial={} Orbit={} Yaw={} Pitch={} Zoom={}",
                result.key.asset_uuid,result.request_generation,next_model_preview_ticket_-1,report.indexed_draw_count,report.triangle_count,gpu_cache_epoch_,
                result.model_camera.enabled,result.model_camera.yaw_degrees,result.model_camera.pitch_degrees,result.model_camera.distance_scale);
        } else {
            if(target.handle.valid())model_preview_gpu_->retire(target.handle,preview_completed_frame_);
            service->fail_gpu_request(result.key,result.request_generation,{AssetPreviewErrorType::InternalError,"Model thumbnail rendering failed.",result.key.asset_uuid,status.diagnostic});
            NEXUS_TRACE("ModelPreview failed Asset={} RequestGeneration={} Detail={}",result.key.asset_uuid,result.request_generation,status.diagnostic);
        }
    }
    model_preview_requests_.clear();
}

#endif
void VulkanRenderer::record_command_buffer(
    VkCommandBuffer command_buffer,
    uint32_t image_index) {
    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;

    check_vk(vkBeginCommandBuffer(command_buffer, &begin_info),
        "Failed to begin recording Vulkan command buffer");
#ifndef NEXUS_STANDALONE_RENDERER
    record_model_previews(command_buffer);
#endif

    model_draw_pass_.begin_frame();
    const uint32_t draw_calls_before_scene = frame_draw_calls_;
#ifdef NEXUS_STANDALONE_RENDERER
    const bool scene_required = false, game_required = true;
#else
    const bool scene_required = imgui_layer_.scene_view_render_required();
    const bool game_required = imgui_layer_.game_view_render_required();
#endif
    if (fd::state.active) {
        if (diagnostic_model_ready_) fd::count(fd::Counter::ModelReadyFrame);
        fd::context((scene_required ? 1u : 0u) | (game_required ? 2u : 0u),
            false, diagnostic_model_present_);
    }
    if ((scene_required || game_required) &&
        directional_shadow_system_.enabled())
        record_directional_shadow_pass(command_buffer, image_index);
#ifndef NEXUS_STANDALONE_RENDERER
    if (scene_required) record_scene_view_pass(command_buffer, image_index);
#endif
    scene_frame_draw_calls_ =
        frame_draw_calls_ - draw_calls_before_scene;
    if (game_required)
        record_game_view_pass(command_buffer, image_index);
    else {
        runtime_ui_visuals_.clear();
        runtime_ui_layout_.invalidate();
        runtime_ui_text_cache_.clear();
        report_runtime_ui_diagnostics(nexus::runtime::ui::UiRenderStage::GameHiddenOrInvalid);
    }
    record_view_render_statistics(scene_required, game_required);
    model_draw_pass_.finish_frame();
#ifdef NEXUS_STANDALONE_RENDERER
    record_player_present_pass(command_buffer, image_index);
#else
    record_swapchain_imgui_pass(command_buffer, image_index);
#endif

    check_vk(vkEndCommandBuffer(command_buffer),
        "Failed to record Vulkan command buffer");
}

void VulkanRenderer::record_directional_shadow_pass(
    VkCommandBuffer command_buffer, uint32_t image_index) {
    fd::Scope profile(fd::Stage::Shadow);
    auto* depth_pass = directional_shadow_system_.depth_pass();
    if (depth_pass == nullptr || !directional_shadow_system_.enabled()) return;
    const SceneRenderData& render_data = scene_.extract_render_data();
    nexus::scene::DirectionalShadowView pass_view =
        current_directional_shadow_view_;
    nexus::scene::ShadowCasterList casters;
    if (pass_view.valid) {
        casters = nexus::scene::ShadowCasterCollector::collect(
            {render_data, pass_view, {}});
    } else {
        // The descriptor is statically present in the material pipeline.
        // Clearing an empty map performs the required UNDEFINED -> read-only
        // transition even when this frame has no light/camera coverage.
        pass_view.valid = true;
        pass_view.light_view_projection = glm::mat4(1.0f);
    }
    std::vector<nexus::rhi::vulkan::ShadowGpuDrawItem> items;
    items.reserve(casters.casters.size());
    for (const auto& caster : casters.casters) {
        if (caster.kind == nexus::scene::ShadowCasterKind::Primitive ||
            caster.kind == nexus::scene::ShadowCasterKind::MeshRenderer) {
            const auto found = std::find_if(
                render_data.mesh_renderers.begin(),
                render_data.mesh_renderers.end(),
                [&](const SceneMeshRenderData& mesh) {
                    return mesh.game_object_id == caster.key.game_object_id;
                });
            const VulkanMesh* mesh = found != render_data.mesh_renderers.end() &&
                    found->component && found->component->mesh().asset
                ? found->component->mesh().asset->vulkan_mesh() : nullptr;
            if (!mesh || !mesh->binding_ready()) continue;
            items.push_back({caster.key, mesh->vertex_buffer(), 0,
                mesh->index_buffer(), 0, VK_INDEX_TYPE_UINT16, 0,
                mesh->index_count(), 0, caster.world_transform});
            continue;
        }
        for (const ModelRenderProxy& model : render_data.models) {
            if (model.game_object_id != caster.key.game_object_id) continue;
            const auto range = std::find_if(
                model.mesh_ranges.begin(), model.mesh_ranges.end(),
                [&](const RenderProxyMeshRange& value) {
                    return value.mesh_ref.uuid == caster.key.mesh_uuid &&
                        value.node_index == caster.node_index;
                });
            if (range == model.mesh_ranges.end() || !range->gpu_mesh ||
                !range->gpu_mesh->indexed_binding_ready()) break;
            items.push_back({caster.key,
                range->gpu_mesh->vertex_buffer(), 0,
                range->gpu_mesh->index_buffer(), 0,
                VK_INDEX_TYPE_UINT32, caster.first_index,
                caster.index_count, 0, caster.world_transform});
            break;
        }
    }
    const auto result = depth_pass->execute(
        {command_buffer, current_frame_, &pass_view,
         &casters, items}, directional_shadow_system_.resources());
    if (!result.success) {
        NEXUS_TRACE("Shadow Depth Pass skipped: {}", result.diagnostic);
        return;
    }
    directional_shadow_system_.mark_used(current_frame_, gpu_cache_epoch_);
}

void VulkanRenderer::record_view_render_statistics(
    bool scene_required,
    bool game_required) {
    auto& statistics = view_render_statistics_;
    ++statistics.frames;
    switch (nexus::rhi::vulkan::classify_view_render_mode(
        scene_required, game_required)) {
    case nexus::rhi::vulkan::ViewRenderMode::SceneOnly:
        ++statistics.scene_only;
        break;
    case nexus::rhi::vulkan::ViewRenderMode::GameOnly:
        ++statistics.game_only;
        break;
    case nexus::rhi::vulkan::ViewRenderMode::DualView:
        ++statistics.dual_view;
        break;
    case nexus::rhi::vulkan::ViewRenderMode::HiddenView:
        ++statistics.hidden_view;
        break;
    }
    if (scene_required) ++statistics.scene_draw_list_builds;
    if (game_required) ++statistics.game_draw_list_builds;
    if (statistics.frames < 120) return;
    NEXUS_INFO(
        "View Render Classification [{} frames]: "
        "SceneOnly={} GameOnly={} DualView={} HiddenView={} "
        "SceneDrawListBuild={} GameDrawListBuild={}",
        statistics.frames,
        statistics.scene_only,
        statistics.game_only,
        statistics.dual_view,
        statistics.hidden_view,
        statistics.scene_draw_list_builds,
        statistics.game_draw_list_builds);
    statistics = {};
}

#ifndef NEXUS_STANDALONE_RENDERER
void VulkanRenderer::record_scene_view_pass(
    VkCommandBuffer command_buffer,
    uint32_t image_index) {
    record_scene_objects_pass(
        command_buffer,
        image_index,
        offscreen_render_target_,
        descriptor_sets_[image_index],
        true,
        imgui_layer_.editor_grid_visible());
}

#endif
void VulkanRenderer::record_game_view_pass(
    VkCommandBuffer command_buffer,
    uint32_t image_index) {
    if (scene_.extract_render_data().camera.game_object_id.valid()) {
        record_scene_objects_pass(
            command_buffer, image_index, game_render_target_,
            game_descriptor_sets_[image_index], false, false);
    } else {
        // Screen Space Overlay is camera-independent. Establish a defined
        // color target even in a Scene with no Game Camera.
        std::array<VkClearValue, 2> clear{};
        clear[0].color = {{0.34f, 0.36f, 0.38f, 1.0f}};
        clear[1].depthStencil = {1.0f, 0};
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        begin.renderPass = game_render_target_.render_pass();
        begin.framebuffer = game_render_target_.framebuffer();
        begin.renderArea.extent = game_render_target_.extent();
        begin.clearValueCount = static_cast<std::uint32_t>(clear.size());
        begin.pClearValues = clear.data();
        vkCmdBeginRenderPass(command_buffer, &begin, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdEndRenderPass(command_buffer);
    }
    record_runtime_ui_pass(command_buffer);
}

void VulkanRenderer::submit_runtime_ui_solid_rect(
    nexus::runtime::ui::UiSolidRectVisual visual) {
    if (!project_closing_ && !shutting_down_)
        runtime_ui_visuals_.push_back(std::move(visual));
}

void VulkanRenderer::record_runtime_ui_pass(VkCommandBuffer command_buffer) {
    using namespace nexus::runtime::ui;
    auto visuals = std::move(runtime_ui_visuals_);
    runtime_ui_visuals_.clear();
    auto scene_images = capture_scene_ui_image_visuals(
        scene_, scene_.runtime_ui_button_presentation());
    visuals.insert(visuals.end(), scene_images.begin(), scene_images.end());
    auto texts = capture_scene_ui_text_visuals(scene_);
    const auto extent = game_render_target_.extent();
    if (!runtime_ui_render_pass_.ready() || extent.width == 0 || extent.height == 0) {
        report_runtime_ui_diagnostics(UiRenderStage::PassUnavailable); return;
    }
    if (visuals.empty() && texts.empty() && !runtime_ui_validation_visual_) {
        report_runtime_ui_diagnostics(UiRenderStage::NoGraphics); return;
    }
    const auto snapshot = capture_scene_ui_layout_snapshot(scene_,
        project_context_.project_uuid, "active-scene",
        scene_.lifetime_generation());
    const auto layout_result = runtime_ui_layout_.update(snapshot,
        {static_cast<float>(extent.width), static_cast<float>(extent.height)});
    if (layout_result.status != UiLayoutUpdateStatus::Ready) {
        report_runtime_ui_diagnostics(UiRenderStage::LayoutRejected); return;
    }
    auto commands = build_ui_draw_commands(runtime_ui_layout_.entries(), visuals);
    std::vector<nexus::rhi::vulkan::RuntimeUIImageDraw> image_draws;
    image_draws.reserve(commands.size());
    for (auto command : commands) {
        nexus::rhi::vulkan::RuntimeUIImageDraw draw;
        draw.command = std::move(command);
        if (draw.command.texture_ref.valid()) {
            const auto binding = texture_system_.request_ui_image(
                draw.command.texture_ref);
            if (binding.state == nexus::rhi::vulkan::VulkanUiTextureState::Ready &&
                binding.generation == texture_system_.binding_generation() &&
                binding.handle.valid()) {
                draw.texture_descriptor = binding.handle.bindable_descriptor();
                texture_system_.touch_descriptor(draw.texture_descriptor);
                if (draw.command.maintain_aspect && binding.width > 0 &&
                    binding.height > 0 && draw.command.screen_rect.size.x > 0 &&
                    draw.command.screen_rect.size.y > 0) {
                    const float texture_aspect = static_cast<float>(binding.width) /
                        static_cast<float>(binding.height);
                    const float rect_aspect = draw.command.screen_rect.size.x /
                        draw.command.screen_rect.size.y;
                    if (rect_aspect > texture_aspect) {
                        const float width = draw.command.screen_rect.size.y *
                            texture_aspect;
                        draw.command.screen_rect.min.x +=
                            (draw.command.screen_rect.size.x - width) * 0.5f;
                        draw.command.screen_rect.size.x = width;
                    } else {
                        const float height = draw.command.screen_rect.size.x /
                            texture_aspect;
                        draw.command.screen_rect.min.y +=
                            (draw.command.screen_rect.size.y - height) * 0.5f;
                        draw.command.screen_rect.size.y = height;
                    }
                }
            } else if (binding.state ==
                    nexus::rhi::vulkan::VulkanUiTextureState::Missing ||
                binding.state == nexus::rhi::vulkan::VulkanUiTextureState::Failed) {
                // Explicit missing placeholder. It is deliberately solid and
                // does not create another Texture cache or GPU allocation.
                draw.command.color = {1.0f, 0.0f, 0.75f,
                    draw.command.color.a};
            } else {
                // Safe loading placeholder until the shared residency upload
                // reaches Resident for the current artifact generation.
                draw.command.color = {0.32f, 0.32f, 0.32f,
                    draw.command.color.a};
            }
        }
        image_draws.push_back(std::move(draw));
    }
    std::vector<UiTextGlyphDraw> glyphs;
    if (runtime_ui_font_project_uuid_ != project_context_.project_uuid) {
        runtime_ui_font_assets_.clear();
        runtime_ui_text_cache_.clear();
        runtime_ui_font_project_uuid_ = project_context_.project_uuid;
        ++runtime_ui_font_atlas_epoch_;
        if (runtime_ui_font_primary_)
            runtime_ui_glyph_atlas_ = std::make_unique<RuntimeGlyphAtlas>(
                runtime_ui_font_primary_, runtime_ui_font_fallback_, 1024, 8);
    }
    if (runtime_ui_glyph_atlas_) {
        const auto& registry = scene_.asset_manager().asset_registry();
        bool changed_font = false;
        for (const auto& text : texts) {
            const auto& uuid = text.data.font_ref.uuid;
            if (uuid.empty()) continue;
            const auto* entry = registry.find_by_uuid(uuid);
            const bool available = entry && !entry->missing &&
                entry->type == nexus::assets::AssetType::Font;
            auto& cached = runtime_ui_font_assets_[uuid];
            if (!available) {
                if (!cached.missing && cached.font_index)
                    runtime_ui_glyph_atlas_->replace_font(cached.font_index,
                        runtime_ui_font_primary_);
                changed_font |= !cached.missing;
                cached.missing = true;
                cached.load_failed = false;
                continue;
            }
            if ((!cached.missing || cached.load_failed) &&
                cached.relative_path == entry->relative_path &&
                cached.modified == entry->last_write_time) continue;
            const auto path = project_context_.assets_root / entry->relative_path;
            auto face = RuntimeFontFace::load(path);
            if (!face) {
                if (!cached.missing && cached.font_index)
                    runtime_ui_glyph_atlas_->replace_font(cached.font_index,
                        runtime_ui_font_primary_);
                changed_font |= !cached.missing;
                cached.relative_path = entry->relative_path;
                cached.modified = entry->last_write_time;
                cached.missing = true;
                cached.load_failed = true;
                continue;
            }
            if (cached.font_index)
                runtime_ui_glyph_atlas_->replace_font(cached.font_index, face);
            else cached.font_index = runtime_ui_glyph_atlas_->register_font(face);
            cached.relative_path = entry->relative_path;
            cached.modified = entry->last_write_time;
            cached.missing = cached.font_index == 0;
            cached.load_failed = false;
            changed_font = true;
        }
        if (changed_font) runtime_ui_text_cache_.clear();
        const auto font_index = [&](const std::string& uuid) -> std::uint32_t {
            if (uuid.empty()) return 0;
            const auto found = runtime_ui_font_assets_.find(uuid);
            return found != runtime_ui_font_assets_.end() && !found->second.missing
                ? found->second.font_index : 0;
        };
        glyphs = runtime_ui_text_cache_.update(runtime_ui_layout_.entries(),
            texts, *runtime_ui_glyph_atlas_, font_index);
    }
    if (runtime_ui_validation_visual_) {
        // Opt-in GPU validation probe; not a persistent Scene graphic.
        image_draws.push_back({{{}, {}, {{24.0f, 24.0f}, {128.0f, 64.0f}},
            {{24.0f, 24.0f}, {128.0f, 64.0f}},
            {0.2f, 0.8f, 0.4f, 0.7f}, 0,
            static_cast<std::uint64_t>(image_draws.size()), 0},
            VK_NULL_HANDLE});
    }
    const auto draws = runtime_ui_render_pass_.record(
        command_buffer, game_render_target_, image_draws, glyphs,
        runtime_ui_glyph_atlas_.get(), current_frame_,
        runtime_ui_font_atlas_epoch_);
    report_runtime_ui_diagnostics(UiRenderStage::Recorded, image_draws.size(), glyphs.size(), draws);
#ifdef NEXUS_STANDALONE_RENDERER
    player_ui_draw_calls_ += draws;
#endif
    if (runtime_ui_validation_visual_ && draws != 0) {
        NEXUS_TRACE("Runtime UI validation overlay recorded: Draws={} Width={} Height={}",
            draws, extent.width, extent.height);
        runtime_ui_validation_visual_ = false;
    }
}

void VulkanRenderer::report_runtime_ui_diagnostics(nexus::runtime::ui::UiRenderStage stage,
    std::size_t images, std::size_t glyphs, std::size_t draws) {
    using namespace nexus::runtime::ui;
#ifdef NEXUS_STANDALONE_RENDERER
    const bool enabled = std::getenv("NEXUS_UI_DIAGNOSTICS") != nullptr;
#else
    const bool enabled = imgui_layer_.ui_diagnostics_enabled();
#endif
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (!runtime_ui_diagnostics_throttle_.sample(enabled, seconds)) return;
    UiVisibilityDiagnostics report;
    report.stage = stage;
    const auto extent = game_render_target_.extent();
    report.width = extent.width; report.height = extent.height;
    report.target_ready = game_render_target_.framebuffer() != VK_NULL_HANDLE;
    report.pass_ready = runtime_ui_render_pass_.ready();
    report.font_ready = runtime_ui_glyph_atlas_ != nullptr;
    report.image_commands = images; report.text_glyphs = glyphs; report.recorded_draws = draws;
    if (stage == UiRenderStage::Recorded) {
        report.image_draws = runtime_ui_render_pass_.last_image_draws();
        report.text_draws = runtime_ui_render_pass_.last_text_draws();
    }
    report = collect_ui_visibility_diagnostics(scene_, runtime_ui_layout_.entries(), report);
    NEXUS_TRACE("UI.Visibility Stage={} Target={}x{} Ready={} Pass={} Font={} Canvas={} EnabledCanvas={} Rect={}/{} Images={}/{} Text={} Glyphs={} RecordedDraws={}",
        ui_render_stage_name(stage), report.width, report.height, report.target_ready, report.pass_ready,
        report.font_ready, report.canvases, report.enabled_canvases, report.valid_rects, report.rects,
        report.image_commands, report.images, report.texts, report.text_glyphs, report.recorded_draws);
    NEXUS_TRACE("UI.Visibility ImageDraws={} TextDraws={} (recorded VkCmdDraw; not a presentation/readback assertion)", report.image_draws, report.text_draws);
    for (std::size_t i = 0; i < report.rejected.size(); ++i)
        if (report.rejected[i]) NEXUS_TRACE("UI.Visibility Rejected={} Count={}",
            ui_visibility_reason_name(static_cast<UiVisibilityReason>(i)), report.rejected[i]);
#ifndef NEXUS_STANDALONE_RENDERER
    imgui_layer_.set_ui_diagnostics(report);
#endif
}

void VulkanRenderer::record_scene_objects_pass(
    VkCommandBuffer command_buffer,
    uint32_t image_index,
    VulkanOffscreenRenderTarget& render_target,
    VkDescriptorSet descriptor_set,
    bool scene_view,
    bool draw_editor_grid) {
    const SceneRenderData& render_data = scene_.extract_render_data();
    if (!scene_view && !render_data.camera.game_object_id.valid()) return;
    if (scene_view) scene_frame_rendered_ = true;
    const float aspect =
        static_cast<float>(render_target.extent().width) /
        static_cast<float>(render_target.extent().height);
    glm::vec3 render_camera_position;
    glm::mat4 view_projection;
    if (scene_view) {
        render_camera_position = editor_camera_.position();
        view_projection =
            editor_camera_.projection_matrix(aspect) *
            editor_camera_.view_matrix();
    } else {
        const SceneCameraRenderData& camera = render_data.camera;
        render_camera_position = camera.transform.position;
        view_projection =
            camera.projection_matrix(aspect) * camera.view_matrix();
    }
    std::optional<Frustum> render_frustum =
        Frustum::from_view_projection(view_projection);
    auto& hiz = scene_view ? scene_hiz_ : game_hiz_;
    nexus::rhi::vulkan::VisibilityView visibility_view;
    visibility_view.enabled = true;
    visibility_view.view_projection = view_projection;
    visibility_view.camera_position = render_camera_position;
    visibility_view.viewport_width =
        render_target.extent().width;
    visibility_view.viewport_height =
        render_target.extent().height;
    if (fd::state.active) {
        const size_t view_index = scene_view ? 0 : 1;
        if (diagnostic_camera_initialized_[view_index] &&
            diagnostic_view_projection_[view_index] != visibility_view.view_projection)
            fd::state.context |= 4;
        diagnostic_view_projection_[view_index] = visibility_view.view_projection;
        diagnostic_camera_initialized_[view_index] = true;
    }
    const auto view_kind = scene_view
        ? nexus::rhi::vulkan::VisibilityViewKind::Scene
        : nexus::rhi::vulkan::VisibilityViewKind::Game;
    const auto& visible_draws =
        visibility_system_.build_visible_draw_list(
            render_data,
            {
                view_kind,
                visibility_view,
                hi_z_requested_,
                hiz.depth_history_valid(),
                scene_.content_generation(),
            });
    const auto& occlusion_decision = visible_draws.hi_z;
    if (occlusion_decision.invalidate_depth) hiz.invalidate();
    if (occlusion_decision.reset_confirmation)
        model_draw_pass_.reset_hi_z_confirmation(
            command_buffer, image_index, scene_view);
    const bool occlusion_resources_valid =
        model_draw_pass_.occlusion_resources_valid(
            image_index, scene_view);
    const bool occlusion_resource_invalid =
        occlusion_decision.enabled && !occlusion_resources_valid;
    const bool occlusion_enabled =
        occlusion_decision.enabled && occlusion_resources_valid;
    // Occlusion descriptors may be bound in model draw pipelines before a
    // previous-depth pyramid exists. Never leave their declared GENERAL
    // layout in UNDEFINED on the first rendered frame.
    hiz.record_prepare(command_buffer);
    if (occlusion_enabled)
        hiz.record_build(command_buffer, image_index);

    std::array<VkClearValue, 2> clear_values{};
    clear_values[0].color = {
        {0.34f, 0.36f, 0.38f, 1.0f}
    };
    clear_values[1].depthStencil = {1.0f, 0};

    VkRenderPassBeginInfo render_pass_info{};
    render_pass_info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    render_pass_info.renderPass = render_target.render_pass();
    render_pass_info.framebuffer = render_target.framebuffer();
    render_pass_info.renderArea.offset = { 0, 0 };
    render_pass_info.renderArea.extent = render_target.extent();
    render_pass_info.clearValueCount = static_cast<uint32_t>(clear_values.size());
    render_pass_info.pClearValues = clear_values.data();

    vkCmdBeginRenderPass(
        command_buffer, &render_pass_info, VK_SUBPASS_CONTENTS_INLINE);

    VkViewport viewport{};
    viewport.x = 0.0f;
    viewport.y = 0.0f;
    viewport.width = static_cast<float>(render_target.extent().width);
    viewport.height = static_cast<float>(render_target.extent().height);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;
    vkCmdSetViewport(command_buffer, 0, 1, &viewport);

    VkRect2D scissor{};
    scissor.offset = {0, 0};
    scissor.extent = render_target.extent();
    vkCmdSetScissor(command_buffer, 0, 1, &scissor);

    // The sky is a fullscreen triangle with no vertex buffer. It samples the
    // same camera/light UBO as scene geometry, writes color only, and leaves
    // the cleared depth image untouched for models and Hi-Z.
    vkCmdBindPipeline(
        command_buffer,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        procedural_sky_pipeline_);
    vkCmdBindDescriptorSets(
        command_buffer,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        pipeline_layout_,
        0,
        1,
        &descriptor_set,
        0,
        nullptr);
    PushConstantObject sky_constants{};
    sky_constants.base_color.x = scene_view ? 1.0f : 0.0f;
    vkCmdPushConstants(command_buffer, pipeline_layout_,
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        0, sizeof(PushConstantObject), &sky_constants);
    vkCmdDraw(command_buffer, 3, 1, 0, 0);

    vkCmdBindPipeline(
        command_buffer,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        graphics_pipeline_);
    VkPipeline bound_pipeline = graphics_pipeline_;
    vkCmdBindDescriptorSets(
        command_buffer,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        pipeline_layout_,
        0,
        1,
        &descriptor_set,
        0,
        nullptr);
    VkDescriptorSet bound_texture_descriptor =
        texture_system_.fallback_handle().bindable_descriptor();
    vkCmdBindDescriptorSets(
        command_buffer,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        pipeline_layout_,
        1,
        1,
        &bound_texture_descriptor,
        0,
        nullptr);
    const bool instance_binding_valid =
        model_draw_pass_.bind_compatibility_instance_buffer(
            command_buffer, image_index);
    // Each object gets its own model matrix through push constants.
    for (const SceneMeshRenderData& mesh_data :
         visible_draws.mesh_renderers) {
        if (!instance_binding_valid) break;
        const MeshRendererComponent* renderer = mesh_data.component;
        if (!mesh_data.active || renderer == nullptr ||
            !renderer->mesh().asset ||
            renderer->mesh().asset->vulkan_mesh() == nullptr) {
            continue;
        }

        PushConstantObject push_constant{};
        push_constant.model = mesh_data.world_transform;
        push_constant.normal_matrix = glm::transpose(glm::inverse(push_constant.model));
        const Material& material = renderer->material_ref().asset
            ? renderer->material_ref().asset->material
            : renderer->material();
        push_constant.base_color = glm::vec4(material.base_color, 1.0f);
        push_constant.material_factors =
            glm::vec4(material.metallic, material.roughness, 0.5f, 0.0f);

        vkCmdPushConstants(
            command_buffer,
            pipeline_layout_,
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(PushConstantObject),
            &push_constant);

        VulkanMesh* mesh =
            renderer->mesh().asset->vulkan_mesh();
        mesh->bind(command_buffer);
        mesh->draw(command_buffer);
        ++frame_draw_calls_;
        model_draw_pass_.record_primitive_draw(
            renderer->mesh().asset->handle().uuid,
            scene_view);
    }

    VkRenderPassBeginInfo model_load_pass = render_pass_info;
    model_load_pass.renderPass = render_target.load_render_pass();
    model_load_pass.clearValueCount = 0;
    model_load_pass.pClearValues = nullptr;
    const auto model_result = model_draw_pass_.execute({
        command_buffer,
        image_index,
        &visible_draws,
        &texture_system_,
        &visibility_system_,
        &hiz,
        render_frustum,
        render_camera_position,
        view_projection,
        render_target.extent(),
        scene_view,
        hi_z_requested_,
        occlusion_decision.enabled,
        occlusion_enabled,
        occlusion_resource_invalid,
        pipeline_layout_,
        graphics_pipeline_,
        double_sided_pipeline_,
        blend_pipeline_,
        blend_double_sided_pipeline_,
        descriptor_set,
        texture_system_.fallback_handle().bindable_descriptor(),
        model_load_pass,
        viewport,
        scissor,
        [this](const ModelInstance* instance) {
            mark_model_first_frame(instance);
        },
    });
    frame_draw_calls_ += model_result.draw_calls;
    if (scene_view)
        scene_visible_chunks_ += model_result.visible_chunks;

    // Scene depth is complete here. The fullscreen grid computes the depth of
    // its Y=0 intersection, tests it against scene geometry, but deliberately
    // does not write depth. ImGuizmo is rendered by the later ImGui pass.
    if (draw_editor_grid &&
        procedural_grid_pipeline_ != VK_NULL_HANDLE) {
        PushConstantObject grid_constants{};
        grid_constants.material_factors.x =
#ifdef NEXUS_STANDALONE_RENDERER
            1.0f;
#else
            std::max(imgui_layer_.editor_grid_base_size(), 0.1f);
#endif
        vkCmdBindPipeline(
            command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            procedural_grid_pipeline_);
        vkCmdBindDescriptorSets(
            command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            pipeline_layout_, 0, 1, &descriptor_set, 0, nullptr);
        vkCmdPushConstants(
            command_buffer, pipeline_layout_,
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0, sizeof(PushConstantObject), &grid_constants);
        vkCmdDraw(command_buffer, 3, 1, 0, 0);
        ++frame_draw_calls_;
        model_draw_pass_.record_primitive_draw("editor:grid", true);
    }

    vkCmdEndRenderPass(command_buffer);
    hiz.mark_depth_history_valid();
    visibility_system_.end_view(view_kind, true);
#ifndef NEXUS_STANDALONE_RENDERER
    if (scene_view) {
        const nexus::editor::OutlineSelection selected{
            imgui_layer_.selected_game_object_id(), imgui_layer_.selected_model_node_index()};
        const uint32_t overlay_draws = selection_outline_.record(command_buffer,
            render_target, visible_draws, selected, view_projection, texture_system_);
        for (uint32_t draw = 0; draw < overlay_draws; ++draw)
            model_draw_pass_.record_selection_highlight_draw();
        frame_draw_calls_ += overlay_draws;
    }
#endif
}

#ifndef NEXUS_STANDALONE_RENDERER
void VulkanRenderer::record_swapchain_imgui_pass(
    VkCommandBuffer command_buffer,
    uint32_t image_index) {
    std::array<VkClearValue, 2> clear_values{};
    clear_values[0].color = {
        {0.02f, 0.02f, 0.025f, 1.0f}
    };
    clear_values[1].depthStencil = {1.0f, 0};

    VkRenderPassBeginInfo render_pass_info{};
    render_pass_info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    render_pass_info.renderPass = swapchain_->render_pass();
    render_pass_info.framebuffer = swapchain_->framebuffers()[image_index];
    render_pass_info.renderArea.offset = { 0, 0 };
    render_pass_info.renderArea.extent = swapchain_->extent();
    render_pass_info.clearValueCount = static_cast<uint32_t>(clear_values.size());
    render_pass_info.pClearValues = clear_values.data();

    vkCmdBeginRenderPass(
        command_buffer, &render_pass_info, VK_SUBPASS_CONTENTS_INLINE);
    imgui_layer_.render(command_buffer);
    vkCmdEndRenderPass(command_buffer);
}

#endif

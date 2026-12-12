#include "VulkanRenderer.h"
#include "core/ResourceWorkDiagnostics.h"
#include "rhi/vulkan/ModelMaterialFlags.h"
#include "runtime/ui/SceneUIWorldCanvas.h"
#ifndef SENTWIN_STANDALONE_RENDERER
#include "core/EditorStartupProgress.h"
#include "../tests/editor/ResourceMaintenanceAcceptance.h"
#endif
#include "core/FrameDiagnostics.h"
#include "core/Utf8Path.h"
#include "core/FrameWorkBudget.h"
#include "core/ResourceCommitDiagnostics.h"

namespace fd = sentwin::core::diagnostics;
#include "runtime/ui/SceneUILayoutSnapshot.h"
#include "runtime/ui/SceneUIImageVisuals.h"
#include "runtime/ui/SceneUITextVisuals.h"
#include "runtime/ui/SceneUIVisibilityDiagnostics.h"
#ifndef SENTWIN_STANDALONE_RENDERER
#include "editor/preview/TexturePreviewProvider.h"
#include "editor/preview/ModelPreviewProvider.h"
#include "editor/preview/MaterialPreviewProvider.h"
#include "editor/preview/AssetPreviewApplicationSession.h"
#endif
#include "rhi/vulkan/ViewRenderPolicy.h"
#include "rhi/vulkan/MainViewPassSequence.h"
#include "VulkanBufferUtils.h"
#include "PrimitiveMeshFactory.h"
#ifndef SENTWIN_STANDALONE_RENDERER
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
#include "rhi/vulkan/SpotShadowGeometry.h"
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

sentwin::assets::AsyncRequestIdentity model_async_request_identity(
    const std::string& project_uuid,
    const Scene& scene,
    const GameObjectId& object_id,
    const std::string& model_uuid,
    std::uint64_t request_generation, bool embedded = false) {
    return {
        project_uuid,
        scene.runtime_scene_uuid().empty() ? "scene-runtime:" + std::to_string(scene.lifetime_generation()) : scene.runtime_scene_uuid(),
        scene.lifetime_generation(),
        scene.runtime_epoch(),
        scene.play_session_generation(),
        object_id.value(),
        static_cast<std::uint16_t>(embedded ? ComponentType::MeshRenderer : ComponentType::Model),
        static_cast<std::uint32_t>(
            sentwin::scene::ComponentPropertyId::ModelReference),
        model_uuid,
        request_generation,
        scene.asset_manager().artifact_registry_generation()};
}

struct ModelLoadTarget {
    std::string uuid;
    uint64_t generation = 0;
};

ModelLoadTarget model_load_target(const Scene& scene, const GameObjectId& id, bool embedded) {
    if (embedded) {
        const auto* renderer = scene.embedded_model_renderer(id);
        if (!renderer) return {};
        const auto& binding = *renderer->embedded_model();
        const auto* row = scene.asset_manager().persistent_artifact_registry().find_model_prefab(binding.prefab.uuid);
        if (!row || row->uuid != binding.model.uuid || row->model_generation != binding.generation) return {};
        return {binding.model.uuid, renderer->embedded_request_generation()};
    }
    const auto* object = scene.game_object(id);
    const auto* model = object ? object->component<ModelComponent>() : nullptr;
    return model ? ModelLoadTarget{model->model_ref().uuid, scene.model_runtime_generation(id)}
        : ModelLoadTarget{};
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
    const sentwin::assets::MeshAsset& mesh,
    uint32_t& chunks,
    uint32_t& lods,
    uint32_t& meshlets) {
    chunks += static_cast<uint32_t>(mesh.chunks.size());
    for (const sentwin::assets::MeshChunk& chunk : mesh.chunks) {
        lods += static_cast<uint32_t>(chunk.lods.size());
        for (const sentwin::assets::MeshChunk::Lod& lod : chunk.lods) {
            meshlets += static_cast<uint32_t>(lod.meshlets.size());
        }
    }
}

void hash_combine(uint64_t& seed, uint64_t value) {
    seed ^= value + 0x9e3779b97f4a7c15ull + (seed << 6) + (seed >> 2);
}

sentwin::rhi::vulkan::GpuUploadStatistics upload_statistics_delta(
    const sentwin::rhi::vulkan::GpuUploadStatistics& current,
    const sentwin::rhi::vulkan::GpuUploadStatistics& begin) {
    sentwin::rhi::vulkan::GpuUploadStatistics result;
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
    std::shared_ptr<sentwin::rhi::vulkan::GpuMesh> mesh) {
    if (shutting_down_) return;
    visibility_system_.register_preload(std::move(mesh), render_scene_data().extraction_scope);
}

void VulkanRenderer::unregister_mesh_preload(
    const std::string& mesh_uuid) {
    visibility_system_.unregister_preload(mesh_uuid);
}

#ifdef SENTWIN_STANDALONE_RENDERER
void VulkanRenderer::init_player(GLFWwindow* window, VulkanContext* context, VulkanSwapchain* swapchain,
    const sentwin::runtime::RuntimeResourcePaths& editor_context,
    const sentwin::core::ProjectContext& project_context) {
#else
void VulkanRenderer::init(
    GLFWwindow* window,
    VulkanContext* context,
    VulkanSwapchain* swapchain,
    const sentwin::core::EditorRuntimeContext& editor_context,
    const sentwin::core::ProjectContext& project_context,
    sentwin::editor::EditorProjectLifecycle* project_lifecycle) {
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
        SENTWIN_WARN(
            "Directional shadows disabled: {}",
            shadow_resources.diagnostic);
    }
    performance_baseline_scene_ =
        project_context_.assets_root / "scenes/performance-baseline.scene";
    if(!local_shadow_resources_.initialize(context_->physical_device(),context_->device(),kMaxFramesInFlight))
        SENTWIN_WARN("Local shadow resource foundation unavailable; local lighting remains unshadowed.");

    create_command_pool();
    gpu_upload_queue_ =
        std::make_unique<sentwin::rhi::vulkan::GpuUploadQueue>();
    std::string upload_queue_error;
    if (!gpu_upload_queue_->init(
            context_->physical_device(),
            context_->device(),
            command_pool_,
            context_->graphics_queue(),
            sentwin::rhi::vulkan::GpuUploadQueue::kDefaultFrameBudget,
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
            sentwin::rhi::vulkan::VulkanBufferPagePool::default_config(),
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
        sentwin::rhi::vulkan::ChunkGpuUploadScheduler>(
            *gpu_upload_queue_,
            gpu_buffer_page_pool_,
            visibility_system_.chunk_residency_manager(),
            gpu_upload_queue_->frame_budget());
    create_descriptor_set_layout();
#ifndef SENTWIN_STANDALONE_RENDERER
    scene_.set_project_context(project_context_);
    const auto advance_project_stage =
        [&](sentwin::editor::EditorProjectInitializationStage stage) {
            if (project_lifecycle == nullptr) return;
            std::string lifecycle_error;
            if (!project_lifecycle->mark_initialized(
                    stage, &lifecycle_error))
                throw std::runtime_error(lifecycle_error);
        };
    scene_.initialize_asset_manager();
    registry_project_lifecycle_ = project_lifecycle;
    if(project_lifecycle)scene_.asset_manager().set_registry_operation_token(project_lifecycle->operation_token());
    scene_.asset_manager().set_registry_progress_callback([](std::string detail) {
        sentwin::core::startup::report("Recovering project Registry", "initializing", std::move(detail));
    });
    advance_project_stage(
        sentwin::editor::EditorProjectInitializationStage::AssetManager);
    sentwin::core::startup::report("Indexing project assets");
    scene_.initialize_asset_registry();
    advance_project_stage(
        sentwin::editor::EditorProjectInitializationStage::AssetRegistry);
    sentwin::core::startup::report("Loading artifact registry");
    scene_.initialize_artifact_registry();
    advance_project_stage(
        sentwin::editor::EditorProjectInitializationStage::ArtifactRegistry);
    if (project_lifecycle != nullptr) {
        sentwin::core::startup::report("Initializing C# services");
        auto* dotnet_host = project_lifecycle->editor_dotnet_host();
        if (dotnet_host == nullptr)
            throw std::runtime_error(
                "Editor DotNetHost is not bound to Project lifecycle");
        std::string script_error;
        auto script_services =
            sentwin::editor::EditorProjectScriptServices::create(
                editor_runtime_context_, project_context_,
                project_lifecycle->operation_token(), *dotnet_host,
                [manager = &scene_.asset_manager()](
                    const sentwin::editor::ScriptCompileResult& result,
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
            &texture_system_error,
            context_->sampler_anisotropy_limit())) {
        throw std::runtime_error(
            "Failed to initialize Vulkan Texture System: " +
            texture_system_error);
    }
    if(directional_shadow_system_.enabled()){
        const auto shadow_pass=directional_shadow_system_.initialize_depth_pass(
            editor_runtime_context_.shader_root,texture_system_.descriptor_set_layout());
        if(!shadow_pass.success())SENTWIN_WARN("Directional shadow depth pass disabled: {}",shadow_pass.diagnostic);
    }
#ifndef SENTWIN_STANDALONE_RENDERER
    {
        const auto root=editor_runtime_context_.installation_root/"assets/editor/builtin/environment-preview";
        const char* files[]{"radiance.texture","diffuse.texture","specular.texture","brdf.texture"};
        for(size_t i=0;i<4;++i){auto texture=std::make_shared<sentwin::assets::TextureAsset>();std::string error;
            if(!sentwin::assets::ModelArtifactReader::read(root/files[i],*texture,&error)||!texture_system_.register_texture(texture))
                throw std::runtime_error("Fixed Preview Environment unavailable: "+error);
            preview_environment_assets_[i]=std::move(texture);}
    }
#endif
    scene_.set_model_instance_deletion_observer(
        [this](
            bool before,
            Scene::ModelInstanceDeletionContext& deletion,
            double elapsed_milliseconds) {
            log_model_instance_deletion_lifecycle(
                before, deletion, elapsed_milliseconds);
        });
#ifndef SENTWIN_STANDALONE_RENDERER
    const char* baseline_environment = std::getenv("SENTWIN_PERF_BASELINE");
    performance_baseline_enabled_ =
        baseline_environment != nullptr &&
        std::string(baseline_environment) == "1";
    if (performance_baseline_enabled_) {
        const auto option = [](const char* key) {
            const char* value = std::getenv(key);
            return value && std::string_view(value) == "1";
        };
        performance_no_hiz_ = option("SENTWIN_PERF_NO_HIZ");
        performance_no_meshlet_ = option("SENTWIN_PERF_NO_MESHLET");
        performance_no_shadow_ = option("SENTWIN_PERF_NO_SHADOW");
        performance_selection_ = option("SENTWIN_PERF_SELECTION");
        performance_keep_empty_cull_ = option("SENTWIN_PERF_KEEP_EMPTY_CULL");
        SENTWIN_TRACE("GPU_PASS_EXPERIMENT NoHiZ={} NoMeshlet={} NoShadow={} Selection={}",
            performance_no_hiz_, performance_no_meshlet_, performance_no_shadow_, performance_selection_);
        SENTWIN_TRACE("GPU_PASS_EXPERIMENT KeepEmptyCull={}", performance_keep_empty_cull_);
        if (const char* scene_environment =
                std::getenv("SENTWIN_PERF_SCENE");
            scene_environment != nullptr &&
            *scene_environment != '\0') {
            std::filesystem::path requested_scene = scene_environment;
            if (requested_scene.is_relative()) {
                const auto project_relative =
                    project_context_.project_root / requested_scene;
                requested_scene = sentwin::editor::EditorSceneSession::
                        is_scene_path_in_assets(
                            project_relative,
                            project_context_.assets_root)
                    ? project_relative
                    : project_context_.assets_root / requested_scene;
            }
            requested_scene = std::filesystem::absolute(requested_scene).
                lexically_normal();
            if (sentwin::editor::EditorSceneSession::is_scene_path_in_assets(
                    requested_scene, project_context_.assets_root)) {
                performance_baseline_scene_ = requested_scene;
            } else {
                SENTWIN_WARN(
                    "SENTWIN_PERF_SCENE ignored because it is outside the "
                    "current Project Assets: '{}'",
                    requested_scene.string());
            }
        }
        // Opt-in deterministic benchmark observation state, never Scene data.
        if (const char* camera = std::getenv("SENTWIN_PERF_CAMERA")) {
            const auto value = nlohmann::json::parse(camera);
            if (!value.is_array() || value.size() != 5) throw std::runtime_error("SENTWIN_PERF_CAMERA requires [x,y,z,yaw,pitch]");
            for (const auto& component : value)
                if (!component.is_number() || !std::isfinite(component.get<double>())) throw std::runtime_error("Nonfinite benchmark camera");
            performance_camera_position_ = {value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
            performance_camera_yaw_ = value[3].get<float>();
            performance_camera_pitch_ = value[4].get<float>();
        }
        performance_camera_motion_ = std::getenv("SENTWIN_PERF_MOTION") != nullptr;
        performance_warm_reopen_ = std::getenv("SENTWIN_PERF_WARM_REOPEN") != nullptr;
        if (const char* duration = std::getenv("SENTWIN_PERF_EXIT_SECONDS"))
            performance_exit_seconds_ = std::clamp(std::stod(duration), 0.0, 3600.0);
        editor_camera_.set_pose(performance_camera_position_, performance_camera_yaw_, performance_camera_pitch_);
        performance_scene_load_started_ = std::chrono::steady_clock::now();
        if (!scene_.load_from_file(performance_baseline_scene_)) {
            SENTWIN_ERROR(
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
            {"cameraPosition", {performance_camera_position_.x, performance_camera_position_.y, performance_camera_position_.z}},
            {"cameraYawRadians", performance_camera_yaw_},
            {"cameraPitchRadians", performance_camera_pitch_},
            {"cameraMotion", performance_camera_motion_},
            {"motion", "x += 40*sin(2*pi*t/20), yaw += 0.04*sin(2*pi*t/20) after ready"},
        };
        SENTWIN_INFO("SENTWIN_PERF_JSON {}", configuration.dump());
    }
    std::filesystem::path editor_scene_path;
    sentwin::core::startup::report("Loading startup scene");
    if (performance_baseline_enabled_) {
        editor_scene_path = performance_baseline_scene_;
    } else {
        const auto initial_scene =
            sentwin::editor::EditorSceneSession::resolve_initial_scene(
                project_context_);
        if (!initial_scene.scene_path.empty()) {
            if (scene_.load_from_file(initial_scene.scene_path)) {
                editor_scene_path = initial_scene.scene_path;
                SENTWIN_INFO(
                    "Opened initial Scene: '{}' (source={})",
                    editor_scene_path.string(),
                    initial_scene.source == sentwin::editor::
                        EditorInitialSceneSource::Session
                        ? "Session"
                        : initial_scene.source == sentwin::editor::
                              EditorInitialSceneSource::ProjectSettingsDefault
                            ? "ProjectSettings"
                            : "ProjectAssets");
            } else {
                scene_.create_empty_scene();
                SENTWIN_WARN(
                    "Initial Scene is invalid: '{}'; opened in-memory "
                    "Untitled Scene",
                    initial_scene.scene_path.string());
            }
        } else {
            scene_.create_empty_scene();
            if (initial_scene.diagnostic.empty()) {
                SENTWIN_INFO(
                    "No project Scene or valid session; opened in-memory "
                    "Untitled Scene");
            } else {
                SENTWIN_WARN(
                    "Cannot restore previous Scene session: {}; opened "
                    "in-memory Untitled Scene",
                    initial_scene.diagnostic);
            }
        }
    }
    advance_project_stage(
        sentwin::editor::EditorProjectInitializationStage::SceneSession);
#endif
#ifndef SENTWIN_STANDALONE_RENDERER
    sentwin::core::startup::report("Creating render resources and pipelines");
#endif
    const auto hdr_format = VulkanOffscreenRenderTarget::supported_hdr_format(context_);
#ifdef SENTWIN_STANDALONE_RENDERER
    if (const auto* path = std::getenv("SENTWIN_TEST_SKIN_CAPTURE"); path && *path) {
        skin_validation_capture_ = sentwin::core::path_from_utf8(path);
        view_readback_for_validation_ = true;
    }
    if (const auto* path = std::getenv("SENTWIN_TEST_ANIMATION_CAPTURE"); path && *path)
        animation_validation_capture_ = sentwin::core::path_from_utf8(path);
#endif
    for (auto* view : {&scene_targets_, &game_targets_}) {
        bool request_msaa = false;
#ifndef SENTWIN_STANDALONE_RENDERER
        request_msaa = view == &scene_targets_;
#endif
        auto candidate = view->prepare(context_, swapchain_->extent(), hdr_format,
            editor_runtime_context_.shader_root, view_readback_for_validation_, request_msaa);
        if (request_msaa && candidate)
            SENTWIN_INFO("Scene View MSAA: {}x", static_cast<uint32_t>(candidate->hdr.sample_count()));
        sentwin::rhi::vulkan::VulkanViewTargets::Prepared previous;
        if (!view->publish(candidate, previous, context_->device(), {}))
            throw std::runtime_error("Initial view render targets were not prepared");
    }
    gpu_queue_family_=context_->find_queue_families(context_->physical_device()).graphics_family.value_or(UINT32_MAX);
    scene_hiz_.init(
        context_, scene_targets_.current().hdr.extent(),
        scene_targets_.current().hdr.depth_image_view(),
        editor_runtime_context_.shader_root,gpu_queue_family_);
    game_hiz_.init(
        context_, game_targets_.current().hdr.extent(),
        game_targets_.current().hdr.depth_image_view(),
        editor_runtime_context_.shader_root,gpu_queue_family_);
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
        context_->draw_indirect_count_uses_khr(),gpu_queue_family_);
    create_descriptor_pool();
    create_descriptor_sets();
    create_graphics_pipeline();
    {
        std::string ui_error;
        if (!runtime_ui_render_pass_.initialize(context_->physical_device(), context_->device(),
                game_targets_.current().display.load_render_pass(),
                editor_runtime_context_.shader_root, &ui_error,
                texture_system_.descriptor_set_layout()))
            SENTWIN_WARN("Runtime UI solid-rect overlay unavailable: {}", ui_error);
        initialize_world_ui_passes();
        const auto font_sources = sentwin::runtime::ui::runtime_font_sources(
            #ifdef SENTWIN_STANDALONE_RENDERER
            editor_runtime_context_);
#else
            editor_runtime_context_.runtime_resources());
#endif
        std::string font_error;
        runtime_ui_font_primary_ = sentwin::runtime::ui::RuntimeFontFace::load(
            font_sources.primary, &font_error);
        if (!runtime_ui_font_primary_)
            SENTWIN_WARN("Runtime UI default font unavailable: {}", font_error);
        if (!font_sources.cjk_fallback.empty())
            runtime_ui_font_fallback_ = sentwin::runtime::ui::RuntimeFontFace::load(
                font_sources.cjk_fallback);
        if (runtime_ui_font_primary_)
            runtime_ui_glyph_atlas_ = std::make_unique<sentwin::runtime::ui::RuntimeGlyphAtlas>(
                runtime_ui_font_primary_, runtime_ui_font_fallback_, 1024, 8);
        runtime_ui_font_project_uuid_ = project_context_.project_uuid;
        runtime_ui_validation_visual_ =
            std::getenv("SENTWIN_VALIDATE_UI_OVERLAY") != nullptr;
    }
    create_command_buffers();
    create_sync_objects();
#ifndef SENTWIN_STANDALONE_RENDERER
    sentwin::core::startup::report("Initializing fonts and editor interface");
    imgui_layer_.init(
        window_, context_, swapchain_, editor_runtime_context_, project_context_,
        project_lifecycle);
    // init establishes ProjectContext and clears old command scope. Bind the
    // authoring Scene afterwards so startup commands have a valid document ID
    // and Generation rather than being locked by an empty scope.
    imgui_layer_.set_scene(&scene_, editor_scene_path);
    imgui_layer_.set_spot_shadow_query([this](uint64_t scope,const GameObjectId& id,bool debug) {
        using namespace sentwin::scene;
        if(project_closing_||shutting_down_||scope!=scene_.runtime_scene_scope())return SpotShadowStatus{};
        const auto& data=scene_.extract_render_data();
        const auto light=std::find_if(data.local_lights.begin(),data.local_lights.end(),[&](const auto& l){return l.kind==LocalLightKind::Spot&&l.game_object_id==id;});
        if(light==data.local_lights.end())return SpotShadowStatus{SpotShadowState::Inactive};
        auto status=spot_shadow_system_.status(*light,data.extraction_scope,scene_.lifetime_generation());
        const auto token=spot_shadow_system_.ready_token(id);
        if(token&&token->content_generation!=data.local_lighting_generation)return SpotShadowStatus{SpotShadowState::Waiting};
        if(debug&&status.state==SpotShadowState::Ready&&token) {
            const auto* target=local_shadow_resources_.target(*token);
            if(!target)return SpotShadowStatus{SpotShadowState::Waiting};
            auto found=std::find_if(spot_depth_tickets_.begin(),spot_depth_tickets_.end(),[&](const auto& t){return t.token.owner==token->owner&&t.token.scope==token->scope&&t.token.lifetime==token->lifetime&&t.token.slot==token->slot&&t.token.generation==token->generation;});
            if(found==spot_depth_tickets_.end()&&spot_depth_tickets_.size()<32) {
                const auto descriptor=imgui_layer_.register_preview_texture(spot_shadow_system_.sampler(),target->depth_view,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
                if(descriptor){spot_depth_tickets_.push_back({*token,descriptor,gpu_cache_epoch_});found=std::prev(spot_depth_tickets_.end());}
            }
            if(found!=spot_depth_tickets_.end()){found->last_use=gpu_cache_epoch_;status.debug_texture=found->descriptor;local_shadow_resources_.mark_used(*token,gpu_cache_epoch_);}
        }
        return status;
    });
    imgui_layer_.restore_editor_session();
    imgui_layer_.set_point_shadow_query([this](uint64_t scope,const GameObjectId& id) {
        using namespace sentwin::scene;
        if(project_closing_||shutting_down_||scope!=scene_.runtime_scene_scope())return PointShadowStatus{};
        const auto& data=scene_.extract_render_data();
        const auto found=std::find_if(data.local_lights.begin(),data.local_lights.end(),[&](const auto& l){return l.kind==LocalLightKind::Point&&l.game_object_id==id;});
        return found==data.local_lights.end()?PointShadowStatus{PointShadowState::Inactive}:point_shadow_system_.status(*found,data.extraction_scope,scene_.lifetime_generation());
    });
    sentwin::core::startup::report("Preparing first frame");
    using namespace sentwin::editor::preview;
    texture_preview_gpu_=std::make_unique<TexturePreviewGpuBridge>(PreviewGpuBackend{
        [this](AssetPreviewCpuResult result,std::string& error)->PreviewGpuUpload {
            if(result.rgba8_pixels.size()!=size_t(result.width)*result.height*4 ||
               !result.width || !result.height) {error="Invalid preview RGBA8 payload";return {};}
            sentwin::assets::TextureAsset asset;
            asset.handle.uuid=result.key.asset_uuid;
            asset.name="TexturePreview:"+result.key.asset_uuid;
            asset.width=result.width;asset.height=result.height;
            const auto metadata=std::dynamic_pointer_cast<const TexturePreviewMetadata>(result.render_payload);
            asset.color_space=metadata?metadata->color_space:sentwin::assets::ColorSpace::Linear;
            asset.format=asset.color_space==sentwin::assets::ColorSpace::Srgb?
                sentwin::assets::PixelFormat::Rgba8Srgb:sentwin::assets::PixelFormat::Rgba8Unorm;
            asset.sampler.address_u=asset.sampler.address_v=sentwin::assets::TextureAddressMode::ClampToEdge;
            asset.data=std::move(result.rgba8_pixels);
            asset.mip_levels.push_back({asset.width,asset.height,1,0,0,0,asset.data.size()});
            auto texture=std::make_shared<sentwin::rhi::vulkan::GpuTexture>();
            auto ticket=texture->enqueue_upload(context_->physical_device(),context_->device(),*gpu_upload_queue_,asset,&error);
            if(!ticket) return {};
            return {texture,[ticket]{return ticket->complete();},[ticket]{return ticket->failed();},
                ticket,[ticket]{return ticket->timeline_value();}};
        },
        [this](const std::shared_ptr<void>& resource) {
            const auto texture=std::static_pointer_cast<sentwin::rhi::vulkan::GpuTexture>(resource);
            return imgui_layer_.register_preview_texture(texture->sampler(),texture->image_view());
        },
        [this](uint64_t descriptor){imgui_layer_.remove_preview_texture(descriptor);},
        [](const AssetPreviewKey& key,uint64_t generation,size_t bytes,uint64_t timeline,
            std::string_view event,std::string_view detail) {
            SENTWIN_TRACE("AssetPreview GPU {} Project={} Asset={} RequestGeneration={} "
                "ArtifactGeneration={} Bytes={} TimelineTarget={} (0=shared Fence batch) Detail={}",
                event,key.project_uuid,key.asset_uuid,generation,key.artifact_generation,bytes,timeline,detail);
        }
    });
    imgui_layer_.set_asset_preview_gpu_consumer([this](AssetPreviewCpuResult result) {
        auto* service=imgui_layer_.asset_preview_session().service();
        if(result.key.preview_type==AssetPreviewType::Model || std::dynamic_pointer_cast<const MaterialPreviewPayload>(result.render_payload)){
            model_preview_requests_.emplace_back(std::move(result),service?service->gpu_session_id():0);return;}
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
    model_preview_gpu_=std::make_unique<sentwin::rhi::vulkan::preview::VulkanAssetPreviewRenderer>();
    model_preview_gpu_->initialize(context_->physical_device(),context_->device());
    const auto load_preview_shader=[&](const char* name){
        auto bytes=read_file((editor_runtime_context_.shader_root/name).string());
        if(bytes.size()%4)throw std::runtime_error("Invalid Model Preview shader size");
        std::vector<uint32_t> words(bytes.size()/4);std::memcpy(words.data(),bytes.data(),bytes.size());return words;
    };
    try{model_preview_vertex_shader_=load_preview_shader("asset_preview_model.vert.spv");
        model_preview_fragment_shader_=load_preview_shader("asset_preview_model.frag.spv");
        material_preview_vertex_shader_=load_preview_shader("asset_preview_material.vert.spv");
        material_preview_fragment_shader_=load_preview_shader("asset_preview_material.frag.spv");
        material_preview_display_vertex_shader_=load_preview_shader("player_present.vert.spv");
        material_preview_display_fragment_shader_=load_preview_shader("view_display.frag.spv");}
    catch(const std::exception& error){SENTWIN_TRACE("ModelPreview shader unavailable: {}",error.what());}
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
    for (const auto* view : {&scene_targets_, &game_targets_}) {
        const auto source = view->current().display_source();
        auto binding = imgui_layer_.prepare_view_texture(source);
        imgui_layer_.publish_view_texture_after_gpu_completion(source, binding);
        imgui_layer_.discard_view_texture(binding);
    }
    resource_acceptance_=sentwin::tests::ResourceMaintenanceAcceptance::create(*this);
#else
    create_player_present_resources(game_targets_.current().display_source());
    SENTWIN_INFO("Player Vulkan renderer initialized: packaged Scene, streaming, shadows and Runtime UI; no ImGui.");
#endif
}

void VulkanRenderer::begin_project_close() {
    if (project_closing_ || shutting_down_) return;
    project_closing_ = true;
    point_shadow_system_.cancel(local_shadow_resources_);
    local_shadow_resources_.reset(gpu_cache_epoch_);
    scene_.asset_manager().cancel_registry_maintenance();
    world_ui_layout_.invalidate(); world_ui_text_cache_.clear(); world_ui_failures_.clear();
    runtime_ui_visuals_.clear();
    runtime_ui_layout_.invalidate();
    runtime_ui_text_cache_.clear();
    shutdown_ui_requested_ = true;
#ifndef SENTWIN_STANDALONE_RENDERER
    imgui_layer_.begin_project_close();
#endif

    if (gpu_upload_queue_) gpu_upload_queue_->begin_shutdown();
    texture_system_.begin_shutdown();
    environment_system_.cancel_pending();
    for (auto& pending : pending_asset_loads_) {
        if (pending && pending->job) pending->job->cancel();
    }
    for (auto& pending : pending_model_uploads_) {
        if (!pending) continue;
        pending->cancelled = true;
        pending->error = "ProjectClosing";
    }
    const auto close_texture_statistics = texture_system_.statistics();
    SENTWIN_TRACE(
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
        SENTWIN_ERROR("Project close GPU Upload drain failed: {}", drain.error);
    } else {
        SENTWIN_INFO(
            "Project close GPU Upload drain completed: timeline={} "
            "waitMs={:.3f}",
            gpu_upload_queue_->statistics().timeline_value,
            gpu_upload_queue_->statistics().fence_or_timeline_wait_milliseconds);
    }
}

void VulkanRenderer::cleanup() {
#ifdef SENTWIN_STANDALONE_RENDERER
    const auto texture_summary = texture_system_.statistics();
    SENTWIN_INFO("Player render summary: Frames={} ModelDrawCalls={} SkinnedDrawCalls={} UiDrawCalls={} TextureGpuEntries={} PendingTextureUploads={}",
        player_presented_frames_, player_model_draw_calls_, player_skinned_draw_calls_, player_ui_draw_calls_,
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
            SENTWIN_ERROR("Renderer upload drain failed: {}", drain.error);
    }
    chunk_upload_scheduler_.reset();
    pending_model_uploads_.clear();
    pending_first_frames_.clear();
    const VkResult preview_shutdown_completion=vkDeviceWaitIdle(device);
    if (preview_shutdown_completion==VK_SUCCESS)
        for(uint32_t slot=0;slot<kMaxFramesInFlight;++slot)collect_gpu_timestamps(slot);
    flush_gpu_frame_samples();
    if (frame_timestamp_pool_) vkDestroyQueryPool(device, frame_timestamp_pool_, nullptr);
    frame_timestamp_pool_ = VK_NULL_HANDLE;
#ifndef SENTWIN_STANDALONE_RENDERER
    SENTWIN_TRACE("AssetPreview Shutdown GPU barrier Result={} ModelTickets={} QueuedModelRequests={} PreviewOwners={}",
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
    imgui_layer_.set_spot_shadow_query({});
    imgui_layer_.set_point_shadow_query({});
    for(const auto& t:spot_depth_tickets_)if(t.descriptor)imgui_layer_.remove_preview_texture(t.descriptor);
    spot_depth_tickets_.clear();
    SENTWIN_TRACE("AssetPreview Shutdown resources released before ImGui/Device: ModelTickets={} QueuedModelRequests={} PreviewOwners={}",
        model_preview_tickets_.size(),model_preview_requests_.size(),
        model_runtime_resource_references_.owner_count(ModelRuntimeReferenceClass::Preview));
#endif
    directional_shadow_system_.shutdown(true);
    local_shadow_resources_.shutdown(true);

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
#ifndef SENTWIN_STANDALONE_RENDERER
    imgui_layer_.update_session_scene_camera(
        editor_camera_.position(), editor_camera_.yaw_radians(),
        editor_camera_.pitch_radians());
    imgui_layer_.cleanup();
#endif
    model_draw_pass_.cleanup();
    runtime_ui_render_pass_.cleanup();
    for (auto& pass : world_ui_render_passes_) pass.cleanup();
    world_ui_layout_.invalidate(); world_ui_text_cache_.clear();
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
    cleanup_graphics_pipeline();
#ifdef SENTWIN_STANDALONE_RENDERER
    cleanup_player_present_resources();
#endif
    scene_targets_.cleanup_after_gpu_completion();
    game_targets_.cleanup_after_gpu_completion();
    cleanup_descriptor_pool();
    cleanup_uniform_buffers();
    texture_system_.shutdown();
    visibility_system_.shutdown();
    model_bindings_.clear();
#ifdef SENTWIN_STANDALONE_RENDERER
    // CPU instances no longer own GPU resources. Renderer binding leases are
    // released before the cache and page pool below.
    scene_.set_model_instance_deletion_observer({});
    scene_.cleanup();
    const auto remaining_meshes = gpu_mesh_cache_.detailed_statistics();
    SENTWIN_TRACE("Player GPU cleanup before mesh cache clear: Active={} Retired={} ExternalReferences={}",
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
    warm_mesh_reference_versions_.clear();
    warm_texture_reference_owners_.clear();
#ifndef SENTWIN_STANDALONE_RENDERER
    scene_.cleanup();
#endif
    if (!gpu_buffer_page_pool_.shutdown()) {
        const auto pages = gpu_buffer_page_pool_.statistics();
        SENTWIN_ERROR(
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
    scene_.publish_material_updates();

    DrawingScope drawing_scope(is_drawing_);
    fd::Scope frame_tail(fd::Stage::Tail);
#ifndef SENTWIN_STANDALONE_RENDERER
    if (window_ != nullptr && glfwWindowShouldClose(window_)) {
        if (!imgui_layer_.request_close())
            glfwSetWindowShouldClose(window_, GLFW_FALSE);
    }
#endif
    visibility_system_.begin_render_frame();
    previous_frame_draw_calls_ = frame_draw_calls_;
    frame_draw_calls_ = 0;
    frame_skinned_draw_calls_ = 0;
    scene_frame_draw_calls_ = 0;
    scene_visible_chunks_ = 0;
    scene_frame_rendered_ = false;

    VkDevice device = context_->device();
    VkFence current_fence = in_flight_fences_[current_frame_];
    VkSemaphore image_available_semaphore =
        image_available_semaphores_[current_frame_];

    fd::Scope gpu_wait(fd::Stage::GpuWait);
    fd::Scope frame_fence_wait(fd::Stage::FrameFenceWait);
    check_vk(vkWaitForFences(device, 1, &current_fence, VK_TRUE, UINT64_MAX),
        "Failed to wait for in-flight fence");
    frame_fence_wait.finish();
    gpu_wait.finish();
    // The existing frame fence already protects this slot. Never add WAIT_BIT
    // or a queue/device idle just to obtain diagnostics.
    ++gpu_render_frame_;
    collect_gpu_timestamps(current_frame_);
    preview_completed_frame_=std::max(preview_completed_frame_,preview_fence_frames_[current_frame_]);
    {
        fd::Scope reference_profile(fd::Stage::InFlightReferences);
        model_runtime_resource_references_.remove_owner(
            ModelRuntimeReferenceClass::RendererInFlight,
            "frame:" + std::to_string(current_frame_));
    }
    ++gpu_cache_epoch_;
    sentwin::core::CommitFrameBinding commit_frame(resource_commit_budget_,gpu_cache_epoch_,fd::diagnostic_identity(project_context_.project_uuid.c_str()));
    struct CommitFrameDiagnostics {
        sentwin::core::ResourceCommitBudget& budget;
        ~CommitFrameDiagnostics() {
            fd::count(fd::Counter::ResourceCommitMicroseconds,static_cast<uint64_t>(budget.sample().cpu_ms*1000));
            fd::count(fd::Counter::ResourceCommitSteps,budget.sample().steps);
            fd::count(fd::Counter::ResourceCommitOverruns,budget.sample().overruns);
        }
    } commit_diagnostics{resource_commit_budget_};
#ifndef SENTWIN_STANDALONE_RENDERER
    for(auto it=spot_depth_tickets_.begin();it!=spot_depth_tickets_.end();) {
        if(it->last_use<gpu_cache_epoch_-1&&it->last_use<=preview_completed_frame_){imgui_layer_.remove_preview_texture(it->descriptor);it=spot_depth_tickets_.erase(it);}else ++it;
    }
#endif
    // Shadow resolution changes are staged and committed only after a full
    // replacement exists. Old descriptor/image state remains retired for the
    // in-flight frame window; no vkDeviceWaitIdle is used for resizing.
    const std::uint32_t requested_shadow_resolution =
        scene_.extract_render_data().directional_light.shadow_resolution;
    const auto shadow_request =
        directional_shadow_system_.request_resolution(
            requested_shadow_resolution);
    if (shadow_request.status == sentwin::rhi::vulkan::
            ShadowMapResourceStatus::Success) {
        const auto shadow_commit =
            directional_shadow_system_.commit_pending(gpu_cache_epoch_);
        if (!shadow_commit.success()) {
            SENTWIN_WARN(
                "Directional shadows disabled after resource resize: {}",
                shadow_commit.diagnostic);
        }
    }
    directional_shadow_system_.collect_retired(
        gpu_cache_epoch_ > kMaxFramesInFlight
            ? gpu_cache_epoch_ - kMaxFramesInFlight
            : 0);
    local_shadow_resources_.collect(preview_completed_frame_);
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
#ifndef SENTWIN_STANDALONE_RENDERER
    if(!project_closing_)scene_.asset_manager().pump_registry_maintenance(
        registry_project_lifecycle_ ? registry_project_lifecycle_->operation_token() : 0);
#endif
    const uint64_t registry_generation =
        scene_.asset_manager().artifact_registry_generation();
    if (registry_generation != processed_artifact_registry_generation_) {
        for (const auto& change :
             scene_.asset_manager().last_artifact_registry_changes()) {
            if (change.type !=
                    sentwin::assets::AssetRegistryChangeType::Removed &&
                change.type !=
                    sentwin::assets::AssetRegistryChangeType::Modified &&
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
        if(!project_closing_)scene_.retry_missing_models();
    }
    texture_system_.begin_frame(gpu_cache_epoch_);
    if(!project_closing_) {
#ifndef SENTWIN_STANDALONE_RENDERER
        if(const auto retry=imgui_layer_.take_environment_retry();retry && retry->first==scene_.runtime_scene_scope()&&retry->second==scene_.display_settings().environment.environment_uuid)environment_system_.retry();
#endif
        environment_system_.update(scene_.asset_manager(),texture_system_,scene_.runtime_scene_scope(),scene_.lifetime_generation(),scene_.display_settings().environment);
#ifndef SENTWIN_STANDALONE_RENDERER
        imgui_layer_.set_environment_status(scene_.runtime_scene_scope(),scene_.lifetime_generation(),scene_.display_settings().environment.environment_uuid,
            environment_system_.state_label(),environment_system_.diagnostic(),environment_system_.using_previous());
#endif
    }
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

#ifndef SENTWIN_STANDALONE_RENDERER
    resize_offscreen_render_target_if_needed();
    resize_game_render_target_if_needed();

#endif
    uint32_t image_index = 0;
    fd::Scope acquire_profile(fd::Stage::GpuWait);
    fd::Scope acquire_call(fd::Stage::Acquire);
    VkResult acquire_result = vkAcquireNextImageKHR(
        device,
        swapchain_->swapchain(),
        UINT64_MAX,
        image_available_semaphore,
        VK_NULL_HANDLE,
        &image_index);
    acquire_call.finish();
    acquire_profile.finish();

    if (acquire_result == VK_ERROR_OUT_OF_DATE_KHR) {
        SENTWIN_INFO("vkAcquireNextImageKHR returned {}; recreating swapchain",
            vk_result_to_string(acquire_result));
        recreate_swapchain();
        return;
    }

    if (acquire_result == VK_SUBOPTIMAL_KHR) {
#ifndef SENTWIN_STANDALONE_RENDERER
        SENTWIN_INFO("vkAcquireNextImageKHR returned {}; recreating swapchain",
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
        SENTWIN_ERROR("vkAcquireNextImageKHR failed: {}", vk_result_to_string(acquire_result));
        throw std::runtime_error("Failed to acquire Vulkan swapchain image");
    }

    if (images_in_flight_[image_index] != VK_NULL_HANDLE) {
        fd::Scope image_wait_profile(fd::Stage::GpuWait);
        fd::Scope image_fence_profile(fd::Stage::ImageFenceWait);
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
#ifndef SENTWIN_STANDALONE_RENDERER
    hi_z_requested_ = imgui_layer_.hi_z_occlusion_enabled();
    if (performance_no_hiz_) hi_z_requested_ = false;
#endif
    if (hi_z_requested_ != previous_hi_z_requested_) {
        previous_hi_z_requested_ = hi_z_requested_;
        hi_z_benchmark_warmup_frames_ = 30;
        if (hi_z_requested_) {
            scene_hiz_.invalidate();
            game_hiz_.invalidate();
        }
        visibility_system_.invalidate_depth_history();
        SENTWIN_INFO(
            "Hi-Z benchmark mode changed: {} (30 warm-up frames)",
            hi_z_requested_ ? "Enabled" : "Disabled");
    }

#ifndef SENTWIN_STANDALONE_RENDERER
    const auto focus = imgui_layer_.scene_focus_target();
    const VkExtent2D scene_extent = scene_targets_.current().hdr.extent();
    const float scene_aspect_ratio = scene_extent.height == 0 ? 1.0f :
        static_cast<float>(scene_extent.width) / static_cast<float>(scene_extent.height);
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
            scene_aspect_ratio,
            focus ? &*focus : nullptr,
            scene_.lifetime_generation());
    } else {
        scene_.publish_material_updates();
        const auto& data = scene_.extract_render_data();
        const bool ready = pending_asset_loads_.empty() && pending_model_uploads_.empty() &&
            (!gpu_upload_queue_ || gpu_upload_queue_->idle()) &&
            std::all_of(data.models.begin(), data.models.end(), [](const auto& model) {
                return model.runtime_instance && model.runtime_instance->render_ready();
            });
        if (ready) performance_ready_seconds_ += delta_time;
        if (performance_camera_motion_ && ready) {
            const float wave = std::sin(static_cast<float>(performance_ready_seconds_ * 6.283185307179586 / 20.0));
            editor_camera_.set_pose(performance_camera_position_ + glm::vec3(40.0f * wave, 0, 0),
                performance_camera_yaw_ + 0.04f * wave, performance_camera_pitch_);
        }
        if (ready && performance_exit_seconds_ > 0 && performance_ready_seconds_ >= performance_exit_seconds_) {
            if (performance_warm_reopen_ && performance_pass_ == 0) {
                ++performance_pass_;
                performance_ready_seconds_ = 0;
                performance_first_model_presented_ = false;
                performance_steady_model_recorded_ = false;
                performance_scene_load_started_ = std::chrono::steady_clock::now();
                SENTWIN_INFO("SENTWIN_PERF_JSON {}", (nlohmann::json{
                    {"event", "ModelMeasurementReopen"}, {"frame", fd::state.frame_id}}).dump());
                if (!scene_.load_from_file(performance_baseline_scene_))
                    throw std::runtime_error("Cannot reopen the benchmark Scene");
                imgui_layer_.set_scene(&scene_, performance_baseline_scene_);
            } else {
                glfwSetWindowShouldClose(window_, GLFW_TRUE);
            }
        }
    }

    imgui_layer_.set_scene_camera_speed(editor_camera_.fly_speed());
    imgui_layer_.set_scene_camera_matrices(
        editor_camera_.view_matrix(),
        editor_camera_.projection_matrix(scene_aspect_ratio));

#endif
    {
        fd::Scope scene_profile(fd::Stage::SceneUpdate);
#ifndef SENTWIN_STANDALONE_RENDERER
        // Publish already-created extents before script callbacks; queries do not resize.
        imgui_layer_.set_game_query_output(
            ImVec2(float(game_targets_.current().hdr.extent().width),float(game_targets_.current().hdr.extent().height)),game_output_ready());
#endif
        // Runtime advances once. GPU receivers are published from the final
        // Scene data, after this tick and any Inspector/Scene mutations.
#ifndef SENTWIN_STANDALONE_RENDERER
        if (!imgui_layer_.update_play_runtime(delta_time)) scene_.update(delta_time);
#endif
    }
    fd::Scope editor_profile(fd::Stage::EditorUi);
#ifndef SENTWIN_STANDALONE_RENDERER
    publish_editor_background_tasks(delta_time);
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
        SENTWIN_TRACE(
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
#ifndef SENTWIN_STANDALONE_RENDERER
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
        queue_embedded_model_loads();
    }
#ifndef SENTWIN_STANDALONE_RENDERER
    imgui_layer_.end_frame();
    if (window_ != nullptr && imgui_layer_.take_close_confirmed())
        glfwSetWindowShouldClose(window_, GLFW_TRUE);
#endif
    editor_profile.finish();
    {
        fd::Scope reference_profile(fd::Stage::References);
        sync_runtime_resource_references();
    }
    struct CancelUnsubmitted {
        sentwin::rhi::vulkan::GpuTimestampRecorder& recorder;uint32_t slot;
        ~CancelUnsubmitted(){if(auto sample=recorder.cancel(slot))fd::host_gpu_history.push(*sample);}
    } cancel_unsubmitted{gpu_timestamps_,current_frame_};
    [[maybe_unused]] const auto camera_presentation = [&] {
        fd::Scope record_profile(fd::Stage::CommandRecord);
        return record_command_buffer(command_buffers_[image_index], image_index);
    }();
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
    fd::Scope submit_call(fd::Stage::QueueSubmit);
    const auto submitted_ns=gpu_timestamps_.recorded(current_frame_)?fd::monotonic_nanoseconds():0;
    const auto submit_result=vkQueueSubmit(context_->graphics_queue(),1,&submit_info,current_fence);
    if(submit_result!=VK_SUCCESS) {
        if(auto cancelled=gpu_timestamps_.cancel(current_frame_))fd::host_gpu_history.push(*cancelled);
    }
    check_vk(submit_result,"Failed to submit Vulkan draw command buffer");
    gpu_timestamps_.submitted(current_frame_,++gpu_submission_,submitted_ns);
    submit_call.finish();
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

    fd::Scope present_call(fd::Stage::Present);
    VkResult present_result =
        vkQueuePresentKHR(context_->present_queue(), &present_info);
    present_call.finish();
    submit_profile.finish();

    if (present_result == VK_ERROR_OUT_OF_DATE_KHR ||
        present_result == VK_SUBOPTIMAL_KHR ||
        framebuffer_resized) {
        SENTWIN_INFO("vkQueuePresentKHR returned {}; framebuffer_resized={}",
            vk_result_to_string(present_result),
            framebuffer_resized);
        framebuffer_resized = false;
        recreate_swapchain();
        return;
    }

    if (present_result != VK_SUCCESS) {
        SENTWIN_ERROR("vkQueuePresentKHR failed: {}", vk_result_to_string(present_result));
        throw std::runtime_error("Failed to present Vulkan swapchain image");
    }
#ifndef SENTWIN_STANDALONE_RENDERER
    if (sentwin::core::startup::pending() && ++startup_presented_frames_ >= 2) {
        // The first UI frame establishes dock/viewport sizes. Present the next
        // complete frame while hidden, then drain that one-time startup work.
        check_vk(vkQueueWaitIdle(context_->graphics_queue()), "Cannot complete Editor startup frame");
        check_vk(vkQueueWaitIdle(context_->present_queue()), "Cannot complete Editor startup presentation");
        glfwShowWindow(window_);
        glfwFocusWindow(window_);
        sentwin::core::startup::report("Ready", "ready");
        SENTWIN_INFO("Editor startup ready: first frame prepared and window shown");
    }
    if(!sentwin::core::startup::pending())scene_.asset_manager().mark_first_interactive_frame();
#else
    player_presented_camera_ = camera_presentation;
    if (const auto scope = last_presented_scene_scope(); scope && player_frame_presented_)
        player_frame_presented_(scope);
    ++player_presented_frames_;
    player_model_draw_calls_ += frame_draw_calls_;
    player_skinned_draw_calls_ += frame_skinned_draw_calls_;
    if (frame_skinned_draw_calls_ == 2 && last_presented_scene_scope()) {
        if (!skin_validation_capture_.empty()) {
            capture_skin_validation_frame();
            if (!animation_validation_capture_.empty())
                animation_validation_start_ = scene_.runtime_elapsed_seconds();
        } else if (animation_validation_start_ &&
            scene_.runtime_elapsed_seconds() - *animation_validation_start_ >= .75) {
            skin_validation_capture_ = std::move(animation_validation_capture_);
            animation_validation_start_.reset();
            capture_skin_validation_frame();
        }
    }
#endif
    finish_performance_baselines(delta_time);

    current_frame_ = (current_frame_ + 1) % kMaxFramesInFlight;

    visibility_system_.finish_render_frame(
        kEnableAutomaticModelLod,
        kEnableMeshletVisibility,
        hi_z_requested_);
    update_model_delete_performance(delta_time);
#ifndef SENTWIN_STANDALONE_RENDERER
    if(resource_acceptance_ && !project_closing_)resource_acceptance_->tick();
#endif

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
            SENTWIN_INFO(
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
                SENTWIN_INFO(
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
    // Formal Player boundary: Tick/callbacks and this frame's CPU/GPU submission
    // are finished. Other slots remain protected by their existing fences.
    if (player_scene_frame_boundary_) player_scene_frame_boundary_();

}















bool VulkanRenderer::instantiate_project_model(
    const std::filesystem::path& source_path) {
    if (shutting_down_) return false;
    sentwin::assets::ModelSourceMeta source_meta;
    std::string metadata_error;
    const std::filesystem::path meta_path =
        sentwin::assets::model_meta_path(source_path);
    if (!sentwin::assets::load_model_source_meta(
            meta_path,
            source_meta,
            &metadata_error)) {
        SENTWIN_ERROR(
            "Cannot instantiate Project model '{}': Model .meta is "
            "missing or invalid: {}. Use Reimport to rebuild Artifacts.",
            source_path.string(),
            metadata_error);
        return false;
    }
    if (source_meta.model_artifact_uuid.empty()) {
        SENTWIN_ERROR(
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
        sentwin::core::path_to_utf8(source_path.stem()),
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
    uint64_t runtime_generation, bool embedded) {
    if (shutting_down_ || project_closing_) return false;
    const std::filesystem::path artifact_root =
        project_context_.artifact_root();
    const auto& registry = scene_.asset_manager().artifact_registry();
    const auto model_relative_path =
        registry.relative_path_for_uuid(model_ref.uuid);
    if (!model_relative_path) {
        SENTWIN_ERROR(
            "Missing Asset: type=Model uuid='{}' object='{}' fallback=None",
            model_ref.uuid,
            instance_name);
        return false;
    }

    // RuntimeDetached describes instances which existed when deletion was
    // requested; it must not permanently blacklist the Model Asset UUID.
    // A later explicit instantiate request creates a new lifetime and is
    // allowed to reuse the CPU/GPU warm cache.
    if (embedded) {
        const auto* renderer = scene_.embedded_model_renderer(game_object_id);
        if (!renderer) return false;
        const auto old = detached_embedded_model_generations_.find(model_ref.uuid);
        if (old != detached_embedded_model_generations_.end()) {
            if (old->second == renderer->embedded_model()->generation) return false;
            detached_embedded_model_generations_.erase(old);
        }
    }
    runtime_detached_model_uuids_.erase(model_ref.uuid);

    sentwin::assets::ModelAssetLoadRequest request;
    request.model_uuid = model_ref.uuid;
    request.model_artifact_path =
        std::filesystem::path(artifact_root) / *model_relative_path;
    request.registry_generation =
        scene_.asset_manager().artifact_registry_generation();
    if (embedded) {
        const auto* renderer = scene_.embedded_model_renderer(game_object_id);
        if (!renderer) return false;
        request.generated_prefab_uuid = renderer->embedded_model()->prefab.uuid;
    }
    for (const auto& entry : scene_.asset_manager().asset_registry().entries()) {
        if (entry.type != sentwin::assets::AssetType::Material) continue;
        request.user_material_paths.emplace(entry.handle.uuid, project_context_.assets_root / entry.relative_path);
    }
    for (const auto& entry : registry.entries()) {
        request.artifact_paths.emplace(
            entry.handle.uuid,
            std::filesystem::path(artifact_root) / entry.relative_path);
    }

    auto pending = std::make_unique<PendingAssetLoad>();
    pending->job = std::make_unique<sentwin::assets::AssetLoadJob>();
    pending->model_ref = model_ref;
    pending->transform = transform;
    pending->instance_name = instance_name;
    pending->active = active;
    pending->game_object_id = std::move(game_object_id);
    pending->parent_id = std::move(parent_id);
    pending->transform_is_local = transform_is_local;
    pending->embedded = embedded;
    pending->registry_generation = request.registry_generation;
    pending->runtime_generation = runtime_generation;
    pending->project_uuid = project_context_.project_uuid;
    pending->scene_generation = scene_.lifetime_generation();
    pending->request_identity = model_async_request_identity(
        project_context_.project_uuid, scene_, pending->game_object_id,
        pending->model_ref.uuid, pending->runtime_generation, embedded);
    pending->queued_at = std::chrono::steady_clock::now();
    std::string start_error;
    // Keep queued requests lightweight; admit bounded background work below.
    pending->deferred_request = std::move(request);
    SENTWIN_INFO(
        "Model Artifact background load queued: uuid='{}' object='{}' "
        "registryGeneration={}",
        model_ref.uuid,
        instance_name,
        pending->registry_generation);
    pending_asset_loads_.push_back(std::move(pending));
    return true;
}

void VulkanRenderer::queue_embedded_model_loads() {
    scene_.release_unused_embedded_models();
    const auto& models = scene_.extract_render_data().models;
    std::set<std::string> busy;
    std::set<std::uint64_t> live;
    for (const auto& job : pending_asset_loads_)
        if (job->embedded) busy.insert(job->model_ref.uuid);
    for (const auto& upload : pending_model_uploads_)
        if (upload->embedded) busy.insert(upload->model_ref.uuid);
    for (const auto& proxy : models) {
        if (proxy.embedded_generation.empty() || proxy.runtime_instance) continue;
        const auto target = model_load_target(scene_, proxy.game_object_id, true);
        if (target.uuid.empty()) continue;
        const auto* renderer = scene_.embedded_model_renderer(proxy.game_object_id);
        if (scene_.has_embedded_model_resources(*renderer->embedded_model())) continue;
        live.insert(target.generation);
        if (failed_embedded_model_requests_.contains(target.generation) ||
            !busy.insert(target.uuid).second) continue;
        const auto* object = scene_.game_object(proxy.game_object_id);
        if (!instantiate_artifact_model(proxy.model_ref, {}, object->name(), true,
                proxy.game_object_id, {}, false, target.generation, true))
            failed_embedded_model_requests_.insert(target.generation);
    }
    std::erase_if(failed_embedded_model_requests_, [&](auto generation) { return !live.contains(generation); });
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
    std::shared_ptr<const sentwin::assets::ModelAssetLoadResult> loaded_result,
    std::chrono::steady_clock::time_point asset_load_queued_at, bool embedded) {
    if (shutting_down_ || project_closing_ || !loaded_result) return false;
    const std::filesystem::path artifact_root =
        project_context_.artifact_root();
    const auto total_begin = std::chrono::steady_clock::now();
    double artifact_read_milliseconds = 0.0;
    uint64_t uploaded_bytes = 0;
    const sentwin::assets::AssetRegistry& registry =
        scene_.asset_manager().artifact_registry();
    const auto model_relative_path =
        registry.relative_path_for_uuid(model_ref.uuid);
    if (!model_relative_path) {
        SENTWIN_ERROR(
            "Missing Asset: type=Model uuid='{}' object='{}' fallback=None",
            model_ref.uuid,
            instance_name);
        return false;
    }
    runtime_detached_model_uuids_.erase(model_ref.uuid);

    const std::filesystem::path model_artifact_path =
        std::filesystem::path(artifact_root) / *model_relative_path;
    sentwin::assets::ArtifactLoadStatistics artifact_statistics;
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
        SENTWIN_ERROR(
            "Cannot load Model Artifact uuid='{}': {}",
            model_ref.uuid,
            read_error);
        return false;
    }
    artifact_read_milliseconds +=
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - read_begin).count();

    auto pending = std::make_unique<PendingModelUpload>();
    pending->retained_cpu_payload_bytes=loaded_result->retained_payload_bytes;
    pending->cpu_ready_at=loaded_result->ready_at;
    pending->create_info.model = model;
    pending->create_info.skeleton = loaded_result->skeleton;
    pending->create_info.animations = loaded_result->animations;
    pending->create_info.artifact_content_hash = loaded_result->model_key.content_hash;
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
    pending->embedded = embedded;
    if (embedded) {
        const auto* renderer = scene_.embedded_model_renderer(pending->create_info.game_object_id);
        if (!renderer || loaded_result->embedded_slots.empty()) return false;
        pending->model_generation = renderer->embedded_model()->generation;
        pending->embedded_slots = loaded_result->embedded_slots;
    }
    pending->project_uuid = project_context_.project_uuid;
    pending->scene_generation = scene_.lifetime_generation();
    pending->registry_generation =
        scene_.asset_manager().artifact_registry_generation();
    pending->request_identity = model_async_request_identity(
        project_context_.project_uuid, scene_,
        pending->create_info.game_object_id, pending->model_ref.uuid,
        pending->runtime_generation, embedded);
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
    // CPU decode and lookup/topology preparation are complete on the worker.
    // Do not perform any Vulkan allocation or Mesh conversion in this handoff.
    pending->loaded_result = loaded_result;
    pending->create_info.materials = loaded_result->materials;
    pending->create_info.source_materials = loaded_result->source_materials;
    pending->create_info.textures = loaded_result->textures;
    pending->chunk_count = loaded_result->chunk_count;
    pending->lod_count = loaded_result->lod_count;
    pending->meshlet_count = loaded_result->meshlet_count;
    pending->vertex_count = loaded_result->vertex_count;
    pending->index_count = loaded_result->index_count;
    pending->triangle_count = loaded_result->index_count / 3;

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
        SENTWIN_WARN(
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
    SENTWIN_INFO(
        "SENTWIN_PERF_JSON {}",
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
    SENTWIN_INFO(
        "Model GPU preparation queued [Artifact]: name='{}', uuid='{}', "
        "artifact='{}', cacheHit={}, "
        "meshes={}, chunks={}, lods={}, meshlets={}, initiallyQueuedBytes={}, "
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
    SENTWIN_TRACE("MODEL_COLD_LOAD_IO UUID={} FileOpenCount={} ReadCallCount={} ReadBytes={} "
        "DeserializeMs={} CopyBytes={} CopyCount={} LockWaitMs={} PeakReadBufferBytes={}",
        model_ref.uuid, artifact_statistics.file_open_count, artifact_statistics.read_call_count,
        artifact_statistics.read_bytes, artifact_statistics.deserialize_milliseconds(),
        artifact_statistics.copy_bytes, artifact_statistics.copy_count,
        artifact_statistics.cache_lock_wait_milliseconds, artifact_statistics.peak_read_buffer_bytes);
    SENTWIN_INFO(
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
    SENTWIN_INFO(
        "GPU Mesh Cache: hits={}, misses={}, pendingTickets={}, "
        "estimatedBytes={}, uploads={}, evictions={}, active={}, retired={}",
        gpu_cache_statistics.cache_hits,
        gpu_cache_statistics.cache_misses,
        gpu_cache_statistics.pending_ticket_count,
        gpu_cache_statistics.resident_bytes,
        gpu_cache_statistics.upload_count,
        gpu_cache_statistics.eviction_count,
        gpu_cache_statistics.active_entries,
        gpu_cache_statistics.retired_entries);
    return true;
}

#ifdef SENTWIN_STANDALONE_RENDERER
VulkanRenderer::PlayerResourceObservation VulkanRenderer::player_resource_observation() const {
    const auto cpu=scene_.asset_manager().cpu_asset_cache_statistics();
    const auto mesh=gpu_mesh_cache_.statistics();const auto texture=texture_system_.statistics();
    const auto pages=gpu_buffer_page_pool_.statistics();
    PlayerResourceObservation out;
    out.asset_jobs=pending_asset_loads_.size();out.model_plans=pending_model_uploads_.size();
    out.queue_uploads=gpu_upload_queue_?gpu_upload_queue_->pending_upload_count():0;out.cleanup_chunks=pending_chunk_cleanup_.size();
    out.cpu_payload_bytes=cpu.resident_bytes;out.mesh_estimated_bytes=mesh.resident_bytes;
    out.retired_mesh_estimated_bytes=mesh.retired_estimated_bytes;out.texture_payload_bytes=texture.residency.resident_bytes;
    out.buffer_page_bytes=pages.allocated_bytes;out.staging_bytes=gpu_upload_queue_?gpu_upload_queue_->staging_pool_statistics().current_bytes:0;
    out.texture_entries=texture.residency.entry_count;out.texture_references=texture.residency.reference_count;
    out.retired_textures=texture.retired_textures;out.mesh_entries=mesh.active_entries;out.mesh_uploads=mesh.upload_count;
    out.instance_owners=instance_reference_collections_.size();out.pending_owners=pending_reference_collections_.size();
    out.in_flight_owners=model_runtime_resource_references_.owner_count(ModelRuntimeReferenceClass::RendererInFlight);
    out.warm_mesh_owners=warm_mesh_reference_owners_.size();out.warm_texture_owners=warm_texture_reference_owners_.size();
    out.accounting_valid=mesh.accounting_valid&&texture.residency.accounting_valid;return out;
}
void VulkanRenderer::retire_player_scene_publication() {
    player_presented_camera_ = {};
    // No waits, cache clear or per-UUID detached flag: B can share A's assets.
    for (auto& pending : pending_asset_loads_) if (pending->job) pending->job->cancel();
    for (auto& pending : pending_model_uploads_) { pending->cancelled = true; pending->error = "RuntimeDetached"; }
    model_bindings_.clear(); pending_first_frames_.clear();
    instance_reference_collections_.clear(); pending_reference_collections_.clear();
    model_runtime_resource_references_.retain_owners(ModelRuntimeReferenceClass::Instance, {});
    model_runtime_resource_references_.retain_owners(ModelRuntimeReferenceClass::PendingUpload, {});
    submitted_reference_versions_.clear(); submitted_reference_collection_.reset();
    // Other frame slots keep RendererInFlight references until THEIR fences finish.
    runtime_ui_layout_.invalidate(); world_ui_layout_.invalidate();
    runtime_ui_text_cache_.clear(); world_ui_text_cache_.clear(); world_ui_failures_.clear();
    visibility_system_.invalidate_depth_history(); scene_hiz_.invalidate(); game_hiz_.invalidate();
}
#endif

void VulkanRenderer::process_asset_load_jobs() {
    if (shutting_down_) return;
    auto iterator = pending_asset_loads_.begin();
    while (iterator != pending_asset_loads_.end()) {
        PendingAssetLoad& pending = **iterator;
        const auto record_terminal_task =
            [this, &pending](sentwin::editor::EditorTaskState state,
                             std::string error = {}) {
                terminal_editor_task_events_.push_back({
                    "runtime:artifact:" + pending.model_ref.uuid,
                    sentwin::editor::EditorTaskType::ArtifactLoad,
                    pending.model_ref.uuid, pending.instance_name,
                    state, state == sentwin::editor::EditorTaskState::Completed
                        ? 1.0f : 0.0f,
                    std::chrono::duration<double>(
                        std::chrono::steady_clock::now() - pending.queued_at)
                        .count(),
                    std::move(error), false});
            };
        if (pending.deferred_request) {
            const auto target = model_load_target(scene_, pending.game_object_id, pending.embedded);
            const auto current = model_async_request_identity(project_context_.project_uuid, scene_,
                pending.game_object_id, target.uuid, target.generation, pending.embedded);
            if (project_closing_ || pending.project_uuid != project_context_.project_uuid ||
                pending.scene_generation != scene_.lifetime_generation() ||
                pending.registry_generation != scene_.asset_manager().artifact_registry_generation() ||
                target.uuid != pending.model_ref.uuid ||
                !sentwin::assets::validate_async_request_identity(pending.request_identity, current).success()) {
                sentwin::core::CommitStep cleanup(sentwin::core::CommitLane::Model,sentwin::core::CommitReason::Cleanup,0,true);
                record_terminal_task(sentwin::editor::EditorTaskState::Cancelled, "Queued load identity expired");
                iterator = pending_asset_loads_.erase(iterator);
                continue;
            }
            const size_t active = std::count_if(pending_asset_loads_.begin(), pending_asset_loads_.end(),
                [](const auto& entry) { return !entry->deferred_request.has_value(); });
            if (active + pending_model_uploads_.size() >= 2 ||
                gpu_upload_queue_->pending_upload_count() >= 2048 ||
                gpu_upload_queue_->retained_payload_bytes() >= 128ull * 1024 * 1024) { ++iterator; continue; }
            std::string error;
            pending.deferred_request->queued_at = pending.queued_at;
            pending.deferred_request->request_identity = pending.request_identity;
            sentwin::core::ResourceAdmissionError admission_error;
            if (!pending.job->start_model_when_admitted(scene_.asset_manager().cpu_asset_cache(),
                    *pending.deferred_request, &admission_error, &error)) {
                if(admission_error==sentwin::core::ResourceAdmissionError::QueueCapacity){++iterator;continue;}
                if (pending.embedded) failed_embedded_model_requests_.insert(pending.runtime_generation);
                record_terminal_task(sentwin::editor::EditorTaskState::Failed, error);
                iterator = pending_asset_loads_.erase(iterator);
                continue;
            }
            pending.deferred_request.reset();
        }
        const auto ticket = pending.job
            ? pending.job->ticket() : nullptr;
        if (ticket && ticket->state() ==
                sentwin::assets::AssetLoadState::Cancelled) {
            // Do not destroy a job while its worker is still running because
            // AssetLoadJob's destructor joins the future. Wait until the
            // worker observes cancellation, then discard it without creating
            // a Missing Model placeholder for an intentionally deleted
            // instance.
            if (!pending.job->result_ready()) {
                ++iterator;
                continue;
            }
            sentwin::core::CommitStep cleanup(sentwin::core::CommitLane::Model,sentwin::core::CommitReason::Cleanup,0,true);
            (void)pending.job->take_result();
            record_terminal_task(
                sentwin::editor::EditorTaskState::Cancelled,
                "Asset load cancelled");
            iterator = pending_asset_loads_.erase(iterator);
            continue;
        }
        if (runtime_detached_model_uuids_.contains(pending.model_ref.uuid)) {
            if (pending.job) pending.job->cancel();
            SENTWIN_WARN(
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
        const auto target = model_load_target(scene_, pending.game_object_id, pending.embedded);
        const auto current_identity = model_async_request_identity(
            project_context_.project_uuid, scene_, pending.game_object_id,
            target.uuid, target.generation, pending.embedded);
        const auto identity_validation =
            sentwin::assets::validate_async_request_identity(
                pending.request_identity, current_identity);
        if (!identity_validation.success()) {
            pending.job->cancel();
            SENTWIN_TRACE(
                "Model AssetLoadJob result rejected: {}",
                identity_validation.diagnostic);
        }
        if (pending.project_uuid != project_context_.project_uuid ||
            pending.scene_generation != scene_.lifetime_generation() ||
            target.uuid != pending.model_ref.uuid) {
            pending.job->cancel();
        }
        if (pending.runtime_generation != 0 &&
            pending.runtime_generation != target.generation) {
            pending.job->cancel();
        }
        if (!pending.job || !pending.job->result_ready()) {
            ++iterator;
            continue;
        }
        // Expired/failed results must still drain when normal publication is
        // exhausted. Valid futures stay ReadyToCommit with their original lease.
        if(ticket&&ticket->state()==sentwin::assets::AssetLoadState::Cancelled){
            sentwin::core::CommitStep cleanup(sentwin::core::CommitLane::Model,sentwin::core::CommitReason::Cleanup,0,true);
            (void)pending.job->take_result();record_terminal_task(sentwin::editor::EditorTaskState::Cancelled,"Commit identity expired");
            iterator=pending_asset_loads_.erase(iterator);continue;
        }
        const bool discard=ticket && ticket->state()!=sentwin::assets::AssetLoadState::ReadyToCommit;
        sentwin::core::CommitStep handoff(sentwin::core::CommitLane::Model,
            discard?sentwin::core::CommitReason::Cleanup:sentwin::core::CommitReason::ModelHandoff,
            ticket?ticket->retained_payload_bytes():0,discard);
        if(!handoff){++iterator;continue;}
        auto result = pending.job->take_result();
        bool accepted = result.has_value() && result->model &&
            identity_validation.success() && target.uuid == pending.model_ref.uuid;
        std::string rejection;
        if (!identity_validation.success()) {
            rejection = identity_validation.diagnostic;
        } else if (target.uuid != pending.model_ref.uuid) {
            rejection = "AsyncResultExpired: Model binding was removed";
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
            sentwin::assets::CpuAssetCacheKey current_key;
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
                    sentwin::assets::AssetType::Model,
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
            fd::TaskCommit task_commit(ticket->diagnostics);
            for (const auto& warning : result->warnings) SENTWIN_WARN("Model load: {}", warning);
            const auto commit_started = std::chrono::steady_clock::now();
            const double publication_wait = std::chrono::duration<double, std::milli>(commit_started - result->ready_at).count();
            if (commit_artifact_model(
                    pending.model_ref,
                    pending.transform,
                    pending.instance_name,
                    pending.active,
                    pending.game_object_id,
                    pending.parent_id,
                    pending.transform_is_local,
                    pending.runtime_generation,
                    std::make_shared<const sentwin::assets::ModelAssetLoadResult>(std::move(*result)),
                    pending.queued_at, pending.embedded)) {
                pending.job->mark_completed();
                record_terminal_task(
                    sentwin::editor::EditorTaskState::Completed);
            } else {
                if (pending.embedded) failed_embedded_model_requests_.insert(pending.runtime_generation);
                pending.job->mark_failed();
                record_terminal_task(
                    sentwin::editor::EditorTaskState::Failed,
                    "Model Artifact commit failed");
            }
            SENTWIN_TRACE("MODEL_LOAD_TIMING UUID={} QueueMs={} CpuLoadInclusiveMs={} FileReadMs={} DeserializeMs={} MetadataParseMs={} DependencyDecodeVerifyMs={} ReadyToCommitWaitMs={} MainCommitMs={}",
                pending.model_ref.uuid, result->queue_wait_milliseconds, result->statistics.cpu_load_total_milliseconds,
                result->statistics.file_read_milliseconds, result->statistics.deserialize_milliseconds(), result->statistics.metadata_parse_milliseconds,
                result->statistics.dependency_decode_verify_milliseconds, publication_wait,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - commit_started).count());
        } else {
            pending.job->mark_failed();
            record_terminal_task(
                sentwin::editor::EditorTaskState::Failed, rejection);
            SENTWIN_WARN(
                "Model Artifact background result rejected: uuid='{}' "
                "object='{}' reason='{}'",
                pending.model_ref.uuid,
                pending.instance_name,
                rejection);
            if (pending.embedded) {
                if (identity_validation.success())
                    failed_embedded_model_requests_.insert(pending.runtime_generation);
                iterator = pending_asset_loads_.erase(iterator);
                continue;
            }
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

bool VulkanRenderer::prepare_model_mesh(PendingModelUpload& pending) {
    const auto& result = *pending.loaded_result;
    const auto& mesh_ref = result.model->mesh_refs.at(pending.next_mesh);
    const auto found = result.mesh_lookup.find(mesh_ref.uuid);
    if (found == result.mesh_lookup.end() || found->second >= result.meshes.size()) {
        pending.error = "Missing Mesh in immutable publication plan: " + mesh_ref.uuid;
        return false;
    }
    const auto& cpu_mesh = result.meshes[found->second];
    const auto key = result.mesh_keys.find(mesh_ref.uuid);
    if (!cpu_mesh || key == result.mesh_keys.end()) {
        pending.error = "Missing Mesh identity in publication plan: " + mesh_ref.uuid;
        return false;
    }
    const sentwin::rhi::vulkan::GpuMeshCacheKey gpu_key{
        mesh_ref.uuid, std::to_string(key->second.artifact_format_version) + ":" + key->second.content_hash +
            (cpu_mesh->skin_enabled ? ":skin" : ""),
        sentwin::rhi::vulkan::kGpuMeshLayoutVersion};
    // Preserve existing paged allocation, upload ownership and cache factory.
    // A single Mesh conversion is non-preemptible; its actual time is accounted
    // by the frame budget and explicitly reported when it exceeds that budget.
    const auto& streams = cpu_mesh->geometry.vertices;
    // Preserve the existing GPU-cache residency estimate/budget semantics.
    const uint64_t estimate = streams.positions.size() * sizeof(glm::vec3) + streams.normals.size() * sizeof(glm::vec3) +
        streams.tangents.size() * sizeof(glm::vec4) + streams.texcoord0.size() * sizeof(glm::vec2) +
        streams.texcoord1.size() * sizeof(glm::vec2) + streams.colors0.size() * sizeof(glm::vec4) +
        streams.bone_indices.size() * sizeof(glm::uvec4) + streams.bone_weights.size() * sizeof(glm::vec4) +
        cpu_mesh->geometry.indices.size() * sizeof(uint32_t);
    bool cache_hit = false;
    auto uploaded = gpu_mesh_cache_.acquire(gpu_key, estimate, gpu_cache_epoch_, [&] {
        auto created = std::make_shared<sentwin::rhi::vulkan::GpuMesh>();
        if (!created->enqueue_upload(context_->physical_device(), context_->device(),
                *gpu_upload_queue_, gpu_buffer_page_pool_, *cpu_mesh, &pending.error))
            return std::shared_ptr<sentwin::rhi::vulkan::GpuMesh>{};
        return created;
    }, &cache_hit);
    if (!uploaded) return false;
    if (!cache_hit) pending.upload_bytes += uploaded->complete_gpu_payload_bytes();
    pending.create_info.meshes.emplace(mesh_ref.uuid,ModelInstanceMeshBinding{
        mesh_ref,uploaded->metadata(),gpu_key.artifact_version,cpu_mesh->skin_enabled ? cpu_mesh : nullptr});
    pending.gpu_meshes.emplace(mesh_ref.uuid, std::move(uploaded));
    ++pending.next_mesh;
    return true;
}

void VulkanRenderer::process_model_uploads() {
    profiler_model_preparation_ms_=0;
    if (shutting_down_ || !gpu_upload_queue_) return;
    if (scene_.runtime_requests_allowed()) update_chunk_streaming();
    if (chunk_upload_scheduler_)
        chunk_upload_scheduler_->process_frame();
    else
        gpu_upload_queue_->process_frame();

    const auto preparation_started = std::chrono::steady_clock::now();
    const auto preparation_elapsed = [&] { return std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - preparation_started).count(); };
    // The measured 4 ms admission window caused thousands of tiny slices and
    // excessive cross-frame bookkeeping. Use a measured loading-time slice,
    // still bounded by operation count and bytes (not a frame-time promise).
    sentwin::core::FrameWorkBudget preparation_budget{128, 16ull * 1024 * 1024, 16.0};
    profiler_model_preparation_budget_ms_=preparation_budget.time_limit_ms;
    // Admission watermark, not an infinite upload producer. A single larger
    // Mesh may exceed it, but must drain before the next Mesh is admitted.
    uint64_t retained_upload_bytes = gpu_upload_queue_->retained_payload_bytes();
    bool instance_finalized = false;
    // Only two active plans, but neither may monopolize the first atomic Mesh
    // slot forever when each Mesh exceeds the soft byte/time slice.
    if(pending_model_uploads_.size()>1)std::rotate(pending_model_uploads_.begin(),pending_model_uploads_.begin()+1,pending_model_uploads_.end());
    auto pending = pending_model_uploads_.begin();
    while (pending != pending_model_uploads_.end()) {
        PendingModelUpload& model_upload = **pending;
        const auto target = model_load_target(
            scene_, model_upload.create_info.game_object_id, model_upload.embedded);
        const auto current_identity = model_async_request_identity(
            project_context_.project_uuid, scene_,
            model_upload.create_info.game_object_id,
            target.uuid, target.generation, model_upload.embedded);
        const auto identity_validation =
            sentwin::assets::validate_async_request_identity(
                model_upload.request_identity, current_identity);
        bool expired_request=model_upload.cancelled && model_upload.error=="RuntimeDetached";
        if (model_upload.project_uuid != project_context_.project_uuid ||
            model_upload.scene_generation != scene_.lifetime_generation() ||
            model_upload.registry_generation !=
                scene_.asset_manager().artifact_registry_generation() ||
            !identity_validation.success() || target.uuid != model_upload.model_ref.uuid) {
            expired_request=true;
            model_upload.cancelled = true;
            model_upload.error = identity_validation.success()
                ? "RuntimeDetached" : identity_validation.diagnostic;
        }
        if (runtime_detached_model_uuids_.contains(
                model_upload.model_ref.uuid)) {
            expired_request=true;
            model_upload.cancelled = true;
            model_upload.error = "RuntimeDetached";
        }
        if (model_upload.runtime_generation != 0 &&
            model_upload.runtime_generation != target.generation) {
            expired_request=true;
            model_upload.cancelled = true;
            model_upload.error = "RuntimeDetached";
        }
        if (!model_upload.cancelled && !model_upload.preparation_complete) {
            const size_t before = model_upload.next_mesh;
            const double slice_start = preparation_elapsed();
            while (model_upload.next_mesh < model_upload.mesh_count &&
                retained_upload_bytes < 128ull * 1024 * 1024 &&
                gpu_upload_queue_->pending_upload_count() < 2048) {
                const auto& result = *model_upload.loaded_result;
                const auto& ref = result.model->mesh_refs[model_upload.next_mesh];
                const auto found = result.mesh_lookup.find(ref.uuid);
                const auto mesh = found != result.mesh_lookup.end() ? result.meshes.at(found->second) : nullptr;
                const uint64_t estimate = mesh ? mesh->geometry.vertices.positions.size() * sizeof(Vertex) +
                    (mesh->geometry.indices.size() + mesh->lod_indices.size()) * sizeof(uint32_t) : 0;
                if (!preparation_budget.can_start(estimate, preparation_elapsed())) break;
                sentwin::core::CommitStep mesh_step(sentwin::core::CommitLane::Model,sentwin::core::CommitReason::MeshPreparation,estimate);
                if(!mesh_step)break;
                const uint64_t previous_bytes = model_upload.upload_bytes;
                if (!prepare_model_mesh(model_upload)) { model_upload.cancelled = true; break; }
                const uint64_t added = model_upload.upload_bytes - previous_bytes;
                retained_upload_bytes += added;
                preparation_budget.finish(added, preparation_elapsed());
            }
            if (model_upload.next_mesh != before) {
                // Pending references describe the complete immutable load
                // plan, including Meshes waiting for their preparation slice.
                // Their logical membership does not change here.
                ++model_upload.preparation_frames;
                const double slice_ms = preparation_elapsed() - slice_start;
                model_upload.preparation_ms += slice_ms;
                if (preparation_budget.overrun) ++model_upload.preparation_overruns;
                SENTWIN_TRACE("MODEL_COMMIT_SLICE UUID={} Meshes={} Prepared={}/{} Ms={} Bytes={} Overrun={} RetainedUploadBytes={}",
                    model_upload.model_ref.uuid, model_upload.next_mesh - before, model_upload.next_mesh,
                    model_upload.mesh_count, slice_ms, preparation_budget.bytes, preparation_budget.overrun, retained_upload_bytes);
            }
            model_upload.preparation_complete = model_upload.next_mesh == model_upload.mesh_count;
        }
        if (!model_upload.cancelled && model_upload.preparation_complete && model_upload.loaded_result) {
            sentwin::core::CommitStep release(sentwin::core::CommitLane::Model,sentwin::core::CommitReason::ResultRelease);
            if(!release){++pending;continue;}
            const auto release_started = std::chrono::steady_clock::now();
            model_upload.loaded_result.reset();
            preparation_budget.finish(0, preparation_elapsed());
            SENTWIN_TRACE("MODEL_COMMIT_RELEASE UUID={} Ms={} Overrun={}", model_upload.model_ref.uuid,
                std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-release_started).count(),
                preparation_budget.overrun);
        }
        if (!model_upload.cancelled && !model_upload.preparation_complete) { ++pending; continue; }
        bool complete = true;
        bool failed = model_upload.cancelled;
        std::string failure = model_upload.error;
        // Cancelled/rejected plans have no right to request residency. Waiting
        // for upload_complete() here can wait forever on cold cached Chunks.
        // Existing ticket-owned GpuMeshUploadActivity parent leases retain GPU
        // upload destinations until real completion; discarding this CPU plan
        // neither marks tickets complete nor destroys in-flight resources.
        if(!model_upload.cancelled)for (const auto& [uuid, mesh] :
             model_upload.gpu_meshes) {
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
        if (!complete && !failed) {
            ++pending;
            continue;
        }
        if (failed) {
            sentwin::core::CommitStep cleanup(sentwin::core::CommitLane::Model,sentwin::core::CommitReason::Cleanup,0,true);
            terminal_editor_task_events_.push_back({
                "runtime:prepare:" + model_upload.model_ref.uuid,
                sentwin::editor::EditorTaskType::GpuUpload, model_upload.model_ref.uuid,
                model_upload.display_name,
                expired_request ? sentwin::editor::EditorTaskState::Cancelled
                    : sentwin::editor::EditorTaskState::Failed,
                0.0f, std::chrono::duration<double>(std::chrono::steady_clock::now()-model_upload.queued_at).count(),
                failure, false});
            if (expired_request) {
                SENTWIN_TRACE("Model upload publication plan cancelled: '{}' reason='{}'; existing ticket leases retain upload destinations",
                    model_upload.source_label,failure);
            } else {
                SENTWIN_ERROR(
                    "Model asynchronous GPU upload failed: '{}': {}",
                    model_upload.source_label,
                    failure);
            }
            model_runtime_resource_references_.remove_owner(
                ModelRuntimeReferenceClass::PendingUpload,
                "pending:" + std::to_string(
                    (*pending)->reference_version));
            if (model_upload.embedded && !expired_request)
                failed_embedded_model_requests_.insert(model_upload.runtime_generation);
            pending = pending_model_uploads_.erase(pending);
            continue;
        }
        while (model_upload.next_texture < model_upload.create_info.textures.size() &&
            retained_upload_bytes < 128ull * 1024 * 1024 && gpu_upload_queue_->pending_upload_count() < 2048) {
            const auto& texture = model_upload.create_info.textures[model_upload.next_texture];
            const uint64_t bytes = texture ? texture->data.size() : 0;
            if (!preparation_budget.can_start(bytes, preparation_elapsed())) break;
            sentwin::core::CommitStep texture_step(sentwin::core::CommitLane::Model,sentwin::core::CommitReason::ModelTexture,bytes);
            if(!texture_step)break;
            texture_system_.register_texture(texture);
            ++model_upload.next_texture;
            retained_upload_bytes += bytes;
            preparation_budget.finish(bytes, preparation_elapsed());
        }
        if (model_upload.next_texture < model_upload.create_info.textures.size()) { ++pending; continue; }
        // Instance construction is currently atomic in Scene. Admit at most
        // one per frame, and report the real non-preemptible overshoot below.
        if (instance_finalized || !preparation_budget.can_start(0, preparation_elapsed())) { ++pending; continue; }
        sentwin::core::CommitStep publish(sentwin::core::CommitLane::Model,sentwin::core::CommitReason::ModelPublish);
        if(!publish){++pending;continue;}

        std::string create_error;
        const auto instance_build_started =
            std::chrono::steady_clock::now();
        ModelInstance* instance = model_upload.embedded
            ? scene_.publish_embedded_model(std::move(model_upload.create_info),
                model_upload.model_generation, std::move(model_upload.embedded_slots), &create_error)
            : scene_.create_model_instance(std::move(model_upload.create_info), &create_error);
        model_upload.cpu_statistics.model_instance_build_milliseconds +=
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() -
                instance_build_started).count();
        preparation_budget.finish(0, preparation_elapsed());
        SENTWIN_TRACE("MODEL_COMMIT_FINALIZE UUID={} InstanceMs={} PreparationMs={} PreparationFrames={} Overruns={} FrameOverrun={}",
            model_upload.model_ref.uuid, model_upload.cpu_statistics.model_instance_build_milliseconds,
            model_upload.preparation_ms, model_upload.preparation_frames, model_upload.preparation_overruns,
            preparation_budget.overrun);
        instance_finalized = true;
        if (!instance) {
            if (model_upload.embedded) failed_embedded_model_requests_.insert(model_upload.runtime_generation);
            SENTWIN_ERROR(
                "Cannot create Model Instance for '{}': {}",
                model_upload.source_label,
                create_error);
            pending = pending_model_uploads_.erase(pending);
            continue;
        }
        // GPU completion feedback stays in the renderer; Scene construction is CPU-only.
        for(const auto& [uuid,mesh]:model_upload.gpu_meshes)if(mesh) {
            for(std::size_t chunk=0;chunk<mesh->chunks().size();++chunk) {
                if(!mesh->chunk_resident(chunk))continue;
                std::uint32_t lod=0;
                if(instance->initial_coverage_mode()==InitialCoverageMode::VisibleLowLodOutline)
                    for(const auto& level:mesh->chunks()[chunk].lods)lod=std::max(lod,level.level);
                instance->mark_initial_chunk_resident(uuid,static_cast<std::uint32_t>(chunk),lod);
            }
        }
        if (model_upload.embedded) {
            SENTWIN_INFO("Model Prefab resources published: uuid='{}' meshes={} uploadedBytes={}",
                model_upload.model_ref.uuid, model_upload.gpu_meshes.size(), model_upload.upload_bytes);
            pending = pending_model_uploads_.erase(pending);
            continue;
        }
        if (!model_upload.display_name.empty()) {
            instance->set_name(model_upload.display_name);
            scene_.sync_game_object_from_model_instance(*instance);
        }
        if (model_upload.restore) {
            SENTWIN_INFO(
                "Model Instance restored from Artifact: '{}' uuid='{}'",
                instance->name(),
                model_upload.model_ref.uuid);
        } else {
            SENTWIN_INFO(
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
        SENTWIN_INFO(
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
        if (const auto* owner = scene_.game_object_for_model(instance)) first_frame.owner = owner->id();
        first_frame.binding_version = instance->resource_binding_version();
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
    if (preparation_budget.items > 0) {
        profiler_model_preparation_ms_=preparation_elapsed();
        if(preparation_budget.overrun){++profiler_model_preparation_overruns_;fd::count(fd::Counter::ModelPreparationOverrun);}
        SENTWIN_TRACE("MODEL_COMMIT_FRAME Ms={} Items={} Bytes={} Overrun={} UploadRequests={} RetainedUploadBytes={}",
            profiler_model_preparation_ms_, preparation_budget.items, preparation_budget.bytes, preparation_budget.overrun,
            gpu_upload_queue_->pending_upload_count(), gpu_upload_queue_->retained_payload_bytes());
    }
    uint64_t awaiting=0,awaiting_bytes=0,backpressured=0;double oldest=0;
    const auto commit_now=std::chrono::steady_clock::now();
    for(const auto& load:pending_asset_loads_) {
        if(load->deferred_request){++backpressured;continue;}
        const auto ticket=load->job->ticket();
        if(ticket&&ticket->state()==sentwin::assets::AssetLoadState::ReadyToCommit){
            ++awaiting;awaiting_bytes+=ticket->retained_payload_bytes();
            const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(commit_now.time_since_epoch()).count();
            if(ticket->ready_nanoseconds()&&uint64_t(ns)>=ticket->ready_nanoseconds())oldest=std::max(oldest,double(uint64_t(ns)-ticket->ready_nanoseconds())/1e6);
        }
    }
    for(const auto& plan:pending_model_uploads_){++awaiting;awaiting_bytes+=plan->retained_cpu_payload_bytes;
        oldest=std::max(oldest,std::chrono::duration<double,std::milli>(commit_now-plan->cpu_ready_at).count());}
    resource_commit_budget_.observe(sentwin::core::CommitLane::Model,awaiting,awaiting_bytes,oldest,backpressured);
    if(!awaiting)resource_commit_budget_.idle(sentwin::core::CommitLane::Model);
    update_model_initial_coverage();
    uint32_t detail_upgrade_budget =
        scene_.runtime_requests_allowed() ? 2u : 0u;
    std::unordered_set<sentwin::rhi::vulkan::GpuMesh*> upgraded_meshes;
    const SceneRenderData& render_data = render_scene_data();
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
                    SENTWIN_WARN(
                        "Full LOD background upgrade deferred: mesh='{}' "
                        "reason='{}'",
                        binding.mesh_ref.uuid, upgrade_error);
                }
        }
    }
}

void VulkanRenderer::ensure_primitive_gpu_resources() {
    if (!scene_.runtime_requests_allowed()) return;
    const SceneRenderData& render_data = render_scene_data();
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
    const SceneRenderData& render_data = render_scene_data();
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
                        sentwin::rhi::vulkan::GpuMeshChunk::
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
            SENTWIN_INFO(
                "Model InitialCoverage ready: object='{}' progress=100%",
                instance->name());
        } else if (instance->initial_load_state() ==
                       ModelInitialLoadState::Failed) {
            SENTWIN_ERROR(
                "Model InitialCoverage failed: object='{}'",
                instance->name());
        } else if (instance->initial_load_progress() >
                   progress_before) {
            SENTWIN_TRACE(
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

#ifndef SENTWIN_STANDALONE_RENDERER
void VulkanRenderer::publish_editor_background_tasks(float delta_time) {
    using namespace sentwin::editor;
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
    const auto& registry = scene_.asset_manager().registry_maintenance_status();
    if(registry.checking || registry.saving) {
        const std::string id="runtime:registry-verification";
        tasks.push_back({id, EditorTaskType::RegistryRefresh, {},
            registry.saving ? "Saving verified Registry" : "Checking Registry: "+std::to_string(registry.checked)+" entries, "+std::to_string(registry.parsed)+" parsed",
            EditorTaskState::Running,0.f,elapsed(id),registry.error,false});
        tasks.back().progress_known=false;
    }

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
        if (pending->deferred_request) {
            const std::string id = "runtime:artifact:" + pending->model_ref.uuid;
            tasks.push_back({id, EditorTaskType::ArtifactLoad, pending->model_ref.uuid,
                pending->instance_name, EditorTaskState::Queued, 0.0f, elapsed(id), {}, false});
            continue;
        }
        const std::shared_ptr<sentwin::assets::AssetLoadTicket> ticket =
            pending->job->ticket();
        if (!ticket) continue;
        const std::string id = "runtime:artifact:" + ticket->asset_uuid();
        const sentwin::assets::AssetLoadState state = ticket->state();
        EditorTaskState view_state = EditorTaskState::Running;
        if (state == sentwin::assets::AssetLoadState::Queued)
            view_state = EditorTaskState::Queued;
        else if (state == sentwin::assets::AssetLoadState::ReadyToCommit)
            view_state = EditorTaskState::Waiting;
        else if (state == sentwin::assets::AssetLoadState::Failed)
            view_state = EditorTaskState::Failed;
        else if (state == sentwin::assets::AssetLoadState::Cancelled)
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
    for (const auto& pending : pending_model_uploads_) {
        if (!pending || pending->cancelled) continue;
        const size_t total = pending->mesh_count + pending->create_info.textures.size();
        const size_t done = pending->next_mesh + pending->next_texture;
        if (done < total) {
            const std::string id = "runtime:prepare:" + pending->model_ref.uuid;
            tasks.push_back({id, EditorTaskType::GpuUpload, pending->model_ref.uuid,
                "Preparing " + pending->display_name + " (" + std::to_string(done) + "/" + std::to_string(total) + ")",
                EditorTaskState::Running, static_cast<float>(done) / std::max<size_t>(total, 1),
                elapsed(id), {}, false});
        }
    }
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
    sentwin::editor::EditorStatusMetrics metrics;
    if (delta_time > 0.0f && delta_time < 1.0f) {
        metrics.fps = 1.0 / static_cast<double>(delta_time);
        metrics.frame_time_ms = static_cast<double>(delta_time) * 1000.0;
    }
    metrics.draw_calls = previous_frame_draw_calls_;
    metrics.cpu_resident_bytes = cpu.resident_bytes;
    metrics.gpu_resident_bytes = gpu.recorded_allocation_bytes +
        texture.residency.resident_bytes;
    metrics.resident_chunks = chunk.resident;
    metrics.requested_chunks = chunk.resident + chunk_loading;
    imgui_layer_.set_status_metrics(metrics);
    // Host publication before ImGui NewFrame/draw. Existing observations above
    // are reused; only explicit visible/low-frequency refresh reads Preview stats.
    const auto observe=[&] {
        fd::ResourceSample sample;sample.observed_ns=fd::monotonic_nanoseconds();sample.host_frame=fd::state.active?fd::state.frame_id:0;
        sample.project=fd::diagnostic_identity(project_context_.project_uuid.c_str());sample.operation=registry_project_lifecycle_?registry_project_lifecycle_->operation_token():0;
        using K=fd::ResourceKind;using M=fd::ResourceMetric;
        auto& c=sample.add(K::CpuAssetCache);c[M::ResidentBytes]=cpu.mesh_resident_bytes;c[M::CacheLimit]=cpu.budget_bytes;
        auto& g=sample.add(K::GpuMeshCache);g[M::ResidentBytes]=gpu.active_estimated_bytes;g[M::RetiringBytes]=gpu.retired_estimated_bytes;g[M::CacheLimit]=gpu.budget_bytes;
        auto& t=sample.add(K::TextureCache);t[M::ResidentBytes]=texture.residency.resident_bytes;t[M::RetiringBytes]=texture.cleanup_bytes;
        t[M::CacheLimit]=texture.residency.budget_bytes;t[M::Failed]=texture.residency.failed_count;t[M::Cancelled]=texture.residency.cancelled_load_results;
        if(auto* previews=imgui_layer_.asset_preview_session().service()){
            const auto stats=previews->stats();const auto& config=previews->configuration();
            auto& p=sample.add(K::PreviewCpu);p[M::Workers]=config.worker_count;p[M::QueueLimit]=config.maximum_queued_tasks;
            p[M::Queued]=stats.queued;p[M::Running]=stats.preparing;p[M::ReadyForGpu]=stats.ready_for_gpu;
            p[M::AwaitingCommit]=stats.cpu_completion_count;p[M::Backpressured]=stats.commit_backpressured;
            p[M::PreparationBytes]=stats.preparation_reserved_bytes;p[M::QueuedBytes]=stats.queued_bytes;
            p[M::AwaitingBytes]=stats.cpu_completion_bytes;p[M::ResidentBytes]=stats.preview_cpu_bytes;
            p[M::PreparationLimit]=config.maximum_preparation_bytes;p[M::QueueByteLimit]=config.maximum_queued_request_bytes;p[M::CacheLimit]=config.maximum_cpu_pixel_bytes;
            p[M::SinglePreparationLimit]=config.maximum_preparation_bytes_per_request;p[M::GeometryLimit]=config.maximum_model_geometry_bytes;
            p[M::Cancelled]=stats.cancelled_requests;p[M::Failed]=stats.failed;p[M::Stale]=stats.stale_results;
            sample.task_limits[size_t(fd::TaskType::PreviewCpu)]={config.worker_count,config.maximum_queued_tasks};
            auto& image=sample.add(K::PreviewGpu);image[M::Running]=stats.gpu_work_items;image[M::UploadBytes]=stats.gpu_in_flight_bytes;
            image[M::ResidentBytes]=stats.preview_gpu_bytes;image[M::CacheLimit]=config.maximum_gpu_image_bytes;image[M::UploadFrameLimit]=config.maximum_upload_bytes_per_frame;
        }
        if(gpu_upload_queue_){const auto upload=gpu_upload_queue_->statistics();auto& u=sample.add(K::UploadQueue);
            u[M::Queued]=gpu_upload_queue_->pending_upload_count();u[M::UploadFrameLimit]=gpu_upload_queue_->frame_budget();
            u[M::Overruns]=upload.cpu_budget_overruns;u[M::Cancelled]=upload.image_upload_cancel_count;u.cpu_ms=upload.frame_cpu_milliseconds;
            // retained_payload_bytes includes queued AND in-flight shared owners;
            // do not mislabel it as a disjoint queue/in-flight byte total.
        }
        auto& prep=sample.add(K::ModelPreparation);prep.cpu_ms=profiler_model_preparation_ms_;prep.cpu_budget_ms=profiler_model_preparation_budget_ms_;
        prep[M::Overruns]=profiler_model_preparation_overruns_;
        const auto admission=sentwin::core::resource_work_admission();
        fd::observe_resource_admission(sample,admission->statistics(),admission->limits());
        fd::observe_resource_commits(sample,resource_commit_budget_.previous());
        return sample;
    };
    imgui_layer_.tick_profiler(project_context_.logs_root,[&observe]{return observe();});
}

#endif
void VulkanRenderer::finish_performance_baselines(float delta_time) {
    const auto now = std::chrono::steady_clock::now();
    const SceneRenderData& render_data = render_scene_data();
#ifndef SENTWIN_STANDALONE_RENDERER
    if (performance_baseline_enabled_ && frame_draw_calls_ > 0 && !render_data.models.empty() &&
        std::ranges::all_of(render_data.models, [](const auto& model) { return model.runtime_ready(); })) {
        const bool first = !performance_first_model_presented_;
        const bool steady = !performance_steady_model_recorded_ && performance_ready_seconds_ >= 5.0;
        if (first || steady) {
            const auto meshes = gpu_mesh_cache_.statistics();
            const auto textures = texture_system_.statistics();
            const auto cpu = scene_.asset_manager().cpu_asset_cache_statistics();
            const nlohmann::json observation{
                {"event", first ? "FirstCompleteModelPresentation" : "SteadyModelPresentation"},
                {"pass", performance_pass_}, {"frame", fd::state.frame_id},
                {"fromSceneLoadMs", std::chrono::duration<double, std::milli>(now - performance_scene_load_started_).count()},
                {"objects", scene_.game_objects().size()}, {"modelProxies", render_data.models.size()},
                {"drawCalls", frame_draw_calls_}, {"indexedDrawInstances", model_draw_pass_.submitted_indexed_instances()},
                {"meshUploads", meshes.upload_count}, {"meshResidentBytes", meshes.resident_bytes},
                {"textureResidentBytes", textures.residency.resident_bytes}, {"cpuArtifactBytes", cpu.resident_bytes}};
            SENTWIN_INFO("SENTWIN_PERF_JSON {}", observation.dump());
            performance_first_model_presented_ = true;
            performance_steady_model_recorded_ |= steady;
        }
    }
#endif
    std::erase_if(pending_first_frames_, [&](const auto& pending) {
        const auto* owner = scene_.game_object(pending.owner);
        const auto* model = owner ? owner->component<ModelComponent>() : nullptr;
        const auto* live = model ? model->runtime_instance() : nullptr;
        return !live || live != pending.instance || live->resource_binding_version() != pending.binding_version;
    });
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
            SENTWIN_INFO(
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
            SENTWIN_INFO(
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
            {"sceneViewWidth", scene_targets_.current().hdr.extent().width},
            {"sceneViewHeight", scene_targets_.current().hdr.extent().height},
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
        SENTWIN_INFO("SENTWIN_PERF_JSON {}", result.dump());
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
    proxy.runtime_instance->append_material_texture_references(resources);
    if (proxy.embedded_materials)
        for (const auto& [mesh, ranges] : *proxy.embedded_materials)
            for (const auto& [submesh, material] : ranges)
                append_model_material_texture_references(*material.surface, resources);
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
    if (pending.loaded_result) {
        for (const auto& mesh : pending.loaded_result->meshes) {
            if (!mesh || !mesh->handle.valid()) continue;
            resources.push_back({ModelRuntimeResourceType::Mesh, mesh->handle.uuid});
            for (size_t chunk = 0; chunk < mesh->chunks.size(); ++chunk)
                resources.push_back({ModelRuntimeResourceType::Chunk, mesh->handle.uuid, static_cast<uint32_t>(chunk)});
        }
    } else {
    for (const auto& [mesh_uuid, mesh] :
         pending.gpu_meshes) {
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
    const SceneRenderData& render_data = render_scene_data();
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
        const auto material_generation=model.runtime_instance->material_generation();
        if (cached.version != version || cached.material_generation!=material_generation ||
            cached.embedded_material_generation != model.embedded_material_generation) {
            cached.resources = ModelRuntimeResourceReferenceTracker::prepare(model_runtime_resources(model));
            cached.version = version;
            cached.material_generation=material_generation;
            cached.embedded_material_generation = model.embedded_material_generation;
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
        if (model.active && model.runtime_instance && model.runtime_instance->active() && model.runtime_instance->render_ready()) {
            submitted_versions.push_back(model.runtime_instance->resource_binding_version());
            submitted_versions.push_back(model.runtime_instance->material_generation());
            submitted_versions.push_back(model.embedded_material_generation);
        }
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
        std::set<std::string> current_owners;
        for (const auto& mesh : gpu_mesh_cache_.snapshot()) {
            if (!mesh) continue;
            const std::string uuid = mesh->source_handle().uuid.empty()
                ? "ptr:" + std::to_string(
                      reinterpret_cast<uintptr_t>(mesh.get()))
                : mesh->source_handle().uuid;
            const std::string owner = "warm-mesh:" + uuid;
            current_owners.insert(owner);
            const auto previous = warm_mesh_reference_versions_.find(owner);
            if (previous != warm_mesh_reference_versions_.end() && previous->second == mesh->resource_identity()) {
                fd::count(fd::Counter::ReferenceReuse);
                continue;
            }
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
            warm_mesh_reference_versions_[owner] = mesh->resource_identity();
            fd::count(fd::Counter::ReferenceRebuild);
        }
        warm_mesh_reference_owners_ = std::move(current_owners);
        std::erase_if(warm_mesh_reference_versions_, [&](const auto& entry) { return !warm_mesh_reference_owners_.contains(entry.first); });
        warm_mesh_reference_generation_ = warm_generation;
        SENTWIN_TRACE("Warm Mesh references rebuilt: Generation={} Owners={}",
            warm_generation, warm_mesh_reference_owners_.size());
    }
    const auto texture_generation = texture_system_.residency_generation();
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
        SENTWIN_TRACE("Model reference maintenance: Frame={} LiveModels={} WarmOwners={} WarmRebuilt={} CpuMs={}",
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
    const SceneRenderData& render_data = render_scene_data();
    const VkExtent2D scene_extent = scene_targets_.current().hdr.extent();
    const VkExtent2D game_extent = game_targets_.current().hdr.extent();

    const glm::vec3 scene_position = editor_camera_.position();
    glm::vec3 game_position{0.0f};

    sentwin::rhi::vulkan::VulkanVisibilityFrameInput input;
    input.scene = &render_data;
    input.frame = gpu_cache_epoch_;
    input.warm_cache_meshes =
        gpu_mesh_cache_.active_entries();
    // Work gauges only: never infer uploads from incomplete residency.
    fd::count(fd::Counter::ActualAssetJobs,pending_asset_loads_.size());
    fd::count(fd::Counter::ActualModelUploads,pending_model_uploads_.size());
    fd::count(fd::Counter::ActualQueueUploads,gpu_upload_queue_->pending_upload_count());
    fd::count(fd::Counter::PendingCleanupChunks,pending_chunk_cleanup_.size());
    fd::count(fd::Counter::LiveModelOwners,render_data.models.size());
    fd::count(fd::Counter::WarmMeshOwners,warm_mesh_reference_owners_.size());
    fd::count(fd::Counter::WarmTextureOwners,warm_texture_reference_owners_.size());
    input.runtime_detached_models =
        runtime_detached_model_uuids_.size();
#ifndef SENTWIN_STANDALONE_RENDERER
    input.selected_game_object = imgui_layer_.selected_game_object_id();
#endif

    input.scene_view.enabled =
#ifdef SENTWIN_STANDALONE_RENDERER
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
#ifndef SENTWIN_STANDALONE_RENDERER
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
        // Initial Mesh uploads are already directly queued and retained by
        // PendingModelUpload. Publish their Demand membership atomically once
        // preparation finishes, rather than rebuilding the full candidate set
        // for every preparation slice. No partial model is renderable yet.
        if (!pending->preparation_complete) continue;
        for (const auto& [mesh_uuid, mesh] :
             pending->gpu_meshes) {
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
    if (fd::state.active) fd::state.flags |= fd::Resize;
    SENTWIN_INFO("Recreating Vulkan swapchain and dependent renderer resources");

    check_vk(vkDeviceWaitIdle(context_->device()), "Failed to drain swapchain users before recreation");
    for(uint32_t slot=0;slot<kMaxFramesInFlight;++slot)collect_gpu_timestamps(slot);
    ++gpu_swapchain_generation_;
#ifdef SENTWIN_STANDALONE_RENDERER
    cleanup_player_present_resources();
#endif
    scene_resize_debounce_.reset();
    game_resize_debounce_.reset();

    free_command_buffers();
    runtime_ui_render_pass_.cleanup(); // vkDeviceWaitIdle above retired all uses.
    for (auto& pass : world_ui_render_passes_) pass.cleanup();
    world_ui_layout_.invalidate(); world_ui_text_cache_.clear();
    runtime_ui_layout_.invalidate();
    runtime_ui_text_cache_.clear();
    cleanup_graphics_pipeline();
    cleanup_render_finished_semaphores();
    cleanup_descriptor_pool();
    cleanup_uniform_buffers();
    model_draw_pass_.cleanup();
    swapchain_->recreate();
    const auto output_extent = swapchain_->extent();
    using sentwin::rhi::vulkan::RenderView;
    resize_view_targets(RenderView::Scene, output_extent, true);
    const bool game_replaced = resize_view_targets(RenderView::Game, output_extent, true);
    scene_hiz_.invalidate();
    game_hiz_.invalidate();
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
        context_->draw_indirect_count_uses_khr(),gpu_queue_family_);
    create_descriptor_pool();
    create_descriptor_sets();
    create_graphics_pipeline();
    {
        std::string ui_error;
        if (!runtime_ui_render_pass_.initialize(context_->physical_device(), context_->device(),
                game_targets_.current().display.load_render_pass(),
                editor_runtime_context_.shader_root, &ui_error,
                texture_system_.descriptor_set_layout()))
            SENTWIN_WARN("Runtime UI overlay unavailable after swapchain rebuild: {}", ui_error);
        initialize_world_ui_passes();
    }
    create_command_buffers();
    create_render_finished_semaphores();
#ifndef SENTWIN_STANDALONE_RENDERER
    imgui_layer_.on_swapchain_recreated();
    (void)game_replaced;
#endif
#ifdef SENTWIN_STANDALONE_RENDERER
    if (!game_replaced) create_player_present_resources(game_targets_.current().display_source());
#endif
    current_frame_ = 0;
    images_in_flight_.assign(swapchain_->framebuffers().size(), VK_NULL_HANDLE);
    SENTWIN_INFO("Vulkan swapchain and dependent renderer resources recreated");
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

    SENTWIN_INFO("Command pool created successfully");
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

    SENTWIN_INFO("Command buffers allocated successfully");
}

void VulkanRenderer::create_sync_objects() {
    const auto* legacy_gpu_log=std::getenv("SENTWIN_FRAME_DIAGNOSTICS");
    gpu_legacy_log_enabled_=legacy_gpu_log && std::string_view(legacy_gpu_log)=="1";
    gpu_queue_family_=context_->find_queue_families(context_->physical_device()).graphics_family.value_or(UINT32_MAX);
    const auto support=sentwin::rhi::vulkan::timestamp_support(context_->physical_device(),gpu_queue_family_);
    // Allocate once, not per capture/frame. Disabled capture records no queries.
    if(support.state==fd::GpuSampleState::Valid) {
        VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        info.queryType = VK_QUERY_TYPE_TIMESTAMP;
        info.queryCount = kMaxFramesInFlight * fd::gpu_query_stride;
        if (vkCreateQueryPool(context_->device(), &info, nullptr, &frame_timestamp_pool_) != VK_SUCCESS) {
            frame_timestamp_pool_ = VK_NULL_HANDLE;
            SENTWIN_WARN("Full-frame GPU timestamps unavailable on graphics queue");
        }
    }
    gpu_timestamps_.configure(context_->device(),frame_timestamp_pool_,kMaxFramesInFlight,support);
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

    SENTWIN_INFO("Sync objects created successfully");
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
    VkPhysicalDeviceProperties properties{};vkGetPhysicalDeviceProperties(context_->physical_device(),&properties);
    point_shadow_sampling_supported_=sentwin::rhi::vulkan::supports_point_shadow_sampling(properties.limits);
    std::vector<VkDescriptorSetLayoutBinding> bindings(point_shadow_sampling_supported_?21:14);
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
    bindings[3].binding = 3;
    bindings[3].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[3].descriptorCount = 1;
    bindings[3].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    const auto environment_bindings=sentwin::rhi::vulkan::environment_bindings();
    std::copy(environment_bindings.begin(),environment_bindings.end(),bindings.begin()+4);
    const auto spot_bindings=sentwin::rhi::vulkan::spot_shadow_bindings();
    std::copy(spot_bindings.begin(),spot_bindings.end(),bindings.begin()+9);
    if(point_shadow_sampling_supported_){const auto point=sentwin::rhi::vulkan::point_shadow_bindings();std::copy(point.begin(),point.end(),bindings.begin()+14);}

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

    SENTWIN_INFO("Descriptor set layout created successfully");
}

void VulkanRenderer::log_residency_statistics() {
    const auto cpu =
        scene_.asset_manager().cpu_asset_cache_statistics();
    const auto gpu = gpu_mesh_cache_.statistics();
    const auto staging = gpu_upload_queue_
        ? gpu_upload_queue_->staging_pool_statistics()
        : sentwin::rhi::vulkan::StagingBufferPoolStatistics{};
    const auto pages = gpu_buffer_page_pool_.statistics();
    const auto chunk_uploads = chunk_upload_scheduler_
        ? chunk_upload_scheduler_->statistics()
        : sentwin::rhi::vulkan::ChunkGpuUploadStatistics{};
    const auto texture_system=texture_system_.statistics();
    const auto& texture=texture_system.residency;
    SENTWIN_TRACE(
        "Memory Residency: frame={}, "
        "CpuMesh={}/{} bytes refs=N/A pending={} evictions={} reloads={}; "
        "GpuMeshEstimated={}/{} bytes pendingMeshes={} pendingTickets={} evictions={} reloads={}; "
        "Texture={}/{} bytes entries={} pending={} evictions={} "
        "mipEvictions={} reloads={} failed={}; "
        "Staging={}/{} bytes peak={} allocations={} reuse={} discard={}; "
        "BufferPages={} pages allocated={} used={} free={} "
        "largestFree={} fragmented={} allocations={} reuse={}; "
        "ChunkUploads={} bytes={} pageAllocations={} submits={} "
        "timeline={} waitMs={:.3f} failed={}; "
        "TextureUploads={} bytes={} cancelled={}",
        gpu_cache_epoch_,
        cpu.mesh_resident_bytes, cpu.budget_bytes,
        pending_model_uploads_.size() + pending_asset_loads_.size(),
        cpu.eviction_count, cpu.reload_count,
        gpu.resident_bytes, gpu.budget_bytes, gpu.pending_upload_count,
        gpu.pending_ticket_count, gpu.eviction_count, gpu.reload_count,
        texture.resident_bytes, texture.budget_bytes,
        texture.entry_count, texture.pending_count,
        texture.eviction_count, texture.mip_eviction_count,
        texture.reload_count, texture.failed_count,
        staging.current_bytes,
        sentwin::rhi::vulkan::kDefaultStagingPoolBudget,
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
    if(fd::state.active && std::chrono::steady_clock::now()>=next_resource_diagnostic_) {
        next_resource_diagnostic_=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        SENTWIN_TRACE("RESOURCE_CLEANUP_WORK InspectedChunksLastFrame={} PendingChunks={}",
            runtime_cleanup_statistics_.inspected_chunks_last_frame, pending_chunk_cleanup_.size());
        const auto d=gpu_mesh_cache_.diagnostic_snapshot();
        SENTWIN_TRACE("RESOURCE_BASELINE Frame={} ActiveMesh={} RetiredMesh={} RecordedAllocationBytes={} PoolUsedBytes={} ChunksUnloaded={} ChunksUploading={} ChunksResident={} ChunksFailed={} IncompleteTickets={} FailedTickets={} CancelledTickets={} AssetJobs={} ModelPlans={} QueueWaitingRequests={} CleanupChunks={} InstanceOwners={} PendingOwners={} InFlightOwners={} WarmMeshOwners={} WarmTextureOwners={}",
            gpu_cache_epoch_,gpu.active_entries,gpu.retired_entries,d.recorded_allocation_bytes,pages.used_bytes,
            d.unloaded_chunks,d.uploading_chunks,d.resident_chunks,d.failed_chunks,d.incomplete_tickets,d.failed_tickets,d.cancelled_tickets,
            pending_asset_loads_.size(),pending_model_uploads_.size(),gpu_upload_queue_?gpu_upload_queue_->pending_upload_count():0,
            pending_chunk_cleanup_.size(),instance_reference_collections_.size(),pending_reference_collections_.size(),
            model_runtime_resource_references_.owner_count(ModelRuntimeReferenceClass::RendererInFlight),
            warm_mesh_reference_owners_.size(),warm_texture_reference_owners_.size());
        SENTWIN_TRACE("TEXTURE_BASELINE Entries={} ResidentBytes={} Unloaded={} ArtifactJobs={} Ready={} Uploading={} Failed={} CancellationRequestedJobs={} CancelledLoadResults={} GpuPending={} Retired={} Descriptors={}",
            texture.entry_count,texture.resident_bytes,texture.unloaded_count,texture.artifact_jobs,texture.ready_count,
            texture.uploading_count,texture.failed_count,texture.cancellation_requested_jobs,texture.cancelled_load_results,
            texture_system.pending_uploads,texture_system.retired_textures,texture_system.descriptor_count);
    }
}

void VulkanRenderer::log_model_instance_deletion_lifecycle(
    bool before,
    Scene::ModelInstanceDeletionContext& context,
    double elapsed_milliseconds) {
    if (before)
        context.cleanup_queued =
            detach_model_runtime_resources(context);
    if (!before) sync_runtime_resource_references();
    const SceneRenderData& render_data = render_scene_data();
    const auto gpu_cache = gpu_mesh_cache_.detailed_statistics();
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
    SENTWIN_TRACE("MODEL_DELETE_DIAGNOSTIC {}", diagnostic.dump());
}

size_t VulkanRenderer::detach_model_runtime_resources(
    Scene::ModelInstanceDeletionContext& context) {
    if (context.model_uuid.empty()) return 0;
    if (context.detach_all_model_instances) {
        runtime_detached_model_uuids_.insert(context.model_uuid);
        if (const auto* row = scene_.asset_manager().persistent_artifact_registry().find(context.model_uuid))
            detached_embedded_model_generations_[context.model_uuid] = row->model_generation;
        scene_.remove_embedded_model(context.model_uuid);
    }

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

    SENTWIN_INFO(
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
            SENTWIN_INFO(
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
    SENTWIN_INFO("MODEL_DELETE_PERF_JSON {}", result.dump());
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

    runtime_cleanup_statistics_.inspected_chunks_last_frame = 0;
    const auto cleanup_checks = std::min<size_t>(64, pending_chunk_cleanup_.size());
    for (size_t checked = 0; checked < cleanup_checks; ++checked) {
        auto iterator = pending_chunk_cleanup_.begin();
        ++runtime_cleanup_statistics_.inspected_chunks_last_frame;
        sentwin::core::diagnostics::count(sentwin::core::diagnostics::Counter::PendingCleanupVisit);
        const auto defer = [&] { pending_chunk_cleanup_.splice(pending_chunk_cleanup_.end(), pending_chunk_cleanup_, iterator); };
        if (iterator->release_after_epoch > gpu_cache_epoch_) {
            defer();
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
            pending_chunk_cleanup_.erase(iterator);
            continue;
        }
        if (references.renderer_in_flight_references > 0) {
            defer();
            continue;
        }
        const auto mesh = iterator->mesh.lock();
        if (!mesh || iterator->chunk_index >= mesh->chunks().size()) {
            pending_chunk_cleanup_.erase(iterator);
            continue;
        }
        const uint64_t chunk_bytes =
            mesh->chunk_gpu_bytes(iterator->chunk_index);
        const uint32_t range_count =
            mesh->chunk_allocation_count(iterator->chunk_index);
        if (range_count == 0) {
            pending_chunk_cleanup_.erase(iterator);
            continue;
        }
        if (frame_ranges + range_count >
                kMaximumChunkRangesPerFrame ||
            frame_vulkan_resources + range_count >
                kMaximumVulkanResourcesPerFrame ||
            (frame_bytes > 0 && (frame_bytes >= kMaximumBytesPerFrame || chunk_bytes > kMaximumBytesPerFrame - frame_bytes)))
        {
            defer();
            continue;
        }

        sentwin::rhi::vulkan::GpuMeshChunkReleaseResult released;
        std::string error;
        if (!mesh->set_chunk_resident(
                iterator->chunk_index,
                false,
                context_->physical_device(),
                context_->device(),
                *gpu_upload_queue_,
                &error,
                &released)) {
            SENTWIN_TRACE(
                "Runtime cleanup deferred: mesh_uuid='{}' chunk={} {}",
                iterator->mesh_uuid,
                iterator->chunk_index,
                error);
            defer();
            continue;
        }
        if (!released.released_anything()) {
            defer();
            continue;
        }
        frame_ranges += released.range_count;
        frame_vulkan_resources += released.range_count;
        frame_bytes += released.bytes;
        pending_chunk_cleanup_.erase(iterator);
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
        SENTWIN_TRACE(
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
        SENTWIN_TRACE(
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
    using sentwin::rhi::vulkan::SkinnedVertex;
    const std::string vertex_shader_path =
        (editor_runtime_context_.shader_root / "mesh.vert.spv").string();
    const std::string fragment_shader_path =
        (editor_runtime_context_.shader_root / (point_shadow_sampling_supported_?"mesh_point_shadow.frag.spv":"mesh.frag.spv")).string();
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
    const std::array<VkDescriptorSetLayout, 3> descriptor_layouts{
        descriptor_set_layout_, texture_system_.descriptor_set_layout(),
        model_draw_pass_.skin_palette_layout()};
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

    const auto skin_code = read_file((editor_runtime_context_.shader_root / "mesh_skin.vert.spv").string());
    const VkShaderModule skin_module = create_shader_module(skin_code);
    const VkVertexInputBindingDescription skin_binding{0, sizeof(SkinnedVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    std::array<VkVertexInputAttributeDescription, 7> skin_attributes{};
    std::copy_n(attribute_descriptions.begin(), 5, skin_attributes.begin());
    skin_attributes[5] = {5, 0, VK_FORMAT_R32G32B32A32_UINT, offsetof(SkinnedVertex, joints)};
    skin_attributes[6] = {6, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(SkinnedVertex, weights)};
    auto skin_input = vertex_input;
    skin_input.vertexBindingDescriptionCount = 1;
    skin_input.pVertexBindingDescriptions = &skin_binding;
    skin_input.vertexAttributeDescriptionCount = static_cast<uint32_t>(skin_attributes.size());
    skin_input.pVertexAttributeDescriptions = skin_attributes.data();
    auto skin_stage = vertex_stage;
    skin_stage.module = skin_module;
    const VkPipelineShaderStageCreateInfo skin_stages[]{skin_stage, fragment_stage};

    VkPipelineShaderStageCreateInfo sky_vertex_stage = vertex_stage;
    sky_vertex_stage.module = sky_vertex_shader_module;
    VkPipelineShaderStageCreateInfo sky_fragment_stage = fragment_stage;
    sky_fragment_stage.module = sky_fragment_shader_module;
    const VkPipelineShaderStageCreateInfo sky_stages[] = {
        sky_vertex_stage, sky_fragment_stage};
    VkPipelineVertexInputStateCreateInfo sky_vertex_input{};
    sky_vertex_input.sType =
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

    const auto create_view_pipelines = [&](const VulkanOffscreenRenderTarget& hdr, MainViewPipelines& pipelines) {
        pipeline_info.renderPass = hdr.render_pass();
        multisampling.rasterizationSamples = hdr.sample_count();
        pipeline_info.pStages = shader_stages;
        pipeline_info.pVertexInputState = &vertex_input;
        depth_stencil.depthTestEnable = VK_TRUE;

        create_pipeline(
            VK_CULL_MODE_BACK_BIT,
            false,
            &pipelines.opaque,
            "Failed to create opaque Vulkan graphics pipeline");
        create_pipeline(
            VK_CULL_MODE_NONE,
            false,
            &pipelines.double_sided,
            "Failed to create double-sided Vulkan graphics pipeline");
        create_pipeline(
            VK_CULL_MODE_FRONT_BIT,
            false,
            &pipelines.mirrored,
            "Failed to create mirrored Vulkan graphics pipeline");
        create_pipeline(
            VK_CULL_MODE_BACK_BIT,
            true,
            &pipelines.blend,
            "Failed to create alpha-blend Vulkan graphics pipeline");
        create_pipeline(
            VK_CULL_MODE_NONE,
            true,
            &pipelines.blend_double_sided,
            "Failed to create double-sided alpha-blend Vulkan graphics pipeline");
        create_pipeline(
            VK_CULL_MODE_FRONT_BIT,
            true,
            &pipelines.blend_mirrored,
            "Failed to create mirrored alpha-blend Vulkan graphics pipeline");

        pipeline_info.pStages = skin_stages;
        pipeline_info.pVertexInputState = &skin_input;
        create_pipeline(VK_CULL_MODE_NONE, false, &pipelines.skinned, "Failed to create skinned Vulkan graphics pipeline");
        create_pipeline(VK_CULL_MODE_NONE, true, &pipelines.skinned_blend, "Failed to create skinned blend Vulkan graphics pipeline");

        pipeline_info.pStages = sky_stages;
        pipeline_info.pVertexInputState = &sky_vertex_input;
        rasterizer.cullMode = VK_CULL_MODE_NONE;
        depth_stencil.depthTestEnable = VK_FALSE;
        depth_stencil.depthWriteEnable = VK_FALSE;
        color_blend_attachment.blendEnable = VK_FALSE;
        check_vk(vkCreateGraphicsPipelines(
            context_->device(), VK_NULL_HANDLE, 1, &pipeline_info, nullptr,
            &pipelines.sky),
            "Failed to create procedural sky Vulkan graphics pipeline");
    };
    try {
        create_view_pipelines(game_targets_.current().hdr, single_sample_pipelines_);
        if (scene_targets_.current().hdr.sample_count() != VK_SAMPLE_COUNT_1_BIT)
            create_view_pipelines(scene_targets_.current().hdr, scene_pipelines_);
    } catch (...) {
        vkDestroyShaderModule(context_->device(), skin_module, nullptr);
        throw;
    }
    vkDestroyShaderModule(context_->device(), skin_module, nullptr);
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineShaderStageCreateInfo grid_vertex_stage = vertex_stage;
    grid_vertex_stage.module = grid_vertex_shader_module;
    VkPipelineShaderStageCreateInfo grid_fragment_stage = fragment_stage;
    grid_fragment_stage.module = grid_fragment_shader_module;
    const VkPipelineShaderStageCreateInfo grid_stages[] = {
        grid_vertex_stage, grid_fragment_stage};
    pipeline_info.pStages = grid_stages;
    pipeline_info.renderPass = scene_targets_.current().display.load_render_pass();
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

    SENTWIN_INFO("Graphics pipeline created successfully");
#ifndef SENTWIN_STANDALONE_RENDERER
    selection_outline_.initialize(context_, scene_targets_.current().display,
        descriptor_set_layout_, texture_system_.descriptor_set_layout(),
        editor_runtime_context_.shader_root);
#endif
}

void VulkanRenderer::cleanup_graphics_pipeline() {
    game_outline_.cleanup();
    game_outline_unavailable_ = false;
#ifndef SENTWIN_STANDALONE_RENDERER
    selection_outline_.cleanup();
#endif
    for (auto* pipelines : {&single_sample_pipelines_, &scene_pipelines_}) {
        for (const auto pipeline : {pipelines->opaque, pipelines->double_sided, pipelines->mirrored,
                 pipelines->blend, pipelines->blend_double_sided, pipelines->blend_mirrored,
                 pipelines->skinned, pipelines->skinned_blend, pipelines->sky})
            vkDestroyPipeline(context_->device(), pipeline, nullptr);
        *pipelines = {};
    }
    vkDestroyPipeline(context_->device(), procedural_grid_pipeline_, nullptr);
    procedural_grid_pipeline_ = VK_NULL_HANDLE;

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

    SENTWIN_INFO("Editor ground grid created successfully");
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
    local_light_system_.initialize(context_->physical_device(), context_->device(),
        swapchain_->framebuffers().size());
    environment_system_.initialize(context_->physical_device(),context_->device(),swapchain_->framebuffers().size());
    spot_shadow_system_.initialize(context_->physical_device(),context_->device(),swapchain_->framebuffers().size(),
        kMaxFramesInFlight,texture_system_.descriptor_set_layout(),local_shadow_resources_.fallback().valid()?local_shadow_resources_.fallback():directional_shadow_system_.resources(),editor_runtime_context_.shader_root);
    std::string point_shadow_error;
    if(point_shadow_sampling_supported_&&!point_shadow_system_.initialize(context_->physical_device(),context_->device(),kMaxFramesInFlight,
        texture_system_.descriptor_set_layout(),local_shadow_resources_.fallback().valid()?local_shadow_resources_.fallback():directional_shadow_system_.resources(),
        editor_runtime_context_.shader_root,&point_shadow_error))
        SENTWIN_WARN("Point shadow generation unavailable; lighting remains unshadowed: {}",point_shadow_error);
    point_shadow_system_.initialize_receiver(context_->physical_device(),context_->device(),swapchain_->framebuffers().size(),point_shadow_sampling_supported_);
    create_camera_uniform_buffers(
        uniform_buffers_,
        uniform_buffer_memories_,
        uniform_buffers_mapped_);
    create_camera_uniform_buffers(
        game_uniform_buffers_,
        game_uniform_buffer_memories_,
        game_uniform_buffers_mapped_);

    SENTWIN_INFO("Uniform buffers created successfully");
}

void VulkanRenderer::cleanup_uniform_buffers() {
#ifndef SENTWIN_STANDALONE_RENDERER
    // Swapchain recreation already drained the original GPU fences. Debug
    // descriptors must go before their shared nearest sampler is recreated.
    for(const auto& t:spot_depth_tickets_)if(t.descriptor)imgui_layer_.remove_preview_texture(t.descriptor);
    spot_depth_tickets_.clear();
#endif
    spot_shadow_system_.cleanup();
    point_shadow_system_.cleanup();
    environment_system_.cleanup();
    local_light_system_.cleanup();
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
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, count * (point_shadow_sampling_supported_?5u:4u)},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, count * (point_shadow_sampling_supported_?16u:10u)}}};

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

    SENTWIN_INFO("Descriptor pool created successfully");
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
    using sentwin::rhi::vulkan::RenderView;
    create_camera_descriptor_sets(descriptor_sets_, uniform_buffers_, RenderView::Scene);
    create_camera_descriptor_sets(game_descriptor_sets_, game_uniform_buffers_, RenderView::Game);
    SENTWIN_INFO("Descriptor sets created successfully");
}

void VulkanRenderer::create_camera_descriptor_sets(
    std::vector<VkDescriptorSet>& descriptor_sets,
    const std::vector<VkBuffer>& buffers, sentwin::rhi::vulkan::RenderView view) {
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

    for (std::uint32_t i = 0; i < descriptor_sets.size(); ++i) {
        const sentwin::rhi::vulkan::SceneLightingViewBinding receiver{view, i, descriptor_sets[i]};
        VkDescriptorBufferInfo buffer_info{};
        buffer_info.buffer = buffers[i];
        buffer_info.offset = 0;
        buffer_info.range = sizeof(UniformBufferObject);

        VkWriteDescriptorSet descriptor_write{};
        descriptor_write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descriptor_write.dstSet = receiver.descriptor_set;
        descriptor_write.dstBinding = 0;
        descriptor_write.dstArrayElement = 0;
        descriptor_write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        descriptor_write.descriptorCount = 1;
        descriptor_write.pBufferInfo = &buffer_info;

        vkUpdateDescriptorSets(context_->device(), 1, &descriptor_write, 0, nullptr);
        const auto local_info = local_light_system_.descriptor(receiver.view_index(), i);
        descriptor_write.dstBinding = 3;
        descriptor_write.pBufferInfo = &local_info;
        vkUpdateDescriptorSets(context_->device(), 1, &descriptor_write, 0, nullptr);
        const auto& fallback = shadow_fallback();
        write_directional_shadow_descriptor(receiver.descriptor_set, fallback);
        environment_system_.write_slot(receiver.view_index(), i, receiver.descriptor_set,
            scene_.display_settings().environment, texture_system_);
        write_local_shadow_receivers(receiver, {}, fallback, local_shadow_resources_,
            spot_shadow_system_, point_shadow_system_, gpu_cache_epoch_);
    }
}

const sentwin::rhi::vulkan::ShadowMapResources& VulkanRenderer::shadow_fallback() const {
    const auto& fallback = local_shadow_resources_.fallback();
    return fallback.valid() ? fallback : directional_shadow_system_.resources();
}

void VulkanRenderer::write_directional_shadow_descriptor(VkDescriptorSet descriptor_set,
    const sentwin::rhi::vulkan::ShadowMapResources& map) {
    if (descriptor_set == VK_NULL_HANDLE || !map.valid()) return;
    std::array<VkWriteDescriptorSet, 2> writes{};
    for (std::uint32_t i = 0; i < writes.size(); ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = descriptor_set;
        writes[i].dstBinding = i + 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[i].descriptorCount = 1;
    }
    writes[0].pImageInfo = &map.descriptor;
    writes[1].pImageInfo = &map.raw_descriptor;
    vkUpdateDescriptorSets(context_->device(),
        static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
}

VulkanRenderer::DirectionalLighting VulkanRenderer::prepare_directional_lighting(
    const SceneRenderData& render_data, bool scene_lit, bool game_required) {
    DirectionalLighting lighting;
    const SceneDirectionalLightRenderData& directional_light =
        render_data.directional_light;
    if (directional_light.game_object_id.valid() && directional_light.active) {
        lighting.direction = glm::normalize(
            directional_light.transform.rotation *
            glm::vec3(0.0f, 0.0f, -1.0f));
        lighting.color = directional_light.color * directional_light.intensity;
    }

    const bool shadow_resource_ready =
        directional_shadow_system_.enabled() &&
        directional_shadow_system_.depth_pass() != nullptr;
    if (directional_light.game_object_id.valid() &&
        directional_light.active && directional_light.cast_shadows &&
        shadow_resource_ready && !performance_no_shadow_) {
        const auto scene_extent = scene_targets_.extent();
        const auto game_extent = game_targets_.extent();
        scene_lit = scene_lit && scene_extent.width > 0 && scene_extent.height > 0;
        const bool game_lit = game_required && game_extent.width > 0 && game_extent.height > 0 &&
            render_data.camera.game_object_id.valid() && render_data.camera.active;
        if (!scene_lit && !game_lit) return lighting;
        SceneCameraRenderData camera = render_data.camera;
        auto extent = game_extent;
        std::optional<SceneCameraRenderData> additional_camera;
        float additional_aspect = 0.f;
        if (scene_lit) {
            camera.game_object_id = GameObjectId::from_string("editor:scene-view-camera");
            camera.active = true;
            camera.transform.position = editor_camera_.position();
            camera.transform.rotation = glm::quat_cast(glm::inverse(editor_camera_.view_matrix()));
            camera.field_of_view_degrees = editor_camera_.field_of_view_degrees();
            camera.near_plane = editor_camera_.near_plane();
            camera.far_plane = editor_camera_.far_plane();
            extent = scene_extent;
            if (game_lit) {
                additional_camera = render_data.camera;
                additional_aspect = float(game_extent.width) / float(game_extent.height);
            }
        }
        lighting.shadow_view =
            sentwin::scene::DirectionalShadowViewBuilder::build({
                directional_light, camera, additional_camera, Aabb::invalid(),
                extent.width, extent.height,
                directional_light.shadow_distance,
                directional_shadow_system_.resources().resolution, additional_aspect});
    }

    return lighting;
}

void VulkanRenderer::publish_scene_lighting_view(
    const sentwin::rhi::vulkan::SceneLightingViewBinding& receiver, const SceneRenderData& data,
    const DirectionalLighting& lighting, const sentwin::scene::DirectionalShadowUniform& shadow,
    const sentwin::rhi::vulkan::ShadowMapResources& directional_map, bool neutral_scene_preview) {
    using sentwin::rhi::vulkan::RenderView;
    const bool is_scene = receiver.view == RenderView::Scene;
    const auto extent = (is_scene ? scene_targets_ : game_targets_).extent();
    const float aspect = extent.height > 0 ? float(extent.width) / float(extent.height) : 1.0f;
    UniformBufferObject ubo{};
    ubo.light_direction = glm::vec4(lighting.direction, 0.0f);
    ubo.light_color = glm::vec4(lighting.color, 1.0f);
    ubo.directional_shadow = shadow;
    bool camera_valid = false;
    if (is_scene) {
        ubo.view = editor_camera_.view_matrix();
        ubo.projection = editor_camera_.projection_matrix(aspect);
        ubo.camera_position = glm::vec4(editor_camera_.position(), 0.0f);
#ifndef SENTWIN_STANDALONE_RENDERER
        camera_valid = true;
#endif
    } else if (data.camera.game_object_id.valid()) {
        ubo.view = data.camera.view_matrix();
        ubo.projection = data.camera.projection_matrix(aspect);
        ubo.camera_position = glm::vec4(data.camera.transform.position, 0.0f);
        camera_valid = data.camera.active;
    }
    auto& mapped = is_scene ? uniform_buffers_mapped_ : game_uniform_buffers_mapped_;
    std::memcpy(mapped[receiver.image_index], &ubo, sizeof(ubo));
    sentwin::scene::LocalLightView camera;
    if (camera_valid && extent.width > 0 && extent.height > 0)
        camera = {ubo.projection * ubo.view, glm::vec3(ubo.camera_position),
            extent.width, extent.height, true};
    // The returned selection and receiver set refer to the same view/image.
    // A missing Game camera explicitly publishes zero local lights.
    const auto& selected = local_light_system_.update(receiver.view_index(), receiver.image_index,
        data.local_lights, data.extraction_scope, data.local_lighting_generation, camera);
    write_directional_shadow_descriptor(receiver.descriptor_set, directional_map);
    write_local_shadow_receivers(receiver, selected, shadow_fallback(), local_shadow_resources_,
        spot_shadow_system_, point_shadow_system_, gpu_cache_epoch_);
    environment_system_.write_slot(receiver.view_index(), receiver.image_index, receiver.descriptor_set,
        scene_.display_settings().environment, texture_system_, neutral_scene_preview);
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

#ifndef SENTWIN_STANDALONE_RENDERER
void VulkanRenderer::resize_offscreen_render_target_if_needed() {
    // Resize demand uses the panel extent, not the fit of the OLD texture.
    // The latter might be too small to sample but can recover after resizing.
    ImVec2 viewport_size = imgui_layer_.scene_viewport_size();
    if (viewport_size.x <= 1.0f || viewport_size.y <= 1.0f) {
        scene_resize_debounce_.reset();
        return;
    }
    if (performance_baseline_enabled_) {
        viewport_size = ImVec2(
            static_cast<float>(performance_baseline_extent_.width),
            static_cast<float>(performance_baseline_extent_.height));
    }
    const VkExtent2D current_extent =
        scene_targets_.current().hdr.extent();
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
    if (fd::state.active) fd::state.flags |= fd::Resize;
    resize_view_targets(sentwin::rhi::vulkan::RenderView::Scene, {ready->width, ready->height}, false);
}

void VulkanRenderer::resize_game_render_target_if_needed() {
    const ImVec2 viewport_size = imgui_layer_.game_viewport_size();
    if (viewport_size.x <= 1.0f || viewport_size.y <= 1.0f) {
        game_resize_debounce_.reset();
        return;
    }
    const VkExtent2D current_extent =
        game_targets_.current().hdr.extent();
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
    if (fd::state.active) fd::state.flags |= fd::Resize;
    resize_view_targets(sentwin::rhi::vulkan::RenderView::Game, {ready->width, ready->height}, false);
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

#endif // Editor viewport resize helpers

bool VulkanRenderer::resize_view_targets(sentwin::rhi::vulkan::RenderView view, VkExtent2D extent,
    bool swapchain_drained) {
    using namespace sentwin::rhi::vulkan;
    const bool game = view == RenderView::Game;
    auto& owner = game ? game_targets_ : scene_targets_;
    auto& hiz = game ? game_hiz_ : scene_hiz_;
    // Destroy old dependent bindings before destroying the depth they borrow.
    VulkanViewTargets::Prepared candidate, previous;
    struct PreparedDependencies {
        VulkanHiZPyramid hiz;
        VulkanSelectionOutline game_outline;
#ifndef SENTWIN_STANDALONE_RENDERER
        VulkanSelectionOutline outline;
        ImGuiLayer& imgui;
        ViewDisplayBinding binding;
        explicit PreparedDependencies(ImGuiLayer& layer) : imgui(layer) {}
#endif
        ~PreparedDependencies() {
            game_outline.cleanup();
#ifndef SENTWIN_STANDALONE_RENDERER
            imgui.discard_view_texture(binding);
            outline.cleanup();
#endif
            hiz.cleanup();
        }
#ifndef SENTWIN_STANDALONE_RENDERER
    } pending{imgui_layer_};
#else
    } pending;
    bool preparing_present = false;
#endif
    try {
        candidate = owner.prepare(context_, extent, owner.current().hdr.color_format(),
            editor_runtime_context_.shader_root, view_readback_for_validation_,
            owner.current().hdr.sample_count() != VK_SAMPLE_COUNT_1_BIT);
        if (!candidate) return false;
        pending.hiz.init(context_, candidate->hdr.extent(), candidate->hdr.depth_image_view(),
            editor_runtime_context_.shader_root, gpu_queue_family_);
        if (game && game_outline_.ready())
            pending.game_outline.initialize(context_, candidate->display, descriptor_set_layout_,
                texture_system_.descriptor_set_layout(), editor_runtime_context_.shader_root);
#ifndef SENTWIN_STANDALONE_RENDERER
        if (!game && !swapchain_drained)
            pending.outline.initialize(context_, candidate->display, descriptor_set_layout_,
                texture_system_.descriptor_set_layout(), editor_runtime_context_.shader_root);
        const auto source = candidate->display_source();
        pending.binding = imgui_layer_.prepare_view_texture(source);
        if (!pending.binding.samples(source)) throw std::runtime_error("View texture descriptor unavailable");
#else
        if (game) {
            // Swapchain already drained and its old present resources removed.
            preparing_present = true;
            create_player_present_resources(candidate->display_source());
        }
#endif
    } catch (const std::exception& error) {
#ifdef SENTWIN_STANDALONE_RENDERER
        if (preparing_present) cleanup_player_present_resources();
#endif
        SENTWIN_WARN("{} view replacement failed; keeping current targets: {}", game ? "Game" : "Scene", error.what());
        return false;
    }
    std::span<const VkFence> users;
#ifndef SENTWIN_STANDALONE_RENDERER
    if (!swapchain_drained) {
        wait_for_view_texture_users();
        users = in_flight_fences_;
    }
#else
    (void)swapchain_drained;
#endif
    if (!owner.publish(candidate, previous, context_->device(), users)) {
#ifdef SENTWIN_STANDALONE_RENDERER
        if (preparing_present) cleanup_player_present_resources();
#endif
        return false;
    }
    std::swap(hiz, pending.hiz);
    if (game && game_outline_.ready()) std::swap(game_outline_, pending.game_outline);
    // ModelDrawPass borrows the stable Hi-Z object, not the previous image.
    model_draw_pass_.update_hi_z_descriptors();
    visibility_system_.invalidate_depth_history();
#ifndef SENTWIN_STANDALONE_RENDERER
    if (!game && !swapchain_drained) std::swap(selection_outline_, pending.outline);
    imgui_layer_.publish_view_texture_after_gpu_completion(owner.current().display_source(), pending.binding);
    if (game) {
        runtime_ui_layout_.invalidate();
        runtime_ui_text_cache_.clear();
    }
#endif
    return true;
}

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

#ifndef SENTWIN_STANDALONE_RENDERER
void VulkanRenderer::pump_model_previews() {
    if(!model_preview_gpu_)return;
    using namespace sentwin::editor::preview;
    auto* service=imgui_layer_.asset_preview_session().service();
    const uint64_t session=service?service->gpu_session_id():0;
    if(service)for(auto handle:service->take_retired_gpu_handles(true))
        for(auto& ticket:model_preview_tickets_)if(ticket.handle==handle)ticket.retired=true;
    for(auto& ticket:model_preview_tickets_) {
        if(!service || ticket.session!=session)ticket.retired=true;
        if(!ticket.published && !ticket.retired && ticket.serial<=preview_completed_frame_) {
            sentwin::rhi::vulkan::preview::PreviewGpuOutput output;
            const auto ready=model_preview_gpu_->completed_output(ticket.handle,preview_completed_frame_,output);
            if(ready.success() && service->gpu_request_current(ticket.key,ticket.generation)) {
                ticket.descriptor=imgui_layer_.register_preview_texture(output.descriptor.sampler,output.descriptor.imageView);
                auto published=ticket.descriptor?model_preview_gpu_->publish_completed_output(*service,ticket.key,ticket.generation,ticket.handle,preview_completed_frame_):
                    sentwin::rhi::vulkan::preview::PreviewRenderResult{sentwin::rhi::vulkan::preview::PreviewRenderStatus::CreationFailed,"ImGui descriptor unavailable"};
                ticket.published=published.success();ticket.retired=!ticket.published;
                if(!ticket.published)service->fail_gpu_request(ticket.key,ticket.generation,{AssetPreviewErrorType::InternalError,"Model preview publication failed.",ticket.key.asset_uuid,published.diagnostic});
            } else ticket.retired=true;
            if(service && ticket.session==session)service->finish_gpu_request(ticket.key,ticket.generation);
            SENTWIN_TRACE("ModelPreview RenderTicket={} Asset={} RequestGeneration={} Serial={} Completed={} Published={} Handle={}",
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
    sentwin::core::diagnostics::Scope profile(sentwin::core::diagnostics::Stage::PreviewGpuSubmit);
    // Direct GPU output: redraw only generation-current, visible requests.
    if(!model_preview_gpu_)return;
    using namespace sentwin::editor::preview;
    auto* service=imgui_layer_.asset_preview_session().service();
    model_preview_gpu_->begin_frame();
    decltype(model_preview_requests_) deferred;
    for(auto& [result,session]:model_preview_requests_) {
        if(!service || session!=service->gpu_session_id() || !service->gpu_request_current(result.key,result.request_generation)) {
            if(service && session==service->gpu_session_id())service->finish_gpu_request(result.key,result.request_generation);
            continue;
        }
        auto payload=std::dynamic_pointer_cast<const ModelPreviewPayload>(result.render_payload);
        const auto material=std::dynamic_pointer_cast<const MaterialPreviewPayload>(result.render_payload);
        sentwin::rhi::vulkan::preview::PreviewMaterialDraw material_draw;
        if(material) {
            const auto resolved=resolve_model_material(material->material);
            const auto demand=sentwin::rhi::vulkan::model_texture_demand(resolved);
            bool loading=false;
            for(const auto& ref:demand.texture_refs)if(ref.valid()) {
                const auto* artifact=scene_.asset_manager().artifact_registry().find_by_uuid(ref.uuid);
                if(artifact && !artifact->missing && artifact->type==sentwin::assets::AssetType::Texture)
                    loading|=texture_system_.request_ui_image(ref).state==sentwin::rhi::vulkan::VulkanUiTextureState::Loading;
            }
            if(loading){deferred.emplace_back(std::move(result),session);continue;}
            const auto textures=texture_system_.request_material(demand);
            material_draw={texture_system_.descriptor_set_layout(),textures.bindable_descriptor(),
                {resolved.metallic,resolved.roughness,resolved.alpha_cutoff,sentwin::rhi::vulkan::model_material_flags(resolved,resolved.double_sided)},
                resolved.alpha_mode==sentwin::assets::AlphaMode::Blend,resolved.double_sided};
            material_draw.display_vertex=material_preview_display_vertex_shader_;
            material_draw.display_fragment=material_preview_display_fragment_shader_;
            const size_t environment_order[]{1,2,3,0};
            for(size_t i=0;i<4;++i){const auto& texture=preview_environment_assets_[environment_order[i]];
                texture_system_.register_texture(texture);
                material_draw.environment.textures[i]=texture_system_.request_environment_texture(texture->handle);}
            material_draw.environment.specular_mips=preview_environment_assets_[2]->mip_count;
            if(!material_draw.environment.complete()){deferred.emplace_back(std::move(result),session);continue;}
            material_draw.environment_parameters=sentwin::rhi::vulkan::environment_uniform({},true,material_draw.environment.specular_mips);
            auto sphere=std::make_shared<ModelPreviewPayload>(material_preview_sphere());sphere->draws[0].base_color=resolved.base_color;
            payload=std::move(sphere);
        }
        sentwin::rhi::vulkan::preview::PreviewGpuOutput target;
        auto status=model_preview_gpu_->acquire(result.key.width,false,target);
        sentwin::rhi::vulkan::preview::PreviewDrawReport report;
        if(status.success() && payload) {
            sentwin::rhi::vulkan::GpuTimestampScope timestamp(&gpu_timestamps_,command,fd::GpuPass::Preview,
                {fd::GpuView::Preview,uint64_t(AssetPreviewKeyHash{}(result.key)),result.request_generation,session,UINT32_MAX,result.key.width,result.key.height});
            status=model_preview_gpu_->record_model(command,target.handle,*payload,
            material?material_preview_vertex_shader_:model_preview_vertex_shader_,material?material_preview_fragment_shader_:model_preview_fragment_shader_,
            gpu_cache_epoch_,report,session,result.model_camera,material?&material_draw:nullptr,&result.key,result.request_generation);
            timestamp.finish(status.success());
        }
        else if(!payload)status={sentwin::rhi::vulkan::preview::PreviewRenderStatus::ResourceNotResident,"Missing Model preview geometry payload."};
        if(status.success()) {
            std::vector<ModelRuntimeResourceKey> references;
            if(!material)for(const auto& draw:payload->draws) {
                references.push_back({ModelRuntimeResourceType::Mesh,draw.mesh_uuid,0});
                references.push_back({ModelRuntimeResourceType::Chunk,draw.mesh_uuid,draw.chunk_index});
            }
            if(!material)model_runtime_resource_references_.set_owner_references(ModelRuntimeReferenceClass::Preview,
                "preview-"+std::to_string(target.handle.id),std::move(references));
            ModelPreviewTicket ticket;ticket.key=result.key;ticket.generation=result.request_generation;ticket.session=session;
            ticket.serial=gpu_cache_epoch_;ticket.ticket=next_model_preview_ticket_++;ticket.handle=target.handle;model_preview_tickets_.push_back(std::move(ticket));
            SENTWIN_TRACE("ModelPreview Recorded Asset={} RequestGeneration={} RenderTicket={} Draws={} Triangles={} Serial={} Orbit={} Yaw={} Pitch={} Zoom={}",
                result.key.asset_uuid,result.request_generation,next_model_preview_ticket_-1,report.indexed_draw_count,report.triangle_count,gpu_cache_epoch_,
                result.model_camera.enabled,result.model_camera.yaw_degrees,result.model_camera.pitch_degrees,result.model_camera.distance_scale);
        } else {
            if(target.handle.valid())model_preview_gpu_->retire(target.handle,preview_completed_frame_);
            if(status.status==sentwin::rhi::vulkan::preview::PreviewRenderStatus::BudgetExceeded && model_preview_gpu_->allow_deferred_attempt(result.gpu_deferrals)) {
                service->wait_gpu_request(result.key,result.request_generation);
                deferred.emplace_back(std::move(result),session);continue;
            }
            const bool budget=status.status==sentwin::rhi::vulkan::preview::PreviewRenderStatus::BudgetExceeded ||
                status.status==sentwin::rhi::vulkan::preview::PreviewRenderStatus::RequestTooLarge;
            const auto error_type=status.status==sentwin::rhi::vulkan::preview::PreviewRenderStatus::BudgetExceeded?
                AssetPreviewErrorType::TemporaryUnavailable:budget?AssetPreviewErrorType::BudgetExceeded:AssetPreviewErrorType::InternalError;
            service->fail_gpu_request(result.key,result.request_generation,{error_type,
                "Model thumbnail rendering failed.",result.key.asset_uuid,status.diagnostic+(budget?" Bounded admission ended; no automatic retry until invalidation.":"")});
            SENTWIN_TRACE("ModelPreview failed Asset={} RequestGeneration={} Detail={}",result.key.asset_uuid,result.request_generation,status.diagnostic);
        }
    }
    model_preview_requests_=std::move(deferred);
}

#endif
VulkanRenderer::PlayerCameraPresentation VulkanRenderer::record_command_buffer(
    VkCommandBuffer command_buffer,
    uint32_t image_index) {
    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;

    check_vk(vkBeginCommandBuffer(command_buffer, &begin_info),
        "Failed to begin recording Vulkan command buffer");
    fd::GpuFrameIdentity gpu_identity;
    if(fd::state.active) {
    gpu_identity.renderer=gpu_renderer_id_;gpu_identity.render_frame=gpu_render_frame_;
    gpu_identity.host_frame=fd::state.active?fd::state.frame_id:0;gpu_identity.capture=fd::state.capture;
    gpu_identity.project=std::hash<std::string>{}(project_context_.project_uuid);
#ifndef SENTWIN_STANDALONE_RENDERER
    gpu_identity.operation=registry_project_lifecycle_?registry_project_lifecycle_->operation_token():0;
#endif
    gpu_identity.scene_scope=scene_.runtime_scene_scope();gpu_identity.scene_lifetime=scene_.lifetime_generation();
    gpu_identity.scene_revision=scene_.content_generation();gpu_identity.swapchain_generation=gpu_swapchain_generation_;
    gpu_identity.queue_family=gpu_queue_family_;
    }
    gpu_timestamps_.begin_frame(command_buffer,current_frame_,gpu_identity,fd::state.active);
    struct CancelRecording {
        sentwin::rhi::vulkan::GpuTimestampRecorder& recorder;uint32_t slot;bool sealed=false;
        ~CancelRecording(){if(!sealed)if(auto sample=recorder.cancel(slot))fd::host_gpu_history.push(*sample);}
    } cancel_recording{gpu_timestamps_,current_frame_};
    gpu_view_identity_={};gpu_active_tokens_={};
    const auto frame_token=gpu_timestamps_.begin(command_buffer,fd::GpuPass::Frame);
#ifndef SENTWIN_STANDALONE_RENDERER
    record_model_previews(command_buffer);
#endif

    // image_index's in-flight fence was waited before command recording.
    model_draw_pass_.begin_frame(image_index);
    const uint32_t draw_calls_before_scene = frame_draw_calls_;
#ifdef SENTWIN_STANDALONE_RENDERER
    const bool scene_required = false, game_required = true;
#else
    const bool scene_required = imgui_layer_.scene_view_render_required();
    const bool game_required = imgui_layer_.game_view_render_required();
#endif
    if (fd::state.active) {
        if (!pending_asset_loads_.empty() || !pending_model_uploads_.empty() ||
            (gpu_upload_queue_ && !gpu_upload_queue_->idle()) ||
            (diagnostic_model_present_ && !diagnostic_model_ready_)) fd::state.flags |= fd::Loading;
        if (diagnostic_model_ready_) fd::count(fd::Counter::ModelReadyFrame);
        fd::context((scene_required ? 1u : 0u) | (game_required ? 2u : 0u),
            false, diagnostic_model_present_);
    }
    using namespace sentwin::rhi::vulkan;
    const auto& render_data = render_scene_data();
    const std::array<SceneLightingViewBinding, 2> receivers{{
        {RenderView::Scene, image_index, descriptor_sets_[image_index]},
        {RenderView::Game, image_index, game_descriptor_sets_[image_index]},
    }};
    record_scene_lighting(command_buffer, render_data, receivers, scene_required, game_required);
#ifndef SENTWIN_STANDALONE_RENDERER
    RecordedViewDisplay scene_display;
    if (scene_required) scene_display = record_scene_view_pass(command_buffer, render_data, receivers[0]);
#endif
    scene_frame_draw_calls_ =
        frame_draw_calls_ - draw_calls_before_scene;
    RecordedViewDisplay game_display;
    if (game_required)
        game_display = record_game_view_pass(command_buffer, render_data, receivers[1]);
    else {
        runtime_ui_visuals_.clear();
        runtime_ui_layout_.invalidate();
        runtime_ui_text_cache_.clear();
        report_runtime_ui_diagnostics(sentwin::runtime::ui::UiRenderStage::GameHiddenOrInvalid);
    }
    record_view_render_statistics(scene_required, game_required);
    model_draw_pass_.finish_frame();
    gpu_view_identity_={fd::GpuView::Presentation};
    PlayerCameraPresentation camera_presentation;
    gpu_pass(command_buffer, fd::GpuPass::Presentation, false);
#ifdef SENTWIN_STANDALONE_RENDERER
    const bool game_sampled = record_player_present_pass(command_buffer, image_index, game_display);
    if (game_sampled && game_display && render_data.camera.active && render_data.camera.game_object_id.valid())
        camera_presentation = {render_data.extraction_scope, render_data.camera_generation,
            game_display->generation, gpu_swapchain_generation_};
#else
    record_swapchain_imgui_pass(command_buffer, image_index, scene_display, game_display);
#endif
    gpu_pass(command_buffer, fd::GpuPass::Presentation, true);

    gpu_timestamps_.end(command_buffer,frame_token);
    gpu_timestamps_.context(fd::state.context,fd::state.flags);
    check_vk(vkEndCommandBuffer(command_buffer),
        "Failed to record Vulkan command buffer");
    gpu_timestamps_.seal();cancel_recording.sealed=true;
    return camera_presentation;
}

#ifdef SENTWIN_STANDALONE_RENDERER
void VulkanRenderer::capture_skin_validation_frame() {
    const auto& target = game_targets_.current().display;
    const auto extent = target.extent();
    if (target.color_format() != VK_FORMAT_R8G8B8A8_SRGB && target.color_format() != VK_FORMAT_R8G8B8A8_UNORM)
        throw std::runtime_error("Skin validation requires an RGBA8 display target");
    const auto device = context_->device();
    struct Readback {
        VkDevice device;
        VkCommandPool pool;
        VkCommandBuffer command = VK_NULL_HANDLE;
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        void* mapped = nullptr;
        ~Readback() {
            if (mapped) vkUnmapMemory(device, memory);
            if (command) vkFreeCommandBuffers(device, pool, 1, &command);
            if (buffer) vkDestroyBuffer(device, buffer, nullptr);
            if (memory) vkFreeMemory(device, memory, nullptr);
        }
    } read{device, command_pool_};
    const auto pixel_count = static_cast<std::size_t>(extent.width) * extent.height;
    create_vulkan_buffer(context_->physical_device(), device, 4 * pixel_count,
        VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
        read.buffer, read.memory);
    VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocate.commandPool = command_pool_;
    allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocate.commandBufferCount = 1;
    check_vk(vkAllocateCommandBuffers(device, &allocate, &read.command), "Allocate skin validation readback");
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check_vk(vkBeginCommandBuffer(read.command, &begin), "Begin skin validation readback");
    VkImageMemoryBarrier image{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    image.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
    image.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    image.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    image.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    image.srcQueueFamilyIndex = image.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    image.image = target.color_image();
    image.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    constexpr auto display_stages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    vkCmdPipelineBarrier(read.command, display_stages, VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &image);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {extent.width, extent.height, 1};
    vkCmdCopyImageToBuffer(read.command, image.image, image.newLayout, read.buffer, 1, &copy);
    std::swap(image.oldLayout, image.newLayout);
    image.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    image.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    VkBufferMemoryBarrier host{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    host.srcQueueFamilyIndex = host.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    host.buffer = read.buffer;
    host.size = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(read.command, VK_PIPELINE_STAGE_TRANSFER_BIT, display_stages | VK_PIPELINE_STAGE_HOST_BIT,
        0, 0, nullptr, 1, &host, 1, &image);
    check_vk(vkEndCommandBuffer(read.command), "End skin validation readback");
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &read.command;
    const auto queue = context_->graphics_queue();
    check_vk(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE), "Submit skin validation readback");
    check_vk(vkQueueWaitIdle(queue), "Complete skin validation readback");
    check_vk(vkMapMemory(device, read.memory, 0, VK_WHOLE_SIZE, 0, &read.mapped), "Map skin validation readback");
    const auto* rgba = static_cast<const char*>(read.mapped);
    std::ofstream output(skin_validation_capture_, std::ios::binary);
    output << "P6\n" << extent.width << ' ' << extent.height << "\n255\n";
    std::vector<char> rgb(3 * pixel_count);
    for (std::size_t i = 0; i < pixel_count; ++i) std::memcpy(rgb.data() + 3 * i, rgba + 4 * i, 3);
    output.write(rgb.data(), rgb.size());
    output.close();
    if (!output) throw std::runtime_error("Write skin validation readback");
    skin_validation_capture_.clear();
}
#endif

void VulkanRenderer::flush_gpu_frame_samples() {
    for (size_t i = 0; i < gpu_frame_sample_count_; ++i) {
        const auto& sample = gpu_frame_samples_[i];
        SENTWIN_TRACE("GPU_FRAME_SAMPLE Id={} Context={} Flags={} ExecuteMs={}",
            sample.tag.id, sample.tag.context, sample.tag.flags, sample.milliseconds);
        for (size_t pass = 1; pass < fd::gpu_pass_count; ++pass)
            if (sample.passes[pass] >= 0)
                SENTWIN_TRACE("GPU_PASS_SAMPLE Id={} Context={} Flags={} Name={} ExecuteMs={}",
                    sample.tag.id, sample.tag.context, sample.tag.flags, fd::gpu_pass_names[pass], sample.passes[pass]);
    }
    gpu_frame_sample_count_ = 0;
}

void VulkanRenderer::collect_gpu_timestamps(uint32_t slot) {
    if(!gpu_timestamps_.pending(slot))return;
    const auto sample=gpu_timestamps_.collect(slot,true,gpu_render_frame_,fd::state.active?fd::state.frame_id:0,fd::monotonic_nanoseconds());
    if(!sample)return;
    fd::host_gpu_history.push(*sample);
    // Legacy performance log: only unique instances, never sum overlapping or
    // repeated passes. Detailed instances live in the immutable capture.
    if(!gpu_legacy_log_enabled_||sample->state!=fd::GpuSampleState::Valid)return;
    GpuFrameSample legacy;legacy.tag={sample->tag.host_frame,sample->tag.context,sample->tag.flags};legacy.passes.fill(-1);
    std::array<unsigned,fd::gpu_pass_count> counts{};
    for(uint32_t i=0;i<sample->count;++i){const auto& row=sample->passes[i];const auto p=size_t(row.pass);
        ++counts[p];legacy.passes[p]=counts[p]==1&&row.state==fd::GpuSampleState::Valid?row.milliseconds:-1;}
    legacy.milliseconds=legacy.passes[0];
    gpu_frame_samples_[gpu_frame_sample_count_++]=legacy;
    if(gpu_frame_sample_count_==gpu_frame_samples_.size())flush_gpu_frame_samples();
}

void VulkanRenderer::gpu_pass(VkCommandBuffer command, fd::GpuPass pass, bool end, bool executed) {
    const auto index=size_t(pass);if(index>=gpu_active_tokens_.size())return;
    if(end){gpu_timestamps_.end(command,gpu_active_tokens_[index],executed);gpu_active_tokens_[index]={};}
    else gpu_active_tokens_[index]=gpu_timestamps_.begin(command,pass,gpu_view_identity_);
}

void VulkanRenderer::record_scene_lighting(VkCommandBuffer command, const SceneRenderData& data,
    const std::array<sentwin::rhi::vulkan::SceneLightingViewBinding, 2>& receivers,
    bool scene_required, bool game_required) {
    using namespace sentwin::rhi::vulkan;
#ifdef SENTWIN_STANDALONE_RENDERER
    const bool neutral_scene_preview = false;
#else
    const bool neutral_scene_preview = !imgui_layer_.scene_lighting_enabled();
#endif
    const bool scene_lit = scene_required && !neutral_scene_preview;
    const bool views_required = scene_lit || game_required;
    const auto lighting = prepare_directional_lighting(data, scene_lit, game_required);
    const auto lifetime = scene_.lifetime_generation();
    ShadowGeometrySnapshot candidates(data, texture_system_);
    const bool directional_recorded = views_required && directional_shadow_system_.enabled() &&
        record_directional_shadow_pass(command, data, lighting.shadow_view, candidates);

    // The same final scene publication feeds admission, depth and both light
    // lists. Holding one snapshot doesn't merge the lights' frusta/face lists.
    const auto lights = project_closing_ ? std::span<const sentwin::scene::LocalLightRenderData>{}
                                        : std::span<const sentwin::scene::LocalLightRenderData>{data.local_lights};
    local_shadow_resources_.update(lights,
        data.extraction_scope, lifetime, project_closing_ ? 0 : data.local_lighting_generation,
        gpu_cache_epoch_, preview_completed_frame_, point_shadow_sampling_supported_);
    const bool local_enabled = views_required && !project_closing_;
    spot_shadow_system_.record(command, current_frame_, data, lifetime, gpu_cache_epoch_,
        local_shadow_resources_, texture_system_, local_enabled, &gpu_timestamps_, &candidates);
    point_shadow_system_.record(command, current_frame_, data, lifetime, gpu_cache_epoch_,
        local_shadow_resources_, texture_system_, local_enabled && point_shadow_sampling_supported_,
        &gpu_timestamps_, &candidates);

    const bool directional_ready = directional_recorded && lighting.shadow_view.valid;
    const auto& directional_map = directional_ready ? directional_shadow_system_.resources() : shadow_fallback();
    auto directional_light = data.directional_light;
    if (directional_ready) directional_light.shadow_resolution = directional_map.resolution;
    const auto uniform = sentwin::scene::build_directional_shadow_uniform(
        lighting.shadow_view, directional_light, lighting.direction,
        directional_ready, directional_map.hardware_compare);
    directional_shadow_main_pass_statistics_ =
        sentwin::scene::directional_shadow_main_pass_statistics(uniform);
    for (const auto& receiver : receivers)
        publish_scene_lighting_view(receiver, data, lighting, uniform, directional_map,
            receiver.view == RenderView::Scene && neutral_scene_preview);
}

bool VulkanRenderer::record_directional_shadow_pass(VkCommandBuffer command_buffer,
    const SceneRenderData& render_data, const sentwin::scene::DirectionalShadowView& view,
    sentwin::rhi::vulkan::ShadowGeometrySnapshot& candidates) {
    fd::Scope profile(fd::Stage::Shadow);
    auto* depth_pass = directional_shadow_system_.depth_pass();
    if (depth_pass == nullptr) return false;
    sentwin::rhi::vulkan::GpuTimestampScope timestamp(&gpu_timestamps_,command_buffer,fd::GpuPass::DirectionalShadow,
        {fd::GpuView::Shared,std::hash<GameObjectId>{}(render_data.directional_light.game_object_id),render_data.lighting_generation,render_data.shadow_settings_generation,0,
            directional_shadow_system_.resources().resolution,directional_shadow_system_.resources().resolution});
    const auto result = sentwin::rhi::vulkan::record_directional_shadow_geometry(
        *depth_pass,command_buffer,current_frame_,render_data,view,
        directional_shadow_system_.resources(),texture_system_,&candidates);
    timestamp.finish(result.success);
    if(directional_shadow_diagnostic_scope_!=render_data.extraction_scope){directional_shadow_diagnostic_scope_=render_data.extraction_scope;directional_shadow_diagnostic_.clear();}
    if(result.diagnostic!=directional_shadow_diagnostic_){
        directional_shadow_diagnostic_=result.diagnostic;
        if(!result.diagnostic.empty())SENTWIN_WARN("Directional shadow fallback: {}",result.diagnostic);
        else SENTWIN_TRACE("Directional shadow fallback cleared");
    }
    if (!result.success) {
        SENTWIN_TRACE("Shadow Depth Pass skipped: {}", result.diagnostic);
        return false;
    }
    directional_shadow_system_.mark_used(current_frame_, gpu_cache_epoch_);
    return true;
}

void VulkanRenderer::record_view_render_statistics(
    bool scene_required,
    bool game_required) {
    if (!Log::render_statistics_enabled()) return;
    auto& statistics = view_render_statistics_;
    ++statistics.frames;
    switch (sentwin::rhi::vulkan::classify_view_render_mode(
        scene_required, game_required)) {
    case sentwin::rhi::vulkan::ViewRenderMode::SceneOnly:
        ++statistics.scene_only;
        break;
    case sentwin::rhi::vulkan::ViewRenderMode::GameOnly:
        ++statistics.game_only;
        break;
    case sentwin::rhi::vulkan::ViewRenderMode::DualView:
        ++statistics.dual_view;
        break;
    case sentwin::rhi::vulkan::ViewRenderMode::HiddenView:
        ++statistics.hidden_view;
        break;
    }
    if (scene_required) ++statistics.scene_draw_list_builds;
    if (game_required) ++statistics.game_draw_list_builds;
    if (statistics.frames < 120) return;
    SENTWIN_INFO(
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

#ifndef SENTWIN_STANDALONE_RENDERER
sentwin::rhi::vulkan::RecordedViewDisplay VulkanRenderer::record_scene_view_pass(
    VkCommandBuffer command_buffer, const SceneRenderData& data,
    const sentwin::rhi::vulkan::SceneLightingViewBinding& receiver) {
    gpu_view_identity_={fd::GpuView::Scene,0,scene_.lifetime_generation(),data.camera_generation,UINT32_MAX,scene_targets_.current().hdr.extent().width,scene_targets_.current().hdr.extent().height};
    sentwin::rhi::vulkan::GpuTimestampScope timestamp(&gpu_timestamps_,command_buffer,fd::GpuPass::SceneView,gpu_view_identity_);
    return record_main_view(command_buffer, data, receiver,
        {.required=true, .has_camera=true,
         .grid=imgui_layer_.editor_grid_visible() && procedural_grid_pipeline_ != VK_NULL_HANDLE,
         .selection=true},
        std::max(imgui_layer_.editor_grid_base_size(), 0.1f));
}

#endif
sentwin::rhi::vulkan::RecordedViewDisplay VulkanRenderer::record_game_view_pass(
    VkCommandBuffer command_buffer, const SceneRenderData& data,
    const sentwin::rhi::vulkan::SceneLightingViewBinding& receiver) {
    const auto extent = game_targets_.extent();
    gpu_view_identity_={fd::GpuView::Game,0,scene_.lifetime_generation(),data.camera_generation,UINT32_MAX,extent.width,extent.height};
    sentwin::rhi::vulkan::GpuTimestampScope timestamp(&gpu_timestamps_,command_buffer,fd::GpuPass::GameView,gpu_view_identity_);
    scene_.set_runtime_ui_text_geometry({},sentwin::runtime::ui::UiCanvasRenderMode::WorldSpace);
    // Screen Overlay is camera-independent. The no-camera branch establishes
    // new color before it runs; nothing consumes the old view's HDR history.
    const bool has_outline = scene_.runtime_outline().object.valid();
    if (has_outline && !game_outline_.ready() && !game_outline_unavailable_) {
        try {
            game_outline_.initialize(context_, game_targets_.current().display, descriptor_set_layout_,
                texture_system_.descriptor_set_layout(), editor_runtime_context_.shader_root);
        } catch (const std::exception& error) {
            game_outline_.cleanup();
            game_outline_unavailable_ = true;
            SENTWIN_WARN("Runtime outline unavailable: {}", error.what());
        }
    }
    return record_main_view(command_buffer, data, receiver,
        {.required=true, .has_camera=data.camera.game_object_id.valid(),
         .selection=has_outline && game_outline_.ready(), .overlay=true});
}

void VulkanRenderer::submit_runtime_ui_solid_rect(
    sentwin::runtime::ui::UiSolidRectVisual visual) {
    if (!project_closing_ && !shutting_down_)
        runtime_ui_visuals_.push_back(std::move(visual));
}

void VulkanRenderer::initialize_world_ui_passes() {
    for (auto& pass : world_ui_render_passes_) {
        std::string error;
        if (!pass.initialize(context_->physical_device(),context_->device(),game_targets_.current().display.load_render_pass(),
            editor_runtime_context_.shader_root,&error,texture_system_.descriptor_set_layout(),{true}))
            SENTWIN_WARN("World UI render pass unavailable: {}",error);
    }
}

void VulkanRenderer::record_runtime_ui_pass(VkCommandBuffer command_buffer, sentwin::rhi::vulkan::RenderView view,
    const VulkanOffscreenRenderTarget& target,
    const sentwin::rhi::vulkan::RuntimeUIWorldView* world_view) {
    using namespace sentwin::runtime::ui;
    const bool world = world_view != nullptr;
    if (world && std::ranges::none_of(scene_.game_objects(), [](const auto& object) {
        const auto* canvas = object ? object->template component<UICanvasComponent>() : nullptr;
        return canvas && canvas->data().enabled && canvas->data().render_mode == UiCanvasRenderMode::WorldSpace;
    })) { world_ui_layout_.invalidate(); world_ui_text_cache_.clear(); return; }
    const auto view_index = view == sentwin::rhi::vulkan::RenderView::Game ? 1u : 0u;
    auto& ui_pass = world ? world_ui_render_passes_[view_index] : runtime_ui_render_pass_;
    auto& layout_system = world ? world_ui_layout_ : runtime_ui_layout_;
    auto& text_cache = world ? world_ui_text_cache_ : runtime_ui_text_cache_;
    std::vector<UiSolidRectVisual> visuals;
    if (!world) { visuals = std::move(runtime_ui_visuals_); runtime_ui_visuals_.clear(); }
    auto scene_images = capture_scene_ui_image_visuals(
        scene_, scene_.runtime_ui_button_presentation());
    visuals.insert(visuals.end(), scene_images.begin(), scene_images.end());
    auto texts = capture_scene_ui_text_visuals(scene_);
    std::vector<sentwin::runtime::ui::UiTextEditGeometry> text_geometry;
    const auto extent = target.extent();
    if (!ui_pass.ready() || extent.width == 0 || extent.height == 0) {
        report_runtime_ui_diagnostics(UiRenderStage::PassUnavailable); return;
    }
    if (visuals.empty() && texts.empty() && !runtime_ui_validation_visual_) {
        report_runtime_ui_diagnostics(UiRenderStage::NoGraphics); return;
    }
    const auto snapshot = capture_scene_ui_layout_snapshot(scene_,
        project_context_.project_uuid, scene_.runtime_scene_uuid().empty() ? "active-scene" : scene_.runtime_scene_uuid(),
        scene_.lifetime_generation());
    const auto layout_result = layout_system.update(snapshot,
        {static_cast<float>(extent.width), static_cast<float>(extent.height)}, 1,
        world ? UiLayoutCollection::WorldOnly : UiLayoutCollection::OverlayOutput);
    if (layout_result.status != UiLayoutUpdateStatus::Ready) {
        report_runtime_ui_diagnostics(UiRenderStage::LayoutRejected); return;
    }
    std::vector<sentwin::rhi::vulkan::RuntimeUIWorldCanvasDraw> world_draws;
    if (world) {
        std::erase_if(world_ui_failures_,[&](const auto& entry) {
            return entry.second.first!=scene_.lifetime_generation() || !scene_.game_object(entry.first);
        });
        const UiScope scope{project_context_.project_uuid, sentwin::runtime::SceneIdentity{scene_.runtime_scene_uuid().empty() ? "active-scene" : scene_.runtime_scene_uuid()},
            sentwin::runtime::AuthoringScopeGeneration{scene_.lifetime_generation()},
            sentwin::runtime::PlaySessionGeneration{scene_.play_session_generation()},
            sentwin::runtime::RuntimeEpoch{scene_.runtime_epoch()}};
        for (const auto& object : scene_.game_objects()) {
            const auto* canvas = object ? object->component<UICanvasComponent>() : nullptr;
            if (!canvas || canvas->data().render_mode != UiCanvasRenderMode::WorldSpace) continue;
            const auto geometry = capture_scene_world_canvas(scene_,scope,object->id(),layout_result.layout_generation);
            if (!geometry) {
                const char* reason="Invalid Canvas data or Scope";
                switch(geometry.status) {
                case UiCanvasGeometryStatus::UnsupportedNesting: reason="Nested World Canvas is unsupported";break;
                case UiCanvasGeometryStatus::TransformNotPublished: reason="Transform has not been published";break;
                case UiCanvasGeometryStatus::InvalidMatrix: reason="Transform is nonfinite or non-affine";break;
                case UiCanvasGeometryStatus::SingularMatrix: reason="Transform is singular or ill-conditioned (including zero scale)";break;
                case UiCanvasGeometryStatus::Unrepresentable: reason="World geometry cannot be represented with finite precision";break;
                case UiCanvasGeometryStatus::TargetMissing: reason="Canvas requires a valid Transform and hierarchy";break;
                default:break;
                }
                const auto previous=world_ui_failures_.find(object->id());
                if(previous==world_ui_failures_.end() || previous->second.second!=reason) {
                    SENTWIN_WARN("World Canvas {} unavailable: {}",object->id().value(),reason);
                    world_ui_failures_[object->id()]={scene_.lifetime_generation(),reason};
                }
                continue;
            }
            world_ui_failures_.erase(object->id());
            if (!geometry.value->visible) continue;
            const auto& g = *geometry.value;
            if (glm::dot(g.plane.normal,world_view->position)+g.plane.offset <= 1e-6f) continue;
            const auto center = world_view->view * glm::vec4(glm::vec3((glm::dvec3(g.bounds.min)+glm::dvec3(g.bounds.max))*.5),1);
            const auto local_to_clip = world_view->view_projection*g.canvas_local_to_world;
            bool finite = std::isfinite(center.z);
            for(int c=0;c<4;++c)for(int r=0;r<4;++r) finite &= std::isfinite(local_to_clip[c][r]);
            if (!finite) continue;
            world_draws.push_back({object->id(),local_to_clip,-center.z});
        }
        if (world_draws.empty()) return;
    }
    auto commands = build_ui_draw_commands(layout_system.entries(), visuals);
    std::vector<sentwin::rhi::vulkan::RuntimeUIImageDraw> image_draws;
    image_draws.reserve(commands.size());
    for (auto command : commands) {
        sentwin::rhi::vulkan::RuntimeUIImageDraw draw;
        draw.command = std::move(command);
        if (draw.command.texture_ref.valid()) {
            const auto binding = texture_system_.request_ui_image(
                draw.command.texture_ref);
            if (binding.state == sentwin::rhi::vulkan::VulkanUiTextureState::Ready &&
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
                    sentwin::rhi::vulkan::VulkanUiTextureState::Missing ||
                binding.state == sentwin::rhi::vulkan::VulkanUiTextureState::Failed) {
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
        world_ui_text_cache_.clear();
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
                entry->type == sentwin::assets::AssetType::Font;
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
        if (changed_font) { runtime_ui_text_cache_.clear(); world_ui_text_cache_.clear(); }
        const auto font_index = [&](const std::string& uuid) -> std::uint32_t {
            if (uuid.empty()) return 0;
            const auto found = runtime_ui_font_assets_.find(uuid);
            return found != runtime_ui_font_assets_.end() && !found->second.missing
                ? found->second.font_index : 0;
        };
        glyphs = text_cache.update(layout_system.entries(),
            texts, *runtime_ui_glyph_atlas_, font_index, &text_geometry);
    }
    if (!world || view_index==1) scene_.set_runtime_ui_text_geometry(std::move(text_geometry),
        world?UiCanvasRenderMode::WorldSpace:UiCanvasRenderMode::ScreenSpaceOverlay);
    if (!world && runtime_ui_validation_visual_) {
        // Opt-in GPU validation probe; not a persistent Scene graphic.
        image_draws.push_back({{{}, {}, {{24.0f, 24.0f}, {128.0f, 64.0f}},
            {{24.0f, 24.0f}, {128.0f, 64.0f}},
            {0.2f, 0.8f, 0.4f, 0.7f}, 0,
            static_cast<std::uint64_t>(image_draws.size()), 0},
            VK_NULL_HANDLE});
    }
    auto ui_identity=gpu_view_identity_;ui_identity.view=view_index?fd::GpuView::Game:fd::GpuView::Scene;
    ui_identity.width=extent.width;ui_identity.height=extent.height;
    sentwin::rhi::vulkan::GpuTimestampScope timestamp(&gpu_timestamps_,command_buffer,world?fd::GpuPass::WorldUI:fd::GpuPass::RuntimeUI,ui_identity);
    const auto draws = ui_pass.record(
        command_buffer, target, image_draws, glyphs,
        runtime_ui_glyph_atlas_.get(), current_frame_,
        runtime_ui_font_atlas_epoch_, world_draws);
    timestamp.finish(draws!=0);
    if (!world) report_runtime_ui_diagnostics(UiRenderStage::Recorded, image_draws.size(), glyphs.size(), draws);
#ifdef SENTWIN_STANDALONE_RENDERER
    player_ui_draw_calls_ += draws;
#endif
    if (!world && runtime_ui_validation_visual_ && draws != 0) {
        SENTWIN_TRACE("Runtime UI validation overlay recorded: Draws={} Width={} Height={}",
            draws, extent.width, extent.height);
        runtime_ui_validation_visual_ = false;
    }
}

void VulkanRenderer::report_runtime_ui_diagnostics(sentwin::runtime::ui::UiRenderStage stage,
    std::size_t images, std::size_t glyphs, std::size_t draws) {
    using namespace sentwin::runtime::ui;
#ifdef SENTWIN_STANDALONE_RENDERER
    const bool enabled = std::getenv("SENTWIN_UI_DIAGNOSTICS") != nullptr;
#else
    const bool enabled = imgui_layer_.ui_diagnostics_enabled();
#endif
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (!runtime_ui_diagnostics_throttle_.sample(enabled, seconds)) return;
    UiVisibilityDiagnostics report;
    report.stage = stage;
    const auto extent = game_targets_.current().hdr.extent();
    report.width = extent.width; report.height = extent.height;
    report.target_ready = game_targets_.current().hdr.framebuffer() != VK_NULL_HANDLE;
    report.pass_ready = runtime_ui_render_pass_.ready();
    report.font_ready = runtime_ui_glyph_atlas_ != nullptr;
    report.image_commands = images; report.text_glyphs = glyphs; report.recorded_draws = draws;
    if (stage == UiRenderStage::Recorded) {
        report.image_draws = runtime_ui_render_pass_.last_image_draws();
        report.text_draws = runtime_ui_render_pass_.last_text_draws();
    }
    report = collect_ui_visibility_diagnostics(scene_, runtime_ui_layout_.entries(), report);
    SENTWIN_TRACE("UI.Visibility Stage={} Target={}x{} Ready={} Pass={} Font={} Canvas={} EnabledCanvas={} Rect={}/{} Images={}/{} Text={} Glyphs={} RecordedDraws={}",
        ui_render_stage_name(stage), report.width, report.height, report.target_ready, report.pass_ready,
        report.font_ready, report.canvases, report.enabled_canvases, report.valid_rects, report.rects,
        report.image_commands, report.images, report.texts, report.text_glyphs, report.recorded_draws);
    SENTWIN_TRACE("UI.Visibility ImageDraws={} TextDraws={} (recorded VkCmdDraw; not a presentation/readback assertion)", report.image_draws, report.text_draws);
    for (std::size_t i = 0; i < report.rejected.size(); ++i)
        if (report.rejected[i]) SENTWIN_TRACE("UI.Visibility Rejected={} Count={}",
            ui_visibility_reason_name(static_cast<UiVisibilityReason>(i)), report.rejected[i]);
#ifndef SENTWIN_STANDALONE_RENDERER
    imgui_layer_.set_ui_diagnostics(report);
#endif
}

sentwin::rhi::vulkan::RecordedViewDisplay VulkanRenderer::record_main_view(VkCommandBuffer command_buffer,
    const SceneRenderData& render_data,
    const sentwin::rhi::vulkan::SceneLightingViewBinding& lighting,
    const sentwin::rhi::vulkan::MainViewPassOptions& options, float grid_size) {
    using namespace sentwin::rhi::vulkan;
    const auto view = lighting.view;
    const auto image_index = lighting.image_index;
    const auto descriptor_set = lighting.descriptor_set;
    const bool scene_view = view == RenderView::Scene;
    const auto view_kind = scene_view ? VisibilityViewKind::Scene : VisibilityViewKind::Game;
    const auto& targets = (scene_view ? scene_targets_ : game_targets_).current();
    const auto& pipelines = main_view_pipelines(scene_view);
    auto& hiz = scene_view ? scene_hiz_ : game_hiz_;
    const auto extent = targets.hdr.extent();
    const VkViewport viewport{0, 0, float(extent.width), float(extent.height), 0, 1};
    const VkRect2D scissor{{0, 0}, extent};
    const auto pass_info = [](const VulkanOffscreenRenderTarget& target, bool load) {
        VkRenderPassBeginInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        info.renderPass = load ? target.load_render_pass() : target.render_pass();
        info.framebuffer = target.framebuffer();
        info.renderArea.extent = target.extent();
        return info;
    };
    const auto set_viewport = [&] {
        vkCmdSetViewport(command_buffer, 0, 1, &viewport);
        vkCmdSetScissor(command_buffer, 0, 1, &scissor);
    };
    // These borrows last until the view finishes recording. They do not outlive
    // visibility cache use, nor cross a resize, scene switch or frame boundary.
    struct Geometry {
        const VisibleDrawList& draws;
        RuntimeUIWorldView camera;
        std::optional<Frustum> frustum;
        bool try_hiz;
    };
    const auto ops = MainViewPassOperations{
        .prepare_geometry = [&] {
            if (scene_view) scene_frame_rendered_ = true;
            const float aspect = float(extent.width) / float(extent.height);
            const auto view_matrix = scene_view ? editor_camera_.view_matrix() : render_data.camera.view_matrix();
            const auto projection = scene_view ? editor_camera_.projection_matrix(aspect)
                                               : render_data.camera.projection_matrix(aspect);
            const auto position = scene_view ? editor_camera_.position() : render_data.camera.transform.position;
            const RuntimeUIWorldView camera{projection * view_matrix, view_matrix, position};
            VisibilityView visibility_view;
            visibility_view.enabled = true;
            visibility_view.view_projection = camera.view_projection;
            visibility_view.camera_position = position;
            visibility_view.viewport_width = extent.width;
            visibility_view.viewport_height = extent.height;
            if (fd::state.active) {
                const auto index = lighting.view_index();
                if (diagnostic_camera_initialized_[index] &&
                    diagnostic_view_projection_[index] != visibility_view.view_projection)
                    fd::state.context |= 4;
                diagnostic_view_projection_[index] = visibility_view.view_projection;
                diagnostic_camera_initialized_[index] = true;
            }
            const auto& draws = visibility_system_.build_visible_draw_list(render_data,
                {view_kind, visibility_view, hi_z_requested_, hiz.depth_history_valid(), scene_.content_generation()});
            if (draws.hi_z.invalidate_depth) hiz.invalidate();
            if (draws.hi_z.reset_confirmation)
                model_draw_pass_.reset_hi_z_confirmation(command_buffer, image_index, scene_view);
            const bool try_hiz = draws.hi_z.enabled &&
                model_draw_pass_.occlusion_resources_valid(image_index, scene_view);
            // Bindable layout is required even when no pyramid is built.
            hiz.record_prepare(command_buffer);
            return Geometry{draws, camera, Frustum::from_view_projection(visibility_view.view_projection), try_hiz};
        },
        .build_hiz = [&] {
            const auto pass = scene_view ? fd::GpuPass::SceneHiZ : fd::GpuPass::GameHiZ;
            gpu_pass(command_buffer, pass, false);
            const bool built = hiz.record_build(command_buffer, image_index);
            gpu_pass(command_buffer, pass, true, built);
            return built;
        },
        .begin_hdr = [&](const VulkanOffscreenRenderTarget& hdr, bool has_camera) {
            if (has_camera)
                gpu_pass(command_buffer, scene_view ? fd::GpuPass::SceneBackground : fd::GpuPass::GameBackground, false);
            std::array<VkClearValue, 2> clear{};
            clear[0].color = {{0.34f, 0.36f, 0.38f, 1.0f}};
            clear[1].depthStencil = {1.0f, 0};
            auto begin = pass_info(hdr, false);
            begin.clearValueCount = static_cast<uint32_t>(clear.size());
            begin.pClearValues = clear.data();
            vkCmdBeginRenderPass(command_buffer, &begin, VK_SUBPASS_CONTENTS_INLINE);
            if (has_camera) set_viewport();
        },
        .background = [&](const Geometry& geometry) {
            record_main_view_background(command_buffer, image_index, scene_view, descriptor_set,
                geometry.draws.mesh_renderers);
        },
        .models = [&](const VulkanOffscreenRenderTarget& hdr, const Geometry& geometry, bool hiz_built) {
            gpu_pass(command_buffer, scene_view ? fd::GpuPass::SceneBackground : fd::GpuPass::GameBackground, true);
            const auto pass = scene_view ? fd::GpuPass::SceneModel : fd::GpuPass::GameModel;
            gpu_pass(command_buffer, pass, false);
            const auto result = model_draw_pass_.execute({
                command_buffer, image_index, &geometry.draws, &texture_system_, &visibility_system_, &hiz,
                geometry.frustum, geometry.camera.position, geometry.camera.view_projection,
                hdr.extent(), scene_view, hi_z_requested_, hiz_built, hiz_built,
                geometry.draws.hi_z.enabled && !hiz_built,
                pipeline_layout_, pipelines.opaque, pipelines.double_sided, pipelines.blend, pipelines.blend_double_sided,
                descriptor_set, texture_system_.fallback_handle().bindable_descriptor(), pass_info(hdr, true),
                viewport, scissor,
                [this](const ModelInstance* instance) { mark_model_first_frame(instance); },
                [this, command_buffer](fd::GpuPass step, bool end, bool executed) { gpu_pass(command_buffer, step, end, executed); },
                performance_no_meshlet_, performance_keep_empty_cull_, scene_.material_binding_generation(),
                pipelines.skinned, pipelines.skinned_blend,
                pipelines.mirrored, pipelines.blend_mirrored,
            });
            gpu_pass(command_buffer, pass, true, result.gpu_work_recorded);
            frame_draw_calls_ += result.draw_calls;
            frame_skinned_draw_calls_ += result.skinned_draw_calls;
            if (scene_view) scene_visible_chunks_ += result.visible_chunks;
        },
        .end_hdr = [&] { vkCmdEndRenderPass(command_buffer); },
        .publish_depth = [&] { hiz.mark_depth_history_valid(); },
        .invalidate_depth = [&] { hiz.invalidate(); },
        .display = [&](const VulkanViewDisplaySystem& pass, const VulkanOffscreenRenderTarget& display) {
            ViewDisplayParameters settings{scene_.display_settings().tone_mapping, scene_.display_settings().exposure_ev};
#ifndef SENTWIN_STANDALONE_RENDERER
            if (scene_view && imgui_layer_.scene_exposure_override())
                settings.exposure_ev = *imgui_layer_.scene_exposure_override();
#endif
            GpuTimestampScope timestamp(&gpu_timestamps_,command_buffer,
                scene_view ? fd::GpuPass::SceneDisplay : fd::GpuPass::GameDisplay,gpu_view_identity_);
            pass.record(command_buffer, display, settings);
        },
        .grid = [&](const VulkanOffscreenRenderTarget& display) {
            const auto begin = pass_info(display, true);
            vkCmdBeginRenderPass(command_buffer, &begin, VK_SUBPASS_CONTENTS_INLINE);
            set_viewport();
            const auto pass = scene_view ? fd::GpuPass::SceneGrid : fd::GpuPass::GameGrid;
            gpu_pass(command_buffer, pass, false);
            PushConstantObject constants{};
            constants.material_factors.x = grid_size;
            vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, procedural_grid_pipeline_);
            vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                pipeline_layout_, 0, 1, &descriptor_set, 0, nullptr);
            vkCmdPushConstants(command_buffer, pipeline_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                0, sizeof(constants), &constants);
            vkCmdDraw(command_buffer, 3, 1, 0, 0);
            ++frame_draw_calls_;
            model_draw_pass_.record_primitive_draw("editor:grid", true);
            gpu_pass(command_buffer, pass, true);
            vkCmdEndRenderPass(command_buffer);
        },
        .world_ui = [&](const VulkanOffscreenRenderTarget& display, const Geometry& geometry) {
            record_runtime_ui_pass(command_buffer, view, display, &geometry.camera);
        },
        .finish_visibility = [&] { visibility_system_.end_view(view_kind, true); },
        .selection = [&](const VulkanOffscreenRenderTarget& display, const Geometry& geometry) {
            if (!scene_view) {
                const auto& outline = scene_.runtime_outline();
                frame_draw_calls_ += game_outline_.record(command_buffer, display, geometry.draws,
                    {outline.object}, geometry.camera.view_projection, descriptor_set, texture_system_,
                    {}, outline.color, true, outline.center, outline.half_size);
                return;
            }
#ifndef SENTWIN_STANDALONE_RENDERER
            sentwin::editor::OutlineSelection selected{
                imgui_layer_.selected_game_object_id(), imgui_layer_.selected_model_node_index()};
            if (performance_selection_ && !geometry.draws.chunk_models.empty())
                selected = {geometry.draws.chunk_models.front().game_object_id, UINT32_MAX};
            const uint32_t draws = selection_outline_.record(command_buffer,
                display, geometry.draws, selected, geometry.camera.view_projection, descriptor_set, texture_system_,
                [this, command_buffer](fd::GpuPass pass, bool end) { gpu_pass(command_buffer, pass, end); });
            for (uint32_t draw = 0; draw < draws; ++draw)
                model_draw_pass_.record_selection_highlight_draw();
            frame_draw_calls_ += draws;
#else
            (void)display;
            (void)geometry;
#endif
        },
        .overlay = [&](const VulkanOffscreenRenderTarget& display) {
            record_runtime_ui_pass(command_buffer, view, display);
        },
    };

    if (record_main_view_passes(options, targets, ops) == MainViewOutput::Skipped) return {};
    // Do not hand out the Display merely because its image exists. All SDR
    // layers for this view must be recorded before a host may sample it.
    return targets.display_source();
}

void VulkanRenderer::record_main_view_background(VkCommandBuffer command_buffer, uint32_t image_index,
    bool scene_view, VkDescriptorSet descriptor_set, std::span<const SceneMeshRenderData> meshes) {
    const auto& pipelines = main_view_pipelines(scene_view);
    // The sky is a fullscreen triangle with no vertex buffer. It samples the
    // same camera/light UBO as scene geometry, writes color only, and leaves
    // the cleared depth image untouched for models and Hi-Z.
    vkCmdBindPipeline(
        command_buffer,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        pipelines.sky);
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
        pipelines.opaque);
    VkPipeline bound_pipeline = pipelines.opaque;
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
         meshes) {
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
        ::MaterialAsset fallback;
        fallback.material=renderer->material();
        const auto& authored=renderer->material_ref().asset?*renderer->material_ref().asset:fallback;
        const auto material=resolve_model_material(material_surface_data(authored));
        using namespace sentwin::rhi::vulkan;
        const bool two_sided=material.double_sided;
        const bool mirrored=transform_reverses_winding(push_constant.model);
        const bool blend = material.alpha_mode == sentwin::assets::AlphaMode::Blend;
        auto pipeline = blend ? pipelines.blend : pipelines.opaque;
        if (two_sided) pipeline = blend ? pipelines.blend_double_sided : pipelines.double_sided;
        else if (mirrored) pipeline = blend ? pipelines.blend_mirrored : pipelines.mirrored;
        if(bound_pipeline!=pipeline){vkCmdBindPipeline(command_buffer,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);bound_pipeline=pipeline;}
        auto texture=texture_system_.request_material(model_texture_demand(material));
        if(!texture.valid())texture=texture_system_.fallback_handle();
        const auto descriptor=texture.bindable_descriptor();
        if(bound_texture_descriptor!=descriptor){
            vkCmdBindDescriptorSets(command_buffer,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline_layout_,1,1,&descriptor,0,nullptr);
            bound_texture_descriptor=descriptor;
        }
        push_constant.base_color=material.base_color;
        push_constant.material_factors={material.metallic,material.roughness,material.alpha_cutoff,model_material_flags(material,two_sided)};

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
}

#ifndef SENTWIN_STANDALONE_RENDERER
void VulkanRenderer::record_swapchain_imgui_pass(
    VkCommandBuffer command_buffer,
    uint32_t image_index,
    const sentwin::rhi::vulkan::RecordedViewDisplay& scene,
    const sentwin::rhi::vulkan::RecordedViewDisplay& game) {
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
    imgui_layer_.render(command_buffer, scene, game);
    vkCmdEndRenderPass(command_buffer);
}

#endif

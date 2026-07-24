#include "VulkanRenderer.h"
#include "VulkanBufferUtils.h"
#include "PrimitiveMeshFactory.h"
#include "assets/artifact/ModelArtifact.h"
#include "assets/import/ModelImportService.h"
#include "assets/import/ModelSourceMeta.h"
#include "core/Log.h"
#include "rhi/vulkan/GpuMesh.h"
#include "scene/Frustum.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cmath>
#include <fstream>
#include <limits>
#include <optional>
#include <unordered_map>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace {

constexpr uint32_t kMaximumGpuInstances = 65536;
constexpr uint32_t kMaximumMeshletDrawCommands = 262144;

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

bool meshlet_visible(
    const nexus::rhi::vulkan::GpuMeshChunk::Meshlet& meshlet,
    const glm::mat4& model,
    const glm::vec3& camera_position,
    const Frustum* frustum,
    bool double_sided) {
    const glm::vec3 center =
        glm::vec3(model * glm::vec4(meshlet.center, 1.0f));
    const float scale = std::max({
        glm::length(glm::vec3(model[0])),
        glm::length(glm::vec3(model[1])),
        glm::length(glm::vec3(model[2]))});
    const float radius = meshlet.radius * scale;
    if (frustum) {
        Aabb bounds;
        bounds.expand(center - glm::vec3(radius));
        bounds.expand(center + glm::vec3(radius));
        if (!frustum->intersects(bounds)) return false;
    }
    if (!double_sided && meshlet.cone_cutoff < 1.0f) {
        const glm::vec3 axis = glm::normalize(
            glm::mat3(glm::transpose(glm::inverse(model))) *
            meshlet.cone_axis);
        const glm::vec3 apex =
            glm::vec3(model * glm::vec4(meshlet.cone_apex, 1.0f));
        const glm::vec3 view = apex - camera_position;
        const float length = glm::length(view);
        if (length > 1.0e-5f &&
            glm::dot(view / length, axis) >= meshlet.cone_cutoff)
            return false;
    }
    return true;
}

} // namespace

void VulkanRenderer::init(GLFWwindow* window, VulkanContext* context, VulkanSwapchain* swapchain) {
    window_ = window;
    context_ = context;
    swapchain_ = swapchain;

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
            &upload_queue_error)) {
        throw std::runtime_error(
            "Failed to initialize Vulkan upload queue: " +
            upload_queue_error);
    }
    create_descriptor_set_layout();
    create_texture_resources();
    scene_.create_default_scene(context_->physical_device(), context_->device());
    imgui_layer_.set_scene(&scene_);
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
        offscreen_render_target_.depth_image_view());
    game_hiz_.init(
        context_, game_render_target_.extent(),
        game_render_target_.depth_image_view());
    create_uniform_buffers();
    create_instance_buffers();
    create_indirect_buffers();
    create_occlusion_resources();
    create_descriptor_pool();
    create_descriptor_sets();
    create_graphics_pipeline();
    create_editor_grid();
    create_command_buffers();
    create_sync_objects();
    imgui_layer_.init(window_, context_, swapchain_);
    imgui_layer_.set_scene_texture(
        offscreen_render_target_.sampler(),
        offscreen_render_target_.color_image_view(),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    imgui_layer_.set_game_texture(
        game_render_target_.sampler(),
        game_render_target_.color_image_view(),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void VulkanRenderer::cleanup() {
    VkDevice device = context_->device();
    vkDeviceWaitIdle(device);
    if (gpu_upload_queue_) {
        gpu_upload_queue_->shutdown();
    }
    pending_model_uploads_.clear();
    gpu_upload_queue_.reset();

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
    imgui_layer_.cleanup();
    game_hiz_.cleanup();
    scene_hiz_.cleanup();
    game_render_target_.cleanup();
    offscreen_render_target_.cleanup();
    cleanup_editor_grid();
    cleanup_graphics_pipeline();
    cleanup_texture_resources();
    cleanup_descriptor_pool();
    cleanup_uniform_buffers();
    cleanup_instance_buffers();
    cleanup_occlusion_resources();
    cleanup_indirect_buffers();
    scene_.cleanup();

    if (descriptor_set_layout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device, descriptor_set_layout_, nullptr);
        descriptor_set_layout_ = VK_NULL_HANDLE;
    }
    if (texture_descriptor_set_layout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(
            device, texture_descriptor_set_layout_, nullptr);
        texture_descriptor_set_layout_ = VK_NULL_HANDLE;
    }

    if (command_pool_ != VK_NULL_HANDLE) {
        vkDestroyCommandPool(device, command_pool_, nullptr);
        command_pool_ = VK_NULL_HANDLE;
    }
}

void VulkanRenderer::draw_frame(bool& framebuffer_resized) {
    if (is_drawing_) {
        return;
    }

    DrawingScope drawing_scope(is_drawing_);

    VkDevice device = context_->device();
    VkFence current_fence = in_flight_fences_[current_frame_];
    VkSemaphore image_available_semaphore =
        image_available_semaphores_[current_frame_];

    check_vk(vkWaitForFences(device, 1, &current_fence, VK_TRUE, UINT64_MAX),
        "Failed to wait for in-flight fence");
    process_model_uploads();

    if (framebuffer_resized) {
        framebuffer_resized = false;
        recreate_swapchain();
        return;
    }

    resize_offscreen_render_target_if_needed();
    resize_game_render_target_if_needed();

    uint32_t image_index = 0;
    VkResult acquire_result = vkAcquireNextImageKHR(
        device,
        swapchain_->swapchain(),
        UINT64_MAX,
        image_available_semaphore,
        VK_NULL_HANDLE,
        &image_index);

    if (acquire_result == VK_ERROR_OUT_OF_DATE_KHR) {
        NEXUS_INFO("vkAcquireNextImageKHR returned {}; recreating swapchain",
            vk_result_to_string(acquire_result));
        recreate_swapchain();
        return;
    }

    if (acquire_result == VK_SUBOPTIMAL_KHR) {
        NEXUS_INFO("vkAcquireNextImageKHR returned {}; recreating swapchain",
            vk_result_to_string(acquire_result));
        recreate_swapchain();
        return;
    }

    if (acquire_result != VK_SUCCESS) {
        NEXUS_ERROR("vkAcquireNextImageKHR failed: {}", vk_result_to_string(acquire_result));
        throw std::runtime_error("Failed to acquire Vulkan swapchain image");
    }

    if (images_in_flight_[image_index] != VK_NULL_HANDLE) {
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

    std::optional<glm::vec3> focus_position = imgui_layer_.scene_focus_position();
    const bool scene_camera_input_enabled =
        imgui_layer_.is_scene_viewport_hovered() &&
        !imgui_layer_.is_scene_camera_input_blocked();

    editor_camera_.update(
        window_,
        scene_camera_input_enabled,
        delta_time,
        scene_camera_input_enabled ? imgui_layer_.scene_viewport_mouse_wheel_delta() : 0.0f,
        scene_camera_input_enabled && imgui_layer_.scene_focus_requested(),
        focus_position ? &(*focus_position) : nullptr);

    VkExtent2D scene_extent = offscreen_render_target_.extent();
    float scene_aspect_ratio =
        static_cast<float>(scene_extent.width) / static_cast<float>(scene_extent.height);
    imgui_layer_.set_scene_camera_matrices(
        editor_camera_.view_matrix(),
        editor_camera_.projection_matrix(scene_aspect_ratio));

    update_uniform_buffer(image_index);
    imgui_layer_.begin_frame();
    if (const auto model_path = imgui_layer_.take_pending_model_drop()) {
        instantiate_project_model(*model_path);
    }
    for (const Scene::PendingModelInstance& pending :
         scene_.take_pending_model_instances()) {
        if (!instantiate_artifact_model(
                pending.model_ref,
                pending.transform,
                pending.name)) {
            scene_.mark_model_missing(pending);
        }
    }
    imgui_layer_.end_frame();
    record_command_buffer(command_buffers_[image_index], image_index);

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

    check_vk(vkQueueSubmit(
        context_->graphics_queue(), 1, &submit_info, current_fence),
        "Failed to submit Vulkan draw command buffer");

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

    current_frame_ = (current_frame_ + 1) % kMaxFramesInFlight;
}

bool VulkanRenderer::instantiate_project_model(
    const std::filesystem::path& source_path) {
    const auto total_begin = std::chrono::steady_clock::now();
    nexus::assets::ModelImportService import_service;
    nexus::assets::ModelImportRequest request;
    request.source_path = source_path;
    request.asset_root = "assets";
    nexus::assets::ModelImportServiceResult imported =
        import_service.import_model(request);
    const auto import_end = std::chrono::steady_clock::now();
    if (!imported.success() || !imported.import_result.model) {
        for (const nexus::assets::ImportMessage& message :
             imported.import_result.messages) {
            if (message.severity == nexus::assets::ImportSeverity::Error) {
                NEXUS_ERROR("{}: {}", message.code, message.message);
            }
        }
        NEXUS_ERROR(
            "Cannot instantiate Project model '{}'",
            source_path.string());
        return false;
    }
    nexus::assets::ModelSourceMeta source_meta;
    std::string metadata_error;
    if (!nexus::assets::prepare_model_source_meta(
            imported.project_source_path,
            request.settings,
            imported.import_result,
            source_meta,
            &metadata_error)) {
        NEXUS_ERROR(
            "Cannot resolve stable Model UUIDs from .meta for '{}': {}",
            source_path.string(),
            metadata_error);
        return false;
    }

    auto pending = std::make_unique<PendingModelUpload>();
    pending->create_info.model = imported.import_result.model;
    pending->create_info.materials = imported.import_result.materials;
    pending->create_info.textures = imported.import_result.textures;
    pending->source_label = source_path.string();
    pending->cpu_load_milliseconds =
        std::chrono::duration<double, std::milli>(
            import_end - total_begin).count();
    pending->queued_at = std::chrono::steady_clock::now();
    const auto upload_begin = std::chrono::steady_clock::now();
    uint64_t uploaded_bytes = 0;
    for (const std::shared_ptr<nexus::assets::MeshAsset>& cpu_mesh :
         imported.import_result.meshes) {
        if (!cpu_mesh) continue;
        const auto& streams = cpu_mesh->geometry.vertices;
        uploaded_bytes += streams.positions.size() * sizeof(glm::vec3);
        uploaded_bytes += streams.normals.size() * sizeof(glm::vec3);
        uploaded_bytes += streams.tangents.size() * sizeof(glm::vec4);
        uploaded_bytes += streams.texcoord0.size() * sizeof(glm::vec2);
        uploaded_bytes += streams.texcoord1.size() * sizeof(glm::vec2);
        uploaded_bytes += streams.colors0.size() * sizeof(glm::vec4);
        uploaded_bytes += streams.bone_indices.size() * sizeof(glm::uvec4);
        uploaded_bytes += streams.bone_weights.size() * sizeof(glm::vec4);
        uploaded_bytes +=
            cpu_mesh->geometry.indices.size() * sizeof(uint32_t);
        std::string upload_error;
        auto uploaded =
            std::make_shared<nexus::rhi::vulkan::GpuMesh>();
        if (!uploaded->enqueue_upload(
                context_->physical_device(),
                context_->device(),
                *gpu_upload_queue_,
                *cpu_mesh,
                &upload_error)) {
            NEXUS_ERROR(
                "Cannot queue model Mesh '{}' for Vulkan upload: {}",
                cpu_mesh->name,
                upload_error);
            pending->cancelled = true;
            pending->error = upload_error;
            pending_model_uploads_.push_back(std::move(pending));
            return false;
        }
        pending->create_info.gpu_meshes.emplace(
            cpu_mesh->handle.uuid,
            std::move(uploaded));
    }
    pending->upload_bytes = uploaded_bytes;
    const double queue_milliseconds =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - upload_begin).count();
    pending_model_uploads_.push_back(std::move(pending));
    NEXUS_INFO(
        "Model GPU upload queued [Source]: source='{}', meshes={}, "
        "vertices={}, indices={}, uploadBytes={}, ParseAndConvert={:.2f} ms, "
        "Queue={:.2f} ms",
        source_path.string(),
        imported.import_result.statistics.mesh_count,
        imported.import_result.statistics.vertex_count,
        imported.import_result.statistics.index_count,
        uploaded_bytes,
        std::chrono::duration<double, std::milli>(
            import_end - total_begin).count(),
        queue_milliseconds);
    return true;
}

bool VulkanRenderer::instantiate_artifact_model(
    const AssetHandle& model_ref,
    const Transform& transform,
    const std::string& instance_name) {
    constexpr const char* artifact_root = "Library/Artifacts";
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

    auto model = std::make_shared<nexus::assets::ModelAsset>();
    std::string read_error;
    auto read_begin = std::chrono::steady_clock::now();
    if (!nexus::assets::ModelArtifactReader::read(
            std::filesystem::path(artifact_root) / *model_relative_path,
            *model,
            &read_error)) {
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
    pending->display_name = instance_name;
    pending->source_label = model_ref.uuid;
    pending->model_ref = model_ref;
    pending->restore = true;
    pending->queued_at = std::chrono::steady_clock::now();
    for (const AssetHandle& mesh_ref : model->mesh_refs) {
        const auto relative_path =
            registry.relative_path_for_uuid(mesh_ref.uuid);
        if (!relative_path) {
            NEXUS_ERROR(
                "Missing Asset: type=Mesh uuid='{}' model='{}' fallback=None",
                mesh_ref.uuid,
                instance_name);
            pending->cancelled = true;
            pending->error = "Missing Mesh Artifact uuid='" + mesh_ref.uuid + "'";
            pending_model_uploads_.push_back(std::move(pending));
            return false;
        }
        nexus::assets::MeshAsset cpu_mesh;
        read_begin = std::chrono::steady_clock::now();
        if (!nexus::assets::ModelArtifactReader::read(
                std::filesystem::path(artifact_root) / *relative_path,
                cpu_mesh,
                &read_error)) {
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
        const auto& streams = cpu_mesh.geometry.vertices;
        uploaded_bytes += streams.positions.size() * sizeof(glm::vec3);
        uploaded_bytes += streams.normals.size() * sizeof(glm::vec3);
        uploaded_bytes += streams.tangents.size() * sizeof(glm::vec4);
        uploaded_bytes += streams.texcoord0.size() * sizeof(glm::vec2);
        uploaded_bytes += streams.texcoord1.size() * sizeof(glm::vec2);
        uploaded_bytes += streams.colors0.size() * sizeof(glm::vec4);
        uploaded_bytes += streams.bone_indices.size() * sizeof(glm::uvec4);
        uploaded_bytes += streams.bone_weights.size() * sizeof(glm::vec4);
        uploaded_bytes +=
            cpu_mesh.geometry.indices.size() * sizeof(uint32_t);
        auto uploaded =
            std::make_shared<nexus::rhi::vulkan::GpuMesh>();
        if (!uploaded->enqueue_upload(
                context_->physical_device(),
                context_->device(),
                *gpu_upload_queue_,
                cpu_mesh,
                &read_error)) {
            NEXUS_ERROR(
                "Cannot queue Mesh Artifact uuid='{}' for Vulkan upload: {}",
                mesh_ref.uuid,
                read_error);
            pending->cancelled = true;
            pending->error = read_error;
            pending_model_uploads_.push_back(std::move(pending));
            return false;
        }
        pending->create_info.gpu_meshes.emplace(
            mesh_ref.uuid,
            std::move(uploaded));
    }

    for (const AssetHandle& material_ref : model->material_refs) {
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
    pending->cpu_load_milliseconds = artifact_read_milliseconds;
    pending_model_uploads_.push_back(std::move(pending));
    NEXUS_INFO(
        "Model GPU upload queued [Artifact]: name='{}', uuid='{}', "
        "meshes={}, uploadBytes={}, ArtifactRead={:.2f} ms",
        instance_name,
        model_ref.uuid,
        model->mesh_refs.size(),
        uploaded_bytes,
        artifact_read_milliseconds);
    return true;
}

void VulkanRenderer::process_model_uploads() {
    if (!gpu_upload_queue_) return;
    update_chunk_streaming();
    gpu_upload_queue_->process_frame();

    auto pending = pending_model_uploads_.begin();
    while (pending != pending_model_uploads_.end()) {
        PendingModelUpload& model_upload = **pending;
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
            NEXUS_ERROR(
                "Model asynchronous GPU upload failed: '{}': {}",
                model_upload.source_label,
                failure);
            pending = pending_model_uploads_.erase(pending);
            continue;
        }
        for (const auto& texture : model_upload.create_info.textures) {
            cache_texture(texture);
        }

        std::string create_error;
        ModelInstance* instance = scene_.create_model_instance(
            std::move(model_upload.create_info), &create_error);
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
        NEXUS_INFO(
            "Model Load Baseline [Async GPU]: source='{}', "
            "uploadBytes={}, CpuLoad={:.2f} ms, QueuedToReady={:.2f} ms",
            model_upload.source_label,
            model_upload.upload_bytes,
            model_upload.cpu_load_milliseconds,
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() -
                model_upload.queued_at).count());
        pending = pending_model_uploads_.erase(pending);
    }
}

void VulkanRenderer::update_chunk_streaming() {
    if (!gpu_upload_queue_) return;
    constexpr uint64_t kChunkGpuBudget = 512ull * 1024ull * 1024ull;
    constexpr size_t kMaximumNewChunksPerFrame = 8;
    const VkExtent2D streaming_extent = offscreen_render_target_.extent();
    const float streaming_aspect =
        static_cast<float>(streaming_extent.width) /
        static_cast<float>(streaming_extent.height);
    const Frustum streaming_frustum = Frustum::from_view_projection(
        editor_camera_.projection_matrix(streaming_aspect) *
        editor_camera_.view_matrix());
    const VkExtent2D game_streaming_extent = game_render_target_.extent();
    const float game_streaming_aspect =
        static_cast<float>(game_streaming_extent.width) /
        static_cast<float>(game_streaming_extent.height);
    const CameraObject& game_streaming_camera = scene_.game_camera();
    const Frustum game_streaming_frustum = Frustum::from_view_projection(
        game_streaming_camera.projection_matrix(game_streaming_aspect) *
        game_streaming_camera.view_matrix());
    struct Candidate {
        std::shared_ptr<nexus::rhi::vulkan::GpuMesh> mesh;
        size_t chunk = 0;
        float distance = std::numeric_limits<float>::max();
        uint64_t bytes = 0;
        bool desired = false;
        bool visible = false;
    };
    std::unordered_map<nexus::rhi::vulkan::GpuMesh*, size_t> mesh_offsets;
    std::vector<Candidate> candidates;
    for (const std::unique_ptr<ModelInstance>& instance :
         scene_.model_instances()) {
        if (!instance) continue;
        for (const ModelInstanceNode& node : instance->nodes()) {
            for (const ModelInstanceMeshBinding& binding : node.meshes) {
                if (!binding.gpu_mesh ||
                    !binding.gpu_mesh->uses_chunk_resources()) continue;
                size_t offset = 0;
                const auto found =
                    mesh_offsets.find(binding.gpu_mesh.get());
                if (found == mesh_offsets.end()) {
                    offset = candidates.size();
                    mesh_offsets.emplace(binding.gpu_mesh.get(), offset);
                    for (size_t chunk = 0;
                         chunk < binding.gpu_mesh->chunks().size();
                         ++chunk) {
                        candidates.push_back({
                            binding.gpu_mesh,
                            chunk,
                            std::numeric_limits<float>::max(),
                            binding.gpu_mesh->chunk_gpu_bytes(chunk),
                            false,
                            false,
                        });
                    }
                } else {
                    offset = found->second;
                }
                for (size_t chunk = 0;
                     chunk < binding.gpu_mesh->chunks().size();
                     ++chunk) {
                    const Aabb world_bounds =
                        binding.gpu_mesh->chunks()[chunk].bounds.transformed(
                            node.world_transform);
                    const bool scene_visible =
                        streaming_frustum.intersects(world_bounds);
                    const bool game_visible =
                        game_streaming_frustum.intersects(world_bounds);
                    if (scene_visible || game_visible) {
                        float distance = std::numeric_limits<float>::max();
                        if (scene_visible) {
                            distance = glm::length(
                                world_bounds.center() -
                                editor_camera_.position());
                        }
                        if (game_visible) {
                            distance = std::min(
                                distance,
                                glm::length(
                                    world_bounds.center() -
                                    game_streaming_camera.transform.position));
                        }
                        candidates[offset + chunk].visible = true;
                        candidates[offset + chunk].distance =
                            std::min(
                                candidates[offset + chunk].distance,
                                distance);
                    }
                }
            }
        }
    }
    std::sort(
        candidates.begin(),
        candidates.end(),
        [](const Candidate& left, const Candidate& right) {
            return left.distance < right.distance;
        });
    uint64_t selected_bytes = 0;
    for (Candidate& candidate : candidates) {
        candidate.desired = candidate.visible &&
            (selected_bytes + candidate.bytes <= kChunkGpuBudget ||
             selected_bytes == 0);
        if (candidate.desired) selected_bytes += candidate.bytes;
    }

    size_t new_chunks = 0;
    for (Candidate& candidate : candidates) {
        bool desired = candidate.desired;
        if (desired &&
            !candidate.mesh->chunk_resident(candidate.chunk) &&
            new_chunks >= kMaximumNewChunksPerFrame) {
            continue;
        }
        if (desired && !candidate.mesh->chunk_resident(candidate.chunk))
            ++new_chunks;
        std::string error;
        if (!candidate.mesh->set_chunk_resident(
                candidate.chunk,
                desired,
                context_->physical_device(),
                context_->device(),
                *gpu_upload_queue_,
                &error)) {
            NEXUS_ERROR(
                "Chunk streaming failed: mesh='{}' chunk={}: {}",
                candidate.mesh->name(),
                candidate.chunk,
                error);
        }
    }
}

void VulkanRenderer::recreate_swapchain() {
    NEXUS_INFO("Recreating Vulkan swapchain and dependent renderer resources");

    vkDeviceWaitIdle(context_->device());

    free_command_buffers();
    cleanup_graphics_pipeline();
    cleanup_render_finished_semaphores();
    cleanup_descriptor_pool();
    cleanup_uniform_buffers();
    cleanup_instance_buffers();
    cleanup_occlusion_resources();
    cleanup_indirect_buffers();
    imgui_layer_.clear_scene_texture();
    imgui_layer_.clear_game_texture();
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
    scene_occlusion_history_initialized_ = false;
    game_occlusion_history_initialized_ = false;
    create_uniform_buffers();
    create_instance_buffers();
    create_indirect_buffers();
    create_occlusion_resources();
    create_descriptor_pool();
    create_descriptor_sets();
    create_graphics_pipeline();
    create_command_buffers();
    create_render_finished_semaphores();
    imgui_layer_.on_swapchain_recreated();
    imgui_layer_.set_scene_texture(
        offscreen_render_target_.sampler(),
        offscreen_render_target_.color_image_view(),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    imgui_layer_.set_game_texture(
        game_render_target_.sampler(),
        game_render_target_.color_image_view(),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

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
    image_available_semaphores_.resize(kMaxFramesInFlight);
    in_flight_fences_.resize(kMaxFramesInFlight);
    images_in_flight_.assign(swapchain_->framebuffers().size(), VK_NULL_HANDLE);

    VkSemaphoreCreateInfo semaphore_info{};
    semaphore_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

    VkFenceCreateInfo fence_info{};
    fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    for (uint32_t i = 0; i < kMaxFramesInFlight; ++i) {
        check_vk(vkCreateSemaphore(
            context_->device(), &semaphore_info, nullptr,
            &image_available_semaphores_[i]),
            "Failed to create image available semaphore");
        check_vk(vkCreateFence(
            context_->device(), &fence_info, nullptr, &in_flight_fences_[i]),
            "Failed to create in-flight fence");
    }

    create_render_finished_semaphores();

    NEXUS_INFO("Sync objects created successfully");
}

void VulkanRenderer::create_render_finished_semaphores() {
    render_finished_semaphores_.resize(swapchain_->framebuffers().size());

    VkSemaphoreCreateInfo semaphore_info{};
    semaphore_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

    for (VkSemaphore& semaphore : render_finished_semaphores_) {
        check_vk(vkCreateSemaphore(
            context_->device(),
            &semaphore_info,
            nullptr,
            &semaphore),
            "Failed to create render finished semaphore");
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
    VkDescriptorSetLayoutBinding uniform_layout_binding{};
    uniform_layout_binding.binding = 0;
    uniform_layout_binding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    uniform_layout_binding.descriptorCount = 1;
    uniform_layout_binding.stageFlags =
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layout_info.bindingCount = 1;
    layout_info.pBindings = &uniform_layout_binding;

    check_vk(vkCreateDescriptorSetLayout(
        context_->device(),
        &layout_info,
        nullptr,
        &descriptor_set_layout_),
        "Failed to create Vulkan descriptor set layout");

    VkDescriptorSetLayoutBinding texture_binding{};
    texture_binding.binding = 0;
    texture_binding.descriptorType =
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    texture_binding.descriptorCount = 1;
    texture_binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    layout_info.pBindings = &texture_binding;
    check_vk(vkCreateDescriptorSetLayout(
        context_->device(), &layout_info, nullptr,
        &texture_descriptor_set_layout_),
        "Failed to create texture descriptor set layout");

    NEXUS_INFO("Descriptor set layout created successfully");
}

void VulkanRenderer::create_texture_resources() {
    VkDescriptorPoolSize pool_size{
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4096};
    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.maxSets = 4096;
    pool_info.poolSizeCount = 1;
    pool_info.pPoolSizes = &pool_size;
    check_vk(vkCreateDescriptorPool(
        context_->device(), &pool_info, nullptr,
        &texture_descriptor_pool_),
        "Failed to create texture descriptor pool");

    auto fallback = std::make_shared<nexus::assets::TextureAsset>();
    fallback->handle.uuid = "texture:white";
    fallback->name = "Default White";
    fallback->format = nexus::assets::PixelFormat::Rgba8Srgb;
    fallback->color_space = nexus::assets::ColorSpace::Srgb;
    fallback->usage = nexus::assets::TextureUsage::Color;
    fallback->width = fallback->height = 1;
    fallback->mip_count = 1;
    fallback->data = {
        std::byte{0xff}, std::byte{0xff},
        std::byte{0xff}, std::byte{0xff}};
    fallback->mip_levels.push_back({1, 1, 1, 0, 0, 0, 4});
    if (!cache_texture(fallback)) {
        throw std::runtime_error("Failed to create fallback GPU texture");
    }
    fallback_texture_ = gpu_textures_.at(fallback->handle.uuid);
    fallback_texture_descriptor_ =
        texture_descriptors_.at(fallback->handle.uuid);
}

bool VulkanRenderer::cache_texture(
    const std::shared_ptr<nexus::assets::TextureAsset>& texture) {
    if (!texture || !texture->handle.valid()) return false;
    if (gpu_textures_.contains(texture->handle.uuid)) return true;
    auto gpu_texture =
        std::make_shared<nexus::rhi::vulkan::GpuTexture>();
    std::string error;
    if (!gpu_texture->upload(
            context_->physical_device(), context_->device(), command_pool_,
            context_->graphics_queue(), *texture, &error)) {
        NEXUS_WARN(
            "Texture GPU upload failed: uuid='{}' name='{}': {}; "
            "using white fallback",
            texture->handle.uuid, texture->name, error);
        return false;
    }
    VkDescriptorSetAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocate.descriptorPool = texture_descriptor_pool_;
    allocate.descriptorSetCount = 1;
    allocate.pSetLayouts = &texture_descriptor_set_layout_;
    VkDescriptorSet descriptor = VK_NULL_HANDLE;
    if (vkAllocateDescriptorSets(
            context_->device(), &allocate, &descriptor) != VK_SUCCESS) {
        NEXUS_WARN("Texture descriptor allocation failed: uuid='{}'",
            texture->handle.uuid);
        return false;
    }
    VkDescriptorImageInfo image_info{
        gpu_texture->sampler(), gpu_texture->image_view(),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = descriptor;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image_info;
    vkUpdateDescriptorSets(context_->device(), 1, &write, 0, nullptr);
    gpu_textures_.emplace(texture->handle.uuid, std::move(gpu_texture));
    texture_descriptors_.emplace(texture->handle.uuid, descriptor);
    NEXUS_INFO(
        "GpuTexture uploaded: '{}' {}x{} mips={} bytes={}",
        texture->name, texture->width, texture->height,
        texture->mip_count, texture->data.size());
    return true;
}

VkDescriptorSet VulkanRenderer::texture_descriptor(
    const AssetHandle& texture_ref) const {
    const auto found = texture_descriptors_.find(texture_ref.uuid);
    return found == texture_descriptors_.end()
        ? fallback_texture_descriptor_ : found->second;
}

void VulkanRenderer::cleanup_texture_resources() {
    texture_descriptors_.clear();
    gpu_textures_.clear();
    fallback_texture_.reset();
    fallback_texture_descriptor_ = VK_NULL_HANDLE;
    if (texture_descriptor_pool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(
            context_->device(), texture_descriptor_pool_, nullptr);
        texture_descriptor_pool_ = VK_NULL_HANDLE;
    }
}

void VulkanRenderer::create_graphics_pipeline() {
    std::string vertex_shader_path =
        std::string(NEXUS_SHADER_DIR) + "/mesh.vert.spv";
    std::string fragment_shader_path =
        std::string(NEXUS_SHADER_DIR) + "/mesh.frag.spv";

    std::vector<char> vertex_shader_code = read_file(vertex_shader_path);
    std::vector<char> fragment_shader_code = read_file(fragment_shader_path);

    VkShaderModule vertex_shader_module =
        create_shader_module(vertex_shader_code);
    VkShaderModule fragment_shader_module =
        create_shader_module(fragment_shader_code);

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

    std::array<VkVertexInputAttributeDescription, 14> attribute_descriptions{};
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
    attribute_descriptions[3].offset = offsetof(Vertex, texcoord);
    for (uint32_t column = 0; column < 4; ++column) {
        attribute_descriptions[4 + column] = {
            4 + column,
            1,
            VK_FORMAT_R32G32B32A32_SFLOAT,
            static_cast<uint32_t>(
                offsetof(GpuInstanceData, model) +
                column * sizeof(glm::vec4)),
        };
        attribute_descriptions[8 + column] = {
            8 + column,
            1,
            VK_FORMAT_R32G32B32A32_SFLOAT,
            static_cast<uint32_t>(
                offsetof(GpuInstanceData, normal_matrix) +
                column * sizeof(glm::vec4)),
        };
    }
    attribute_descriptions[12] = {
        12, 1, VK_FORMAT_R32G32B32A32_SFLOAT,
        offsetof(GpuInstanceData, base_color)};
    attribute_descriptions[13] = {
        13, 1, VK_FORMAT_R32G32B32A32_SFLOAT,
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

    VkViewport viewport{};
    viewport.x = 0.0f;
    viewport.y = 0.0f;
    viewport.width = static_cast<float>(offscreen_render_target_.extent().width);
    viewport.height = static_cast<float>(offscreen_render_target_.extent().height);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;

    VkRect2D scissor{};
    scissor.offset = {0, 0};
    scissor.extent = offscreen_render_target_.extent();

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
        descriptor_set_layout_, texture_descriptor_set_layout_};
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

    vkDestroyShaderModule(context_->device(), fragment_shader_module, nullptr);
    vkDestroyShaderModule(context_->device(), vertex_shader_module, nullptr);

    NEXUS_INFO("Graphics pipeline created successfully");
}

void VulkanRenderer::cleanup_graphics_pipeline() {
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

void VulkanRenderer::create_instance_buffers() {
    const size_t count = swapchain_->framebuffers().size();
    instance_buffers_.resize(count, VK_NULL_HANDLE);
    instance_buffer_memories_.resize(count, VK_NULL_HANDLE);
    instance_buffers_mapped_.resize(count, nullptr);
    const VkDeviceSize bytes =
        sizeof(GpuInstanceData) * kMaximumGpuInstances;
    for (size_t index = 0; index < count; ++index) {
        create_vulkan_buffer(
            context_->physical_device(),
            context_->device(),
            bytes,
            VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            instance_buffers_[index],
            instance_buffer_memories_[index]);
        check_vk(
            vkMapMemory(
                context_->device(),
                instance_buffer_memories_[index],
                0,
                bytes,
                0,
                &instance_buffers_mapped_[index]),
            "Failed to map GPU instance buffer");
    }
    NEXUS_INFO(
        "GPU instance buffers created: {} instances per swapchain image",
        kMaximumGpuInstances);
}

void VulkanRenderer::cleanup_instance_buffers() {
    VkDevice device = context_->device();
    for (size_t index = 0; index < instance_buffers_.size(); ++index) {
        if (index < instance_buffers_mapped_.size() &&
            instance_buffers_mapped_[index] != nullptr) {
            vkUnmapMemory(device, instance_buffer_memories_[index]);
        }
        if (instance_buffers_[index] != VK_NULL_HANDLE)
            vkDestroyBuffer(device, instance_buffers_[index], nullptr);
        if (instance_buffer_memories_[index] != VK_NULL_HANDLE)
            vkFreeMemory(device, instance_buffer_memories_[index], nullptr);
    }
    instance_buffers_.clear();
    instance_buffer_memories_.clear();
    instance_buffers_mapped_.clear();
}

void VulkanRenderer::create_indirect_buffers() {
    const size_t count = swapchain_->framebuffers().size();
    indirect_buffers_.resize(count, VK_NULL_HANDLE);
    indirect_buffer_memories_.resize(count, VK_NULL_HANDLE);
    indirect_buffers_mapped_.resize(count, nullptr);
    const VkDeviceSize bytes =
        sizeof(VkDrawIndexedIndirectCommand) *
        kMaximumMeshletDrawCommands;
    for (size_t index = 0; index < count; ++index) {
        create_vulkan_buffer(
            context_->physical_device(), context_->device(), bytes,
            VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            indirect_buffers_[index],
            indirect_buffer_memories_[index]);
        check_vk(vkMapMemory(
            context_->device(), indirect_buffer_memories_[index],
            0, bytes, 0, &indirect_buffers_mapped_[index]),
            "Failed to map Meshlet indirect buffer");
    }
    NEXUS_INFO(
        "Meshlet indirect buffers created: {} commands per frame",
        kMaximumMeshletDrawCommands);
}

void VulkanRenderer::cleanup_indirect_buffers() {
    if (!context_) return;
    const VkDevice device = context_->device();
    for (size_t index = 0; index < indirect_buffers_.size(); ++index) {
        if (index < indirect_buffers_mapped_.size() &&
            indirect_buffers_mapped_[index])
            vkUnmapMemory(device, indirect_buffer_memories_[index]);
        if (indirect_buffers_[index])
            vkDestroyBuffer(device, indirect_buffers_[index], nullptr);
        if (indirect_buffer_memories_[index])
            vkFreeMemory(device, indirect_buffer_memories_[index], nullptr);
    }
    indirect_buffers_.clear();
    indirect_buffer_memories_.clear();
    indirect_buffers_mapped_.clear();
}

void VulkanRenderer::create_occlusion_resources() {
    const size_t count = swapchain_->framebuffers().size();
    occlusion_candidate_buffers_.resize(count, VK_NULL_HANDLE);
    occlusion_candidate_memories_.resize(count, VK_NULL_HANDLE);
    occlusion_candidate_mapped_.resize(count, nullptr);
    occlusion_visibility_buffers_.resize(count, VK_NULL_HANDLE);
    occlusion_visibility_memories_.resize(count, VK_NULL_HANDLE);
    const VkDeviceSize candidate_bytes =
        sizeof(GpuOcclusionCandidate) * kMaximumMeshletDrawCommands;
    for (size_t index = 0; index < count; ++index) {
        create_vulkan_buffer(
            context_->physical_device(), context_->device(),
            candidate_bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            occlusion_candidate_buffers_[index],
            occlusion_candidate_memories_[index]);
        check_vk(vkMapMemory(
            context_->device(), occlusion_candidate_memories_[index],
            0, candidate_bytes, 0,
            &occlusion_candidate_mapped_[index]),
            "Failed to map occlusion candidate buffer");
        create_vulkan_buffer(
            context_->physical_device(), context_->device(),
            sizeof(uint32_t) * kMaximumMeshletDrawCommands,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
            occlusion_visibility_buffers_[index],
            occlusion_visibility_memories_[index]);
    }

    std::array<VkDescriptorSetLayoutBinding, 4> bindings{};
    bindings[0] = {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[1] = {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[2] = {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[3] = {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo layout{};
    layout.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layout.bindingCount = static_cast<uint32_t>(bindings.size());
    layout.pBindings = bindings.data();
    check_vk(vkCreateDescriptorSetLayout(
        context_->device(), &layout, nullptr,
        &occlusion_descriptor_layout_),
        "Failed to create occlusion descriptor layout");
    std::array<VkDescriptorPoolSize, 2> pool_sizes{{
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            static_cast<uint32_t>(count * 2)},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            static_cast<uint32_t>(count * 6)},
    }};
    VkDescriptorPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool.maxSets = static_cast<uint32_t>(count * 2);
    pool.poolSizeCount = static_cast<uint32_t>(pool_sizes.size());
    pool.pPoolSizes = pool_sizes.data();
    check_vk(vkCreateDescriptorPool(
        context_->device(), &pool, nullptr,
        &occlusion_descriptor_pool_),
        "Failed to create occlusion descriptor pool");
    std::vector<VkDescriptorSetLayout> layouts(
        count * 2, occlusion_descriptor_layout_);
    std::vector<VkDescriptorSet> sets(count * 2);
    VkDescriptorSetAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocate.descriptorPool = occlusion_descriptor_pool_;
    allocate.descriptorSetCount = static_cast<uint32_t>(sets.size());
    allocate.pSetLayouts = layouts.data();
    check_vk(vkAllocateDescriptorSets(
        context_->device(), &allocate, sets.data()),
        "Failed to allocate occlusion descriptor sets");
    scene_occlusion_descriptor_sets_.assign(
        sets.begin(), sets.begin() + count);
    game_occlusion_descriptor_sets_.assign(
        sets.begin() + count, sets.end());

    VkPushConstantRange push{
        VK_SHADER_STAGE_COMPUTE_BIT, 0,
        sizeof(OcclusionPushConstants)};
    VkPipelineLayoutCreateInfo pipeline_layout{};
    pipeline_layout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipeline_layout.setLayoutCount = 1;
    pipeline_layout.pSetLayouts = &occlusion_descriptor_layout_;
    pipeline_layout.pushConstantRangeCount = 1;
    pipeline_layout.pPushConstantRanges = &push;
    check_vk(vkCreatePipelineLayout(
        context_->device(), &pipeline_layout, nullptr,
        &occlusion_pipeline_layout_),
        "Failed to create occlusion pipeline layout");
    const std::vector<char> shader = read_file(
        std::string(NEXUS_SHADER_DIR) + "/occlusion_cull.comp.spv");
    const VkShaderModule module = create_shader_module(shader);
    VkComputePipelineCreateInfo pipeline{};
    pipeline.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipeline.stage.sType =
        VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    pipeline.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    pipeline.stage.module = module;
    pipeline.stage.pName = "main";
    pipeline.layout = occlusion_pipeline_layout_;
    check_vk(vkCreateComputePipelines(
        context_->device(), VK_NULL_HANDLE, 1, &pipeline,
        nullptr, &occlusion_pipeline_),
        "Failed to create occlusion compute pipeline");
    vkDestroyShaderModule(context_->device(), module, nullptr);
    update_occlusion_descriptors();
    NEXUS_INFO(
        "GPU Hi-Z occlusion resources created: {} candidates per frame",
        kMaximumMeshletDrawCommands);
}

void VulkanRenderer::update_occlusion_descriptors() {
    if (occlusion_descriptor_pool_ == VK_NULL_HANDLE) return;
    const VkDeviceSize candidate_range =
        sizeof(GpuOcclusionCandidate) * kMaximumMeshletDrawCommands;
    const VkDeviceSize indirect_range =
        sizeof(VkDrawIndexedIndirectCommand) *
        kMaximumMeshletDrawCommands;
    for (size_t index = 0;
         index < scene_occlusion_descriptor_sets_.size();
         ++index) {
        for (uint32_t view = 0; view < 2; ++view) {
            VkDescriptorSet set = view == 0
                ? scene_occlusion_descriptor_sets_[index]
                : game_occlusion_descriptor_sets_[index];
            const auto& hiz = view == 0 ? scene_hiz_ : game_hiz_;
            VkDescriptorImageInfo image{
                hiz.sampler(), hiz.image_view(),
                VK_IMAGE_LAYOUT_GENERAL};
            VkDescriptorBufferInfo candidates{
                occlusion_candidate_buffers_[index], 0, candidate_range};
            VkDescriptorBufferInfo indirect{
                indirect_buffers_[index], 0, indirect_range};
            VkDescriptorBufferInfo visibility{
                occlusion_visibility_buffers_[index], 0,
                sizeof(uint32_t) * kMaximumMeshletDrawCommands};
            std::array<VkWriteDescriptorSet, 4> writes{};
            writes[0] = {
                VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 0, 0,
                1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                &image, nullptr, nullptr};
            writes[1] = {
                VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 1, 0,
                1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                nullptr, &candidates, nullptr};
            writes[2] = {
                VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 2, 0,
                1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                nullptr, &indirect, nullptr};
            writes[3] = {
                VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 3, 0,
                1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                nullptr, &visibility, nullptr};
            vkUpdateDescriptorSets(
                context_->device(), static_cast<uint32_t>(writes.size()),
                writes.data(), 0, nullptr);
        }
    }
}

void VulkanRenderer::cleanup_occlusion_resources() {
    if (!context_) return;
    const VkDevice device = context_->device();
    if (occlusion_pipeline_)
        vkDestroyPipeline(device, occlusion_pipeline_, nullptr);
    if (occlusion_pipeline_layout_)
        vkDestroyPipelineLayout(
            device, occlusion_pipeline_layout_, nullptr);
    if (occlusion_descriptor_pool_)
        vkDestroyDescriptorPool(
            device, occlusion_descriptor_pool_, nullptr);
    if (occlusion_descriptor_layout_)
        vkDestroyDescriptorSetLayout(
            device, occlusion_descriptor_layout_, nullptr);
    for (size_t index = 0;
         index < occlusion_candidate_buffers_.size();
         ++index) {
        if (index < occlusion_candidate_mapped_.size() &&
            occlusion_candidate_mapped_[index])
            vkUnmapMemory(device, occlusion_candidate_memories_[index]);
        if (occlusion_candidate_buffers_[index])
            vkDestroyBuffer(
                device, occlusion_candidate_buffers_[index], nullptr);
        if (occlusion_candidate_memories_[index])
            vkFreeMemory(
                device, occlusion_candidate_memories_[index], nullptr);
        if (occlusion_visibility_buffers_[index])
            vkDestroyBuffer(
                device, occlusion_visibility_buffers_[index], nullptr);
        if (occlusion_visibility_memories_[index])
            vkFreeMemory(
                device, occlusion_visibility_memories_[index], nullptr);
    }
    occlusion_candidate_buffers_.clear();
    occlusion_candidate_memories_.clear();
    occlusion_candidate_mapped_.clear();
    occlusion_visibility_buffers_.clear();
    occlusion_visibility_memories_.clear();
    scene_occlusion_descriptor_sets_.clear();
    game_occlusion_descriptor_sets_.clear();
    occlusion_pipeline_ = VK_NULL_HANDLE;
    occlusion_pipeline_layout_ = VK_NULL_HANDLE;
    occlusion_descriptor_pool_ = VK_NULL_HANDLE;
    occlusion_descriptor_layout_ = VK_NULL_HANDLE;
}

void VulkanRenderer::create_descriptor_pool() {
    VkDescriptorPoolSize pool_size{};
    pool_size.type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    pool_size.descriptorCount =
        static_cast<uint32_t>(swapchain_->framebuffers().size() * 2);

    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.poolSizeCount = 1;
    pool_info.pPoolSizes = &pool_size;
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
    }
}

void VulkanRenderer::update_uniform_buffer(uint32_t image_index) {
    static auto start_time = std::chrono::high_resolution_clock::now();
    auto current_time = std::chrono::high_resolution_clock::now();
    float time = std::chrono::duration<float>(current_time - start_time).count();

    update_camera_uniform_buffers(image_index);

    scene_.update(time);
}

void VulkanRenderer::update_camera_uniform_buffers(uint32_t image_index) {
    const LightObject& directional_light = scene_.directional_light();
    glm::vec3 light_direction = glm::normalize(
        directional_light.transform.rotation * glm::vec3(0.0f, 0.0f, -1.0f));
    glm::vec3 light_color = directional_light.color * directional_light.intensity;

    VkExtent2D scene_extent = offscreen_render_target_.extent();
    float scene_aspect_ratio =
        static_cast<float>(scene_extent.width) / static_cast<float>(scene_extent.height);

    UniformBufferObject scene_ubo{};
    scene_ubo.view = editor_camera_.view_matrix();
    scene_ubo.projection = editor_camera_.projection_matrix(scene_aspect_ratio);
    scene_ubo.light_direction = glm::vec4(light_direction, 0.0f);
    scene_ubo.light_color = glm::vec4(light_color, 1.0f);
    std::memcpy(uniform_buffers_mapped_[image_index], &scene_ubo, sizeof(scene_ubo));

    VkExtent2D game_extent = game_render_target_.extent();
    float game_aspect_ratio =
        static_cast<float>(game_extent.width) / static_cast<float>(game_extent.height);

    const CameraObject& game_camera = scene_.game_camera();
    UniformBufferObject game_ubo{};
    game_ubo.view = game_camera.view_matrix();
    game_ubo.projection = game_camera.projection_matrix(game_aspect_ratio);
    game_ubo.light_direction = glm::vec4(light_direction, 0.0f);
    game_ubo.light_color = glm::vec4(light_color, 1.0f);
    std::memcpy(game_uniform_buffers_mapped_[image_index], &game_ubo, sizeof(game_ubo));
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

void VulkanRenderer::resize_offscreen_render_target_if_needed() {
    ImVec2 viewport_size = imgui_layer_.scene_viewport_size();
    if (viewport_size.x <= 1.0f || viewport_size.y <= 1.0f) {
        return;
    }

    uint32_t width = static_cast<uint32_t>(viewport_size.x);
    uint32_t height = static_cast<uint32_t>(viewport_size.y);
    VkExtent2D current_extent = offscreen_render_target_.extent();

    if (current_extent.width == width && current_extent.height == height) {
        return;
    }

    vkDeviceWaitIdle(context_->device());
    imgui_layer_.clear_scene_texture();
    cleanup_graphics_pipeline();
    offscreen_render_target_.recreate(width, height);
    scene_hiz_.recreate(
        offscreen_render_target_.extent(),
        offscreen_render_target_.depth_image_view());
    scene_occlusion_history_initialized_ = false;
    update_occlusion_descriptors();
    create_graphics_pipeline();
    imgui_layer_.set_scene_texture(
        offscreen_render_target_.sampler(),
        offscreen_render_target_.color_image_view(),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void VulkanRenderer::resize_game_render_target_if_needed() {
    ImVec2 viewport_size = imgui_layer_.game_viewport_size();
    if (viewport_size.x <= 1.0f || viewport_size.y <= 1.0f) {
        return;
    }

    uint32_t width = static_cast<uint32_t>(viewport_size.x);
    uint32_t height = static_cast<uint32_t>(viewport_size.y);
    VkExtent2D current_extent = game_render_target_.extent();

    if (current_extent.width == width && current_extent.height == height) {
        return;
    }

    vkDeviceWaitIdle(context_->device());
    imgui_layer_.clear_game_texture();
    game_render_target_.recreate(width, height);
    game_hiz_.recreate(
        game_render_target_.extent(),
        game_render_target_.depth_image_view());
    game_occlusion_history_initialized_ = false;
    update_occlusion_descriptors();
    imgui_layer_.set_game_texture(
        game_render_target_.sampler(),
        game_render_target_.color_image_view(),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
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

void VulkanRenderer::record_command_buffer(
    VkCommandBuffer command_buffer,
    uint32_t image_index) {
    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;

    check_vk(vkBeginCommandBuffer(command_buffer, &begin_info),
        "Failed to begin recording Vulkan command buffer");

    instance_write_cursor_ = 0;
    indirect_write_cursor_ = 0;
    occlusion_candidate_cursor_ = 0;
    record_scene_view_pass(command_buffer, image_index);
    record_game_view_pass(command_buffer, image_index);
    record_swapchain_imgui_pass(command_buffer, image_index);

    check_vk(vkEndCommandBuffer(command_buffer),
        "Failed to record Vulkan command buffer");
}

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

void VulkanRenderer::record_game_view_pass(
    VkCommandBuffer command_buffer,
    uint32_t image_index) {
    record_scene_objects_pass(
        command_buffer,
        image_index,
        game_render_target_,
        game_descriptor_sets_[image_index],
        false,
        false);
}

void VulkanRenderer::record_scene_objects_pass(
    VkCommandBuffer command_buffer,
    uint32_t image_index,
    VulkanOffscreenRenderTarget& render_target,
    VkDescriptorSet descriptor_set,
    bool scene_view,
    bool draw_editor_grid) {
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
        const CameraObject& camera = scene_.game_camera();
        render_camera_position = camera.transform.position;
        view_projection =
            camera.projection_matrix(aspect) * camera.view_matrix();
    }
    std::optional<Frustum> render_frustum =
        Frustum::from_view_projection(view_projection);
    auto& hiz = scene_view ? scene_hiz_ : game_hiz_;
    glm::vec3& previous_position = scene_view
        ? previous_scene_camera_position_
        : previous_game_camera_position_;
    glm::mat4& previous_view_projection = scene_view
        ? previous_scene_view_projection_
        : previous_game_view_projection_;
    bool& history_initialized = scene_view
        ? scene_occlusion_history_initialized_
        : game_occlusion_history_initialized_;
    uint32_t& disable_frames = scene_view
        ? scene_occlusion_disable_frames_
        : game_occlusion_disable_frames_;
    float maximum_matrix_delta = 0.0f;
    for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 4; ++row)
            maximum_matrix_delta = std::max(
                maximum_matrix_delta,
                std::abs(
                    view_projection[column][row] -
                    previous_view_projection[column][row]));
    const bool rapid_camera_motion =
        history_initialized &&
        (glm::length(render_camera_position - previous_position) > 1.0f ||
         maximum_matrix_delta > 0.35f);
    if (rapid_camera_motion) {
        disable_frames = 2;
        hiz.invalidate();
    }
    const bool occlusion_enabled =
        history_initialized && disable_frames == 0 &&
        hiz.depth_history_valid();
    if (occlusion_enabled) hiz.record_build(command_buffer);
    previous_position = render_camera_position;
    previous_view_projection = view_projection;

    std::array<VkClearValue, 2> clear_values{};
    clear_values[0].color = {
        {0.05f, 0.16f, 0.42f, 1.0f}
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
        fallback_texture_descriptor_;
    vkCmdBindDescriptorSets(
        command_buffer,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        pipeline_layout_,
        1,
        1,
        &bound_texture_descriptor,
        0,
        nullptr);
    const VkDeviceSize instance_offset = 0;
    vkCmdBindVertexBuffers(
        command_buffer,
        1,
        1,
        &instance_buffers_[image_index],
        &instance_offset);

    if (draw_editor_grid && editor_grid_mesh_) {
        PushConstantObject push_constant{};
        push_constant.model = editor_grid_model_matrix(
            editor_camera_.position(),
            imgui_layer_.editor_grid_base_size());
        push_constant.normal_matrix = glm::transpose(glm::inverse(push_constant.model));
        push_constant.base_color = glm::vec4(1.0f);
        push_constant.material_factors = glm::vec4(0.0f, 1.0f, 0.5f, 0.0f);

        vkCmdPushConstants(
            command_buffer,
            pipeline_layout_,
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(PushConstantObject),
            &push_constant);

        editor_grid_mesh_->bind(command_buffer);
        editor_grid_mesh_->draw(command_buffer);
    }

    // Each object gets its own model matrix through push constants.
    for (const RenderObject& object : scene_.render_objects()) {
        if (!object.mesh.asset || object.mesh.asset->vulkan_mesh() == nullptr) {
            continue;
        }

        PushConstantObject push_constant{};
        push_constant.model = object.transform.matrix();
        push_constant.normal_matrix = glm::transpose(glm::inverse(push_constant.model));
        const Material& material = object.material_ref.asset
            ? object.material_ref.asset->material
            : object.material;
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

        VulkanMesh* mesh = object.mesh.asset->vulkan_mesh();
        mesh->bind(command_buffer);
        mesh->draw(command_buffer);
    }

    struct ChunkInstanceBatch {
        std::shared_ptr<nexus::rhi::vulkan::GpuMesh> mesh;
        size_t chunk = 0;
        size_t lod = 0;
        VkPipeline pipeline = VK_NULL_HANDLE;
        VkDescriptorSet texture_descriptor = VK_NULL_HANDLE;
        std::vector<GpuInstanceData> instances;
        uint32_t occlusion_first_command = 0;
        uint32_t occlusion_command_count = 0;
    };
    std::vector<ChunkInstanceBatch> instance_batches;
    std::unordered_map<std::string, size_t> instance_batch_lookup;
    for (const std::unique_ptr<ModelInstance>& instance :
         scene_.model_instances()) {
        if (!instance) continue;
        for (const ModelInstanceNode& node : instance->nodes()) {
            for (const ModelInstanceMeshBinding& binding : node.meshes) {
                if (!binding.gpu_mesh ||
                    !binding.gpu_mesh->valid() ||
                    !binding.gpu_mesh->uses_chunk_resources()) continue;
                const auto& chunks = binding.gpu_mesh->chunks();
                for (size_t chunk_index = 0;
                     chunk_index < chunks.size();
                     ++chunk_index) {
                    if (!binding.gpu_mesh->chunk_resident(chunk_index))
                        continue;
                    const auto& chunk = chunks[chunk_index];
                    const Aabb world_bounds =
                        chunk.bounds.transformed(node.world_transform);
                    if (render_frustum &&
                        !render_frustum->intersects(world_bounds)) continue;
                    const ModelInstanceMaterial& material =
                        instance->material(chunk.material_ref);
                    VkPipeline pipeline = graphics_pipeline_;
                    if (material.alpha_mode ==
                        nexus::assets::AlphaMode::Blend) {
                        pipeline = material.double_sided
                            ? blend_double_sided_pipeline_
                            : blend_pipeline_;
                    } else if (material.double_sided) {
                        pipeline = double_sided_pipeline_;
                    }
                    const float radius = std::max(
                        glm::length(world_bounds.extent()), 0.01f);
                    const float distance = std::max(
                        glm::length(
                            world_bounds.center() -
                            render_camera_position),
                        0.01f);
                    const float local_radius = std::max(
                        glm::length(chunk.bounds.extent()), 0.01f);
                    const float world_scale = radius / local_radius;
                    const float viewport_height =
                        static_cast<float>(render_target.extent().height);
                    size_t lod_level = 0;
                    for (size_t candidate = 1;
                         candidate < chunk.lods.size();
                         ++candidate) {
                        const float projected_error =
                            chunk.lods[candidate].geometric_error *
                            world_scale * viewport_height / distance;
                        if (projected_error <= 2.0f) lod_level = candidate;
                    }
                    const std::string key =
                        std::to_string(reinterpret_cast<uintptr_t>(
                            binding.gpu_mesh.get())) + ":" +
                        std::to_string(chunk_index) + ":" +
                        std::to_string(lod_level) + ":" +
                        chunk.material_ref.uuid + ":" +
                        material.base_color_texture_ref.uuid + ":" +
                        std::to_string(reinterpret_cast<uintptr_t>(pipeline));
                    auto [found, inserted] =
                        instance_batch_lookup.emplace(
                            key, instance_batches.size());
                    if (inserted) {
                        instance_batches.push_back({
                            binding.gpu_mesh,
                            chunk_index,
                            lod_level,
                            pipeline,
                            texture_descriptor(
                                material.base_color_texture_ref),
                            {},
                        });
                    }
                    ChunkInstanceBatch& batch =
                        instance_batches[found->second];
                    const float alpha_mode =
                        static_cast<float>(material.alpha_mode);
                    batch.instances.push_back({
                        node.world_transform,
                        glm::transpose(glm::inverse(node.world_transform)),
                        material.base_color,
                        glm::vec4(
                            material.metallic,
                            material.roughness,
                            material.alpha_cutoff,
                            alpha_mode +
                                (material.double_sided ? 4.0f : 0.0f) +
                                (material.base_color_texture_ref.valid()
                                    ? 16.0f : 0.0f)),
                    });
                }
            }
        }
    }
    if (occlusion_enabled && !instance_batches.empty()) {
        vkCmdEndRenderPass(command_buffer);
        VkMemoryBarrier host_barrier{};
        host_barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        host_barrier.srcAccessMask = VK_ACCESS_HOST_WRITE_BIT;
        host_barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(
            command_buffer, VK_PIPELINE_STAGE_HOST_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0,
            1, &host_barrier, 0, nullptr, 0, nullptr);
        vkCmdBindPipeline(
            command_buffer, VK_PIPELINE_BIND_POINT_COMPUTE,
            occlusion_pipeline_);
        const VkDescriptorSet occlusion_set = scene_view
            ? scene_occlusion_descriptor_sets_[image_index]
            : game_occlusion_descriptor_sets_[image_index];
        vkCmdBindDescriptorSets(
            command_buffer, VK_PIPELINE_BIND_POINT_COMPUTE,
            occlusion_pipeline_layout_, 0, 1, &occlusion_set,
            0, nullptr);
        uint32_t simulated_instance_cursor = instance_write_cursor_;
        auto* candidates = static_cast<GpuOcclusionCandidate*>(
            occlusion_candidate_mapped_[image_index]);
        for (ChunkInstanceBatch& batch : instance_batches) {
            const uint32_t available =
                kMaximumGpuInstances - simulated_instance_cursor;
            const uint32_t instance_count = std::min<uint32_t>(
                available,
                static_cast<uint32_t>(batch.instances.size()));
            if (instance_count == 0) continue;
            const auto& chunk = batch.mesh->chunks()[batch.chunk];
            if (batch.lod >= chunk.lods.size() ||
                chunk.lods[batch.lod].meshlets.empty()) {
                simulated_instance_cursor += instance_count;
                continue;
            }
            const auto& meshlets = chunk.lods[batch.lod].meshlets;
            const uint32_t candidate_first = occlusion_candidate_cursor_;
            const uint32_t command_first = indirect_write_cursor_;
            for (const auto& meshlet : meshlets) {
                if (occlusion_candidate_cursor_ >=
                        kMaximumMeshletDrawCommands ||
                    indirect_write_cursor_ >=
                        kMaximumMeshletDrawCommands)
                    break;
                glm::vec3 minimum(
                    std::numeric_limits<float>::max());
                glm::vec3 maximum(
                    -std::numeric_limits<float>::max());
                bool cpu_visible = false;
                for (uint32_t index = 0;
                     index < instance_count;
                     ++index) {
                    const glm::mat4& model =
                        batch.instances[index].model;
                    if (!meshlet_visible(
                            meshlet, model,
                            render_camera_position,
                            render_frustum ? &*render_frustum : nullptr,
                            batch.pipeline == double_sided_pipeline_ ||
                                batch.pipeline ==
                                    blend_double_sided_pipeline_))
                        continue;
                    cpu_visible = true;
                    const glm::vec3 center = glm::vec3(
                        model * glm::vec4(meshlet.center, 1.0f));
                    const float scale = std::max({
                        glm::length(glm::vec3(model[0])),
                        glm::length(glm::vec3(model[1])),
                        glm::length(glm::vec3(model[2]))});
                    const float radius = meshlet.radius * scale;
                    minimum = glm::min(
                        minimum, center - glm::vec3(radius));
                    maximum = glm::max(
                        maximum, center + glm::vec3(radius));
                }
                if (!cpu_visible) continue;
                const glm::vec3 center = (minimum + maximum) * 0.5f;
                const float radius =
                    glm::length(maximum - center);
                candidates[occlusion_candidate_cursor_++] = {
                    glm::vec4(center, radius),
                    glm::uvec4(
                        meshlet.index_count,
                        instance_count,
                        meshlet.first_index,
                        0),
                    glm::uvec4(
                        simulated_instance_cursor, 0, 0, 0),
                };
                ++indirect_write_cursor_;
            }
            const uint32_t candidate_count =
                occlusion_candidate_cursor_ - candidate_first;
            if (candidate_count > 0) {
                batch.occlusion_first_command = command_first;
                batch.occlusion_command_count = candidate_count;
                OcclusionPushConstants constants{
                    view_projection,
                    glm::uvec4(
                        candidate_first,
                        command_first,
                        candidate_count,
                        hiz.mip_count()),
                    glm::vec4(
                        render_target.extent().width,
                        render_target.extent().height,
                        0.0015f,
                        0.0f),
                };
                vkCmdPushConstants(
                    command_buffer, occlusion_pipeline_layout_,
                    VK_SHADER_STAGE_COMPUTE_BIT, 0,
                    sizeof(constants), &constants);
                vkCmdDispatch(
                    command_buffer, (candidate_count + 63) / 64, 1, 1);
            }
            simulated_instance_cursor += instance_count;
        }
        VkMemoryBarrier indirect_barrier{};
        indirect_barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        indirect_barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        indirect_barrier.dstAccessMask =
            VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
        vkCmdPipelineBarrier(
            command_buffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT, 0,
            1, &indirect_barrier, 0, nullptr, 0, nullptr);

        render_pass_info.renderPass =
            render_target.load_render_pass();
        render_pass_info.clearValueCount = 0;
        render_pass_info.pClearValues = nullptr;
        vkCmdBeginRenderPass(
            command_buffer, &render_pass_info,
            VK_SUBPASS_CONTENTS_INLINE);
        vkCmdSetViewport(command_buffer, 0, 1, &viewport);
        vkCmdSetScissor(command_buffer, 0, 1, &scissor);
        vkCmdBindPipeline(
            command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            graphics_pipeline_);
        bound_pipeline = graphics_pipeline_;
        vkCmdBindDescriptorSets(
            command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            pipeline_layout_, 0, 1, &descriptor_set, 0, nullptr);
        bound_texture_descriptor = fallback_texture_descriptor_;
        vkCmdBindDescriptorSets(
            command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            pipeline_layout_, 1, 1, &bound_texture_descriptor,
            0, nullptr);
        vkCmdBindVertexBuffers(
            command_buffer, 1, 1,
            &instance_buffers_[image_index], &instance_offset);
    }

    for (ChunkInstanceBatch& batch : instance_batches) {
        if (batch.instances.empty()) continue;
        const uint32_t available =
            kMaximumGpuInstances - instance_write_cursor_;
        const uint32_t instance_count = std::min<uint32_t>(
            available,
            static_cast<uint32_t>(batch.instances.size()));
        if (bound_pipeline != batch.pipeline) {
            vkCmdBindPipeline(
                command_buffer,
                VK_PIPELINE_BIND_POINT_GRAPHICS,
                batch.pipeline);
            bound_pipeline = batch.pipeline;
        }
        if (bound_texture_descriptor != batch.texture_descriptor) {
            vkCmdBindDescriptorSets(
                command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                pipeline_layout_, 1, 1, &batch.texture_descriptor,
                0, nullptr);
            bound_texture_descriptor = batch.texture_descriptor;
        }
        if (instance_count > 0) {
            auto* destination = static_cast<GpuInstanceData*>(
                instance_buffers_mapped_[image_index]) +
                instance_write_cursor_;
            std::memcpy(
                destination,
                batch.instances.data(),
                instance_count * sizeof(GpuInstanceData));
            PushConstantObject push_constant{};
            push_constant.material_factors.w = 8.0f;
            vkCmdPushConstants(
                command_buffer,
                pipeline_layout_,
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                0,
                sizeof(PushConstantObject),
                &push_constant);
            batch.mesh->bind_chunk(command_buffer, batch.chunk);
            const auto& gpu_chunk =
                batch.mesh->chunks()[batch.chunk];
            const auto* gpu_lod =
                batch.lod < gpu_chunk.lods.size()
                ? &gpu_chunk.lods[batch.lod] : nullptr;
            if (batch.occlusion_command_count > 0) {
                vkCmdDrawIndexedIndirect(
                    command_buffer,
                    indirect_buffers_[image_index],
                    sizeof(VkDrawIndexedIndirectCommand) *
                        batch.occlusion_first_command,
                    batch.occlusion_command_count,
                    sizeof(VkDrawIndexedIndirectCommand));
            } else if (gpu_lod && !gpu_lod->meshlets.empty() &&
                indirect_write_cursor_ < kMaximumMeshletDrawCommands) {
                const uint32_t first_command = indirect_write_cursor_;
                auto* commands =
                    static_cast<VkDrawIndexedIndirectCommand*>(
                        indirect_buffers_mapped_[image_index]);
                for (const auto& meshlet : gpu_lod->meshlets) {
                    bool visible = false;
                    for (uint32_t instance_index = 0;
                         instance_index < instance_count;
                         ++instance_index) {
                        if (meshlet_visible(
                                meshlet,
                                batch.instances[instance_index].model,
                                render_camera_position,
                                render_frustum
                                    ? &*render_frustum : nullptr,
                                batch.pipeline == double_sided_pipeline_ ||
                                    batch.pipeline ==
                                        blend_double_sided_pipeline_)) {
                            visible = true;
                            break;
                        }
                    }
                    if (!visible) continue;
                    if (indirect_write_cursor_ >=
                        kMaximumMeshletDrawCommands) break;
                    commands[indirect_write_cursor_++] = {
                        meshlet.index_count,
                        instance_count,
                        meshlet.first_index,
                        0,
                        instance_write_cursor_,
                    };
                }
                const uint32_t command_count =
                    indirect_write_cursor_ - first_command;
                if (command_count > 0) {
                    vkCmdDrawIndexedIndirect(
                        command_buffer,
                        indirect_buffers_[image_index],
                        sizeof(VkDrawIndexedIndirectCommand) *
                            first_command,
                        command_count,
                        sizeof(VkDrawIndexedIndirectCommand));
                }
            } else {
                batch.mesh->draw_chunk_instanced(
                    command_buffer,
                    batch.chunk,
                    batch.lod,
                    instance_count,
                    instance_write_cursor_);
            }
            instance_write_cursor_ += instance_count;
        }
        for (size_t index = instance_count;
             index < batch.instances.size();
             ++index) {
            const GpuInstanceData& source = batch.instances[index];
            PushConstantObject push_constant{};
            push_constant.model = source.model;
            push_constant.normal_matrix = source.normal_matrix;
            push_constant.base_color = source.base_color;
            push_constant.material_factors = source.material_factors;
            vkCmdPushConstants(
                command_buffer,
                pipeline_layout_,
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                0,
                sizeof(PushConstantObject),
                &push_constant);
            batch.mesh->bind_chunk(command_buffer, batch.chunk);
            batch.mesh->draw_chunk(
                command_buffer, batch.chunk, batch.lod);
        }
    }

    // Imported models retain their ModelNode hierarchy. Non-chunk legacy
    // meshes keep the direct draw path; Chunk meshes were submitted above.
    // instance nodes without converting them into flat Scene RenderObjects.
    for (const std::unique_ptr<ModelInstance>& instance : scene_.model_instances()) {
        if (!instance) continue;
        for (const ModelInstanceNode& node : instance->nodes()) {
            if (node.meshes.empty()) continue;
            for (const ModelInstanceMeshBinding& binding : node.meshes) {
                if (!binding.gpu_mesh || !binding.gpu_mesh->valid()) continue;
                if (binding.gpu_mesh->uses_chunk_resources()) {
                    continue;
                }
                binding.gpu_mesh->bind(command_buffer);
                const auto& submeshes = binding.gpu_mesh->submeshes();
                for (size_t submesh_index = 0;
                     submesh_index < submeshes.size();
                     ++submesh_index) {
                    const ModelInstanceMaterial& material =
                        instance->material(
                            submeshes[submesh_index].material_ref);
                    const bool alpha_blend =
                        material.alpha_mode == nexus::assets::AlphaMode::Blend;
                    VkPipeline material_pipeline = graphics_pipeline_;
                    if (alpha_blend) {
                        material_pipeline = material.double_sided
                            ? blend_double_sided_pipeline_
                            : blend_pipeline_;
                    } else if (material.double_sided) {
                        material_pipeline = double_sided_pipeline_;
                    }
                    if (bound_pipeline != material_pipeline) {
                        vkCmdBindPipeline(
                            command_buffer,
                            VK_PIPELINE_BIND_POINT_GRAPHICS,
                            material_pipeline);
                        bound_pipeline = material_pipeline;
                    }
                    const VkDescriptorSet material_texture_descriptor =
                        texture_descriptor(
                            material.base_color_texture_ref);
                    if (bound_texture_descriptor !=
                        material_texture_descriptor) {
                        vkCmdBindDescriptorSets(
                            command_buffer,
                            VK_PIPELINE_BIND_POINT_GRAPHICS,
                            pipeline_layout_, 1, 1,
                            &material_texture_descriptor, 0, nullptr);
                        bound_texture_descriptor =
                            material_texture_descriptor;
                    }

                    PushConstantObject push_constant{};
                    push_constant.model = node.world_transform;
                    push_constant.normal_matrix =
                        glm::transpose(glm::inverse(push_constant.model));
                    push_constant.base_color = material.base_color;
                    const float alpha_mode =
                        static_cast<float>(material.alpha_mode);
                    push_constant.material_factors = glm::vec4(
                        material.metallic,
                        material.roughness,
                        material.alpha_cutoff,
                        alpha_mode +
                            (material.double_sided ? 4.0f : 0.0f) +
                            (material.base_color_texture_ref.valid()
                                ? 16.0f : 0.0f));
                    vkCmdPushConstants(
                        command_buffer,
                        pipeline_layout_,
                        VK_SHADER_STAGE_VERTEX_BIT |
                            VK_SHADER_STAGE_FRAGMENT_BIT,
                        0,
                        sizeof(PushConstantObject),
                        &push_constant);
                    binding.gpu_mesh->draw_submesh(command_buffer, submesh_index);
                }
            }
        }
    }

    vkCmdEndRenderPass(command_buffer);
    hiz.mark_depth_history_valid();
    history_initialized = true;
    if (disable_frames > 0) --disable_frames;
}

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

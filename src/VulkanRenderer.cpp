#include "VulkanRenderer.h"
#include "VulkanBufferUtils.h"
#include "PrimitiveMeshFactory.h"
#include "core/Log.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cmath>
#include <fstream>
#include <optional>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace {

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

} // namespace

void VulkanRenderer::init(GLFWwindow* window, VulkanContext* context, VulkanSwapchain* swapchain) {
    window_ = window;
    context_ = context;
    swapchain_ = swapchain;

    create_command_pool();
    create_descriptor_set_layout();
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
    create_uniform_buffers();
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
    game_render_target_.cleanup();
    offscreen_render_target_.cleanup();
    cleanup_editor_grid();
    cleanup_graphics_pipeline();
    cleanup_descriptor_pool();
    cleanup_uniform_buffers();
    scene_.cleanup();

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

void VulkanRenderer::recreate_swapchain() {
    NEXUS_INFO("Recreating Vulkan swapchain and dependent renderer resources");

    vkDeviceWaitIdle(context_->device());

    free_command_buffers();
    cleanup_graphics_pipeline();
    cleanup_render_finished_semaphores();
    cleanup_descriptor_pool();
    cleanup_uniform_buffers();
    imgui_layer_.clear_scene_texture();
    imgui_layer_.clear_game_texture();
    swapchain_->recreate();
    offscreen_render_target_.recreate(
        swapchain_->extent().width,
        swapchain_->extent().height);
    game_render_target_.recreate(
        swapchain_->extent().width,
        swapchain_->extent().height);
    create_uniform_buffers();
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

    NEXUS_INFO("Descriptor set layout created successfully");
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

    VkVertexInputBindingDescription binding_description{};
    binding_description.binding = 0;
    binding_description.stride = sizeof(Vertex);
    binding_description.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

    VkVertexInputAttributeDescription attribute_descriptions[3]{};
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

    VkPipelineVertexInputStateCreateInfo vertex_input{};
    vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertex_input.vertexBindingDescriptionCount = 1;
    vertex_input.pVertexBindingDescriptions = &binding_description;
    vertex_input.vertexAttributeDescriptionCount = static_cast<uint32_t>(std::size(attribute_descriptions));
    vertex_input.pVertexAttributeDescriptions = attribute_descriptions;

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
    pipeline_layout_info.setLayoutCount = 1;
    pipeline_layout_info.pSetLayouts = &descriptor_set_layout_;

    VkPushConstantRange push_constant_range{};
    push_constant_range.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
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

    check_vk(vkCreateGraphicsPipelines(
        context_->device(),
        VK_NULL_HANDLE,
        1,
        &pipeline_info,
        nullptr,
        &graphics_pipeline_),
        "Failed to create Vulkan graphics pipeline");

    vkDestroyShaderModule(context_->device(), fragment_shader_module, nullptr);
    vkDestroyShaderModule(context_->device(), vertex_shader_module, nullptr);

    NEXUS_INFO("Graphics pipeline created successfully");
}

void VulkanRenderer::cleanup_graphics_pipeline() {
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
        false);
}

void VulkanRenderer::record_scene_objects_pass(
    VkCommandBuffer command_buffer,
    uint32_t image_index,
    VulkanOffscreenRenderTarget& render_target,
    VkDescriptorSet descriptor_set,
    bool draw_editor_grid) {
    (void)image_index;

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
    vkCmdBindDescriptorSets(
        command_buffer,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        pipeline_layout_,
        0,
        1,
        &descriptor_set,
        0,
        nullptr);

    if (draw_editor_grid && editor_grid_mesh_) {
        PushConstantObject push_constant{};
        push_constant.model = editor_grid_model_matrix(
            editor_camera_.position(),
            imgui_layer_.editor_grid_base_size());
        push_constant.normal_matrix = glm::transpose(glm::inverse(push_constant.model));
        push_constant.base_color = glm::vec4(1.0f);

        vkCmdPushConstants(
            command_buffer,
            pipeline_layout_,
            VK_SHADER_STAGE_VERTEX_BIT,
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

        vkCmdPushConstants(
            command_buffer,
            pipeline_layout_,
            VK_SHADER_STAGE_VERTEX_BIT,
            0,
            sizeof(PushConstantObject),
            &push_constant);

        VulkanMesh* mesh = object.mesh.asset->vulkan_mesh();
        mesh->bind(command_buffer);
        mesh->draw(command_buffer);
    }

    vkCmdEndRenderPass(command_buffer);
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

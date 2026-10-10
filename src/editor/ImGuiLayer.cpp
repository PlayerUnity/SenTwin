#include "ImGuiLayer.h"
#include "EditorTheme.h"
#include "EditorI18n.h"

#include "../core/Log.h"
#include "../scene/Scene.h"
#include "../input/GLFWPlatformInputBackend.h"

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#include <ImGuizmo.h>

#include <cstdint>
#include <algorithm>
#include <filesystem>
#include <iterator>
#include <stdexcept>

namespace {

void check_imgui_vk_result(VkResult result) {
    if (result != VK_SUCCESS) {
        NEXUS_ERROR("ImGui Vulkan backend call failed: {}", vk_result_to_string(result));
    }
}

} // namespace

void ImGuiLayer::init(
    GLFWwindow* window,
    VulkanContext* context,
    VulkanSwapchain* swapchain,
    const nexus::core::EditorRuntimeContext& editor_context,
    const nexus::core::ProjectContext& project_context,
    nexus::editor::EditorProjectLifecycle* project_lifecycle) {
    window_ = window;
    context_ = context;
    swapchain_ = swapchain;
    project_context_ = project_context;
    const auto session =
        nexus::editor::EditorSceneSession::load(project_context_);
    session_state_ = session.state;
    nexus::editor::i18n::set_locale(
        session_state_.ui_locale == "en"
            ? nexus::editor::i18n::Locale::English
            : nexus::editor::i18n::Locale::ChineseSimplified);
    if (!session.warning.empty())
        NEXUS_WARN("{}", session.warning);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    context_initialized_ = true;

    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    if (!session_state_.panel_layout.empty())
        ImGui::LoadIniSettingsFromMemory(
            session_state_.panel_layout.data(),
            session_state_.panel_layout.size());

    float content_scale_x = 1.0f;
    float content_scale_y = 1.0f;
    glfwGetWindowContentScale(window_, &content_scale_x, &content_scale_y);
    const float dpi_scale = EditorTheme::sanitize_dpi_scale(
        std::max(content_scale_x, content_scale_y));
    const float editor_font_size = 15.5f * dpi_scale;
    editor_layer_.set_contexts(
        editor_context, project_context, project_lifecycle);
    editor_layer_.set_input_backend(
        nexus::input::GLFWPlatformInputBackend::from_window(window_));
    const std::filesystem::path font_directory = editor_context.font_root;
    const std::filesystem::path regular_path =
        font_directory / "Inter-Regular.otf";
    const std::filesystem::path medium_path =
        font_directory / "Inter-Medium.otf";

    ImFontConfig regular_config{};
    regular_config.SizePixels = editor_font_size;
    regular_config.OversampleH = 3;
    regular_config.OversampleV = 2;
    regular_config.PixelSnapH = false;
    ImFont* regular_font = io.Fonts->AddFontFromFileTTF(
        regular_path.string().c_str(), editor_font_size, &regular_config);
    if (regular_font == nullptr) {
        ImFontConfig fallback_config{};
        fallback_config.SizePixels = editor_font_size;
        regular_font = io.Fonts->AddFontDefault(&fallback_config);
        NEXUS_WARN("Cannot load Inter Regular '{}'; using ImGui default font",
            regular_path.string());
    } else {
        NEXUS_INFO("Editor font loaded: '{}' ({:.1f}px)",
            regular_path.string(), editor_font_size);
    }
    // The editor package may omit a CJK font. On Windows use the installed
    // system font without copying or redistributing it with Nexus.
    std::filesystem::path chinese_fallback =
        font_directory / "NotoSansSC-Regular.otf";
#ifdef _WIN32
    if (!std::filesystem::exists(chinese_fallback))
        chinese_fallback = "C:/Windows/Fonts/simhei.ttf";
#endif
    if (std::filesystem::exists(chinese_fallback)) {
        ImFontConfig merge_config{};
        merge_config.MergeMode = true;
        merge_config.PixelSnapH = false;
        merge_config.OversampleH = 3;
        merge_config.OversampleV = 2;
        io.Fonts->AddFontFromFileTTF(
            chinese_fallback.string().c_str(), editor_font_size,
            &merge_config, io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
    } else {
        NEXUS_WARN("Chinese UI font unavailable; Chinese labels may not render");
    }
    io.FontDefault = regular_font;

    ImFontConfig medium_config{};
    medium_config.SizePixels = editor_font_size;
    medium_config.OversampleH = 3;
    medium_config.OversampleV = 2;
    medium_config.PixelSnapH = false;
    medium_config.Name[0] = '\0';
    if (std::filesystem::exists(medium_path))
        io.Fonts->AddFontFromFileTTF(
            medium_path.string().c_str(), editor_font_size, &medium_config);
    EditorTheme::apply(dpi_scale);
    NEXUS_INFO("Editor UI DPI scale initialized: {:.0f}%", dpi_scale * 100.0f);
    ImGui_ImplGlfw_InitForVulkan(window_, true);

    init_vulkan_backend();
    NEXUS_INFO("ImGui layer initialized successfully");
}

uint64_t ImGuiLayer::register_preview_texture(VkSampler sampler, VkImageView view) {
    return reinterpret_cast<uint64_t>(ImGui_ImplVulkan_AddTexture(sampler,view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL));
}
void ImGuiLayer::remove_preview_texture(uint64_t descriptor) {
    if(descriptor) ImGui_ImplVulkan_RemoveTexture(reinterpret_cast<VkDescriptorSet>(descriptor));
}
void ImGuiLayer::cleanup() {
    editor_layer_.begin_project_close();
    shutdown_vulkan_backend();

    if (context_initialized_) {
        const auto latest_session =
            nexus::editor::EditorSceneSession::load(project_context_);
        if (latest_session.loaded)
            session_state_.recent_scenes =
                latest_session.state.recent_scenes;
        size_t layout_size = 0;
        const char* layout = ImGui::SaveIniSettingsToMemory(&layout_size);
        session_state_.panel_layout.assign(layout, layout_size);
        session_state_.ui_locale = nexus::editor::i18n::locale() ==
            nexus::editor::i18n::Locale::English ? "en" : "zh";
        editor_layer_.capture_editor_session(session_state_);
        if (!session_state_.current_scene.empty()) {
            session_state_.recent_scenes.erase(std::remove(
                session_state_.recent_scenes.begin(),
                session_state_.recent_scenes.end(),
                session_state_.current_scene),
                session_state_.recent_scenes.end());
            session_state_.recent_scenes.insert(
                session_state_.recent_scenes.begin(),
                session_state_.current_scene);
        }
        std::string session_error;
        if (!nexus::editor::EditorSceneSession::save(
                project_context_, session_state_, session_error))
            NEXUS_WARN("Cannot save Editor session: {}", session_error);
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
        context_initialized_ = false;
    }

    window_ = nullptr;
    context_ = nullptr;
    swapchain_ = nullptr;
}

void ImGuiLayer::begin_project_close() {
    editor_layer_.begin_project_close();
}

std::optional<nexus::editor::EditorSceneCameraSession>
ImGuiLayer::restored_scene_camera() const {
    return session_state_.scene_camera.valid
        ? std::optional<nexus::editor::EditorSceneCameraSession>(
              session_state_.scene_camera)
        : std::nullopt;
}

void ImGuiLayer::update_session_scene_camera(
    const glm::vec3& position,
    float yaw_radians,
    float pitch_radians) {
    session_state_.scene_camera.position =
        {position.x, position.y, position.z};
    session_state_.scene_camera.yaw_radians = yaw_radians;
    session_state_.scene_camera.pitch_radians = pitch_radians;
    session_state_.scene_camera.valid = true;
}

void ImGuiLayer::set_scene(
    Scene* scene,
    const std::filesystem::path& current_scene_path) {
    editor_layer_.set_scene(scene, current_scene_path);
}

void ImGuiLayer::restore_editor_session() {
    // Object selection can only resolve once the authoring Scene is bound.
    editor_layer_.restore_editor_session(session_state_);
}

void ImGuiLayer::set_scene_camera_matrices(
    const glm::mat4& view,
    const glm::mat4& projection) {
    editor_layer_.set_scene_camera_matrices(view, projection);
}

void ImGuiLayer::set_scene_texture(
    VkSampler sampler,
    VkImageView image_view,
    VkImageLayout image_layout) {
    if (scene_texture_descriptor_ != VK_NULL_HANDLE) {
        NEXUS_ERROR(
            "Scene Texture Descriptor replacement rejected: "
            "retire the previous DescriptorSet first");
        return;
    }
    if (!vulkan_backend_initialized_ ||
        sampler == VK_NULL_HANDLE ||
        image_view == VK_NULL_HANDLE) {
        editor_layer_.set_scene_texture(ImTextureID_Invalid);
        return;
    }

    scene_texture_descriptor_ =
        ImGui_ImplVulkan_AddTexture(sampler, image_view, image_layout);
    editor_layer_.set_scene_texture(
        static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(scene_texture_descriptor_)));
}

void ImGuiLayer::retire_scene_texture(uint64_t last_use_serial) {
    if (scene_texture_descriptor_ != VK_NULL_HANDLE) {
        retired_scene_textures_.retire(
            reinterpret_cast<uintptr_t>(scene_texture_descriptor_),
            last_use_serial);
    }
    scene_texture_descriptor_ = VK_NULL_HANDLE;
    editor_layer_.set_scene_texture(ImTextureID_Invalid);
}

void ImGuiLayer::clear_scene_texture() {
    if (scene_texture_descriptor_ != VK_NULL_HANDLE && vulkan_backend_initialized_) {
        ImGui_ImplVulkan_RemoveTexture(scene_texture_descriptor_);
    }

    scene_texture_descriptor_ = VK_NULL_HANDLE;
    editor_layer_.set_scene_texture(ImTextureID_Invalid);
}

void ImGuiLayer::set_game_texture(
    VkSampler sampler,
    VkImageView image_view,
    VkImageLayout image_layout) {
    if (game_texture_descriptor_ != VK_NULL_HANDLE) {
        NEXUS_ERROR(
            "Game Texture Descriptor replacement rejected: "
            "retire the previous DescriptorSet first");
        return;
    }
    if (!vulkan_backend_initialized_ ||
        sampler == VK_NULL_HANDLE ||
        image_view == VK_NULL_HANDLE) {
        editor_layer_.set_game_texture(ImTextureID_Invalid);
        return;
    }

    game_texture_descriptor_ =
        ImGui_ImplVulkan_AddTexture(sampler, image_view, image_layout);
    editor_layer_.set_game_texture(
        static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(game_texture_descriptor_)));
}

void ImGuiLayer::retire_game_texture(uint64_t last_use_serial) {
    if (game_texture_descriptor_ != VK_NULL_HANDLE) {
        retired_game_textures_.retire(
            reinterpret_cast<uintptr_t>(game_texture_descriptor_),
            last_use_serial);
    }
    game_texture_descriptor_ = VK_NULL_HANDLE;
    editor_layer_.set_game_texture(ImTextureID_Invalid);
}

void ImGuiLayer::clear_game_texture() {
    if (game_texture_descriptor_ != VK_NULL_HANDLE && vulkan_backend_initialized_) {
        ImGui_ImplVulkan_RemoveTexture(game_texture_descriptor_);
    }

    game_texture_descriptor_ = VK_NULL_HANDLE;
    editor_layer_.set_game_texture(ImTextureID_Invalid);
}

void ImGuiLayer::collect_retired_textures(uint64_t completed_serial) {
    if (!vulkan_backend_initialized_) return;
    for (const uintptr_t handle :
         retired_scene_textures_.collect(completed_serial)) {
        ImGui_ImplVulkan_RemoveTexture(
            reinterpret_cast<VkDescriptorSet>(handle));
    }
    for (const uintptr_t handle :
         retired_game_textures_.collect(completed_serial)) {
        ImGui_ImplVulkan_RemoveTexture(
            reinterpret_cast<VkDescriptorSet>(handle));
    }
}

void ImGuiLayer::recreate_vulkan_backend() {
    if (context_ != nullptr &&
        context_->device() != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(context_->device());
    }
    clear_scene_texture();
    clear_game_texture();
    shutdown_vulkan_backend();
    init_vulkan_backend();
}

void ImGuiLayer::on_swapchain_recreated() {
    if (vulkan_backend_initialized_) {
        ImGui_ImplVulkan_SetMinImageCount(2);

        ImGui_ImplVulkan_PipelineInfo pipeline_info{};
        pipeline_info.RenderPass = swapchain_->render_pass();








        pipeline_info.Subpass = 0;
        pipeline_info.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
        ImGui_ImplVulkan_CreateMainPipeline(&pipeline_info);
    }
}

void ImGuiLayer::shutdown_vulkan_backend() {
    clear_scene_texture();
    clear_game_texture();
    if (vulkan_backend_initialized_) {
        for (const uintptr_t handle : retired_scene_textures_.drain())
            ImGui_ImplVulkan_RemoveTexture(
                reinterpret_cast<VkDescriptorSet>(handle));
        for (const uintptr_t handle : retired_game_textures_.drain())
            ImGui_ImplVulkan_RemoveTexture(
                reinterpret_cast<VkDescriptorSet>(handle));
    }

    if (vulkan_backend_initialized_) {
        ImGui_ImplVulkan_Shutdown();
        vulkan_backend_initialized_ = false;
    }

    if (descriptor_pool_ != VK_NULL_HANDLE && context_ != nullptr) {
        vkDestroyDescriptorPool(context_->device(), descriptor_pool_, nullptr);
        descriptor_pool_ = VK_NULL_HANDLE;
    }
}

void ImGuiLayer::begin_frame() {
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
    ImGuizmo::BeginFrame();

    editor_layer_.draw();
}

void ImGuiLayer::end_frame() {
    ImGui::Render();
}

void ImGuiLayer::render(VkCommandBuffer command_buffer) {
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), command_buffer);
}

ImVec2 ImGuiLayer::scene_viewport_size() const {
    return editor_layer_.scene_viewport_requested_size();
}

ImVec2 ImGuiLayer::game_viewport_size() const {
    return editor_layer_.game_viewport_requested_size();
}

bool ImGuiLayer::scene_view_render_required() const {
    return editor_layer_.scene_view_render_required();
}

bool ImGuiLayer::game_view_render_required() const {
    return editor_layer_.game_view_render_required();
}

bool ImGuiLayer::is_scene_viewport_hovered() const {
    return editor_layer_.is_scene_viewport_hovered();
}

bool ImGuiLayer::is_scene_camera_input_blocked() const {
    return editor_layer_.is_scene_camera_input_blocked();
}

bool ImGuiLayer::is_scene_hand_tool_active() const {
    return editor_layer_.is_scene_hand_tool_active();
}

bool ImGuiLayer::hi_z_occlusion_enabled() const {
    return editor_layer_.hi_z_occlusion_enabled();
}

float ImGuiLayer::scene_viewport_mouse_wheel_delta() const {
    return editor_layer_.scene_viewport_mouse_wheel_delta();
}

bool ImGuiLayer::scene_focus_requested() const {
    return editor_layer_.scene_focus_requested();
}

std::optional<glm::vec3> ImGuiLayer::scene_focus_position() const {
    return editor_layer_.scene_focus_position();
}

float ImGuiLayer::scene_focus_radius() const {
    return editor_layer_.scene_focus_radius();
}

bool ImGuiLayer::editor_grid_visible() const {
    return editor_layer_.editor_grid_visible();
}

float ImGuiLayer::editor_grid_base_size() const {
    return editor_layer_.editor_grid_base_size();
}

std::optional<std::filesystem::path>
ImGuiLayer::take_pending_model_drop() {
    return editor_layer_.take_pending_model_drop();
}

void ImGuiLayer::set_asset_load_progress(
    bool active,
    float progress,
    std::string label) {
    editor_layer_.set_asset_load_progress(
        active, progress, std::move(label));
}

void ImGuiLayer::set_runtime_background_tasks(
    std::vector<nexus::editor::EditorTaskViewModel> tasks) {
    editor_layer_.set_runtime_background_tasks(std::move(tasks));
}

void ImGuiLayer::create_descriptor_pool() {
    VkDescriptorPoolSize pool_sizes[] = {
        {VK_DESCRIPTOR_TYPE_SAMPLER, 1000},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1000},
        {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1000},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1000},
        {VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1000},
        {VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 1000},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1000},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1000},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1000},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 1000},
        {VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1000}
    };

    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pool_info.maxSets = 1000 * static_cast<uint32_t>(std::size(pool_sizes));
    pool_info.poolSizeCount = static_cast<uint32_t>(std::size(pool_sizes));
    pool_info.pPoolSizes = pool_sizes;

    check_vk(vkCreateDescriptorPool(
        context_->device(),
        &pool_info,
        nullptr,
        &descriptor_pool_),
        "Failed to create ImGui descriptor pool");
}

void ImGuiLayer::init_vulkan_backend() {
    create_descriptor_pool();

    QueueFamilyIndices queue_family_indices =
        context_->find_queue_families(context_->physical_device());

    ImGui_ImplVulkan_InitInfo init_info{};
    init_info.ApiVersion = VK_API_VERSION_1_2;
    init_info.Instance = context_->instance();
    init_info.PhysicalDevice = context_->physical_device();
    init_info.Device = context_->device();
    init_info.QueueFamily = queue_family_indices.graphics_family.value();
    init_info.Queue = context_->graphics_queue();
    init_info.DescriptorPool = descriptor_pool_;
    init_info.MinImageCount = 2;
    init_info.ImageCount = static_cast<uint32_t>(swapchain_->framebuffers().size());
    init_info.PipelineInfoMain.RenderPass = swapchain_->render_pass();
    init_info.PipelineInfoMain.Subpass = 0;
    init_info.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    init_info.CheckVkResultFn = check_imgui_vk_result;

    if (!ImGui_ImplVulkan_Init(&init_info)) {
        throw std::runtime_error("Failed to initialize ImGui Vulkan backend");
    }

    ImGui_ImplVulkan_SetMinImageCount(init_info.MinImageCount);
    vulkan_backend_initialized_ = true;
}

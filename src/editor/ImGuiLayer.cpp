#include "ImGuiLayer.h"
#include "../runtime/ui/RuntimeFont.h"
#include "EditorLayer.h"
#include "EditorTheme.h"
#include "EditorPicker.h"
#include "EditorI18n.h"
#include "EditorIconAtlas.h"
#include <stb_image.h>
#include <fstream>
#include <vector>
#include <cstring>

#include "../core/Log.h"
#include "../core/Utf8Path.h"
#include "../scene/Scene.h"
#include "../input/GLFWPlatformInputBackend.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#include <ImGuizmo.h>

#include <cstdint>
#include <algorithm>
#include <filesystem>
#include <iterator>
#include <stdexcept>
#include <unordered_map>
#include <utility>

using sentwin::rhi::vulkan::RecordedViewDisplay;
using sentwin::rhi::vulkan::RenderView;
using sentwin::rhi::vulkan::ViewDisplayBinding;
using sentwin::rhi::vulkan::ViewDisplaySource;
using sentwin::rhi::vulkan::view_index;

namespace {
std::unordered_map<GLFWwindow*,ImGuiLayer*> file_drop_owners;
thread_local bool preparing_view_texture = false;

void check_imgui_vk_result(VkResult result) {
    if (result != VK_SUCCESS) {
        // AddTexture's callback runs before its descriptor write. Abort
        // viewport preparation on allocation failure; never publish the set.
        if (preparing_view_texture) check_vk(result, "Viewport ImGui descriptor allocation failed");
        SENTWIN_ERROR("ImGui Vulkan backend call failed: {}", vk_result_to_string(result));
    }
}

} // namespace

void ImGuiLayer::init(
    GLFWwindow* window,
    VulkanContext* context,
    VulkanSwapchain* swapchain,
    const sentwin::core::EditorRuntimeContext& editor_context,
    const sentwin::core::ProjectContext& project_context,
    sentwin::editor::EditorProjectLifecycle* project_lifecycle) {
    window_ = window;
    context_ = context;
    swapchain_ = swapchain;
    project_context_ = project_context;
    const auto session =
        sentwin::editor::EditorSceneSession::load(project_context_);
    session_state_ = session.state;
    sentwin::editor::i18n::set_locale(
        session_state_.ui_locale == "en"
            ? sentwin::editor::i18n::Locale::English
            : sentwin::editor::i18n::Locale::ChineseSimplified);
    if (!session.warning.empty())
        SENTWIN_WARN("{}", session.warning);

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
    editor_layer_->set_contexts(
        editor_context, project_context, project_lifecycle);
    editor_layer_->set_input_backend(
        sentwin::input::GLFWPlatformInputBackend::from_window(window_));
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
        SENTWIN_WARN("Cannot load Inter Regular '{}'; using ImGui default font",
            regular_path.string());
    } else {
        SENTWIN_INFO("Editor font loaded: '{}' ({:.1f}px)",
            regular_path.string(), editor_font_size);
    }
    // Share the bundled/development fallback with runtime UI. Linux packages
    // include Source Han and its OFL notice; Windows can use its system font.
    const auto chinese_fallback = sentwin::runtime::ui::runtime_font_sources(
        editor_context.runtime_resources()).cjk_fallback;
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
        SENTWIN_WARN("Chinese UI font unavailable; Chinese labels may not render");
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
    // Let the existing Vulkan backend own upload/destruction of an immutable
    // editor atlas, separate from the lazy/repacking CJK font texture.
    init_vulkan_backend();
    // Editor-only user artwork. All disk/decode work happens once at init.
    sentwin::editor::icons::reset();
    sentwin::editor::icons::texture=std::make_unique<ImTextureData>();
    auto& icon_texture=*sentwin::editor::icons::texture;
    icon_texture.Create(ImTextureFormat_RGBA32,1024,1024);
    std::memset(icon_texture.Pixels,0,icon_texture.GetSizeInBytes());
    icon_texture.UseColors=true;
    ImGui::RegisterUserTexture(&icon_texture);
    int pack_x=1,pack_y=1,pack_height=0;
    size_t icon_count=0;
    for (auto& entry : sentwin::editor::icons::entries) {
        const auto path = editor_context.icon_root / "custom" /
            (std::string(entry.name) + ".png");
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file) continue; // Built-in vector fallback remains available.
        const auto length = file.tellg();
        if (length <= 0 || length > 1024 * 1024) continue;
        std::vector<unsigned char> encoded(static_cast<size_t>(length));
        file.seekg(0); file.read(reinterpret_cast<char*>(encoded.data()), length);
        int w=0,h=0,channels=0;
        if (!file || !stbi_info_from_memory(encoded.data(),static_cast<int>(encoded.size()),&w,&h,&channels)
            || w<=0 || h<=0 || w>256 || h>256) continue;
        auto* pixels=stbi_load_from_memory(encoded.data(),static_cast<int>(encoded.size()),&w,&h,&channels,4);
        if (!pixels) continue;
        if(pack_x+w+1>icon_texture.Width) { pack_x=1; pack_y+=pack_height+2; pack_height=0; }
        if(pack_y+h+1<=icon_texture.Height) {
            ++icon_count;
            entry.x=pack_x; entry.y=pack_y; entry.w=w; entry.h=h;
            for (int y=0;y<h;++y)
                std::memcpy(icon_texture.GetPixelsAt(pack_x,pack_y+y),pixels+y*w*4,size_t(w)*4);
            pack_x+=w+2; pack_height=std::max(pack_height,h);
        }
        stbi_image_free(pixels);
    }
    SENTWIN_INFO("Editor custom icons loaded: {}/{} (built-in fallback for missing icons)",
        icon_count,sentwin::editor::icons::entries.size());
    EditorTheme::apply(dpi_scale);
    SENTWIN_INFO("Editor UI DPI scale initialized: {:.0f}%", dpi_scale * 100.0f);
    ImGui_ImplGlfw_InitForVulkan(window_, true);
    file_drop_owners[window_]=this;
    previous_file_drop_callback_=glfwSetDropCallback(window_,glfw_file_drop_callback);
    file_drop_installed_=true;

    SENTWIN_INFO("ImGui layer initialized successfully");
}

uint64_t ImGuiLayer::register_preview_texture(VkSampler sampler, VkImageView view,VkImageLayout layout) {
    return reinterpret_cast<uint64_t>(ImGui_ImplVulkan_AddTexture(sampler,view,layout));
}
void ImGuiLayer::set_spot_shadow_query(sentwin::scene::SpotShadowInspectorQuery query) {editor_layer_->set_spot_shadow_query(std::move(query));}
void ImGuiLayer::set_point_shadow_query(sentwin::scene::PointShadowInspectorQuery query) {editor_layer_->set_point_shadow_query(std::move(query));}
void ImGuiLayer::remove_preview_texture(uint64_t descriptor) {
    if(descriptor) ImGui_ImplVulkan_RemoveTexture(reinterpret_cast<VkDescriptorSet>(descriptor));
}
void ImGuiLayer::cleanup() {
    if (file_drop_installed_ && window_) {
        // Do not clobber a callback installed after ours.
        const auto current=glfwSetDropCallback(window_,previous_file_drop_callback_);
        if (current!=glfw_file_drop_callback) glfwSetDropCallback(window_,current);
        file_drop_owners.erase(window_); file_drop_installed_=false;
    }
    editor_layer_->begin_project_close();
    shutdown_vulkan_backend();

    if (context_initialized_) {
        const auto latest_session =
            sentwin::editor::EditorSceneSession::load(project_context_);
        if (latest_session.loaded)
            session_state_.recent_scenes =
                latest_session.state.recent_scenes;
        size_t layout_size = 0;
        const char* layout = ImGui::SaveIniSettingsToMemory(&layout_size);
        session_state_.panel_layout.assign(layout, layout_size);
        session_state_.ui_locale = sentwin::editor::i18n::locale() ==
            sentwin::editor::i18n::Locale::English ? "en" : "zh";
        editor_layer_->capture_editor_session(session_state_);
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
        if (!sentwin::editor::EditorSceneSession::save(
                project_context_, session_state_, session_error))
            SENTWIN_WARN("Cannot save Editor session: {}", session_error);
        ImGui_ImplGlfw_Shutdown();
        if(sentwin::editor::icons::texture) {
            ImGui::UnregisterUserTexture(sentwin::editor::icons::texture.get());
            sentwin::editor::icons::texture.reset();
        }
        sentwin::editor::icons::reset();
        ImGui::DestroyContext();
        context_initialized_ = false;
    }

    window_ = nullptr;
    context_ = nullptr;
    swapchain_ = nullptr;
}

void ImGuiLayer::begin_project_close() {
    editor_layer_->begin_project_close();
}

void ImGuiLayer::glfw_file_drop_callback(GLFWwindow* window,int count,const char** paths) {
    const auto found=file_drop_owners.find(window);
    if (found==file_drop_owners.end()) return;
    auto* self=found->second;
    try {
        std::vector<std::filesystem::path> files;
        for (int i=0;i<std::min(count,64);++i)
            if (paths && paths[i]) files.push_back(sentwin::core::path_from_utf8(paths[i]));
        double x=0,y=0; glfwGetCursorPos(window,&x,&y);
        // Callback only copies values. Routing and job submission happen in Project::draw.
        self->editor_layer_->queue_project_external_drop(std::move(files),float(x),float(y));
    } catch (const std::exception& error) {
        SENTWIN_WARN("Cannot queue external model drop: {}",error.what());
    }
    if (self->previous_file_drop_callback_) self->previous_file_drop_callback_(window,count,paths);
}

std::optional<sentwin::editor::EditorSceneCameraSession>
ImGuiLayer::restored_scene_camera() const {
    return session_state_.scene_camera.valid
        ? std::optional<sentwin::editor::EditorSceneCameraSession>(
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
    editor_layer_->set_scene(scene, current_scene_path);
}

void ImGuiLayer::restore_editor_session() {
    // Object selection can only resolve once the authoring Scene is bound.
    editor_layer_->restore_editor_session(session_state_);
}

void ImGuiLayer::set_scene_camera_matrices(
    const glm::mat4& view,
    const glm::mat4& projection) {
    editor_layer_->set_scene_camera_matrices(view, projection);
}

ViewDisplayBinding ImGuiLayer::prepare_view_texture(const ViewDisplaySource& source) {
    if (!vulkan_backend_initialized_ || !source.image.imageView) return {};
    struct ErrorScope {
        ErrorScope() { preparing_view_texture = true; }
        ~ErrorScope() { preparing_view_texture = false; }
    } errors;
    return {source, ImGui_ImplVulkan_AddTexture(source.image.sampler, source.image.imageView, source.image.imageLayout)};
}

void ImGuiLayer::discard_view_texture(ViewDisplayBinding& binding) {
    if (binding.set && vulkan_backend_initialized_)
        ImGui_ImplVulkan_RemoveTexture(binding.set);
    binding = {};
}

void ImGuiLayer::publish_view_texture_after_gpu_completion(const ViewDisplaySource& source, ViewDisplayBinding& prepared) {
    auto& binding = view_textures_[view_index(source.view)];
    // This follows an owner publication and the existing fence/dead-backend
    // safe point. Never keep the old Editor image if it no longer has an owner.
    discard_view_texture(binding);
    if (prepared.samples(source)) binding = std::exchange(prepared, {});
    else SENTWIN_ERROR("Viewport sampling descriptor did not match the current display target");
    set_editor_view_texture(source.view, binding);
}

void ImGuiLayer::set_editor_view_texture(RenderView view, const ViewDisplayBinding& binding) {
    const auto id = binding.set ? static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(binding.set)) : ImTextureID_Invalid;
    const ImVec2 extent(float(binding.source.extent.width), float(binding.source.extent.height));
    if (view == RenderView::Game) editor_layer_->set_game_texture(id, extent);
    else editor_layer_->set_scene_texture(id, extent);
}

void ImGuiLayer::clear_view_texture(RenderView view) {
    auto& binding = view_textures_[view_index(view)];
    discard_view_texture(binding);
    set_editor_view_texture(view, binding);
}

void ImGuiLayer::recreate_vulkan_backend() {
    if (context_ != nullptr &&
        context_->device() != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(context_->device());
    }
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
    clear_view_texture(RenderView::Scene);
    clear_view_texture(RenderView::Game);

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
    sentwin::editor::update_editor_popup_focus();
    ImGuizmo::BeginFrame();

    editor_layer_->draw();
}

void ImGuiLayer::end_frame() {
    ImGui::Render();
}

void ImGuiLayer::render(VkCommandBuffer command_buffer, const RecordedViewDisplay& scene, const RecordedViewDisplay& game) {
    // Draw lists are prepared before main scene recording. A queued Image
    // may only sample this command buffer's matching composited result.
    const bool mismatch = (scene_view_render_required() && !view_textures_[view_index(RenderView::Scene)].samples(scene)) ||
        (game_view_render_required() && !view_textures_[view_index(RenderView::Game)].samples(game));
    if (mismatch) {
        if (!view_output_mismatch_reported_)
            SENTWIN_ERROR("Skipping ImGui composition: a queued viewport image has no matching recorded output");
        view_output_mismatch_reported_ = true;
        return;
    }
    view_output_mismatch_reported_ = false;
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), command_buffer);
}

ImVec2 ImGuiLayer::scene_viewport_size() const {
    return editor_layer_->scene_viewport_requested_size();
}

ImVec2 ImGuiLayer::game_viewport_size() const {
    return editor_layer_->game_viewport_requested_size();
}

bool ImGuiLayer::scene_view_render_required() const {
    return editor_layer_->scene_view_render_required();
}

bool ImGuiLayer::game_view_render_required() const {
    return editor_layer_->game_view_render_required();
}

bool ImGuiLayer::is_scene_viewport_hovered() const {
    return editor_layer_->is_scene_viewport_hovered();
}

bool ImGuiLayer::is_scene_camera_input_blocked() const {
    return editor_layer_->is_scene_camera_input_blocked();
}

bool ImGuiLayer::is_scene_hand_tool_active() const {
    return editor_layer_->is_scene_hand_tool_active();
}

bool ImGuiLayer::hi_z_occlusion_enabled() const {
    return editor_layer_->hi_z_occlusion_enabled();
}

float ImGuiLayer::scene_viewport_mouse_wheel_delta() const {
    return editor_layer_->scene_viewport_mouse_wheel_delta();
}

bool ImGuiLayer::scene_focus_requested() const {
    return editor_layer_->scene_focus_requested();
}

std::optional<glm::vec3> ImGuiLayer::scene_focus_position() const {
    return editor_layer_->scene_focus_position();
}

float ImGuiLayer::scene_focus_radius() const {
    return editor_layer_->scene_focus_radius();
}

bool ImGuiLayer::editor_grid_visible() const {
    return editor_layer_->editor_grid_visible();
}

float ImGuiLayer::editor_grid_base_size() const {
    return editor_layer_->editor_grid_base_size();
}

std::optional<float> ImGuiLayer::scene_exposure_override() const {
    return editor_layer_->scene_exposure_override();
}

std::optional<std::filesystem::path>
ImGuiLayer::take_pending_model_drop() {
    return editor_layer_->take_pending_model_drop();
}

void ImGuiLayer::set_asset_load_progress(
    bool active,
    float progress,
    std::string label) {
    editor_layer_->set_asset_load_progress(
        active, progress, std::move(label));
}

void ImGuiLayer::set_runtime_background_tasks(
    std::vector<sentwin::editor::EditorTaskViewModel> tasks) {
    editor_layer_->set_runtime_background_tasks(std::move(tasks));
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

ImGuiLayer::ImGuiLayer() : editor_layer_(std::make_unique<EditorLayer>()) {}
ImGuiLayer::~ImGuiLayer() = default;

void ImGuiLayer::set_scene_camera_speed(float speed) { editor_layer_->set_scene_camera_speed(speed); }

bool ImGuiLayer::update_play_runtime(float delta_time) {
        return editor_layer_->update_play_runtime(delta_time);
    }

void ImGuiLayer::set_game_query_output(ImVec2 extent, bool ready) {
    editor_layer_->set_game_query_output(extent,ready);
}

const GameObjectId& ImGuiLayer::selected_game_object_id() const {
        return editor_layer_->selected_game_object_id();
    }

uint32_t ImGuiLayer::selected_model_node_index() const {
        return editor_layer_->selected_model_node_index();
    }

std::optional<sentwin::scene::SceneRestoreNotification>
        ImGuiLayer::take_scene_restore_notification() {
        return editor_layer_->take_scene_restore_notification();
    }

void ImGuiLayer::set_status_metrics(sentwin::editor::EditorStatusMetrics metrics) {
        editor_layer_->set_status_metrics(std::move(metrics));
    }
void ImGuiLayer::tick_profiler(const std::filesystem::path& logs,const std::function<sentwin::core::diagnostics::ResourceSample()>& source){editor_layer_->tick_profiler(logs,source);}
void ImGuiLayer::set_environment_status(uint64_t scope,uint64_t lifetime,const std::string& uuid,const char* state,const std::string& reason,bool previous) {editor_layer_->set_environment_status(scope,lifetime,uuid,state,reason,previous);}
std::optional<std::pair<uint64_t,std::string>> ImGuiLayer::take_environment_retry(){return editor_layer_->take_environment_retry();}

void ImGuiLayer::set_asset_preview_bridge(
        sentwin::editor::preview::AssetPreviewQuery query,
        sentwin::editor::preview::AssetPreviewTextureResolver texture_resolver,
        std::uint64_t project_lifecycle_operation_token) {
        editor_layer_->set_asset_preview_bridge(
            std::move(query), std::move(texture_resolver),
            project_lifecycle_operation_token);
    }

void ImGuiLayer::set_asset_preview_gpu_consumer(
        sentwin::editor::preview::AssetPreviewGpuConsumer consumer) {
        editor_layer_->set_asset_preview_gpu_consumer(std::move(consumer));
    }

bool ImGuiLayer::request_close() { return editor_layer_->request_close(); }

bool ImGuiLayer::ui_diagnostics_enabled() const { return editor_layer_->ui_diagnostics_enabled(); }

void ImGuiLayer::set_ui_diagnostics(sentwin::runtime::ui::UiVisibilityDiagnostics value) { editor_layer_->set_ui_diagnostics(value); }

sentwin::editor::preview::AssetPreviewApplicationSession& ImGuiLayer::asset_preview_session() { return editor_layer_->asset_preview_session(); }

bool ImGuiLayer::take_close_confirmed() {
        return editor_layer_->take_close_confirmed();
    }

#include "VulkanApp.h"
#include "core/Log.h"
#include "platform/window/GlfwWindow.h"
#include "rhi/null/NullRhiRenderer.h"
#include "rhi/vulkan/VulkanRhiRenderer.h"
#include "input/PlatformInputBackend.h"

#include <cstdlib>
#include <string>

VulkanApp::VulkanApp(
    nexus::core::EditorRuntimeContext editor_context,
    nexus::core::ProjectContext project_context,
    nexus::editor::EditorProjectLifecycle* project_lifecycle)
    : editor_context_(std::move(editor_context)),
      project_context_(std::move(project_context)),
      project_lifecycle_(project_lifecycle) {}

VulkanApp::~VulkanApp() { cleanup(); }

void VulkanApp::run() {
    init_window();
    init_vulkan();
    main_loop();
    cleanup();
}

void VulkanApp::init_window() {
    const char* rhi_env = std::getenv("NEXUS_RHI");
    bool use_null_rhi = rhi_env != nullptr && std::string(rhi_env) == "null";
    WindowDesc desc{}; 
    desc.title = "Engine V0.001";
    desc.width = kWindowWidth;
    desc.height = kWindowHeight;
    desc.resizable = true;
    desc.start_maximized = true;
    desc.require_vulkan = !use_null_rhi;
    desc.use_opengl = false;

    window_ = std::make_unique<GlfwWindow>();
    window_->create(desc);
    window_->set_user_data(this);
    window_->set_resize_callback(VulkanApp::framebuffer_resize_callback);
    window_->set_refresh_callback(VulkanApp::window_refresh_callback);
}

void VulkanApp::init_vulkan() {
    const char* rhi_env = std::getenv("NEXUS_RHI");
    bool use_null_rhi = rhi_env != nullptr && std::string(rhi_env) == "null";

    if (use_null_rhi) {
        renderer_ = std::make_unique<NullRhiRenderer>();
    } else {
        renderer_ = std::make_unique<VulkanRhiRenderer>(
            editor_context_, project_context_, project_lifecycle_);
    }

    renderer_->init(window_->native_handle());

    if (project_lifecycle_ != nullptr) {
        std::string lifecycle_error;
        if (!project_lifecycle_->mark_initialized(
                nexus::editor::EditorProjectInitializationStage::Renderer,
                &lifecycle_error))
            throw std::runtime_error(lifecycle_error);
    }

    renderer_ready_ = true;
    NEXUS_INFO("Close the window to exit");
}

void VulkanApp::main_loop() {
    while (!window_->should_close()) {
        if (auto* input = window_->input_backend()) input->begin_frame();
        window_->poll_events();
        draw_frame();
        if (auto* input = window_->input_backend()) input->end_frame();
    }

    if (project_lifecycle_ != nullptr) {
        std::string lifecycle_error;
        if (!project_lifecycle_->begin_close(&lifecycle_error))
            throw std::runtime_error(lifecycle_error);
    }
    if (renderer_) {
        renderer_->begin_project_close();
        renderer_->prepare_shutdown_ui();
        draw_frame();
        renderer_->wait_idle();
    }
}

void VulkanApp::cleanup() {
    renderer_ready_ = false;

    if (renderer_) {
        renderer_->cleanup();
        renderer_.reset();
    }

    if (window_) {
        window_->destroy();
        window_.reset();
    }
}

void VulkanApp::draw_frame() {
    if (!renderer_ready_) {
        return;
    }

    renderer_->draw_frame(framebuffer_resized_);
}

void VulkanApp::framebuffer_resize_callback(void* user_data, uint32_t, uint32_t) {
    auto* app = static_cast<VulkanApp*>(user_data);
    if (app != nullptr) {
        app->framebuffer_resized_ = true;
    }
}

void VulkanApp::window_refresh_callback(void* user_data) {
    auto* app = static_cast<VulkanApp*>(user_data);
    if (app != nullptr) {
        app->draw_frame();
    }
}

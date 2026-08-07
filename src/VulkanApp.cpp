#include "VulkanApp.h"
#include "core/Log.h"
#include "platform/window/GlfwWindow.h"
#include "rhi/null/NullRhiRenderer.h"
#include "rhi/vulkan/VulkanRhiRenderer.h"

#include <cstdlib>
#include <string>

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
    desc.require_vulkan = !use_null_rhi;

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
        renderer_ = std::make_unique<VulkanRhiRenderer>();
    }

    renderer_->init(window_->native_handle());

    renderer_ready_ = true;
    NEXUS_INFO("Close the window to exit");
}

void VulkanApp::main_loop() {
    while (!window_->should_close()) {
        window_->poll_events();
        draw_frame();
    }

    if (renderer_) {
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

#pragma once

#include "VulkanCommon.h"
#include "platform/window/IWindow.h"
#include "rhi/RhiRenderer.h"

#include <memory>

class VulkanApp {
public:
    void run();

private:
    void init_window();
    void init_vulkan();
    void main_loop();
    void cleanup();
    void draw_frame();

    static void framebuffer_resize_callback(void* user_data, uint32_t width, uint32_t height);
    static void window_refresh_callback(void* user_data);

private:
    std::unique_ptr<IWindow> window_;
    std::unique_ptr<IRhiRenderer> renderer_;

    bool framebuffer_resized_ = false;
    bool renderer_ready_ = false;
};

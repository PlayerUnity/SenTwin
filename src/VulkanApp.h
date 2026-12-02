#pragma once

#include "VulkanCommon.h"
#include "platform/window/IWindow.h"
#include "rhi/RhiRenderer.h"
#include "core/EditorRuntimeContext.h"
#include "core/ProjectContext.h"
#include "editor/EditorProjectLifecycle.h"

#include <memory>

class VulkanApp {
public:
    VulkanApp(
        sentwin::core::EditorRuntimeContext editor_context,
        sentwin::core::ProjectContext project_context,
        sentwin::editor::EditorProjectLifecycle* project_lifecycle = nullptr);
    ~VulkanApp();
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
    sentwin::core::EditorRuntimeContext editor_context_;
    sentwin::core::ProjectContext project_context_;
    sentwin::editor::EditorProjectLifecycle* project_lifecycle_ = nullptr;
};

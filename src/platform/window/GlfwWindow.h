#pragma once

#include "IWindow.h"

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

class GlfwWindow final : public IWindow {
public:
    ~GlfwWindow() override;

    void create(const WindowDesc& desc) override;
    void destroy() override;
    void poll_events() override;
    bool should_close() const override;
    void wait_events() override;
    void framebuffer_size(uint32_t& width, uint32_t& height) const override;
    GLFWwindow* native_handle() const override { return window_; }

    void set_user_data(void* user_data) override;
    void set_resize_callback(ResizeCallback callback) override;
    void set_refresh_callback(RefreshCallback callback) override;

private:
    static void glfw_framebuffer_size_callback(GLFWwindow* window, int width, int height);
    static void glfw_window_refresh_callback(GLFWwindow* window);

private:
    GLFWwindow* window_ = nullptr;
    void* user_data_ = nullptr;
    ResizeCallback resize_callback_ = nullptr;
    RefreshCallback refresh_callback_ = nullptr;
};

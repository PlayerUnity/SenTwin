#include "GlfwWindow.h"

#include <stdexcept>

GlfwWindow::~GlfwWindow() {
    destroy();
}

void GlfwWindow::create(const WindowDesc& desc) {
    if (!glfwInit()) {
        throw std::runtime_error("Failed to initialize GLFW");
    }

    if (desc.require_vulkan && !glfwVulkanSupported()) {
        glfwTerminate();
        throw std::runtime_error("GLFW reports that Vulkan is not supported");
    }

    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_RESIZABLE, desc.resizable ? GLFW_TRUE : GLFW_FALSE);

    window_ = glfwCreateWindow(
        static_cast<int>(desc.width),
        static_cast<int>(desc.height),
        desc.title,
        nullptr,
        nullptr);

    if (window_ == nullptr) {
        glfwTerminate();
        throw std::runtime_error("Failed to create GLFW window");
    }




    glfwSetWindowUserPointer(window_, this);
    glfwSetFramebufferSizeCallback(window_, GlfwWindow::glfw_framebuffer_size_callback);
    glfwSetWindowRefreshCallback(window_, GlfwWindow::glfw_window_refresh_callback);
}

void GlfwWindow::destroy() {
    if (window_ != nullptr) {
        glfwDestroyWindow(window_);
        window_ = nullptr;
    }

    glfwTerminate();
}

void GlfwWindow::poll_events() {
    glfwPollEvents();
}

bool GlfwWindow::should_close() const {
    return window_ == nullptr || glfwWindowShouldClose(window_);
}

void GlfwWindow::wait_events() {
    glfwWaitEvents();
}

void GlfwWindow::framebuffer_size(uint32_t& width, uint32_t& height) const {
    int framebuffer_width = 0;
    int framebuffer_height = 0;
    glfwGetFramebufferSize(window_, &framebuffer_width, &framebuffer_height);

    width = static_cast<uint32_t>(framebuffer_width);
    height = static_cast<uint32_t>(framebuffer_height);
}

void GlfwWindow::set_user_data(void* user_data) {
    user_data_ = user_data;
}

void GlfwWindow::set_resize_callback(ResizeCallback callback) {
    resize_callback_ = callback;
}

void GlfwWindow::set_refresh_callback(RefreshCallback callback) {
    refresh_callback_ = callback;
}

void GlfwWindow::glfw_framebuffer_size_callback(
    GLFWwindow* window,
    int width,
    int height) {
    auto* self = static_cast<GlfwWindow*>(glfwGetWindowUserPointer(window));
    if (self != nullptr && self->resize_callback_ != nullptr) {
        self->resize_callback_(
            self->user_data_,
            static_cast<uint32_t>(width),
            static_cast<uint32_t>(height));
    }
} 

void GlfwWindow::glfw_window_refresh_callback(GLFWwindow* window) {
    auto* self = static_cast<GlfwWindow*>(glfwGetWindowUserPointer(window));
    if (self != nullptr && self->refresh_callback_ != nullptr) {
        self->refresh_callback_(self->user_data_);
    }
}

#include "GlfwWindow.h"

#include <stdexcept>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif

GlfwWindow::~GlfwWindow() {
    destroy();
}

void GlfwWindow::create(const WindowDesc& desc) {
    if (!glfwInit()) {
        throw std::runtime_error("Failed to initialize GLFW");
    }

    // GLFW window hints are process-global and survive earlier window setup.
    // Reset them so the Hub OpenGL path can never leak a client API choice
    // into an Editor Vulkan window created later in the same process/test.
    glfwDefaultWindowHints();

    if (!desc.use_opengl && desc.require_vulkan && !glfwVulkanSupported()) {
        glfwTerminate();
        throw std::runtime_error("GLFW reports that Vulkan is not supported");
    }

    if (desc.use_opengl) {
        glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_API);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    } else {
        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    }
    glfwWindowHint(GLFW_RESIZABLE, desc.resizable ? GLFW_TRUE : GLFW_FALSE);
    glfwWindowHint(GLFW_VISIBLE, desc.initially_visible ? GLFW_TRUE : GLFW_FALSE);
    glfwWindowHint(GLFW_MAXIMIZED,
        desc.start_maximized ? GLFW_TRUE : GLFW_FALSE);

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

#ifdef _WIN32
    // During the modal Win32 resize loop a GPU frame may not be available
    // immediately. Prevent DefWindowProc from erasing newly exposed client
    // pixels with the default white class brush while GLFW dispatches resize
    // and refresh callbacks.
    if (const HWND handle = glfwGetWin32Window(window_); handle != nullptr) {
        SetClassLongPtrW(
            handle, GCLP_HBRBACKGROUND,
            reinterpret_cast<LONG_PTR>(GetStockObject(BLACK_BRUSH)));
    }
#endif

    glfwSetWindowUserPointer(window_, this);
    glfwSetFramebufferSizeCallback(window_, GlfwWindow::glfw_framebuffer_size_callback);
    glfwSetWindowRefreshCallback(window_, GlfwWindow::glfw_window_refresh_callback);
    // ImGui initializes later and chains these callbacks instead of replacing
    // input collection or requiring a second event loop.
    input_backend_ =
        std::make_unique<sentwin::input::GLFWPlatformInputBackend>(window_);
}

void GlfwWindow::destroy() {
    if (window_ != nullptr) {
        input_backend_.reset();
        glfwDestroyWindow(window_);
        window_ = nullptr;
    }

    glfwTerminate();
}

void GlfwWindow::poll_events() {
    if (input_backend_) input_backend_->poll_platform_input();
    else glfwPollEvents();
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

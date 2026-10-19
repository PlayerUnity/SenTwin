#pragma once

#include <cstdint>

struct GLFWwindow;
namespace nexus::input { class IPlatformInputBackend; }

struct WindowDesc {
    const char* title = "Nexus Engine";
    uint32_t width = 1280;
    uint32_t height = 720;
    bool resizable = true;
    bool start_maximized = false;
    bool require_vulkan = true;
    bool use_opengl = false;
    bool initially_visible = true;
};

class IWindow {
public:
    using ResizeCallback = void (*)(void* user_data, uint32_t width, uint32_t height);
    using RefreshCallback = void (*)(void* user_data);

    virtual ~IWindow() = default;

    virtual void create(const WindowDesc& desc) = 0;
    virtual void destroy() = 0;
    virtual void poll_events() = 0;
    virtual bool should_close() const = 0;
    virtual void wait_events() = 0;
    virtual void framebuffer_size(uint32_t& width, uint32_t& height) const = 0;
    virtual GLFWwindow* native_handle() const = 0;
    virtual nexus::input::IPlatformInputBackend* input_backend() noexcept = 0;

    virtual void set_user_data(void* user_data) = 0;
    virtual void set_resize_callback(ResizeCallback callback) = 0;
    virtual void set_refresh_callback(RefreshCallback callback) = 0;
};

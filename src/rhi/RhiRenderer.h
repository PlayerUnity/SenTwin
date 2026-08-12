#pragma once

struct GLFWwindow;

class IRhiRenderer {
public:
    virtual ~IRhiRenderer() = default;

    virtual void init(GLFWwindow* window) = 0;
    virtual void draw_frame(bool& framebuffer_resized) = 0;
    virtual void begin_project_close() = 0;
    virtual void prepare_shutdown_ui() = 0;
    virtual void wait_idle() = 0;
    virtual void cleanup() = 0;
};

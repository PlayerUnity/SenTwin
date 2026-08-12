#pragma once

#include "../RhiRenderer.h"

class NullRhiRenderer final : public IRhiRenderer {
public:
    void init(GLFWwindow* window) override;
    void draw_frame(bool& framebuffer_resized) override;
    void begin_project_close() override {}
    void prepare_shutdown_ui() override {}
    void wait_idle() override;
    void cleanup() override;

private:
    GLFWwindow* window_ = nullptr;
    bool initialized_ = false;
};

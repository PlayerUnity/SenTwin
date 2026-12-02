#include "NullRhiRenderer.h"
#include "../../core/Log.h"

void NullRhiRenderer::init(GLFWwindow* window) {
    window_ = window;
    initialized_ = true;
    SENTWIN_INFO("Null RHI initialized. Rendering is disabled.");
}

void NullRhiRenderer::draw_frame(bool& framebuffer_resized) {
    if (!initialized_) {
        return;
    }

    framebuffer_resized = false;
}

void NullRhiRenderer::wait_idle() {
}

void NullRhiRenderer::cleanup() {
    if (!initialized_) {
        return;
    }

    initialized_ = false;
    window_ = nullptr;
    SENTWIN_INFO("Null RHI shutdown.");
}

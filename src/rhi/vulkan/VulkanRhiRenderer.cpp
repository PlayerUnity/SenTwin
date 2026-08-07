#include "VulkanRhiRenderer.h"

void VulkanRhiRenderer::init(GLFWwindow* window) {
    context_.init(window);
    swapchain_.init(&context_, window);
    renderer_.init(window, &context_, &swapchain_);
    initialized_ = true;
}

void VulkanRhiRenderer::draw_frame(bool& framebuffer_resized) {
    if (!initialized_) {
        return;
    }

    renderer_.draw_frame(framebuffer_resized);
}

void VulkanRhiRenderer::prepare_shutdown_ui() {
    if (initialized_) renderer_.prepare_shutdown_ui();
}

void VulkanRhiRenderer::wait_idle() {
    if (initialized_ && context_.device() != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(context_.device());
    }
}

void VulkanRhiRenderer::cleanup() {
    if (!initialized_) {
        return;
    }

    renderer_.cleanup();
    swapchain_.cleanup();
    context_.cleanup();
    initialized_ = false;
}

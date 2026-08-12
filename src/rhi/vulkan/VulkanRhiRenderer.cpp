#include "VulkanRhiRenderer.h"

void VulkanRhiRenderer::init(GLFWwindow* window) {
    context_initialized_ = true;
    context_.init(window);
    swapchain_initialized_ = true;
    swapchain_.init(&context_, window);
    renderer_initialization_started_ = true;
    renderer_.init(
        window, &context_, &swapchain_, editor_context_, project_context_,
        project_lifecycle_);
    initialized_ = true;
}

void VulkanRhiRenderer::draw_frame(bool& framebuffer_resized) {
    if (!initialized_) {
        return;
    }

    renderer_.draw_frame(framebuffer_resized);
}

void VulkanRhiRenderer::begin_project_close() {
    if (renderer_initialization_started_)
        renderer_.begin_project_close();
}

void VulkanRhiRenderer::prepare_shutdown_ui() {
    if (initialized_) renderer_.prepare_shutdown_ui();
}

void VulkanRhiRenderer::wait_idle() {
    if (initialized_ && context_.device() != VK_NULL_HANDLE) {
        renderer_.wait_for_project_close();
        vkDeviceWaitIdle(context_.device());
    }
}

void VulkanRhiRenderer::cleanup() {
    if (renderer_initialization_started_) {
        renderer_.cleanup();
        renderer_initialization_started_ = false;
    }
    if (swapchain_initialized_) {
        swapchain_.cleanup();
        swapchain_initialized_ = false;
    }
    if (context_initialized_) {
        context_.cleanup();
        context_initialized_ = false;
    }
    initialized_ = false;
}

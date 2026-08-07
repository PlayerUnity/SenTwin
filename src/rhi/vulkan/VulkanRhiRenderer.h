#pragma once

#include "../../VulkanContext.h"
#include "../../VulkanRenderer.h"
#include "../../VulkanSwapchain.h"
#include "../RhiRenderer.h"

class VulkanRhiRenderer final : public IRhiRenderer {
public:
    void init(GLFWwindow* window) override;
    void draw_frame(bool& framebuffer_resized) override;
    void prepare_shutdown_ui() override;
    void wait_idle() override;
    void cleanup() override;

private:
    VulkanContext context_;
    VulkanSwapchain swapchain_;
    VulkanRenderer renderer_;
    bool initialized_ = false;
};

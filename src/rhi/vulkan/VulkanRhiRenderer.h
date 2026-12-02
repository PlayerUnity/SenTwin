#pragma once

#include "../../VulkanContext.h"
#include "../../VulkanRenderer.h"
#include "../../VulkanSwapchain.h"
#include "../RhiRenderer.h"
#include "../../editor/EditorProjectLifecycle.h"

class VulkanRhiRenderer final : public IRhiRenderer {
public:
    VulkanRhiRenderer(
        const sentwin::core::EditorRuntimeContext& editor_context,
        const sentwin::core::ProjectContext& project_context,
        sentwin::editor::EditorProjectLifecycle* project_lifecycle = nullptr)
        : editor_context_(editor_context), project_context_(project_context),
          project_lifecycle_(project_lifecycle) {}
    void init(GLFWwindow* window) override;
    void draw_frame(bool& framebuffer_resized) override;
    void begin_project_close() override;
    void prepare_shutdown_ui() override;
    void wait_idle() override;
    void cleanup() override;

private:
    VulkanContext context_;
    VulkanSwapchain swapchain_;
    VulkanRenderer renderer_;
    bool initialized_ = false;
    bool context_initialized_ = false;
    bool swapchain_initialized_ = false;
    bool renderer_initialization_started_ = false;
    sentwin::core::EditorRuntimeContext editor_context_;
    sentwin::core::ProjectContext project_context_;
    sentwin::editor::EditorProjectLifecycle* project_lifecycle_ = nullptr;
};

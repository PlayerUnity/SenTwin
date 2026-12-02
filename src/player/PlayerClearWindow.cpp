#include "PlayerClearWindow.h"
#include "PlayerSceneSession.h"
#include "../VulkanContext.h"
#include "../VulkanSwapchain.h"
#include "../platform/window/GlfwWindow.h"
#include "../input/InputSystem.h"
#include <array>
#include <chrono>
#include <thread>

namespace sentwin::player {
void run_player_scene_window(const PlayerRuntimeContext&, PlayerSceneSession&);
namespace {
class ClearWindow {
public:
    ~ClearWindow() {
        // Also covers partial initialization failures. Window is destroyed last.
        if (graphics_.device()) {
            (void)vkDeviceWaitIdle(graphics_.device());
        }
        if (session_) session_->shutdown();
        if (graphics_.device()) {
            destroy_present_semaphores();
            if (acquired_) vkDestroySemaphore(graphics_.device(), acquired_, nullptr);
            if (fence_) vkDestroyFence(graphics_.device(), fence_, nullptr);
            if (pool_) vkDestroyCommandPool(graphics_.device(), pool_, nullptr);
            if (swapchain_started_) swapchain_.cleanup();
        }
        graphics_.cleanup();
    }
    void run(const PlayerRuntimeContext& runtime, PlayerSceneSession* session) {
        session_ = session;
        WindowDesc description;
        description.title = runtime.product_name.c_str();
        description.width = runtime.window_width;
        description.height = runtime.window_height;
        window_.create(description);
        input_ = std::make_unique<sentwin::input::InputSystem>(*window_.input_backend());
        window_.set_user_data(this);
        window_.set_resize_callback([](void* self, uint32_t, uint32_t) {
            static_cast<ClearWindow*>(self)->resized_ = true;
        });
        graphics_.init(window_.native_handle(), "SenTwin Player");
        swapchain_started_ = true;
        swapchain_.init(&graphics_, window_.native_handle());
        create_present_semaphores();
        VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pool_info.queueFamilyIndex = graphics_.find_queue_families(graphics_.physical_device()).graphics_family.value();
        check_vk(vkCreateCommandPool(graphics_.device(), &pool_info, nullptr, &pool_), "Cannot create Player command pool.");
        VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocate.commandPool = pool_; allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; allocate.commandBufferCount = 1;
        check_vk(vkAllocateCommandBuffers(graphics_.device(), &allocate, &command_), "Cannot allocate Player command buffer.");
        VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        check_vk(vkCreateSemaphore(graphics_.device(), &semaphore, nullptr, &acquired_), "Cannot create Player acquire semaphore.");
        VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        check_vk(vkCreateFence(graphics_.device(), &fence, nullptr, &fence_), "Cannot create Player frame fence.");
        if (session_) {
            const auto result = session_->start(*input_);
            if (!result.success()) throw std::runtime_error(result.message);
        }
        auto previous = std::chrono::steady_clock::now();
        while (!window_.should_close()) {
            input_->begin_input_frame();
            input_->poll_platform_input();
            input_->publish_device_snapshot();
            uint32_t width = 0, height = 0;
            window_.framebuffer_size(width, height);
            if (window_.should_close()) { input_->end_input_frame(); break; }
            const auto now = std::chrono::steady_clock::now();
            const float delta = std::chrono::duration<float>(now - previous).count();
            previous = now;
            auto device = input_->device_snapshot();
            int logical_width = 0, logical_height = 0;
            glfwGetWindowSize(window_.native_handle(), &logical_width, &logical_height);
            const auto mouse = device.mouse_window_position();
            device.set_mouse_game_view_position({logical_width > 0 ? mouse.x * width / logical_width : 0,
                logical_height > 0 ? mouse.y * height / logical_height : 0});
            if (session_) session_->tick(device, delta, width, height);
            if (!width || !height) {
                input_->end_input_frame();
                // Do not pump events outside Begin/EndInputFrame while minimized.
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                continue;
            }
            if (resized_) recreate();
            draw();
            input_->end_input_frame();
        }
        check_vk(vkDeviceWaitIdle(graphics_.device()), "Cannot finish Player GPU work.");
        if (session_) session_->shutdown();
    }
private:
    void destroy_present_semaphores() noexcept {
        for (auto semaphore : presented_) if (semaphore) vkDestroySemaphore(graphics_.device(), semaphore, nullptr);
        presented_.clear();
    }
    void create_present_semaphores() {
        // Per swapchain image: reacquisition proves the previous present wait
        // consumed this semaphore. A graphics fence alone does not prove that.
        presented_.resize(swapchain_.framebuffers().size(), VK_NULL_HANDLE);
        VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        for (auto& semaphore : presented_)
            check_vk(vkCreateSemaphore(graphics_.device(), &info, nullptr, &semaphore), "Cannot create Player presentation semaphore.");
    }
    void recreate() {
        check_vk(vkDeviceWaitIdle(graphics_.device()), "Cannot retire Player resize resources.");
        destroy_present_semaphores();
        swapchain_.recreate();
        create_present_semaphores();
        resized_ = false;
    }
    void draw() {
        check_vk(vkWaitForFences(graphics_.device(), 1, &fence_, VK_TRUE, UINT64_MAX), "Player frame wait failed.");
        uint32_t image = 0;
        const auto acquired = vkAcquireNextImageKHR(graphics_.device(), swapchain_.swapchain(), UINT64_MAX, acquired_, VK_NULL_HANDLE, &image);
        if (acquired == VK_ERROR_OUT_OF_DATE_KHR) { resized_ = true; return; }
        if (acquired != VK_SUCCESS && acquired != VK_SUBOPTIMAL_KHR) check_vk(acquired, "Player cannot acquire a swapchain image.");
        check_vk(vkResetCommandBuffer(command_, 0), "Cannot reset Player frame command.");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        check_vk(vkBeginCommandBuffer(command_, &begin), "Cannot begin Player frame command.");
        const std::array<VkClearValue, 2> clear{{{{0.07f, 0.10f, 0.16f, 1.0f}}, {.depthStencil = {1.0f, 0}}}};
        VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        pass.renderPass = swapchain_.render_pass(); pass.framebuffer = swapchain_.framebuffers().at(image);
        pass.renderArea.extent = swapchain_.extent(); pass.clearValueCount = static_cast<uint32_t>(clear.size()); pass.pClearValues = clear.data();
        vkCmdBeginRenderPass(command_, &pass, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdEndRenderPass(command_);
        check_vk(vkEndCommandBuffer(command_), "Cannot end Player frame command.");
        const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.waitSemaphoreCount = 1; submit.pWaitSemaphores = &acquired_; submit.pWaitDstStageMask = &stage;
        submit.commandBufferCount = 1; submit.pCommandBuffers = &command_;
        submit.signalSemaphoreCount = 1; submit.pSignalSemaphores = &presented_[image];
        check_vk(vkResetFences(graphics_.device(), 1, &fence_), "Cannot reset Player frame fence.");
        check_vk(vkQueueSubmit(graphics_.graphics_queue(), 1, &submit, fence_), "Player GPU submission failed.");
        const auto swapchain = swapchain_.swapchain();
        VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        present.waitSemaphoreCount = 1; present.pWaitSemaphores = &presented_[image];
        present.swapchainCount = 1; present.pSwapchains = &swapchain; present.pImageIndices = &image;
        const auto result = vkQueuePresentKHR(graphics_.present_queue(), &present);
        if (result == VK_SUBOPTIMAL_KHR || result == VK_ERROR_OUT_OF_DATE_KHR || acquired == VK_SUBOPTIMAL_KHR) resized_ = true;
        else check_vk(result, "Player presentation failed.");
    }
    GlfwWindow window_;
    std::unique_ptr<sentwin::input::InputSystem> input_;
    PlayerSceneSession* session_ = nullptr; // Synchronous host ownership, never captured by a task.
    VulkanContext graphics_;
    VulkanSwapchain swapchain_;
    bool swapchain_started_ = false, resized_ = false;
    VkCommandPool pool_ = VK_NULL_HANDLE;
    VkCommandBuffer command_ = VK_NULL_HANDLE;
    VkSemaphore acquired_ = VK_NULL_HANDLE;
    VkFence fence_ = VK_NULL_HANDLE;
    std::vector<VkSemaphore> presented_;
};
}
void run_player_clear_window(const PlayerRuntimeContext& context, PlayerSceneSession* session) {
    if (session) run_player_scene_window(context, *session);
    else ClearWindow{}.run(context, nullptr);
}
} // namespace sentwin::player

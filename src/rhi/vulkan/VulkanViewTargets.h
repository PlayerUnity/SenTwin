#pragma once

#include "VulkanViewDisplaySystem.h"
#include "ViewDisplayBinding.h"

#include <cstdint>
#include <memory>
#include <stdexcept>

namespace sentwin::rhi::vulkan {

// Extent-dependent view attachments, not a frame-slot or swapchain-image
// allocation. Display borrows the HDR depth; both addresses remain stable
// while a complete generation moves between staging and publication.
class VulkanViewTargets {
public:
    struct Attachments {
        ~Attachments() {
            display_pass.cleanup();
            display.cleanup();
            hdr.cleanup();
        }
        Attachments(const Attachments&) = delete;
        Attachments& operator=(const Attachments&) = delete;
        VulkanOffscreenRenderTarget hdr;
        VulkanOffscreenRenderTarget display;
        VulkanViewDisplaySystem display_pass;
        ViewDisplaySource display_source() const noexcept {
            return {view, generation, display.extent(),
                {display.sampler(), display.color_image_view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
        }
    private:
        friend class VulkanViewTargets;
        Attachments(const VulkanViewTargets* owner, uint64_t generation)
            : owner(owner), view(owner->view()), generation(generation) {}
        const VulkanViewTargets* owner;
        RenderView view;
        uint64_t generation;
    };
    using Prepared = std::unique_ptr<Attachments>;

    explicit VulkanViewTargets(RenderView view) : view_(view) {}
    VulkanViewTargets(const VulkanViewTargets&) = delete;
    VulkanViewTargets& operator=(const VulkanViewTargets&) = delete;

    RenderView view() const noexcept { return view_; }
    uint64_t generation() const noexcept { return generation_; }
    bool ready() const noexcept { return bool(current_); }
    VkExtent2D extent() const noexcept { return current_ ? current_->hdr.extent() : VkExtent2D{}; }
    const Attachments& current() const noexcept { return *current_; }

    // No current attachment, descriptor or history is edited during prepare.
    Prepared prepare(VulkanContext* context, VkExtent2D size, VkFormat format,
        const std::filesystem::path& shaders, bool readback = false, bool request_msaa = false) const {
        const auto old = extent();
        if (!size.width || !size.height || (ready() && old.width == size.width && old.height == size.height))
            return {};
        Prepared candidate(new Attachments(this, generation() + 1));
        candidate->hdr.init(context, size.width, size.height, readback, format, nullptr, request_msaa);
        candidate->display.init(context, size.width, size.height, readback,
            VK_FORMAT_R8G8B8A8_SRGB, &candidate->hdr);
        candidate->display_pass.initialize(context, candidate->hdr, candidate->display, shaders);
        if (ready() && (candidate->hdr.color_format() != current_->hdr.color_format() ||
            candidate->hdr.depth_format() != current_->hdr.depth_format() ||
            candidate->hdr.sample_count() != current_->hdr.sample_count()))
            throw std::runtime_error("View replacement changed render pass compatibility");
        return candidate;
    }

    // Viewport resize uses the existing fence wait and passes those exact
    // fences here. Empty is reserved for initialization or an already-drained
    // swapchain rebuild. The caller keeps previous alive until old dependent
    // bindings are removed; no frame-count based retirement.
    bool publish(Prepared& candidate, Prepared& previous, VkDevice device,
        std::span<const VkFence> completed_users) noexcept {
        if (!candidate || previous || candidate->owner != this ||
            candidate->generation != generation() + 1)
            return false;
        for (const auto fence : completed_users)
            if (fence && vkGetFenceStatus(device, fence) != VK_SUCCESS) return false;
        previous = std::move(current_);
        current_ = std::move(candidate);
        generation_ = current_->generation;
        return true;
    }

    void cleanup_after_gpu_completion() noexcept { current_.reset(); ++generation_; }

private:
    RenderView view_;
    uint64_t generation_ = 0;
    Prepared current_;
};

} // namespace sentwin::rhi::vulkan

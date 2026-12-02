#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vulkan/vulkan.h>

namespace sentwin::rhi::vulkan {

enum class RenderView { Scene, Game };
constexpr std::size_t view_index(RenderView view) noexcept { return view == RenderView::Scene ? 0 : 1; }

// Value identity of the sampleable SDR color, not proof that it was written
// this frame. Resource owners may use it to prepare a sampling descriptor.
struct ViewDisplaySource {
    RenderView view = RenderView::Scene;
    std::uint64_t generation = 0;
    VkExtent2D extent{};
    VkDescriptorImageInfo image{};

    bool valid() const noexcept { return generation && extent.width && extent.height && image.sampler && image.imageView; }
    bool operator==(const ViewDisplaySource& other) const noexcept {
        return view == other.view && generation == other.generation &&
            extent.width == other.extent.width && extent.height == other.extent.height &&
            image.imageView == other.image.imageView && image.sampler == other.image.sampler &&
            image.imageLayout == other.image.imageLayout;
    }
};

// Command-local result, returned only after Display and all enabled layers
// are recorded. Neither this nor the binding owns the source image.
using RecordedViewDisplay = std::optional<ViewDisplaySource>;

struct ViewDisplayBinding {
    ViewDisplaySource source;
    VkDescriptorSet set = VK_NULL_HANDLE;

    bool samples(const ViewDisplaySource& output) const noexcept { return set && output.valid() && source == output; }
    bool samples(const RecordedViewDisplay& output) const noexcept {
        return output && samples(*output);
    }
};

} // namespace sentwin::rhi::vulkan

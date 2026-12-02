#pragma once

#include "VulkanPointShadowSystem.h"
#include "VulkanSpotShadowSystem.h"
#include "VulkanViewTargets.h"

namespace sentwin::rhi::vulkan {

// Borrowed for one command recording. The host has waited for this acquired
// image; image_index is NOT the frame slot used by the depth passes.
struct SceneLightingViewBinding {
    RenderView view;
    std::uint32_t image_index;
    VkDescriptorSet descriptor_set;

    std::size_t view_index() const noexcept { return view == RenderView::Scene ? 0 : 1; }
};

// The selection is the order uploaded to this exact view/image, not shadow
// budget order. Each shadow system resolves its own current ready tokens.
inline void write_local_shadow_receivers(const SceneLightingViewBinding& receiver,
    const scene::LocalLightStatistics& selected, const ShadowMapResources& fallback,
    VulkanLocalShadowResources& resources, VulkanSpotShadowSystem& spots,
    VulkanPointShadowSystem& points, std::uint64_t serial) {
    spots.write_view(receiver.view_index(), receiver.image_index, receiver.descriptor_set,
        selected, fallback, resources, serial);
    points.write_view(receiver.view_index(), receiver.image_index, receiver.descriptor_set,
        selected, fallback, resources, serial);
}

} // namespace sentwin::rhi::vulkan

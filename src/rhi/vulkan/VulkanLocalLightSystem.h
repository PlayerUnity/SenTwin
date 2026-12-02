#pragma once

#include "../../scene/LocalLightViewBuilder.h"
#include <vulkan/vulkan.h>
#include <array>
#include <vector>

namespace sentwin::rhi::vulkan {

// Owns buffers, not descriptor sets or Scene state. The renderer must wait for
// the acquired image's fence before upload, and retire users before cleanup.
class VulkanLocalLightSystem {
public:
    VulkanLocalLightSystem() = default;
    ~VulkanLocalLightSystem();
    VulkanLocalLightSystem(const VulkanLocalLightSystem&) = delete;
    VulkanLocalLightSystem& operator=(const VulkanLocalLightSystem&) = delete;
    void initialize(VkPhysicalDevice physical, VkDevice device, std::size_t image_count);
    void cleanup();
    VkDescriptorBufferInfo descriptor(std::size_t view, std::size_t image) const;
    // Order uploaded to this image. Borrow until the next update of this view.
    const scene::LocalLightStatistics& update(std::size_t view, std::size_t image,
        std::span<const scene::LocalLightRenderData> lights, std::uint64_t scope,
        std::uint64_t generation, const scene::LocalLightView& camera);
    // Testable upload primitive; same fence contract as update. Returns true only
    // when bytes change. No allocation, descriptor update, or synchronization.
    bool upload(std::size_t view, std::size_t image, const scene::LocalLightUniform& value);
    const scene::LocalLightStatistics& statistics(std::size_t view) const;
    std::uint64_t bytes_uploaded() const { return bytes_uploaded_; }
private:
    struct Slot {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        void* mapped = nullptr;
        scene::LocalLightUniform previous{};
    };
    VkDevice device_ = VK_NULL_HANDLE;
    std::array<std::vector<Slot>, 2> slots_;
    std::array<scene::LocalLightViewBuilder, 2> builders_;
    std::uint64_t bytes_uploaded_ = 0;
};
} // namespace sentwin::rhi::vulkan

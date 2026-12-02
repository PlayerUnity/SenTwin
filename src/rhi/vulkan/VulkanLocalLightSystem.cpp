#include "VulkanLocalLightSystem.h"
#include "../../VulkanBufferUtils.h"
#include <cstring>
#include <stdexcept>

namespace sentwin::rhi::vulkan {
VulkanLocalLightSystem::~VulkanLocalLightSystem() { cleanup(); }

void VulkanLocalLightSystem::initialize(VkPhysicalDevice physical, VkDevice device, std::size_t images) {
    cleanup();
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physical, &properties);
    if (!images || properties.limits.maxUniformBufferRange < sizeof(scene::LocalLightUniform))
        throw std::runtime_error("Local light uniform buffer exceeds device limits");
    device_ = device;
    try {
        for (auto& view : slots_) {
            view.resize(images);
            for (auto& slot : view) {
                create_vulkan_buffer(physical, device_, sizeof(slot.previous),
                    VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    slot.buffer, slot.memory);
                if (vkMapMemory(device_, slot.memory, 0, sizeof(slot.previous), 0, &slot.mapped) != VK_SUCCESS)
                    throw std::runtime_error("Cannot map local light uniform buffer");
                std::memcpy(slot.mapped, &slot.previous, sizeof(slot.previous));
            }
        }
    } catch (...) {
        cleanup();
        throw;
    }
}

void VulkanLocalLightSystem::cleanup() {
    for (auto& view : slots_) {
        for (auto& slot : view) {
            if (slot.mapped) vkUnmapMemory(device_, slot.memory);
            if (slot.buffer) vkDestroyBuffer(device_, slot.buffer, nullptr);
            if (slot.memory) vkFreeMemory(device_, slot.memory, nullptr);
        }
        view.clear();
    }
    device_ = VK_NULL_HANDLE;
    builders_ = {};
    bytes_uploaded_ = 0;
}

VkDescriptorBufferInfo VulkanLocalLightSystem::descriptor(std::size_t view, std::size_t image) const {
    return {slots_.at(view).at(image).buffer, 0, sizeof(scene::LocalLightUniform)};
}

bool VulkanLocalLightSystem::upload(std::size_t view, std::size_t image, const scene::LocalLightUniform& value) {
    if (value.header.x > scene::local_light_upload_limit)
        throw std::invalid_argument("Local light upload count exceeds ABI budget");
    auto& slot = slots_.at(view).at(image);
    if (std::memcmp(&slot.previous, &value, sizeof(value)) == 0) return false;
    std::memcpy(slot.mapped, &value, sizeof(value));
    slot.previous = value;
    bytes_uploaded_ += sizeof(value);
    return true;
}

const scene::LocalLightStatistics& VulkanLocalLightSystem::update(std::size_t view, std::size_t image,
    std::span<const scene::LocalLightRenderData> lights, std::uint64_t scope,
    std::uint64_t generation, const scene::LocalLightView& camera) {
    auto& builder = builders_.at(view);
    upload(view, image, builder.build(lights, scope, generation, camera));
    return builder.statistics();
}

const scene::LocalLightStatistics& VulkanLocalLightSystem::statistics(std::size_t view) const {
    return builders_.at(view).statistics();
}
} // namespace sentwin::rhi::vulkan

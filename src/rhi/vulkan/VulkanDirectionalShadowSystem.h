#pragma once

#include "../../VulkanCommon.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace sentwin::rhi::vulkan {

class VulkanDirectionalShadowDepthPass;

enum class ShadowMapResourceStatus : std::uint8_t {
    Success,
    NoChange,
    InvalidResolution,
    UnsupportedFormat,
    CreationFailed,
    NotInitialized,
    BudgetExceeded,
};

struct ShadowMapResourceResult {
    ShadowMapResourceStatus status = ShadowMapResourceStatus::Success;
    std::string diagnostic;

    bool success() const {
        return status == ShadowMapResourceStatus::Success ||
            status == ShadowMapResourceStatus::NoChange;
    }
};

struct ShadowMapResources {
    VkImage depth_image = VK_NULL_HANDLE;
    VkDeviceMemory depth_memory = VK_NULL_HANDLE;
    VkImageView depth_view = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    VkSampler raw_sampler = VK_NULL_HANDLE;
    VkRenderPass render_pass = VK_NULL_HANDLE;
    VkFramebuffer framebuffer = VK_NULL_HANDLE;
    VkDescriptorImageInfo descriptor{};
    VkDescriptorImageInfo raw_descriptor{};
    VkFormat depth_format = VK_FORMAT_UNDEFINED;
    std::uint32_t resolution = 0;
    bool hardware_compare = false;
    std::uint64_t allocated_bytes = 0;
    std::vector<std::uint64_t> frame_last_use_serial;

    bool valid() const {
        return depth_image != VK_NULL_HANDLE &&
            depth_view != VK_NULL_HANDLE && sampler != VK_NULL_HANDLE &&
            raw_sampler != VK_NULL_HANDLE &&
            render_pass != VK_NULL_HANDLE && framebuffer != VK_NULL_HANDLE;
    }
    std::uint64_t last_use_serial() const;
};

class IDirectionalShadowResourceBackend {
public:
    virtual ~IDirectionalShadowResourceBackend() = default;
    virtual ShadowMapResourceResult create(
        VkPhysicalDevice physical_device,
        VkDevice device,
        std::uint32_t resolution,
        std::uint32_t frames_in_flight,
        ShadowMapResources& output) = 0;
    virtual void destroy(VkDevice device, ShadowMapResources& resources) = 0;
    // Opt-in bounded allocation. Legacy test backends need not implement it.
    virtual ShadowMapResourceResult create_bounded(VkPhysicalDevice, VkDevice,
        std::uint32_t, std::uint32_t, std::uint64_t, ShadowMapResources&) {
        return {ShadowMapResourceStatus::CreationFailed,"Backend does not support bounded allocation"};
    }
};

std::unique_ptr<IDirectionalShadowResourceBackend> make_shadow_resource_backend();

class VulkanDirectionalShadowSystem {
public:
    explicit VulkanDirectionalShadowSystem(
        std::unique_ptr<IDirectionalShadowResourceBackend> backend = {});
    ~VulkanDirectionalShadowSystem();

    VulkanDirectionalShadowSystem(const VulkanDirectionalShadowSystem&) = delete;
    VulkanDirectionalShadowSystem& operator=(
        const VulkanDirectionalShadowSystem&) = delete;

    ShadowMapResourceResult initialize(
        VkPhysicalDevice physical_device,
        VkDevice device,
        std::uint32_t initial_resolution,
        std::uint32_t frames_in_flight);
    ShadowMapResourceResult request_resolution(std::uint32_t resolution);
    ShadowMapResourceResult commit_pending(std::uint64_t submission_serial);
    ShadowMapResourceResult initialize_depth_pass(
        const std::filesystem::path& shader_root,
        VkDescriptorSetLayout material_layout = VK_NULL_HANDLE);
    void mark_used(std::uint32_t frame_slot, std::uint64_t submission_serial);
    std::size_t collect_retired(std::uint64_t completed_serial);
    void retire_current(std::uint64_t submission_serial);
    void shutdown(bool device_idle);

    bool enabled() const { return current_.valid(); }
    const ShadowMapResources& resources() const { return current_; }
    const VkDescriptorImageInfo* descriptor_image_info() const {
        return enabled() ? &current_.descriptor : nullptr;
    }
    const VkDescriptorImageInfo* raw_descriptor_image_info() const {
        return enabled() ? &current_.raw_descriptor : nullptr;
    }
    std::size_t retired_count() const { return retired_.size(); }
    std::uint32_t pending_resolution() const { return pending_resolution_; }
    VulkanDirectionalShadowDepthPass* depth_pass() {
        return depth_pass_.get();
    }

private:
    struct RetiredResources {
        ShadowMapResources resources;
        std::uint64_t retire_after_serial = 0;
    };

    void retire(ShadowMapResources resources, std::uint64_t serial);

    std::unique_ptr<IDirectionalShadowResourceBackend> backend_;
    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    std::uint32_t frames_in_flight_ = 0;
    std::uint32_t pending_resolution_ = 0;
    ShadowMapResources current_;
    std::vector<RetiredResources> retired_;
    std::unique_ptr<VulkanDirectionalShadowDepthPass> depth_pass_;
};

} // namespace sentwin::rhi::vulkan

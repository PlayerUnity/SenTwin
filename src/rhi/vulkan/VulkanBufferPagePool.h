#pragma once

#include "GpuPageAllocator.h"

#include <array>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace sentwin::rhi::vulkan {

enum class VulkanBufferPageType : uint8_t {
    Vertex,
    Index,
    Meshlet,
    Indirect,
    TextureUpload,
    Count,
};

struct VulkanBufferPageTypeConfig {
    VkDeviceSize page_size = 0;
    VkDeviceSize maximum_budget = 0;
    VkBufferUsageFlags usage = 0;
    VkMemoryPropertyFlags memory_properties = 0;
};

using VulkanBufferPagePoolConfig = std::array<
    VulkanBufferPageTypeConfig,
    static_cast<size_t>(VulkanBufferPageType::Count)>;

struct VulkanBufferPageResource {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
};

struct VulkanBufferPageAllocation {
    VulkanBufferPageType type = VulkanBufferPageType::Vertex;
    GpuAllocationHandle handle;
    GpuBufferRange range;
};

struct VulkanBufferPagePoolStatistics {
    uint64_t page_count = 0;
    VkDeviceSize allocated_bytes = 0;
    VkDeviceSize used_bytes = 0;
    VkDeviceSize free_bytes = 0;
    VkDeviceSize largest_free_range = 0;
    VkDeviceSize fragmented_bytes = 0;
    uint64_t allocation_count = 0;
    uint64_t reuse_count = 0;
    uint64_t failed_allocation_count = 0;
};

class VulkanBufferPagePool {
public:
    using CreatePageCallback = std::function<bool(
        VulkanBufferPageType,
        const VulkanBufferPageTypeConfig&,
        VulkanBufferPageResource&,
        std::string*)>;
    using DestroyPageCallback =
        std::function<void(const VulkanBufferPageResource&)>;

    VulkanBufferPagePool() = default;
    ~VulkanBufferPagePool();
    VulkanBufferPagePool(const VulkanBufferPagePool&) = delete;
    VulkanBufferPagePool& operator=(const VulkanBufferPagePool&) = delete;

    static VulkanBufferPagePoolConfig default_config();
    bool init(
        VkPhysicalDevice physical_device,
        VkDevice device,
        VulkanBufferPagePoolConfig config = default_config(),
        std::string* error = nullptr);
    void init_for_testing(
        VulkanBufferPagePoolConfig config,
        CreatePageCallback create_page = {},
        DestroyPageCallback destroy_page = {});

    std::optional<VulkanBufferPageAllocation> allocate(
        VulkanBufferPageType type,
        VkDeviceSize size,
        VkDeviceSize alignment = 1,
        std::string* error = nullptr);
    bool release(const GpuAllocationHandle& handle);
    std::optional<GpuBufferRange> resolve(
        const GpuAllocationHandle& handle) const;
    bool validate_range(const GpuBufferRange& range) const;
    // Fresh allocation resolution and exact range identity under one pool lock.
    bool validate_allocation(const GpuAllocationHandle& handle,
                             const GpuBufferRange& range) const;
    size_t validate_allocations(std::span<const GpuAllocationValidation> queries) const;

    bool add_pending_upload(GpuPageId page);
    bool complete_pending_upload(GpuPageId page);
    bool retain_gpu_use(GpuPageId page);
    bool release_gpu_use(GpuPageId page);
    size_t trim_empty_pages();
    bool shutdown();

    VulkanBufferPagePoolStatistics statistics() const;
    VulkanBufferPagePoolStatistics statistics(
        VulkanBufferPageType type) const;
    bool initialized() const;

private:
    struct Page {
        VulkanBufferPageType type = VulkanBufferPageType::Vertex;
        GpuPageId id;
        VulkanBufferPageResource resource;
        VkDeviceSize capacity = 0;
        uint32_t pending_upload_count = 0;
        uint32_t gpu_use_count = 0;
    };

    static size_t type_index(VulkanBufferPageType type);
    Page* find_page(GpuPageId id);
    const Page* find_page(GpuPageId id) const;
    bool create_page(
        VulkanBufferPageType type,
        VkDeviceSize minimum_size,
        Page*& page,
        std::string* error);
    bool create_vulkan_page(
        VulkanBufferPageType type,
        const VulkanBufferPageTypeConfig& config,
        VulkanBufferPageResource& resource,
        std::string* error);
    void destroy_page_resource(const Page& page);
    VulkanBufferPagePoolStatistics statistics_locked(
        std::optional<VulkanBufferPageType> type) const;

    mutable std::mutex mutex_;
    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VulkanBufferPagePoolConfig config_{};
    GpuPageAllocator allocator_;
    std::vector<Page> pages_;
    std::array<uint64_t,
        static_cast<size_t>(VulkanBufferPageType::Count)> reuse_counts_{};
    std::array<uint64_t,
        static_cast<size_t>(VulkanBufferPageType::Count)>
        failed_allocation_counts_{};
    CreatePageCallback create_page_callback_;
    DestroyPageCallback destroy_page_callback_;
    uintptr_t next_fake_handle_ = 1;
    bool testing_ = false;
    bool initialized_ = false;
};

const char* vulkan_buffer_page_type_name(VulkanBufferPageType type);

} // namespace sentwin::rhi::vulkan

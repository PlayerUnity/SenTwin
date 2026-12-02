#pragma once

#include "../../VulkanCommon.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace sentwin::rhi::vulkan {

inline constexpr VkDeviceSize kDefaultStagingPoolBudget =
    64ull * 1024ull * 1024ull;

struct StagingBufferPoolStatistics {
    uint64_t allocation_count = 0;
    uint64_t reuse_count = 0;
    uint64_t discard_count = 0;
    uint64_t peak_bytes = 0;
    uint64_t current_bytes = 0;
};

struct StagingBufferAllocation {
    VkBuffer buffer = VK_NULL_HANDLE;
    void* mapped = nullptr;
    VkDeviceSize size = 0;

private:
    friend class StagingBufferPool;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    bool in_use = false;
    uint64_t last_use = 0;
    std::vector<std::byte> test_storage;
};

class StagingBufferPool {
public:
    StagingBufferPool() = default;
    ~StagingBufferPool();
    StagingBufferPool(const StagingBufferPool&) = delete;
    StagingBufferPool& operator=(const StagingBufferPool&) = delete;

    bool init(
        VkPhysicalDevice physical_device,
        VkDevice device,
        VkDeviceSize budget = kDefaultStagingPoolBudget,
        std::string* error = nullptr);
    void init_for_testing(
        VkDeviceSize budget = kDefaultStagingPoolBudget);
    StagingBufferAllocation* acquire(
        VkDeviceSize minimum_size,
        std::string* error = nullptr);
    void release(StagingBufferAllocation* allocation);
    void trim_to_budget();
    void shutdown();

    VkDeviceSize budget() const { return budget_; }
    StagingBufferPoolStatistics statistics() const;
    static VkDeviceSize size_class(VkDeviceSize minimum_size);

private:
    bool allocate(
        VkDeviceSize size,
        StagingBufferAllocation*& allocation,
        std::string* error);
    void discard(size_t index);

    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkDeviceSize budget_ = kDefaultStagingPoolBudget;
    uint64_t use_serial_ = 0;
    bool testing_ = false;
    std::vector<std::unique_ptr<StagingBufferAllocation>> allocations_;
    StagingBufferPoolStatistics statistics_;
};

} // namespace sentwin::rhi::vulkan

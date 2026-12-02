#pragma once

#include "../../VulkanCommon.h"

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <vector>
#include <unordered_map>

namespace sentwin::rhi::vulkan {

struct GpuPageId {
    uint32_t value = 0;

    bool valid() const { return value != 0; }
    auto operator<=>(const GpuPageId&) const = default;
};

enum class AllocationState : uint8_t {
    Free,
    Allocated,
    Released,
};

struct GpuAllocationHandle {
    GpuPageId page_id;
    VkDeviceSize offset = 0;
    VkDeviceSize size = 0;
    uint64_t generation = 0;

    bool valid() const {
        return page_id.valid() && size > 0 && generation != 0;
    }
    auto operator<=>(const GpuAllocationHandle&) const = default;
};

struct GpuBufferRange {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceSize offset = 0;
    VkDeviceSize size = 0;
    VkDeviceSize alignment = 1;
    GpuPageId page_id;
    uint64_t generation = 0;

    bool valid() const {
        return page_id.valid() && size > 0 && alignment > 0 &&
            generation != 0;
    }
};

// Value-only query. Validation results never survive the allocator lock.
struct GpuAllocationValidation {
    GpuAllocationHandle handle;
    GpuBufferRange range;
};

struct GpuPageStatistics {
    VkDeviceSize capacity_bytes = 0;
    VkDeviceSize used_bytes = 0;
    VkDeviceSize free_bytes = 0;
    VkDeviceSize largest_free_range = 0;
    VkDeviceSize fragmented_bytes = 0;
    uint64_t allocation_count = 0;
    uint64_t release_count = 0;
    uint64_t failed_allocation_count = 0;
    uint32_t active_allocations = 0;
    uint32_t free_range_count = 0;
};

class GpuPage {
public:
    GpuPage(GpuPageId id, VkBuffer buffer, VkDeviceSize capacity);

    GpuPageId id() const { return id_; }
    VkBuffer buffer() const { return buffer_; }
    VkDeviceSize capacity() const { return capacity_; }
    GpuPageStatistics statistics() const;

private:
    friend class GpuPageAllocator;

    struct FreeRange {
        VkDeviceSize offset = 0;
        VkDeviceSize size = 0;
    };
    struct AllocationRecord {
        VkDeviceSize size = 0;
        VkDeviceSize alignment = 1;
        uint64_t generation = 0;
        AllocationState state = AllocationState::Free;
    };

    std::optional<GpuAllocationHandle> allocate(
        VkDeviceSize size,
        VkDeviceSize alignment);
    bool release(const GpuAllocationHandle& handle);
    std::optional<GpuBufferRange> resolve(
        const GpuAllocationHandle& handle) const;
    void insert_and_merge_free_range(FreeRange range);
    bool contains(const GpuAllocationHandle& handle) const;

    GpuPageId id_;
    VkBuffer buffer_ = VK_NULL_HANDLE;
    VkDeviceSize capacity_ = 0;
    uint64_t next_generation_ = 1;
    uint64_t allocation_count_ = 0;
    uint64_t release_count_ = 0;
    uint64_t failed_allocation_count_ = 0;
    std::vector<FreeRange> free_ranges_;
    std::map<VkDeviceSize, AllocationRecord> allocations_;
};

struct GpuPageAllocatorStatistics {
    VkDeviceSize capacity_bytes = 0;
    VkDeviceSize used_bytes = 0;
    VkDeviceSize free_bytes = 0;
    VkDeviceSize largest_free_range = 0;
    VkDeviceSize fragmented_bytes = 0;
    uint64_t allocation_count = 0;
    uint64_t release_count = 0;
    uint64_t failed_allocation_count = 0;
    uint32_t page_count = 0;
    uint32_t active_allocations = 0;
};

class GpuPageAllocator {
public:
    GpuPageId add_page(VkBuffer buffer, VkDeviceSize capacity);
    std::optional<GpuAllocationHandle> allocate(
        VkDeviceSize size,
        VkDeviceSize alignment = 1);
    std::optional<GpuAllocationHandle> allocate_from_page(
        GpuPageId page,
        VkDeviceSize size,
        VkDeviceSize alignment = 1);
    bool release(const GpuAllocationHandle& handle);
    bool remove_empty_page(GpuPageId page);
    std::optional<GpuBufferRange> resolve(
        const GpuAllocationHandle& handle) const;
    bool validate_range(const GpuBufferRange& range) const;
    // Returns first invalid query, or queries.size(). Fresh validation per call.
    size_t validate_allocations(std::span<const GpuAllocationValidation> queries) const;
    std::optional<GpuPageStatistics> page_statistics(GpuPageId id) const;
    GpuPageAllocatorStatistics statistics() const;
    void clear();

private:
    GpuPage* find_page(GpuPageId id);
    const GpuPage* find_page(GpuPageId id) const;

    mutable std::mutex mutex_;
    uint32_t next_page_id_ = 1;
    std::vector<std::unique_ptr<GpuPage>> pages_;
    // Numeric positions only; rebuilt after erasure. Does not own GPU resources.
    std::unordered_map<uint32_t, size_t> page_positions_;
};

} // namespace sentwin::rhi::vulkan

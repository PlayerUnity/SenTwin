#include "StagingBufferPool.h"

#include "../../VulkanBufferUtils.h"

#include <algorithm>
#include <array>
#include <limits>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) *error = message;
}

} // namespace

namespace sentwin::rhi::vulkan {

StagingBufferPool::~StagingBufferPool() {
    shutdown();
}

VkDeviceSize StagingBufferPool::size_class(VkDeviceSize minimum_size) {
    constexpr std::array<VkDeviceSize, 7> classes{
        4ull * 1024ull,
        16ull * 1024ull,
        64ull * 1024ull,
        256ull * 1024ull,
        1ull * 1024ull * 1024ull,
        4ull * 1024ull * 1024ull,
        16ull * 1024ull * 1024ull};
    for (VkDeviceSize candidate : classes) {
        if (minimum_size <= candidate) return candidate;
    }
    return minimum_size;
}

bool StagingBufferPool::init(
    VkPhysicalDevice physical_device,
    VkDevice device,
    VkDeviceSize budget,
    std::string* error) {
    shutdown();
    if (physical_device == VK_NULL_HANDLE ||
        device == VK_NULL_HANDLE || budget == 0) {
        set_error(error, "Invalid StagingBufferPool initialization");
        return false;
    }
    physical_device_ = physical_device;
    device_ = device;
    budget_ = budget;
    statistics_ = {};
    return true;
}

void StagingBufferPool::init_for_testing(VkDeviceSize budget) {
    shutdown();
    testing_ = true;
    budget_ = budget;
    statistics_ = {};
}

bool StagingBufferPool::allocate(
    VkDeviceSize size,
    StagingBufferAllocation*& allocation,
    std::string* error) {
    auto created = std::make_unique<StagingBufferAllocation>();
    created->size = size;
    try {
        if (testing_) {
            created->test_storage.resize(static_cast<size_t>(size));
            created->mapped = created->test_storage.data();
            created->buffer = reinterpret_cast<VkBuffer>(
                static_cast<uintptr_t>(allocations_.size() + 1));
        } else {
            create_vulkan_buffer(
                physical_device_,
                device_,
                size,
                VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                    VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                created->buffer,
                created->memory);
            const VkResult map_result = vkMapMemory(
                device_, created->memory, 0, size, 0, &created->mapped);
            if (map_result != VK_SUCCESS) {
                vkDestroyBuffer(device_, created->buffer, nullptr);
                vkFreeMemory(device_, created->memory, nullptr);
                set_error(error, "Cannot persistently map Staging Buffer");
                return false;
            }
        }
    } catch (const std::exception& exception) {
        set_error(error, exception.what());
        return false;
    }
    created->in_use = true;
    created->last_use = ++use_serial_;
    allocation = created.get();
    allocations_.push_back(std::move(created));
    ++statistics_.allocation_count;
    statistics_.current_bytes += size;
    statistics_.peak_bytes =
        std::max(statistics_.peak_bytes, statistics_.current_bytes);
    return true;
}

StagingBufferAllocation* StagingBufferPool::acquire(
    VkDeviceSize minimum_size,
    std::string* error) {
    if (minimum_size == 0) {
        set_error(error, "Staging Buffer request size cannot be zero");
        return nullptr;
    }
    const VkDeviceSize requested_class = size_class(minimum_size);
    auto best = allocations_.end();
    for (auto iterator = allocations_.begin();
         iterator != allocations_.end(); ++iterator) {
        if (!(*iterator)->in_use &&
            (*iterator)->size >= requested_class &&
            (best == allocations_.end() ||
             (*iterator)->size < (*best)->size)) {
            best = iterator;
        }
    }
    if (best != allocations_.end()) {
        (*best)->in_use = true;
        (*best)->last_use = ++use_serial_;
        ++statistics_.reuse_count;
        return best->get();
    }

    while (statistics_.current_bytes + requested_class > budget_) {
        auto oldest = allocations_.end();
        for (auto iterator = allocations_.begin();
             iterator != allocations_.end(); ++iterator) {
            if (!(*iterator)->in_use &&
                (oldest == allocations_.end() ||
                 (*iterator)->last_use < (*oldest)->last_use))
                oldest = iterator;
        }
        if (oldest == allocations_.end()) break;
        discard(static_cast<size_t>(
            std::distance(allocations_.begin(), oldest)));
    }
    StagingBufferAllocation* allocation = nullptr;
    return allocate(requested_class, allocation, error)
        ? allocation
        : nullptr;
}

void StagingBufferPool::release(StagingBufferAllocation* allocation) {
    if (!allocation || !allocation->in_use) return;
    allocation->in_use = false;
    allocation->last_use = ++use_serial_;
    trim_to_budget();
}

void StagingBufferPool::discard(size_t index) {
    if (index >= allocations_.size() || allocations_[index]->in_use) return;
    auto& allocation = *allocations_[index];
    if (!testing_) {
        if (allocation.mapped)
            vkUnmapMemory(device_, allocation.memory);
        if (allocation.buffer != VK_NULL_HANDLE)
            vkDestroyBuffer(device_, allocation.buffer, nullptr);
        if (allocation.memory != VK_NULL_HANDLE)
            vkFreeMemory(device_, allocation.memory, nullptr);
    }
    statistics_.current_bytes -= allocation.size;
    ++statistics_.discard_count;
    allocations_.erase(allocations_.begin() + index);
}

void StagingBufferPool::trim_to_budget() {
    while (statistics_.current_bytes > budget_) {
        auto oldest = allocations_.end();
        for (auto iterator = allocations_.begin();
             iterator != allocations_.end(); ++iterator) {
            if (!(*iterator)->in_use &&
                (oldest == allocations_.end() ||
                 (*iterator)->last_use < (*oldest)->last_use))
                oldest = iterator;
        }
        if (oldest == allocations_.end()) return;
        discard(static_cast<size_t>(
            std::distance(allocations_.begin(), oldest)));
    }
}

void StagingBufferPool::shutdown() {
    for (size_t index = allocations_.size(); index > 0; --index) {
        allocations_[index - 1]->in_use = false;
        discard(index - 1);
    }
    allocations_.clear();
    physical_device_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
    testing_ = false;
    statistics_.current_bytes = 0;
}

StagingBufferPoolStatistics StagingBufferPool::statistics() const {
    return statistics_;
}

} // namespace sentwin::rhi::vulkan

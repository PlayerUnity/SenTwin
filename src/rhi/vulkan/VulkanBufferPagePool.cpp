#include "VulkanBufferPagePool.h"
#include "../../core/FrameDiagnostics.h"

#include <algorithm>
#include <limits>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) *error = message;
}

std::optional<uint32_t> find_memory_type(
    VkPhysicalDevice physical_device,
    uint32_t type_filter,
    VkMemoryPropertyFlags properties) {
    VkPhysicalDeviceMemoryProperties memory_properties{};
    vkGetPhysicalDeviceMemoryProperties(
        physical_device, &memory_properties);
    for (uint32_t index = 0;
         index < memory_properties.memoryTypeCount;
         ++index) {
        if ((type_filter & (1u << index)) != 0 &&
            (memory_properties.memoryTypes[index].propertyFlags &
             properties) == properties) {
            return index;
        }
    }
    return std::nullopt;
}

} // namespace

namespace nexus::rhi::vulkan {

const char* vulkan_buffer_page_type_name(VulkanBufferPageType type) {
    switch (type) {
    case VulkanBufferPageType::Vertex: return "Vertex";
    case VulkanBufferPageType::Index: return "Index";
    case VulkanBufferPageType::Meshlet: return "Meshlet";
    case VulkanBufferPageType::Indirect: return "Indirect";
    case VulkanBufferPageType::TextureUpload: return "TextureUpload";
    case VulkanBufferPageType::Count: break;
    }
    return "Unknown";
}

VulkanBufferPagePool::~VulkanBufferPagePool() {
    shutdown();
}

size_t VulkanBufferPagePool::type_index(
    VulkanBufferPageType type) {
    return static_cast<size_t>(type);
}

VulkanBufferPagePoolConfig VulkanBufferPagePool::default_config() {
    constexpr VkDeviceSize mb = 1024ull * 1024ull;
    VulkanBufferPagePoolConfig result{};
    result[type_index(VulkanBufferPageType::Vertex)] = {
        64 * mb, 512 * mb,
        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
            VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT};
    result[type_index(VulkanBufferPageType::Index)] = {
        64 * mb, 512 * mb,
        VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
            VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT};
    result[type_index(VulkanBufferPageType::Meshlet)] = {
        32 * mb, 256 * mb,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
            VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT};
    result[type_index(VulkanBufferPageType::Indirect)] = {
        16 * mb, 128 * mb,
        VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
            VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT};
    result[type_index(VulkanBufferPageType::TextureUpload)] = {
        16 * mb, 64 * mb,
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
            VK_MEMORY_PROPERTY_HOST_COHERENT_BIT};
    return result; 
}

bool VulkanBufferPagePool::init(
    VkPhysicalDevice physical_device,
    VkDevice device,
    VulkanBufferPagePoolConfig config,
    std::string* error) {
    std::scoped_lock lock(mutex_);
    if (initialized_ || physical_device == VK_NULL_HANDLE ||
        device == VK_NULL_HANDLE) {
        set_error(error, "VulkanBufferPagePool init arguments are invalid");
        return false;
    }
    for (const auto& type_config : config) {
        if (type_config.page_size == 0 ||
            type_config.maximum_budget < type_config.page_size ||
            type_config.usage == 0) {
            set_error(error, "VulkanBufferPagePool configuration is invalid");
            return false;
        }
    }
    physical_device_ = physical_device;
    device_ = device;
    config_ = config;
    initialized_ = true;
    return true;
}

void VulkanBufferPagePool::init_for_testing(
    VulkanBufferPagePoolConfig config,
    CreatePageCallback create_page,
    DestroyPageCallback destroy_page) {
    std::scoped_lock lock(mutex_);
    config_ = config;
    create_page_callback_ = std::move(create_page);
    destroy_page_callback_ = std::move(destroy_page);
    testing_ = true;
    initialized_ = true;
}




std::optional<VulkanBufferPageAllocation>
VulkanBufferPagePool::allocate(
    VulkanBufferPageType type,
    VkDeviceSize size,
    VkDeviceSize alignment,
    std::string* error) {
    std::scoped_lock lock(mutex_);
    if (!initialized_ || type == VulkanBufferPageType::Count ||
        size == 0 || alignment == 0) {
        set_error(error, "Vulkan Buffer Page allocation request is invalid");
        return std::nullopt;
    }
    for (Page& page : pages_) {
        if (page.type != type) continue;
        if (auto handle =
                allocator_.allocate_from_page(page.id, size, alignment)) {
            ++reuse_counts_[type_index(type)];
            const auto range = allocator_.resolve(*handle);
            if (!range) {
                allocator_.release(*handle);
                set_error(error, "Allocated GPU Page range cannot be resolved");
                return std::nullopt;
            }
            return VulkanBufferPageAllocation{type, *handle, *range};
        }
    }
    Page* page = nullptr;
    if (!create_page(type, size, page, error)) {
        ++failed_allocation_counts_[type_index(type)];
        return std::nullopt;
    }
    auto handle = allocator_.allocate_from_page(
        page->id, size, alignment);
    if (!handle) {
        ++failed_allocation_counts_[type_index(type)];
        set_error(error, "New Vulkan Buffer Page cannot satisfy allocation");
        return std::nullopt;
    }
    const auto range = allocator_.resolve(*handle);
    if (!range) {
        allocator_.release(*handle);
        set_error(error, "New GPU Page range cannot be resolved");
        return std::nullopt;
    }
    return VulkanBufferPageAllocation{type, *handle, *range};
}

bool VulkanBufferPagePool::create_page(
    VulkanBufferPageType type,
    VkDeviceSize minimum_size,
    Page*& page,
    std::string* error) {
    const auto& type_config = config_[type_index(type)];
    const VkDeviceSize capacity =
        std::max(type_config.page_size, minimum_size);
    VkDeviceSize allocated = 0;
    for (const Page& existing : pages_) {
        if (existing.type == type) allocated += existing.capacity;
    }
    if (capacity > type_config.maximum_budget ||
        allocated > type_config.maximum_budget - capacity) {
        set_error(error,
            std::string(vulkan_buffer_page_type_name(type)) +
            " Buffer Page budget exceeded");
        return false;
    }
    VulkanBufferPageTypeConfig page_config = type_config;
    page_config.page_size = capacity;
    VulkanBufferPageResource resource;
    bool created = false;
    if (create_page_callback_) {
        created = create_page_callback_(
            type, page_config, resource, error);
    } else if (testing_) {
        resource.buffer = reinterpret_cast<VkBuffer>(next_fake_handle_++);
        resource.memory =
            reinterpret_cast<VkDeviceMemory>(next_fake_handle_++);
        created = true;
    } else {
        created = create_vulkan_page(
            type, page_config, resource, error);
    }
    if (!created) return false;
    const GpuPageId id = allocator_.add_page(
        resource.buffer, capacity);
    if (!id.valid()) {
        if (destroy_page_callback_) destroy_page_callback_(resource);
        else if (!testing_) {
            vkDestroyBuffer(device_, resource.buffer, nullptr);
            vkFreeMemory(device_, resource.memory, nullptr);
        }
        set_error(error, "Cannot register Vulkan Buffer Page");
        return false;
    }
    pages_.push_back(Page{type, id, resource, capacity});
    page = &pages_.back();
    return true;
}

bool VulkanBufferPagePool::create_vulkan_page(
    VulkanBufferPageType,
    const VulkanBufferPageTypeConfig& config,
    VulkanBufferPageResource& resource,
    std::string* error) {
    VkBufferCreateInfo buffer_info{};
    buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO; 
    buffer_info.size = config.page_size;
    buffer_info.usage = config.usage;
    buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(
            device_, &buffer_info, nullptr, &resource.buffer) != VK_SUCCESS) {
        set_error(error, "Cannot create Vulkan Buffer Page");
        return false;
    }
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(
        device_, resource.buffer, &requirements);
    const auto memory_type = find_memory_type(
        physical_device_, requirements.memoryTypeBits,
        config.memory_properties);
    if (!memory_type) {
        vkDestroyBuffer(device_, resource.buffer, nullptr);
        resource.buffer = VK_NULL_HANDLE;
        set_error(error, "No compatible Vulkan Buffer Page memory type");
        return false;
    }
    VkMemoryAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = *memory_type;
    if (vkAllocateMemory(
            device_, &allocation, nullptr, &resource.memory) != VK_SUCCESS ||
        vkBindBufferMemory(
            device_, resource.buffer, resource.memory, 0) != VK_SUCCESS) {
        if (resource.memory != VK_NULL_HANDLE)
            vkFreeMemory(device_, resource.memory, nullptr);
        vkDestroyBuffer(device_, resource.buffer, nullptr);
        resource = {};
        set_error(error, "Cannot allocate or bind Vulkan Buffer Page memory");
        return false;
    }
    return true;
}

bool VulkanBufferPagePool::release(
    const GpuAllocationHandle& handle) {
    std::scoped_lock lock(mutex_);
    return initialized_ && allocator_.release(handle);
}

std::optional<GpuBufferRange> VulkanBufferPagePool::resolve(
    const GpuAllocationHandle& handle) const {
    namespace fd = nexus::core::diagnostics;
    fd::Scope lock_profile(fd::Stage::ResidencyPoolLock, fd::residency_details);
    std::scoped_lock lock(mutex_);
    lock_profile.finish();
    return initialized_ ? allocator_.resolve(handle) : std::nullopt;
}

bool VulkanBufferPagePool::validate_range(
    const GpuBufferRange& range) const {
    namespace fd = nexus::core::diagnostics;
    fd::Scope lock_profile(fd::Stage::ResidencyPoolLock, fd::residency_details);
    std::scoped_lock lock(mutex_);
    lock_profile.finish();
    return initialized_ && allocator_.validate_range(range);
}

bool VulkanBufferPagePool::validate_allocation(
    const GpuAllocationHandle& handle, const GpuBufferRange& range) const {
    namespace fd = nexus::core::diagnostics;
    fd::Scope lock_profile(fd::Stage::ResidencyPoolLock, fd::residency_details);
    std::scoped_lock lock(mutex_);
    lock_profile.finish();
    if (!initialized_ || !range.valid()) return false;
    const auto resolved = allocator_.resolve(handle);
    // resolve checks current allocation state, bounds and generation; no cached
    // validity survives release, page removal or offset reuse.
    const bool valid = resolved && resolved->page_id == range.page_id &&
        resolved->buffer == range.buffer && resolved->offset == range.offset &&
        resolved->size == range.size && resolved->generation == range.generation;
    if (resolved && !valid && fd::residency_details)
        fd::count(fd::Counter::ResidencyRangeMismatch);
    return valid;
}

bool VulkanBufferPagePool::add_pending_upload(GpuPageId id) {
    std::scoped_lock lock(mutex_);
    Page* page = find_page(id);
    if (!page ||
        page->pending_upload_count ==
            std::numeric_limits<uint32_t>::max()) return false;
    ++page->pending_upload_count;
    return true;
}

bool VulkanBufferPagePool::complete_pending_upload(GpuPageId id) {
    std::scoped_lock lock(mutex_);
    Page* page = find_page(id);
    if (!page || page->pending_upload_count == 0) return false;
    --page->pending_upload_count;
    return true;
}

bool VulkanBufferPagePool::retain_gpu_use(GpuPageId id) {
    std::scoped_lock lock(mutex_);
    Page* page = find_page(id);
    if (!page ||
        page->gpu_use_count ==
            std::numeric_limits<uint32_t>::max()) return false;
    ++page->gpu_use_count;
    return true;
}

bool VulkanBufferPagePool::release_gpu_use(GpuPageId id) {
    std::scoped_lock lock(mutex_);
    Page* page = find_page(id);
    if (!page || page->gpu_use_count == 0) return false;
    --page->gpu_use_count;
    return true;
}




















size_t VulkanBufferPagePool::trim_empty_pages() {
    std::scoped_lock lock(mutex_);
    size_t removed = 0;
    for (auto iterator = pages_.begin(); iterator != pages_.end();) {
        const auto page_statistics =
            allocator_.page_statistics(iterator->id);








        const bool safe =
            page_statistics &&
            page_statistics->active_allocations == 0 &&
            iterator->pending_upload_count == 0 &&
            iterator->gpu_use_count == 0;
        if (!safe) {
            ++iterator;
            continue;
        }
        destroy_page_resource(*iterator);
        allocator_.remove_empty_page(iterator->id);
        iterator = pages_.erase(iterator);
        ++removed;
    }
    return removed;
}

bool VulkanBufferPagePool::shutdown() {
    std::scoped_lock lock(mutex_);
    if (!initialized_) return true;
    for (const Page& page : pages_) {
        const auto stats = allocator_.page_statistics(page.id);
        if (!stats || stats->active_allocations != 0 ||
            page.pending_upload_count != 0 ||
            page.gpu_use_count != 0) {
            return false;
        }
    }
    for (const Page& page : pages_) destroy_page_resource(page);
    pages_.clear();
    allocator_.clear();
    physical_device_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
    create_page_callback_ = {};
    destroy_page_callback_ = {};
    testing_ = false;
    initialized_ = false;
    return true;
}

void VulkanBufferPagePool::destroy_page_resource(
    const Page& page) {
    if (destroy_page_callback_) {
        destroy_page_callback_(page.resource);
        return;
    }
    if (testing_) return;
    if (page.resource.buffer != VK_NULL_HANDLE)
        vkDestroyBuffer(device_, page.resource.buffer, nullptr);
    if (page.resource.memory != VK_NULL_HANDLE)
        vkFreeMemory(device_, page.resource.memory, nullptr);
}

VulkanBufferPagePoolStatistics
VulkanBufferPagePool::statistics() const {
    std::scoped_lock lock(mutex_);
    return statistics_locked(std::nullopt);
}

VulkanBufferPagePoolStatistics
VulkanBufferPagePool::statistics(
    VulkanBufferPageType type) const {
    std::scoped_lock lock(mutex_);
    return statistics_locked(type);
}

VulkanBufferPagePoolStatistics
VulkanBufferPagePool::statistics_locked(
    std::optional<VulkanBufferPageType> type) const {
    VulkanBufferPagePoolStatistics result;
    for (const Page& page : pages_) {
        if (type && page.type != *type) continue;
        const auto page_result =
            allocator_.page_statistics(page.id);
        if (!page_result) continue;
        ++result.page_count;
        result.allocated_bytes += page.capacity;
        result.used_bytes += page_result->used_bytes;
        result.free_bytes += page_result->free_bytes;
        result.largest_free_range =
            std::max(result.largest_free_range,
                page_result->largest_free_range);
        result.fragmented_bytes += page_result->fragmented_bytes;
        result.allocation_count += page_result->allocation_count;
       


    }
    if (type) {
        result.reuse_count = reuse_counts_[type_index(*type)];
        result.failed_allocation_count =
            failed_allocation_counts_[type_index(*type)];
    } else {
        for (size_t index = 0; index < reuse_counts_.size(); ++index) {
            result.reuse_count += reuse_counts_[index];
            result.failed_allocation_count +=
                failed_allocation_counts_[index];
        }
    }
    return result;
}

bool VulkanBufferPagePool::initialized() const {
    std::scoped_lock lock(mutex_);
    return initialized_;
}

VulkanBufferPagePool::Page*
VulkanBufferPagePool::find_page(GpuPageId id) {
    const auto found = std::find_if(
        pages_.begin(), pages_.end(),
        [id](const Page& page) { return page.id == id; });
    return found == pages_.end() ? nullptr : &*found;
}

const VulkanBufferPagePool::Page*
VulkanBufferPagePool::find_page(GpuPageId id) const {
    const auto found = std::find_if(
        pages_.begin(), pages_.end(),
        [id](const Page& page) { return page.id == id; });
    return found == pages_.end() ? nullptr : &*found;
}

} // namespace nexus::rhi::vulkan



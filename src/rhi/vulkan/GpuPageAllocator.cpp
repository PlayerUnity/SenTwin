#include "GpuPageAllocator.h"
#include "../../core/FrameDiagnostics.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace {

std::optional<VkDeviceSize> align_up(
    VkDeviceSize value,
    VkDeviceSize alignment) {
    if (alignment == 0) return std::nullopt;
    const VkDeviceSize remainder = value % alignment;
    if (remainder == 0) return value;
    const VkDeviceSize padding = alignment - remainder;
    if (value > std::numeric_limits<VkDeviceSize>::max() - padding)
        return std::nullopt;
    return value + padding;
}

} // namespace

namespace sentwin::rhi::vulkan {

GpuPage::GpuPage(
    GpuPageId id,
    VkBuffer buffer,
    VkDeviceSize capacity)
    : id_(id), buffer_(buffer), capacity_(capacity) {
    if (capacity_ > 0) free_ranges_.push_back({0, capacity_});
}

std::optional<GpuAllocationHandle> GpuPage::allocate(
    VkDeviceSize size,
    VkDeviceSize alignment) {
    if (size == 0 || alignment == 0 || size > capacity_) {
        ++failed_allocation_count_;
        return std::nullopt;
    }
    for (size_t index = 0; index < free_ranges_.size(); ++index) {
        const FreeRange free = free_ranges_[index];
        const auto aligned = align_up(free.offset, alignment);
        if (!aligned || *aligned < free.offset) continue;
        const VkDeviceSize prefix = *aligned - free.offset;
        if (prefix > free.size || size > free.size - prefix) continue;

        const VkDeviceSize suffix = free.size - prefix - size;
        free_ranges_.erase(free_ranges_.begin() + index);
        if (suffix > 0) {
            free_ranges_.insert(
                free_ranges_.begin() + index,
                FreeRange{*aligned + size, suffix});
        }
        if (prefix > 0) {
            free_ranges_.insert(
                free_ranges_.begin() + index,
                FreeRange{free.offset, prefix});
        }
        uint64_t generation = next_generation_++;
        if (generation == 0) generation = next_generation_++;
        allocations_[*aligned] = {
            size, alignment, generation, AllocationState::Allocated};
        ++allocation_count_;
        return GpuAllocationHandle{id_, *aligned, size, generation};
    }
    ++failed_allocation_count_;
    return std::nullopt;
}

bool GpuPage::contains(const GpuAllocationHandle& handle) const {
    if (!handle.valid() || handle.page_id != id_ ||
        handle.offset > capacity_ ||
        handle.size > capacity_ - handle.offset) {
        return false;
    }
    const auto found = allocations_.find(handle.offset);
    return found != allocations_.end() &&
        found->second.state == AllocationState::Allocated &&
        found->second.size == handle.size &&
        found->second.generation == handle.generation;
}

bool GpuPage::release(const GpuAllocationHandle& handle) {
    if (!contains(handle)) return false;
    AllocationRecord& record = allocations_.at(handle.offset);
    record.state = AllocationState::Released;
    insert_and_merge_free_range({handle.offset, handle.size});
    ++release_count_;
    return true;
}

std::optional<GpuBufferRange> GpuPage::resolve(
    const GpuAllocationHandle& handle) const {
    if (!handle.valid() || handle.page_id != id_ ||
        handle.offset > capacity_ || handle.size > capacity_ - handle.offset)
        return std::nullopt;
    const auto found = allocations_.find(handle.offset);
    if (found == allocations_.end()) {
        if (sentwin::core::diagnostics::residency_details)
            sentwin::core::diagnostics::count(sentwin::core::diagnostics::Counter::ResidencyAllocationStale);
        return std::nullopt;
    }
    const AllocationRecord& record = found->second;
    if (record.state != AllocationState::Allocated || record.size != handle.size ||
        record.generation != handle.generation) {
        if (sentwin::core::diagnostics::residency_details)
            sentwin::core::diagnostics::count(sentwin::core::diagnostics::Counter::ResidencyAllocationStale);
        return std::nullopt;
    }
    return GpuBufferRange{
        buffer_,
        handle.offset,
        handle.size,
        record.alignment,
        id_,
        handle.generation,
    };
}

void GpuPage::insert_and_merge_free_range(FreeRange range) {
    if (range.size == 0) return;
    const auto position = std::lower_bound(
        free_ranges_.begin(), free_ranges_.end(), range.offset,
        [](const FreeRange& candidate, VkDeviceSize offset) {
            return candidate.offset < offset;
        });
    free_ranges_.insert(position, range);
    std::vector<FreeRange> merged;
    merged.reserve(free_ranges_.size());
    for (const FreeRange& current : free_ranges_) {
        if (merged.empty()) {
            merged.push_back(current);
            continue;
        }
        FreeRange& previous = merged.back();
        const VkDeviceSize previous_end =
            previous.offset + previous.size;
        if (current.offset <= previous_end) {
            const VkDeviceSize current_end =
                current.offset + current.size;
            previous.size =
                std::max(previous_end, current_end) - previous.offset;
        } else {
            merged.push_back(current);
        }
    }
    free_ranges_ = std::move(merged);
}

GpuPageStatistics GpuPage::statistics() const {
    GpuPageStatistics result;
    result.capacity_bytes = capacity_;
    result.allocation_count = allocation_count_;
    result.release_count = release_count_;
    result.failed_allocation_count = failed_allocation_count_;
    result.free_range_count =
        static_cast<uint32_t>(free_ranges_.size());
    for (const FreeRange& range : free_ranges_) {
        result.free_bytes += range.size;
        result.largest_free_range =
            std::max(result.largest_free_range, range.size);
    }
    result.used_bytes = capacity_ - result.free_bytes;
    result.fragmented_bytes =
        result.free_bytes - result.largest_free_range;
    for (const auto& [offset, allocation] : allocations_) {
        (void)offset;
        if (allocation.state == AllocationState::Allocated)
            ++result.active_allocations;
    }
    return result;
}

GpuPageId GpuPageAllocator::add_page(
    VkBuffer buffer,
    VkDeviceSize capacity) {
    std::scoped_lock lock(mutex_);
    if (capacity == 0) return {};
    GpuPageId id{next_page_id_++};
    if (!id.valid()) id = {next_page_id_++};
    pages_.push_back(std::make_unique<GpuPage>(id, buffer, capacity));
    page_positions_.emplace(id.value, pages_.size() - 1);
    return id;
}

std::optional<GpuAllocationHandle> GpuPageAllocator::allocate(
    VkDeviceSize size,
    VkDeviceSize alignment) {
    std::scoped_lock lock(mutex_);
    for (const auto& page : pages_) {
        if (auto handle = page->allocate(size, alignment))
            return handle;
    }
    return std::nullopt;
}

std::optional<GpuAllocationHandle> GpuPageAllocator::allocate_from_page(
    GpuPageId page_id,
    VkDeviceSize size,
    VkDeviceSize alignment) {
    std::scoped_lock lock(mutex_);
    GpuPage* page = find_page(page_id);
    return page ? page->allocate(size, alignment) : std::nullopt;
}

bool GpuPageAllocator::release(const GpuAllocationHandle& handle) {
    std::scoped_lock lock(mutex_);
    GpuPage* page = find_page(handle.page_id);
    return page != nullptr && page->release(handle);
}

bool GpuPageAllocator::remove_empty_page(GpuPageId page_id) {
    std::scoped_lock lock(mutex_);
    const auto found = std::find_if(
        pages_.begin(), pages_.end(),
        [page_id](const auto& page) {
            return page->id() == page_id &&
                page->statistics().active_allocations == 0;
        });
    if (found == pages_.end()) return false;
    pages_.erase(found);
    page_positions_.erase(page_id.value);
    for (size_t i = 0; i < pages_.size(); ++i)
        page_positions_.at(pages_[i]->id().value) = i;
    return true;
}

std::optional<GpuBufferRange> GpuPageAllocator::resolve(
    const GpuAllocationHandle& handle) const {
    namespace fd = sentwin::core::diagnostics;
    fd::Scope lock_profile(fd::Stage::ResidencyAllocatorLock, fd::residency_details);
    std::scoped_lock lock(mutex_);
    lock_profile.finish();
    const GpuPage* page = find_page(handle.page_id);
    fd::Scope allocation_profile(fd::Stage::ResidencyAllocationCheck, fd::residency_details);
    return page ? page->resolve(handle) : std::nullopt;
}

bool GpuPageAllocator::validate_range(
    const GpuBufferRange& range) const {
    namespace fd = sentwin::core::diagnostics;
    fd::Scope lock_profile(fd::Stage::ResidencyAllocatorLock, fd::residency_details);
    std::scoped_lock lock(mutex_);
    lock_profile.finish();
    if (!range.valid()) return false;
    const GpuPage* page = find_page(range.page_id);
    fd::Scope allocation_profile(fd::Stage::ResidencyAllocationCheck, fd::residency_details);
    if (!page || range.buffer != page->buffer() ||
        range.offset > page->capacity() ||
        range.size > page->capacity() - range.offset) {
        return false;
    }
    return page->resolve({
        range.page_id,
        range.offset,
        range.size,
        range.generation,
    }).has_value();
}

size_t GpuPageAllocator::validate_allocations(
    std::span<const GpuAllocationValidation> queries) const {
    if (queries.empty()) return 0;
    namespace fd = sentwin::core::diagnostics;
    fd::Scope lock_profile(fd::Stage::ResidencyAllocatorLock, fd::residency_details);
    if (fd::residency_details) fd::count(fd::Counter::ResidencyLockCount);
    std::scoped_lock lock(mutex_);
    lock_profile.finish();
    // Both caches are strictly lock-local: release, reuse and page destruction
    // cannot race these reads, and the next call always resolves fresh state.
    const GpuPage* page = nullptr;
    GpuPageId page_id;
    GpuAllocationHandle previous;
    std::optional<GpuBufferRange> resolved;
    for (size_t i = 0; i < queries.size(); ++i) {
        const auto& [handle, range] = queries[i];
        if (!range.valid()) return i;
        if (i == 0 || page_id != handle.page_id) {
            page = find_page(handle.page_id);
            page_id = handle.page_id;
        }
        fd::Scope allocation_profile(fd::Stage::ResidencyAllocationCheck, fd::residency_details);
        if (i == 0 || previous != handle) {
            resolved = page ? page->resolve(handle) : std::nullopt;
            previous = handle;
        } else if (fd::residency_details) {
            fd::count(fd::Counter::ResidencyAllocationReuse);
        }
        const bool valid = resolved && resolved->page_id == range.page_id &&
            resolved->buffer == range.buffer && resolved->offset == range.offset &&
            resolved->size == range.size && resolved->generation == range.generation;
        if (!valid) {
            if (resolved && fd::residency_details)
                fd::count(fd::Counter::ResidencyRangeMismatch);
            return i;
        }
    }
    return queries.size();
}

std::optional<GpuPageStatistics>
GpuPageAllocator::page_statistics(GpuPageId id) const {
    std::scoped_lock lock(mutex_);
    const GpuPage* page = find_page(id);
    return page ? std::optional(page->statistics()) : std::nullopt;
}

GpuPageAllocatorStatistics GpuPageAllocator::statistics() const {
    std::scoped_lock lock(mutex_);
    GpuPageAllocatorStatistics result;
    result.page_count = static_cast<uint32_t>(pages_.size());
    for (const auto& page : pages_) {
        const GpuPageStatistics page_result = page->statistics();
        result.capacity_bytes += page_result.capacity_bytes;
        result.used_bytes += page_result.used_bytes;
        result.free_bytes += page_result.free_bytes;
        result.largest_free_range =
            std::max(result.largest_free_range,
                page_result.largest_free_range);
        result.fragmented_bytes += page_result.fragmented_bytes;
        result.allocation_count += page_result.allocation_count;
        result.release_count += page_result.release_count;
        result.failed_allocation_count +=
            page_result.failed_allocation_count;
        result.active_allocations += page_result.active_allocations;
    }
    return result;
}

void GpuPageAllocator::clear() {
    std::scoped_lock lock(mutex_);
    pages_.clear();
    page_positions_.clear();
}

GpuPage* GpuPageAllocator::find_page(GpuPageId id) {
    return const_cast<GpuPage*>(std::as_const(*this).find_page(id));
}

const GpuPage* GpuPageAllocator::find_page(GpuPageId id) const {
    namespace fd = sentwin::core::diagnostics;
    fd::Scope lookup_profile(fd::Stage::ResidencyPageLookup, fd::residency_details);
    if (fd::residency_details) fd::count(fd::Counter::ResidencyPageProbes);
    const auto found = page_positions_.find(id.value);
    if (found == page_positions_.end() && fd::residency_details)
        fd::count(fd::Counter::ResidencyPageMissing);
    return found == page_positions_.end() ? nullptr : pages_[found->second].get();
}

} // namespace sentwin::rhi::vulkan

#include "../../src/rhi/vulkan/GpuPageAllocator.h"

#include <iostream>
#include <limits>

using namespace sentwin::rhi::vulkan;

namespace {

bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

} // namespace

int main() {
    bool passed = true;
    GpuPageAllocator allocator;
    const auto fake_buffer =
        reinterpret_cast<VkBuffer>(static_cast<uintptr_t>(1));
    const GpuPageId page = allocator.add_page(fake_buffer, 1024);
    passed &= require(page.valid(), "Could not create a logical GPU Page");

    const auto first = allocator.allocate(100, 1);
    const auto aligned = allocator.allocate(100, 64);
    passed &= require(
        first && first->offset == 0 &&
        aligned && aligned->offset == 128 &&
        aligned->offset % 64 == 0,
        "GPU Page alignment or prefix splitting is incorrect");
    const auto aligned_range = allocator.resolve(*aligned);
    passed &= require(
        aligned_range &&
        aligned_range->buffer == fake_buffer &&
        aligned_range->alignment == 64 &&
        allocator.validate_range(*aligned_range),
        "GpuBufferRange did not preserve Buffer, alignment or identity");

    passed &= require(
        allocator.release(*first) && allocator.release(*aligned),
        "Could not release valid GPU allocations");
    const auto merged = allocator.page_statistics(page);
    passed &= require(
        merged && merged->free_bytes == 1024 &&
        merged->largest_free_range == 1024 &&
        merged->free_range_count == 1,
        "Adjacent free GPU ranges were not merged");
    passed &= require(
        !allocator.release(*first),
        "Duplicate GPU allocation release was accepted");

    const auto left = allocator.allocate(256, 1);
    const auto middle = allocator.allocate(256, 1);
    const auto right = allocator.allocate(256, 1);
    passed &= require(left && middle && right, "Fragmentation setup failed");
    passed &= require(
        allocator.release(*middle),
        "Could not create a fragmented free range");
    const auto fragmented = allocator.page_statistics(page);
    passed &= require(
        fragmented && fragmented->free_bytes == 512 &&
        fragmented->largest_free_range == 256 &&
        fragmented->fragmented_bytes == 256,
        "GPU Page fragmentation statistics are incorrect");
    allocator.release(*right);
    const auto defragmented = allocator.page_statistics(page);
    passed &= require(
        defragmented &&
        defragmented->largest_free_range == 768 &&
        defragmented->fragmented_bytes == 0,
        "Free ranges did not coalesce after fragmentation");

    const auto old_handle = *left;
    passed &= require(
        allocator.release(old_handle),
        "Could not release allocation for generation test");
    const auto reused = allocator.allocate(256, 1);
    passed &= require(
        reused && reused->offset == old_handle.offset &&
        reused->generation != old_handle.generation &&
        !allocator.resolve(old_handle) &&
        !allocator.release(old_handle),
        "An expired allocation Handle accessed a reused GPU range");

    GpuAllocationHandle out_of_bounds{
        page, 1000, 100, reused->generation};
    passed &= require(
        !allocator.resolve(out_of_bounds) &&
        !allocator.release(out_of_bounds),
        "Out-of-bounds GPU allocation Handle was accepted");
    GpuBufferRange forged_range{
        fake_buffer, 1000, 100, 1, page, reused->generation};
    passed &= require(
        !allocator.validate_range(forged_range),
        "Out-of-bounds GpuBufferRange was accepted");

    GpuPageAllocator alignment_allocator;
    alignment_allocator.add_page(fake_buffer, 4096);
    const auto a16 = alignment_allocator.allocate(13, 16);
    const auto a64 = alignment_allocator.allocate(17, 64);
    const auto a256 = alignment_allocator.allocate(33, 256);
    const auto a24 = alignment_allocator.allocate(7, 24);
    passed &= require(
        a16 && a16->offset % 16 == 0 &&
        a64 && a64->offset % 64 == 0 &&
        a256 && a256->offset % 256 == 0 &&
        a24 && a24->offset % 24 == 0,
        "Different GPU allocation alignments were not honored");
    passed &= require(
        !alignment_allocator.allocate(0, 16) &&
        !alignment_allocator.allocate(1, 0) &&
        !alignment_allocator.allocate(8192, 1) &&
        !alignment_allocator.allocate(
            1, std::numeric_limits<VkDeviceSize>::max()),
        "Invalid or impossible GPU allocation request was accepted");

    const auto statistics = allocator.statistics();
    passed &= require(
        statistics.page_count == 1 &&
        statistics.capacity_bytes == 1024 &&
        statistics.active_allocations == 1 &&
        statistics.allocation_count >= 6 &&
        statistics.release_count >= 5,
        "GpuPageAllocator aggregate statistics are incorrect");
    // Page ID lookup must survive vector compaction and never alias a removed
    // page, even when the backend reuses the same numeric VkBuffer.
    GpuPageAllocator indexed;
    const auto p0 = indexed.add_page(fake_buffer, 64);
    const auto p1 = indexed.add_page(fake_buffer, 64);
    const auto p2 = indexed.add_page(fake_buffer, 64);
    const auto live = indexed.allocate_from_page(p2, 32);
    passed &= require(live && indexed.resolve(*live), "Indexed page lookup failed");
    passed &= require(indexed.remove_empty_page(p0) && indexed.remove_empty_page(p1) &&
        indexed.resolve(*live) && !indexed.allocate_from_page(p0, 8),
        "Page compaction invalidated another page or revived a removed identity");
    auto wrong = *live;
    ++wrong.generation;
    passed &= require(!indexed.resolve(wrong), "Indexed lookup bypassed generation validation");
    auto wrong_size = *live;
    ++wrong_size.size;
    passed &= require(!indexed.resolve(wrong_size), "Indexed lookup bypassed allocation size validation");
    indexed.clear();
    const auto fresh_page = indexed.add_page(fake_buffer, 64);
    const auto fresh = indexed.allocate_from_page(fresh_page, 32);
    passed &= require(fresh && fresh_page != p2 && !indexed.resolve(*live),
        "Clear retained stale page index or reused an old page identity");
    return passed ? 0 : 1;
}

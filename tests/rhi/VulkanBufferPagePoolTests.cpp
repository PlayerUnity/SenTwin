#include "../../src/rhi/vulkan/VulkanBufferPagePool.h"
#include "../../src/rhi/vulkan/GpuMesh.h"
#include "../../src/core/FrameDiagnostics.h"

#include <iostream>

using namespace sentwin::rhi::vulkan;

namespace {

bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

VulkanBufferPagePoolConfig test_config() {
    VulkanBufferPagePoolConfig config =
        VulkanBufferPagePool::default_config();
    for (auto& type : config) {
        type.page_size = 1024;
        type.maximum_budget = 2048;
    }
    return config;
}

} // namespace

int main() {
    bool passed = true;
    uint64_t create_count = 0;
    uint64_t destroy_count = 0;
    uintptr_t next_handle = 1;

    VulkanBufferPagePool pool;
    pool.init_for_testing(
        test_config(),
        [&](VulkanBufferPageType,
            const VulkanBufferPageTypeConfig& config,
            VulkanBufferPageResource& resource,
            std::string*) {
            ++create_count;
            passed &= require(
                config.page_size >= 1024,
                "Page backend received an invalid Page size");
            resource.buffer =
                reinterpret_cast<VkBuffer>(next_handle++);
            resource.memory =
                reinterpret_cast<VkDeviceMemory>(next_handle++);
            return true;
        },
        [&](const VulkanBufferPageResource& resource) {
            passed &= require(
                resource.buffer != VK_NULL_HANDLE &&
                resource.memory != VK_NULL_HANDLE,
                "Page backend destroyed an invalid Vulkan resource");
            ++destroy_count;
        });
    passed &= require(
        pool.initialized(),
        "VulkanBufferPagePool testing initialization failed");

    const auto vertex_a =
        pool.allocate(VulkanBufferPageType::Vertex, 400, 64);
    const auto vertex_b =
        pool.allocate(VulkanBufferPageType::Vertex, 400, 64);
    const auto index =
        pool.allocate(VulkanBufferPageType::Index, 400, 128);
    passed &= require(
        vertex_a && vertex_b && index &&
        vertex_a->handle.page_id == vertex_b->handle.page_id &&
        vertex_a->handle.page_id != index->handle.page_id &&
        vertex_a->range.offset % 64 == 0 &&
        index->range.offset % 128 == 0,
        "Typed Buffer Pages did not reuse or isolate Page ranges");
    const auto vertex_stats =
        pool.statistics(VulkanBufferPageType::Vertex);
    passed &= require(
        vertex_stats.page_count == 1 &&
        vertex_stats.allocated_bytes == 1024 &&
        vertex_stats.used_bytes == 800 &&
        vertex_stats.free_bytes == 224 &&
        vertex_stats.allocation_count == 2 &&
        vertex_stats.reuse_count == 1,
        "Vertex Buffer Page statistics are incorrect");
    passed &= require(
        pool.resolve(vertex_a->handle) &&
        pool.resolve(index->handle),
        "Allocated Vulkan Buffer Page Range could not be resolved");

    GpuMeshChunk chunk_a;
    GpuMeshChunk chunk_b;
    chunk_a.vertex_range = vertex_a->range;
    chunk_b.vertex_range = vertex_b->range;
    passed &= require(
        chunk_a.vertex_range.page_id == chunk_b.vertex_range.page_id &&
        chunk_a.vertex_range.offset != chunk_b.vertex_range.offset &&
        pool.validate_range(chunk_a.vertex_range) &&
        pool.validate_range(chunk_b.vertex_range),
        "Multiple Chunks did not share one Page with distinct Ranges");
    GpuBufferRange out_of_bounds = chunk_a.vertex_range;
    const std::array batch{
        GpuAllocationValidation{vertex_a->handle, vertex_a->range},
        GpuAllocationValidation{vertex_a->handle, vertex_a->range},
        GpuAllocationValidation{vertex_b->handle, vertex_b->range},
        GpuAllocationValidation{index->handle, index->range}};
    namespace fd = sentwin::core::diagnostics;
    fd::state.active = true;
    fd::state.counters.fill(0);
    {
        fd::ResidencyDetails details;
        passed &= require(pool.validate_allocations(batch) == batch.size(),
            "Batch rejected valid shared-page allocations");
    }
    passed &= require(fd::state.counters[static_cast<size_t>(fd::Counter::ResidencyLockCount)] == 2 &&
        fd::state.counters[static_cast<size_t>(fd::Counter::ResidencyPageProbes)] == 2 &&
        fd::state.counters[static_cast<size_t>(fd::Counter::ResidencyAllocationReuse)] == 1,
        "Batch did not merge locks, adjacent page lookup and repeated allocation resolution");
    fd::state.active = false;
    auto forged_batch = batch;
    ++forged_batch[1].range.generation;
    passed &= require(pool.validate_allocations(forged_batch) == 1,
        "Same handle reuse bypassed expected Range identity comparison");
    forged_batch = batch;
    forged_batch[2].range.alignment = 0;
    passed &= require(pool.validate_allocations(forged_batch) == 2,
        "Batch accepted invalid Range alignment");
    passed &= require(pool.validate_allocations({}) == 0, "Empty batch failed");
    for (int iteration = 0; iteration < 100; ++iteration)
        passed &= require(pool.validate_allocation(vertex_a->handle, vertex_a->range),
            "Repeated fresh validation rejected an unchanged allocation");
    auto changed_range = vertex_a->range;
    ++changed_range.generation;
    passed &= require(!pool.validate_allocation(vertex_a->handle, changed_range),
        "Combined validation accepted stale Range generation");
    changed_range = vertex_a->range;
    changed_range.buffer = index->range.buffer;
    passed &= require(!pool.validate_allocation(vertex_a->handle, changed_range),
        "Combined validation accepted mismatched buffer");
    changed_range = vertex_a->range;
    changed_range.page_id = index->range.page_id;
    passed &= require(!pool.validate_allocation(vertex_a->handle, changed_range),
        "Combined validation accepted mismatched page identity");
    out_of_bounds.offset = 1000;
    out_of_bounds.size = 100;
    passed &= require(
        !pool.validate_range(out_of_bounds),
        "Out-of-bounds Chunk Range was accepted");

    passed &= require(
        pool.release(vertex_a->handle),
        "Could not release first Vertex Page allocation");
    passed &= require(
        !pool.validate_range(chunk_a.vertex_range) &&
        !pool.validate_allocation(vertex_a->handle, vertex_a->range) &&
        !pool.resolve(vertex_a->handle),
        "Released Chunk Range remained accessible");
    passed &= require(pool.validate_allocations(batch) == 0,
        "Batch retained previous-call validity after release");
    const auto fragmented =
        pool.statistics(VulkanBufferPageType::Vertex);
    passed &= require(
        fragmented.fragmented_bytes > 0 &&
        fragmented.largest_free_range < fragmented.free_bytes,
        "Buffer Page fragmentation was not reported");

    passed &= require(
        pool.release(vertex_b->handle),
        "Could not empty Vertex Buffer Page");
    const GpuPageId vertex_page = vertex_b->handle.page_id;
    passed &= require(
        pool.add_pending_upload(vertex_page) &&
        pool.trim_empty_pages() == 0,
        "Page with Pending Upload was released");
    passed &= require(!pool.validate_allocation(vertex_b->handle, vertex_b->range),
        "Pending page ownership revived a released allocation");
    passed &= require(
        pool.complete_pending_upload(vertex_page) &&
        pool.retain_gpu_use(vertex_page) &&
        pool.trim_empty_pages() == 0,
        "Page with active GPU use was released");
    passed &= require(!pool.validate_allocation(vertex_b->handle, vertex_b->range) &&
        pool.validate_allocation(index->handle, index->range),
        "InFlight page ownership changed allocation identity validation");
    passed &= require(
        pool.release_gpu_use(vertex_page) &&
        pool.trim_empty_pages() == 1 &&
        !pool.resolve(vertex_b->handle),
        "Idle empty Buffer Page was not safely released");

    const auto index_second =
        pool.allocate(VulkanBufferPageType::Index, 900, 1);
    const auto index_over_budget =
        pool.allocate(VulkanBufferPageType::Index, 900, 1);
    passed &= require(
        index_second && !index_over_budget &&
        pool.statistics(VulkanBufferPageType::Index)
                .failed_allocation_count == 1,
        "Buffer Page maximum budget was not enforced");

    passed &= require(
        !pool.shutdown(),
        "Pool shutdown released Pages with active allocations");
    const auto previous_index = *index;
    passed &= require(
        pool.release(index->handle) &&
        pool.release(index_second->handle),
        "Could not release Index allocations before shutdown");
    const auto replacement = pool.allocate(VulkanBufferPageType::Index, 400, 128);
    passed &= require(replacement && pool.validate_allocation(replacement->handle, replacement->range) &&
        !pool.validate_allocation(previous_index.handle, previous_index.range),
        "Offset reuse revived a retired allocation generation");
    passed &= require(pool.validate_allocations(batch) == 0,
        "Batch revived an old identity after page removal and reuse");
    passed &= require(replacement && pool.release(replacement->handle),
        "Could not retire replacement allocation");
    passed &= require(
        pool.shutdown() && !pool.initialized() &&
        create_count == destroy_count,
        "Vulkan Buffer Page initialization/shutdown leaked resources");
    passed &= require(!pool.validate_allocation(previous_index.handle, previous_index.range),
        "Shutdown retained allocation validation state");
    passed &= require(pool.validate_allocations(batch) == 0,
        "Batch retained validation state across shutdown");

    VulkanBufferPagePool default_pool;
    const auto defaults = VulkanBufferPagePool::default_config();
    constexpr VkDeviceSize mb = 1024ull * 1024ull;
    passed &= require(
        defaults[static_cast<size_t>(VulkanBufferPageType::Vertex)]
                .page_size == 64 * mb &&
        defaults[static_cast<size_t>(VulkanBufferPageType::Index)]
                .page_size == 64 * mb &&
        defaults[static_cast<size_t>(VulkanBufferPageType::Meshlet)]
                .page_size == 32 * mb,
        "Default Vertex/Index/Meshlet Page sizes are incorrect");
    return passed ? 0 : 1;
}

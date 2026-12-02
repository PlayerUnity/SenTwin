#include "../../src/rhi/vulkan/StagingBufferPool.h"
#include "../../src/rhi/vulkan/GpuUploadQueue.h"

#include <iostream>

using namespace sentwin::rhi::vulkan;

namespace {

bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

} // namespace

int main() {
    bool passed = true;
    passed &= require(
        StagingBufferPool::size_class(1) == 4 * 1024 &&
        StagingBufferPool::size_class(4 * 1024) == 4 * 1024 &&
        StagingBufferPool::size_class(4 * 1024 + 1) == 16 * 1024 &&
        StagingBufferPool::size_class(64 * 1024 + 1) == 256 * 1024 &&
        StagingBufferPool::size_class(16 * 1024 * 1024 + 1) ==
            16 * 1024 * 1024 + 1,
        "Staging Buffer size classes are incorrect");
    passed &= require(
        GpuUploadQueue::valid_frame_budget(16ull * 1024ull * 1024ull) &&
        GpuUploadQueue::valid_frame_budget(32ull * 1024ull * 1024ull) &&
        GpuUploadQueue::valid_frame_budget(64ull * 1024ull * 1024ull) &&
        !GpuUploadQueue::valid_frame_budget(8ull * 1024ull * 1024ull),
        "GpuUploadQueue frame budget validation is incorrect");

    StagingBufferPool pool;
    pool.init_for_testing(64 * 1024);
    auto* first = pool.acquire(3000);
    passed &= require(
        first && first->size == 4 * 1024 && first->mapped,
        "Could not allocate a persistently mapped 4 KB staging buffer");
    pool.release(first);
    auto* reused = pool.acquire(2000);
    passed &= require(
        reused == first &&
        pool.statistics().allocation_count == 1 &&
        pool.statistics().reuse_count == 1,
        "Released staging buffer was not reused");

    auto* over_budget = pool.acquire(64 * 1024);
    passed &= require(
        over_budget &&
        pool.statistics().current_bytes > pool.budget() &&
        pool.statistics().peak_bytes > pool.budget(),
        "Pool did not permit temporary over-budget in-use buffers");
    const uint64_t before_discard =
        pool.statistics().discard_count;
    pool.release(over_budget);
    passed &= require(
        pool.statistics().current_bytes <= pool.budget() &&
        pool.statistics().discard_count > before_discard &&
        reused->mapped != nullptr,
        "Over-budget cleanup discarded an in-use staging buffer");
    pool.release(reused);

    auto* dedicated = pool.acquire(20 * 1024 * 1024);
    passed &= require(
        dedicated && dedicated->size == 20 * 1024 * 1024,
        "Oversized upload did not receive a dedicated staging buffer");
    pool.release(dedicated);
    passed &= require(
        pool.statistics().current_bytes <= pool.budget(),
        "Oversized dedicated staging buffer was not discarded");

    const auto before_shutdown = pool.statistics();
    pool.shutdown();
    const auto after_shutdown = pool.statistics();
    passed &= require(
        before_shutdown.allocation_count >= 3 &&
        after_shutdown.current_bytes == 0 &&
        after_shutdown.discard_count >= before_shutdown.discard_count,
        "Staging Buffer pool did not shut down cleanly");
    return passed ? 0 : 1;
}

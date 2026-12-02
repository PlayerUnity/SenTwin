#pragma once

#include "ChunkResidencyManager.h"
#include "VulkanBufferPagePool.h"
#include "../../assets/AssetLoadJob.h"

#include <deque>
#include <memory>
#include <vector>

namespace sentwin::rhi::vulkan {

struct ChunkGpuRanges {
    GpuBufferRange vertex;
    GpuBufferRange index;
    GpuBufferRange meshlet;
    GpuBufferRange meshlet_vertex_remap;
    GpuBufferRange meshlet_primitive;
};

struct ChunkGpuUploadStatistics {
    uint64_t chunk_upload_count = 0;
    uint64_t upload_bytes = 0;
    uint64_t page_allocation_count = 0;
    uint64_t queue_submit_count = 0;
    uint64_t timeline_value = 0;
    double wait_milliseconds = 0.0;
    uint64_t failed_upload_count = 0;
};

class ChunkGpuUploadScheduler {
public:
    ChunkGpuUploadScheduler(
        GpuUploadQueue& upload_queue,
        VulkanBufferPagePool& page_pool,
        ChunkResidencyManager& residency,
        VkDeviceSize frame_budget =
            GpuUploadQueue::kDefaultFrameBudget);
    ~ChunkGpuUploadScheduler();

    std::shared_ptr<GpuUploadTicket> enqueue(
        ChunkResidencyKey key,
        sentwin::assets::MeshChunkLoadResult result,
        std::string* error = nullptr);
    void process_frame();
    void shutdown();

    size_t queued_count() const { return ready_.size(); }
    size_t uploading_count() const { return active_.size(); }
    ChunkGpuUploadStatistics statistics() const;
    std::optional<ChunkGpuRanges> ranges(
        const ChunkResidencyKey& key) const;

private:
    struct Entry;
    struct ResidentEntry {
        ChunkResidencyKey key;
        ChunkGpuRanges ranges;
        std::vector<VulkanBufferPageAllocation> allocations;
    };
    bool prepare(Entry& entry, std::string* error);
    void poll_completed();
    void rollback(Entry& entry);

    GpuUploadQueue& upload_queue_;
    VulkanBufferPagePool& page_pool_;
    ChunkResidencyManager& residency_;
    VkDeviceSize frame_budget_ = 0;
    std::deque<std::unique_ptr<Entry>> ready_;
    std::vector<std::unique_ptr<Entry>> active_;
    std::vector<ResidentEntry> resident_ranges_;
    ChunkGpuUploadStatistics statistics_;
    bool shutdown_ = false;
};

} // namespace sentwin::rhi::vulkan

#pragma once

#include "GpuBuffer.h"
#include "StagingBufferPool.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace sentwin::rhi::vulkan {

struct GpuUploadStatistics {
    double buffer_allocate_milliseconds = 0.0;
    double staging_copy_milliseconds = 0.0;
    double command_record_milliseconds = 0.0;
    double queue_submit_milliseconds = 0.0;
    double fence_or_timeline_wait_milliseconds = 0.0;
    uint64_t buffer_count = 0;
    uint64_t submission_count = 0;
    uint64_t memory_allocation_count = 0;
    uint64_t data_copy_bytes = 0;
    uint64_t data_copy_count = 0;
    uint64_t payload_prepare_copy_bytes = 0;
    uint64_t payload_prepare_copy_count = 0;
    uint64_t staging_copy_bytes = 0;
    uint64_t staging_copy_count = 0;
    uint64_t timeline_value = 0;
    uint64_t frame_upload_bytes = 0;
    uint64_t peak_frame_upload_bytes = 0;
    uint64_t frame_copy_count = 0;
    double frame_cpu_milliseconds = 0;
    uint64_t cpu_budget_overruns = 0;
    uint64_t image_upload_count = 0;
    uint64_t image_upload_bytes = 0;
    uint64_t image_upload_cancel_count = 0;
    bool timeline_enabled = false;
};

struct GpuUploadPayload {
    std::shared_ptr<const void> owner;
    const std::byte* data = nullptr;
    size_t size = 0;

    bool valid() const { return owner && data && size > 0; }

    template<typename T>
    static GpuUploadPayload from_vector(
        std::shared_ptr<std::vector<T>> values) {
        if (!values || values->empty()) return {};
        return {
            std::static_pointer_cast<const void>(values),
            reinterpret_cast<const std::byte*>(values->data()),
            values->size() * sizeof(T),
        };
    }
};

struct GpuUploadTicket {
    bool complete = false;
    bool failed = false;
    bool cancelled = false; // diagnostic reason; failed/complete lifecycle remains unchanged
    std::string error;
    uint64_t timeline_value = 0;
    std::function<void()> completion_callback;
    void finish() {
        if(complete)return;
        complete=true;
        auto callback=std::move(completion_callback);
        if(callback)callback();
    }
};

struct GpuImageUploadRegion {
    VkDeviceSize data_offset = 0;
    VkDeviceSize data_size = 0;
    uint32_t mip_level = 0;
    uint32_t array_layer = 0;
    VkOffset3D image_offset{};
    VkExtent3D image_extent{};
};

struct GpuUploadShutdownResult {
    uint64_t cancelled_requests = 0;
    uint64_t waited_batches = 0;
    uint64_t completed_batches = 0;
    bool success = true;
    std::string error;
};

class GpuUploadQueue {
public:
    static constexpr VkDeviceSize kDefaultFrameBudget = 32ull * 1024ull * 1024ull;

    GpuUploadQueue();
    ~GpuUploadQueue();

    GpuUploadQueue(const GpuUploadQueue&) = delete;
    GpuUploadQueue& operator=(const GpuUploadQueue&) = delete;

    bool init(
        VkPhysicalDevice physical_device,
        VkDevice device,
        VkCommandPool command_pool,
        VkQueue transfer_queue,
        VkDeviceSize frame_budget = kDefaultFrameBudget,
        std::string* error = nullptr,
        bool timeline_semaphore_enabled = false);
    void init_for_testing(
        VkDeviceSize frame_budget = kDefaultFrameBudget,
        size_t fail_enqueue_after =
            std::numeric_limits<size_t>::max());
    void begin_shutdown();
    GpuUploadShutdownResult drain();
    void shutdown();

    std::shared_ptr<GpuUploadTicket> enqueue(
        VkBuffer destination,
        std::shared_ptr<std::vector<std::byte>> bytes,
        std::string debug_name,
        std::shared_ptr<void> keep_alive = {},
        VkDeviceSize destination_offset = 0);
    std::shared_ptr<GpuUploadTicket> enqueue(
        VkBuffer destination,
        GpuUploadPayload payload,
        std::string debug_name,
        std::shared_ptr<void> keep_alive = {},
        VkDeviceSize destination_offset = 0);
    std::shared_ptr<GpuUploadTicket> enqueue_image(
        VkImage destination,
        uint32_t mip_levels,
        uint32_t array_layers,
        std::shared_ptr<std::vector<std::byte>> bytes,
        std::vector<GpuImageUploadRegion> regions,
        std::string debug_name,
        std::shared_ptr<void> keep_alive = {});
    bool cancel(
        const std::shared_ptr<GpuUploadTicket>& ticket,
        std::string reason);

    void process_frame();
    bool idle() const;
    VkDeviceSize frame_budget() const { return frame_budget_; }
    static bool valid_frame_budget(VkDeviceSize budget) {
        return budget == 16ull * 1024ull * 1024ull ||
            budget == 32ull * 1024ull * 1024ull ||
            budget == 64ull * 1024ull * 1024ull;
    }
    size_t pending_upload_count() const { return pending_.size(); }
    uint64_t retained_payload_bytes() const;
    GpuUploadStatistics statistics() const { return statistics_; }
    StagingBufferPoolStatistics staging_pool_statistics() const {
        return staging_pool_.statistics();
    }
    void record_buffer_allocation(double milliseconds);
    void record_payload_prepare_copy(uint64_t bytes, uint64_t count = 1);
    bool accepting_uploads() const { return accepting_uploads_; }

private:
    struct Request;
    struct SubmittedSlice;
    struct BatchSlot;

    bool create_slot(BatchSlot& slot, std::string* error);
    void destroy_slot(BatchSlot& slot);
    void retire_completed();
    void fail_all(const std::string& message);

    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkCommandPool command_pool_ = VK_NULL_HANDLE;
    VkQueue transfer_queue_ = VK_NULL_HANDLE;
    VkDeviceSize frame_budget_ = kDefaultFrameBudget;
    VkSemaphore timeline_semaphore_ = VK_NULL_HANDLE;
    uint64_t next_timeline_value_ = 0;
    bool timeline_enabled_ = false;
    std::deque<std::shared_ptr<Request>> pending_;
    std::vector<std::unique_ptr<BatchSlot>> slots_;
    uint64_t submitted_batch_count_ = 0;
    size_t testing_enqueue_count_ = 0;
    size_t testing_fail_enqueue_after_ =
        std::numeric_limits<size_t>::max();
    bool testing_ = false;
    bool accepting_uploads_ = false;
    GpuUploadStatistics statistics_;
    StagingBufferPool staging_pool_;
};

} // namespace sentwin::rhi::vulkan

#pragma once

#include "GpuBuffer.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace nexus::rhi::vulkan {

struct GpuUploadTicket {
    bool complete = false;
    bool failed = false;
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
        std::string* error = nullptr);
    void shutdown();

    std::shared_ptr<GpuUploadTicket> enqueue(
        VkBuffer destination,
        std::shared_ptr<std::vector<std::byte>> bytes,
        std::string debug_name,
        std::shared_ptr<void> keep_alive = {});

    void process_frame();
    bool idle() const;
    VkDeviceSize frame_budget() const { return frame_budget_; }
    size_t pending_upload_count() const { return pending_.size(); }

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
    std::deque<std::shared_ptr<Request>> pending_;
    std::vector<std::unique_ptr<BatchSlot>> slots_;
    uint64_t submitted_batch_count_ = 0;
};

} // namespace nexus::rhi::vulkan

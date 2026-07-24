#include "GpuUploadQueue.h"

#include "../../VulkanBufferUtils.h"
#include "../../core/Log.h"

#include <algorithm>
#include <cstring>

namespace nexus::rhi::vulkan {

struct GpuUploadQueue::Request {
    VkBuffer destination = VK_NULL_HANDLE;
    std::shared_ptr<std::vector<std::byte>> bytes;
    std::shared_ptr<GpuUploadTicket> ticket;
    std::string debug_name;
    std::shared_ptr<void> keep_alive;
    VkDeviceSize scheduled = 0;
    uint32_t in_flight_slices = 0;
};

struct GpuUploadQueue::SubmittedSlice {
    std::shared_ptr<Request> request;
    VkDeviceSize bytes = 0;
};

struct GpuUploadQueue::BatchSlot {
    VkBuffer staging_buffer = VK_NULL_HANDLE;
    VkDeviceMemory staging_memory = VK_NULL_HANDLE;
    void* mapped = nullptr;
    VkCommandBuffer command_buffer = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    bool in_flight = false;
    VkDeviceSize submitted_bytes = 0;
    std::vector<SubmittedSlice> slices;
};

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) *error = message;
}

} // namespace

GpuUploadQueue::~GpuUploadQueue() {
    shutdown();
}

GpuUploadQueue::GpuUploadQueue() = default;

bool GpuUploadQueue::init(
    VkPhysicalDevice physical_device,
    VkDevice device,
    VkCommandPool command_pool,
    VkQueue transfer_queue,
    VkDeviceSize frame_budget,
    std::string* error) {
    shutdown();
    if (physical_device == VK_NULL_HANDLE || device == VK_NULL_HANDLE ||
        command_pool == VK_NULL_HANDLE || transfer_queue == VK_NULL_HANDLE ||
        frame_budget == 0) {
        set_error(error, "GpuUploadQueue initialization arguments are invalid");
        return false;
    }
    physical_device_ = physical_device;
    device_ = device;
    command_pool_ = command_pool;
    transfer_queue_ = transfer_queue;
    frame_budget_ = frame_budget;

    constexpr size_t kBatchSlotCount = 2;
    for (size_t index = 0; index < kBatchSlotCount; ++index) {
        auto slot = std::make_unique<BatchSlot>();
        if (!create_slot(*slot, error)) {
            destroy_slot(*slot);
            shutdown();
            return false;
        }
        slots_.push_back(std::move(slot));
    }
    NEXUS_INFO(
        "Vulkan async upload queue initialized: {} reusable staging buffers, "
        "{} MiB/frame budget",
        slots_.size(),
        static_cast<uint64_t>(frame_budget_ / (1024ull * 1024ull)));
    return true;
}

bool GpuUploadQueue::create_slot(BatchSlot& slot, std::string* error) {
    try {
        create_vulkan_buffer(
            physical_device_,
            device_,
            frame_budget_,
            VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            slot.staging_buffer,
            slot.staging_memory);
    } catch (const std::exception& exception) {
        set_error(error, exception.what());
        return false;
    }
    VkResult result = vkMapMemory(
        device_, slot.staging_memory, 0, frame_budget_, 0, &slot.mapped);
    if (result != VK_SUCCESS) {
        set_error(error, "Cannot map reusable Vulkan staging buffer: " +
            std::string(vk_result_to_string(result)));
        return false;
    }

    VkCommandBufferAllocateInfo allocate_info{};
    allocate_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocate_info.commandPool = command_pool_;
    allocate_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocate_info.commandBufferCount = 1;
    result = vkAllocateCommandBuffers(
        device_, &allocate_info, &slot.command_buffer);
    if (result != VK_SUCCESS) {
        set_error(error, "Cannot allocate async upload command buffer: " +
            std::string(vk_result_to_string(result)));
        return false;
    }

    VkFenceCreateInfo fence_info{};
    fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    result = vkCreateFence(device_, &fence_info, nullptr, &slot.fence);
    if (result != VK_SUCCESS) {
        set_error(error, "Cannot create async upload fence: " +
            std::string(vk_result_to_string(result)));
        return false;
    }
    return true;
}

void GpuUploadQueue::destroy_slot(BatchSlot& slot) {
    if (device_ == VK_NULL_HANDLE) return;
    if (slot.mapped != nullptr && slot.staging_memory != VK_NULL_HANDLE) {
        vkUnmapMemory(device_, slot.staging_memory);
        slot.mapped = nullptr;
    }
    if (slot.fence != VK_NULL_HANDLE) {
        vkDestroyFence(device_, slot.fence, nullptr);
        slot.fence = VK_NULL_HANDLE;
    }
    if (slot.command_buffer != VK_NULL_HANDLE &&
        command_pool_ != VK_NULL_HANDLE) {
        vkFreeCommandBuffers(
            device_, command_pool_, 1, &slot.command_buffer);
        slot.command_buffer = VK_NULL_HANDLE;
    }
    if (slot.staging_buffer != VK_NULL_HANDLE) {
        vkDestroyBuffer(device_, slot.staging_buffer, nullptr);
        slot.staging_buffer = VK_NULL_HANDLE;
    }
    if (slot.staging_memory != VK_NULL_HANDLE) {
        vkFreeMemory(device_, slot.staging_memory, nullptr);
        slot.staging_memory = VK_NULL_HANDLE;
    }
}

std::shared_ptr<GpuUploadTicket> GpuUploadQueue::enqueue(
    VkBuffer destination,
    std::shared_ptr<std::vector<std::byte>> bytes,
    std::string debug_name,
    std::shared_ptr<void> keep_alive) {
    auto ticket = std::make_shared<GpuUploadTicket>();
    if (destination == VK_NULL_HANDLE || !bytes || bytes->empty() ||
        device_ == VK_NULL_HANDLE) {
        ticket->failed = true;
        ticket->complete = true;
        ticket->error = "Invalid asynchronous Vulkan upload request";
        return ticket;
    }
    auto request = std::make_shared<Request>();
    request->destination = destination;
    request->bytes = std::move(bytes);
    request->ticket = ticket;
    request->debug_name = std::move(debug_name);
    request->keep_alive = std::move(keep_alive);
    pending_.push_back(std::move(request));
    return ticket;
}

void GpuUploadQueue::retire_completed() {
    for (const std::unique_ptr<BatchSlot>& owned_slot : slots_) {
        BatchSlot& slot = *owned_slot;
        if (!slot.in_flight) continue;
        const VkResult status = vkGetFenceStatus(device_, slot.fence);
        if (status == VK_NOT_READY) continue;
        if (status != VK_SUCCESS) {
            for (SubmittedSlice& slice : slot.slices) {
                slice.request->ticket->failed = true;
                slice.request->ticket->error =
                    "Vulkan upload fence failed: " +
                    std::string(vk_result_to_string(status));
            }
        }
        for (SubmittedSlice& slice : slot.slices) {
            Request& request = *slice.request;
            if (request.in_flight_slices > 0) --request.in_flight_slices;
            if (request.scheduled == request.bytes->size() &&
                request.in_flight_slices == 0) {
                request.ticket->complete = true;
                if (!request.ticket->failed) {
                    NEXUS_INFO(
                        "GPU buffer upload completed: {} ({} bytes)",
                        request.debug_name,
                        request.bytes->size());
                }
                request.bytes.reset();
            }
        }
        slot.slices.clear();
        slot.submitted_bytes = 0;
        slot.in_flight = false;
    }
}

void GpuUploadQueue::process_frame() {
    if (device_ == VK_NULL_HANDLE) return;
    retire_completed();

    BatchSlot* slot = nullptr;
    for (const std::unique_ptr<BatchSlot>& candidate : slots_) {
        if (!candidate->in_flight) {
            slot = candidate.get();
            break;
        }
    }
    if (slot == nullptr || pending_.empty()) return;

    VkResult result = vkResetFences(device_, 1, &slot->fence);
    if (result != VK_SUCCESS) {
        fail_all("Cannot reset Vulkan upload fence: " +
            std::string(vk_result_to_string(result)));
        return;
    }
    result = vkResetCommandBuffer(slot->command_buffer, 0);
    if (result != VK_SUCCESS) {
        fail_all("Cannot reset Vulkan upload command buffer: " +
            std::string(vk_result_to_string(result)));
        return;
    }
    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    result = vkBeginCommandBuffer(slot->command_buffer, &begin_info);
    if (result != VK_SUCCESS) {
        fail_all("Cannot begin Vulkan upload command buffer: " +
            std::string(vk_result_to_string(result)));
        return;
    }

    VkDeviceSize staging_offset = 0;
    while (!pending_.empty() && staging_offset < frame_budget_) {
        const std::shared_ptr<Request> request = pending_.front();
        const VkDeviceSize total =
            static_cast<VkDeviceSize>(request->bytes->size());
        const VkDeviceSize remaining = total - request->scheduled;
        const VkDeviceSize slice_size =
            std::min(remaining, frame_budget_ - staging_offset);
        std::memcpy(
            static_cast<std::byte*>(slot->mapped) + staging_offset,
            request->bytes->data() + request->scheduled,
            static_cast<size_t>(slice_size));

        VkBufferCopy copy{};
        copy.srcOffset = staging_offset;
        copy.dstOffset = request->scheduled;
        copy.size = slice_size;
        vkCmdCopyBuffer(
            slot->command_buffer,
            slot->staging_buffer,
            request->destination,
            1,
            &copy);
        request->scheduled += slice_size;
        ++request->in_flight_slices;
        slot->slices.push_back({request, slice_size});
        staging_offset += slice_size;
        if (request->scheduled == total) pending_.pop_front();
    }

    result = vkEndCommandBuffer(slot->command_buffer);
    if (result == VK_SUCCESS) {
        VkSubmitInfo submit_info{};
        submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit_info.commandBufferCount = 1;
        submit_info.pCommandBuffers = &slot->command_buffer;
        result = vkQueueSubmit(
            transfer_queue_, 1, &submit_info, slot->fence);
    }
    if (result != VK_SUCCESS) {
        for (SubmittedSlice& slice : slot->slices) {
            if (slice.request->in_flight_slices > 0) {
                --slice.request->in_flight_slices;
            }
            slice.request->ticket->failed = true;
            slice.request->ticket->complete = true;
            slice.request->ticket->error =
                "Vulkan batched upload submit failed: " +
                std::string(vk_result_to_string(result));
        }
        slot->slices.clear();
        slot->submitted_bytes = 0;
        slot->in_flight = false;
        fail_all("Vulkan batched upload submit failed: " +
            std::string(vk_result_to_string(result)));
        return;
    }
    slot->submitted_bytes = staging_offset;
    slot->in_flight = true;
    ++submitted_batch_count_;
    NEXUS_INFO(
        "Vulkan upload batch #{} submitted: {} copies, {} bytes "
        "(budget {} bytes)",
        submitted_batch_count_,
        slot->slices.size(),
        static_cast<uint64_t>(staging_offset),
        static_cast<uint64_t>(frame_budget_));
}

void GpuUploadQueue::fail_all(const std::string& message) {
    for (const std::shared_ptr<Request>& request : pending_) {
        request->ticket->failed = true;
        request->ticket->complete = true;
        request->ticket->error = message;
    }
    pending_.clear();
    NEXUS_ERROR("{}", message);
}

bool GpuUploadQueue::idle() const {
    if (!pending_.empty()) return false;
    return std::none_of(
        slots_.begin(), slots_.end(),
        [](const std::unique_ptr<BatchSlot>& slot) {
            return slot->in_flight;
        });
}

void GpuUploadQueue::shutdown() {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
        retire_completed();
        fail_all("Vulkan upload queue shut down before upload completed");
        for (const std::unique_ptr<BatchSlot>& slot : slots_) {
            destroy_slot(*slot);
        }
    }
    slots_.clear();
    pending_.clear();
    physical_device_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
    command_pool_ = VK_NULL_HANDLE;
    transfer_queue_ = VK_NULL_HANDLE;
}

} // namespace nexus::rhi::vulkan

#include "GpuUploadQueue.h"
#include "../../core/ResourceCommitBudget.h"

#include "../../VulkanBufferUtils.h"
#include "../../core/Log.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <unordered_set>

namespace sentwin::rhi::vulkan {

struct GpuUploadQueue::Request {
    enum class Kind : uint8_t {
        Buffer,
        Image,
    };

    Kind kind = Kind::Buffer;
    VkBuffer destination = VK_NULL_HANDLE;
    VkImage destination_image = VK_NULL_HANDLE;
    uint32_t image_mip_levels = 1;
    uint32_t image_array_layers = 1;
    std::vector<GpuImageUploadRegion> image_regions;
    size_t image_region_index = 0;
    uint32_t image_region_row = 0;
    bool image_transfer_layout_recorded = false;
    bool image_shader_layout_recorded = false;
    GpuUploadPayload payload;
    std::shared_ptr<GpuUploadTicket> ticket;
    std::string debug_name;
    std::shared_ptr<void> keep_alive;
    VkDeviceSize scheduled = 0;
    VkDeviceSize destination_offset = 0;
    uint32_t in_flight_slices = 0;
    bool cancelled = false;
};

struct GpuUploadQueue::SubmittedSlice {
    std::shared_ptr<Request> request;
    VkDeviceSize bytes = 0;
};

struct GpuUploadQueue::BatchSlot {
    StagingBufferAllocation* staging = nullptr;
    VkCommandBuffer command_buffer = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    bool in_flight = false;
    uint64_t timeline_value = 0;
    VkDeviceSize submitted_bytes = 0;
    std::vector<SubmittedSlice> slices;
};

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) *error = message;
}

double elapsed_milliseconds(
    std::chrono::steady_clock::time_point started_at) {
    return std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - started_at).count();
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
    std::string* error,
    bool timeline_semaphore_enabled) {
    shutdown();
    if (physical_device == VK_NULL_HANDLE || device == VK_NULL_HANDLE ||
        command_pool == VK_NULL_HANDLE || transfer_queue == VK_NULL_HANDLE ||
        !valid_frame_budget(frame_budget)) {
        set_error(error, "GpuUploadQueue initialization arguments are invalid");
        return false;
    }
    physical_device_ = physical_device;
    device_ = device;
    command_pool_ = command_pool;
    transfer_queue_ = transfer_queue;
    frame_budget_ = frame_budget;
    timeline_enabled_ = timeline_semaphore_enabled;
    if (timeline_enabled_) {
        VkSemaphoreTypeCreateInfo type_info{};
        type_info.sType =
            VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
        type_info.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        type_info.initialValue = 0;
        VkSemaphoreCreateInfo semaphore_info{};
        semaphore_info.sType =
            VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        semaphore_info.pNext = &type_info;
        if (vkCreateSemaphore(
                device_, &semaphore_info, nullptr,
                &timeline_semaphore_) != VK_SUCCESS) {
            timeline_enabled_ = false;
            timeline_semaphore_ = VK_NULL_HANDLE;
            SENTWIN_WARN(
                "Timeline Semaphore creation failed; using Fence fallback");
        }
    }
    statistics_.timeline_enabled = timeline_enabled_;
    if (!staging_pool_.init(
            physical_device_,
            device_,
            kDefaultStagingPoolBudget,
            error)) {
        shutdown();
        return false;
    }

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
    accepting_uploads_ = true;
    SENTWIN_INFO(
        "Vulkan async upload queue initialized: {} batch slots, "
        "{} MiB/frame budget, {} MiB staging pool budget, sync={}",
        slots_.size(),
        static_cast<uint64_t>(frame_budget_ / (1024ull * 1024ull)),
        static_cast<uint64_t>(
            staging_pool_.budget() / (1024ull * 1024ull)),
        timeline_enabled_ ? "Timeline Semaphore" : "Fence");
    return true;
}

void GpuUploadQueue::init_for_testing(
    VkDeviceSize frame_budget,
    size_t fail_enqueue_after) {
    shutdown();
    frame_budget_ = frame_budget;
    testing_fail_enqueue_after_ = fail_enqueue_after;
    testing_enqueue_count_ = 0;
    testing_ = true;
    accepting_uploads_ = true;
    statistics_.timeline_enabled = true;
}

bool GpuUploadQueue::create_slot(BatchSlot& slot, std::string* error) {
    VkCommandBufferAllocateInfo allocate_info{};
    allocate_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocate_info.commandPool = command_pool_;
    allocate_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocate_info.commandBufferCount = 1;
    VkResult result = vkAllocateCommandBuffers(
        device_, &allocate_info, &slot.command_buffer);
    if (result != VK_SUCCESS) {
        set_error(error, "Cannot allocate async upload command buffer: " +
            std::string(vk_result_to_string(result)));
        return false;
    }

    if (!timeline_enabled_) {
        VkFenceCreateInfo fence_info{};
        fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        result = vkCreateFence(
            device_, &fence_info, nullptr, &slot.fence);
        if (result != VK_SUCCESS) {
            set_error(error, "Cannot create async upload fence: " +
                std::string(vk_result_to_string(result)));
            return false;
        }
    }
    return true;
}

void GpuUploadQueue::record_buffer_allocation(double milliseconds) {
    statistics_.buffer_allocate_milliseconds += milliseconds;
    ++statistics_.buffer_count;
    ++statistics_.memory_allocation_count;
}

void GpuUploadQueue::record_payload_prepare_copy(
    uint64_t bytes,
    uint64_t count) {
    statistics_.payload_prepare_copy_bytes += bytes;
    statistics_.payload_prepare_copy_count += count;
}

void GpuUploadQueue::destroy_slot(BatchSlot& slot) {
    if (device_ == VK_NULL_HANDLE) return;
    if (slot.staging) staging_pool_.release(slot.staging);
    slot.staging = nullptr;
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
}

std::shared_ptr<GpuUploadTicket> GpuUploadQueue::enqueue(
    VkBuffer destination,
    std::shared_ptr<std::vector<std::byte>> bytes,
    std::string debug_name,
    std::shared_ptr<void> keep_alive,
    VkDeviceSize destination_offset) {
    return enqueue(
        destination,
        bytes && !bytes->empty()
            ? GpuUploadPayload::from_vector(std::move(bytes))
            : GpuUploadPayload{},
        std::move(debug_name),
        std::move(keep_alive),
        destination_offset);
}

std::shared_ptr<GpuUploadTicket> GpuUploadQueue::enqueue(
    VkBuffer destination,
    GpuUploadPayload payload,
    std::string debug_name,
    std::shared_ptr<void> keep_alive,
    VkDeviceSize destination_offset) {
    auto ticket = std::make_shared<GpuUploadTicket>();
    if (!accepting_uploads_) {
        ticket->failed = true;
        ticket->error = "GPU upload queue is shutting down";
        ticket->finish();
        return ticket;
    }
    if (testing_ &&
        testing_enqueue_count_++ >=
            testing_fail_enqueue_after_) {
        ticket->failed = true;
        ticket->error = "Injected asynchronous upload failure";
        ticket->finish();
        return ticket;
    }
    if (destination == VK_NULL_HANDLE || !payload.valid() ||
        (!testing_ && device_ == VK_NULL_HANDLE)) {
        ticket->failed = true;
        ticket->error = "Invalid asynchronous Vulkan upload request";
        ticket->finish();
        return ticket;
    }
    auto request = std::make_shared<Request>();
    request->destination = destination;
    request->payload = std::move(payload);
    request->ticket = ticket;
    request->debug_name = std::move(debug_name);
    request->keep_alive = std::move(keep_alive);
    request->destination_offset = destination_offset;
    pending_.push_back(std::move(request));
    return ticket;
}

std::shared_ptr<GpuUploadTicket> GpuUploadQueue::enqueue_image(
    VkImage destination,
    uint32_t mip_levels,
    uint32_t array_layers,
    std::shared_ptr<std::vector<std::byte>> bytes,
    std::vector<GpuImageUploadRegion> regions,
    std::string debug_name,
    std::shared_ptr<void> keep_alive) {
    auto ticket = std::make_shared<GpuUploadTicket>();
    if (!accepting_uploads_) {
        ticket->failed = true;
        ticket->error = "GPU upload queue is shutting down";
        ticket->finish();
        return ticket;
    }
    if (testing_ &&
        testing_enqueue_count_++ >= testing_fail_enqueue_after_) {
        ticket->failed = true;
        ticket->error = "Injected asynchronous upload failure";
        ticket->finish();
        return ticket;
    }
    const bool invalid_destination =
        destination == VK_NULL_HANDLE && !testing_;
    if (invalid_destination || !bytes || bytes->empty() ||
        regions.empty() || mip_levels == 0 || array_layers == 0 ||
        (!testing_ && device_ == VK_NULL_HANDLE)) {
        ticket->failed = true;
        ticket->error = "Invalid asynchronous Vulkan Image upload request";
        ticket->finish();
        return ticket;
    }
    VkDeviceSize region_bytes = 0;
    for (const GpuImageUploadRegion& region : regions) {
        const bool invalid =
            region.data_size == 0 ||
            region.image_extent.width == 0 ||
            region.image_extent.height == 0 ||
            region.image_extent.depth != 1 ||
            region.mip_level >= mip_levels ||
            region.array_layer >= array_layers ||
            region.data_offset > bytes->size() ||
            region.data_size > bytes->size() - region.data_offset ||
            region.data_size % region.image_extent.height != 0 ||
            region.data_size / region.image_extent.height >
                frame_budget_;
        if (invalid) {
            ticket->failed = true;
            ticket->error =
                "Invalid or over-budget Vulkan Image upload region";
            ticket->finish();
            return ticket;
        }
        region_bytes += region.data_size;
    }
    if (region_bytes != bytes->size()) {
        ticket->failed = true;
        ticket->error =
            "Vulkan Image upload regions do not cover the payload";
        ticket->finish();
        return ticket;
    }
    auto request = std::make_shared<Request>();
    request->kind = Request::Kind::Image;
    request->destination_image = destination;
    request->image_mip_levels = mip_levels;
    request->image_array_layers = array_layers;
    request->image_regions = std::move(regions);
    request->payload = GpuUploadPayload::from_vector(std::move(bytes));
    request->ticket = ticket;
    request->debug_name = std::move(debug_name);
    request->keep_alive = std::move(keep_alive);
    pending_.push_back(std::move(request));
    ++statistics_.image_upload_count;
    return ticket;
}

bool GpuUploadQueue::cancel(
    const std::shared_ptr<GpuUploadTicket>& ticket,
    std::string reason) {
    if (!ticket || ticket->complete) return false;
    std::shared_ptr<Request> matched;
    for (const auto& request : pending_) {
        if (request->ticket == ticket) {
            matched = request;
            break;
        }
    }
    if (!matched) {
        for (const auto& slot : slots_) {
            const auto found = std::find_if(
                slot->slices.begin(), slot->slices.end(),
                [&ticket](const SubmittedSlice& slice) {
                    return slice.request->ticket == ticket;
                });
            if (found != slot->slices.end()) {
                matched = found->request;
                break;
            }
        }
    }
    if (!matched) return false;
    matched->cancelled = true;
    matched->ticket->cancelled = true;
    if (matched->kind == Request::Kind::Image)
        ++statistics_.image_upload_cancel_count;
    matched->ticket->failed = true;
    matched->ticket->error = std::move(reason);
    matched->scheduled =
        static_cast<VkDeviceSize>(matched->payload.size);
    std::erase_if(
        pending_,
        [&matched](const std::shared_ptr<Request>& request) {
            return request == matched;
        });
    if (matched->in_flight_slices == 0) {
        matched->ticket->finish();
        matched->payload = {};
        matched->keep_alive.reset();
    }
    return true;
}

void GpuUploadQueue::retire_completed() {
    uint64_t completed_timeline_value = 0;
    if (timeline_enabled_) {
        const auto query_started = std::chrono::steady_clock::now();
        const VkResult query_result = vkGetSemaphoreCounterValue(
            device_,
            timeline_semaphore_,
            &completed_timeline_value);
        statistics_.fence_or_timeline_wait_milliseconds +=
            elapsed_milliseconds(query_started);
        if (query_result != VK_SUCCESS) return;
    }
    for (const std::unique_ptr<BatchSlot>& owned_slot : slots_) {
        BatchSlot& slot = *owned_slot;
        if (!slot.in_flight) continue;
        VkResult status = VK_SUCCESS;
        if (timeline_enabled_) {
            if (completed_timeline_value < slot.timeline_value)
                status = VK_NOT_READY;
        } else {
            const auto wait_started =
                std::chrono::steady_clock::now();
            status = vkGetFenceStatus(device_, slot.fence);
            statistics_.fence_or_timeline_wait_milliseconds +=
                elapsed_milliseconds(wait_started);
        }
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
            if (request.payload.valid() &&
                request.scheduled == request.payload.size &&
                request.in_flight_slices == 0) {
                request.ticket->finish();
                if (!request.ticket->failed) {
                    SENTWIN_TRACE(
                        "GPU {} upload completed: {} ({} bytes)",
                        request.kind == Request::Kind::Image
                            ? "Image" : "Buffer",
                        request.debug_name,
                        request.payload.size);
                }
                request.payload = {};
                request.keep_alive.reset();
            }
        }
        slot.slices.clear();
        slot.submitted_bytes = 0;
        slot.in_flight = false;
        slot.timeline_value = 0;
        staging_pool_.release(slot.staging);
        slot.staging = nullptr;
    }
}

uint64_t GpuUploadQueue::retained_payload_bytes() const {
    std::unordered_set<const Request*> seen;
    uint64_t bytes = 0;
    const auto visit = [&](const std::shared_ptr<Request>& request) {
        if (seen.insert(request.get()).second) bytes += request->payload.size;
    };
    for (const auto& request : pending_) visit(request);
    for (const auto& slot : slots_) for (const auto& slice : slot->slices) visit(slice.request);
    return bytes;
}

void GpuUploadQueue::process_frame() {
    const auto frame_started = std::chrono::steady_clock::now();
    struct Observation {
        GpuUploadQueue& queue;core::ResourceCommitBudget* ledger;
        ~Observation(){if(ledger){const auto n=queue.pending_upload_count();
            // Do not scan/deduplicate the upload owner graph for per-frame UI.
            // Memory remains in the existing upload/cache gauges; unknown here
            // is N/A rather than an invented disjoint zero-byte queue.
            ledger->observe(core::CommitLane::Upload,n,n?UINT64_MAX:0,n?-1.:0.);
        }}
    } observation{*this,core::active_resource_commit_budget};
    statistics_.frame_copy_count = 0;
    struct Accounting {
        GpuUploadStatistics& statistics;
        std::chrono::steady_clock::time_point started;
        ~Accounting() {
            statistics.frame_cpu_milliseconds = elapsed_milliseconds(started);
            if (statistics.frame_cpu_milliseconds > 4.0) ++statistics.cpu_budget_overruns;
            if (statistics.frame_copy_count > 0 && Log::core())
                SENTWIN_TRACE("UPLOAD_FRAME_CPU Ms={} Copies={} Bytes={} Overrun={}",
                    statistics.frame_cpu_milliseconds, statistics.frame_copy_count,
                    statistics.frame_upload_bytes, statistics.frame_cpu_milliseconds > 4.0);
        }
    } accounting{statistics_, frame_started};
    constexpr size_t copy_limit = 256;
    statistics_.frame_upload_bytes = 0;
    if(!testing_&&device_!=VK_NULL_HANDLE)retire_completed(); // retirement cannot be budget-blocked
    if(pending_.empty()){
        if(auto* budget=core::active_resource_commit_budget)budget->idle(core::CommitLane::Upload);
        return;
    }
    core::CommitStep commit(core::CommitLane::Upload,core::CommitReason::UploadBatch);
    if(!commit)return;
    const double cpu_limit=core::active_resource_commit_budget?std::min(4.,core::active_resource_commit_budget->remaining_ms()):4.;
    if (testing_) {
        statistics_.frame_upload_bytes = 0;
        VkDeviceSize remaining_budget = frame_budget_;
        uint64_t copies = 0;
        while (!pending_.empty() && remaining_budget > 0 && copies < copy_limit &&
            (copies == 0 || elapsed_milliseconds(frame_started) < cpu_limit)) {
            const auto request = pending_.front();
            const VkDeviceSize remaining =
                request->payload.size - request->scheduled;
            const VkDeviceSize copied =
                std::min(remaining, remaining_budget);
            request->scheduled += copied;
            remaining_budget -= copied;
            statistics_.frame_upload_bytes += copied;
            statistics_.data_copy_bytes += copied;
            statistics_.staging_copy_bytes += copied;
            ++statistics_.data_copy_count;
            ++statistics_.staging_copy_count;
            if (request->kind == Request::Kind::Image)
                statistics_.image_upload_bytes += copied;
            ++copies;
            ++statistics_.frame_copy_count;
            if (request->scheduled == request->payload.size) {
                request->ticket->timeline_value =
                    next_timeline_value_ + 1;
                request->ticket->finish();
                pending_.pop_front();
            }
        }
        if (copies > 0) {
            ++next_timeline_value_;
            ++submitted_batch_count_;
            ++statistics_.submission_count;
            statistics_.timeline_value = next_timeline_value_;
            statistics_.peak_frame_upload_bytes = std::max(
                statistics_.peak_frame_upload_bytes,
                statistics_.frame_upload_bytes);
        }
        return;
    }
    if (device_ == VK_NULL_HANDLE) return;
    statistics_.frame_upload_bytes = 0;

    BatchSlot* slot = nullptr;
    for (const std::unique_ptr<BatchSlot>& candidate : slots_) {
        if (!candidate->in_flight) {
            slot = candidate.get();
            break;
        }
    }
    if (slot == nullptr || pending_.empty()) return;

    VkDeviceSize requested_bytes = 0;
    for (const auto& request : pending_) {
        requested_bytes += std::min(
            static_cast<VkDeviceSize>(
                request->payload.size) - request->scheduled,
            frame_budget_ - requested_bytes);
        if (requested_bytes == frame_budget_) break;
    }
    std::string staging_error;
    slot->staging =
        staging_pool_.acquire(requested_bytes, &staging_error);
    if (!slot->staging) {
        fail_all("Cannot acquire staging buffer: " + staging_error);
        return;
    }
    const auto release_staging = [&] {
        staging_pool_.release(slot->staging);
        slot->staging = nullptr;
    };

    VkResult result = VK_SUCCESS;
    if (!timeline_enabled_)
        result = vkResetFences(device_, 1, &slot->fence);
    const auto command_setup_started = std::chrono::steady_clock::now();
    if (result != VK_SUCCESS) {
        fail_all("Cannot reset Vulkan upload fence: " +
            std::string(vk_result_to_string(result)));
        release_staging();
        return;
    }
    result = vkResetCommandBuffer(slot->command_buffer, 0);
    if (result != VK_SUCCESS) {
        fail_all("Cannot reset Vulkan upload command buffer: " +
            std::string(vk_result_to_string(result)));
        release_staging();
        return;
    }
    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    result = vkBeginCommandBuffer(slot->command_buffer, &begin_info);
    if (result != VK_SUCCESS) {
        fail_all("Cannot begin Vulkan upload command buffer: " +
            std::string(vk_result_to_string(result)));
        release_staging();
        return;
    }
    statistics_.command_record_milliseconds +=
        elapsed_milliseconds(command_setup_started);

    VkDeviceSize staging_offset = 0;
    while (!pending_.empty() &&
           staging_offset < slot->staging->size && statistics_.frame_copy_count < copy_limit &&
           (statistics_.frame_copy_count == 0 || elapsed_milliseconds(frame_started) < cpu_limit)) {
        const std::shared_ptr<Request> request = pending_.front();
        if (request->kind == Request::Kind::Image) {
            const VkDeviceSize aligned =
                (staging_offset + 3) & ~VkDeviceSize{3};
            if (aligned >= slot->staging->size) break;
            staging_offset = aligned;
        }
        const VkDeviceSize total =
            static_cast<VkDeviceSize>(request->payload.size);
        const VkDeviceSize remaining = total - request->scheduled;
        const VkDeviceSize slice_size =
            std::min(
                std::min<VkDeviceSize>(remaining, 1024ull * 1024), slot->staging->size - staging_offset);
        const auto copy_started = std::chrono::steady_clock::now();
        const auto record_started = std::chrono::steady_clock::now();
        VkDeviceSize copied_bytes = 0;
        if (request->kind == Request::Kind::Buffer) {
            std::memcpy(
                static_cast<std::byte*>(slot->staging->mapped) +
                    staging_offset,
                request->payload.data + request->scheduled,
                static_cast<size_t>(slice_size));
            VkBufferCopy copy{};
            copy.srcOffset = staging_offset;
            copy.dstOffset =
                request->destination_offset + request->scheduled;
            copy.size = slice_size;
            vkCmdCopyBuffer(
                slot->command_buffer,
                slot->staging->buffer,
                request->destination,
                1,
                &copy);
            copied_bytes = slice_size;
        } else {
            if (!request->image_transfer_layout_recorded) {
                VkImageMemoryBarrier barrier{};
                barrier.sType =
                    VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                barrier.newLayout =
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                barrier.srcQueueFamilyIndex =
                    VK_QUEUE_FAMILY_IGNORED;
                barrier.dstQueueFamilyIndex =
                    VK_QUEUE_FAMILY_IGNORED;
                barrier.image = request->destination_image;
                barrier.subresourceRange = {
                    VK_IMAGE_ASPECT_COLOR_BIT, 0,
                    request->image_mip_levels, 0,
                    request->image_array_layers};
                barrier.dstAccessMask =
                    VK_ACCESS_TRANSFER_WRITE_BIT;
                vkCmdPipelineBarrier(
                    slot->command_buffer,
                    VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT,
                    0, 0, nullptr, 0, nullptr, 1, &barrier);
                request->image_transfer_layout_recorded = true;
            }
            std::vector<VkBufferImageCopy> image_copies;
            VkDeviceSize available =
                slot->staging->size - staging_offset;
            while (request->image_region_index <
                       request->image_regions.size() &&
                   available > 0 && image_copies.size() < copy_limit &&
                   (image_copies.empty() || elapsed_milliseconds(frame_started) < cpu_limit)) {
                const GpuImageUploadRegion& region =
                    request->image_regions[
                        request->image_region_index];
                const VkDeviceSize row_bytes =
                    region.data_size / region.image_extent.height;
                const uint32_t rows_remaining =
                    region.image_extent.height -
                    request->image_region_row;
                const uint32_t row_count =
                    static_cast<uint32_t>(std::min<VkDeviceSize>(
                        rows_remaining, available / row_bytes));
                if (row_count == 0) break;
                const VkDeviceSize bytes_to_copy =
                    row_bytes * row_count;
                const VkDeviceSize source_offset =
                    region.data_offset +
                    row_bytes * request->image_region_row;
                std::memcpy(
                    static_cast<std::byte*>(
                        slot->staging->mapped) +
                        staging_offset + copied_bytes,
                    request->payload.data + source_offset,
                    static_cast<size_t>(bytes_to_copy));
                VkBufferImageCopy copy{};
                copy.bufferOffset =
                    staging_offset + copied_bytes;
                copy.imageSubresource = {
                    VK_IMAGE_ASPECT_COLOR_BIT,
                    region.mip_level,
                    region.array_layer,
                    1};
                copy.imageOffset = {
                    region.image_offset.x,
                    region.image_offset.y +
                        static_cast<int32_t>(
                            request->image_region_row),
                    region.image_offset.z};
                copy.imageExtent = {
                    region.image_extent.width,
                    row_count,
                    1};
                image_copies.push_back(copy);
                copied_bytes += bytes_to_copy;
                available -= bytes_to_copy;
                request->image_region_row += row_count;
                if (request->image_region_row ==
                    region.image_extent.height) {
                    ++request->image_region_index;
                    request->image_region_row = 0;
                }
            }
            if (!image_copies.empty()) {
                vkCmdCopyBufferToImage(
                    slot->command_buffer,
                    slot->staging->buffer,
                    request->destination_image,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    static_cast<uint32_t>(image_copies.size()),
                    image_copies.data());
            }
            if (request->image_region_index ==
                    request->image_regions.size() &&
                !request->image_shader_layout_recorded) {
                VkImageMemoryBarrier barrier{};
                barrier.sType =
                    VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                barrier.oldLayout =
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                barrier.newLayout =
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                barrier.srcQueueFamilyIndex =
                    VK_QUEUE_FAMILY_IGNORED;
                barrier.dstQueueFamilyIndex =
                    VK_QUEUE_FAMILY_IGNORED;
                barrier.image = request->destination_image;
                barrier.subresourceRange = {
                    VK_IMAGE_ASPECT_COLOR_BIT, 0,
                    request->image_mip_levels, 0,
                    request->image_array_layers};
                barrier.srcAccessMask =
                    VK_ACCESS_TRANSFER_WRITE_BIT;
                barrier.dstAccessMask =
                    VK_ACCESS_SHADER_READ_BIT;
                vkCmdPipelineBarrier(
                    slot->command_buffer,
                    VK_PIPELINE_STAGE_TRANSFER_BIT,
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                    0, 0, nullptr, 0, nullptr, 1, &barrier);
                request->image_shader_layout_recorded = true;
            }
        }
        statistics_.command_record_milliseconds +=
            elapsed_milliseconds(record_started);
        if (copied_bytes == 0) break;
        statistics_.staging_copy_milliseconds +=
            elapsed_milliseconds(copy_started);
        statistics_.data_copy_bytes +=
            static_cast<uint64_t>(copied_bytes);
        statistics_.staging_copy_bytes +=
            static_cast<uint64_t>(copied_bytes);
        ++statistics_.data_copy_count;
        ++statistics_.staging_copy_count;
        ++statistics_.frame_copy_count;
        if (request->kind == Request::Kind::Image)
            statistics_.image_upload_bytes +=
                static_cast<uint64_t>(copied_bytes);
        request->scheduled += copied_bytes;
        ++request->in_flight_slices;
        slot->slices.push_back({request, copied_bytes});
        staging_offset += copied_bytes;
        if (request->scheduled == total) pending_.pop_front();
    }

    const auto end_record_started = std::chrono::steady_clock::now();
    result = vkEndCommandBuffer(slot->command_buffer);
    statistics_.command_record_milliseconds +=
        elapsed_milliseconds(end_record_started);
    if (result == VK_SUCCESS) {
        VkSubmitInfo submit_info{};
        submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit_info.commandBufferCount = 1;
        submit_info.pCommandBuffers = &slot->command_buffer;
        VkTimelineSemaphoreSubmitInfo timeline_submit{};
        uint64_t signal_value = 0;
        if (timeline_enabled_) {
            signal_value = ++next_timeline_value_;
            timeline_submit.sType =
                VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
            timeline_submit.signalSemaphoreValueCount = 1;
            timeline_submit.pSignalSemaphoreValues = &signal_value;
            submit_info.pNext = &timeline_submit;
            submit_info.signalSemaphoreCount = 1;
            submit_info.pSignalSemaphores = &timeline_semaphore_;
            slot->timeline_value = signal_value;
            for (SubmittedSlice& slice : slot->slices)
                slice.request->ticket->timeline_value = signal_value;
        }
        const auto submit_started = std::chrono::steady_clock::now();
        result = vkQueueSubmit(
            transfer_queue_,
            1,
            &submit_info,
            timeline_enabled_ ? VK_NULL_HANDLE : slot->fence);
        statistics_.queue_submit_milliseconds +=
            elapsed_milliseconds(submit_started);
    }
    if (result != VK_SUCCESS) {
        for (SubmittedSlice& slice : slot->slices) {
            if (slice.request->in_flight_slices > 0) {
                --slice.request->in_flight_slices;
            }
            slice.request->ticket->failed = true;
            slice.request->ticket->error =
                "Vulkan batched upload submit failed: " +
                std::string(vk_result_to_string(result));
            slice.request->scheduled =
                static_cast<VkDeviceSize>(
                    slice.request->payload.size);
            if (slice.request->in_flight_slices == 0)
                slice.request->ticket->finish();
        }
        slot->slices.clear();
        slot->submitted_bytes = 0;
        slot->in_flight = false;
        staging_pool_.release(slot->staging);
        slot->staging = nullptr;
        fail_all("Vulkan batched upload submit failed: " +
            std::string(vk_result_to_string(result)));
        return;
    }
    slot->submitted_bytes = staging_offset;
    slot->in_flight = true;
    ++submitted_batch_count_;
    ++statistics_.submission_count;
    statistics_.frame_upload_bytes =
        static_cast<uint64_t>(staging_offset);
    statistics_.peak_frame_upload_bytes = std::max(
        statistics_.peak_frame_upload_bytes,
        statistics_.frame_upload_bytes);
    statistics_.timeline_value = slot->timeline_value;
    SENTWIN_TRACE(
        "Vulkan upload batch #{} submitted: {} copies, {} bytes "
        "(budget {} bytes, timelineValue={})",
        submitted_batch_count_,
        slot->slices.size(),
        static_cast<uint64_t>(staging_offset),
        static_cast<uint64_t>(frame_budget_),
        slot->timeline_value);
    const auto pool_statistics = staging_pool_.statistics();
    SENTWIN_TRACE(
        "Staging Buffer Pool: allocations={}, reuse={}, discards={}, "
        "currentBytes={}, peakBytes={}, budgetBytes={}",
        pool_statistics.allocation_count,
        pool_statistics.reuse_count,
        pool_statistics.discard_count,
        pool_statistics.current_bytes,
        pool_statistics.peak_bytes,
        static_cast<uint64_t>(staging_pool_.budget()));
}

void GpuUploadQueue::fail_all(const std::string& message) {
    for (const std::shared_ptr<Request>& request : pending_) {
        request->ticket->failed = true;
        request->ticket->error = message;
        request->scheduled =
            static_cast<VkDeviceSize>(request->payload.size);
        if (request->in_flight_slices == 0) {
            request->ticket->finish();
            request->payload = {};
            request->keep_alive.reset();
        }
    }
    pending_.clear();
    if (!testing_) SENTWIN_ERROR("{}", message);
}

bool GpuUploadQueue::idle() const {
    if (!pending_.empty()) return false;
    return std::none_of(
        slots_.begin(), slots_.end(),
        [](const std::unique_ptr<BatchSlot>& slot) {
            return slot->in_flight;
        });
}

void GpuUploadQueue::begin_shutdown() {
    accepting_uploads_ = false;
}

GpuUploadShutdownResult GpuUploadQueue::drain() {
    GpuUploadShutdownResult result;
    begin_shutdown();

    // Pending requests have not been fully submitted. Cancel only their
    // unsubmitted work; submitted slices remain alive until their sync object
    // signals below.
    for (const std::shared_ptr<Request>& request : pending_) {
        request->ticket->failed = true;
        request->ticket->error =
            "GPU upload cancelled during renderer shutdown";
        request->ticket->cancelled = true;
        request->scheduled =
            static_cast<VkDeviceSize>(request->payload.size);
        if (request->in_flight_slices == 0) {
            request->ticket->finish();
            request->payload = {};
            request->keep_alive.reset();
        }
        ++result.cancelled_requests;
    }
    pending_.clear();

    if (testing_) return result;
    if (device_ == VK_NULL_HANDLE) return result;

    const auto wait_started = std::chrono::steady_clock::now();
    VkResult wait_result = VK_SUCCESS;
    if (timeline_enabled_) {
        uint64_t target_value = 0;
        for (const auto& slot : slots_) {
            if (!slot->in_flight) continue;
            target_value = std::max(
                target_value, slot->timeline_value);
            ++result.waited_batches;
        }
        if (target_value > 0) {
            VkSemaphoreWaitInfo wait_info{};
            wait_info.sType =
                VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO;
            wait_info.semaphoreCount = 1;
            wait_info.pSemaphores = &timeline_semaphore_;
            wait_info.pValues = &target_value;
            wait_result = vkWaitSemaphores(
                device_, &wait_info, UINT64_MAX);
        }
    } else {
        std::vector<VkFence> fences;
        for (const auto& slot : slots_) {
            if (!slot->in_flight) continue;
            fences.push_back(slot->fence);
            ++result.waited_batches;
        }
        if (!fences.empty()) {
            wait_result = vkWaitForFences(
                device_,
                static_cast<uint32_t>(fences.size()),
                fences.data(),
                VK_TRUE,
                UINT64_MAX);
        }
    }
    statistics_.fence_or_timeline_wait_milliseconds +=
        elapsed_milliseconds(wait_started);

    if (wait_result != VK_SUCCESS) {
        result.success = false;
        result.error =
            "Cannot drain submitted Vulkan uploads: " +
            std::string(vk_result_to_string(wait_result));
        for (const auto& slot : slots_) {
            if (!slot->in_flight) continue;
            for (const SubmittedSlice& slice : slot->slices) {
                slice.request->ticket->failed = true;
                slice.request->ticket->error = result.error;
                slice.request->ticket->finish();
            }
        }
        SENTWIN_ERROR("{}", result.error);
        return result;
    }

    retire_completed();
    result.completed_batches = result.waited_batches;
    return result;
}

void GpuUploadQueue::shutdown() {
    const GpuUploadShutdownResult drain_result = drain();
    if (device_ != VK_NULL_HANDLE) {
        // A failed device wait cannot leave host-side references alive during
        // teardown. The device is already failing, so settle their tickets.
        if (!drain_result.success) {
            for (const auto& slot : slots_) {
                for (const SubmittedSlice& slice : slot->slices) {
                    slice.request->ticket->failed = true;
                    slice.request->ticket->finish();
                }
            }
        }
        for (const std::unique_ptr<BatchSlot>& slot : slots_) {
            destroy_slot(*slot);
        }
        staging_pool_.shutdown();
        if (timeline_semaphore_ != VK_NULL_HANDLE) {
            vkDestroySemaphore(
                device_, timeline_semaphore_, nullptr);
            timeline_semaphore_ = VK_NULL_HANDLE;
        }
    }
    slots_.clear();
    pending_.clear();
    physical_device_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
    command_pool_ = VK_NULL_HANDLE;
    transfer_queue_ = VK_NULL_HANDLE;
    timeline_enabled_ = false;
    next_timeline_value_ = 0;
    testing_enqueue_count_ = 0;
    testing_fail_enqueue_after_ =
        std::numeric_limits<size_t>::max();
    testing_ = false;
    accepting_uploads_ = false;
    statistics_ = {};
}

} // namespace sentwin::rhi::vulkan

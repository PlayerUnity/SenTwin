#include "../../src/rhi/vulkan/GpuUploadQueue.h"
#include "../../src/core/FrameWorkBudget.h"
#include "../../src/core/ResourceCommitBudget.h"

#include <cstddef>
#include <iostream>
#include <memory>
#include <vector>

using sentwin::rhi::vulkan::GpuUploadQueue;
using sentwin::rhi::vulkan::GpuImageUploadRegion;
using sentwin::rhi::vulkan::GpuUploadPayload;

namespace {

bool require(bool condition, const char* message) {
    if (condition) return true;
    std::cerr << "FAILED: " << message << '\n';
    return false;
}

std::shared_ptr<std::vector<std::byte>> bytes(size_t size) {
    return std::make_shared<std::vector<std::byte>>(size);
}

VkBuffer test_buffer() {
    return reinterpret_cast<VkBuffer>(static_cast<uintptr_t>(1));
}

VkImage test_image() {
    return reinterpret_cast<VkImage>(static_cast<uintptr_t>(2));
}

} // namespace

int main() {
    bool passed = true;
    constexpr VkDeviceSize mib = 1024ull * 1024ull;
    {
        using namespace sentwin::core;
        GpuUploadQueue queue;queue.init_for_testing(4);
        auto owner=bytes(8);auto ticket=queue.enqueue(test_buffer(),owner,"commit-backlog");
        ResourceCommitBudget budget;
        {CommitFrameBinding frame(budget,1);budget.finish(CommitLane::Model,CommitReason::ModelPublish,0,20);
            queue.process_frame();passed&=require(!ticket->complete&&queue.pending_upload_count()==1,"Budget wait lost/partially published upload");}
        {CommitFrameBinding frame(budget,2);queue.process_frame();
            passed&=require(!ticket->complete&&queue.statistics().frame_upload_bytes==4,"Original byte slicing changed");}
        {CommitFrameBinding frame(budget,3);queue.process_frame();passed&=require(ticket->complete&&!ticket->failed,"Deferred upload did not finish across frames");}
        ticket=queue.enqueue(test_buffer(),bytes(8),"cancel-during-budget-wait");
        {CommitFrameBinding frame(budget,4);budget.finish(CommitLane::Model,CommitReason::ModelPublish,0,20);
            const auto drained=queue.drain();passed&=require(drained.success&&ticket->complete&&ticket->failed,"Shutdown drain must bypass commit admission");}
    }
    {
        sentwin::core::FrameWorkBudget budget{2, 16, 4.0};
        passed &= require(budget.can_start(64, 100), "First oversized work item starved");
        budget.finish(64, 10);
        passed &= require(budget.overrun && !budget.can_start(1, 10), "Overshoot did not stop admission");
        sentwin::core::FrameWorkBudget timed{4, 100, 4.0};
        timed.finish(1, 1);
        passed &= require(!timed.can_start(1, 4.1) && !timed.can_start(100, 1), "Time/byte admission failed");
        sentwin::core::FrameWorkBudget counted{1, 100, 4.0};
        counted.finish(1, 1);
        passed &= require(!counted.can_start(1, 1), "Work count admission failed");
    }
    {
        GpuUploadQueue queue;
        queue.init_for_testing(16 * mib);
        std::vector<std::shared_ptr<sentwin::rhi::vulkan::GpuUploadTicket>> tickets;
        for (size_t index = 0; index < 1000; ++index)
            tickets.push_back(queue.enqueue(test_buffer(), bytes(16), "many-small-copies"));
        passed &= require(queue.retained_payload_bytes() == 16000, "Queued memory was not counted");
        queue.process_frame();
        passed &= require(queue.statistics().frame_copy_count <= 256 && !queue.idle(), "Copy count budget was ignored");
        while (!queue.idle()) queue.process_frame();
        passed &= require(queue.retained_payload_bytes() == 0 && tickets.back()->complete,
            "Bounded small copies failed to finish or release owners");
    }
    passed &= require(
        GpuUploadQueue::valid_frame_budget(16 * mib) &&
            GpuUploadQueue::valid_frame_budget(32 * mib) &&
            GpuUploadQueue::valid_frame_budget(64 * mib) &&
            !GpuUploadQueue::valid_frame_budget(8 * mib),
        "Texture upload queue does not expose the 16/32/64 MiB budgets");

    // Closing before any upload is queued is a successful, empty drain.
    {
        GpuUploadQueue queue;
        queue.init_for_testing(16 * mib);
        queue.begin_shutdown();
        const auto result = queue.drain();
        passed &= require(
            result.success && result.cancelled_requests == 0 &&
                queue.idle() && !queue.accepting_uploads(),
            "Empty upload queue did not shut down cleanly");
    }

    // Work which has not reached Queue Submit is cancelled and settled.
    {
        GpuUploadQueue queue;
        queue.init_for_testing(16 * mib);
        const auto ticket = queue.enqueue(
            test_buffer(), bytes(1024), "pending");
        const auto result = queue.drain();
        passed &= require(
            result.success && result.cancelled_requests == 1 &&
                ticket->complete && ticket->failed && ticket->cancelled && queue.idle(),
            "Unsubmitted upload was not cancelled during shutdown");
        const auto rejected = queue.enqueue(
            test_buffer(), bytes(1024), "late");
        passed &= require(
            rejected->complete && rejected->failed,
            "Upload queue accepted work after shutdown began");
    }

    // Completed tickets retain success when the Renderer closes later.
    {
        GpuUploadQueue queue;
        queue.init_for_testing(16 * mib);
        const auto ticket = queue.enqueue(
            test_buffer(), bytes(1024), "completed");
        queue.process_frame();
        const auto result = queue.drain();
        passed &= require(
            result.success && ticket->complete && !ticket->failed &&
                queue.idle(),
            "Completed upload was incorrectly failed during shutdown");
    }

    // A typed immutable payload is aliased without creating vector<byte>.
    {
        GpuUploadQueue queue;
        queue.init_for_testing(16 * mib);
        auto values =
            std::make_shared<std::vector<uint32_t>>(4096, 7u);
        std::weak_ptr<std::vector<uint32_t>> lifetime = values;
        const auto ticket = queue.enqueue(
            test_buffer(),
            GpuUploadPayload::from_vector(values),
            "shared-readonly-payload");
        values.reset();
        passed &= require(
            !lifetime.expired(),
            "Upload queue did not retain shared Payload ownership");
        queue.process_frame();
        const auto statistics = queue.statistics();
        passed &= require(
            ticket->complete && !ticket->failed &&
                lifetime.expired() &&
                statistics.data_copy_bytes == 4096 * sizeof(uint32_t) &&
                statistics.data_copy_count == 1 &&
                statistics.staging_copy_bytes ==
                    statistics.data_copy_bytes,
            "Shared Payload upload copy accounting is incorrect");
    }

    // A partially scheduled multi-batch request is cancelled without leaving
    // an incomplete Ticket. Already completed batches remain successful.
    {
        GpuUploadQueue queue;
        queue.init_for_testing(16 * mib);
        const auto completed = queue.enqueue(
            test_buffer(), bytes(8 * mib), "first-batch");
        const auto partial = queue.enqueue(
            test_buffer(), bytes(24 * mib), "multi-batch");
        queue.process_frame();
        const auto result = queue.drain();
        passed &= require(
            result.success && result.cancelled_requests == 1 &&
                completed->complete && !completed->failed &&
                partial->complete && partial->failed && partial->cancelled && queue.idle(),
            "Multiple upload batches did not settle cleanly");
    }

    // Multiple batches which have all completed remain successful.
    {
        GpuUploadQueue queue;
        queue.init_for_testing(16 * mib);
        const auto first = queue.enqueue(
            test_buffer(), bytes(20 * mib), "batch-a");
        const auto second = queue.enqueue(
            test_buffer(), bytes(20 * mib), "batch-b");
        while (!queue.idle()) queue.process_frame();
        const auto submissions = queue.statistics().submission_count;
        const auto result = queue.drain();
        passed &= require(
            result.success && submissions >= 3 &&
                first->complete && !first->failed &&
                second->complete && !second->failed,
            "Completed multi-batch uploads changed state during shutdown");
    }

    // Image payloads use the same per-frame budget and Timeline Ticket path.
    {
        GpuUploadQueue queue;
        queue.init_for_testing(16 * mib);
        auto payload = bytes(40 * mib);
        std::vector<GpuImageUploadRegion> regions{{
            0,
            40 * mib,
            0,
            0,
            {0, 0, 0},
            {1024, 10 * 1024, 1}}};
        const auto ticket = queue.enqueue_image(
            test_image(), 1, 1, payload,
            std::move(regions), "large-texture");
        while (!queue.idle()) queue.process_frame();
        passed &= require(
            ticket->complete && !ticket->failed &&
                ticket->timeline_value > 0 &&
                queue.statistics().submission_count == 3 &&
                queue.statistics().image_upload_count == 1 &&
                queue.statistics().image_upload_bytes == 40 * mib &&
                queue.statistics().peak_frame_upload_bytes <= 16 * mib,
            "Texture Image upload did not obey the 16 MiB frame budget");
    }

    // Deletion/Reimport/Scene switch can cancel an unsubmitted Image safely.
    {
        GpuUploadQueue queue;
        queue.init_for_testing(32 * mib);
        auto payload = bytes(4 * mib);
        const auto ticket = queue.enqueue_image(
            test_image(), 1, 1, payload,
            {{0, 4 * mib, 0, 0, {0, 0, 0}, {1024, 1024, 1}}},
            "cancelled-texture");
        passed &= require(
            queue.cancel(ticket, "Texture Asset invalidated") &&
                ticket->complete && ticket->failed && queue.idle(),
            "Unsubmitted Texture Image upload was not cancelled safely");
    }

    // A Texture spanning frames can be cancelled after partial scheduling.
    {
        GpuUploadQueue queue;
        queue.init_for_testing(16 * mib);
        const auto ticket = queue.enqueue_image(
            test_image(), 1, 1, bytes(32 * mib),
            {{0, 32 * mib, 0, 0, {0, 0, 0}, {1024, 8192, 1}}},
            "partially-submitted-texture");
        queue.process_frame();
        passed &= require(
            !ticket->complete &&
                queue.cancel(ticket, "Scene changed") &&
                ticket->complete && ticket->failed && queue.idle(),
            "Partially scheduled Texture upload was not cancelled");
    }

    // Queue rejection settles the Texture Ticket without leaking work.
    {
        GpuUploadQueue queue;
        queue.init_for_testing(16 * mib, 0);
        const auto ticket = queue.enqueue_image(
            test_image(), 1, 1, bytes(4 * mib),
            {{0, 4 * mib, 0, 0, {0, 0, 0}, {1024, 1024, 1}}},
            "failed-texture");
        passed &= require(
            ticket->complete && ticket->failed && queue.idle(),
            "Texture enqueue failure did not settle its Ticket");
    }

    return passed ? 0 : 1;
}

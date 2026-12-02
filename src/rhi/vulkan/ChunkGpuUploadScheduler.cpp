#include "ChunkGpuUploadScheduler.h"

#include "../../VulkanMesh.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>

namespace sentwin::rhi::vulkan {
namespace {

struct MeshletGpuRecord {
    uint32_t vertex_offset = 0;
    uint32_t vertex_count = 0;
    uint32_t primitive_offset = 0;
    uint32_t primitive_count = 0;
    glm::vec4 center_radius{0.0f};
    glm::vec4 cone_axis_cutoff{0.0f};
};

template<typename T>
GpuUploadPayload payload_of(std::vector<T>&& values) {
    return GpuUploadPayload::from_vector(
        std::make_shared<std::vector<T>>(std::move(values)));
}

GpuUploadPayload vertex_bytes(
    const MeshVertexStreams& streams) {
    std::vector<Vertex> vertices(streams.positions.size());
    for (size_t index = 0; index < vertices.size(); ++index) {
        const glm::vec3 normal = streams.normals.empty()
            ? glm::vec3(0.0f, 1.0f, 0.0f)
            : streams.normals[index];
        const glm::vec3 color = streams.colors0.empty()
            ? glm::vec3(1.0f)
            : glm::vec3(streams.colors0[index]);
        const glm::vec2 uv0 = streams.texcoord0.empty()
            ? glm::vec2(0.0f)
            : streams.texcoord0[index];
        const glm::vec2 uv1 = streams.texcoord1.empty()
            ? uv0
            : streams.texcoord1[index];
        Vertex& output = vertices[index];
        std::memcpy(output.position, &streams.positions[index], 12);
        std::memcpy(output.color, &color, 12);
        std::memcpy(output.normal, &normal, 12);
        std::memcpy(output.texcoord0, &uv0, 8);
        std::memcpy(output.texcoord1, &uv1, 8);
    }
    return payload_of(std::move(vertices));
}

} // namespace

struct ChunkGpuUploadScheduler::Entry {
    ChunkResidencyKey key;
    sentwin::assets::MeshChunkLoadResult result;
    std::shared_ptr<GpuUploadTicket> aggregate =
        std::make_shared<GpuUploadTicket>();
    std::vector<VulkanBufferPageAllocation> allocations;
    std::vector<std::shared_ptr<GpuUploadTicket>> child_tickets;
    ChunkGpuRanges ranges;
    uint64_t bytes = 0;
    bool pending_completed = false;
};

ChunkGpuUploadScheduler::ChunkGpuUploadScheduler(
    GpuUploadQueue& upload_queue,
    VulkanBufferPagePool& page_pool,
    ChunkResidencyManager& residency,
    VkDeviceSize frame_budget)
    : upload_queue_(upload_queue),
      page_pool_(page_pool),
      residency_(residency),
      frame_budget_(frame_budget) {}

ChunkGpuUploadScheduler::~ChunkGpuUploadScheduler() {
    shutdown();
}

std::shared_ptr<GpuUploadTicket>
ChunkGpuUploadScheduler::enqueue(
    ChunkResidencyKey key,
    sentwin::assets::MeshChunkLoadResult result,
    std::string* error) {
    if (shutdown_ || !key.valid() ||
        !result.payload_checksum_verified ||
        result.mesh_key.uuid != key.mesh_uuid ||
        result.chunk_index != key.chunk_index) {
        if (error) *error = "Ready Mesh Chunk upload result is invalid";
        return nullptr;
    }
    auto entry = std::make_unique<Entry>();
    entry->key = std::move(key);
    entry->result = std::move(result);
    auto ticket = entry->aggregate;
    ready_.push_back(std::move(entry));
    return ticket;
}

bool ChunkGpuUploadScheduler::prepare(
    Entry& entry,
    std::string* error) {
    const auto vertices = vertex_bytes(entry.result.payload.vertices);
    std::vector<uint32_t> indices = entry.result.payload.indices;
    indices.insert(
        indices.end(),
        entry.result.payload.lod_indices.begin(),
        entry.result.payload.lod_indices.end());
    const auto index_data = payload_of(std::move(indices));
    std::vector<MeshletGpuRecord> meshlets;
    std::vector<uint32_t> remaps;
    std::vector<uint8_t> primitives;
    for (const auto& lod : entry.result.payload.chunk.lods) {
        const uint32_t vertex_base =
            static_cast<uint32_t>(remaps.size());
        const uint32_t primitive_base =
            static_cast<uint32_t>(primitives.size());
        remaps.insert(
            remaps.end(),
            lod.meshlet_vertices.begin(),
            lod.meshlet_vertices.end());
        primitives.insert(
            primitives.end(),
            lod.meshlet_primitives.begin(),
            lod.meshlet_primitives.end());
        for (const auto& meshlet : lod.meshlets) {
            meshlets.push_back({
                vertex_base + meshlet.vertex_offset,
                meshlet.vertex_count,
                primitive_base + meshlet.primitive_offset,
                meshlet.primitive_count,
                glm::vec4(meshlet.center, meshlet.radius),
                glm::vec4(
                    meshlet.cone_axis, meshlet.cone_cutoff),
            });
        }
    }
    const auto meshlet_data = payload_of(std::move(meshlets));
    const auto remap_data = payload_of(std::move(remaps));
    const auto primitive_data = payload_of(std::move(primitives));
    struct Payload {
        VulkanBufferPageType type;
        GpuUploadPayload bytes;
        VkDeviceSize alignment;
        GpuBufferRange* range;
    };
    const std::array payloads{
        Payload{VulkanBufferPageType::Vertex, vertices, 16,
            &entry.ranges.vertex},
        Payload{VulkanBufferPageType::Index, index_data, 4,
            &entry.ranges.index},
        Payload{VulkanBufferPageType::Meshlet, meshlet_data, 16,
            &entry.ranges.meshlet},
        Payload{VulkanBufferPageType::Meshlet, remap_data, 4,
            &entry.ranges.meshlet_vertex_remap},
        Payload{VulkanBufferPageType::Meshlet, primitive_data, 4,
            &entry.ranges.meshlet_primitive},
    };
    struct ScheduledPayload {
        Payload payload;
        VulkanBufferPageAllocation allocation;
    };
    std::vector<ScheduledPayload> scheduled;
    for (const Payload& payload : payloads) {
        if (!payload.bytes.valid()) continue;
        auto allocation = page_pool_.allocate(
            payload.type, payload.bytes.size,
            payload.alignment, error);
        if (!allocation) {
            rollback(entry);
            return false;
        }
        *payload.range = allocation->range;
        entry.bytes += payload.bytes.size;
        entry.allocations.push_back(*allocation);
        scheduled.push_back({payload, *allocation});
        ++statistics_.page_allocation_count;
    }
    for (const ScheduledPayload& item : scheduled) {
        if (!page_pool_.add_pending_upload(
                item.allocation.range.page_id)) {
            if (error) *error =
                "Cannot account pending Chunk page upload";
            rollback(entry);
            return false;
        }
    }
    for (const ScheduledPayload& item : scheduled) {
        auto ticket = upload_queue_.enqueue(
            item.allocation.range.buffer,
            item.payload.bytes,
            "Chunk " + entry.key.mesh_uuid + ":" +
                std::to_string(entry.key.chunk_index),
            {},
            item.allocation.range.offset);
        entry.child_tickets.push_back(std::move(ticket));
    }
    if (entry.child_tickets.empty()) {
        if (error) *error = "Mesh Chunk has no GPU upload payload";
        rollback(entry);
        return false;
    }
    if (!residency_.begin_upload(
            entry.key, entry.aggregate,
            entry.ranges.vertex, error)) {
        rollback(entry);
        return false;
    }
    return true;
}

void ChunkGpuUploadScheduler::rollback(Entry& entry) {
    for (const auto& allocation : entry.allocations) {
        page_pool_.complete_pending_upload(
            allocation.range.page_id);
        page_pool_.release(allocation.handle);
    }
    entry.allocations.clear();
    entry.aggregate->failed = true;
    entry.aggregate->complete = true;
}

void ChunkGpuUploadScheduler::poll_completed() {
    const auto wait_started = std::chrono::steady_clock::now();
    for (auto iterator = active_.begin();
         iterator != active_.end();) {
        Entry& entry = **iterator;
        bool complete = true;
        bool failed = false;
        uint64_t timeline = 0;
        for (const auto& ticket : entry.child_tickets) {
            complete = complete && ticket->complete;
            failed = failed || ticket->failed;
            timeline = std::max(
                timeline, ticket->timeline_value);
        }
        if (!complete) {
            ++iterator;
            continue;
        }
        entry.aggregate->complete = true;
        entry.aggregate->failed = failed;
        entry.aggregate->timeline_value = timeline;
        for (const auto& allocation : entry.allocations)
            page_pool_.complete_pending_upload(
                allocation.range.page_id);
        entry.pending_completed = true;
        statistics_.timeline_value =
            std::max(statistics_.timeline_value, timeline);
        if (failed) {
            ++statistics_.failed_upload_count;
            residency_.complete_upload(entry.key, 0);
            for (const auto& allocation : entry.allocations)
                page_pool_.release(allocation.handle);
        } else {
            residency_.complete_upload(
                entry.key, entry.bytes);
            resident_ranges_.push_back({
                entry.key, entry.ranges,
                std::move(entry.allocations)});
            ++statistics_.chunk_upload_count;
            statistics_.upload_bytes += entry.bytes;
        }
        iterator = active_.erase(iterator);
    }
    statistics_.wait_milliseconds +=
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() -
            wait_started).count();
}

void ChunkGpuUploadScheduler::process_frame() {
    if (shutdown_) return;
    VkDeviceSize accepted = 0;
    while (!ready_.empty()) {
        const Entry& candidate = *ready_.front();
        const uint64_t estimated =
            candidate.result.payload.ranges.vertex.size +
            candidate.result.payload.ranges.index.size +
            candidate.result.payload.ranges.lod.size +
            candidate.result.payload.ranges.meshlet.size +
            candidate.result.payload.ranges.meshlet_vertex_remap.size +
            candidate.result.payload.ranges.meshlet_primitive.size;
        if (accepted > 0 &&
            estimated > frame_budget_ - accepted)
            break;
        auto entry = std::move(ready_.front());
        ready_.pop_front();
        std::string error;
        if (!prepare(*entry, &error)) {
            ++statistics_.failed_upload_count;
            residency_.fail(entry->key, error);
            continue;
        }
        accepted += estimated;
        active_.push_back(std::move(entry));
        if (accepted >= frame_budget_) break;
    }
    upload_queue_.process_frame();
    poll_completed();
    const auto queue = upload_queue_.statistics();
    statistics_.queue_submit_count = queue.submission_count;
    statistics_.timeline_value = std::max(
        statistics_.timeline_value, queue.timeline_value);
    statistics_.wait_milliseconds =
        std::max(
            statistics_.wait_milliseconds,
            queue.fence_or_timeline_wait_milliseconds);
}

void ChunkGpuUploadScheduler::shutdown() {
    if (shutdown_) return;
    shutdown_ = true;
    for (auto& entry : ready_) {
        entry->aggregate->failed = true;
        entry->aggregate->complete = true;
        entry->aggregate->error =
            "Chunk upload scheduler shut down";
        residency_.cancel_load(entry->key);
    }
    ready_.clear();
    // The queue is shared by model and Chunk uploads. Drain submitted work,
    // but leave Vulkan queue resources owned by the Renderer.
    upload_queue_.begin_shutdown();
    upload_queue_.drain();
    poll_completed();
    for (auto& entry : active_) {
        if (!entry->pending_completed) rollback(*entry);
        residency_.fail(
            entry->key, "Chunk upload scheduler shut down");
    }
    active_.clear();
    for (auto& resident : resident_ranges_) {
        for (const auto& allocation : resident.allocations)
            page_pool_.release(allocation.handle);
    }
    resident_ranges_.clear();
}

ChunkGpuUploadStatistics
ChunkGpuUploadScheduler::statistics() const {
    return statistics_;
}

std::optional<ChunkGpuRanges>
ChunkGpuUploadScheduler::ranges(
    const ChunkResidencyKey& key) const {
    const auto found = std::find_if(
        resident_ranges_.begin(),
        resident_ranges_.end(),
        [&](const auto& value) { return value.key == key; });
    if (found == resident_ranges_.end()) return std::nullopt;
    return found->ranges;
}

} // namespace sentwin::rhi::vulkan

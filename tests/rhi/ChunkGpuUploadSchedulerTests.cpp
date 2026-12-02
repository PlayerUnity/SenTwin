#include "../../src/rhi/vulkan/ChunkGpuUploadScheduler.h"
#include "../../src/assets/artifact/ArtifactHeader.h"
#include "../../src/VulkanMesh.h"

#include <iostream>

using namespace sentwin::assets;
using namespace sentwin::rhi::vulkan;

namespace {

bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

MeshChunkLoadResult result(
    const std::string& uuid,
    uint32_t chunk,
    size_t vertex_count) {
    MeshChunkLoadResult value;
    value.mesh_key = {
        uuid, kMeshArtifactFormatVersion, "hash"};
    value.chunk_index = chunk;
    value.registry_generation = 1;
    value.payload_checksum_verified = true;
    value.payload.vertices.positions.resize(
        vertex_count, glm::vec3(1.0f));
    value.payload.indices = {0, 0, 0};
    value.payload.chunk.index_count = 3;
    value.payload.chunk.unique_vertex_count =
        static_cast<uint32_t>(vertex_count);
    value.payload.ranges.vertex.size =
        vertex_count * sizeof(Vertex);
    value.payload.ranges.index.size =
        value.payload.indices.size() * sizeof(uint32_t);
    return value;
}

bool ready(
    ChunkResidencyManager& manager,
    const ChunkResidencyKey& key,
    uint64_t bytes = 4096) {
    std::string error;
    return manager.register_chunk(
               key,
               {"test.mesh",
                static_cast<uint64_t>(key.chunk_index) * 4096,
                4096, 16, 1},
               &error) &&
        manager.request_load(key, 1.0f, 1, &error) &&
        manager.begin_read(key, &error) &&
        manager.complete_read(key, bytes, &error);
}

VulkanBufferPagePoolConfig config() {
    auto value = VulkanBufferPagePool::default_config();
    for (auto& type : value) {
        type.page_size = 32ull * 1024ull * 1024ull;
        type.maximum_budget = 128ull * 1024ull * 1024ull;
    }
    return value;
}

} // namespace

int main() {
    bool passed = true;
    std::string error;

    {
        GpuUploadQueue queue;
        queue.init_for_testing(16ull * 1024ull * 1024ull);
        VulkanBufferPagePool pool;
        pool.init_for_testing(config());
        ChunkResidencyManager residency;
        ChunkGpuUploadScheduler scheduler(
            queue, pool, residency,
            16ull * 1024ull * 1024ull);
        const ChunkResidencyKey first{"batch", 0};
        const ChunkResidencyKey second{"batch", 1};
        passed &= require(
            ready(residency, first) &&
            ready(residency, second),
            "Could not prepare batched Chunks");
        auto first_ticket = scheduler.enqueue(
            first, result("batch", 0, 3), &error);
        auto second_ticket = scheduler.enqueue(
            second, result("batch", 1, 3), &error);
        scheduler.process_frame();
        const auto stats = scheduler.statistics();
        passed &= require(
            first_ticket && second_ticket &&
            first_ticket->complete && second_ticket->complete &&
            residency.find(first)->state ==
                ChunkResidencyState::Resident &&
            residency.find(second)->state ==
                ChunkResidencyState::Resident &&
            stats.chunk_upload_count == 2 &&
            stats.queue_submit_count == 1 &&
            stats.page_allocation_count == 4 &&
            stats.upload_bytes > 0 &&
            stats.timeline_value == 1,
            "Multiple Chunks were not uploaded in one batch");
        scheduler.shutdown();
    }

    {
        GpuUploadQueue queue;
        queue.init_for_testing(16ull * 1024ull * 1024ull);
        VulkanBufferPagePool pool;
        pool.init_for_testing(config());
        ChunkResidencyManager residency;
        ChunkGpuUploadScheduler scheduler(
            queue, pool, residency,
            16ull * 1024ull * 1024ull);
        const ChunkResidencyKey first{"budget", 0};
        const ChunkResidencyKey second{"budget", 1};
        ready(residency, first);
        ready(residency, second);
        constexpr size_t vertices_per_chunk = 240000;
        scheduler.enqueue(
            first, result(
                "budget", 0, vertices_per_chunk), &error);
        scheduler.enqueue(
            second, result(
                "budget", 1, vertices_per_chunk), &error);
        scheduler.process_frame();
        passed &= require(
            scheduler.statistics().chunk_upload_count == 1 &&
            scheduler.queued_count() == 1 &&
            queue.statistics().frame_upload_bytes <=
                16ull * 1024ull * 1024ull,
            "Chunk upload frame budget was exceeded");
        scheduler.process_frame();
        passed &= require(
            scheduler.statistics().chunk_upload_count == 2 &&
            scheduler.queued_count() == 0,
            "Deferred budget Chunk was not uploaded");
    }

    {
        GpuUploadQueue queue;
        queue.init_for_testing(
            16ull * 1024ull * 1024ull, 1);
        VulkanBufferPagePool pool;
        pool.init_for_testing(config());
        ChunkResidencyManager residency;
        ChunkGpuUploadScheduler scheduler(
            queue, pool, residency);
        const ChunkResidencyKey key{"failure", 0};
        ready(residency, key);
        const auto before = pool.statistics().used_bytes;
        auto ticket = scheduler.enqueue(
            key, result("failure", 0, 3), &error);
        scheduler.process_frame();
        passed &= require(
            ticket && ticket->complete && ticket->failed &&
            residency.find(key)->state ==
                ChunkResidencyState::Failed &&
            scheduler.statistics().failed_upload_count == 1 &&
            pool.statistics().used_bytes == before,
            "Partial Chunk upload failure leaked Page ranges");
    }

    {
        GpuUploadQueue queue;
        queue.init_for_testing(16ull * 1024ull * 1024ull);
        VulkanBufferPagePool pool;
        pool.init_for_testing(config());
        ChunkResidencyManager residency;
        const ChunkResidencyKey key{"shutdown", 0};
        ready(residency, key);
        std::shared_ptr<GpuUploadTicket> ticket;
        {
            ChunkGpuUploadScheduler scheduler(
                queue, pool, residency);
            ticket = scheduler.enqueue(
                key, result("shutdown", 0, 3), &error);
        }
        passed &= require(
            ticket && ticket->complete && ticket->failed &&
            residency.find(key)->state ==
                ChunkResidencyState::Unloaded &&
            pool.statistics().used_bytes == 0,
            "Queued Chunk upload did not shut down cleanly");
    }

    return passed ? 0 : 1;
}

#include "../../src/rhi/vulkan/GpuMesh.h"
#include "../../src/core/Log.h"
#include "../../src/core/FrameDiagnostics.h"

#include <iostream>

using namespace sentwin::assets;
using namespace sentwin::rhi::vulkan;

namespace {

bool require(bool value, const std::string& message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

MeshAsset triangle_mesh(bool include_meshlets = true) {
    MeshAsset mesh;
    mesh.handle.uuid = "mesh:test";
    mesh.name = "Triangle";
    mesh.geometry.vertices.positions = {
        {0.0f, 0.0f, 0.0f},
        {1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
    };
    mesh.geometry.indices = {0, 1, 2};
    mesh.lod_indices = {0, 1, 2};
    mesh.bounds = Aabb({0.0f, 0.0f, 0.0f},
                       {1.0f, 1.0f, 0.0f});
    mesh.submeshes.push_back({
        0, 3, 0, {}, mesh.bounds,
    });
    MeshChunk chunk;
    chunk.first_index = 0;
    chunk.index_count = 3;
    chunk.submesh_index = 0;
    chunk.unique_vertex_count = 3;
    chunk.bounds = mesh.bounds;
    MeshChunk::Lod lod;
    lod.level = 0;
    lod.first_index = 0;
    lod.index_count = 3;
    if (include_meshlets) {
        lod.meshlet_vertices = {0, 1, 2};
        lod.meshlet_primitives = {0, 1, 2};
        MeshChunk::Meshlet meshlet;
        meshlet.vertex_count = 3;
        meshlet.primitive_count = 1;
        meshlet.radius = 1.0f;
        lod.meshlets.push_back(meshlet);
    }
    chunk.lods.push_back(std::move(lod));
    mesh.chunks.push_back(std::move(chunk));
    return mesh;
}

VulkanBufferPagePoolConfig pool_config() {
    auto config = VulkanBufferPagePool::default_config();
    for (auto& type : config) {
        type.page_size = 1024 * 1024;
        type.maximum_budget = 16 * 1024 * 1024;
    }
    return config;
}

} // namespace

int main() {
    Log::init(std::filesystem::temp_directory_path() /
        "SenTwinGpuMeshResidencyTestLogs");
    bool passed = true;
    std::string error;
    GpuUploadQueue queue;
    queue.init_for_testing(16ull * 1024ull * 1024ull);
    VulkanBufferPagePool pool;
    pool.init_for_testing(pool_config());
    {
        auto outline_cpu = triangle_mesh(false);
        outline_cpu.geometry.indices.clear();
        outline_cpu.lod_indices.clear();
        const auto prototype = outline_cpu.chunks.front();
        outline_cpu.chunks.clear();
        for (uint32_t index = 0; index < 33; ++index) {
            auto chunk = prototype;
            chunk.first_index = index * 3;
            chunk.lods[0].first_index = index * 3;
            const auto base_lod = chunk.lods[0];
            for (uint32_t level = 1; level <= 2; ++level) {
                auto lod = base_lod;
                lod.level = level;
                chunk.lods.push_back(std::move(lod));
            }
            outline_cpu.chunks.push_back(std::move(chunk));
            outline_cpu.geometry.indices.insert(outline_cpu.geometry.indices.end(), {0,1,2});
            outline_cpu.lod_indices.insert(outline_cpu.lod_indices.end(), {0,1,2});
        }
        outline_cpu.submeshes[0].index_count = 99;
        GpuMesh outline;
        passed &= require(outline.enqueue_upload(VK_NULL_HANDLE, VK_NULL_HANDLE, queue, pool, outline_cpu, &error),
            "Outline regression fixture failed: " + error);
        passed &= require(outline.staged_outline() && outline.chunks().size() == 33,
            "Large outline fixture did not use existing staged path");
        for (const auto& chunk : outline.chunks())
            passed &= require(chunk.index_count == 3 && chunk.unique_vertex_count == 3 &&
                chunk.lods.size() == 1 && chunk.lods[0].index_count == 3 && chunk.lods[0].level == 2,
                "Moved outline payload erased its Draw/LOD counts");
        while (!queue.idle()) queue.process_frame();
        passed &= require(outline.chunk_resident(32), "Complete outline did not become resident");
        outline.destroy();
    }
    GpuMesh mesh;
    const MeshAsset cpu_mesh = triangle_mesh();
    passed &= require(
        mesh.enqueue_upload(
            VK_NULL_HANDLE,
            VK_NULL_HANDLE,
            queue,
            pool,
            cpu_mesh,
            &error),
        "Initial paged GpuMesh upload failed: " + error);
    const auto allocations_before = pool.statistics().allocation_count;
    namespace fd = sentwin::core::diagnostics;
    fd::state.active = true;
    fd::state.counters.fill(0);
    {
        fd::ResidencyDetails details;
        passed &= require(!mesh.chunk_resident(0), "Pending upload was treated as Resident");
    }
    passed &= require(fd::state.counters[static_cast<size_t>(fd::Counter::ResidencyPendingVisit)] == 1 &&
        fd::state.counters[static_cast<size_t>(fd::Counter::ResidencyRangeChecks)] == 0,
        "Pending upload did not use its own state path");
    fd::state.active = false;
    const size_t pending_before = queue.pending_upload_count();
    for (uint32_t frame = 0; frame < 100; ++frame) {
        error.clear();
        passed &= require(
            mesh.set_chunk_resident(
                0,
                true,
                VK_NULL_HANDLE,
                VK_NULL_HANDLE,
                queue,
                &error),
            "Uploading Chunk re-request failed: " + error);
    }
    passed &= require(
        pool.statistics().allocation_count == allocations_before &&
        queue.pending_upload_count() == pending_before,
        "Uploading Chunk was allocated or queued more than once");
    queue.process_frame();
    passed &= require(
        mesh.chunk_resident(0),
        "Completed Chunk upload did not become Resident");
    const auto resident_lods = mesh.chunk_lod_state(0);
    fd::state.active = true;
    fd::state.counters.fill(0);
    {
        fd::ResidencyDetails details;
        for (size_t i = 0; i < 100; ++i)
            passed &= require(mesh.chunk_resident(0), "Stable Resident validation failed");
    }
    const auto counter = [](fd::Counter c) { return fd::state.counters[static_cast<size_t>(c)]; };
    passed &= require(counter(fd::Counter::ResidencyRangeChecks) == 500 &&
        counter(fd::Counter::ResidencyLockCount) == 200 &&
        counter(fd::Counter::ResidencyPageProbes) == 300 &&
        counter(fd::Counter::ResidencyResidentVisit) == 100 &&
        counter(fd::Counter::ResidencyPendingVisit) == 0 &&
        counter(fd::Counter::ResidencyStateChanges) == 0,
        "Stable Chunk batch counts changed checks, or repeated locks/page lookups");
    fd::state.active = false;
    for (size_t lod = 0; lod < resident_lods.lod_count; ++lod)
        passed &= require(resident_lods.lod_resident(lod) == mesh.lod_resident(0, lod) &&
            resident_lods.lod_failed(lod) == mesh.lod_failed(0, lod),
            "Per-traversal LOD snapshot changed residency or failure semantics");
    passed &= require(!resident_lods.lod_resident(resident_lods.lod_count) &&
        resident_lods.lod_failed(resident_lods.lod_count) &&
        !mesh.chunk_lod_state(999).resident,
        "LOD snapshot accepted invalid indices");
    error.clear();
    passed &= require(
        mesh.set_chunk_resident(
            0,
            true,
            VK_NULL_HANDLE,
            VK_NULL_HANDLE,
            queue,
            &error) &&
        pool.statistics().allocation_count == allocations_before,
        "Resident Chunk was uploaded again");
    mesh.destroy();
    passed &= require(!mesh.chunk_lod_state(0).resident && mesh.chunk_lod_state(0).failed,
        "New snapshot after destroy retained stale residency");

    GpuMesh uploading_mesh;
    passed &= require(
        uploading_mesh.enqueue_upload(
            VK_NULL_HANDLE,
            VK_NULL_HANDLE,
            queue,
            pool,
            triangle_mesh(),
            &error),
        "Uploading unload test setup failed: " + error);
    const auto uploading_used_bytes = pool.statistics().used_bytes;
    GpuMeshChunkReleaseResult uploading_release;
    passed &= require(
        uploading_mesh.set_chunk_resident(
            0, false, VK_NULL_HANDLE, VK_NULL_HANDLE, queue,
            &error, &uploading_release) &&
        uploading_release.range_count == 0 &&
        uploading_release.bytes == 0 &&
        pool.statistics().used_bytes == uploading_used_bytes &&
        uploading_mesh.chunks()[0].residency ==
            GpuMeshChunk::ResidencyState::Uploading,
        "Uploading Chunk was released before its upload completed");
    queue.process_frame();
    passed &= require(
        uploading_mesh.set_chunk_resident(
            0, false, VK_NULL_HANDLE, VK_NULL_HANDLE, queue,
            &error, &uploading_release) &&
        uploading_release.range_count > 0 &&
        uploading_release.bytes > 0 &&
        uploading_mesh.chunks()[0].residency ==
            GpuMeshChunk::ResidencyState::Unloaded,
        "Completed upload was not released after the deferred unload");
    const auto used_after_first_unload = pool.statistics().used_bytes;
    GpuMeshChunkReleaseResult repeated_release;
    passed &= require(
        uploading_mesh.set_chunk_resident(
            0, false, VK_NULL_HANDLE, VK_NULL_HANDLE, queue,
            &error, &repeated_release) &&
        repeated_release.range_count == 0 &&
        repeated_release.bytes == 0 &&
        pool.statistics().used_bytes == used_after_first_unload,
        "Repeated unload released an already Unloaded Chunk");

    GpuMesh partial_range_mesh;
    // Restore the same logical Chunk (Undo-like) with a new allocation generation.
    passed &= require(uploading_mesh.set_chunk_resident(0, true, VK_NULL_HANDLE,
        VK_NULL_HANDLE, queue, &error), "Restore after deferred cancellation failed");
    passed &= require(!uploading_mesh.chunk_resident(0), "Restore became Resident before upload completion");
    queue.process_frame();
    passed &= require(uploading_mesh.chunk_resident(0), "Restored Chunk did not validate fresh ranges");
    const auto before_reimport = uploading_mesh.chunks()[0].vertex_range;
    uploading_mesh.destroy();
    passed &= require(uploading_mesh.enqueue_upload(VK_NULL_HANDLE, VK_NULL_HANDLE, queue, pool,
        triangle_mesh(), &error) && !uploading_mesh.chunk_resident(0), "Reimport setup reused old Resident state");
    queue.process_frame();
    passed &= require(uploading_mesh.chunk_resident(0) && !pool.validate_range(before_reimport),
        "Reimport retained a retired Range generation");
    passed &= require(
        partial_range_mesh.enqueue_upload(
            VK_NULL_HANDLE,
            VK_NULL_HANDLE,
            queue,
            pool,
            triangle_mesh(false),
            &error),
        "Partial Range test setup failed: " + error);
    queue.process_frame();
    passed &= require(
        partial_range_mesh.chunk_resident(0),
        "Partial Range test Chunk did not become Resident");
    GpuMeshChunkReleaseResult partial_release;
    passed &= require(
        partial_range_mesh.set_chunk_resident(
            0, false, VK_NULL_HANDLE, VK_NULL_HANDLE, queue,
            &error, &partial_release) &&
        partial_release.range_count == 2 &&
        partial_release.bytes > 0,
        "Partial Chunk release did not report only allocated Ranges");
    partial_range_mesh.destroy();
    uploading_mesh.destroy();
    GpuMesh stale_mesh;
    passed &= require(stale_mesh.enqueue_upload(VK_NULL_HANDLE, VK_NULL_HANDLE, queue, pool,
        triangle_mesh(), &error), "Stale Range snapshot setup failed");
    queue.process_frame();
    const auto stale_range = stale_mesh.chunks()[0].vertex_range;
    passed &= require(stale_mesh.chunk_lod_state(0).resident && pool.release({
        stale_range.page_id, stale_range.offset, stale_range.size, stale_range.generation}) &&
        !stale_mesh.chunk_lod_state(0).resident,
        "Fresh per-traversal snapshot reused an expired GPU Range");
    stale_mesh.destroy();
    GpuUploadQueue failed_queue;
    failed_queue.init_for_testing(16ull * 1024ull * 1024ull, 0);
    GpuMesh failed_mesh;
    passed &= require(failed_mesh.enqueue_upload(VK_NULL_HANDLE, VK_NULL_HANDLE, queue,
        pool, triangle_mesh(), &error), "Failed-state fixture upload failed");
    queue.process_frame();
    passed &= require(failed_mesh.set_chunk_resident(0, false, VK_NULL_HANDLE, VK_NULL_HANDLE,
        queue, &error) && !failed_mesh.set_chunk_resident(0, true, VK_NULL_HANDLE,
        VK_NULL_HANDLE, failed_queue, &error), "Rejected restore unexpectedly succeeded");
    fd::state.active = true;
    fd::state.counters.fill(0);
    {
        fd::ResidencyDetails details;
        for (size_t i = 0; i < 10; ++i)
            passed &= require(!failed_mesh.chunk_resident(0), "Failed upload was forged Resident");
    }
    passed &= require(counter(fd::Counter::ResidencyFailedVisit) == 10 &&
        counter(fd::Counter::ResidencyRangeChecks) == 0 &&
        counter(fd::Counter::ResidencyLockCount) == 0,
        "Failed Chunk performed Resident Range traversal");
    fd::state.active = false;
    failed_mesh.destroy(); failed_queue.shutdown();
    GpuMesh metadata_mesh;
    passed &= require(metadata_mesh.enqueue_upload(VK_NULL_HANDLE,VK_NULL_HANDLE,queue,pool,
        triangle_mesh(),&error),"CPU metadata fixture upload failed");
    auto cpu_metadata=metadata_mesh.metadata();
    passed &= require(cpu_metadata && cpu_metadata->submeshes[0].bounds.min==metadata_mesh.submeshes()[0].bounds.min &&
        cpu_metadata->submeshes[0].bounds.max==metadata_mesh.submeshes()[0].bounds.max &&
        cpu_metadata->chunks[0].bounds.min==metadata_mesh.chunks()[0].bounds.min &&
        cpu_metadata->chunks[0].bounds.max==metadata_mesh.chunks()[0].bounds.max,
        "Picking metadata differs from GPU source Bounds");
    queue.process_frame();metadata_mesh.destroy();
    passed &= require(cpu_metadata && cpu_metadata->handle.uuid=="mesh:test" &&
        cpu_metadata->index_count==3 && cpu_metadata->submeshes.size()==1 && cpu_metadata->chunks.size()==1 &&
        !metadata_mesh.metadata(),"CPU metadata lifetime depended on GPU allocation");
    queue.shutdown();
    passed &= require(
        pool.shutdown(),
        "GpuMesh test left page allocations behind");
    Log::shutdown();
    return passed ? 0 : 1;
}

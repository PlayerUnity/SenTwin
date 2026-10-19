#include "../../src/rhi/vulkan/GpuMesh.h"
#include "../../src/core/Log.h"

#include <iostream>

using namespace nexus::assets;
using namespace nexus::rhi::vulkan;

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
        "NexusGpuMeshResidencyTestLogs");
    bool passed = true;
    std::string error;
    GpuUploadQueue queue;
    queue.init_for_testing(16ull * 1024ull * 1024ull);
    VulkanBufferPagePool pool;
    pool.init_for_testing(pool_config());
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
    queue.shutdown();
    passed &= require(
        pool.shutdown(),
        "GpuMesh test left page allocations behind");
    Log::shutdown();
    return passed ? 0 : 1;
}

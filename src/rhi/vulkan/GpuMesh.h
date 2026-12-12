#pragma once

#include "GpuBuffer.h"
#include "GpuUploadQueue.h"
#include "GpuMeshUploadActivity.h"
#include "VulkanBufferPagePool.h"
#include "../../VulkanMesh.h"
#include "../../assets/model/ModelMeshAsset.h"
#include "../../assets/model/MeshRenderMetadata.h"

#include <memory>
#include <string>
#include <vector>

namespace sentwin::rhi::vulkan {

struct SkinnedVertex {
    Vertex vertex;
    uint32_t joints[4];
    float weights[4];
};

struct GpuSubMesh {
    uint32_t first_index = 0;
    uint32_t index_count = 0;
    int32_t base_vertex = 0;
    AssetHandle material_ref;
    Aabb bounds;
};

struct GpuMeshChunk {
    enum class ResidencyState : uint8_t {
        Unloaded,
        Uploading,
        Resident,
        Failed,
    };
    struct Meshlet {
        uint32_t first_index = 0;
        uint32_t index_count = 0;
        glm::vec3 center{0.0f};
        float radius = 0.0f;
        glm::vec3 cone_apex{0.0f};
        glm::vec3 cone_axis{0.0f, 0.0f, 1.0f};
        float cone_cutoff = 1.0f;
    };
    uint32_t first_index = 0;
    uint32_t index_count = 0;
    uint32_t submesh_index = 0;
    uint32_t unique_vertex_count = 0;
    AssetHandle material_ref;
    Aabb bounds;
    GpuBufferRange vertex_range;
    GpuBufferRange index_range;
    GpuBufferRange meshlet_range;
    GpuBufferRange meshlet_vertex_remap_range;
    GpuBufferRange meshlet_primitive_range;
    ResidencyState residency = ResidencyState::Unloaded;
    struct Lod {
        uint32_t level = 0;
        uint32_t first_index = 0;
        uint32_t index_count = 0;
        float geometric_error = 0.0f;
        std::vector<Meshlet> meshlets;
    };
    std::vector<Lod> lods;
};

struct GpuMeshChunkReleaseResult {
    uint32_t range_count = 0;
    uint64_t bytes = 0;

    bool released_anything() const { return range_count != 0; }
};

// Short-lived value snapshot. Consume before any upload/release mutation;
// it is not a cross-frame validity cache and owns no GPU resources.
struct GpuMeshChunkLodState {
    size_t lod_count = 0;
    bool resident = false;
    bool failed = true;
    bool lod_resident(size_t lod) const { return lod < lod_count && resident; }
    bool lod_failed(size_t lod) const { return lod >= lod_count || failed; }
};

struct GpuMeshDiagnosticSnapshot {
    uint64_t unloaded_chunks=0, uploading_chunks=0, resident_chunks=0, failed_chunks=0;
    uint64_t incomplete_tickets=0, failed_tickets=0, cancelled_tickets=0, recorded_allocation_bytes=0;
};

class GpuMesh : public std::enable_shared_from_this<GpuMesh> {
public:
    GpuMesh();
    ~GpuMesh();

    GpuMesh(const GpuMesh&) = delete;
    GpuMesh& operator=(const GpuMesh&) = delete;

    bool upload(
        VkPhysicalDevice physical_device,
        VkDevice device,
        VkCommandPool command_pool,
        VkQueue transfer_queue,
        const sentwin::assets::MeshAsset& cpu_mesh,
        std::string* error = nullptr);
    bool enqueue_upload(
        VkPhysicalDevice physical_device,
        VkDevice device,
        GpuUploadQueue& upload_queue,
        VulkanBufferPagePool& page_pool,
        const sentwin::assets::MeshAsset& cpu_mesh,
        std::string* error = nullptr);
    void destroy();

    void bind(VkCommandBuffer command_buffer) const;
    void bind_chunk(VkCommandBuffer command_buffer, size_t chunk_index) const;
    void draw(VkCommandBuffer command_buffer) const;
    void draw_submesh(VkCommandBuffer command_buffer, size_t submesh_index) const;
    void draw_chunk(
        VkCommandBuffer command_buffer,
        size_t chunk_index,
        size_t lod_level = 0) const;
    void draw_chunk_instanced(
        VkCommandBuffer command_buffer,
        size_t chunk_index,
        size_t lod_level,
        uint32_t instance_count,
        uint32_t first_instance) const;

    const AssetHandle& source_handle() const { return source_handle_; }
    const std::shared_ptr<const sentwin::assets::MeshRenderMetadata>& metadata() const { return metadata_; }
    uint64_t resource_identity() const { return resource_identity_; }
    // Descriptor topology/LOD metadata is immutable between upload/destroy.
    // This notification does not advance for residency or upload completion.
    static uint64_t topology_epoch();
    const std::string& name() const { return name_; }
    uint32_t vertex_count() const { return vertex_count_; }
    bool skinned() const { return skinned_; }
    uint32_t index_count() const { return index_count_; }
    VkBuffer vertex_buffer() const { return vertex_buffer_.handle(); }
    VkBuffer index_buffer() const { return index_buffer_.handle(); }
    bool indexed_binding_ready() const {
        return vertex_buffer_.valid() && index_buffer_.valid() &&
            index_count_ != 0;
    }
    uint32_t texcoord_set_count() const {
        return texcoord_set_count_;
    }
    const std::vector<GpuSubMesh>& submeshes() const { return submeshes_; }
    const std::vector<GpuMeshChunk>& chunks() const { return chunks_; }
    bool valid() const;
    bool upload_complete() const;
    void observe_uploads(const std::shared_ptr<GpuMeshUploadListener>& listener,const std::shared_ptr<GpuMesh>& owner) {
        upload_activity_->subscribe(listener,owner);
    }
    // Explicit diagnostic pass only: does not poll/advance uploads, validate ranges,
    // wait for GPU or change residency. Pool.used_bytes remains the allocator authority.
    GpuMeshDiagnosticSnapshot diagnostic_snapshot() const;
    bool upload_failed() const;
    std::string upload_error() const;
    bool validate_chunk_ranges(
        size_t chunk_index,
        std::string* error = nullptr) const;
    bool set_chunk_resident(
        size_t chunk_index,
        bool resident,
        VkPhysicalDevice physical_device,
        VkDevice device,
        GpuUploadQueue& upload_queue,
        std::string* error = nullptr,
        GpuMeshChunkReleaseResult* release_result = nullptr);
    bool chunk_resident(size_t chunk_index) const;
    GpuMeshChunkLodState chunk_lod_state(size_t chunk_index) const;
    bool lod_resident(
        size_t chunk_index,
        size_t lod_level) const;
    bool lod_failed(
        size_t chunk_index,
        size_t lod_level) const;
    uint64_t chunk_gpu_bytes(size_t chunk_index) const;
    uint64_t complete_gpu_payload_bytes() const;
    uint32_t chunk_allocation_count(size_t chunk_index) const;
    bool uses_chunk_resources() const { return !chunk_resources_.empty(); }
    bool staged_outline() const { return staged_outline_; }
    bool full_detail_ready() const;
    uint32_t request_full_detail(
        uint32_t chunk_budget,
        GpuUploadQueue& upload_queue,
        std::string* error = nullptr);

private:
    bool skinned_ = false;
    struct ChunkResource;
    bool allocate_and_upload_chunk(
        size_t chunk_index,
        GpuUploadQueue& upload_queue,
        std::string* error);
    void update_chunk_upload_state(size_t chunk_index) const;
    bool begin_chunk_detail_upgrade(
        size_t chunk_index,
        GpuUploadQueue& upload_queue,
        std::string* error);
    void update_chunk_detail_upgrade(size_t chunk_index) const;
    GpuMeshChunkReleaseResult release_chunk_ranges(size_t chunk_index);
    AssetHandle source_handle_;
    std::shared_ptr<const sentwin::assets::MeshRenderMetadata> metadata_;
    std::string name_;
    GpuBuffer vertex_buffer_;
    GpuBuffer index_buffer_;
    VulkanBufferPagePool* page_pool_ = nullptr;
    uint32_t vertex_count_ = 0;
    uint32_t index_count_ = 0;
    uint32_t texcoord_set_count_ = 1;
    std::vector<GpuSubMesh> submeshes_;
    mutable std::vector<GpuMeshChunk> chunks_;
    std::vector<std::shared_ptr<ChunkResource>> chunk_resources_;
    std::shared_ptr<GpuUploadTicket> vertex_upload_;
    std::shared_ptr<GpuUploadTicket> index_upload_;
    bool staged_outline_ = false;
    uint64_t resource_identity_ = 0;
    std::shared_ptr<GpuMeshUploadActivity> upload_activity_=std::make_shared<GpuMeshUploadActivity>();
};

class GpuMeshUploader {
public:
    static std::unique_ptr<GpuMesh> upload(
        VkPhysicalDevice physical_device,
        VkDevice device,
        VkCommandPool command_pool,
        VkQueue transfer_queue,
        const sentwin::assets::MeshAsset& cpu_mesh,
        std::string* error = nullptr);
};

} // namespace sentwin::rhi::vulkan

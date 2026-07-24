#pragma once

#include "GpuBuffer.h"
#include "GpuUploadQueue.h"
#include "../../VulkanMesh.h"
#include "../../assets/model/ModelMeshAsset.h"

#include <memory>
#include <string>
#include <vector>

namespace nexus::rhi::vulkan {

struct GpuSubMesh {
    uint32_t first_index = 0;
    uint32_t index_count = 0;
    int32_t base_vertex = 0;
    AssetHandle material_ref;
    Aabb bounds;
};

struct GpuMeshChunk {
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
    struct Lod {
        uint32_t level = 0;
        uint32_t first_index = 0;
        uint32_t index_count = 0;
        float geometric_error = 0.0f;
        std::vector<Meshlet> meshlets;
    };
    std::vector<Lod> lods;
};

class GpuMesh {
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
        const nexus::assets::MeshAsset& cpu_mesh,
        std::string* error = nullptr);
    bool enqueue_upload(
        VkPhysicalDevice physical_device,
        VkDevice device,
        GpuUploadQueue& upload_queue,
        const nexus::assets::MeshAsset& cpu_mesh,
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
    const std::string& name() const { return name_; }
    uint32_t vertex_count() const { return vertex_count_; }
    uint32_t index_count() const { return index_count_; }
    const std::vector<GpuSubMesh>& submeshes() const { return submeshes_; }
    const std::vector<GpuMeshChunk>& chunks() const { return chunks_; }
    bool valid() const;
    bool upload_complete() const;
    bool upload_failed() const;
    std::string upload_error() const;
    bool set_chunk_resident(
        size_t chunk_index,
        bool resident,
        VkPhysicalDevice physical_device,
        VkDevice device,
        GpuUploadQueue& upload_queue,
        std::string* error = nullptr);
    bool chunk_resident(size_t chunk_index) const;
    uint64_t chunk_gpu_bytes(size_t chunk_index) const;
    bool uses_chunk_resources() const { return !chunk_resources_.empty(); }

private:
    struct ChunkResource;
    AssetHandle source_handle_;
    std::string name_;
    GpuBuffer vertex_buffer_;
    GpuBuffer index_buffer_;
    uint32_t vertex_count_ = 0;
    uint32_t index_count_ = 0;
    std::vector<GpuSubMesh> submeshes_;
    std::vector<GpuMeshChunk> chunks_;
    std::vector<std::shared_ptr<ChunkResource>> chunk_resources_;
    std::shared_ptr<GpuUploadTicket> vertex_upload_;
    std::shared_ptr<GpuUploadTicket> index_upload_;
};

class GpuMeshUploader {
public:
    static std::unique_ptr<GpuMesh> upload(
        VkPhysicalDevice physical_device,
        VkDevice device,
        VkCommandPool command_pool,
        VkQueue transfer_queue,
        const nexus::assets::MeshAsset& cpu_mesh,
        std::string* error = nullptr);
};

} // namespace nexus::rhi::vulkan

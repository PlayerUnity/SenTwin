#include "GpuMesh.h"

#include "../../core/Log.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_map>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) *error = message;
}

bool finite(const glm::vec3& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

std::vector<glm::vec3> mesh_normals(const nexus::assets::MeshAsset& mesh) {
    if (!mesh.geometry.vertices.normals.empty()) {
        return mesh.geometry.vertices.normals;
    }

    std::vector<glm::vec3> normals(
        mesh.geometry.vertices.vertex_count(), glm::vec3(0.0f));
    const auto& positions = mesh.geometry.vertices.positions;
    const auto& indices = mesh.geometry.indices;
    for (size_t index = 0; index < indices.size(); index += 3) {
        const uint32_t i0 = indices[index];
        const uint32_t i1 = indices[index + 1];
        const uint32_t i2 = indices[index + 2];
        const glm::vec3 face_normal =
            glm::cross(positions[i1] - positions[i0], positions[i2] - positions[i0]);
        if (glm::dot(face_normal, face_normal) > 1.0e-12f) {
            normals[i0] += face_normal;
            normals[i1] += face_normal;
            normals[i2] += face_normal;
        }
    }
    for (glm::vec3& normal : normals) {
        normal = glm::dot(normal, normal) > 1.0e-12f
            ? glm::normalize(normal)
            : glm::vec3(0.0f, 1.0f, 0.0f);
    }
    return normals;
}

bool build_vertices(
    const nexus::assets::MeshAsset& mesh,
    std::vector<Vertex>& vertices,
    std::string* error) {
    const auto& streams = mesh.geometry.vertices;
    const std::vector<glm::vec3> normals = mesh_normals(mesh);
    vertices.resize(streams.vertex_count());
    for (size_t index = 0; index < vertices.size(); ++index) {
        const glm::vec3 position = streams.positions[index];
        const glm::vec3 normal = normals[index];
        const glm::vec3 color = streams.colors0.empty()
            ? glm::vec3(1.0f)
            : glm::clamp(glm::vec3(streams.colors0[index]), glm::vec3(0.0f), glm::vec3(1.0f));
        if (!finite(position) || !finite(normal) || !finite(color)) {
            set_error(error, "CPU Mesh contains a non-finite vertex value");
            return false;
        }
        Vertex& vertex = vertices[index];
        vertex.position[0] = position.x;
        vertex.position[1] = position.y;
        vertex.position[2] = position.z;
        vertex.color[0] = color.r;
        vertex.color[1] = color.g;
        vertex.color[2] = color.b;
        vertex.normal[0] = normal.x;
        vertex.normal[1] = normal.y;
        vertex.normal[2] = normal.z;
        const glm::vec2 texcoord = streams.texcoord0.empty()
            ? glm::vec2(0.0f)
            : streams.texcoord0[index];
        vertex.texcoord[0] = texcoord.x;
        vertex.texcoord[1] = texcoord.y;
    }
    return true;
}

} // namespace

namespace nexus::rhi::vulkan {

struct GpuMesh::ChunkResource {
    GpuBuffer vertex_buffer;
    GpuBuffer index_buffer;
    std::shared_ptr<std::vector<std::byte>> vertex_bytes;
    std::shared_ptr<std::vector<std::byte>> index_bytes;
    std::shared_ptr<GpuUploadTicket> vertex_upload;
    std::shared_ptr<GpuUploadTicket> index_upload;
    bool desired_resident = true;
};

GpuMesh::GpuMesh() = default;

GpuMesh::~GpuMesh() {
    destroy();
}

bool GpuMesh::upload(
    VkPhysicalDevice physical_device,
    VkDevice device,
    VkCommandPool command_pool,
    VkQueue transfer_queue,
    const nexus::assets::MeshAsset& cpu_mesh,
    std::string* error) {
    std::string validation_error;
    if (!cpu_mesh.validate(&validation_error)) {
        set_error(error, "Cannot upload invalid CPU MeshAsset: " + validation_error);
        return false;
    }
    if (cpu_mesh.geometry.vertices.vertex_count() > std::numeric_limits<uint32_t>::max() ||
        cpu_mesh.geometry.indices.size() > std::numeric_limits<uint32_t>::max()) {
        set_error(error, "CPU Mesh exceeds Vulkan GpuMesh v1 count limits");
        return false;
    }

    std::vector<Vertex> vertices;
    if (!build_vertices(cpu_mesh, vertices, error)) {
        return false;
    }
    destroy();
    std::vector<uint32_t> upload_indices = cpu_mesh.geometry.indices;
    upload_indices.insert(
        upload_indices.end(),
        cpu_mesh.lod_indices.begin(),
        cpu_mesh.lod_indices.end());
    if (!vertex_buffer_.upload_device_local(
            physical_device, device, command_pool, transfer_queue,
            vertices.data(), sizeof(Vertex) * vertices.size(),
            VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
            (cpu_mesh.name + " vertices").c_str(), error)) {
        return false;
    }
    if (!index_buffer_.upload_device_local(
            physical_device, device, command_pool, transfer_queue,
            upload_indices.data(),
            sizeof(uint32_t) * upload_indices.size(),
            VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
            (cpu_mesh.name + " indices").c_str(), error)) {
        vertex_buffer_.destroy();
        return false;
    }

    source_handle_ = cpu_mesh.handle;
    name_ = cpu_mesh.name;
    vertex_count_ = static_cast<uint32_t>(vertices.size());
    index_count_ = static_cast<uint32_t>(cpu_mesh.geometry.indices.size());
    submeshes_.reserve(cpu_mesh.submeshes.size());
    for (const nexus::assets::SubMesh& source : cpu_mesh.submeshes) {
        submeshes_.push_back(GpuSubMesh{
            source.first_index,
            source.index_count,
            source.base_vertex,
            source.material_ref,
            source.bounds,
        });
    }
    chunks_.reserve(cpu_mesh.chunks.size());
    for (const nexus::assets::MeshChunk& source : cpu_mesh.chunks) {
        GpuMeshChunk chunk{
            source.first_index,
            source.index_count,
            source.submesh_index,
            source.unique_vertex_count,
            source.material_ref,
            source.bounds,
        };
        for (const nexus::assets::MeshChunk::Lod& lod : source.lods) {
            chunk.lods.push_back({
                lod.level,
                static_cast<uint32_t>(
                    cpu_mesh.geometry.indices.size() + lod.first_index),
                lod.index_count,
                lod.geometric_error,
            });
        }
        chunks_.push_back(std::move(chunk));
    }
    NEXUS_INFO("GpuMesh uploaded: '{}' ({} vertices, {} indices, {} submeshes)",
        name_, vertex_count_, index_count_, submeshes_.size());
    return true;
}

bool GpuMesh::enqueue_upload(
    VkPhysicalDevice physical_device,
    VkDevice device,
    GpuUploadQueue& upload_queue,
    const nexus::assets::MeshAsset& cpu_mesh,
    std::string* error) {
    std::string validation_error;
    if (!cpu_mesh.validate(&validation_error)) {
        set_error(error, "Cannot upload invalid CPU MeshAsset: " + validation_error);
        return false;
    }
    if (cpu_mesh.geometry.vertices.vertex_count() >
            std::numeric_limits<uint32_t>::max() ||
        cpu_mesh.geometry.indices.size() >
            std::numeric_limits<uint32_t>::max()) {
        set_error(error, "CPU Mesh exceeds Vulkan GpuMesh v1 count limits");
        return false;
    }

    std::vector<Vertex> vertices;
    if (!build_vertices(cpu_mesh, vertices, error)) return false;

    const VkDeviceSize vertex_bytes = sizeof(Vertex) * vertices.size();
    const VkDeviceSize index_bytes =
        sizeof(uint32_t) *
        (cpu_mesh.geometry.indices.size() + cpu_mesh.lod_indices.size());
    destroy();
    source_handle_ = cpu_mesh.handle;
    name_ = cpu_mesh.name;
    vertex_count_ = static_cast<uint32_t>(vertices.size());
    index_count_ = static_cast<uint32_t>(cpu_mesh.geometry.indices.size());
    submeshes_.reserve(cpu_mesh.submeshes.size());
    for (const nexus::assets::SubMesh& source : cpu_mesh.submeshes) {
        submeshes_.push_back(GpuSubMesh{
            source.first_index,
            source.index_count,
            source.base_vertex,
            source.material_ref,
            source.bounds,
        });
    }

    if (!cpu_mesh.chunks.empty()) {
        chunks_.reserve(cpu_mesh.chunks.size());
        chunk_resources_.reserve(cpu_mesh.chunks.size());
        for (const nexus::assets::MeshChunk& source : cpu_mesh.chunks) {
            auto resource = std::make_shared<ChunkResource>();
            std::unordered_map<uint32_t, uint32_t> local_vertices;
            std::vector<Vertex> chunk_vertices;
            std::vector<uint32_t> chunk_indices;
            const auto append_indices =
                [&](const uint32_t* source_indices, size_t count) {
                    const uint32_t first =
                        static_cast<uint32_t>(chunk_indices.size());
                    for (size_t offset = 0; offset < count; ++offset) {
                        const uint32_t global = source_indices[offset];
                        auto [found, inserted] = local_vertices.emplace(
                            global,
                            static_cast<uint32_t>(chunk_vertices.size()));
                        if (inserted) chunk_vertices.push_back(vertices[global]);
                        chunk_indices.push_back(found->second);
                    }
                    return first;
                };
            const uint32_t base_first = append_indices(
                cpu_mesh.geometry.indices.data() + source.first_index,
                source.index_count);
            GpuMeshChunk chunk{
                base_first,
                source.index_count,
                source.submesh_index,
                source.unique_vertex_count,
                source.material_ref,
                source.bounds,
            };
            for (const nexus::assets::MeshChunk::Lod& lod : source.lods) {
                const uint32_t first = append_indices(
                    cpu_mesh.lod_indices.data() + lod.first_index,
                    lod.index_count);
                GpuMeshChunk::Lod gpu_lod{
                    lod.level,
                    first,
                    lod.index_count,
                    lod.geometric_error,
                };
                for (const nexus::assets::MeshChunk::Meshlet& meshlet :
                     lod.meshlets) {
                    const uint32_t meshlet_first =
                        static_cast<uint32_t>(chunk_indices.size());
                    for (uint32_t primitive = 0;
                         primitive < meshlet.primitive_count;
                         ++primitive) {
                        for (uint32_t corner = 0; corner < 3; ++corner) {
                            const uint8_t local =
                                lod.meshlet_primitives[
                                    meshlet.primitive_offset +
                                    primitive * 3 + corner];
                            const uint32_t global =
                                lod.meshlet_vertices[
                                    meshlet.vertex_offset + local];
                            append_indices(&global, 1);
                        }
                    }
                    gpu_lod.meshlets.push_back({
                        meshlet_first,
                        meshlet.primitive_count * 3,
                        meshlet.center,
                        meshlet.radius,
                        meshlet.cone_apex,
                        meshlet.cone_axis,
                        meshlet.cone_cutoff,
                    });
                }
                chunk.lods.push_back(std::move(gpu_lod));
            }
            chunk.unique_vertex_count =
                static_cast<uint32_t>(chunk_vertices.size());
            resource->vertex_bytes =
                std::make_shared<std::vector<std::byte>>(
                    chunk_vertices.size() * sizeof(Vertex));
            resource->index_bytes =
                std::make_shared<std::vector<std::byte>>(
                    chunk_indices.size() * sizeof(uint32_t));
            std::memcpy(
                resource->vertex_bytes->data(),
                chunk_vertices.data(),
                resource->vertex_bytes->size());
            std::memcpy(
                resource->index_bytes->data(),
                chunk_indices.data(),
                resource->index_bytes->size());
            chunks_.push_back(std::move(chunk));
            chunk_resources_.push_back(std::move(resource));
        }
        NEXUS_INFO(
            "GpuMesh prepared for Chunk streaming: '{}' "
            "({} chunks, {} source vertices)",
            name_,
            chunks_.size(),
            vertex_count_);
        return true;
    }

    if (!vertex_buffer_.allocate_device_local(
            physical_device,
            device,
            vertex_bytes,
            VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
            error)) {
        return false;
    }
    if (!index_buffer_.allocate_device_local(
            physical_device,
            device,
            index_bytes,
            VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
            error)) {
        vertex_buffer_.destroy();
        return false;
    }

    auto vertex_data =
        std::make_shared<std::vector<std::byte>>(static_cast<size_t>(vertex_bytes));
    auto index_data =
        std::make_shared<std::vector<std::byte>>(static_cast<size_t>(index_bytes));
    std::memcpy(vertex_data->data(), vertices.data(), vertex_data->size());
    const size_t base_index_bytes =
        sizeof(uint32_t) * cpu_mesh.geometry.indices.size();
    std::memcpy(
        index_data->data(),
        cpu_mesh.geometry.indices.data(),
        base_index_bytes);
    if (!cpu_mesh.lod_indices.empty()) {
        std::memcpy(
            index_data->data() + base_index_bytes,
            cpu_mesh.lod_indices.data(),
            sizeof(uint32_t) * cpu_mesh.lod_indices.size());
    }

    vertex_upload_ = upload_queue.enqueue(
        vertex_buffer_.handle(),
        std::move(vertex_data),
        name_ + " vertices");
    index_upload_ = upload_queue.enqueue(
        index_buffer_.handle(),
        std::move(index_data),
        name_ + " indices");
    if (upload_failed()) {
        set_error(error, upload_error());
        return false;
    }
    NEXUS_INFO(
        "GpuMesh queued for asynchronous upload: '{}' "
        "({} vertices, {} indices, {} submeshes)",
        name_,
        vertex_count_,
        index_count_,
        submeshes_.size());
    return true;
}

void GpuMesh::destroy() {
    index_buffer_.destroy();
    vertex_buffer_.destroy();
    source_handle_ = {};
    name_.clear();
    vertex_count_ = 0;
    index_count_ = 0;
    submeshes_.clear();
    chunks_.clear();
    chunk_resources_.clear();
    vertex_upload_.reset();
    index_upload_.reset();
}

void GpuMesh::bind(VkCommandBuffer command_buffer) const {
    const VkBuffer vertex_buffer = vertex_buffer_.handle();
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(command_buffer, 0, 1, &vertex_buffer, &offset);
    vkCmdBindIndexBuffer(
        command_buffer, index_buffer_.handle(), 0, VK_INDEX_TYPE_UINT32);
}

void GpuMesh::bind_chunk(
    VkCommandBuffer command_buffer,
    size_t chunk_index) const {
    if (chunk_index >= chunk_resources_.size()) return;
    const ChunkResource& resource = *chunk_resources_[chunk_index];
    if (!resource.vertex_buffer.valid() || !resource.index_buffer.valid()) return;
    const VkBuffer vertex_buffer = resource.vertex_buffer.handle();
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(command_buffer, 0, 1, &vertex_buffer, &offset);
    vkCmdBindIndexBuffer(
        command_buffer,
        resource.index_buffer.handle(),
        0,
        VK_INDEX_TYPE_UINT32);
}

void GpuMesh::draw(VkCommandBuffer command_buffer) const {
    vkCmdDrawIndexed(command_buffer, index_count_, 1, 0, 0, 0);
}

void GpuMesh::draw_submesh(
    VkCommandBuffer command_buffer,
    size_t submesh_index) const {
    if (submesh_index >= submeshes_.size()) return;
    const GpuSubMesh& submesh = submeshes_[submesh_index];
    vkCmdDrawIndexed(
        command_buffer,
        submesh.index_count,
        1,
        submesh.first_index,
        submesh.base_vertex,
        0);
}

void GpuMesh::draw_chunk(
    VkCommandBuffer command_buffer,
    size_t chunk_index,
    size_t lod_level) const {
    if (chunk_index >= chunks_.size()) return;
    const GpuMeshChunk& chunk = chunks_[chunk_index];
    const GpuMeshChunk::Lod* lod =
        lod_level < chunk.lods.size()
        ? &chunk.lods[lod_level]
        : nullptr;
    vkCmdDrawIndexed(
        command_buffer,
        lod ? lod->index_count : chunk.index_count,
        1,
        lod ? lod->first_index : chunk.first_index,
        0,
        0);
}

void GpuMesh::draw_chunk_instanced(
    VkCommandBuffer command_buffer,
    size_t chunk_index,
    size_t lod_level,
    uint32_t instance_count,
    uint32_t first_instance) const {
    if (chunk_index >= chunks_.size() || instance_count == 0) return;
    const GpuMeshChunk& chunk = chunks_[chunk_index];
    const GpuMeshChunk::Lod* lod =
        lod_level < chunk.lods.size()
        ? &chunk.lods[lod_level]
        : nullptr;
    vkCmdDrawIndexed(
        command_buffer,
        lod ? lod->index_count : chunk.index_count,
        instance_count,
        lod ? lod->first_index : chunk.first_index,
        0,
        first_instance);
}

bool GpuMesh::valid() const {
    if (!chunk_resources_.empty()) {
        return source_handle_.valid() &&
            vertex_count_ > 0 && index_count_ > 0 &&
            !upload_failed();
    }
    const bool has_storage = !chunk_resources_.empty() ||
        (vertex_buffer_.valid() && index_buffer_.valid());
    return source_handle_.valid() && has_storage &&
        vertex_count_ > 0 && index_count_ > 0 &&
        upload_complete() && !upload_failed();
}

bool GpuMesh::upload_complete() const {
    if (!chunk_resources_.empty()) {
        for (const auto& resource : chunk_resources_) {
            if (resource->vertex_upload &&
                !resource->vertex_upload->complete) return false;
            if (resource->index_upload &&
                !resource->index_upload->complete) return false;
        }
        return true;
    }
    if (!vertex_upload_ && !index_upload_) {
        return vertex_buffer_.valid() && index_buffer_.valid();
    }
    return vertex_upload_ && index_upload_ &&
        vertex_upload_->complete && index_upload_->complete;
}

bool GpuMesh::upload_failed() const {
    for (const auto& resource : chunk_resources_) {
        if ((resource->vertex_upload && resource->vertex_upload->failed) ||
            (resource->index_upload && resource->index_upload->failed))
            return true;
    }
    return (vertex_upload_ && vertex_upload_->failed) ||
        (index_upload_ && index_upload_->failed);
}

std::string GpuMesh::upload_error() const {
    for (const auto& resource : chunk_resources_) {
        if (resource->vertex_upload && resource->vertex_upload->failed)
            return resource->vertex_upload->error;
        if (resource->index_upload && resource->index_upload->failed)
            return resource->index_upload->error;
    }
    if (vertex_upload_ && vertex_upload_->failed) {
        return vertex_upload_->error;
    }
    if (index_upload_ && index_upload_->failed) {
        return index_upload_->error;
    }
    return {};
}

bool GpuMesh::set_chunk_resident(
    size_t chunk_index,
    bool resident,
    VkPhysicalDevice physical_device,
    VkDevice device,
    GpuUploadQueue& upload_queue,
    std::string* error) {
    if (chunk_index >= chunk_resources_.size()) {
        set_error(error, "GpuMesh Chunk index is out of range");
        return false;
    }
    ChunkResource& resource = *chunk_resources_[chunk_index];
    resource.desired_resident = resident;
    if (!resident) {
        if ((resource.vertex_upload && !resource.vertex_upload->complete) ||
            (resource.index_upload && !resource.index_upload->complete)) {
            return true;
        }
        if (!resource.vertex_buffer.valid() &&
            !resource.index_buffer.valid()) {
            return true;
        }
        resource.vertex_upload.reset();
        resource.index_upload.reset();
        resource.vertex_buffer.destroy();
        resource.index_buffer.destroy();
        NEXUS_TRACE(
            "Chunk unloaded: mesh='{}' chunk={} released={} bytes",
            name_,
            chunk_index,
            chunk_gpu_bytes(chunk_index));
        return true;
    }
    if (resource.vertex_buffer.valid() && resource.index_buffer.valid())
        return true;
    if (!resource.vertex_buffer.allocate_device_local(
            physical_device,
            device,
            resource.vertex_bytes->size(),
            VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
            error) ||
        !resource.index_buffer.allocate_device_local(
            physical_device,
            device,
            resource.index_bytes->size(),
            VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
            error)) {
        resource.vertex_buffer.destroy();
        resource.index_buffer.destroy();
        return false;
    }
    resource.vertex_upload = upload_queue.enqueue(
        resource.vertex_buffer.handle(),
        resource.vertex_bytes,
        name_ + " chunk " + std::to_string(chunk_index) + " vertices",
        chunk_resources_[chunk_index]);
    resource.index_upload = upload_queue.enqueue(
        resource.index_buffer.handle(),
        resource.index_bytes,
        name_ + " chunk " + std::to_string(chunk_index) + " indices",
        chunk_resources_[chunk_index]);
    NEXUS_TRACE(
        "Chunk load queued: mesh='{}' chunk={} bytes={}",
        name_,
        chunk_index,
        chunk_gpu_bytes(chunk_index));
    return true;
}

bool GpuMesh::chunk_resident(size_t chunk_index) const {
    if (chunk_index >= chunk_resources_.size()) return false;
    const ChunkResource& resource = *chunk_resources_[chunk_index];
    return resource.desired_resident &&
        resource.vertex_buffer.valid() &&
        resource.index_buffer.valid() &&
        resource.vertex_upload && resource.index_upload &&
        resource.vertex_upload->complete && resource.index_upload->complete &&
        !resource.vertex_upload->failed && !resource.index_upload->failed;
}

uint64_t GpuMesh::chunk_gpu_bytes(size_t chunk_index) const {
    if (chunk_index >= chunk_resources_.size()) return 0;
    const ChunkResource& resource = *chunk_resources_[chunk_index];
    return resource.vertex_bytes->size() + resource.index_bytes->size();
}

std::unique_ptr<GpuMesh> GpuMeshUploader::upload(
    VkPhysicalDevice physical_device,
    VkDevice device,
    VkCommandPool command_pool,
    VkQueue transfer_queue,
    const nexus::assets::MeshAsset& cpu_mesh,
    std::string* error) {
    auto mesh = std::make_unique<GpuMesh>();
    if (!mesh->upload(
            physical_device, device, command_pool, transfer_queue,
            cpu_mesh, error)) {
        return nullptr;
    }
    return mesh;
}

} // namespace nexus::rhi::vulkan

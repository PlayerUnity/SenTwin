#include "GpuMesh.h"
#include <atomic>
#include "../../core/FrameDiagnostics.h"

#include "../../core/Log.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <cmath>
#include <chrono>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <utility>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) *error = message;
}

bool finite(const glm::vec3& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

template<typename Allocate>
bool tracked_buffer_allocation(
    sentwin::rhi::vulkan::GpuUploadQueue& upload_queue,
    Allocate&& allocate) {
    const auto started_at = std::chrono::steady_clock::now();
    const bool result = allocate();
    upload_queue.record_buffer_allocation(
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - started_at).count());
    return result;
}

std::vector<glm::vec3> mesh_normals(const sentwin::assets::MeshAsset& mesh) {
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
    const sentwin::assets::MeshAsset& mesh,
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
        const glm::vec2 texcoord0 = streams.texcoord0.empty()
            ? glm::vec2(0.0f)
            : streams.texcoord0[index];
        const glm::vec2 texcoord1 = streams.texcoord1.empty()
            ? texcoord0
            : streams.texcoord1[index];
        vertex.texcoord0[0] = texcoord0.x;
        vertex.texcoord0[1] = texcoord0.y;
        vertex.texcoord1[0] = texcoord1.x;
        vertex.texcoord1[1] = texcoord1.y;
    }
    return true;
}

} // namespace

namespace sentwin::rhi::vulkan {

struct GpuMesh::ChunkResource {
    struct Slot {
        std::optional<VulkanBufferPageAllocation> allocation;
        std::shared_ptr<GpuUploadTicket> upload;
        bool pending_accounted = true;
    };
    GpuUploadPayload vertex_bytes;
    GpuUploadPayload index_bytes;
    GpuUploadPayload meshlet_bytes;
    GpuUploadPayload meshlet_vertex_remap_bytes;
    GpuUploadPayload meshlet_primitive_bytes;
    Slot vertex;
    Slot index;
    Slot meshlet;
    Slot meshlet_vertex_remap;
    Slot meshlet_primitive;
    GpuUploadPayload full_vertex_bytes;
    GpuUploadPayload full_index_bytes;
    GpuUploadPayload full_meshlet_bytes;
    GpuUploadPayload full_meshlet_vertex_remap_bytes;
    GpuUploadPayload full_meshlet_primitive_bytes;
    GpuMeshChunk full_chunk;
    Slot upgrade_vertex;
    Slot upgrade_index;
    Slot upgrade_meshlet;
    Slot upgrade_meshlet_vertex_remap;
    Slot upgrade_meshlet_primitive;
    GpuBufferRange upgrade_vertex_range;
    GpuBufferRange upgrade_index_range;
    GpuBufferRange upgrade_meshlet_range;
    GpuBufferRange upgrade_meshlet_vertex_remap_range;
    GpuBufferRange upgrade_meshlet_primitive_range;
    std::vector<Slot> retired_slots;
    bool staged_outline = false;
    bool upgrade_started = false;
    bool upgrade_complete = false;
    bool desired_resident = true;
};

struct GpuMeshletRecord {
    uint32_t vertex_offset = 0;
    uint32_t vertex_count = 0;
    uint32_t primitive_offset = 0;
    uint32_t primitive_count = 0;
    glm::vec4 center_radius{0.0f};
    glm::vec4 cone_axis_cutoff{0.0f};
};

namespace {
std::atomic<uint64_t> gpu_mesh_topology_epoch{1};
uint64_t next_gpu_mesh_identity() {
    static std::atomic<uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}
}
uint64_t GpuMesh::topology_epoch() {
    return gpu_mesh_topology_epoch.load(std::memory_order_relaxed);
}
GpuMesh::GpuMesh() : resource_identity_(next_gpu_mesh_identity()) {}

GpuMesh::~GpuMesh() {
    destroy();
}

bool GpuMesh::upload(
    VkPhysicalDevice physical_device,
    VkDevice device,
    VkCommandPool command_pool,
    VkQueue transfer_queue,
    const sentwin::assets::MeshAsset& cpu_mesh,
    std::string* error) {
    if (cpu_mesh.skin_enabled) {
        set_error(error, "Skinned Mesh requires the streamed indexed upload path"); return false;
    }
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

    upload_activity_->allocation_added(vertex_buffer_.size()+index_buffer_.size());
    source_handle_ = cpu_mesh.handle;
    metadata_ = sentwin::assets::make_mesh_render_metadata(cpu_mesh);
    name_ = cpu_mesh.name;
    texcoord_set_count_ =
        cpu_mesh.geometry.vertices.texcoord1.empty() ? 1u : 2u;
    vertex_count_ = static_cast<uint32_t>(vertices.size());
    index_count_ = static_cast<uint32_t>(cpu_mesh.geometry.indices.size());
    submeshes_.reserve(cpu_mesh.submeshes.size());
    for (const sentwin::assets::SubMesh& source : cpu_mesh.submeshes) {
        submeshes_.push_back(GpuSubMesh{
            source.first_index,
            source.index_count,
            source.base_vertex,
            source.material_ref,
            source.bounds,
        });
    }
    chunks_.reserve(cpu_mesh.chunks.size());
    for (const sentwin::assets::MeshChunk& source : cpu_mesh.chunks) {
        GpuMeshChunk chunk{
            source.first_index,
            source.index_count,
            source.submesh_index,
            source.unique_vertex_count,
            source.material_ref,
            source.bounds,
        };
        for (const sentwin::assets::MeshChunk::Lod& lod : source.lods) {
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
    SENTWIN_INFO("GpuMesh uploaded: '{}' ({} vertices, {} indices, {} submeshes)",
        name_, vertex_count_, index_count_, submeshes_.size());
    return true;
}

bool GpuMesh::enqueue_upload(
    VkPhysicalDevice physical_device,
    VkDevice device,
    GpuUploadQueue& upload_queue,
    VulkanBufferPagePool& page_pool,
    const sentwin::assets::MeshAsset& cpu_mesh,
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

    const bool skinned = cpu_mesh.skin_enabled;
    if (skinned && (!cpu_mesh.chunks.empty() || !cpu_mesh.lod_indices.empty() ||
            cpu_mesh.geometry.vertices.bone_indices.size() != vertices.size() ||
            cpu_mesh.geometry.vertices.bone_weights.size() != vertices.size())) {
        set_error(error, "Skinned Mesh requires complete weights and direct indexed geometry"); return false;
    }
    const VkDeviceSize vertex_bytes = (skinned ? sizeof(SkinnedVertex) : sizeof(Vertex)) * vertices.size();
    const VkDeviceSize index_bytes =
        sizeof(uint32_t) *
        (cpu_mesh.geometry.indices.size() + cpu_mesh.lod_indices.size());
    destroy();
    skinned_ = skinned;
    page_pool_ = &page_pool;
    source_handle_ = cpu_mesh.handle;
    metadata_ = sentwin::assets::make_mesh_render_metadata(cpu_mesh);
    name_ = cpu_mesh.name;
    texcoord_set_count_ =
        cpu_mesh.geometry.vertices.texcoord1.empty() ? 1u : 2u;
    vertex_count_ = static_cast<uint32_t>(vertices.size());
    index_count_ = static_cast<uint32_t>(cpu_mesh.geometry.indices.size());
    submeshes_.reserve(cpu_mesh.submeshes.size());
    for (const sentwin::assets::SubMesh& source : cpu_mesh.submeshes) {
        submeshes_.push_back(GpuSubMesh{
            source.first_index,
            source.index_count,
            source.base_vertex,
            source.material_ref,
            source.bounds,
        });
    }

    if (!cpu_mesh.chunks.empty()) {
        staged_outline_ =
            cpu_mesh.chunks.size() > 32 ||
            cpu_mesh.geometry.vertices.vertex_count() > 250'000 ||
            cpu_mesh.geometry.indices.size() > 1'000'000;
        VkDeviceSize total_chunk_vertex_bytes = 0;
        VkDeviceSize total_chunk_index_bytes = 0;
        chunks_.reserve(cpu_mesh.chunks.size());
        chunk_resources_.reserve(cpu_mesh.chunks.size());
        for (const sentwin::assets::MeshChunk& source : cpu_mesh.chunks) {
            auto resource = std::make_shared<ChunkResource>();
            std::unordered_map<uint32_t, uint32_t> local_vertices;
            std::vector<Vertex> chunk_vertices;
            std::vector<uint32_t> chunk_indices;
            std::vector<GpuMeshletRecord> meshlet_records;
            std::vector<uint32_t> meshlet_vertex_remaps;
            std::vector<uint8_t> meshlet_primitives;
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
            for (const sentwin::assets::MeshChunk::Lod& lod : source.lods) {
                const uint32_t lod_vertex_base =
                    static_cast<uint32_t>(meshlet_vertex_remaps.size());
                const uint32_t lod_primitive_base =
                    static_cast<uint32_t>(meshlet_primitives.size());
                meshlet_vertex_remaps.insert(
                    meshlet_vertex_remaps.end(),
                    lod.meshlet_vertices.begin(),
                    lod.meshlet_vertices.end());
                meshlet_primitives.insert(
                    meshlet_primitives.end(),
                    lod.meshlet_primitives.begin(),
                    lod.meshlet_primitives.end());
                const uint32_t first = append_indices(
                    cpu_mesh.lod_indices.data() + lod.first_index,
                    lod.index_count);
                GpuMeshChunk::Lod gpu_lod{
                    lod.level,
                    first,
                    lod.index_count,
                    lod.geometric_error,
                };
                for (const sentwin::assets::MeshChunk::Meshlet& meshlet :
                     lod.meshlets) {
                    meshlet_records.push_back({
                        lod_vertex_base + meshlet.vertex_offset,
                        meshlet.vertex_count,
                        lod_primitive_base + meshlet.primitive_offset,
                        meshlet.primitive_count,
                        glm::vec4(meshlet.center, meshlet.radius),
                        glm::vec4(
                            meshlet.cone_axis, meshlet.cone_cutoff)});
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
                GpuUploadPayload::from_vector(
                    std::make_shared<std::vector<Vertex>>(
                        std::move(chunk_vertices)));
            resource->index_bytes =
                GpuUploadPayload::from_vector(
                    std::make_shared<std::vector<uint32_t>>(
                        std::move(chunk_indices)));
            total_chunk_vertex_bytes += resource->vertex_bytes.size;
            total_chunk_index_bytes += resource->index_bytes.size;
            resource->meshlet_bytes =
                GpuUploadPayload::from_vector(
                    std::make_shared<std::vector<GpuMeshletRecord>>(
                        std::move(meshlet_records)));
            resource->meshlet_vertex_remap_bytes =
                GpuUploadPayload::from_vector(
                    std::make_shared<std::vector<uint32_t>>(
                        std::move(meshlet_vertex_remaps)));
            resource->meshlet_primitive_bytes =
                GpuUploadPayload::from_vector(
                    std::make_shared<std::vector<uint8_t>>(
                        std::move(meshlet_primitives)));
            if (staged_outline_ && !source.lods.empty()) {
                resource->full_vertex_bytes = resource->vertex_bytes;
                resource->full_index_bytes = resource->index_bytes;
                resource->full_meshlet_bytes = resource->meshlet_bytes;
                resource->full_meshlet_vertex_remap_bytes =
                    resource->meshlet_vertex_remap_bytes;
                resource->full_meshlet_primitive_bytes =
                    resource->meshlet_primitive_bytes;
                resource->full_chunk = chunk;
                const auto lowest = std::max_element(
                    source.lods.begin(), source.lods.end(),
                    [](const auto& left, const auto& right) {
                        return left.level < right.level;
                    });
                std::unordered_map<uint32_t, uint32_t> outline_remap;
                std::vector<Vertex> outline_vertices;
                std::vector<uint32_t> outline_indices;
                outline_indices.reserve(lowest->index_count);
                for (uint32_t offset = 0;
                     offset < lowest->index_count; ++offset) {
                    const uint32_t global =
                        cpu_mesh.lod_indices.at(
                            lowest->first_index + offset);
                    auto [found, inserted] = outline_remap.emplace(
                        global,
                        static_cast<uint32_t>(
                            outline_vertices.size()));
                    if (inserted)
                        outline_vertices.push_back(vertices.at(global));
                    outline_indices.push_back(found->second);
                }
                // Moving a vector does not preserve its source size. Save the
                // draw metadata before transferring immutable payload ownership.
                const uint32_t outline_index_count = static_cast<uint32_t>(outline_indices.size());
                const uint32_t outline_vertex_count = static_cast<uint32_t>(outline_vertices.size());
                resource->vertex_bytes =
                    GpuUploadPayload::from_vector(
                        std::make_shared<std::vector<Vertex>>(
                            std::move(outline_vertices)));
                resource->index_bytes =
                    GpuUploadPayload::from_vector(
                        std::make_shared<std::vector<uint32_t>>(
                            std::move(outline_indices)));
                resource->meshlet_bytes = {};
                resource->meshlet_vertex_remap_bytes = {};
                resource->meshlet_primitive_bytes = {};
                GpuMeshChunk outline = chunk;
                outline.first_index = 0;
                outline.index_count = outline_index_count;
                outline.unique_vertex_count = outline_vertex_count;
                outline.lods.clear();
                outline.lods.push_back({
                    lowest->level,
                    0,
                    outline_index_count,
                    lowest->geometric_error,
                    {},
                });
                chunk = std::move(outline);
                resource->staged_outline = true;
            }
            chunks_.push_back(std::move(chunk));
            chunk_resources_.push_back(std::move(resource));
        }
        if (total_chunk_vertex_bytes == 0 ||
            total_chunk_index_bytes == 0) {
            set_error(error, "Chunk Mesh has no GPU payload");
            destroy();
            return false;
        }
        for (size_t chunk_index = 0;
             chunk_index < chunk_resources_.size();
             ++chunk_index) {
            if (!allocate_and_upload_chunk(
                    chunk_index, upload_queue, error)) {
                // A previous slot/chunk may already be queued. Preserve its
                // allocation records until completion/drain; the typed upload
                // lease keeps a rejected shared candidate alive until then.
                return false;
            }
        }
        SENTWIN_TRACE(
            "GpuMesh paged layout prepared: '{}' "
            "chunks={}, vertices={}, vertexBytes={}, indexBytes={}, "
            "initialUpload={}",
            name_,
            chunks_.size(),
            vertex_count_,
            static_cast<uint64_t>(total_chunk_vertex_bytes),
            static_cast<uint64_t>(total_chunk_index_bytes),
            staged_outline_ ? "complete-low-lod-outline"
                            : "all-chunks-full-detail");
        return true;
    }

    if (!tracked_buffer_allocation(upload_queue, [&] {
            return vertex_buffer_.allocate_device_local(
                physical_device,
                device,
                vertex_bytes,
                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                error);
        })) {
        return false;
    }
    if (!tracked_buffer_allocation(upload_queue, [&] {
            return index_buffer_.allocate_device_local(
                physical_device,
                device,
                index_bytes,
                VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                error);
        })) {
        vertex_buffer_.destroy();
        return false;
    }

    upload_activity_->allocation_added(vertex_buffer_.size()+index_buffer_.size());
    auto vertex_data =
        std::make_shared<std::vector<std::byte>>(static_cast<size_t>(vertex_bytes));
    auto index_data =
        std::make_shared<std::vector<std::byte>>(static_cast<size_t>(index_bytes));
    if (skinned) {
        const auto& streams = cpu_mesh.geometry.vertices;
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            const auto& joints = streams.bone_indices[i];
            const auto& weights = streams.bone_weights[i];
            const SkinnedVertex packed{vertices[i], {joints.x, joints.y, joints.z, joints.w},
                {weights.x, weights.y, weights.z, weights.w}};
            std::memcpy(vertex_data->data() + i * sizeof(packed), &packed, sizeof(packed));
        }
    } else std::memcpy(vertex_data->data(), vertices.data(), vertex_data->size());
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
    upload_activity_->track(vertex_upload_,weak_from_this().lock());
    upload_activity_->track(index_upload_,weak_from_this().lock());
    if (upload_failed()) {
        set_error(error, upload_error());
        return false;
    }
    SENTWIN_INFO(
        "GpuMesh queued for asynchronous upload: '{}' "
        "({} vertices, {} indices, {} submeshes)",
        name_,
        vertex_count_,
        index_count_,
        submeshes_.size());
    return true;
}

bool GpuMesh::allocate_and_upload_chunk(
    size_t chunk_index,
    GpuUploadQueue& upload_queue,
    std::string* error) {
    if (!page_pool_ || chunk_index >= chunk_resources_.size() ||
        chunk_index >= chunks_.size()) {
        set_error(error, "Paged Chunk allocation context is invalid");
        return false;
    }
    ChunkResource& resource = *chunk_resources_[chunk_index];
    GpuMeshChunk& chunk = chunks_[chunk_index];
    if (chunk.residency == GpuMeshChunk::ResidencyState::Uploading)
        update_chunk_upload_state(chunk_index);
    if (chunk.residency == GpuMeshChunk::ResidencyState::Uploading ||
        chunk.residency == GpuMeshChunk::ResidencyState::Resident)
        return true;
    const auto allocate_slot =
        [&](ChunkResource::Slot& slot,
            GpuBufferRange& range,
            VulkanBufferPageType type,
            const GpuUploadPayload& bytes,
            VkDeviceSize alignment) {
            if (!bytes.valid()) return true;
            slot.allocation =
                page_pool_->allocate(type, bytes.size, alignment, error);
            if (!slot.allocation) return false;
            upload_activity_->allocation_added(slot.allocation->range.size);
            range = slot.allocation->range;
            return true;
        };
    if (!allocate_slot(
            resource.vertex, chunk.vertex_range,
            VulkanBufferPageType::Vertex,
            resource.vertex_bytes, alignof(Vertex)) ||
        !allocate_slot(
            resource.index, chunk.index_range,
            VulkanBufferPageType::Index,
            resource.index_bytes, alignof(uint32_t)) ||
        !allocate_slot(
            resource.meshlet, chunk.meshlet_range,
            VulkanBufferPageType::Meshlet,
            resource.meshlet_bytes, 16) ||
        !allocate_slot(
            resource.meshlet_vertex_remap,
            chunk.meshlet_vertex_remap_range,
            VulkanBufferPageType::Meshlet,
            resource.meshlet_vertex_remap_bytes,
            alignof(uint32_t)) ||
        !allocate_slot(
            resource.meshlet_primitive,
            chunk.meshlet_primitive_range,
            VulkanBufferPageType::Meshlet,
            resource.meshlet_primitive_bytes, 1)) {
        release_chunk_ranges(chunk_index);
        chunk.residency = GpuMeshChunk::ResidencyState::Failed;
        return false;
    }

    const auto enqueue_slot =
        [&](ChunkResource::Slot& slot,
            const GpuUploadPayload& bytes,
            const std::string& label) {
            if (!slot.allocation) return true;
            if (!page_pool_->add_pending_upload(
                    slot.allocation->handle.page_id)) return false;
            slot.pending_accounted = false;
            slot.upload = upload_queue.enqueue(
                slot.allocation->range.buffer,
                bytes,
                label,
                chunk_resources_[chunk_index],
                slot.allocation->range.offset);
            upload_activity_->track(slot.upload,weak_from_this().lock());
            return slot.upload && !slot.upload->failed;
        };
    chunk.residency = GpuMeshChunk::ResidencyState::Uploading;
    resource.desired_resident = true;
    const std::string label =
        name_ + " chunk " + std::to_string(chunk_index);
    if (!enqueue_slot(
            resource.vertex, resource.vertex_bytes,
            label + " vertices") ||
        !enqueue_slot(
            resource.index, resource.index_bytes,
            label + " indices") ||
        !enqueue_slot(
            resource.meshlet, resource.meshlet_bytes,
            label + " meshlets") ||
        !enqueue_slot(
            resource.meshlet_vertex_remap,
            resource.meshlet_vertex_remap_bytes,
            label + " meshlet remap") ||
        !enqueue_slot(
            resource.meshlet_primitive,
            resource.meshlet_primitive_bytes,
            label + " meshlet primitives")) {
        update_chunk_upload_state(chunk_index);
        chunk.residency = GpuMeshChunk::ResidencyState::Failed;
        set_error(error, "Cannot queue paged Chunk upload");
        return false;
    }
    return true;
}

void GpuMesh::update_chunk_upload_state(size_t chunk_index) const {
    if (!page_pool_ || chunk_index >= chunk_resources_.size() ||
        chunk_index >= chunks_.size()) return;
    if (chunks_[chunk_index].residency !=
        GpuMeshChunk::ResidencyState::Uploading)
        return;
    ChunkResource& resource = *chunk_resources_[chunk_index];
    bool complete = true;
    bool failed = false;
    const auto update_slot =
        [&](ChunkResource::Slot& slot) {
            if (!slot.allocation) return;
            if (!slot.upload || !slot.upload->complete) {
                complete = false;
                return;
            }
            failed = failed || slot.upload->failed;
            if (!slot.pending_accounted) {
                page_pool_->complete_pending_upload(
                    slot.allocation->handle.page_id);
                slot.pending_accounted = true;
            }
        };
    update_slot(resource.vertex);
    update_slot(resource.index);
    update_slot(resource.meshlet);
    update_slot(resource.meshlet_vertex_remap);
    update_slot(resource.meshlet_primitive);
    if (failed)
        chunks_[chunk_index].residency =
            GpuMeshChunk::ResidencyState::Failed;
    else if (complete)
        chunks_[chunk_index].residency =
            GpuMeshChunk::ResidencyState::Resident;
}

bool GpuMesh::begin_chunk_detail_upgrade(
    size_t chunk_index,
    GpuUploadQueue& upload_queue,
    std::string* error) {
    if (!page_pool_ || chunk_index >= chunk_resources_.size() ||
        chunk_index >= chunks_.size())
        return false;
    ChunkResource& resource = *chunk_resources_[chunk_index];
    if (!resource.staged_outline || resource.upgrade_started)
        return true;
    if (!chunk_resident(chunk_index)) return false;
    const auto allocate =
        [&](ChunkResource::Slot& slot,
            GpuBufferRange& range,
            VulkanBufferPageType type,
            const GpuUploadPayload& bytes,
            VkDeviceSize alignment) {
            if (!bytes.valid()) return true;
            slot.allocation =
                page_pool_->allocate(type, bytes.size, alignment, error);
            if (!slot.allocation) return false;
            upload_activity_->allocation_added(slot.allocation->range.size);
            range = slot.allocation->range;
            return true;
        };
    const auto rollback_allocations = [&]() {
        for (ChunkResource::Slot* slot : {
                 &resource.upgrade_vertex,
                 &resource.upgrade_index,
                 &resource.upgrade_meshlet,
                 &resource.upgrade_meshlet_vertex_remap,
                 &resource.upgrade_meshlet_primitive}) {
            if (slot->allocation && page_pool_->release(slot->allocation->handle))
                upload_activity_->allocation_removed(slot->allocation->range.size);
            *slot = {};
        }
        resource.upgrade_vertex_range = {};
        resource.upgrade_index_range = {};
        resource.upgrade_meshlet_range = {};
        resource.upgrade_meshlet_vertex_remap_range = {};
        resource.upgrade_meshlet_primitive_range = {};
    };
    if (!allocate(
            resource.upgrade_vertex,
            resource.upgrade_vertex_range,
            VulkanBufferPageType::Vertex,
            resource.full_vertex_bytes, alignof(Vertex)) ||
        !allocate(
            resource.upgrade_index,
            resource.upgrade_index_range,
            VulkanBufferPageType::Index,
            resource.full_index_bytes, alignof(uint32_t)) ||
        !allocate(
            resource.upgrade_meshlet,
            resource.upgrade_meshlet_range,
            VulkanBufferPageType::Meshlet,
            resource.full_meshlet_bytes, 16) ||
        !allocate(
            resource.upgrade_meshlet_vertex_remap,
            resource.upgrade_meshlet_vertex_remap_range,
            VulkanBufferPageType::Meshlet,
            resource.full_meshlet_vertex_remap_bytes,
            alignof(uint32_t)) ||
        !allocate(
            resource.upgrade_meshlet_primitive,
            resource.upgrade_meshlet_primitive_range,
            VulkanBufferPageType::Meshlet,
            resource.full_meshlet_primitive_bytes, 1)) {
        rollback_allocations();
        set_error(error, "Cannot allocate full-detail Chunk ranges");
        return false;
    }
    const auto enqueue =
        [&](ChunkResource::Slot& slot,
            const GpuUploadPayload& bytes,
            const std::string& suffix) {
            if (!slot.allocation) return true;
            if (!page_pool_->add_pending_upload(
                    slot.allocation->handle.page_id))
                return false;
            slot.pending_accounted = false;
            slot.upload = upload_queue.enqueue(
                slot.allocation->range.buffer,
                bytes,
                name_ + " chunk " + std::to_string(chunk_index) +
                    " full " + suffix,
                chunk_resources_[chunk_index],
                slot.allocation->range.offset);
            upload_activity_->track(slot.upload,weak_from_this().lock());
            return slot.upload && !slot.upload->failed;
        };
    if (!enqueue(
            resource.upgrade_vertex,
            resource.full_vertex_bytes, "vertices") ||
        !enqueue(
            resource.upgrade_index,
            resource.full_index_bytes, "indices") ||
        !enqueue(
            resource.upgrade_meshlet,
            resource.full_meshlet_bytes, "meshlets") ||
        !enqueue(
            resource.upgrade_meshlet_vertex_remap,
            resource.full_meshlet_vertex_remap_bytes,
            "meshlet-remap") ||
        !enqueue(
            resource.upgrade_meshlet_primitive,
            resource.full_meshlet_primitive_bytes,
            "meshlet-primitives")) {
        resource.upgrade_started = true;
        set_error(error, "Cannot queue full-detail Chunk upload");
        return false;
    }
    resource.upgrade_started = true;
    return true;
}

void GpuMesh::update_chunk_detail_upgrade(size_t chunk_index) const {
    if (!page_pool_ || chunk_index >= chunk_resources_.size() ||
        chunk_index >= chunks_.size())
        return;
    ChunkResource& resource = *chunk_resources_[chunk_index];
    if (!resource.upgrade_started || resource.upgrade_complete)
        return;
    bool complete = true;
    bool failed = false;
    const auto poll = [&](ChunkResource::Slot& slot) {
        if (!slot.allocation) return;
        if (!slot.upload || !slot.upload->complete) {
            complete = false;
            return;
        }
        failed |= slot.upload->failed;
        if (!slot.pending_accounted) {
            page_pool_->complete_pending_upload(
                slot.allocation->handle.page_id);
            slot.pending_accounted = true;
        }
    };
    poll(resource.upgrade_vertex);
    poll(resource.upgrade_index);
    poll(resource.upgrade_meshlet);
    poll(resource.upgrade_meshlet_vertex_remap);
    poll(resource.upgrade_meshlet_primitive);
    if (!complete) return;
    if (failed) {
        resource.upgrade_complete = true;
        return;
    }
    const auto retire = [&](ChunkResource::Slot& slot) {
        if (slot.allocation)
            resource.retired_slots.push_back(std::move(slot));
        slot = {};
    };
    retire(resource.vertex);
    retire(resource.index);
    retire(resource.meshlet);
    retire(resource.meshlet_vertex_remap);
    retire(resource.meshlet_primitive);
    // std::optional's move leaves the source engaged. Clear transferred slots
    // explicitly so old upgrade records cannot masquerade as duplicate owners.
    resource.vertex = std::exchange(resource.upgrade_vertex,{});
    resource.index = std::exchange(resource.upgrade_index,{});
    resource.meshlet = std::exchange(resource.upgrade_meshlet,{});
    resource.meshlet_vertex_remap =
        std::exchange(resource.upgrade_meshlet_vertex_remap,{});
    resource.meshlet_primitive =
        std::exchange(resource.upgrade_meshlet_primitive,{});
    GpuMeshChunk full = resource.full_chunk;
    full.vertex_range = resource.upgrade_vertex_range;
    full.index_range = resource.upgrade_index_range;
    full.meshlet_range = resource.upgrade_meshlet_range;
    full.meshlet_vertex_remap_range =
        resource.upgrade_meshlet_vertex_remap_range;
    full.meshlet_primitive_range =
        resource.upgrade_meshlet_primitive_range;
    full.residency = GpuMeshChunk::ResidencyState::Resident;
    chunks_[chunk_index] = std::move(full);
    resource.vertex_bytes = resource.full_vertex_bytes;
    resource.index_bytes = resource.full_index_bytes;
    resource.meshlet_bytes = resource.full_meshlet_bytes;
    resource.meshlet_vertex_remap_bytes =
        resource.full_meshlet_vertex_remap_bytes;
    resource.meshlet_primitive_bytes =
        resource.full_meshlet_primitive_bytes;
    resource.staged_outline = false;
    resource.upgrade_complete = true;
    // Promotion replaces LOD descriptors without replacing the GpuMesh identity.
    gpu_mesh_topology_epoch.fetch_add(1, std::memory_order_relaxed);
}

uint32_t GpuMesh::request_full_detail(
    uint32_t chunk_budget,
    GpuUploadQueue& upload_queue,
    std::string* error) {
    uint32_t started = 0;
    uint32_t in_flight = 0;
    for (size_t index = 0; index < chunk_resources_.size(); ++index)
        update_chunk_detail_upgrade(index);
    for (const auto& resource : chunk_resources_) {
        if (resource->upgrade_started &&
            !resource->upgrade_complete)
            ++in_flight;
    }
    if (in_flight >= chunk_budget) return 0;
    const uint32_t available_budget = chunk_budget - in_flight;
    for (size_t index = 0;
         index < chunk_resources_.size() &&
             started < available_budget;
         ++index) {
        ChunkResource& resource = *chunk_resources_[index];
        if (!resource.staged_outline || resource.upgrade_started)
            continue;
        if (begin_chunk_detail_upgrade(index, upload_queue, error))
            ++started;
        else if (error && !error->empty())
            break;
    }
    if (full_detail_ready()) staged_outline_ = false;
    return started;
}

bool GpuMesh::full_detail_ready() const {
    for (size_t index = 0; index < chunk_resources_.size(); ++index) {
        update_chunk_detail_upgrade(index);
        if (chunk_resources_[index]->staged_outline)
            return false;
    }
    return true;
}

GpuMeshChunkReleaseResult GpuMesh::release_chunk_ranges(
    size_t chunk_index) {
    GpuMeshChunkReleaseResult result;
    if (!page_pool_ || chunk_index >= chunk_resources_.size() ||
        chunk_index >= chunks_.size()) return result;
    update_chunk_upload_state(chunk_index);
    ChunkResource& resource = *chunk_resources_[chunk_index];
    const auto release_slot =
        [&](ChunkResource::Slot& slot, GpuBufferRange& range) {
            if (!slot.allocation) return;
            if (slot.upload && !slot.upload->complete) return;
            // Failed chunks/upgrades need this too: their normal residency
            // poll may already have stopped after seeing the first failure.
            if (!slot.pending_accounted) {
                page_pool_->complete_pending_upload(slot.allocation->handle.page_id);
                slot.pending_accounted=true;
            }
            const uint64_t bytes = slot.allocation->range.size;
            if (!page_pool_->release(slot.allocation->handle)) return;
            upload_activity_->allocation_removed(bytes);
            ++result.range_count;
            result.bytes += bytes;
            slot = {};
            range = {};
        };
    GpuMeshChunk& chunk = chunks_[chunk_index];
    release_slot(resource.vertex, chunk.vertex_range);
    release_slot(resource.index, chunk.index_range);
    release_slot(resource.meshlet, chunk.meshlet_range);
    release_slot(
        resource.meshlet_vertex_remap,
        chunk.meshlet_vertex_remap_range);
    release_slot(
        resource.meshlet_primitive,
        chunk.meshlet_primitive_range);
    release_slot(
        resource.upgrade_vertex,
        resource.upgrade_vertex_range);
    release_slot(
        resource.upgrade_index,
        resource.upgrade_index_range);
    release_slot(
        resource.upgrade_meshlet,
        resource.upgrade_meshlet_range);
    release_slot(
        resource.upgrade_meshlet_vertex_remap,
        resource.upgrade_meshlet_vertex_remap_range);
    release_slot(
        resource.upgrade_meshlet_primitive,
        resource.upgrade_meshlet_primitive_range);
    for (ChunkResource::Slot& retired : resource.retired_slots) {
        GpuBufferRange ignored;
        release_slot(retired, ignored);
    }
    resource.retired_slots.clear();
    const bool has_allocations =
        resource.vertex.allocation ||
        resource.index.allocation ||
        resource.meshlet.allocation ||
        resource.meshlet_vertex_remap.allocation ||
        resource.meshlet_primitive.allocation;
    if (!has_allocations)
        chunk.residency = GpuMeshChunk::ResidencyState::Unloaded;
    return result;
}

uint32_t GpuMesh::chunk_allocation_count(size_t chunk_index) const {
    if (chunk_index >= chunk_resources_.size() ||
        !chunk_resources_[chunk_index])
        return 0;
    const ChunkResource& resource = *chunk_resources_[chunk_index];
    uint32_t result = 0;
    result += resource.vertex.allocation ? 1u : 0u;
    result += resource.index.allocation ? 1u : 0u;
    result += resource.meshlet.allocation ? 1u : 0u;
    result += resource.meshlet_vertex_remap.allocation ? 1u : 0u;
    result += resource.meshlet_primitive.allocation ? 1u : 0u;
    return result;
}

void GpuMesh::destroy() {
    skinned_ = false;
    // Empty -> uploaded metadata is also observable by a previously bound mesh.
    // Both upload entry points call destroy before installing their descriptors.
    gpu_mesh_topology_epoch.fetch_add(1, std::memory_order_relaxed);
    resource_identity_ = next_gpu_mesh_identity();
    for (size_t index = 0; index < chunk_resources_.size(); ++index)
        release_chunk_ranges(index);
    upload_activity_->allocation_removed(index_buffer_.size()+vertex_buffer_.size());
    index_buffer_.destroy();
    vertex_buffer_.destroy();
    source_handle_ = {};
    name_.clear();
    vertex_count_ = 0;
    index_count_ = 0;
    metadata_.reset();
    texcoord_set_count_ = 1;
    staged_outline_ = false;
    submeshes_.clear();
    chunks_.clear();
    chunk_resources_.clear();
    // Stale allocator handles can have been invalidated externally. These are
    // recorded bytes, not the allocator's used_bytes; no records survive destroy.
    upload_activity_->discard_allocation_records();
    vertex_upload_.reset();
    index_upload_.reset();
    page_pool_ = nullptr;
}

void GpuMesh::bind(VkCommandBuffer command_buffer) const {
    const VkBuffer vertex_buffer = vertex_buffer_.handle();
    const VkDeviceSize offset = 0;
    sentwin::core::diagnostics::count(sentwin::core::diagnostics::Counter::ModelVertexBind);
    vkCmdBindVertexBuffers(command_buffer, 0, 1, &vertex_buffer, &offset);
    sentwin::core::diagnostics::count(sentwin::core::diagnostics::Counter::ModelIndexBind);
    vkCmdBindIndexBuffer(
        command_buffer, index_buffer_.handle(), 0, VK_INDEX_TYPE_UINT32);
}

void GpuMesh::bind_chunk(
    VkCommandBuffer command_buffer,
    size_t chunk_index) const {
    if (!validate_chunk_ranges(chunk_index)) return;
    const GpuMeshChunk& chunk = chunks_[chunk_index];
    const VkBuffer vertex_buffer = chunk.vertex_range.buffer;
    const VkDeviceSize offset = chunk.vertex_range.offset;
    sentwin::core::diagnostics::count(sentwin::core::diagnostics::Counter::ModelVertexBind);
    vkCmdBindVertexBuffers(command_buffer, 0, 1, &vertex_buffer, &offset);
    sentwin::core::diagnostics::count(sentwin::core::diagnostics::Counter::ModelIndexBind);
    vkCmdBindIndexBuffer(
        command_buffer,
        chunk.index_range.buffer,
        chunk.index_range.offset,
        VK_INDEX_TYPE_UINT32);
}

void GpuMesh::draw(VkCommandBuffer command_buffer) const {
    sentwin::core::diagnostics::count(sentwin::core::diagnostics::Counter::ModelDrawCalls);
    vkCmdDrawIndexed(command_buffer, index_count_, 1, 0, 0, 0);
}

void GpuMesh::draw_submesh(
    VkCommandBuffer command_buffer,
    size_t submesh_index) const {
    if (submesh_index >= submeshes_.size()) return;
    const GpuSubMesh& submesh = submeshes_[submesh_index];
    sentwin::core::diagnostics::count(sentwin::core::diagnostics::Counter::ModelDrawCalls);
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
    sentwin::core::diagnostics::count(sentwin::core::diagnostics::Counter::ModelDrawCalls);
    vkCmdDrawIndexed(
        command_buffer,
        lod_level == 0
            ? chunk.index_count
            : (lod ? lod->index_count : chunk.index_count),
        1,
        lod_level == 0
            ? chunk.first_index
            : (lod ? lod->first_index : chunk.first_index),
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
    sentwin::core::diagnostics::count(sentwin::core::diagnostics::Counter::ModelDrawCalls);
    vkCmdDrawIndexed(
        command_buffer,
        lod_level == 0
            ? chunk.index_count
            : (lod ? lod->index_count : chunk.index_count),
        instance_count,
        lod_level == 0
            ? chunk.first_index
            : (lod ? lod->first_index : chunk.first_index),
        0,
        first_instance);
}

bool GpuMesh::valid() const {
    if (!chunk_resources_.empty()) {
        return source_handle_.valid() &&
            vertex_count_ > 0 && index_count_ > 0 &&
            upload_complete() && !upload_failed();
    }
    const bool has_storage = !chunk_resources_.empty() ||
        (vertex_buffer_.valid() && index_buffer_.valid());
    return source_handle_.valid() && has_storage &&
        vertex_count_ > 0 && index_count_ > 0 &&
        upload_complete() && !upload_failed();
}

GpuMeshDiagnosticSnapshot GpuMesh::diagnostic_snapshot() const {
    GpuMeshDiagnosticSnapshot result;
    const auto ticket=[&](const std::shared_ptr<GpuUploadTicket>& t) {
        if(!t)return;
        result.incomplete_tickets+=!t->complete;
        result.failed_tickets+=t->failed && !t->cancelled;
        result.cancelled_tickets+=t->cancelled;
    };
    const auto slot=[&](const ChunkResource::Slot& s) {
        if(s.allocation)result.recorded_allocation_bytes+=s.allocation->range.size;
        ticket(s.upload);
    };
    for(const auto& c:chunks_) {
        switch(c.residency) {
        case GpuMeshChunk::ResidencyState::Unloaded:++result.unloaded_chunks;break;
        case GpuMeshChunk::ResidencyState::Uploading:++result.uploading_chunks;break;
        case GpuMeshChunk::ResidencyState::Resident:++result.resident_chunks;break;
        case GpuMeshChunk::ResidencyState::Failed:++result.failed_chunks;break;
        }
    }
    for(const auto& c:chunk_resources_) {
        for(const auto* s:{&c->vertex,&c->index,&c->meshlet,&c->meshlet_vertex_remap,&c->meshlet_primitive,
                &c->upgrade_vertex,&c->upgrade_index,&c->upgrade_meshlet,&c->upgrade_meshlet_vertex_remap,&c->upgrade_meshlet_primitive})slot(*s);
        for(const auto& s:c->retired_slots)slot(s);
    }
    ticket(vertex_upload_);ticket(index_upload_);
    result.recorded_allocation_bytes+=vertex_buffer_.size()+index_buffer_.size();
    return result;
}

bool GpuMesh::upload_complete() const {
    namespace fd = sentwin::core::diagnostics;
    fd::count(fd::Counter::MeshUploadCompleteCalls);
    if (!chunk_resources_.empty()) {
        for (size_t index = 0; index < chunk_resources_.size(); ++index) {
            fd::count(fd::Counter::MeshUploadChunkVisit);
            update_chunk_upload_state(index);
            if (chunks_[index].residency !=
                GpuMeshChunk::ResidencyState::Resident) return false;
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
    for (size_t index = 0; index < chunk_resources_.size(); ++index) {
        update_chunk_upload_state(index);
        if (chunks_[index].residency ==
            GpuMeshChunk::ResidencyState::Failed) return true;
    }
    return (vertex_upload_ && vertex_upload_->failed) ||
        (index_upload_ && index_upload_->failed);
}

std::string GpuMesh::upload_error() const {
    for (const auto& resource : chunk_resources_) {
        for (const ChunkResource::Slot* slot : {
                 &resource->vertex,
                 &resource->index,
                 &resource->meshlet,
                 &resource->meshlet_vertex_remap,
                 &resource->meshlet_primitive}) {
            if (slot->upload && slot->upload->failed)
                return slot->upload->error;
        }
    }
    if (vertex_upload_ && vertex_upload_->failed) {
        return vertex_upload_->error;
    }
    if (index_upload_ && index_upload_->failed) {
        return index_upload_->error;
    }
    return {};
}

bool GpuMesh::validate_chunk_ranges(
    size_t chunk_index,
    std::string* error) const {
    namespace fd = sentwin::core::diagnostics;
    fd::Scope range_profile(fd::Stage::ResidencyRange, fd::residency_details);
    if (!page_pool_ || chunk_index >= chunks_.size() ||
        chunk_index >= chunk_resources_.size()) {
        set_error(error, "GpuMesh Chunk Range index is invalid");
        return false;
    }
    const GpuMeshChunk& chunk = chunks_[chunk_index];
    const ChunkResource& resource = *chunk_resources_[chunk_index];
    const std::array slots{&resource.vertex, &resource.index, &resource.meshlet,
        &resource.meshlet_vertex_remap, &resource.meshlet_primitive};
    const std::array ranges{&chunk.vertex_range, &chunk.index_range, &chunk.meshlet_range,
        &chunk.meshlet_vertex_remap_range, &chunk.meshlet_primitive_range};
    constexpr std::array labels{"Vertex", "Index", "Meshlet", "MeshletVertexRemap", "MeshletPrimitive"};
    std::array<GpuAllocationValidation, 5> queries;
    std::array<const char*, 5> query_labels;
    size_t count = 0;
    for (size_t i = 0; i < slots.size(); ++i) {
        if (!slots[i]->allocation) {
            if (ranges[i]->valid()) {
                set_error(error, std::string("GpuMesh Chunk ") + labels[i] + " has no allocation");
                return false;
            }
            continue;
        }
        queries[count] = {slots[i]->allocation->handle, *ranges[i]};
        query_labels[count++] = labels[i];
    }
    const size_t invalid = page_pool_->validate_allocations(std::span(queries.data(), count));
    if (fd::residency_details)
        fd::count(fd::Counter::ResidencyRangeChecks, invalid < count ? invalid + 1 : count);
    if (invalid < count) {
        set_error(error, std::string("GpuMesh Chunk ") + query_labels[invalid] +
            " Range is stale or out of bounds");
        return false;
    }
    return true;
}

bool GpuMesh::set_chunk_resident(
    size_t chunk_index,
    bool resident,
    VkPhysicalDevice physical_device,
    VkDevice device,
    GpuUploadQueue& upload_queue,
    std::string* error,
    GpuMeshChunkReleaseResult* release_result) {
    if (release_result) *release_result = {};
    if (chunk_index >= chunk_resources_.size()) {
        set_error(error, "GpuMesh Chunk index is out of range");
        return false;
    }
    ChunkResource& resource = *chunk_resources_[chunk_index];
    resource.desired_resident = resident;
    if (!resident) {
        update_chunk_upload_state(chunk_index);
        if (chunks_[chunk_index].residency ==
            GpuMeshChunk::ResidencyState::Uploading) {
            return true;
        }
        const bool has_allocations =
            resource.vertex.allocation ||
            resource.index.allocation ||
            resource.meshlet.allocation ||
            resource.meshlet_vertex_remap.allocation ||
            resource.meshlet_primitive.allocation;
        const bool has_pending_upload =
            (resource.vertex.upload &&
             !resource.vertex.upload->complete) ||
            (resource.index.upload &&
             !resource.index.upload->complete) ||
            (resource.meshlet.upload &&
             !resource.meshlet.upload->complete) ||
            (resource.meshlet_vertex_remap.upload &&
             !resource.meshlet_vertex_remap.upload->complete) ||
            (resource.meshlet_primitive.upload &&
             !resource.meshlet_primitive.upload->complete);
        if (chunks_[chunk_index].residency ==
                GpuMeshChunk::ResidencyState::Unloaded &&
            !has_allocations && !has_pending_upload) {
            return true;
        }
        const GpuMeshChunkReleaseResult released =
            release_chunk_ranges(chunk_index);
        if (release_result) *release_result = released;
        if (released.released_anything()) {
            SENTWIN_TRACE(
                "Chunk Page ranges released: mesh='{}' chunk={} "
                "ranges={} bytes={}",
                name_,
                chunk_index,
                released.range_count,
                released.bytes);
        }
        return true;
    }
    update_chunk_upload_state(chunk_index);
    if (chunks_[chunk_index].residency ==
            GpuMeshChunk::ResidencyState::Resident)
        return true;
    if (chunks_[chunk_index].residency ==
            GpuMeshChunk::ResidencyState::Uploading)
        return true;
    (void)physical_device;
    (void)device;
    if (!allocate_and_upload_chunk(chunk_index, upload_queue, error))
        return false;
    SENTWIN_TRACE(
        "Chunk load queued: mesh='{}' chunk={} bytes={}",
        name_,
        chunk_index,
        chunk_gpu_bytes(chunk_index));
    return true;
}

bool GpuMesh::chunk_resident(size_t chunk_index) const {
    namespace fd = sentwin::core::diagnostics;
    if (chunk_index >= chunk_resources_.size()) return false;
    fd::Scope state_profile(fd::Stage::ResidencyState, fd::residency_details);
    const auto before = chunks_[chunk_index].residency;
    if (fd::residency_details) {
        using State = GpuMeshChunk::ResidencyState;
        switch (before) {
        case State::Resident: fd::count(fd::Counter::ResidencyResidentVisit); break;
        case State::Uploading: fd::count(fd::Counter::ResidencyPendingVisit); break;
        case State::Failed: fd::count(fd::Counter::ResidencyFailedVisit); break;
        default: fd::count(fd::Counter::ResidencyUnloadedVisit); break;
        }
    }
    update_chunk_upload_state(chunk_index);
    if (fd::residency_details && before != chunks_[chunk_index].residency)
        fd::count(fd::Counter::ResidencyStateChanges);
    state_profile.finish();
    const ChunkResource& resource = *chunk_resources_[chunk_index];
    return resource.desired_resident &&
        chunks_[chunk_index].residency ==
            GpuMeshChunk::ResidencyState::Resident &&
        validate_chunk_ranges(chunk_index);
}

bool GpuMesh::lod_resident(
    size_t chunk_index,
    size_t lod_level) const {
    return chunk_index < chunks_.size() &&
        lod_level < chunks_[chunk_index].lods.size() &&
        chunk_resident(chunk_index);
}

GpuMeshChunkLodState GpuMesh::chunk_lod_state(size_t chunk_index) const {
    if (chunk_index >= chunks_.size()) return {};
    const bool resident = chunk_resident(chunk_index); // polls and validates now
    return {chunks_[chunk_index].lods.size(), resident,
        chunks_[chunk_index].residency == GpuMeshChunk::ResidencyState::Failed};
}

bool GpuMesh::lod_failed(
    size_t chunk_index,
    size_t lod_level) const {
    if (chunk_index >= chunks_.size() ||
        lod_level >= chunks_[chunk_index].lods.size())
        return true;
    update_chunk_upload_state(chunk_index);
    return chunks_[chunk_index].residency ==
        GpuMeshChunk::ResidencyState::Failed;
}

uint64_t GpuMesh::chunk_gpu_bytes(size_t chunk_index) const {
    if (chunk_index >= chunk_resources_.size()) return 0;
    const ChunkResource& resource = *chunk_resources_[chunk_index];
    return resource.vertex_bytes.size + resource.index_bytes.size +
        resource.meshlet_bytes.size +
        resource.meshlet_vertex_remap_bytes.size +
        resource.meshlet_primitive_bytes.size;
}

uint64_t GpuMesh::complete_gpu_payload_bytes() const {
    if (chunk_resources_.empty())
        return static_cast<uint64_t>(vertex_count_) * sizeof(Vertex) +
            static_cast<uint64_t>(index_count_) * sizeof(uint32_t);
    uint64_t total = 0;
    for (const auto& resource : chunk_resources_) {
        if (resource->staged_outline) {
            total += resource->full_vertex_bytes.size;
            total += resource->full_index_bytes.size;
            total += resource->full_meshlet_bytes.size;
            total += resource->full_meshlet_vertex_remap_bytes.size;
            total += resource->full_meshlet_primitive_bytes.size;
        } else {
            total += resource->vertex_bytes.size;
            total += resource->index_bytes.size;
            total += resource->meshlet_bytes.size;
            total += resource->meshlet_vertex_remap_bytes.size;
            total += resource->meshlet_primitive_bytes.size;
        }
    }
    return total;
}

std::unique_ptr<GpuMesh> GpuMeshUploader::upload(
    VkPhysicalDevice physical_device,
    VkDevice device,
    VkCommandPool command_pool,
    VkQueue transfer_queue,
    const sentwin::assets::MeshAsset& cpu_mesh,
    std::string* error) {
    auto mesh = std::make_unique<GpuMesh>();
    if (!mesh->upload(
            physical_device, device, command_pool, transfer_queue,
            cpu_mesh, error)) {
        return nullptr;
    }
    return mesh;
}

} // namespace sentwin::rhi::vulkan

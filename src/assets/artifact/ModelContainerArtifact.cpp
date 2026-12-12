#include "ModelContainerArtifact.h"
#include "../model/AnimationAsset.h"

#include <glm/gtc/quaternion.hpp>
#include <unordered_set>

#include "ArtifactHeader.h"
#include "../../core/Utf8Path.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <chrono>
#include <fstream>
#include <limits>
#include <nlohmann/json.hpp>
#include <unordered_map>

namespace sentwin::assets {
namespace {

using json = nlohmann::json;
constexpr uint32_t kContainerMetadataChecksum = 1u;

void fail(std::string* error, std::string message) {
    if (error) *error = std::move(message);
}

uint32_t crc32(const uint8_t* data, size_t size) {
    static constexpr auto table = [] {
        std::array<uint32_t, 256> values{};
        for (uint32_t i = 0; i < values.size(); ++i) {
            uint32_t value = i;
            for (int bit = 0; bit < 8; ++bit)
                value = (value >> 1) ^ (0xedb88320u & (0u - (value & 1u)));
            values[i] = value;
        }
        return values;
    }();
    uint32_t result = 0xffffffffu;
    for (size_t i = 0; i < size; ++i)
        result = (result >> 8) ^ table[(result ^ data[i]) & 0xffu];
    return ~result;
}

uint64_t align_up(uint64_t value, uint32_t alignment) {
    return (value + alignment - 1) &
        ~static_cast<uint64_t>(alignment - 1);
}

template<typename T>
void append_raw(std::vector<uint8_t>& bytes, const std::vector<T>& values) {
    if (values.empty()) return;
    const auto* begin = reinterpret_cast<const uint8_t*>(values.data());
    bytes.insert(bytes.end(), begin, begin + values.size() * sizeof(T));
}

template<typename T>
void append_value(std::vector<uint8_t>& bytes, const T& value) {
    const auto* begin = reinterpret_cast<const uint8_t*>(&value);
    bytes.insert(bytes.end(), begin, begin + sizeof(T));
}

struct PackedMeshlet {
    uint32_t vertex_offset = 0;
    uint32_t vertex_count = 0;
    uint32_t primitive_offset = 0;
    uint32_t primitive_count = 0;
    glm::vec3 center{0.0f};
    float radius = 0.0f;
    glm::vec3 cone_apex{0.0f};
    glm::vec3 cone_axis{0.0f, 0.0f, 1.0f};
    float cone_cutoff = 1.0f;
};

struct PackedLodHeader {
    uint32_t chunk = 0;
    uint32_t level = 0;
    uint32_t first_index = 0;
    uint32_t index_count = 0;
    float geometric_error = 0.0f;
    uint32_t meshlet_count = 0;
    uint32_t remap_count = 0;
    uint32_t primitive_count = 0;
};

ModelContainerRange append_payload(
    std::vector<uint8_t>& payload,
    const std::vector<uint8_t>& bytes,
    uint64_t count) {
    const uint64_t offset = align_up(
        static_cast<uint64_t>(payload.size()),
        kModelContainerPayloadAlignment);
    payload.resize(static_cast<size_t>(offset), 0);
    ModelContainerRange range{offset,
        static_cast<uint64_t>(bytes.size()), count,
        kModelContainerPayloadAlignment,
        crc32(bytes.data(), bytes.size())};
    payload.insert(payload.end(), bytes.begin(), bytes.end());
    return range;
}

std::vector<uint8_t> encode_vertices(const MeshVertexStreams& streams) {
    std::vector<uint8_t> bytes;
    uint32_t mask = 0;
    if (!streams.positions.empty()) mask |= 1u;
    if (!streams.normals.empty()) mask |= 1u << 1;
    if (!streams.tangents.empty()) mask |= 1u << 2;
    if (!streams.texcoord0.empty()) mask |= 1u << 3;
    if (!streams.texcoord1.empty()) mask |= 1u << 4;
    if (!streams.colors0.empty()) mask |= 1u << 5;
    if (!streams.bone_indices.empty()) mask |= 1u << 6;
    if (!streams.bone_weights.empty()) mask |= 1u << 7;
    append_value(bytes, mask);
    append_value(bytes, static_cast<uint64_t>(streams.positions.size()));
    append_raw(bytes, streams.positions);
    append_raw(bytes, streams.normals);
    append_raw(bytes, streams.tangents);
    append_raw(bytes, streams.texcoord0);
    append_raw(bytes, streams.texcoord1);
    append_raw(bytes, streams.colors0);
    append_raw(bytes, streams.bone_indices);
    append_raw(bytes, streams.bone_weights);
    return bytes;
}

std::vector<uint8_t> encode_meshlets(const MeshAsset& mesh) {
    std::vector<uint8_t> bytes;
    uint64_t lod_count = 0;
    for (const auto& chunk : mesh.chunks) lod_count += chunk.lods.size();
    append_value(bytes, lod_count);
    for (size_t chunk_index = 0; chunk_index < mesh.chunks.size();
         ++chunk_index) {
        const auto& chunk = mesh.chunks[chunk_index];
        for (const auto& lod : chunk.lods) {
            append_value(bytes, PackedLodHeader{
                static_cast<uint32_t>(chunk_index), lod.level,
                lod.first_index, lod.index_count, lod.geometric_error,
                static_cast<uint32_t>(lod.meshlets.size()),
                static_cast<uint32_t>(lod.meshlet_vertices.size()),
                static_cast<uint32_t>(lod.meshlet_primitives.size())});
            for (const auto& source : lod.meshlets) {
                append_value(bytes, PackedMeshlet{source.vertex_offset,
                    source.vertex_count, source.primitive_offset,
                    source.primitive_count, source.center, source.radius,
                    source.cone_apex, source.cone_axis,
                    source.cone_cutoff});
            }
            append_raw(bytes, lod.meshlet_vertices);
            append_raw(bytes, lod.meshlet_primitives);
        }
    }
    return bytes;
}

void append_string(std::vector<uint8_t>& bytes, const std::string& value) {
    const uint32_t size = static_cast<uint32_t>(value.size());
    const auto* size_bytes = reinterpret_cast<const uint8_t*>(&size);
    bytes.insert(bytes.end(), size_bytes, size_bytes + sizeof(size));
    bytes.insert(bytes.end(), value.begin(), value.end());
}

json range_json(const ModelContainerRange& range) {
    return {{"offset", range.offset}, {"size", range.size},
        {"count", range.count}, {"alignment", range.alignment},
        {"checksum", range.checksum}};
}

ModelContainerRange read_range(const json& value) {
    return {value.at("offset").get<uint64_t>(),
        value.at("size").get<uint64_t>(),
        value.at("count").get<uint64_t>(),
        value.at("alignment").get<uint32_t>(),
        value.at("checksum").get<uint32_t>()};
}

json bounds_json(const Aabb& bounds) {
    return {{"valid", bounds.valid()},
        {"min", {bounds.min.x, bounds.min.y, bounds.min.z}},
        {"max", {bounds.max.x, bounds.max.y, bounds.max.z}}};
}

Aabb read_bounds(const json& value) {
    Aabb result;
    if (!value.value("valid", false)) return result;
    const auto minimum = value.at("min");
    const auto maximum = value.at("max");
    result.min = {minimum[0].get<float>(), minimum[1].get<float>(),
        minimum[2].get<float>()};
    result.max = {maximum[0].get<float>(), maximum[1].get<float>(),
        maximum[2].get<float>()};
    return result;
}

json matrix_json(const glm::mat4& matrix) {
    json result = json::array();
    for (uint32_t column = 0; column < 4; ++column)
        for (uint32_t row = 0; row < 4; ++row)
            result.push_back(matrix[column][row]);
    return result;
}

glm::mat4 read_matrix(const json& value) {
    if (!value.is_array() || value.size() != 16)
        throw std::runtime_error("Model Container matrix is invalid");
    glm::mat4 result(1.0f);
    for (uint32_t column = 0; column < 4; ++column)
        for (uint32_t row = 0; row < 4; ++row)
            result[column][row] = value[column * 4 + row].get<float>();
    return result;
}

bool valid_range(
    const ModelContainerRange& range,
    uint64_t file_size,
    const char* label,
    std::string* error) {
    if (range.size == 0) return true;
    if (range.alignment == 0 ||
        (range.alignment & (range.alignment - 1)) != 0 ||
        range.offset % range.alignment != 0 ||
        range.offset > file_size || range.size > file_size - range.offset) {
        fail(error, std::string("Model Container ") + label +
            " range is invalid");
        return false;
    }
    return true;
}

json index_json(const ModelContainerIndex& index) {
    const auto handles_json = [](const std::vector<AssetHandle>& handles) {
        json values = json::array();
        for (const auto& handle : handles) values.push_back(handle.uuid);
        return values;
    };
    json nodes = json::array();
    for (const auto& node : index.nodes) {
        nodes.push_back({{"name", node.name},
            {"sourceNodePath", node.source_node_path},
            {"parent", node.parent_index},
            {"transform", matrix_json(node.local_transform)},
            {"localBounds", bounds_json(node.local_bounds)},
            {"hierarchyBounds", bounds_json(node.hierarchy_bounds)},
            {"meshes", node.mesh_indices}});
    }
    json meshes = json::array();
    for (const auto& mesh : index.meshes) {
        json submeshes = json::array();
        for (const auto& submesh : mesh.submeshes) {
            submeshes.push_back({{"firstIndex", submesh.first_index},
                {"indexCount", submesh.index_count},
                {"baseVertex", submesh.base_vertex},
                {"material", submesh.material_ref.uuid},
                {"bounds", bounds_json(submesh.bounds)}});
        }
        meshes.push_back({{"uuid", mesh.mesh_ref.uuid}, {"name", mesh.name},
            {"topology", static_cast<uint8_t>(mesh.topology)},
            {"gpuLayoutVersion", mesh.gpu_layout_version},
            {"firstChunk", mesh.first_chunk},
            {"chunkCount", mesh.chunk_count},
            {"bounds", bounds_json(mesh.bounds)},
            {"submeshes", std::move(submeshes)},
            {"vertex", range_json(mesh.vertex_payload)},
            {"index", range_json(mesh.index_payload)},
            {"lod", range_json(mesh.lod_payload)},
            {"meshlet", range_json(mesh.meshlet_payload)}});
        if (mesh.skinned) meshes.back()["skinned"] = true;
    }
    json chunks = json::array();
    for (const auto& chunk : index.chunks) {
        const auto convert = [](const MeshChunkPayloadRange& range) {
            return range_json({range.offset, range.size, range.count,
                range.alignment, range.checksum});
        };
        chunks.push_back({{"mesh", chunk.mesh_index},
            {"chunk", chunk.chunk_index},
            {"firstIndex", chunk.first_index},
            {"indexCount", chunk.index_count},
            {"submesh", chunk.submesh_index},
            {"uniqueVertexCount", chunk.unique_vertex_count},
            {"material", chunk.material_ref.uuid},
            {"bounds", bounds_json(chunk.bounds)},
            {"vertex", convert(chunk.payload_ranges.vertex)},
            {"index", convert(chunk.payload_ranges.index)},
            {"lod", convert(chunk.payload_ranges.lod)},
            {"meshlet", convert(chunk.payload_ranges.meshlet)},
            {"meshletVertexRemap", convert(
                chunk.payload_ranges.meshlet_vertex_remap)},
            {"meshletPrimitive", convert(
                chunk.payload_ranges.meshlet_primitive)}});
    }
    json value{{"modelUuid", index.model_ref.uuid}, {"name", index.name},
        {"sourcePath", sentwin::core::path_to_utf8(index.source_path)},
        {"rootNode", index.root_node},
        {"materialRefs", handles_json(index.material_refs)},
        {"useImportedMaterials", index.use_imported_materials}, {"materialRemaps", index.material_remaps},
        {"skeletonRef", index.skeleton_ref.uuid},
        {"animationRefs", handles_json(index.animation_refs)},
        {"bounds", bounds_json(index.bounds)},
        {"indexVersion", index.header.index_version},
        {"nodes", std::move(nodes)}, {"meshes", std::move(meshes)},
        {"chunks", std::move(chunks)}};
    if (index.header.index_version >= 3)
        value["prefab"] = {{"uuid", index.prefab.uuid},
            {"nodeIds", index.prefab.node_ids}, {"meshSlots", index.prefab.mesh_slots},
            {"diagnostic", index.prefab.diagnostic}};
    return value;
}

} // namespace

bool model_prefab_local_transform(
    const glm::mat4& matrix, glm::vec3& position, glm::quat& rotation,
    glm::vec3& scale) {
    for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 4; ++row)
            if (!std::isfinite(matrix[column][row])) return false;
    if (matrix[0].w != 0 || matrix[1].w != 0 ||
        matrix[2].w != 0 || matrix[3].w != 1) return false;
    position = glm::vec3(matrix[3]);
    glm::mat3 basis(matrix);
    for (int i = 0; i < 3; ++i) {
        scale[i] = glm::length(basis[i]);
        if (!std::isfinite(scale[i]) || scale[i] < 1e-7f) return false;
        basis[i] /= scale[i];
    }
    if (glm::determinant(basis) < 0) {
        basis[0] = -basis[0];
        scale[0] = -scale[0];
    }
    rotation = glm::normalize(glm::quat_cast(basis));
    const auto reconstructed = glm::mat3_cast(rotation);
    for (int i = 0; i < 3; ++i)
        if (!(glm::length(reconstructed[i] - basis[i]) <= 2e-6f)) return false;
    return true;
}

bool ModelContainerIndex::validate(
    uint64_t file_size,
    std::string* error) const {
    if (!model_ref.valid() || root_node >= nodes.size()) {
        fail(error, "Model Container identity or root node is invalid");
        return false;
    }
    if (header.index_version < 1 || header.index_version > kModelContainerIndexVersion ||
        header.node_count != nodes.size() ||
        header.mesh_count != meshes.size() ||
        header.chunk_count != chunks.size()) {
        fail(error, "Model Container Header count or version is invalid");
        return false;
    }
    for (size_t node_index = 0; node_index < nodes.size(); ++node_index) {
        const auto& node = nodes[node_index];
        if (node.parent_index != kInvalidModelNodeIndex &&
            node.parent_index >= nodes.size()) {
            fail(error, "Model Container Node parent is out of range");
            return false;
        }
        if (std::any_of(node.mesh_indices.begin(), node.mesh_indices.end(),
                [&](uint32_t mesh) { return mesh >= meshes.size(); })) {
            fail(error, "Model Container Node Mesh index is out of range");
            return false;
        }
    }
    for (size_t mesh_index = 0; mesh_index < meshes.size(); ++mesh_index) {
        const auto& mesh = meshes[mesh_index];
        if (mesh.skinned && (header.index_version < 4 || !skeleton_ref.valid() || prefab.uuid.empty() || mesh.chunk_count)) {
            fail(error, "Skinned mesh requires a versioned Skeleton binding and unchunked geometry");
            return false;
        }
        if (!mesh.mesh_ref.valid() || mesh.first_chunk > chunks.size() ||
            mesh.chunk_count > chunks.size() - mesh.first_chunk) {
            fail(error, "Model Container Mesh Chunk range is invalid");
            return false;
        }
        for (uint32_t offset = 0; offset < mesh.chunk_count; ++offset) {
            if (chunks[mesh.first_chunk + offset].mesh_index != mesh_index) {
                fail(error, "Model Container Chunk ownership is invalid");
                return false;
            }
        }
    }
    if (!prefab.uuid.empty()) {
        const auto valid_id = [](const std::string& id) {
            return !id.empty() && id.size() <= 256 &&
                std::ranges::none_of(id, [](unsigned char ch) {
                    return std::iscntrl(ch) || std::isspace(ch) || ch == '/' || ch == '\\';
                });
        };
        const auto invalid = [&](std::string message) {
            fail(error, "Invalid model Prefab: " + std::move(message));
            return false;
        };
        if (header.index_version < 3 || !valid_id(prefab.uuid) ||
            prefab.uuid == model_ref.uuid || prefab.node_ids.size() != nodes.size() ||
            prefab.mesh_slots.size() != meshes.size() ||
            (!animation_refs.empty() && (!skeleton_ref.valid() || animation_refs.size() > kModelClipLimit)) ||
            (skeleton_ref.valid() && (header.index_version < 4 ||
                !std::ranges::any_of(meshes, &ModelContainerMeshEntry::skinned))))
            return invalid("identity, table size, or rig eligibility");
        std::unordered_set<std::string> ids{prefab.uuid, model_ref.uuid};
        if (skeleton_ref.valid() && (!valid_id(skeleton_ref.uuid) || !ids.insert(skeleton_ref.uuid).second))
            return invalid("duplicate or invalid Skeleton identity");
        for (const auto& clip : animation_refs)
            if (!valid_id(clip.uuid) || !ids.insert(clip.uuid).second)
                return invalid("duplicate or invalid Animation identity");
        for (const auto& material : material_refs)
            if (!valid_id(material.uuid) || !ids.insert(material.uuid).second)
                return invalid("duplicate or invalid material identity");
        for (size_t i = 0; i < nodes.size(); ++i) {
            const auto& id = prefab.node_ids[i];
            if (!valid_id(id) || !ids.insert(id).second)
                return invalid("duplicate or invalid node identity");
            const auto& node = nodes[i];
            // The importer's node table is preorder, with each parent before
            // its children. The order also determines contiguous sibling indices.
            if (i == root_node ? (i != 0 || node.parent_index != kInvalidModelNodeIndex)
                               : node.parent_index >= i)
                return invalid("node is disconnected or out of order");
            glm::vec3 position, scale;
            glm::quat rotation;
            if (!model_prefab_local_transform(node.local_transform, position, rotation, scale))
                return invalid("local transform cannot be represented at " + node.source_node_path);
            std::unordered_set<uint32_t> references;
            for (auto mesh : node.mesh_indices)
                if (!references.insert(mesh).second)
                    return invalid("duplicate mesh on " + node.source_node_path);
        }
        for (size_t i = 0; i < meshes.size(); ++i) {
            const auto& mesh = meshes[i];
            if (!valid_id(mesh.mesh_ref.uuid) || !ids.insert(mesh.mesh_ref.uuid).second ||
                mesh.submeshes.empty() || mesh.submeshes.size() != prefab.mesh_slots[i].size())
                return invalid("invalid MeshRenderer mesh or slot table");
            uint64_t expected_first_index = 0;
            for (size_t j = 0; j < mesh.submeshes.size(); ++j) {
                const auto& slot = prefab.mesh_slots[i][j];
                const auto& range = mesh.submeshes[j];
                if (!valid_id(slot) || !ids.insert(slot).second || !range.index_count ||
                    range.first_index != expected_first_index ||
                    !range.validate(mesh.index_payload.count, nullptr) ||
                    (range.material_ref.valid() && std::ranges::find(
                        material_refs, range.material_ref) == material_refs.end()))
                    return invalid("invalid MeshRenderer range, slot, or material");
                expected_first_index += range.index_count;
            }
            if (expected_first_index != mesh.index_payload.count)
                return invalid("MeshRenderer ranges do not cover the Mesh index buffer");
        }
    } else if (!prefab.node_ids.empty() || !prefab.mesh_slots.empty()) {
        fail(error, "Model Prefab identity is missing");
        return false;
    }
    return valid_range(header.node_table, file_size, "Node Table", error) &&
        valid_range(header.mesh_table, file_size, "Mesh Table", error) &&
        valid_range(header.chunk_table, file_size, "Chunk Table", error) &&
        valid_range(header.payload, file_size, "Payload", error);
}

bool ModelContainerPackage::validate(std::string* error) const {
    const auto payload = payload_bytes();
    if (!index.validate(
            kArtifactHeaderSizeV1 + index.header.payload.offset +
                index.header.payload.size,
            error)) return false;
    if (index.header.payload.size != payload.size()) {
        fail(error, "Model Container Payload size is inconsistent");
        return false;
    }
    if (!checksums_verified &&
        crc32(payload.data(), payload.size()) !=
            index.header.payload.checksum) {
        fail(error, "Model Container Payload checksum is invalid");
        return false;
    }
    const auto validate_mesh_range = [&](const ModelContainerRange& range,
        const char* label) {
        if (range.alignment != kModelContainerPayloadAlignment ||
            range.offset % range.alignment != 0 ||
            range.offset > payload.size() ||
            range.size > payload.size() - range.offset) {
            fail(error, std::string("Model Container Mesh ") + label +
                " range is invalid");
            return false;
        }
        if (!checksums_verified) {
          const uint32_t actual = crc32(payload.data() + range.offset,
              static_cast<size_t>(range.size));
          if (actual != range.checksum) {
            fail(error, std::string("Model Container Mesh ") + label +
                " checksum is invalid");
            return false;
          }
        }
        return true;
    };
    for (const auto& mesh : index.meshes) {
        if (!validate_mesh_range(mesh.vertex_payload, "Vertex") ||
            !validate_mesh_range(mesh.index_payload, "Index") ||
            !validate_mesh_range(mesh.lod_payload, "LOD") ||
            !validate_mesh_range(mesh.meshlet_payload, "Meshlet"))
            return false;
    }
    return true;
}

bool build_model_container_index(
    const ModelAsset& model,
    std::span<const std::shared_ptr<MeshAsset>> mesh_assets,
    ModelContainerIndex& index,
    std::string* error) {
    if (!model.validate(error)) return false;
    index = {};
    index.model_ref = model.handle;
    index.name = model.name;
    index.source_path = model.source_path;
    index.root_node = model.root_node;
    index.material_refs = model.material_refs;
    index.use_imported_materials = model.use_imported_materials;
    index.material_remaps = model.material_remaps;
    index.skeleton_ref = model.skeleton_ref;
    if (std::ranges::any_of(mesh_assets, [](const auto& mesh) { return mesh && mesh->skin_enabled; }))
        index.header.index_version = kModelContainerIndexVersion;
    index.animation_refs = model.animation_refs;
    index.bounds = model.bounds;
    std::unordered_map<std::string, uint32_t> mesh_indices;
    for (const auto& mesh : mesh_assets) {
        if (!mesh || !mesh->validate(error)) return false;
        if (!mesh_indices.emplace(mesh->handle.uuid,
                static_cast<uint32_t>(index.meshes.size())).second) {
            fail(error, "Model Container contains a duplicate Mesh UUID");
            return false;
        }
        ModelContainerMeshEntry entry;
        entry.mesh_ref = mesh->handle;
        entry.name = mesh->name;
        entry.topology = mesh->geometry.topology;
        entry.gpu_layout_version = mesh->gpu_layout_version;
        entry.first_chunk = static_cast<uint32_t>(index.chunks.size());
        entry.chunk_count = static_cast<uint32_t>(mesh->chunks.size());
        entry.skinned = mesh->skin_enabled;
        entry.bounds = mesh->bounds;
        entry.submeshes = mesh->submeshes;
        const uint32_t mesh_index = static_cast<uint32_t>(index.meshes.size());
        for (size_t chunk_index = 0; chunk_index < mesh->chunks.size();
             ++chunk_index) {
            const MeshChunk& source = mesh->chunks[chunk_index];
            index.chunks.push_back({mesh_index,
                static_cast<uint32_t>(chunk_index), source.first_index,
                source.index_count, source.submesh_index,
                source.unique_vertex_count, source.material_ref,
                source.bounds, {}});
        }
        index.meshes.push_back(std::move(entry));
    }
    index.nodes.reserve(model.nodes.size());
    for (const ModelNode& source : model.nodes) {
        ModelContainerNodeEntry node;
        node.name = source.name;
        node.source_node_path = source.source_node_path;
        node.parent_index = source.parent_index;
        node.local_transform = source.local_transform;
        node.local_bounds = source.local_bounds;
        node.hierarchy_bounds = source.hierarchy_bounds;
        for (const AssetHandle& mesh_ref : source.mesh_refs) {
            const auto found = mesh_indices.find(mesh_ref.uuid);
            if (found == mesh_indices.end()) {
                fail(error, "Model Container cannot resolve Node Mesh UUID");
                return false;
            }
            node.mesh_indices.push_back(found->second);
        }
        index.nodes.push_back(std::move(node));
    }
    index.header.node_count = static_cast<uint32_t>(index.nodes.size());
    index.header.mesh_count = static_cast<uint32_t>(index.meshes.size());
    index.header.chunk_count = static_cast<uint32_t>(index.chunks.size());
    return true;
}

bool pack_model_container(
    const ModelAsset& model,
    std::span<const std::shared_ptr<MeshAsset>> meshes,
    ModelContainerPackage& package,
    std::string* error, ModelPrefabTemplate prefab) {
    package = {};
    if (!build_model_container_index(model, meshes, package.index, error))
        return false;
    package.index.prefab = std::move(prefab);
    for (size_t mesh_index = 0; mesh_index < meshes.size(); ++mesh_index) {
        const MeshAsset& mesh = *meshes[mesh_index];
        ModelContainerMeshEntry& entry = package.index.meshes[mesh_index];
        entry.vertex_payload = append_payload(package.payload,
            encode_vertices(mesh.geometry.vertices),
            mesh.geometry.vertices.positions.size());
        std::vector<uint8_t> indices;
        append_raw(indices, mesh.geometry.indices);
        entry.index_payload = append_payload(package.payload, indices,
            mesh.geometry.indices.size());
        std::vector<uint8_t> lod;
        append_raw(lod, mesh.lod_indices);
        entry.lod_payload = append_payload(package.payload, lod,
            mesh.lod_indices.size());
        const std::vector<uint8_t> meshlets = encode_meshlets(mesh);
        uint64_t meshlet_count = 0;
        for (const auto& chunk : mesh.chunks)
            for (const auto& level : chunk.lods)
                meshlet_count += level.meshlets.size();
        entry.meshlet_payload = append_payload(package.payload, meshlets,
            meshlet_count);
    }
    package.index.header.payload = {0,
        static_cast<uint64_t>(package.payload.size()),
        package.index.meshes.size(), kModelContainerPayloadAlignment,
        crc32(package.payload.data(), package.payload.size())};
    return package.validate(error);
}

bool unpack_model_container_meshes(
    const ModelContainerPackage& package,
    std::vector<std::shared_ptr<MeshAsset>>& meshes,
    std::string* error, ArtifactLoadStatistics* statistics) {
    if (!package.validate(error)) return false;
    meshes.clear();
    const auto bytes = package.payload_bytes();
    const auto read_bytes = [&](const ModelContainerRange& range,
        size_t& cursor, void* output, size_t size) {
        if (cursor > range.size || size > range.size - cursor) return false;
        if (size > 0) std::memcpy(output,
            bytes.data() + range.offset + cursor, size);
        if (statistics && size) { statistics->copy_bytes += size; ++statistics->copy_count; }
        cursor += size;
        return true;
    };
    for (size_t mesh_index = 0;
         mesh_index < package.index.meshes.size(); ++mesh_index) {
        const auto& source = package.index.meshes[mesh_index];
        auto mesh = std::make_shared<MeshAsset>();
        mesh->handle = source.mesh_ref;
        mesh->skin_enabled = source.skinned;
        mesh->name = source.name;
        mesh->geometry.topology = source.topology;
        mesh->gpu_layout_version = source.gpu_layout_version;
        mesh->bounds = source.bounds;
        mesh->submeshes = source.submeshes;
        size_t cursor = 0;
        uint32_t mask = 0;
        uint64_t vertex_count = 0;
        if (!read_bytes(source.vertex_payload, cursor, &mask, sizeof(mask)) ||
            !read_bytes(source.vertex_payload, cursor, &vertex_count,
                sizeof(vertex_count)) ||
            vertex_count > std::numeric_limits<size_t>::max()) {
            fail(error, "Model Container Vertex header is invalid");
            return false;
        }
        const auto read_stream = [&]<typename T>(std::vector<T>& values,
            uint32_t bit) {
            if ((mask & bit) == 0) return true;
            values.resize(static_cast<size_t>(vertex_count));
            return read_bytes(source.vertex_payload, cursor, values.data(),
                values.size() * sizeof(T));
        };
        auto& streams = mesh->geometry.vertices;
        if (!read_stream(streams.positions, 1u) ||
            !read_stream(streams.normals, 1u << 1) ||
            !read_stream(streams.tangents, 1u << 2) ||
            !read_stream(streams.texcoord0, 1u << 3) ||
            !read_stream(streams.texcoord1, 1u << 4) ||
            !read_stream(streams.colors0, 1u << 5) ||
            !read_stream(streams.bone_indices, 1u << 6) ||
            !read_stream(streams.bone_weights, 1u << 7) ||
            cursor != source.vertex_payload.size) {
            fail(error, "Model Container Vertex payload is invalid");
            return false;
        }
        if (source.index_payload.size % sizeof(uint32_t) != 0 ||
            source.lod_payload.size % sizeof(uint32_t) != 0) {
            fail(error, "Model Container Index payload is invalid");
            return false;
        }
        mesh->geometry.indices.resize(
            source.index_payload.size / sizeof(uint32_t));
        mesh->lod_indices.resize(source.lod_payload.size / sizeof(uint32_t));
        if (!mesh->geometry.indices.empty()) std::memcpy(
            mesh->geometry.indices.data(),
            bytes.data() + source.index_payload.offset,
            source.index_payload.size);
        if (!mesh->lod_indices.empty()) std::memcpy(mesh->lod_indices.data(),
            bytes.data() + source.lod_payload.offset,
            source.lod_payload.size);
        if (statistics) {
            statistics->copy_bytes += source.index_payload.size + source.lod_payload.size;
            statistics->copy_count += (source.index_payload.size != 0) + (source.lod_payload.size != 0);
        }
        for (uint32_t offset = 0; offset < source.chunk_count; ++offset) {
            const auto& chunk_source =
                package.index.chunks[source.first_chunk + offset];
            MeshChunk chunk;
            chunk.first_index = chunk_source.first_index;
            chunk.index_count = chunk_source.index_count;
            chunk.submesh_index = chunk_source.submesh_index;
            chunk.unique_vertex_count = chunk_source.unique_vertex_count;
            chunk.material_ref = chunk_source.material_ref;
            chunk.bounds = chunk_source.bounds;
            mesh->chunks.push_back(std::move(chunk));
        }
        cursor = 0;
        uint64_t lod_count = 0;
        if (!read_bytes(source.meshlet_payload, cursor, &lod_count,
                sizeof(lod_count))) {
            fail(error, "Model Container Meshlet header is invalid");
            return false;
        }
        for (uint64_t lod_index = 0; lod_index < lod_count; ++lod_index) {
            PackedLodHeader header;
            if (!read_bytes(source.meshlet_payload, cursor, &header,
                    sizeof(header)) || header.chunk >= mesh->chunks.size()) {
                fail(error, "Model Container LOD descriptor is invalid");
                return false;
            }
            MeshChunk::Lod lod{header.level, header.first_index,
                header.index_count, header.geometric_error};
            for (uint32_t item = 0; item < header.meshlet_count; ++item) {
                PackedMeshlet packed;
                if (!read_bytes(source.meshlet_payload, cursor, &packed,
                        sizeof(packed))) {
                    fail(error, "Model Container Meshlet payload is invalid");
                    return false;
                }
                lod.meshlets.push_back({packed.vertex_offset,
                    packed.vertex_count, packed.primitive_offset,
                    packed.primitive_count, packed.center, packed.radius,
                    packed.cone_apex, packed.cone_axis,
                    packed.cone_cutoff});
            }
            lod.meshlet_vertices.resize(header.remap_count);
            lod.meshlet_primitives.resize(header.primitive_count);
            if (!read_bytes(source.meshlet_payload, cursor,
                    lod.meshlet_vertices.data(),
                    lod.meshlet_vertices.size() * sizeof(uint32_t)) ||
                !read_bytes(source.meshlet_payload, cursor,
                    lod.meshlet_primitives.data(),
                    lod.meshlet_primitives.size())) {
                fail(error, "Model Container Meshlet arrays are invalid");
                return false;
            }
            mesh->chunks[header.chunk].lods.push_back(std::move(lod));
        }
        if (cursor != source.meshlet_payload.size) {
            fail(error, "Model Container Meshlet payload has trailing data");
            return false;
        }
        std::string validation;
        if (!mesh->validate(&validation)) {
            fail(error, "Decoded Model Container Mesh is invalid: " +
                validation);
            return false;
        }
        meshes.push_back(std::move(mesh));
    }
    return true;
}

bool unpack_model_container_model(
    const ModelContainerPackage& package,
    std::shared_ptr<ModelAsset>& model,
    std::string* error) {
    if (!package.validate(error)) return false;
    auto decoded = std::make_shared<ModelAsset>();
    decoded->handle = package.index.model_ref;
    decoded->name = package.index.name;
    decoded->source_path = package.index.source_path;
    decoded->root_node = package.index.root_node;
    decoded->material_refs = package.index.material_refs;
    decoded->use_imported_materials = package.index.use_imported_materials;
    decoded->material_remaps = package.index.material_remaps;
    decoded->skeleton_ref = package.index.skeleton_ref;
    decoded->animation_refs = package.index.animation_refs;
    decoded->bounds = package.index.bounds;
    decoded->mesh_refs.reserve(package.index.meshes.size());
    for (const auto& mesh : package.index.meshes)
        decoded->mesh_refs.push_back(mesh.mesh_ref);
    decoded->nodes.reserve(package.index.nodes.size());
    for (const auto& source : package.index.nodes) {
        ModelNode node;
        node.name = source.name;
        node.parent_index = source.parent_index;
        node.local_transform = source.local_transform;
        node.source_node_path = source.source_node_path;
        node.local_bounds = source.local_bounds;
        node.hierarchy_bounds = source.hierarchy_bounds;
        for (uint32_t mesh_index : source.mesh_indices)
            node.mesh_refs.push_back(
                package.index.meshes[mesh_index].mesh_ref);
        decoded->nodes.push_back(std::move(node));
    }
    for (uint32_t node_index = 0;
         node_index < decoded->nodes.size(); ++node_index) {
        const uint32_t parent = decoded->nodes[node_index].parent_index;
        if (parent != kInvalidModelNodeIndex)
            decoded->nodes[parent].children.push_back(node_index);
    }
    if (!decoded->validate(error)) return false;
    model = std::move(decoded);
    return true;
}

bool ModelContainerIndexWriter::write(
    const ModelContainerIndex& source,
    const std::filesystem::path& path,
    std::string* error) {
    if (path.extension() != ".model") {
        fail(error, "Model Container must use the .model extension");
        return false;
    }
    ModelContainerIndex index = source;
    std::vector<uint8_t> bytes;
    const std::string encoded = index_json(index).dump();
    const uint64_t data_offset = kArtifactHeaderSizeV1;
    index.header.node_table = {data_offset,
        static_cast<uint64_t>(encoded.size()), index.nodes.size(), 4,
        crc32(reinterpret_cast<const uint8_t*>(encoded.data()), encoded.size())};
    index.header.mesh_table = index.header.node_table;
    index.header.mesh_table.count = index.meshes.size();
    index.header.chunk_table = index.header.node_table;
    index.header.chunk_table.count = index.chunks.size();
    if (!index.validate(data_offset + encoded.size(), error)) return false;
    const json envelope{{"header", {
        {"indexVersion", index.header.index_version},
        {"nodeCount", index.header.node_count},
        {"meshCount", index.header.mesh_count},
        {"chunkCount", index.header.chunk_count},
        {"indexRange", range_json(index.header.node_table)}}},
        {"index", index_json(index)}};
    const std::string payload = envelope.dump();
    std::vector<uint8_t> metadata;
    append_string(metadata, index.model_ref.uuid);
    append_string(metadata, index.name);
    metadata.insert(metadata.end(), payload.begin(), payload.end());
    if (metadata.size() > kMaxModelContainerMetadataBytes) {
        fail(error, "Model Container metadata exceeds the supported limit");
        return false;
    }
    std::vector<uint8_t> header;
    header.insert(header.end(), kArtifactMagic.begin(), kArtifactMagic.end());
    auto append = [&header](auto value) {
        const auto* begin = reinterpret_cast<const uint8_t*>(&value);
        header.insert(header.end(), begin, begin + sizeof(value));
    };
    append(kArtifactEndianMarker);
    append(kArtifactHeaderVersion);
    append(artifact_asset_type_code(AssetType::Model));
    append(kModelContainerArtifactFormatVersion);
    append(index.header.index_version >= 3 ? kContainerMetadataChecksum : 0u);
    append(kArtifactHeaderSizeV1);
    append(uint64_t{kArtifactHeaderSizeV1 + metadata.size()});
    append(uint64_t{kArtifactHeaderSizeV1});
    append(uint64_t{metadata.size()});
    append(uint64_t{0});
    append(uint32_t{0});
    append(uint32_t{0});
    if (index.header.index_version >= 3) append(crc32(metadata.data(), metadata.size()));
    header.resize(kArtifactHeaderSizeV1, 0);
    std::error_code filesystem_error;
    std::filesystem::create_directories(path.parent_path(), filesystem_error);
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        fail(error, "Cannot create Model Container Artifact");
        return false;
    }
    file.write(reinterpret_cast<const char*>(header.data()), header.size());
    file.write(reinterpret_cast<const char*>(metadata.data()),
        static_cast<std::streamsize>(metadata.size()));
    return static_cast<bool>(file);
}

bool ModelContainerIndexWriter::write(
    const ModelContainerPackage& source,
    const std::filesystem::path& path,
    std::string* error) {
    if (path.extension() != ".model") {
        fail(error, "Model Container must use the .model extension");
        return false;
    }
    // Serialization only reads the validated package. In particular, do not
    // duplicate its entire owned payload just to write header/metadata/data.
    const ModelContainerPackage& package = source;
    if (!package.validate(error)) return false;
    const auto payload = package.payload_bytes();
    const json envelope{{"header", {
        {"indexVersion", package.index.header.index_version},
        {"nodeCount", package.index.header.node_count},
        {"meshCount", package.index.header.mesh_count},
        {"chunkCount", package.index.header.chunk_count},
        {"payloadSize", payload.size()},
        {"payloadChecksum", package.index.header.payload.checksum}}},
        {"index", index_json(package.index)}};
    const std::string encoded = envelope.dump();
    std::vector<uint8_t> metadata;
    append_string(metadata, package.index.model_ref.uuid);
    append_string(metadata, package.index.name);
    metadata.insert(metadata.end(), encoded.begin(), encoded.end());
    while ((kArtifactHeaderSizeV1 + metadata.size()) %
               kModelContainerPayloadAlignment != 0)
        metadata.push_back(static_cast<uint8_t>(' '));
    if (metadata.size() > kMaxModelContainerMetadataBytes) {
        fail(error, "Model Container metadata exceeds the supported limit");
        return false;
    }
    std::vector<uint8_t> header;
    header.insert(header.end(), kArtifactMagic.begin(), kArtifactMagic.end());
    auto append = [&header](auto value) {
        const auto* begin = reinterpret_cast<const uint8_t*>(&value);
        header.insert(header.end(), begin, begin + sizeof(value));
    };
    append(kArtifactEndianMarker);
    append(kArtifactHeaderVersion);
    append(artifact_asset_type_code(AssetType::Model));
    append(kModelContainerArtifactFormatVersion);
    append(package.index.header.index_version >= 3 ? kContainerMetadataChecksum : 0u);
    append(kArtifactHeaderSizeV1);
    append(uint64_t{kArtifactHeaderSizeV1 + metadata.size() +
        payload.size()});
    append(uint64_t{kArtifactHeaderSizeV1});
    append(uint64_t{metadata.size()});
    append(uint64_t{0});
    append(uint32_t{0});
    append(uint32_t{0});
    if (package.index.header.index_version >= 3) append(crc32(metadata.data(), metadata.size()));
    header.resize(kArtifactHeaderSizeV1, 0);
    std::error_code filesystem_error;
    std::filesystem::create_directories(path.parent_path(), filesystem_error);
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        fail(error, "Cannot create Model Container Artifact");
        return false;
    }
    file.write(reinterpret_cast<const char*>(header.data()), header.size());
    file.write(reinterpret_cast<const char*>(metadata.data()),
        static_cast<std::streamsize>(metadata.size()));
    file.write(reinterpret_cast<const char*>(payload.data()),
        static_cast<std::streamsize>(payload.size()));
    if (!file) fail(error, "Cannot write Model Container Payload");
    return static_cast<bool>(file);
}

bool ModelContainerIndexReader::read(
    const std::filesystem::path& path,
    ModelContainerIndex& index,
    std::string* error,
    ModelContainerReadStatistics* statistics) {
    ArtifactFileSnapshot snapshot;
    if (!acquire_artifact_file_snapshot(path, snapshot, statistics ? &statistics->file : nullptr, error)) return false;
    return read(snapshot, index, error, statistics);
}

bool ModelContainerIndexReader::read(const ArtifactFileSnapshot& snapshot,
    ModelContainerIndex& index, std::string* error, ModelContainerReadStatistics* statistics) {
    ArtifactIdentity identity;
    if(!read_artifact_identity(snapshot,identity,error))return false;
    return parse_metadata(identity,std::span<const uint8_t>(*snapshot.bytes).subspan(
        size_t(identity.header.metadata_offset),size_t(identity.header.metadata_size)),index,error,statistics);
}

bool ModelContainerIndexReader::read_metadata_only(const std::filesystem::path& path,
    ModelContainerIndex& index,uint64_t maximum_metadata_bytes,std::string* error) {
    ArtifactIdentity identity;std::vector<uint8_t> metadata;
    if(!read_artifact_identity(path,identity,error,maximum_metadata_bytes,&metadata))return false;
    return parse_metadata(identity,metadata,index,error);
}

bool ModelContainerIndexReader::parse_metadata(const ArtifactIdentity& identity,std::span<const uint8_t> bytes,
    ModelContainerIndex& index,std::string* error,ModelContainerReadStatistics* statistics) {
    try {
        if (identity.header.asset_type != AssetType::Model ||
            identity.header.format_version !=
                kModelContainerArtifactFormatVersion) {
            fail(error, "Model Artifact is not container format v2; Reimport required");
            return false;
        }
        const uint64_t offset = 0;
        const uint64_t size = identity.header.metadata_size;
        if (size > kMaxModelContainerMetadataBytes || bytes.size()!=size) {
            fail(error, "Model Container metadata range is invalid");
            return false;
        }
        const auto parse_started = std::chrono::steady_clock::now();
        const bool has_checksum = (identity.header.flags & kContainerMetadataChecksum) != 0;
        if (has_checksum) {
            uint32_t expected = 0;
            std::memcpy(&expected, identity.header.content_hash.data(), sizeof expected);
            if (expected != crc32(bytes.data(), bytes.size())) {
                fail(error, "Model Container metadata checksum does not match");
                return false;
            }
        }
        const uint64_t identity_prefix =
            sizeof(uint32_t) + identity.uuid.size() +
            sizeof(uint32_t) + identity.name.size();
        if (identity_prefix > size) {
            fail(error, "Model Container identity prefix is invalid");
            return false;
        }
        const json envelope = json::parse(
            bytes.begin() + offset + identity_prefix,
            bytes.begin() + offset + size);
        const json& value = envelope.at("index");
        index = {};
        index.model_ref.uuid = value.at("modelUuid").get<std::string>();
        index.name = value.at("name").get<std::string>();
        index.source_path = sentwin::core::path_from_utf8(
            value.value("sourcePath", std::string{}));
        index.root_node = value.at("rootNode").get<uint32_t>();
        if (index.model_ref.uuid != identity.uuid) {
            fail(error, "Model Container UUID differs from its Artifact header");
            return false;
        }
        const auto read_handles = [](const json& values) {
            std::vector<AssetHandle> handles;
            for (const auto& value : values)
                handles.push_back({value.get<std::string>()});
            return handles;
        };
        index.material_refs = read_handles(value.value(
            "materialRefs", json::array()));
        index.use_imported_materials = value.value("useImportedMaterials", true);
        index.material_remaps = value.value("materialRemaps", std::map<std::string, std::string>{});
        index.skeleton_ref.uuid = value.value(
            "skeletonRef", std::string{});
        index.animation_refs = read_handles(value.value(
            "animationRefs", json::array()));
        if (value.contains("bounds"))
            index.bounds = read_bounds(value.at("bounds"));
        index.header.index_version = value.at("indexVersion").get<uint32_t>();
        if (index.header.index_version >= 3 && !has_checksum) {
            fail(error, "Version 3 Model Container metadata has no checksum");
            return false;
        }
        if (index.header.index_version >= 3) {
            const auto& prefab = value.at("prefab");
            index.prefab.uuid = prefab.at("uuid").get<std::string>();
            index.prefab.node_ids = prefab.at("nodeIds").get<std::vector<std::string>>();
            index.prefab.mesh_slots = prefab.at("meshSlots").get<std::vector<std::vector<std::string>>>();
            index.prefab.diagnostic = prefab.at("diagnostic").get<std::string>();
        }
        for (const auto& source : value.at("meshes")) {
            ModelContainerMeshEntry mesh;
            mesh.mesh_ref.uuid = source.at("uuid").get<std::string>();
            mesh.name = source.at("name").get<std::string>();
            mesh.topology = static_cast<MeshTopology>(
                source.at("topology").get<uint8_t>());
            mesh.gpu_layout_version =
                source.at("gpuLayoutVersion").get<uint32_t>();
            mesh.first_chunk = source.at("firstChunk").get<uint32_t>();
            mesh.chunk_count = source.at("chunkCount").get<uint32_t>();
            mesh.skinned = source.value("skinned", false);
            mesh.bounds = read_bounds(source.at("bounds"));
            for (const auto& value : source.at("submeshes")) {
                SubMesh submesh;
                submesh.first_index = value.at("firstIndex");
                submesh.index_count = value.at("indexCount");
                submesh.base_vertex = value.at("baseVertex");
                submesh.material_ref.uuid =
                    value.at("material").get<std::string>();
                submesh.bounds = read_bounds(value.at("bounds"));
                mesh.submeshes.push_back(std::move(submesh));
            }
            mesh.vertex_payload = read_range(source.at("vertex"));
            mesh.index_payload = read_range(source.at("index"));
            mesh.lod_payload = read_range(source.at("lod"));
            mesh.meshlet_payload = read_range(source.at("meshlet"));
            index.meshes.push_back(std::move(mesh));
        }
        for (const auto& source : value.at("nodes")) {
            ModelContainerNodeEntry node;
            node.name = source.at("name").get<std::string>();
            node.source_node_path = source.at("sourceNodePath").get<std::string>();
            node.parent_index = source.at("parent").get<uint32_t>();
            node.local_transform = read_matrix(source.at("transform"));
            node.local_bounds = read_bounds(source.at("localBounds"));
            node.hierarchy_bounds = read_bounds(source.at("hierarchyBounds"));
            node.mesh_indices = source.at("meshes").get<std::vector<uint32_t>>();
            index.nodes.push_back(std::move(node));
        }
        const auto convert = [](const json& source) {
            const ModelContainerRange range = read_range(source);
            return MeshChunkPayloadRange{range.offset, range.size, range.count,
                range.alignment, range.checksum};
        };
        for (const auto& source : value.at("chunks")) {
            ModelContainerChunkEntry chunk;
            chunk.mesh_index = source.at("mesh").get<uint32_t>();
            chunk.chunk_index = source.at("chunk").get<uint32_t>();
            chunk.first_index = source.at("firstIndex").get<uint32_t>();
            chunk.index_count = source.at("indexCount").get<uint32_t>();
            chunk.submesh_index = source.at("submesh").get<uint32_t>();
            chunk.unique_vertex_count =
                source.at("uniqueVertexCount").get<uint32_t>();
            chunk.material_ref.uuid = source.at("material").get<std::string>();
            chunk.bounds = read_bounds(source.at("bounds"));
            chunk.payload_ranges.vertex = convert(source.at("vertex"));
            chunk.payload_ranges.index = convert(source.at("index"));
            chunk.payload_ranges.lod = convert(source.at("lod"));
            chunk.payload_ranges.meshlet = convert(source.at("meshlet"));
            chunk.payload_ranges.meshlet_vertex_remap =
                convert(source.at("meshletVertexRemap"));
            chunk.payload_ranges.meshlet_primitive =
                convert(source.at("meshletPrimitive"));
            index.chunks.push_back(std::move(chunk));
        }
        index.header.node_count = static_cast<uint32_t>(index.nodes.size());
        index.header.mesh_count = static_cast<uint32_t>(index.meshes.size());
        index.header.chunk_count = static_cast<uint32_t>(index.chunks.size());
        const json& container_header = envelope.at("header");
        const uint64_t payload_size =
            container_header.value("payloadSize", uint64_t{0});
        index.header.payload = {
            identity.header.metadata_offset + identity.header.metadata_size,
            payload_size,
            index.meshes.size(),
            payload_size > 0 ? kModelContainerPayloadAlignment : 0,
            container_header.value("payloadChecksum", uint32_t{0})};
        const bool valid = index.validate(identity.header.file_size, error);
        if (statistics) statistics->metadata_parse_milliseconds += std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - parse_started).count();
        return valid;
    } catch (const std::exception& exception) {
        fail(error, std::string("Cannot read Model Container: ") + exception.what());
        return false;
    }
}

bool ModelContainerIndexReader::read(
    const std::filesystem::path& path,
    ModelContainerPackage& package,
    std::string* error) {
    return read(path, package, nullptr, error);
}

bool ModelContainerIndexReader::read(
    const std::filesystem::path& path,
    ModelContainerPackage& package,
    ModelContainerReadStatistics* statistics,
    std::string* error) {
    package = {};
    if (statistics) *statistics = {};
    ArtifactFileSnapshot snapshot;
    ArtifactFileReadMetrics file_metrics;
    if (!acquire_artifact_file_snapshot(
            path, snapshot, &file_metrics, error))
        return false;
    if (!read(snapshot, package, statistics, error)) return false;
    if (statistics) statistics->file = file_metrics;
    return true;
}

bool ModelContainerIndexReader::read(const ArtifactFileSnapshot& snapshot,
    ModelContainerPackage& package, ModelContainerReadStatistics* statistics, std::string* error) {
    package = {};
    if (statistics) *statistics = {};
    if (!read(snapshot, package.index, error, statistics)) return false;
    const ModelContainerRange& payload_range = package.index.header.payload;
    const uint64_t absolute_payload_offset = payload_range.offset;
    const uint64_t absolute_payload_size = payload_range.size;
    const uint32_t payload_checksum = payload_range.checksum;
    if (payload_range.offset > snapshot.bytes->size() ||
        payload_range.size > snapshot.bytes->size() - payload_range.offset) {
        fail(error, "Model Container Payload range is invalid");
        return false;
    }
    // Snapshot acquisition already coalesced the file into one immutable read.
    // Keep its ownership instead of sorting/copying all per-mesh payload ranges.
    package.shared_payload = snapshot.bytes;
    package.shared_payload_offset = payload_range.offset;
    if (statistics) {
        for (const auto& mesh : package.index.meshes)
            statistics->payload_range_request_count += !mesh.vertex_payload.empty() +
                !mesh.index_payload.empty() + !mesh.lod_payload.empty() + !mesh.meshlet_payload.empty();
        statistics->merged_payload_read_count = payload_range.size != 0;
        statistics->payload_read_bytes = payload_range.size;
    }
    // Package ranges are payload-relative after the file slice is acquired.
    package.index.header.payload.offset = 0;
    const bool checksum_cached = artifact_range_checksum_cached(
        snapshot, absolute_payload_offset, absolute_payload_size,
        payload_checksum);
    if (statistics)
        statistics->checksum_cache_hit = checksum_cached;
    package.checksums_verified = checksum_cached;
    if (!package.validate(error)) return false;
    if (!checksum_cached) {
        cache_artifact_range_checksum(snapshot, absolute_payload_offset,
            absolute_payload_size, payload_checksum);
        package.checksums_verified = true;
    }
    return true;
}

} // namespace sentwin::assets

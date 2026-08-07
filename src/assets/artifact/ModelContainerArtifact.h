#pragma once

#include "ModelArtifact.h"
#include "../model/ModelAsset.h"
#include "../model/ModelMeshAsset.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace nexus::assets {

inline constexpr uint32_t kModelContainerArtifactFormatVersion = 2;
inline constexpr uint32_t kModelContainerIndexVersion = 1;
inline constexpr uint32_t kModelContainerPayloadAlignment = 16;

struct ModelContainerRange {
    uint64_t offset = 0;
    uint64_t size = 0;
    uint64_t count = 0;
    uint32_t alignment = 0;
    uint32_t checksum = 0;

    bool empty() const { return size == 0; }
};

struct ModelContainerHeader {
    uint32_t index_version = kModelContainerIndexVersion;
    uint32_t node_count = 0;
    uint32_t mesh_count = 0;
    uint32_t chunk_count = 0;
    ModelContainerRange node_table;
    ModelContainerRange mesh_table;
    ModelContainerRange chunk_table;
    ModelContainerRange payload;
};

struct ModelContainerNodeEntry {
    std::string name;
    std::string source_node_path;
    uint32_t parent_index = kInvalidModelNodeIndex;
    glm::mat4 local_transform{1.0f};
    Aabb local_bounds;
    Aabb hierarchy_bounds;
    std::vector<uint32_t> mesh_indices;
};

struct ModelContainerMeshEntry {
    AssetHandle mesh_ref;
    std::string name;
    MeshTopology topology = MeshTopology::Triangles;
    uint32_t gpu_layout_version = kGpuMeshArtifactLayoutVersion;
    uint32_t first_chunk = 0;
    uint32_t chunk_count = 0;
    Aabb bounds;
    std::vector<SubMesh> submeshes;
    ModelContainerRange vertex_payload;
    ModelContainerRange index_payload;
    ModelContainerRange lod_payload;
    ModelContainerRange meshlet_payload;
};

struct ModelContainerChunkEntry {
    uint32_t mesh_index = 0;
    uint32_t chunk_index = 0;
    uint32_t first_index = 0;
    uint32_t index_count = 0;
    uint32_t submesh_index = 0;
    uint32_t unique_vertex_count = 0;
    AssetHandle material_ref;
    Aabb bounds;
    MeshChunkPayloadRanges payload_ranges;
};

struct ModelContainerIndex {
    AssetHandle model_ref;
    std::string name;
    std::filesystem::path source_path;
    uint32_t root_node = kInvalidModelNodeIndex;
    std::vector<AssetHandle> material_refs;
    AssetHandle skeleton_ref;
    std::vector<AssetHandle> animation_refs;
    Aabb bounds;
    ModelContainerHeader header;
    std::vector<ModelContainerNodeEntry> nodes;
    std::vector<ModelContainerMeshEntry> meshes;
    std::vector<ModelContainerChunkEntry> chunks;

    bool validate(uint64_t file_size, std::string* error = nullptr) const;
};

struct ModelContainerPackage {
    ModelContainerIndex index;
    std::vector<uint8_t> payload;
    bool checksums_verified = false;

    bool validate(std::string* error = nullptr) const;
};

struct ModelContainerReadStatistics {
    ArtifactFileReadMetrics file;
    uint64_t payload_range_request_count = 0;
    uint64_t merged_payload_read_count = 0;
    uint64_t payload_read_bytes = 0;
    bool checksum_cache_hit = false;
};

// Builds the stable identity and hierarchy tables. Payload ranges are filled
// by the container packer when individual .nmesh payloads are appended.
bool build_model_container_index(
    const ModelAsset& model,
    std::span<const std::shared_ptr<MeshAsset>> meshes,
    ModelContainerIndex& index,
    std::string* error = nullptr);

// Packs all Mesh payloads into one contiguous, 16-byte-aligned byte stream.
// Mesh payload offsets are relative to ModelContainerHeader::payload.
bool pack_model_container(
    const ModelAsset& model,
    std::span<const std::shared_ptr<MeshAsset>> meshes,
    ModelContainerPackage& package,
    std::string* error = nullptr);

bool unpack_model_container_meshes(
    const ModelContainerPackage& package,
    std::vector<std::shared_ptr<MeshAsset>>& meshes,
    std::string* error = nullptr);

bool unpack_model_container_model(
    const ModelContainerPackage& package,
    std::shared_ptr<ModelAsset>& model,
    std::string* error = nullptr);

class ModelContainerIndexWriter {
public:
    static bool write(
        const ModelContainerIndex& index,
        const std::filesystem::path& path,
        std::string* error = nullptr);
    static bool write(
        const ModelContainerPackage& package,
        const std::filesystem::path& path,
        std::string* error = nullptr);
};

class ModelContainerIndexReader {
public:
    static bool read(
        const std::filesystem::path& path,
        ModelContainerIndex& index,
        std::string* error = nullptr);
    static bool read(
        const std::filesystem::path& path,
        ModelContainerPackage& package,
        std::string* error = nullptr);
    static bool read(
        const std::filesystem::path& path,
        ModelContainerPackage& package,
        ModelContainerReadStatistics* statistics,
        std::string* error = nullptr);
};

} // namespace nexus::assets

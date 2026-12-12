#pragma once

#include "ModelArtifact.h"
#include "../model/ModelAsset.h"
#include "../model/ModelMeshAsset.h"

#include <cstdint>
#include <glm/gtc/quaternion.hpp>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace sentwin::assets {

inline constexpr uint32_t kModelContainerArtifactFormatVersion = 2;
inline constexpr uint32_t kModelContainerIndexVersion = 4;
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
    uint32_t index_version = 3;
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
    bool skinned = false;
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

// Read-only PrefabData projection of the container's ordered node table.
// Each MeshRenderer uses its node's mesh_indices and every SubMesh of those
// meshes. Slots are owned by the Mesh, so instances share geometry and slots.
struct ModelPrefabTemplate {
    std::string uuid;
    std::vector<std::string> node_ids;
    std::vector<std::vector<std::string>> mesh_slots;
    std::string diagnostic;
};

struct ModelContainerIndex {
    AssetHandle model_ref;
    std::string name;
    std::filesystem::path source_path;
    uint32_t root_node = kInvalidModelNodeIndex;
    std::vector<AssetHandle> material_refs;
    bool use_imported_materials = true;
    std::map<std::string, std::string> material_remaps;
    AssetHandle skeleton_ref;
    std::vector<AssetHandle> animation_refs;
    Aabb bounds;
    ModelContainerHeader header;
    std::vector<ModelContainerNodeEntry> nodes;
    std::vector<ModelContainerMeshEntry> meshes;
    std::vector<ModelContainerChunkEntry> chunks;
    ModelPrefabTemplate prefab;

    bool validate(uint64_t file_size, std::string* error = nullptr) const;
};

// Returns false for shear, a degenerate basis or a non-affine matrix.
bool model_prefab_local_transform(
    const glm::mat4&, glm::vec3& position, glm::quat& rotation, glm::vec3& scale);

struct ModelContainerPackage {
    ModelContainerIndex index;
    // Writers own mutable bytes; readers retain an immutable file snapshot.
    std::vector<uint8_t> payload;
    std::shared_ptr<const std::vector<uint8_t>> shared_payload;
    uint64_t shared_payload_offset = 0;
    bool checksums_verified = false;

    std::span<const uint8_t> payload_bytes() const {
        if (!shared_payload) return payload;
        if (shared_payload_offset > shared_payload->size() ||
            index.header.payload.size > shared_payload->size() - shared_payload_offset) return {};
        return std::span<const uint8_t>(*shared_payload).subspan(
            static_cast<size_t>(shared_payload_offset), static_cast<size_t>(index.header.payload.size));
    }

    bool validate(std::string* error = nullptr) const;
};

struct ModelContainerReadStatistics {
    ArtifactFileReadMetrics file;
    double metadata_parse_milliseconds = 0;
    uint64_t payload_range_request_count = 0;
    uint64_t merged_payload_read_count = 0;
    uint64_t payload_read_bytes = 0;
    bool checksum_cache_hit = false;
    uint64_t copy_bytes = 0, copy_count = 0;
};

// Builds the stable identity and hierarchy tables. Payload ranges are filled
// by the container packer when individual .mesh payloads are appended.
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
    std::string* error = nullptr,
    ModelPrefabTemplate prefab = {});

bool unpack_model_container_meshes(
    const ModelContainerPackage& package,
    std::vector<std::shared_ptr<MeshAsset>>& meshes,
    std::string* error = nullptr, ArtifactLoadStatistics* statistics = nullptr);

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
    // Bounded metadata read for previews; never acquires the whole payload snapshot.
    static bool read_metadata_only(const std::filesystem::path&, ModelContainerIndex&,
        uint64_t maximum_metadata_bytes, std::string* error = nullptr);
    static bool parse_metadata(const ArtifactIdentity&, std::span<const uint8_t>,
        ModelContainerIndex&, std::string*, ModelContainerReadStatistics* = nullptr);
    static bool read(const ArtifactFileSnapshot& snapshot, ModelContainerIndex& index,
        std::string* error = nullptr, ModelContainerReadStatistics* statistics = nullptr);
    static bool read(const ArtifactFileSnapshot& snapshot, ModelContainerPackage& package,
        ModelContainerReadStatistics* statistics = nullptr, std::string* error = nullptr);
    static bool read(
        const std::filesystem::path& path,
        ModelContainerIndex& index,
        std::string* error = nullptr,
        ModelContainerReadStatistics* statistics = nullptr);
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

} // namespace sentwin::assets

#pragma once

#include "ArtifactHeader.h"
#include "../material/CpuMaterialAsset.h"
#include "../model/ModelAsset.h"
#include "../model/ModelMeshAsset.h"
#include "../texture/TextureAsset.h"
#include "../environment/EnvironmentAsset.h"

#include <filesystem>
#include <cstdint>
#include <string>
#include <vector>

namespace sentwin::assets {
struct SkeletonAsset;
struct AnimationAsset;

struct ArtifactLoadStatistics {
    double header_read_milliseconds = 0.0;
    double low_lod_read_milliseconds = 0.0;
    double file_read_milliseconds = 0.0;
    double metadata_parse_milliseconds = 0.0;
    double model_deserialize_milliseconds = 0.0;
    double mesh_deserialize_milliseconds = 0.0;
    double chunk_deserialize_milliseconds = 0.0;
    double lod_deserialize_milliseconds = 0.0;
    double meshlet_deserialize_milliseconds = 0.0;
    double model_instance_build_milliseconds = 0.0;
    double bounds_build_milliseconds = 0.0;
    double cpu_load_total_milliseconds = 0.0;
    double dependency_decode_verify_milliseconds = 0.0;
    uint64_t file_bytes_read = 0;
    uint64_t read_bytes = 0;
    uint64_t file_open_count = 0;
    uint64_t read_call_count = 0;
    uint64_t payload_range_request_count = 0;
    uint64_t merged_payload_read_count = 0;
    uint64_t payload_read_bytes = 0;
    uint64_t copy_bytes = 0, copy_count = 0;
    uint64_t peak_read_buffer_bytes = 0;
    double cache_lock_wait_milliseconds = 0;
    bool file_cache_hit = false;
    bool content_hash_validation_cache_hit = false;

    double deserialize_milliseconds() const {
        return model_deserialize_milliseconds +
            mesh_deserialize_milliseconds +
            chunk_deserialize_milliseconds +
            lod_deserialize_milliseconds +
            meshlet_deserialize_milliseconds;
    }
};

struct MeshChunkPayloadRange {
    uint64_t offset = 0;
    uint64_t size = 0;
    uint64_t count = 0;
    uint32_t alignment = 0;
    uint32_t checksum = 0;
};

struct MeshChunkPayloadRanges {
    MeshChunkPayloadRange vertex;
    MeshChunkPayloadRange index;
    MeshChunkPayloadRange lod;
    MeshChunkPayloadRange meshlet;
    MeshChunkPayloadRange meshlet_vertex_remap;
    MeshChunkPayloadRange meshlet_primitive;
};

struct MeshChunkArtifactPayload {
    MeshChunk chunk;
    MeshVertexStreams vertices;
    std::vector<uint32_t> indices;
    std::vector<uint32_t> lod_indices;
    MeshChunkPayloadRanges ranges;
};

class ModelArtifactWriter {
public:
    static bool write(const SkeletonAsset&, const std::filesystem::path&, std::string* error = nullptr);
    static bool write(const AnimationAsset&, const std::filesystem::path&, std::string* error = nullptr);
    static bool write(const EnvironmentAsset&, const std::filesystem::path&, std::string* error = nullptr);
    static bool write(const ModelAsset& asset, const std::filesystem::path& path,
        std::string* error = nullptr);
    static bool write(const MeshAsset& asset, const std::filesystem::path& path,
        std::string* error = nullptr);
    static bool write(const MaterialAsset& asset, const std::filesystem::path& path,
        std::string* error = nullptr);
    static bool write(const TextureAsset& asset, const std::filesystem::path& path,
        std::string* error = nullptr);
};

class ModelArtifactReader {
public:
    static bool read(const std::filesystem::path&, SkeletonAsset&, std::string* error = nullptr);
    static bool read(const std::filesystem::path&, AnimationAsset&, std::string* error = nullptr);
    static bool read(const std::filesystem::path&, EnvironmentAsset&, std::string* error = nullptr);
    static bool read(const std::filesystem::path& path, ModelAsset& asset,
        std::string* error = nullptr,
        ArtifactLoadStatistics* statistics = nullptr);
    static bool read(const std::filesystem::path& path, MeshAsset& asset,
        std::string* error = nullptr,
        ArtifactLoadStatistics* statistics = nullptr);
    static bool read(const std::filesystem::path& path, MaterialAsset& asset,
        std::string* error = nullptr, ArtifactLoadStatistics* statistics = nullptr);
    static bool read(const std::filesystem::path& path, TextureAsset& asset,
        std::string* error = nullptr, ArtifactLoadStatistics* statistics = nullptr);
    static bool read_chunk(
        const std::filesystem::path& path,
        size_t chunk_index,
        MeshChunkArtifactPayload& payload,
        std::string* error = nullptr,
        ArtifactLoadStatistics* statistics = nullptr);
};

class ModelArtifactVerifier {
public:
    static bool verify(
        const std::filesystem::path& path,
        AssetType expected_type,
        std::string* error = nullptr);
};

} // namespace sentwin::assets

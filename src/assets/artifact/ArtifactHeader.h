#pragma once

#include "../registry/AssetRegistryEntry.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace sentwin::assets {

inline constexpr std::array<char, 8> kArtifactMagic{
    'N', 'E', 'X', 'U', 'S', 'A', 'R', 'T'};
inline constexpr uint32_t kArtifactEndianMarker = 0x01020304u;
inline constexpr uint16_t kArtifactHeaderVersion = 1;
inline constexpr uint32_t kArtifactHeaderSizeV1 = 100;
inline constexpr uint32_t kJsonArtifactFormatVersion = 1;
inline constexpr uint32_t kBinaryArtifactFormatVersion = 2;
inline constexpr uint32_t kLegacyMeshArtifactFormatVersion = 6;
inline constexpr uint32_t kMeshArtifactFormatVersion = 8;
inline constexpr uint32_t kGpuMeshArtifactLayoutVersion = 4;
inline constexpr uint32_t kTextureArtifactFormatVersion = 3;
// A container Model stores the complete Node/Mesh/Chunk index as metadata.
// Industrial scenes can exceed the 16 MiB cap used by ordinary Artifacts.
inline constexpr uint64_t kMaxModelContainerMetadataBytes = 256ull * 1024ull * 1024ull;

struct ArtifactHeader {
    uint16_t header_version = 0;
    AssetType asset_type = AssetType::Unknown;
    uint32_t format_version = 0;
    uint32_t flags = 0;
    uint32_t header_size = 0;
    uint64_t file_size = 0;
    uint64_t metadata_offset = 0;
    uint64_t metadata_size = 0;
    uint64_t section_table_offset = 0;
    uint32_t section_count = 0;
    std::array<uint8_t, 32> content_hash{};
};

struct ArtifactIdentity {
    ArtifactHeader header;
    std::string uuid;
    std::string name;
};

struct ArtifactFileReadMetrics {
    uint64_t file_open_count = 0;
    uint64_t read_call_count = 0;
    uint64_t read_bytes = 0;
    double file_read_milliseconds = 0.0;
    double lock_wait_milliseconds = 0.0;
    bool cache_hit = false;
};

struct ArtifactFileSnapshot {
    std::filesystem::path path;
    uint64_t file_size = 0;
    std::filesystem::file_time_type last_write_time{};
    std::array<uint8_t, 32> content_hash{};
    std::shared_ptr<const std::vector<uint8_t>> bytes;
    // The token owns only read-session state, not GPU/Scene resources.
    std::shared_ptr<const std::atomic<uint64_t>> generation;
    uint64_t observed_generation = 0;
    bool current() const { return !generation || generation->load() == observed_generation; }
};

bool acquire_artifact_file_snapshot(
    const std::filesystem::path& path,
    ArtifactFileSnapshot& snapshot,
    ArtifactFileReadMetrics* metrics = nullptr,
    std::string* error = nullptr);

bool read_artifact_identity(
    const ArtifactFileSnapshot& snapshot,
    ArtifactIdentity& identity,
    std::string* error = nullptr);

bool artifact_range_checksum_cached(
    const ArtifactFileSnapshot& snapshot,
    uint64_t offset,
    uint64_t size,
    uint32_t checksum);

void cache_artifact_range_checksum(
    const ArtifactFileSnapshot& snapshot,
    uint64_t offset,
    uint64_t size,
    uint32_t checksum);

void invalidate_artifact_file_cache(
    const std::filesystem::path& path);

bool read_artifact_identity(
    const std::filesystem::path& path,
    ArtifactIdentity& identity,
    std::string* error = nullptr,
    uint64_t maximum_metadata_bytes = UINT64_MAX,
    std::vector<uint8_t>* metadata_output = nullptr);

uint16_t artifact_asset_type_code(AssetType type);
AssetType asset_type_from_artifact_code(uint16_t code);

} // namespace sentwin::assets

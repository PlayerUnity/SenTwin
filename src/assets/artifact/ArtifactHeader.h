#pragma once

#include "../registry/AssetRegistryEntry.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>

namespace nexus::assets {

inline constexpr std::array<char, 8> kArtifactMagic{
    'N', 'E', 'X', 'U', 'S', 'A', 'R', 'T'};
inline constexpr uint32_t kArtifactEndianMarker = 0x01020304u;
inline constexpr uint16_t kArtifactHeaderVersion = 1;
inline constexpr uint32_t kArtifactHeaderSizeV1 = 100;
inline constexpr uint32_t kJsonArtifactFormatVersion = 1;
inline constexpr uint32_t kBinaryArtifactFormatVersion = 2;
inline constexpr uint32_t kMeshArtifactFormatVersion = 5;
inline constexpr uint32_t kTextureArtifactFormatVersion = 3;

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

bool read_artifact_identity(
    const std::filesystem::path& path,
    ArtifactIdentity& identity,
    std::string* error = nullptr);

uint16_t artifact_asset_type_code(AssetType type);
AssetType asset_type_from_artifact_code(uint16_t code);

} // namespace nexus::assets

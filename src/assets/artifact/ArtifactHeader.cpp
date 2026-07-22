#include "ArtifactHeader.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <limits>
#include <type_traits>
#include <vector>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) *error = message;
}

template <typename Integer>
bool read_little_endian(
    const std::vector<uint8_t>& bytes,
    size_t& offset,
    Integer& value) {
    static_assert(std::is_unsigned_v<Integer>);
    if (offset > bytes.size() || bytes.size() - offset < sizeof(Integer)) return false;
    value = 0;
    for (size_t byte = 0; byte < sizeof(Integer); ++byte) {
        value |= static_cast<Integer>(bytes[offset + byte]) << (byte * 8);
    }
    offset += sizeof(Integer);
    return true;
}

bool read_string(
    const std::vector<uint8_t>& bytes,
    size_t& offset,
    std::string& value,
    std::string* error) {
    uint32_t byte_count = 0;
    if (!read_little_endian(bytes, offset, byte_count)) {
        set_error(error, "Artifact metadata string length is truncated");
        return false;
    }
    if (byte_count > 1024 * 1024 || offset > bytes.size() ||
        bytes.size() - offset < byte_count) {
        set_error(error, "Artifact metadata string is outside the metadata range");
        return false;
    }
    value.assign(reinterpret_cast<const char*>(bytes.data() + offset), byte_count);
    offset += byte_count;
    return true;
}

} // namespace

namespace nexus::assets {

bool read_artifact_identity(
    const std::filesystem::path& path,
    ArtifactIdentity& identity,
    std::string* error) {
    std::error_code filesystem_error;
    const uint64_t actual_file_size = std::filesystem::file_size(path, filesystem_error);
    if (filesystem_error) {
        set_error(error, "Cannot read Artifact file size: " + filesystem_error.message());
        return false;
    }
    if (actual_file_size < kArtifactHeaderSizeV1) {
        set_error(error, "Artifact file is smaller than the v1 header");
        return false;
    }

    std::ifstream file(path, std::ios::binary);
    if (!file) {
        set_error(error, "Cannot open Artifact file");
        return false;
    }
    std::vector<uint8_t> header_bytes(kArtifactHeaderSizeV1);
    file.read(reinterpret_cast<char*>(header_bytes.data()),
        static_cast<std::streamsize>(header_bytes.size()));
    if (file.gcount() != static_cast<std::streamsize>(header_bytes.size())) {
        set_error(error, "Artifact header is truncated");
        return false;
    }
    if (!std::equal(kArtifactMagic.begin(), kArtifactMagic.end(), header_bytes.begin())) {
        set_error(error, "Artifact magic is invalid");
        return false;
    }

    size_t offset = kArtifactMagic.size();
    uint32_t endian_marker = 0;
    uint16_t type_code = 0;
    uint32_t reserved = 0;
    if (!read_little_endian(header_bytes, offset, endian_marker) ||
        !read_little_endian(header_bytes, offset, identity.header.header_version) ||
        !read_little_endian(header_bytes, offset, type_code) ||
        !read_little_endian(header_bytes, offset, identity.header.format_version) ||
        !read_little_endian(header_bytes, offset, identity.header.flags) ||
        !read_little_endian(header_bytes, offset, identity.header.header_size) ||
        !read_little_endian(header_bytes, offset, identity.header.file_size) ||
        !read_little_endian(header_bytes, offset, identity.header.metadata_offset) ||
        !read_little_endian(header_bytes, offset, identity.header.metadata_size) ||
        !read_little_endian(header_bytes, offset, identity.header.section_table_offset) ||
        !read_little_endian(header_bytes, offset, identity.header.section_count) ||
        !read_little_endian(header_bytes, offset, reserved)) {
        set_error(error, "Artifact header fields are truncated");
        return false;
    }
    if (offset + identity.header.content_hash.size() != header_bytes.size()) {
        set_error(error, "Artifact v1 header size definition is inconsistent");
        return false;
    }
    std::copy_n(header_bytes.begin() + offset, identity.header.content_hash.size(),
        identity.header.content_hash.begin());
    identity.header.asset_type = asset_type_from_artifact_code(type_code);

    if (endian_marker != kArtifactEndianMarker) {
        set_error(error, "Artifact endian marker is unsupported");
        return false;
    }
    if (identity.header.header_version != kArtifactHeaderVersion ||
        identity.header.header_size != kArtifactHeaderSizeV1) {
        set_error(error, "Artifact header version is unsupported");
        return false;
    }
    if (identity.header.asset_type == AssetType::Unknown ||
        identity.header.format_version == 0) {
        set_error(error, "Artifact asset type or format version is invalid");
        return false;
    }
    if (identity.header.file_size != actual_file_size) {
        set_error(error, "Artifact header file_size does not match the physical file");
        return false;
    }
    if (identity.header.metadata_size > 16 * 1024 * 1024 ||
        identity.header.metadata_offset > actual_file_size ||
        identity.header.metadata_size > actual_file_size - identity.header.metadata_offset) {
        set_error(error, "Artifact metadata range is invalid");
        return false;
    }
    if (asset_type_from_extension(path.extension().string()) != identity.header.asset_type) {
        set_error(error, "Artifact type does not match its file extension");
        return false;
    }

    std::vector<uint8_t> metadata(static_cast<size_t>(identity.header.metadata_size));
    file.seekg(static_cast<std::streamoff>(identity.header.metadata_offset));
    file.read(reinterpret_cast<char*>(metadata.data()),
        static_cast<std::streamsize>(metadata.size()));
    if (file.gcount() != static_cast<std::streamsize>(metadata.size())) {
        set_error(error, "Artifact metadata is truncated");
        return false;
    }
    offset = 0;
    if (!read_string(metadata, offset, identity.uuid, error) ||
        !read_string(metadata, offset, identity.name, error)) {
        return false;
    }
    if (identity.uuid.empty() || identity.uuid.size() > 128) {
        set_error(error, "Artifact UUID is empty or exceeds 128 bytes");
        return false;
    }
    if (identity.name.empty()) {
        set_error(error, "Artifact name is empty");
        return false;
    }
    return true;
}

uint16_t artifact_asset_type_code(AssetType type) {
    switch (type) {
    case AssetType::Model: return 1;
    case AssetType::Mesh: return 2;
    case AssetType::Material: return 3;
    case AssetType::Texture: return 4;
    case AssetType::Skeleton: return 5;
    case AssetType::Animation: return 6;
    default: return 0;
    }
}

AssetType asset_type_from_artifact_code(uint16_t code) {
    switch (code) {
    case 1: return AssetType::Model;
    case 2: return AssetType::Mesh;
    case 3: return AssetType::Material;
    case 4: return AssetType::Texture;
    case 5: return AssetType::Skeleton;
    case 6: return AssetType::Animation;
    default: return AssetType::Unknown;
    }
}

} // namespace nexus::assets

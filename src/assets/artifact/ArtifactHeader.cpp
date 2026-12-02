#include "ArtifactHeader.h"
#include "../RegistryDiagnostics.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <limits>
#include <mutex>
#include <sstream>
#include <span>
#include <atomic>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

using sentwin::assets::ArtifactFileSnapshot;

struct FileReadGate { std::mutex mutex; std::atomic<uint64_t> generation{0}; };
struct CachedArtifactFile {
    uint64_t size = 0;
    std::filesystem::file_time_type write_time{};
    std::shared_ptr<const std::vector<uint8_t>> bytes;
    uint64_t last_access = 0;
    std::array<uint8_t, 32> content_hash{};
    std::unordered_set<std::string> verified_ranges;
    std::shared_ptr<FileReadGate> gate;
};

std::mutex artifact_file_cache_mutex;
std::unordered_map<std::string, CachedArtifactFile> artifact_file_cache;
std::unordered_map<std::string, std::weak_ptr<FileReadGate>> artifact_read_gates;
uint64_t artifact_file_cache_access = 0;
uint64_t artifact_file_cache_bytes = 0;
constexpr uint64_t kArtifactFileCacheBudget = 256ull * 1024 * 1024;

void trim_artifact_file_cache(const std::string& protected_key) {
    while (artifact_file_cache_bytes > kArtifactFileCacheBudget) {
        auto oldest = artifact_file_cache.end();
        for (auto iterator = artifact_file_cache.begin();
             iterator != artifact_file_cache.end(); ++iterator) {
            if (iterator->first == protected_key ||
                !iterator->second.bytes)
                continue;
            if (oldest == artifact_file_cache.end() ||
                iterator->second.last_access <
                    oldest->second.last_access)
                oldest = iterator;
        }
        if (oldest == artifact_file_cache.end())
            break;
        artifact_file_cache_bytes -= oldest->second.bytes->size();
        oldest->second.bytes.reset();
        oldest->second.gate.reset();
    }
}

std::string cache_path_key(const std::filesystem::path& path) {
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error);
    return (error ? path : absolute).lexically_normal().generic_string();
}

std::string range_key(uint64_t offset, uint64_t size, uint32_t checksum) {
    return std::to_string(offset) + ":" + std::to_string(size) + ":" +
        std::to_string(checksum);
}

void set_error(std::string* error, const std::string& message) {
    if (error) *error = message;
}

template <typename Integer>
bool read_little_endian(
    std::span<const uint8_t> bytes,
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
    std::span<const uint8_t> bytes,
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

namespace sentwin::assets {

bool acquire_artifact_file_snapshot(
    const std::filesystem::path& path,
    ArtifactFileSnapshot& snapshot,
    ArtifactFileReadMetrics* metrics,
    std::string* error) {
    const std::string key = cache_path_key(path);
    const auto wait_started = std::chrono::steady_clock::now();
    std::shared_ptr<FileReadGate> gate;
    {
        std::scoped_lock lock(artifact_file_cache_mutex);
        if (artifact_read_gates.size() > 1024)
            std::erase_if(artifact_read_gates, [](const auto& value) { return value.second.expired(); });
        auto& weak = artifact_read_gates[key];
        gate = weak.lock();
        if (!gate) { gate = std::make_shared<FileReadGate>(); weak = gate; }
    }
    std::unique_lock read_lock(gate->mutex);
    if (metrics) metrics->lock_wait_milliseconds += std::chrono::duration<double,std::milli>(
        std::chrono::steady_clock::now()-wait_started).count();
    const uint64_t generation = gate->generation.load();
    std::error_code filesystem_error;
    const uint64_t size = std::filesystem::file_size(path, filesystem_error);
    if (filesystem_error) {
        set_error(error, "Cannot read Artifact file size: " +
            filesystem_error.message());
        return false;
    }
    const auto write_time =
        std::filesystem::last_write_time(path, filesystem_error);
    if (filesystem_error) {
        set_error(error, "Cannot read Artifact modification time: " +
            filesystem_error.message());
        return false;
    }
    if (size > std::numeric_limits<size_t>::max() ||
        size > static_cast<uint64_t>(
            std::numeric_limits<std::streamsize>::max())) {
        set_error(error, "Artifact file is too large for this platform");
        return false;
    }

    {
        std::scoped_lock lock(artifact_file_cache_mutex);
        auto found = artifact_file_cache.find(key);
        if (found != artifact_file_cache.end() &&
            found->second.size == size &&
            found->second.write_time == write_time) {
            if (found->second.bytes) {
                found->second.last_access =
                    ++artifact_file_cache_access;
                snapshot = {
                    path, size, write_time,
                    found->second.content_hash, found->second.bytes};
                snapshot.generation = std::shared_ptr<const std::atomic<uint64_t>>(gate, &gate->generation);
                snapshot.observed_generation = generation;
                if (metrics) metrics->cache_hit = true;
                diagnostics::count(diagnostics::Work::SnapshotCacheHits);
                return true;
            }
        }
    }

    const auto started_at = std::chrono::steady_clock::now();
    diagnostics::count(diagnostics::Work::FileOpenAttempts);
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        set_error(error, "Cannot open Artifact file");
        return false;
    }
    auto bytes = std::make_shared<std::vector<uint8_t>>(
        static_cast<size_t>(size));
    if (!bytes->empty()) {
        file.read(
            reinterpret_cast<char*>(bytes->data()),
            static_cast<std::streamsize>(bytes->size()));
        diagnostics::count(diagnostics::Work::ArtifactReadCalls);
        diagnostics::count(diagnostics::Work::ArtifactReadBytes,static_cast<uint64_t>(file.gcount()));
    }
    if ((!bytes->empty() &&
         file.gcount() != static_cast<std::streamsize>(bytes->size())) ||
        file.bad()) {
        set_error(error, "Artifact file is truncated");
        return false;
    }
    std::array<uint8_t, 32> content_hash{};
    constexpr size_t content_hash_offset =
        kArtifactHeaderSizeV1 - content_hash.size();
    if (bytes->size() >= kArtifactHeaderSizeV1)
        std::copy_n(
            bytes->begin() + content_hash_offset,
            content_hash.size(), content_hash.begin());
    if (metrics) {
        metrics->file_open_count += 1;
        metrics->read_call_count += bytes->empty() ? 0 : 1;
        metrics->read_bytes += bytes->size();
        metrics->file_read_milliseconds +=
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - started_at).count();
    }
    const auto final_size = std::filesystem::file_size(path, filesystem_error);
    const auto final_time = std::filesystem::last_write_time(path, filesystem_error);
    if (filesystem_error || final_size != size || final_time != write_time) {
        set_error(error, "Artifact changed or was deleted during read"); return false;
    }
    {
        std::scoped_lock lock(artifact_file_cache_mutex);
        if (gate->generation.load() != generation) {
            set_error(error, "Artifact read was invalidated"); return false;
        }
        auto& entry = artifact_file_cache[key];
        if (entry.size != size || entry.write_time != write_time)
            entry.verified_ranges.clear();
        if (entry.bytes)
            artifact_file_cache_bytes -= entry.bytes->size();
        entry.size = size;
        entry.write_time = write_time;
        entry.bytes = bytes;
        entry.gate = gate;
        entry.content_hash = content_hash;
        entry.last_access = ++artifact_file_cache_access;
        artifact_file_cache_bytes += bytes->size();
        trim_artifact_file_cache(key);
    }
    snapshot = {
        path, size, write_time, content_hash, std::move(bytes)};
    snapshot.generation = std::shared_ptr<const std::atomic<uint64_t>>(gate, &gate->generation);
    snapshot.observed_generation = generation;
    return true;
}

bool artifact_range_checksum_cached(
    const ArtifactFileSnapshot& snapshot,
    uint64_t offset,
    uint64_t size,
    uint32_t checksum) {
    std::scoped_lock lock(artifact_file_cache_mutex);
    const auto found = artifact_file_cache.find(cache_path_key(snapshot.path));
    return found != artifact_file_cache.end() &&
        found->second.size == snapshot.file_size &&
        found->second.write_time == snapshot.last_write_time &&
        found->second.content_hash == snapshot.content_hash &&
        found->second.bytes == snapshot.bytes &&
        found->second.verified_ranges.contains(
            range_key(offset, size, checksum));
}

void cache_artifact_range_checksum(
    const ArtifactFileSnapshot& snapshot,
    uint64_t offset,
    uint64_t size,
    uint32_t checksum) {
    std::scoped_lock lock(artifact_file_cache_mutex);
    const auto found = artifact_file_cache.find(cache_path_key(snapshot.path));
    if (found == artifact_file_cache.end() || found->second.bytes != snapshot.bytes) return;
    auto& entry = found->second;
    if (entry.size != snapshot.file_size ||
        entry.write_time != snapshot.last_write_time ||
        entry.content_hash != snapshot.content_hash) {
        entry.verified_ranges.clear();
        entry.size = snapshot.file_size;
        entry.write_time = snapshot.last_write_time;
        entry.content_hash = snapshot.content_hash;
    }
    entry.verified_ranges.insert(range_key(offset, size, checksum));
}

void invalidate_artifact_file_cache(
    const std::filesystem::path& path) {
    std::scoped_lock lock(artifact_file_cache_mutex);
    const auto key = cache_path_key(path);
    if (const auto gate = artifact_read_gates.find(key); gate != artifact_read_gates.end())
        if (auto active = gate->second.lock()) ++active->generation;
    const auto found = artifact_file_cache.find(key);
    if (found == artifact_file_cache.end())
        return;
    if (found->second.bytes)
        artifact_file_cache_bytes -= found->second.bytes->size();
    artifact_file_cache.erase(found);
}

bool read_artifact_identity(
    const ArtifactFileSnapshot& snapshot,
    ArtifactIdentity& identity,
    std::string* error) {
    if (!snapshot.bytes || snapshot.file_size != snapshot.bytes->size()) {
        set_error(error, "Artifact file snapshot is invalid");
        return false;
    }
    const auto& all_bytes = *snapshot.bytes;
    const uint64_t actual_file_size = snapshot.file_size;
    if (actual_file_size < kArtifactHeaderSizeV1) {
        set_error(error, "Artifact file is smaller than the v1 header");
        return false;
    }
    const auto header_bytes = std::span<const uint8_t>(all_bytes).first(kArtifactHeaderSizeV1);
    if (!std::equal(kArtifactMagic.begin(), kArtifactMagic.end(),
                    header_bytes.begin())) {
        set_error(error, "Artifact magic is invalid");
        return false;
    }

    size_t offset = kArtifactMagic.size();
    uint32_t endian_marker = 0;
    uint16_t type_code = 0;
    uint32_t reserved = 0;
    if (!read_little_endian(header_bytes, offset, endian_marker) ||
        !read_little_endian(header_bytes, offset,
                            identity.header.header_version) ||
        !read_little_endian(header_bytes, offset, type_code) ||
        !read_little_endian(header_bytes, offset,
                            identity.header.format_version) ||
        !read_little_endian(header_bytes, offset, identity.header.flags) ||
        !read_little_endian(header_bytes, offset,
                            identity.header.header_size) ||
        !read_little_endian(header_bytes, offset,
                            identity.header.file_size) ||
        !read_little_endian(header_bytes, offset,
                            identity.header.metadata_offset) ||
        !read_little_endian(header_bytes, offset,
                            identity.header.metadata_size) ||
        !read_little_endian(header_bytes, offset,
                            identity.header.section_table_offset) ||
        !read_little_endian(header_bytes, offset,
                            identity.header.section_count) ||
        !read_little_endian(header_bytes, offset, reserved)) {
        set_error(error, "Artifact header fields are truncated");
        return false;
    }
    if (offset + identity.header.content_hash.size() != header_bytes.size()) {
        set_error(error, "Artifact v1 header size definition is inconsistent");
        return false;
    }
    std::copy_n(header_bytes.begin() + offset,
        identity.header.content_hash.size(),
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
        set_error(error,
            "Artifact header file_size does not match the physical file");
        return false;
    }
    const uint64_t max_metadata_size =
        identity.header.asset_type == AssetType::Model &&
                identity.header.format_version == kBinaryArtifactFormatVersion
            ? kMaxModelContainerMetadataBytes
            : 16ull * 1024ull * 1024ull;
    if (identity.header.metadata_size > max_metadata_size ||
        identity.header.metadata_offset > actual_file_size ||
        identity.header.metadata_size >
            actual_file_size - identity.header.metadata_offset) {
        set_error(error, "Artifact metadata range is invalid");
        return false;
    }
    if (asset_type_from_extension(snapshot.path.extension().string()) !=
        identity.header.asset_type) {
        set_error(error,
            "Artifact type does not match its file extension");
        return false;
    }
    const auto metadata = std::span<const uint8_t>(all_bytes).subspan(
        static_cast<size_t>(identity.header.metadata_offset), static_cast<size_t>(identity.header.metadata_size));
    offset = 0;
    if (!read_string(metadata, offset, identity.uuid, error) ||
        !read_string(metadata, offset, identity.name, error))
        return false;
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

bool read_artifact_identity(
    const std::filesystem::path& path,
    ArtifactIdentity& identity,
    std::string* error, uint64_t maximum_metadata_bytes,
    std::vector<uint8_t>* metadata_output) {
    diagnostics::count(diagnostics::Work::IdentityRequests);
    diagnostics::count(diagnostics::Work::FilesystemProbes);
    std::error_code filesystem_error;
    const uint64_t actual_file_size =
        std::filesystem::file_size(path, filesystem_error);
    if (filesystem_error) {
        set_error(error, "Cannot read Artifact file size: " +
            filesystem_error.message());
        return false;
    }
    if (actual_file_size < kArtifactHeaderSizeV1) {
        set_error(error, "Artifact file is smaller than the v1 header");
        return false;
    }
    diagnostics::count(diagnostics::Work::FileOpenAttempts);
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        set_error(error, "Cannot open Artifact file");
        return false;
    }
    std::vector<uint8_t> header_bytes(kArtifactHeaderSizeV1);
    file.read(reinterpret_cast<char*>(header_bytes.data()),
        static_cast<std::streamsize>(header_bytes.size()));
    diagnostics::count(diagnostics::Work::ArtifactReadCalls);
    diagnostics::count(diagnostics::Work::ArtifactReadBytes,static_cast<uint64_t>(file.gcount()));
    if (file.gcount() != static_cast<std::streamsize>(
            header_bytes.size()) ||
        !std::equal(kArtifactMagic.begin(), kArtifactMagic.end(),
                    header_bytes.begin())) {
        set_error(error, "Artifact header is truncated or invalid");
        return false;
    }
    size_t offset = kArtifactMagic.size();
    uint32_t endian_marker = 0;
    uint16_t type_code = 0;
    uint32_t reserved = 0;
    if (!read_little_endian(header_bytes, offset, endian_marker) ||
        !read_little_endian(header_bytes, offset,
                            identity.header.header_version) ||
        !read_little_endian(header_bytes, offset, type_code) ||
        !read_little_endian(header_bytes, offset,
                            identity.header.format_version) ||
        !read_little_endian(header_bytes, offset, identity.header.flags) ||
        !read_little_endian(header_bytes, offset,
                            identity.header.header_size) ||
        !read_little_endian(header_bytes, offset,
                            identity.header.file_size) ||
        !read_little_endian(header_bytes, offset,
                            identity.header.metadata_offset) ||
        !read_little_endian(header_bytes, offset,
                            identity.header.metadata_size) ||
        !read_little_endian(header_bytes, offset,
                            identity.header.section_table_offset) ||
        !read_little_endian(header_bytes, offset,
                            identity.header.section_count) ||
        !read_little_endian(header_bytes, offset, reserved) ||
        offset + identity.header.content_hash.size() !=
            header_bytes.size()) {
        set_error(error, "Artifact header fields are truncated");
        return false;
    }
    std::copy_n(header_bytes.begin() + offset,
        identity.header.content_hash.size(),
        identity.header.content_hash.begin());
    identity.header.asset_type = asset_type_from_artifact_code(type_code);
    if (endian_marker != kArtifactEndianMarker ||
        identity.header.header_version != kArtifactHeaderVersion ||
        identity.header.header_size != kArtifactHeaderSizeV1) {
        set_error(error, "Artifact header version or endian is unsupported");
        return false;
    }
    if (identity.header.asset_type == AssetType::Unknown ||
        identity.header.format_version == 0 ||
        identity.header.file_size != actual_file_size) {
        set_error(error, "Artifact header identity or file size is invalid");
        return false;
    }
    const uint64_t max_metadata_size =
        identity.header.asset_type == AssetType::Model &&
                identity.header.format_version == kBinaryArtifactFormatVersion
            ? kMaxModelContainerMetadataBytes
            : 16ull * 1024ull * 1024ull;
    if (identity.header.metadata_size > max_metadata_size ||
        identity.header.metadata_offset > actual_file_size ||
        identity.header.metadata_size >
            actual_file_size - identity.header.metadata_offset) {
        set_error(error, "Artifact metadata range is invalid");
        return false;
    }
    if (asset_type_from_extension(path.extension().string()) !=
        identity.header.asset_type) {
        set_error(error,
            "Artifact type does not match its file extension");
        return false;
    }
    if(identity.header.metadata_size>maximum_metadata_bytes) {
        set_error(error,"PreviewBudget: Artifact metadata exceeds preparation admission limit");return false;
    }
    std::vector<uint8_t> metadata(
        static_cast<size_t>(identity.header.metadata_size));
    file.clear();
    file.seekg(static_cast<std::streamoff>(
        identity.header.metadata_offset));
    if (!metadata.empty()) {
        file.read(reinterpret_cast<char*>(metadata.data()),
            static_cast<std::streamsize>(metadata.size()));
        diagnostics::count(diagnostics::Work::ArtifactReadCalls);
        diagnostics::count(diagnostics::Work::ArtifactReadBytes,static_cast<uint64_t>(file.gcount()));
    }
    if ((!metadata.empty() &&
         file.gcount() != static_cast<std::streamsize>(metadata.size())) ||
        file.bad()) {
        set_error(error, "Artifact metadata is truncated");
        return false;
    }
    offset = 0;
    if (!read_string(metadata, offset, identity.uuid, error) ||
        !read_string(metadata, offset, identity.name, error))
        return false;
    if (identity.uuid.empty() || identity.uuid.size() > 128 ||
        identity.name.empty()) {
        set_error(error, "Artifact UUID or name is invalid");
        return false;
    }
    if(metadata_output)*metadata_output=std::move(metadata);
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
    case AssetType::Environment: return 7;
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
    case 7: return AssetType::Environment;
    default: return AssetType::Unknown;
    }
}

} // namespace sentwin::assets

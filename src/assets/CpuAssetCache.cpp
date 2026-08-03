#include "CpuAssetCache.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) *error = message;
}

std::string hash_file(
    const std::filesystem::path& path,
    std::string* error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        set_error(error, "Cannot open Artifact while calculating content hash");
        return {};
    }
    uint64_t hash = 14695981039346656037ull;
    std::array<char, 64 * 1024> buffer{};
    while (file) {
        file.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        for (std::streamsize index = 0; index < file.gcount(); ++index) {
            hash ^= static_cast<uint8_t>(buffer[static_cast<size_t>(index)]);
            hash *= 1099511628211ull;
        }
    }
    std::ostringstream stream;
    stream << std::hex << std::setfill('0') << std::setw(16) << hash;
    return stream.str();
}

uint64_t string_bytes(const std::string& value) {
    return static_cast<uint64_t>(value.capacity());
}

uint64_t model_resident_bytes(const nexus::assets::ModelAsset& asset) {
    uint64_t bytes = sizeof(asset) + string_bytes(asset.name) +
        static_cast<uint64_t>(asset.source_path.native().capacity()) *
            sizeof(std::filesystem::path::value_type);
    bytes += asset.nodes.capacity() * sizeof(nexus::assets::ModelNode);
    bytes += asset.mesh_refs.capacity() * sizeof(AssetHandle);
    bytes += asset.material_refs.capacity() * sizeof(AssetHandle);
    bytes += asset.animation_refs.capacity() * sizeof(AssetHandle);
    for (const auto& node : asset.nodes) {
        bytes += string_bytes(node.name) + string_bytes(node.source_node_path);
        bytes += node.children.capacity() * sizeof(uint32_t);
        bytes += node.mesh_refs.capacity() * sizeof(AssetHandle);
    }
    return bytes;
}

template <typename T>
uint64_t vector_bytes(const std::vector<T>& values) {
    return static_cast<uint64_t>(values.capacity()) * sizeof(T);
}

uint64_t mesh_resident_bytes(const nexus::assets::MeshAsset& asset) {
    const auto& vertices = asset.geometry.vertices;
    uint64_t bytes = sizeof(asset) + string_bytes(asset.name);
    bytes += vector_bytes(vertices.positions) + vector_bytes(vertices.normals) +
        vector_bytes(vertices.tangents) + vector_bytes(vertices.texcoord0) +
        vector_bytes(vertices.texcoord1) + vector_bytes(vertices.colors0) +
        vector_bytes(vertices.bone_indices) + vector_bytes(vertices.bone_weights);
    bytes += vector_bytes(asset.geometry.indices) +
        vector_bytes(asset.lod_indices) + vector_bytes(asset.submeshes) +
        vector_bytes(asset.chunks);
    for (const auto& chunk : asset.chunks) {
        bytes += vector_bytes(chunk.lods);
        for (const auto& lod : chunk.lods) {
            bytes += vector_bytes(lod.meshlets) +
                vector_bytes(lod.meshlet_vertices) +
                vector_bytes(lod.meshlet_primitives);
        }
    }
    return bytes;
}

} // namespace

namespace nexus::assets {

bool CpuAssetCache::make_key(
    const std::filesystem::path& artifact_path,
    AssetType expected_type,
    CpuAssetCacheKey& key,
    std::string* error) {
    std::error_code filesystem_error;
    const uint64_t file_size =
        std::filesystem::file_size(artifact_path, filesystem_error);
    if (filesystem_error) {
        set_error(error, "Cannot read Artifact file size: " +
            filesystem_error.message());
        return false;
    }
    const auto write_time =
        std::filesystem::last_write_time(artifact_path, filesystem_error);
    if (filesystem_error) {
        set_error(error, "Cannot read Artifact write time: " +
            filesystem_error.message());
        return false;
    }
    const auto normalized_path =
        std::filesystem::absolute(artifact_path).lexically_normal();
    const auto memoized = path_identities_.find(normalized_path);
    if (memoized != path_identities_.end() &&
        memoized->second.file_size == file_size &&
        memoized->second.write_time == write_time) {
        key = memoized->second.key;
        return true;
    }
    ArtifactIdentity identity;
    if (!read_artifact_identity(artifact_path, identity, error)) return false;
    if (identity.header.asset_type != expected_type) {
        set_error(error, "Artifact type does not match CPU cache request");
        return false;
    }
    key.uuid = identity.uuid;
    key.artifact_format_version = identity.header.format_version;
    key.content_hash = hash_file(artifact_path, error);
    if (key.content_hash.empty()) return false;
    path_identities_[normalized_path] =
        PathIdentity{file_size, write_time, key};
    return true;
}

void CpuAssetCache::evict_stale_locked(const CpuAssetCacheKey& current_key) {
    for (auto iterator = models_.begin(); iterator != models_.end();) {
        if (iterator->first.uuid == current_key.uuid &&
            iterator->first != current_key) {
            statistics_.resident_bytes -= iterator->second.resident_bytes;
            ++statistics_.eviction_count;
            iterator = models_.erase(iterator);
        } else {
            ++iterator;
        }
    }
    for (auto iterator = meshes_.begin(); iterator != meshes_.end();) {
        if (iterator->first.uuid == current_key.uuid &&
            iterator->first != current_key) {
            statistics_.resident_bytes -= iterator->second.resident_bytes;
            ++statistics_.eviction_count;
            iterator = meshes_.erase(iterator);
        } else {
            ++iterator;
        }
    }
}

std::shared_ptr<ModelAsset> CpuAssetCache::load_model(
    const std::filesystem::path& artifact_path,
    ArtifactLoadStatistics* load_statistics,
    bool* cache_hit,
    std::string* error) {
    std::scoped_lock lock(mutex_);
    CpuAssetCacheKey key;
    if (!make_key(artifact_path, AssetType::Model, key, error)) return nullptr;
    const auto found = models_.find(key);
    if (found != models_.end()) {
        ++statistics_.cache_hits;
        found->second.last_used_frame = current_frame_;
        if (cache_hit) *cache_hit = true;
        return found->second.asset;
    }
    ++statistics_.cache_misses;
    if (cache_hit) *cache_hit = false;
    auto asset = std::make_shared<ModelAsset>();
    if (!ModelArtifactReader::read(
            artifact_path, *asset, error, load_statistics)) {
        return nullptr;
    }
    evict_stale_locked(key);
    const uint64_t bytes = model_resident_bytes(*asset);
    if (residency_evicted_uuids_.erase(key.uuid) > 0)
        ++statistics_.reload_count;
    models_.emplace(std::move(key), ModelEntry{asset, bytes, current_frame_});
    ++statistics_.load_count;
    statistics_.resident_bytes += bytes;
    statistics_.model_entries = models_.size();
    statistics_.mesh_entries = meshes_.size();
    return asset;
}

std::shared_ptr<MeshAsset> CpuAssetCache::load_mesh(
    const std::filesystem::path& artifact_path,
    ArtifactLoadStatistics* load_statistics,
    bool* cache_hit,
    std::string* error) {
    std::scoped_lock lock(mutex_);
    CpuAssetCacheKey key;
    if (!make_key(artifact_path, AssetType::Mesh, key, error)) return nullptr;
    const auto found = meshes_.find(key);
    if (found != meshes_.end()) {
        ++statistics_.cache_hits;
        found->second.last_used_frame = current_frame_;
        if (cache_hit) *cache_hit = true;
        return found->second.asset;
    }
    ++statistics_.cache_misses;
    if (cache_hit) *cache_hit = false;
    auto asset = std::make_shared<MeshAsset>();
    if (!ModelArtifactReader::read(
            artifact_path, *asset, error, load_statistics)) {
        return nullptr;
    }
    evict_stale_locked(key);
    const uint64_t bytes = mesh_resident_bytes(*asset);
    if (residency_evicted_uuids_.erase(key.uuid) > 0)
        ++statistics_.reload_count;
    meshes_.emplace(std::move(key), MeshEntry{asset, bytes, current_frame_});
    ++statistics_.load_count;
    statistics_.resident_bytes += bytes;
    statistics_.model_entries = models_.size();
    statistics_.mesh_entries = meshes_.size();
    return asset;
}

void CpuAssetCache::invalidate(const std::string& asset_uuid) {
    std::scoped_lock lock(mutex_);
    CpuAssetCacheKey sentinel{asset_uuid, 0, {}};
    evict_stale_locked(sentinel);
    for (auto iterator = path_identities_.begin();
         iterator != path_identities_.end();) {
        if (iterator->second.key.uuid == asset_uuid)
            iterator = path_identities_.erase(iterator);
        else
            ++iterator;
    }
    statistics_.model_entries = models_.size();
    statistics_.mesh_entries = meshes_.size();
}

void CpuAssetCache::set_residency_budget(
    uint64_t mesh_budget_bytes,
    uint64_t cooldown_frames) {
    std::scoped_lock lock(mutex_);
    mesh_budget_bytes_ = mesh_budget_bytes;
    cooldown_frames_ = cooldown_frames;
}

void CpuAssetCache::set_current_frame(uint64_t frame) {
    std::scoped_lock lock(mutex_);
    current_frame_ = frame;
}

uint64_t CpuAssetCache::collect_unused(
    uint64_t current_frame,
    uint64_t maximum_resources,
    uint64_t maximum_bytes) {
    std::scoped_lock lock(mutex_);
    current_frame_ = current_frame;
    uint64_t mesh_bytes = 0;
    for (const auto& [key, entry] : meshes_) {
        (void)key;
        mesh_bytes += entry.resident_bytes;
    }
    if (mesh_bytes <= mesh_budget_bytes_) return 0;

    std::vector<CpuAssetCacheKey> candidates;
    for (const auto& [key, entry] : meshes_) {
        const bool cooled =
            current_frame >= entry.last_used_frame &&
            current_frame - entry.last_used_frame >= cooldown_frames_;
        if (entry.asset.use_count() == 1 && cooled)
            candidates.push_back(key);
    }
    std::sort(candidates.begin(), candidates.end(),
        [this](const CpuAssetCacheKey& left, const CpuAssetCacheKey& right) {
            return meshes_.at(left).last_used_frame <
                meshes_.at(right).last_used_frame;
        });
    uint64_t evicted = 0;
    uint64_t released_bytes = 0;
    for (const auto& key : candidates) {
        if (mesh_bytes <= mesh_budget_bytes_ ||
            evicted >= maximum_resources)
            break;
        const auto found = meshes_.find(key);
        if (found == meshes_.end()) continue;
        if (evicted > 0 &&
            released_bytes + found->second.resident_bytes >
                maximum_bytes)
            break;
        released_bytes += found->second.resident_bytes;
        mesh_bytes -= found->second.resident_bytes;
        statistics_.resident_bytes -= found->second.resident_bytes;
        residency_evicted_uuids_.insert(key.uuid);
        meshes_.erase(found);
        ++statistics_.eviction_count;
        ++evicted;
    }
    statistics_.mesh_entries = meshes_.size();
    return evicted;
}

void CpuAssetCache::clear() {
    std::scoped_lock lock(mutex_);
    const uint64_t entries = models_.size() + meshes_.size();
    statistics_.eviction_count += entries;
    models_.clear();
    meshes_.clear();
    path_identities_.clear();
    residency_evicted_uuids_.clear();
    statistics_.resident_bytes = 0;
    statistics_.model_entries = 0;
    statistics_.mesh_entries = 0;
}

CpuAssetCacheStatistics CpuAssetCache::statistics() const {
    std::scoped_lock lock(mutex_);
    CpuAssetCacheStatistics result = statistics_;
    result.budget_bytes = mesh_budget_bytes_;
    for (const auto& [key, entry] : models_) {
        (void)key;
        result.model_resident_bytes += entry.resident_bytes;
        if (entry.asset.use_count() > 1)
            result.reference_count += entry.asset.use_count() - 1;
    }
    for (const auto& [key, entry] : meshes_) {
        (void)key;
        result.mesh_resident_bytes += entry.resident_bytes;
        if (entry.asset.use_count() > 1)
            result.reference_count += entry.asset.use_count() - 1;
    }
    return result;
}

bool CpuAssetCache::artifact_key(
    const std::filesystem::path& artifact_path,
    AssetType expected_type,
    CpuAssetCacheKey& key,
    std::string* error) {
    std::scoped_lock lock(mutex_);
    return make_key(artifact_path, expected_type, key, error);
}

} // namespace nexus::assets

#include "CpuAssetCache.h"
#include "../core/FrameDiagnostics.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <chrono>
#include <type_traits>

#ifdef SENTWIN_CPU_CACHE_TEST_HOOKS
#include <functional>
namespace sentwin::assets {
extern thread_local std::function<void()> cpu_cache_before_decode_for_test;
}
#endif

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) *error = message;
}

std::unique_lock<std::mutex> timed_cache_lock(std::mutex& mutex,
    sentwin::assets::ArtifactLoadStatistics* statistics) {
    const auto start = std::chrono::steady_clock::now();
    std::unique_lock lock(mutex);
    if (statistics) statistics->cache_lock_wait_milliseconds +=
        std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    return lock;
}

std::string hash_file(
    const sentwin::assets::ArtifactFileSnapshot& snapshot) {
    uint64_t hash = 14695981039346656037ull;
    for (uint8_t value : *snapshot.bytes) {
        hash ^= value;
        hash *= 1099511628211ull;
    }
    std::ostringstream stream;
    stream << std::hex << std::setfill('0') << std::setw(16) << hash;
    return stream.str();
}

uint64_t string_bytes(const std::string& value) {
    return static_cast<uint64_t>(value.capacity());
}

uint64_t model_resident_bytes(const sentwin::assets::ModelAsset& asset) {
    uint64_t bytes = sizeof(asset) + string_bytes(asset.name) +
        static_cast<uint64_t>(asset.source_path.native().capacity()) *
            sizeof(std::filesystem::path::value_type);
    bytes += asset.nodes.capacity() * sizeof(sentwin::assets::ModelNode);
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

uint64_t mesh_resident_bytes(const sentwin::assets::MeshAsset& asset) {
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

uint64_t sentwin::assets::CpuAssetCache::payload_bytes(const ModelAsset& asset) { return model_resident_bytes(asset); }
uint64_t sentwin::assets::CpuAssetCache::payload_bytes(const MeshAsset& asset) { return mesh_resident_bytes(asset); }

namespace sentwin::assets {

bool CpuAssetCache::make_key(
    const std::filesystem::path& artifact_path,
    AssetType expected_type,
    CpuAssetCacheKey& key,
    std::string* error, ArtifactLoadStatistics* statistics,
    const ArtifactFileSnapshot* supplied_snapshot) {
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
    uint64_t revision;
    {
        auto lock = timed_cache_lock(mutex_, statistics);
        revision = revision_;
        if (supplied_snapshot && (!supplied_snapshot->bytes ||
            !supplied_snapshot->current() ||
            supplied_snapshot->file_size != file_size || supplied_snapshot->last_write_time != write_time ||
            supplied_snapshot->bytes->size() != file_size)) {
            set_error(error, "Supplied Artifact snapshot is stale or invalid"); return false;
        }
        const auto memoized = path_identities_.find(normalized_path);
        if (memoized != path_identities_.end() &&
            memoized->second.file_size == file_size && memoized->second.write_time == write_time &&
            memoized->second.type == expected_type) {
            key = memoized->second.key;
            return true;
        }
    }
    ArtifactFileSnapshot acquired;
    ArtifactFileReadMetrics metrics;
    if (!supplied_snapshot && !acquire_artifact_file_snapshot(artifact_path, acquired, &metrics, error)) return false;
    const auto& snapshot = supplied_snapshot ? *supplied_snapshot : acquired;
    if (snapshot.file_size != file_size || snapshot.last_write_time != write_time) {
        set_error(error, "Artifact changed while calculating cache identity"); return false;
    }
    if (statistics) {
        statistics->file_open_count += metrics.file_open_count;
        statistics->read_call_count += metrics.read_call_count;
        statistics->read_bytes += metrics.read_bytes;
        statistics->file_read_milliseconds += metrics.file_read_milliseconds;
        statistics->cache_lock_wait_milliseconds += metrics.lock_wait_milliseconds;
        statistics->peak_read_buffer_bytes = std::max(statistics->peak_read_buffer_bytes, snapshot.file_size);
    }
    ArtifactIdentity identity;
    if (!read_artifact_identity(snapshot, identity, error)) return false;
    if (identity.header.asset_type != expected_type) {
        set_error(error, "Artifact type does not match CPU cache request");
        return false;
    }
    key.uuid = identity.uuid;
    key.artifact_format_version = identity.header.format_version;
    key.content_hash = hash_file(snapshot);
    if (key.content_hash.empty()) return false;
    {
        auto lock = timed_cache_lock(mutex_, statistics);
        if (!snapshot.current() || invalidated_locked(revision, key.uuid)) {
            set_error(error, "Artifact invalidated during identity calculation"); return false;
        }
        path_identities_[normalized_path] = PathIdentity{file_size, write_time, key, expected_type};
    }
    return true;
}

void CpuAssetCache::evict_stale_locked(const CpuAssetCacheKey& current_key) {
    const CpuAssetCacheKey first{current_key.uuid, 0, {}};
    for (auto iterator = models_.lower_bound(first);
         iterator != models_.end() && iterator->first.uuid == current_key.uuid;) {
        if (iterator->first.uuid == current_key.uuid &&
            iterator->first != current_key) {
            remove_bytes_locked(iterator->second.resident_bytes, false);
            ++statistics_.eviction_count;
            iterator = models_.erase(iterator);
        } else {
            ++iterator;
        }
    }
    for (auto iterator = meshes_.lower_bound(first);
         iterator != meshes_.end() && iterator->first.uuid == current_key.uuid;) {
        if (iterator->first.uuid == current_key.uuid &&
            iterator->first != current_key) {
            remove_bytes_locked(iterator->second.resident_bytes, true);
            ++statistics_.eviction_count;
            iterator = meshes_.erase(iterator);
        } else {
            ++iterator;
        }
    }
}

void CpuAssetCache::remove_bytes_locked(uint64_t bytes, bool mesh) {
    statistics_.resident_bytes -= bytes;
    (mesh ? statistics_.mesh_resident_bytes : statistics_.model_resident_bytes) -= bytes;
}

std::shared_ptr<ModelAsset> CpuAssetCache::load_model(
    const std::filesystem::path& artifact_path,
    ArtifactLoadStatistics* load_statistics,
    bool* cache_hit,
    std::string* error) {
    return load_cached<ModelAsset>(artifact_path, load_statistics, cache_hit, error);
}

std::shared_ptr<MeshAsset> CpuAssetCache::load_mesh(
    const std::filesystem::path& artifact_path,
    ArtifactLoadStatistics* load_statistics,
    bool* cache_hit,
    std::string* error) {
    return load_cached<MeshAsset>(artifact_path, load_statistics, cache_hit, error);
}

std::shared_ptr<std::mutex> CpuAssetCache::request_gate(const std::filesystem::path& path) {
    const auto normalized = std::filesystem::absolute(path).lexically_normal();
    std::scoped_lock lock(mutex_);
    if (request_gates_.size() > 1024)
        std::erase_if(request_gates_, [](const auto& entry) { return entry.second.expired(); });
    auto& weak = request_gates_[normalized];
    auto gate = weak.lock();
    if (!gate) { gate = std::make_shared<std::mutex>(); weak = gate; }
    return gate;
}

bool CpuAssetCache::invalidated_locked(uint64_t revision, const std::string& uuid) const {
    const auto found = invalidated_uuids_.find(uuid);
    return clear_revision_ > revision ||
        (found != invalidated_uuids_.end() && found->second > revision);
}

template<class Asset> std::shared_ptr<Asset> CpuAssetCache::load_cached(
    const std::filesystem::path& path, ArtifactLoadStatistics* statistics,
    bool* cache_hit, std::string* error) {
    if (cache_hit) *cache_hit = false;
    auto gate = request_gate(path);
    auto started = std::chrono::steady_clock::now();
    std::unique_lock request_lock(*gate);
    if (statistics) statistics->cache_lock_wait_milliseconds +=
        std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
    uint64_t revision;
    { auto lock = timed_cache_lock(mutex_, statistics); revision = revision_; }
    CpuAssetCacheKey key;
    constexpr AssetType type = std::is_same_v<Asset,ModelAsset> ? AssetType::Model : AssetType::Mesh;
    if (!make_key(path, type, key, error, statistics)) return nullptr;
    auto& entries = [&]() -> auto& {
        if constexpr (std::is_same_v<Asset,ModelAsset>) return models_;
        else return meshes_;
    }();
    PathIdentity identity_before_decode;
    {
        auto lock = timed_cache_lock(mutex_, statistics);
        if (invalidated_locked(revision, key.uuid)) { set_error(error, "Asset invalidated while loading"); return nullptr; }
        identity_before_decode = path_identities_.at(std::filesystem::absolute(path).lexically_normal());
        const auto found = entries.find(key);
        if (found != entries.end()) {
            ++statistics_.cache_hits; found->second.last_used_frame = current_frame_;
            if (cache_hit) *cache_hit = true;
            return found->second.asset;
        }
        ++statistics_.cache_misses;
    }
    // No global cache lock during file IO, hashing, decoding or validation.
#ifdef SENTWIN_CPU_CACHE_TEST_HOOKS
    if (cpu_cache_before_decode_for_test) cpu_cache_before_decode_for_test();
#endif
    auto asset = std::make_shared<Asset>();
    if (!ModelArtifactReader::read(path, *asset, error, statistics)) return nullptr;
    const uint64_t bytes = [&] {
        if constexpr (std::is_same_v<Asset,ModelAsset>) return model_resident_bytes(*asset);
        else return mesh_resident_bytes(*asset);
    }();
    std::error_code changed;
    const auto size_after = std::filesystem::file_size(path, changed);
    const auto time_after = std::filesystem::last_write_time(path, changed);
    if (changed || size_after != identity_before_decode.file_size || time_after != identity_before_decode.write_time ||
        asset->handle.uuid != key.uuid) { set_error(error, "Artifact changed during decode"); return nullptr; }
    auto lock = timed_cache_lock(mutex_, statistics);
    if (invalidated_locked(revision, key.uuid)) { set_error(error, "Asset invalidated during decode"); return nullptr; }
    evict_stale_locked(key);
    if (residency_evicted_uuids_.erase(key.uuid)) ++statistics_.reload_count;
    const auto [published, inserted] = entries.emplace(key,
        typename std::remove_reference_t<decltype(entries)>::mapped_type{asset, bytes, current_frame_});
    // Separate paths can resolve to the same immutable identity while decoding
    // concurrently. Only the winning cache owner contributes resident bytes.
    if (!inserted) {
        published->second.last_used_frame = current_frame_;
        return published->second.asset;
    }
    ++statistics_.load_count; statistics_.resident_bytes += bytes;
    (type == AssetType::Mesh ? statistics_.mesh_resident_bytes : statistics_.model_resident_bytes) += bytes;
    statistics_.model_entries = models_.size(); statistics_.mesh_entries = meshes_.size();
    return asset;
}

void CpuAssetCache::invalidate(const std::string& asset_uuid) {
    std::scoped_lock lock(mutex_);
    invalidated_uuids_[asset_uuid] = ++revision_;
    CpuAssetCacheKey sentinel{asset_uuid, 0, {}};
    evict_stale_locked(sentinel);
    for (auto iterator = path_identities_.begin();
         iterator != path_identities_.end();) {
        if (iterator->second.key.uuid == asset_uuid)
        {
            invalidate_artifact_file_cache(iterator->first);
            iterator = path_identities_.erase(iterator);
        }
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
    uint64_t maximum_bytes,
    uint64_t maximum_checks) {
    sentwin::core::diagnostics::Scope profile(sentwin::core::diagnostics::Stage::CpuCacheMaintenance);
    // Destroy the bounded payload batch after releasing the cache lock.
    std::vector<std::shared_ptr<MeshAsset>> released;
    std::scoped_lock lock(mutex_);
    current_frame_ = current_frame;
    if (statistics_.mesh_resident_bytes <= mesh_budget_bytes_ ||
        !maximum_resources || !maximum_bytes) return 0;
    const auto checks = std::min({maximum_checks, uint64_t(64), uint64_t(meshes_.size())});
    uint64_t evicted = 0;
    uint64_t released_bytes = 0;
    auto it = eviction_cursor_ ? meshes_.upper_bound(*eviction_cursor_) : meshes_.begin();
    for (uint64_t checked = 0; checked < checks && !meshes_.empty() &&
         evicted < maximum_resources && statistics_.mesh_resident_bytes > mesh_budget_bytes_; ++checked) {
        if (it == meshes_.end()) it = meshes_.begin();
        auto current = it++;
        eviction_cursor_ = current->first;
        sentwin::core::diagnostics::count(sentwin::core::diagnostics::Counter::CpuBudgetVisit);
        const auto& entry = current->second;
        if (current_frame < entry.last_used_frame ||
            current_frame - entry.last_used_frame < cooldown_frames_ || entry.asset.use_count() != 1)
            continue;
        // The first oversized atomic payload progresses; later ones wait their turn.
        if (evicted && entry.resident_bytes > maximum_bytes - std::min(maximum_bytes, released_bytes))
            continue;
        residency_evicted_uuids_.insert(current->first.uuid);
        released.push_back(entry.asset);
        released_bytes += entry.resident_bytes;
        remove_bytes_locked(entry.resident_bytes, true);
        meshes_.erase(current);
        ++statistics_.eviction_count;
        ++evicted;
    }
    statistics_.mesh_entries = meshes_.size();
    return evicted;
}

void CpuAssetCache::clear() {
    std::scoped_lock lock(mutex_);
    clear_revision_ = ++revision_;
    invalidated_uuids_.clear();
    const uint64_t entries = models_.size() + meshes_.size();
    statistics_.eviction_count += entries;
    models_.clear();
    meshes_.clear();
    for (const auto& [path, identity] : path_identities_) {
        (void)identity;
        invalidate_artifact_file_cache(path);
    }
    path_identities_.clear();
    residency_evicted_uuids_.clear();
    statistics_.resident_bytes = 0;
    statistics_.model_resident_bytes = statistics_.mesh_resident_bytes = 0;
    statistics_.model_entries = 0;
    statistics_.mesh_entries = 0;
    eviction_cursor_.reset();
}

CpuAssetCacheStatistics CpuAssetCache::statistics() const {
    sentwin::core::diagnostics::Scope profile(sentwin::core::diagnostics::Stage::CpuCacheStatistics);
    std::scoped_lock lock(mutex_);
    CpuAssetCacheStatistics result = statistics_;
    result.budget_bytes = mesh_budget_bytes_;
    return result;
}

CpuAssetCacheStatistics CpuAssetCache::detailed_statistics() const {
    std::scoped_lock lock(mutex_);
    CpuAssetCacheStatistics result = statistics_;
    result.budget_bytes = mesh_budget_bytes_;
    result.references_sampled = true;
    sentwin::core::diagnostics::count(sentwin::core::diagnostics::Counter::DiagnosticCpuVisit, models_.size()+meshes_.size());
    for (const auto& [key, entry] : models_) {
        (void)key;
        if (entry.asset.use_count() > 1)
            result.reference_count += entry.asset.use_count() - 1;
    }
    for (const auto& [key, entry] : meshes_) {
        (void)key;
        if (entry.asset.use_count() > 1)
            result.reference_count += entry.asset.use_count() - 1;
    }
    return result;
}

bool CpuAssetCache::debug_validate() const {
    std::scoped_lock lock(mutex_);
    uint64_t models = 0, meshes = 0;
    for (const auto& [key, entry] : models_) models += entry.resident_bytes;
    for (const auto& [key, entry] : meshes_) meshes += entry.resident_bytes;
    return models == statistics_.model_resident_bytes && meshes == statistics_.mesh_resident_bytes &&
        models + meshes == statistics_.resident_bytes && models_.size() == statistics_.model_entries &&
        meshes_.size() == statistics_.mesh_entries;
}

bool CpuAssetCache::artifact_key(
    const std::filesystem::path& artifact_path,
    AssetType expected_type,
    CpuAssetCacheKey& key,
    std::string* error) {
    auto gate = request_gate(artifact_path);
    std::unique_lock request_lock(*gate);
    return make_key(artifact_path, expected_type, key, error);
}

bool CpuAssetCache::artifact_key(const ArtifactFileSnapshot& snapshot, AssetType type,
    CpuAssetCacheKey& key, std::string* error) {
    auto gate = request_gate(snapshot.path);
    std::unique_lock request_lock(*gate);
    return make_key(snapshot.path, type, key, error, nullptr, &snapshot);
}

} // namespace sentwin::assets

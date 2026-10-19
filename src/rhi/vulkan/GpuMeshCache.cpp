#include "GpuMeshCache.h"

#include <algorithm>

namespace nexus::rhi::vulkan {

std::shared_ptr<GpuMesh> GpuMeshCache::acquire(
    const GpuMeshCacheKey& key,
    uint64_t resident_bytes,
    uint64_t current_epoch,
    Factory factory,
    bool* cache_hit) {
    std::scoped_lock lock(mutex_);
    const auto found = active_.find(key);
    if (found != active_.end()) {
        ++counters_.cache_hits;
        found->second.last_used_frame = current_epoch;
        if (cache_hit) *cache_hit = true;
        return found->second.mesh;
    }
    ++counters_.cache_misses;
    if (cache_hit) *cache_hit = false;
    std::shared_ptr<GpuMesh> mesh = factory ? factory() : nullptr;
    if (!mesh) return nullptr;
    retire_stale_locked(key, current_epoch + 3);
    if (residency_evictions_.erase(key.mesh_uuid) > 0)
        ++counters_.reload_count;
    active_.emplace(
        key, Entry{key, mesh, resident_bytes, 0, current_epoch});
    ++counters_.upload_count;
    ++topology_generation_;
    return mesh;
}

void GpuMeshCache::invalidate(
    const std::string& mesh_uuid,
    uint64_t current_epoch,
    uint64_t safety_epochs) {
    std::scoped_lock lock(mutex_);
    for (auto iterator = active_.begin(); iterator != active_.end();) {
        if (iterator->first.mesh_uuid == mesh_uuid) {
            Entry retired = std::move(iterator->second);
            retired.retire_after_epoch = current_epoch + safety_epochs;
            retired_.push_back(std::move(retired));
            iterator = active_.erase(iterator);
            ++counters_.eviction_count;
            ++topology_generation_;
        } else {
            ++iterator;
        }
    }
}

void GpuMeshCache::retire_stale_locked(
    const GpuMeshCacheKey& current_key,
    uint64_t retire_after_epoch) {
    for (auto iterator = active_.begin(); iterator != active_.end();) {
        if (iterator->first.mesh_uuid == current_key.mesh_uuid &&
            iterator->first != current_key) {
            Entry retired = std::move(iterator->second);
            retired.retire_after_epoch = retire_after_epoch;
            retired_.push_back(std::move(retired));
            iterator = active_.erase(iterator);
            ++counters_.eviction_count;
            ++topology_generation_;
        } else {
            ++iterator;
        }
    }
}

GpuMeshCleanupResult GpuMeshCache::collect_garbage(
    uint64_t completed_epoch,
    uint64_t maximum_resources,
    uint64_t maximum_bytes) {
    std::scoped_lock lock(mutex_);
    GpuMeshCleanupResult result;
    for (auto iterator = retired_.begin();
         iterator != retired_.end() &&
         result.resources < maximum_resources;) {
        if (iterator->retire_after_epoch > completed_epoch ||
            iterator->mesh.use_count() != 1) {
            ++iterator;
            continue;
        }
        if (result.resources > 0 &&
            result.bytes + iterator->resident_bytes > maximum_bytes)
            break;
        result.bytes += iterator->resident_bytes;
        ++result.resources;
        iterator = retired_.erase(iterator);
    }
    return result;
}

void GpuMeshCache::set_residency_budget(
    uint64_t budget_bytes,
    uint64_t cooldown_frames) {
    std::scoped_lock lock(mutex_);
    budget_bytes_ = budget_bytes;
    cooldown_frames_ = cooldown_frames;
}

GpuMeshCleanupResult GpuMeshCache::collect_unused(
    uint64_t current_epoch,
    uint64_t maximum_resources,
    uint64_t maximum_bytes) {
    std::scoped_lock lock(mutex_);
    GpuMeshCleanupResult result;
    uint64_t resident = 0;
    for (const auto& [key, entry] : active_) {
        (void)key;
        resident += entry.resident_bytes;
    }
    if (resident <= budget_bytes_) return result;
    std::vector<GpuMeshCacheKey> candidates;
    for (const auto& [key, entry] : active_) {
        const bool cooled =
            current_epoch >= entry.last_used_frame &&
            current_epoch - entry.last_used_frame >= cooldown_frames_;
        if (entry.mesh.use_count() == 1 && entry.mesh->upload_complete() &&
            cooled) {
            candidates.push_back(key);
        }
    }
    std::sort(candidates.begin(), candidates.end(),
        [this](const auto& left, const auto& right) {
            return active_.at(left).last_used_frame <
                active_.at(right).last_used_frame;
        });
    for (const auto& key : candidates) {
        if (resident <= budget_bytes_ ||
            result.resources >= maximum_resources)
            break;
        auto found = active_.find(key);
        if (found == active_.end()) continue;
        if (result.resources > 0 &&
            result.bytes + found->second.resident_bytes >
                maximum_bytes)
            break;
        Entry retired = std::move(found->second);
        result.bytes += retired.resident_bytes;
        ++result.resources;
        resident -= retired.resident_bytes;
        retired.retire_after_epoch = current_epoch + 3;
        residency_evictions_[key.mesh_uuid] = current_epoch;
        retired_.push_back(std::move(retired));
        active_.erase(found);
        ++counters_.eviction_count;
        ++topology_generation_;
    }
    return result;
}

std::vector<std::shared_ptr<GpuMesh>> GpuMeshCache::snapshot() const {
    std::lock_guard lock(mutex_);
    std::vector<std::shared_ptr<GpuMesh>> result;
    result.reserve(active_.size());
    for (const auto& [key, entry] : active_) {
        (void)key;
        if (entry.mesh) result.push_back(entry.mesh);
    }
    return result;
}

uint64_t GpuMeshCache::topology_generation() const {
    std::scoped_lock lock(mutex_);
    return topology_generation_;
}

void GpuMeshCache::clear() {
    std::scoped_lock lock(mutex_);
    active_.clear();
    ++topology_generation_;
    retired_.clear();
    residency_evictions_.clear();
}

GpuMeshCacheStatistics GpuMeshCache::statistics() const {
    std::scoped_lock lock(mutex_);
    GpuMeshCacheStatistics result = counters_;
    result.active_entries = active_.size();
    result.retired_entries = retired_.size();
    result.budget_bytes = budget_bytes_;
    for (const auto& [key, entry] : active_) {
        (void)key;
        result.resident_bytes += entry.resident_bytes;
        if (entry.mesh.use_count() > 1)
            result.reference_count += entry.mesh.use_count() - 1;
        if (!entry.mesh->upload_complete())
            ++result.pending_upload_count;
    }
    for (const Entry& entry : retired_) {
        result.resident_bytes += entry.resident_bytes;
        if (entry.mesh.use_count() > 1)
            result.reference_count += entry.mesh.use_count() - 1;
    }
    return result;
}

} // namespace nexus::rhi::vulkan

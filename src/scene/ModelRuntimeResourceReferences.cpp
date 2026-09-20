#include "ModelRuntimeResourceReferences.h"

#include <algorithm>

void ModelRuntimeResourceReferenceTracker::increment(
    ModelRuntimeResourceReferenceSnapshot& snapshot,
    ModelRuntimeReferenceClass reference_class) {
    switch (reference_class) {
    case ModelRuntimeReferenceClass::Instance:
        ++snapshot.instance_references;
        break;
    case ModelRuntimeReferenceClass::PendingUpload:
        ++snapshot.pending_upload_references;
        break;
    case ModelRuntimeReferenceClass::RendererInFlight:
        ++snapshot.renderer_in_flight_references;
        break;
    case ModelRuntimeReferenceClass::CacheWarm:
        ++snapshot.cache_warm_references;
        break;
    case ModelRuntimeReferenceClass::Preview:
        ++snapshot.preview_references;
        break;
    }
    refresh_state(snapshot);
}

void ModelRuntimeResourceReferenceTracker::decrement(
    ModelRuntimeResourceReferenceSnapshot& snapshot,
    ModelRuntimeReferenceClass reference_class) {
    uint32_t* count = nullptr;
    switch (reference_class) {
    case ModelRuntimeReferenceClass::Instance:
        count = &snapshot.instance_references;
        break;
    case ModelRuntimeReferenceClass::PendingUpload:
        count = &snapshot.pending_upload_references;
        break;
    case ModelRuntimeReferenceClass::RendererInFlight:
        count = &snapshot.renderer_in_flight_references;
        break;
    case ModelRuntimeReferenceClass::CacheWarm:
        count = &snapshot.cache_warm_references;
        break;
    case ModelRuntimeReferenceClass::Preview:
        count = &snapshot.preview_references;
        break;
    }
    if (count && *count > 0) --(*count);
    refresh_state(snapshot);
}

void ModelRuntimeResourceReferenceTracker::refresh_state(
    ModelRuntimeResourceReferenceSnapshot& snapshot) {
    snapshot.state = snapshot.runtime_reference_count() == 0 && snapshot.preview_references == 0
        ? ModelRuntimeResourceState::Unreferenced
        : ModelRuntimeResourceState::Referenced;
}

void ModelRuntimeResourceReferenceTracker::set_owner_references(
    ModelRuntimeReferenceClass reference_class,
    std::string owner,
    std::vector<ModelRuntimeResourceKey> resources) {
    if (owner.empty()) return;
    std::set<ModelRuntimeResourceKey> unique;
    for (ModelRuntimeResourceKey& resource : resources) {
        if (!resource.uuid.empty()) unique.insert(std::move(resource));
    }
    std::scoped_lock lock(mutex_);
    const OwnerKey owner_key{reference_class, std::move(owner)};
    remove_owner_locked(owner_key);
    if (unique.empty()) return;
    owners_[owner_key] = unique;
    for (const ModelRuntimeResourceKey& key : unique) {
        auto& snapshot = resources_[key];
        snapshot.key = key;
        increment(snapshot, reference_class);
    }
}

void ModelRuntimeResourceReferenceTracker::remove_owner(
    ModelRuntimeReferenceClass reference_class,
    const std::string& owner) {
    std::scoped_lock lock(mutex_);
    remove_owner_locked({reference_class, owner});
}

void ModelRuntimeResourceReferenceTracker::remove_owner_locked(
    const OwnerKey& owner) {
    const auto found = owners_.find(owner);
    if (found == owners_.end()) return;
    for (const ModelRuntimeResourceKey& key : found->second) {
        const auto resource = resources_.find(key);
        if (resource != resources_.end())
            decrement(resource->second, owner.reference_class);
    }
    owners_.erase(found);
}

void ModelRuntimeResourceReferenceTracker::retain_owners(
    ModelRuntimeReferenceClass reference_class,
    const std::set<std::string>& owners) {
    std::scoped_lock lock(mutex_);
    for (auto iterator = owners_.begin(); iterator != owners_.end();) {
        if (iterator->first.reference_class != reference_class ||
            owners.contains(iterator->first.owner)) {
            ++iterator;
            continue;
        }
        const OwnerKey owner = iterator->first;
        ++iterator;
        remove_owner_locked(owner);
    }
}

std::vector<ModelRuntimeResourceReferenceSnapshot>
ModelRuntimeResourceReferenceTracker::snapshot() const {
    std::scoped_lock lock(mutex_);
    std::vector<ModelRuntimeResourceReferenceSnapshot> result;
    result.reserve(resources_.size());
    for (const auto& [key, value] : resources_) {
        (void)key;
        result.push_back(value);
    }
    return result;
}

ModelRuntimeResourceReferenceSnapshot
ModelRuntimeResourceReferenceTracker::find(
    const ModelRuntimeResourceKey& key) const {
    std::scoped_lock lock(mutex_);
    const auto found = resources_.find(key);
    if (found == resources_.end()) return {key};
    return found->second;
}

size_t ModelRuntimeResourceReferenceTracker::owner_count(
    ModelRuntimeReferenceClass reference_class) const {
    std::scoped_lock lock(mutex_);
    return static_cast<size_t>(std::count_if(
        owners_.begin(), owners_.end(),
        [reference_class](const auto& entry) {
            return entry.first.reference_class == reference_class;
        }));
}

void ModelRuntimeResourceReferenceTracker::clear() {
    std::scoped_lock lock(mutex_);
    owners_.clear();
    resources_.clear();
}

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
    set_prepared_owner_references(reference_class, std::move(owner), prepare(std::move(resources)));
}

ModelRuntimeResourceCollection ModelRuntimeResourceReferenceTracker::prepare(
    std::vector<ModelRuntimeResourceKey> resources) {
    auto unique = std::make_shared<std::set<ModelRuntimeResourceKey>>();
    for (ModelRuntimeResourceKey& resource : resources) {
        if (!resource.uuid.empty()) unique->insert(std::move(resource));
    }
    return unique;
}

void ModelRuntimeResourceReferenceTracker::set_prepared_owner_references(
    ModelRuntimeReferenceClass reference_class, std::string owner,
    ModelRuntimeResourceCollection resources) {
    if (owner.empty()) return;
    std::scoped_lock lock(mutex_);
    if (reference_class == ModelRuntimeReferenceClass::RendererInFlight) {
        if (resources && !resources->empty()) in_flight_.insert_or_assign(std::move(owner), std::move(resources));
        else in_flight_.erase(owner);
        return;
    }
    const std::set<ModelRuntimeResourceKey> empty;
    const auto& unique = resources ? *resources : empty;
    const OwnerKey owner_key{reference_class, std::move(owner)};
    const auto current = owners_.find(owner_key);
    if (current != owners_.end() && current->second == unique) return;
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
    if (owner.reference_class == ModelRuntimeReferenceClass::RendererInFlight) {
        in_flight_.erase(owner.owner);
        return;
    }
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
    const std::set<std::string>& owners,
    const std::set<std::string>& additional_owners) {
    std::scoped_lock lock(mutex_);
    if (reference_class == ModelRuntimeReferenceClass::RendererInFlight) {
        std::erase_if(in_flight_, [&](const auto& entry) {
            return !owners.contains(entry.first) && !additional_owners.contains(entry.first);
        });
        return;
    }
    for (auto iterator = owners_.lower_bound({reference_class, {}});
         iterator != owners_.end() && iterator->first.reference_class == reference_class;) {
        if (owners.contains(iterator->first.owner) || additional_owners.contains(iterator->first.owner)) {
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
    auto merged = resources_;
    for (const auto& [owner, collection] : in_flight_) {
        for (const auto& key : *collection) {
            auto& value = merged[key];
            value.key = key;
            increment(value, ModelRuntimeReferenceClass::RendererInFlight);
        }
    }
    std::vector<ModelRuntimeResourceReferenceSnapshot> result;
    result.reserve(merged.size());
    for (const auto& [key, value] : merged) {
        result.push_back(value);
    }
    return result;
}

ModelRuntimeResourceReferenceSnapshot
ModelRuntimeResourceReferenceTracker::find(
    const ModelRuntimeResourceKey& key) const {
    std::scoped_lock lock(mutex_);
    const auto found = resources_.find(key);
    auto result = found == resources_.end() ? ModelRuntimeResourceReferenceSnapshot{key} : found->second;
    for (const auto& [owner, collection] : in_flight_) {
        if (collection->contains(key)) increment(result, ModelRuntimeReferenceClass::RendererInFlight);
    }
    return result;
}

size_t ModelRuntimeResourceReferenceTracker::owner_count(
    ModelRuntimeReferenceClass reference_class) const {
    std::scoped_lock lock(mutex_);
    if (reference_class == ModelRuntimeReferenceClass::RendererInFlight) return in_flight_.size();
    size_t count = 0;
    for (auto it = owners_.lower_bound({reference_class, {}});
         it != owners_.end() && it->first.reference_class == reference_class; ++it)
        ++count;
    return count;
}

void ModelRuntimeResourceReferenceTracker::clear() {
    std::scoped_lock lock(mutex_);
    owners_.clear();
    in_flight_.clear();
    resources_.clear();
}

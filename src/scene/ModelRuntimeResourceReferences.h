#pragma once

#include <compare>
#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>
#include <memory>
#include <atomic>

inline uint64_t next_model_resource_binding_version() {
    static std::atomic<uint64_t> version{1};
    return version.fetch_add(1, std::memory_order_relaxed);
}

enum class ModelRuntimeResourceType : uint8_t {
    Mesh,
    Texture,
    Chunk,
};

enum class ModelRuntimeReferenceClass : uint8_t {
    Instance,
    PendingUpload,
    RendererInFlight,
    CacheWarm,
    Preview,
};

enum class ModelRuntimeResourceState : uint8_t {
    Referenced,
    Unreferenced,
};

struct ModelRuntimeResourceKey {
    ModelRuntimeResourceType type = ModelRuntimeResourceType::Mesh;
    std::string uuid;
    uint32_t chunk_index = 0;

    auto operator<=>(const ModelRuntimeResourceKey&) const = default;
};

// Sharing these immutable identities does not extend any GPU resource lifetime.
using ModelRuntimeResourceCollection = std::shared_ptr<const std::set<ModelRuntimeResourceKey>>;

struct ModelRuntimeResourceReferenceSnapshot {
    ModelRuntimeResourceKey key;
    uint32_t instance_references = 0;
    uint32_t pending_upload_references = 0;
    uint32_t renderer_in_flight_references = 0;
    uint32_t cache_warm_references = 0;
    uint32_t preview_references = 0;
    ModelRuntimeResourceState state =
        ModelRuntimeResourceState::Unreferenced;

    uint32_t runtime_reference_count() const {
        return instance_references +
            pending_upload_references +
            renderer_in_flight_references;
    }
};

class ModelRuntimeResourceReferenceTracker {
public:
    static ModelRuntimeResourceCollection prepare(std::vector<ModelRuntimeResourceKey> resources);
    void set_prepared_owner_references(ModelRuntimeReferenceClass reference_class,
        std::string owner, ModelRuntimeResourceCollection resources);
    void set_owner_references(
        ModelRuntimeReferenceClass reference_class,
        std::string owner,
        std::vector<ModelRuntimeResourceKey> resources);
    void remove_owner(
        ModelRuntimeReferenceClass reference_class,
        const std::string& owner);
    void retain_owners(
        ModelRuntimeReferenceClass reference_class,
        const std::set<std::string>& owners,
        const std::set<std::string>& additional_owners = {});
    std::vector<ModelRuntimeResourceReferenceSnapshot> snapshot() const;
    ModelRuntimeResourceReferenceSnapshot find(
        const ModelRuntimeResourceKey& key) const;
    size_t owner_count(
        ModelRuntimeReferenceClass reference_class) const;
    void clear();

private:
    struct OwnerKey {
        ModelRuntimeReferenceClass reference_class =
            ModelRuntimeReferenceClass::Instance;
        std::string owner;
        auto operator<=>(const OwnerKey&) const = default;
    };

    static void increment(
        ModelRuntimeResourceReferenceSnapshot& snapshot,
        ModelRuntimeReferenceClass reference_class);
    static void decrement(
        ModelRuntimeResourceReferenceSnapshot& snapshot,
        ModelRuntimeReferenceClass reference_class);
    static void refresh_state(
        ModelRuntimeResourceReferenceSnapshot& snapshot);
    void remove_owner_locked(const OwnerKey& owner);

    mutable std::mutex mutex_;
    std::map<OwnerKey, std::set<ModelRuntimeResourceKey>> owners_;
    // Fence-completed leases are removed individually. No per-resource churn
    // when a frame reuses an immutable collection; find/snapshot fold leases in.
    std::map<std::string, ModelRuntimeResourceCollection> in_flight_;
    std::map<
        ModelRuntimeResourceKey,
        ModelRuntimeResourceReferenceSnapshot> resources_;
};

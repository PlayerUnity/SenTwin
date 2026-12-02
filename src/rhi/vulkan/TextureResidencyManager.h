#pragma once
#include "../../core/FrameDiagnosticsTasks.h"
#include "../../core/ResourceWorkAdmission.h"

#include "../../assets/artifact/ModelArtifact.h"

#include <atomic>
#include <compare>
#include <filesystem>
#include <future>
#include <functional>
#include <array>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <set>
#include <vector>

namespace sentwin::rhi::vulkan {

enum class TextureResidencyState : uint8_t {
    Unloaded,
    LoadingArtifact,
    Decoding,
    ReadyForUpload,
    Uploading,
    Resident,
    Evicting,
    Failed,
    Queued,
};

const char* texture_residency_state_name(TextureResidencyState state);

struct TextureResidencyKey {
    std::string uuid;
    uint32_t artifact_version = 0;
    std::string content_hash;
    uint32_t gpu_format = 0;

    auto operator<=>(const TextureResidencyKey&) const = default;
};

struct TextureResidencySnapshot {
    TextureResidencyKey key;
    TextureResidencyState state = TextureResidencyState::Unloaded;
    uint64_t last_used_frame = 0;
    uint32_t reference_count = 0;
    uint64_t resident_bytes = 0;
    uint32_t resident_mip_count = 0;
    uint32_t total_mip_count = 0;
    bool pending_upload = false;
    std::string error;
    uint64_t generation = 0; // admission/GPU replacement identity; never reused by clear/reload
};

struct TextureResidencyStatistics {
    uint64_t resident_bytes = 0;
    uint64_t budget_bytes = 0;
    uint64_t entry_count = 0;
    uint64_t pending_count = 0;
    uint64_t eviction_count = 0;
    uint64_t mip_eviction_count = 0;
    uint64_t reload_count = 0;
    uint64_t failed_count = 0;
    uint64_t reference_count = 0;
    // Incremental gauges; none of these accessors scan historical entries.
    uint64_t unloaded_count = 0, artifact_jobs = 0, ready_count = 0, uploading_count = 0;
    uint64_t cancellation_requested_jobs = 0, cancelled_load_results = 0;
    uint64_t queued_jobs = 0;
    uint64_t awaiting_commit_bytes=0, awaiting_commit_count=0, commit_backpressured=0;
    double oldest_commit_ms=0;
    bool accounting_valid = true;
};

enum class TextureEvictionKind : uint8_t {
    DropHighestDetailMip,
    EntireTexture,
};

struct TextureEvictionRequest {
    TextureResidencyKey key;
    TextureEvictionKind kind = TextureEvictionKind::EntireTexture;
    uint32_t target_resident_mips = 0;
    uint64_t generation = 0;
};

struct TextureReadyForUpload {
    TextureResidencyKey key;
    std::shared_ptr<assets::TextureAsset> asset;
    uint64_t generation=0;
};

class TextureResidencyManager {
public:
    using ArtifactRead = std::function<bool(const std::filesystem::path&, assets::TextureAsset&, std::string*)>;
    static constexpr uint64_t kMaximumMaintenanceChecks = 64;
    static constexpr uint64_t kMaximumReadyUploads = 16;
    static constexpr uint64_t kDefaultMaximumEntries = 4096;
    static constexpr uint64_t kUnusedLoadGraceFrames = 2;
    explicit TextureResidencyManager(
        uint64_t budget_bytes = 1024ull * 1024ull * 1024ull,
        uint64_t cooldown_frames = 300,
        uint64_t maximum_entries = kDefaultMaximumEntries,
        std::shared_ptr<core::ResourceWorkAdmission> admission = core::resource_work_admission(),
        ArtifactRead reader = {});
    ~TextureResidencyManager();

    void begin_frame(uint64_t frame);
    void set_diagnostic_project(uint64_t project) noexcept { diagnostic_project_ = project; }
    bool request(
        TextureResidencyKey key,
        const std::filesystem::path& artifact_path);
    void register_decoded(
        TextureResidencyKey key,
        std::filesystem::path artifact_path,
        std::shared_ptr<assets::TextureAsset> asset);
    void update();
    std::vector<TextureReadyForUpload> take_ready_uploads(size_t limit=kMaximumReadyUploads);
    uint64_t next_ready_bytes()const;
    size_t ready_upload_count()const noexcept{return ready_.size();}

    bool mark_uploading(const TextureResidencyKey& key, uint64_t generation = 0);
    bool mark_resident(
        const TextureResidencyKey& key,
        uint64_t resident_bytes,
        uint32_t resident_mips, uint64_t generation = 0);
    bool mark_upload_failed(
        const TextureResidencyKey& key,
        std::string error, uint64_t generation = 0);
    bool is_current(const TextureResidencyKey& key, uint64_t generation) const;
    bool touch(const std::string& uuid);
    void invalidate(const std::string& uuid);
    std::vector<TextureEvictionRequest> collect_evictions();
    bool complete_eviction(
        const TextureEvictionRequest& request,
        uint64_t remaining_bytes);
    void cancel_all();
    void clear();

    std::optional<TextureResidencySnapshot> find(
        const std::string& uuid) const;
    std::shared_ptr<assets::TextureAsset> cpu_asset(
        const std::string& uuid) const;
    TextureResidencyStatistics statistics() const;
    bool debug_validate() const; // explicit full recomputation, not a frame path

private:
    struct LoadControl {
        core::diagnostics::TaskTrace diagnostics;
        std::atomic<TextureResidencyState> state{
            TextureResidencyState::LoadingArtifact};
        std::atomic_bool cancelled{false};
        std::shared_ptr<core::ResourceWorkRequest> admission;
        std::atomic<uint64_t> ready_bytes{0}, ready_ns{0};
    };
    struct LoadResult {
        TextureResidencyKey key;
        std::shared_ptr<assets::TextureAsset> asset;
        std::string error;
        bool cancelled = false;
    };
    struct Entry {
        TextureResidencySnapshot snapshot;
        std::filesystem::path artifact_path;
        std::shared_ptr<assets::TextureAsset> cpu_asset;
        std::shared_ptr<LoadControl> load_control;
        std::future<LoadResult> load_future;
        bool ready_taken = false;
        bool was_evicted = false;
        uint64_t reference_epoch = 0;
        uint64_t ready_bytes=0;
        std::chrono::steady_clock::time_point ready_at{};
    };

    static LoadResult load_artifact(
        TextureResidencyKey key,
        std::filesystem::path path,
        std::shared_ptr<LoadControl> control, core::ResourceWorkPermit permit, ArtifactRead reader);
    void start_admitted(Entry&);
    void add_ready(Entry&);
    void remove_ready(const TextureResidencyKey&);
    bool commit_congested()const{return ready_.size()+state_counts_[size_t(TextureResidencyState::Uploading)]>=kMaximumReadyUploads||ready_bytes_>=64ull*1024*1024;}
    Entry* find_key(const TextureResidencyKey& key);
    const Entry* find_uuid(const std::string& uuid) const;
    void set_state(Entry&, TextureResidencyState);
    bool set_bytes(Entry&, uint64_t);
    void remove_accounting(const Entry&);
    uint32_t references(const Entry&) const;
    bool unused(const Entry&, uint64_t grace) const;
    bool protected_default(const Entry&) const;
    void detach_load(Entry&);
    using Storage = std::map<TextureResidencyKey, Entry>;
    Storage::iterator next_candidate(std::optional<TextureResidencyKey>&, Storage&);

    Storage entries_;
    std::set<TextureResidencyKey> loading_, ready_;
    std::multimap<std::chrono::steady_clock::time_point,TextureResidencyKey> ready_times_;
    uint64_t ready_bytes_=0;
    std::optional<TextureResidencyKey> loading_cursor_, eviction_cursor_;
    struct CancelledLoad {
        std::shared_ptr<LoadControl> control;
        std::future<LoadResult> future;
    };
    std::list<CancelledLoad> cancelled_loads_;
    std::array<uint64_t, 9> state_counts_{};
    std::shared_ptr<core::ResourceWorkAdmission> admission_;
    ArtifactRead reader_;
    uint64_t resident_bytes_ = 0, reference_count_ = 0, reference_epoch_ = 1, next_generation_ = 1;
    bool accounting_valid_ = true;
    uint64_t maximum_entries_ = kDefaultMaximumEntries;
    uint64_t diagnostic_project_ = 0;
    uint64_t current_frame_ = 0;
    uint64_t budget_bytes_ = 0;
    uint64_t cooldown_frames_ = 0;
    uint64_t eviction_count_ = 0;
    uint64_t mip_eviction_count_ = 0;
    uint64_t reload_count_ = 0;
    uint64_t cancelled_load_results_ = 0; // telemetry, never an input to residency decisions
    bool accepting_ = true;
};

} // namespace sentwin::rhi::vulkan

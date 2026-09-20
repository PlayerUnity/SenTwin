#pragma once

#include "AssetPreviewRegistry.h"
#include "../EditorTaskViewModel.h"

#include <condition_variable>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace nexus::editor::preview {

enum class AssetPreviewInvalidationReason : std::uint8_t {
    Modified,
    Reimported,
    Moved,
    Deleted,
    DependencyChanged,
    PreviewSettingsChanged,
    ProjectChanged,
};

struct AssetPreviewServiceConfig {
    std::chrono::milliseconds material_debounce{200};
    std::size_t worker_count = 1;
    std::size_t maximum_queued_tasks = 256;
    std::size_t maximum_cache_entries = 512;
    // Optional legacy combined ceiling. Zero disables it; CPU and GPU limits
    // below remain authoritative and independently observable.
    std::size_t maximum_cache_bytes = 0;
    std::size_t maximum_cpu_pixel_bytes = 32u * 1024u * 1024u;
    std::size_t maximum_gpu_image_bytes = 128u * 1024u * 1024u;
    std::size_t maximum_upload_bytes_per_frame = 8u * 1024u * 1024u;
    std::size_t maximum_offscreen_renders_per_frame = 4;
    std::size_t completion_budget_per_pump = 8;
};

struct AssetPreviewServiceStats {
    std::size_t queued = 0;
    std::size_t preparing = 0;
    std::size_t ready_for_gpu = 0;
    std::size_t ready = 0;
    std::size_t failed = 0;
    std::size_t cache_entries = 0;
    std::size_t cache_bytes = 0;
    std::uint64_t merged_requests = 0;
    std::uint64_t stale_results = 0;
    std::uint64_t cancelled_requests = 0;
    std::uint64_t evicted_entries = 0;
    std::uint64_t preview_cache_hit = 0;
    std::uint64_t preview_cache_miss = 0;
    std::size_t preview_cpu_bytes = 0;
    std::size_t preview_gpu_bytes = 0;
    std::size_t preview_in_flight = 0;
    double preview_upload_ms = 0.0;
    double preview_render_ms = 0.0;
};

class AssetPreviewService {
public:
    explicit AssetPreviewService(
        std::shared_ptr<AssetPreviewRegistry> registry,
        AssetPreviewServiceConfig config = {});
    ~AssetPreviewService();

    AssetPreviewService(const AssetPreviewService&) = delete;
    AssetPreviewService& operator=(const AssetPreviewService&) = delete;

    void activate_project(
        std::string project_uuid,
        std::uint64_t lifecycle_operation_token);
    AssetPreviewQueryResult query_or_schedule(AssetPreviewRequest request);
    AssetPreviewQueryResult peek_cached(const AssetPreviewKey& key) const;
    void begin_frame();
    void replace_registry(std::shared_ptr<AssetPreviewRegistry> registry);

    std::size_t pump_cpu_completions(std::size_t budget = 0);
    std::vector<AssetPreviewCpuResult> take_ready_for_gpu(
        std::size_t budget, std::optional<AssetPreviewType> type = {});
    bool gpu_request_current(const AssetPreviewKey&, uint64_t generation) const;
    void set_model_preview_visible(const AssetPreviewKey&,bool);
    bool ready_handle_current(const AssetPreviewKey&, uint64_t generation, AssetPreviewHandle) const;
    uint64_t gpu_session_id() const noexcept { return gpu_session_id_; }
    void fail_gpu_request(const AssetPreviewKey&, uint64_t generation, AssetPreviewError error);
    std::vector<AssetPreviewHandle> take_retired_gpu_handles(std::optional<bool> model_handles = {});
    bool publish_ready(
        const AssetPreviewKey& key,
        std::uint64_t request_generation,
        AssetPreviewHandle handle,
        std::size_t gpu_bytes = 0, AssetPreviewGpuPublication publication = {});
    void record_gpu_timings(double upload_ms, double render_ms);

    void invalidate_asset(
        std::string_view project_uuid,
        std::string_view asset_uuid,
        AssetPreviewInvalidationReason reason);
    void invalidate_dependency(
        std::string_view project_uuid,
        std::string_view asset_uuid);
    void invalidate_resolved_path(std::string_view project_uuid, const std::filesystem::path& path,
        AssetPreviewInvalidationReason reason);
    void begin_project_close(std::string_view project_uuid);
    bool wait_for_idle(std::chrono::milliseconds timeout);
    void shutdown();

    AssetPreviewServiceStats stats() const;
    std::optional<EditorTaskViewModel> task_view_model() const;

private:
    struct CacheEntry {
        AssetPreviewGpuPublication gpu_publication;
        AssetPreviewRequest request;
        AssetPreviewState state = AssetPreviewState::NotRequested;
        AssetPreviewHandle handle;
        AssetPreviewError error;
        std::uint64_t generation = 0;
        std::uint64_t ready_generation = 0;
        bool model_visible=true;
        std::uint64_t in_flight_generation = 0;
        std::uint64_t last_access = 0;
        std::size_t memory_bytes = 0;
        std::size_t cpu_pixel_bytes = 0;
        std::size_t gpu_image_bytes = 0;
        bool showing_stale_preview = false;
        std::shared_ptr<const IAssetPreviewCpuPayload> metadata_payload;
    };

    struct WorkItem {
        AssetPreviewRequest request;
        std::shared_ptr<IAssetPreviewProvider> provider;
        std::uint64_t sequence = 0;
        std::chrono::steady_clock::time_point not_before{};
        std::uint64_t session_id = 0;
    };
    struct CpuCompletion { AssetPreviewCpuResult result; std::uint64_t session_id; };

    void worker_loop();
    void enforce_cache_budget_locked();
    AssetPreviewHandle find_stale_handle_locked(
        const AssetPreviewKey& key) const;
    static AssetPreviewError make_error(
        AssetPreviewErrorType type,
        std::string_view asset_uuid,
        std::string user_message,
        std::string trace_detail);

    std::shared_ptr<AssetPreviewRegistry> registry_;
    AssetPreviewServiceConfig config_;
    mutable std::mutex mutex_;
    std::condition_variable work_available_;
    std::condition_variable idle_available_;
    std::deque<WorkItem> request_queue_;
    std::deque<CpuCompletion> result_queue_;
    std::deque<AssetPreviewCpuResult> ready_for_gpu_queue_;
    std::deque<AssetPreviewHandle> retired_gpu_handles_;
    std::unordered_map<AssetPreviewKey, CacheEntry, AssetPreviewKeyHash> cache_;
    std::vector<std::thread> workers_;
    std::string active_project_uuid_;
    uint64_t gpu_session_id_=0;
    std::uint64_t lifecycle_operation_token_ = 0;
    std::uint64_t access_sequence_ = 0;
    std::uint64_t work_sequence_ = 0;
    std::size_t uploaded_bytes_this_frame_ = 0;
    std::size_t rendered_previews_this_frame_ = 0;
    bool accepting_requests_ = false;
    bool stopping_ = false;
    std::size_t active_worker_count_ = 0;
    AssetPreviewServiceStats counters_;
};

} // namespace nexus::editor::preview

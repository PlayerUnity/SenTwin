#pragma once
#include "../../core/FrameDiagnosticsTasks.h"
#include "../../core/ResourceWorkAdmission.h"

#include "AssetPreviewRegistry.h"
#include "../EditorTaskViewModel.h"

#include <condition_variable>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <list>
#include <map>
#include <array>
#include <unordered_set>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace sentwin::editor::preview {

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
    std::shared_ptr<core::ResourceWorkAdmission> resource_admission=core::resource_work_admission();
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
    // Admission watermarks, not another payload pool. Running workers may
    // overshoot once; the original output lease remains the hard byte ceiling.
    std::size_t completion_high_water_count = 64;
    std::size_t completion_high_water_bytes = 16u * preview_mib;
    std::size_t maximum_preparation_bytes_per_request = 64u * preview_mib;
    std::size_t maximum_preparation_bytes = 64u * preview_mib;
    std::size_t maximum_queued_request_bytes = 2u * preview_mib;
    std::size_t maximum_model_geometry_bytes = 8u * preview_mib;
    std::size_t maximum_failed_entries = 128;
    std::chrono::milliseconds failed_eviction_cooldown{30000};
    std::chrono::milliseconds demand_grace{750};
    std::chrono::milliseconds prefetch_keepalive{2000};
    std::size_t demand_expirations_per_frame = 128;
    std::size_t maximum_consumer_leases = 1536;
    // Thread-safe admission/demand clock seam. Worker debounce uses real time.
    std::function<std::chrono::steady_clock::time_point()> admission_clock=std::chrono::steady_clock::now;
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
    std::size_t preparation_reserved_bytes = 0;
    std::size_t retained_cpu_bytes = 0;
    std::uint64_t budget_rejections = 0;
    std::uint64_t failed_record_evictions = 0;
    std::uint64_t suppressed_admissions = 0;
    std::size_t waiting = 0;
    std::size_t effective_consumers = 0, demand_keys = 0, demand_deadlines = 0;
    std::size_t queued_bytes = 0, preparing_bytes = 0, waiting_bytes = 0, gpu_in_flight_bytes = 0;
    std::size_t no_consumer_workers = 0;
    std::size_t gpu_work_items = 0, no_consumer_gpu_work = 0, cpu_completion_bytes = 0;
    std::uint64_t demand_expirations = 0, demand_deadline_visits = 0, preparation_starts = 0;
    std::uint64_t repeated_preparations = 0, full_geometry_validations = 0, repeated_full_validations = 0;
    double worker_prepare_ms = 0, validation_ms = 0;
    size_t cpu_completion_count=0, commit_backpressured=0;
    double oldest_completion_ms=0;
    // Registered leases at the last bounded expiry pump, not an unbounded scan
    // of deadlines during a status read. Publication checks still use now.
    bool demand_expiration_pending=false;
    uint64_t budget_checks=0;
    std::array<uint64_t,static_cast<size_t>(AssetPreviewCancelReason::Count)> cancellations{};
    std::array<uint64_t,4> cancellation_stages{}; // queue, CPU, GPU waiting/submitted, idle
};

struct AssetPreviewRequestDiagnostic {
    AssetPreviewKey key;
    AssetPreviewState state;
    AssetPreviewError error;
    uint64_t generation=0, preparations=0, validations=0, retries=0;
    size_t consumers=0;
    double preparation_ms=0, validation_ms=0;
    std::string schedule_reason;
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
    // Compare-and-retry: duplicate UI intents for an observed generation merge.
    bool retry(AssetPreviewRequest request,uint64_t observed_generation);
    // Lack of visible renewal expires after grace; explicit release starts grace now.
    void release_consumer(uint64_t consumer_id);
    void wait_gpu_request(const AssetPreviewKey&,uint64_t generation,bool capacity=true);
    void finish_gpu_request(const AssetPreviewKey&,uint64_t generation);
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
    bool debug_validate() const;
    const AssetPreviewServiceConfig& configuration()const noexcept{return config_;}
    // Explicit diagnostic snapshot only; no history outside the bounded cache.
    std::vector<AssetPreviewRequestDiagnostic> request_diagnostics() const;
    std::optional<EditorTaskViewModel> task_view_model() const;

private:
    enum Total : size_t { CpuBytes, GpuBytes, CacheBytes, WaitingBytes, ReadyGpu,
        ReadyCount, FailedCount, WaitingCount, InFlightCount, TerminalCount, DemandKeys, TotalCount };
    using Totals = std::array<size_t, TotalCount>;
    using DemandClock = std::chrono::steady_clock;
    using DemandDeadlines = std::multimap<DemandClock::time_point,std::pair<AssetPreviewKey,uint64_t>>;
    struct Demand { AssetPreviewPriority priority; DemandDeadlines::iterator deadline; };
    struct CacheEntry {
        Totals accounted{};
        std::list<AssetPreviewKey>::iterator maintenance_position;
        std::shared_ptr<core::ResourceWorkRequest> admission;
        std::shared_ptr<core::diagnostics::TaskTrace> diagnostics;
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
        bool queue_waiting = false;
        bool gpu_waiting = false;
        bool superseded = false;
        bool demand_cancelled = false;
        uint64_t preparation_starts = 0, full_validations = 0;
        uint64_t retries = 0;
        double preparation_ms=0,validation_ms=0;
        std::string schedule_reason="Initial";
        std::unordered_map<uint64_t,Demand> consumers;
        std::shared_ptr<const IAssetPreviewCpuPayload> metadata_payload;
        std::shared_ptr<PreviewMemoryLease> memory_lease;
    };

    struct WorkItem {
        AssetPreviewRequest request;
        std::shared_ptr<IAssetPreviewProvider> provider;
        std::uint64_t sequence = 0;
        std::chrono::steady_clock::time_point not_before{};
        std::uint64_t session_id = 0;
        std::shared_ptr<core::diagnostics::TaskTrace> diagnostics;
        std::shared_ptr<core::ResourceWorkRequest> admission;
        core::ResourceAdmissionError admission_error=core::ResourceAdmissionError::None;
    };
    struct CpuCompletion { AssetPreviewCpuResult result; std::uint64_t session_id;
        std::shared_ptr<core::diagnostics::TaskTrace> diagnostics;
        size_t bytes=0;std::chrono::steady_clock::time_point ready_at{}; };

    void worker_loop();
    void renew_demand_locked(const AssetPreviewKey&,CacheEntry&,const AssetPreviewRequest&);
    void forget_demands_locked(CacheEntry&);
    void cancel_entry_locked(const AssetPreviewKey&,CacheEntry&,AssetPreviewCancelReason);
    AssetPreviewQueryResult query_or_schedule_locked(AssetPreviewRequest,bool explicit_retry=false,bool renew_demand=true);
    void note_failed_eviction_locked();
    void enforce_cache_budget_locked(size_t reserved_entries=0);
    static Totals contribution(const CacheEntry&);
    void account_entry_locked(CacheEntry&);
    void erase_entry_locked(const AssetPreviewKey&);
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
    size_t completion_bytes_=0;
    std::deque<AssetPreviewCpuResult> ready_for_gpu_queue_;
    std::deque<AssetPreviewHandle> retired_gpu_handles_;
    std::unordered_map<AssetPreviewKey, CacheEntry, AssetPreviewKeyHash> cache_;
    Totals totals_{};
    std::list<AssetPreviewKey> maintenance_order_;
    size_t cache_checks_left_=64;
    size_t queued_bytes_=0;
    DemandDeadlines demand_deadlines_;
    std::unordered_set<AssetPreviewKey,AssetPreviewKeyHash> queue_waiters_;
    struct ActiveWorker { AssetPreviewKey key; size_t bytes; std::shared_ptr<std::atomic<bool>> cancelled; };
    std::unordered_map<uint64_t,ActiveWorker> active_preparations_;
    struct GpuWork { AssetPreviewKey key; size_t bytes; };
    std::unordered_map<uint64_t,GpuWork> gpu_work_;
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
    std::shared_ptr<PreviewMemoryAccount> preparation_memory_ = std::make_shared<PreviewMemoryAccount>();
    std::shared_ptr<PreviewMemoryAccount> output_memory_ = std::make_shared<PreviewMemoryAccount>();
    unsigned cpu_priority_streak_ = 0, gpu_priority_streak_ = 0;
    uint64_t request_generation_sequence_ = 0;
    std::chrono::steady_clock::time_point failed_admission_not_before_{};
};

} // namespace sentwin::editor::preview

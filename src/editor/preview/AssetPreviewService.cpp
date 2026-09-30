#include "AssetPreviewService.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <iterator>
#include <utility>

namespace nexus::editor::preview {

AssetPreviewService::AssetPreviewService(
    std::shared_ptr<AssetPreviewRegistry> registry,
    AssetPreviewServiceConfig config)
    : registry_(std::move(registry)), config_(config) {
    if (!registry_) registry_ = std::make_shared<AssetPreviewRegistry>();
    config_.worker_count = std::max<std::size_t>(1, config_.worker_count);
    config_.maximum_queued_tasks =
        std::max<std::size_t>(1, config_.maximum_queued_tasks);
    config_.maximum_cache_entries =
        std::max<std::size_t>(1, config_.maximum_cache_entries);
    config_.completion_budget_per_pump =
        std::max<std::size_t>(1, config_.completion_budget_per_pump);
    config_.maximum_offscreen_renders_per_frame =
        std::max<std::size_t>(1, config_.maximum_offscreen_renders_per_frame);
    workers_.reserve(config_.worker_count);
    for (std::size_t i = 0; i < config_.worker_count; ++i)
        workers_.emplace_back([this] { worker_loop(); });
}

AssetPreviewService::~AssetPreviewService() { shutdown(); }

void AssetPreviewService::activate_project(
    std::string project_uuid,
    std::uint64_t lifecycle_operation_token) {
    std::lock_guard lock(mutex_);
    if (active_project_uuid_ != project_uuid ||
        lifecycle_operation_token_ != lifecycle_operation_token) {
        static std::atomic<uint64_t> next_gpu_session{1};
        gpu_session_id_=next_gpu_session.fetch_add(1);
        counters_.cancelled_requests += request_queue_.size();
        request_queue_.clear();
        result_queue_.clear();
        ready_for_gpu_queue_.clear();
        for (const auto& [key, entry] : cache_)
            if (entry.handle.valid()) retired_gpu_handles_.push_back(entry.handle);
        cache_.clear();
    }
    active_project_uuid_ = std::move(project_uuid);
    lifecycle_operation_token_ = lifecycle_operation_token;
    accepting_requests_ = !active_project_uuid_.empty() && !stopping_;
}

AssetPreviewQueryResult AssetPreviewService::query_or_schedule(
    AssetPreviewRequest request) {
    std::lock_guard lock(mutex_);
    AssetPreviewQueryResult query;
    if (!request.valid()) {
        query.state = AssetPreviewState::Failed;
        query.error = make_error(AssetPreviewErrorType::InvalidRequest,
            request.key.asset_uuid, "Invalid asset preview request.",
            "The preview key or request generation is invalid.");
        return query;
    }
    if (request.asset_type == assets::AssetType::CSharpScript) {
        query.state = AssetPreviewState::Failed;
        query.error = make_error(AssetPreviewErrorType::InvalidRequest,
            request.key.asset_uuid,
            "C# Scripts do not have GPU previews.",
            "CSharpScript requests are rejected before provider dispatch.");
        return query;
    }
    if (!accepting_requests_) {
        query.state = AssetPreviewState::Cancelled;
        query.error = make_error(AssetPreviewErrorType::Cancelled,
            request.key.asset_uuid, "Asset preview service is closing.",
            "The service is not accepting preview requests.");
        return query;
    }
    if (request.key.project_uuid != active_project_uuid_ ||
        request.project_lifecycle_operation_token != lifecycle_operation_token_) {
        query.state = AssetPreviewState::Stale;
        query.error = make_error(AssetPreviewErrorType::GenerationExpired,
            request.key.asset_uuid, "Asset preview request expired.",
            "Project UUID or lifecycle operation token does not match.");
        return query;
    }

    auto [found, inserted] = cache_.try_emplace(request.key);
    CacheEntry& entry = found->second;
    if (!inserted && request.priority < entry.request.priority) {
        entry.request.priority = request.priority;
        for (auto& work : request_queue_)
            if (work.request.key == request.key) work.request.priority = request.priority;
        std::stable_sort(request_queue_.begin(),request_queue_.end(),[](const WorkItem& a,const WorkItem& b) {
            return a.request.priority != b.request.priority ? a.request.priority < b.request.priority : a.sequence < b.sequence;
        });
    }
    const bool resume_render=!entry.model_visible && entry.state==AssetPreviewState::Rendering;
    if(request.realtime && request.key.preview_type==AssetPreviewType::Model) {
        entry.model_visible=true;entry.request.realtime=true;
    }
    if(!inserted && request.key.preview_type==AssetPreviewType::Model && request.realtime &&
        (entry.request.model_camera!=request.model_camera || resume_render)) {
        entry.request.model_camera=request.model_camera;
        if(entry.metadata_payload && (entry.state==AssetPreviewState::Ready ||
            entry.state==AssetPreviewState::Rendering || entry.state==AssetPreviewState::ReadyForGpu)) {
            // Camera-only redraw reuses immutable low-LOD geometry: no worker I/O.
            ++entry.generation;entry.in_flight_generation=0;entry.state=AssetPreviewState::ReadyForGpu;
            entry.showing_stale_preview=entry.handle.valid();
            std::erase_if(ready_for_gpu_queue_,[&](const auto& result){return result.key==request.key;});
            AssetPreviewCpuResult redraw;redraw.key=request.key;redraw.request_generation=entry.generation;
            redraw.state=AssetPreviewState::ReadyForGpu;redraw.render_payload=entry.metadata_payload;
            redraw.model_camera=request.model_camera;ready_for_gpu_queue_.push_back(std::move(redraw));
        }
    }
    if(inserted && (request.key.preview_type==AssetPreviewType::Material || request.key.preview_type==AssetPreviewType::Model)) {
        // Retain the last image, but expire every obsolete CPU/GPU binding attempt.
        for(auto& [key,older]:cache_)
            if(key!=request.key && key.project_uuid==request.key.project_uuid &&
                key.asset_uuid==request.key.asset_uuid && key.preview_type==request.key.preview_type &&
                (key.dependency_generation!=request.key.dependency_generation ||
                 key.artifact_generation!=request.key.artifact_generation)) {
                ++older.generation;older.in_flight_generation=0;older.state=AssetPreviewState::Stale;
            }
        std::erase_if(request_queue_,[&](const WorkItem& work) {
            return work.request.key.asset_uuid==request.key.asset_uuid &&
                work.request.key.project_uuid==request.key.project_uuid &&
                work.request.key.preview_type==request.key.preview_type &&
                (work.request.key.artifact_generation!=request.key.artifact_generation ||
                 work.request.key.dependency_generation!=request.key.dependency_generation);
        });
    }
    entry.last_access = ++access_sequence_;
    if (inserted) ++counters_.preview_cache_miss;
    else ++counters_.preview_cache_hit;
    if (!inserted) {
        if (entry.state == AssetPreviewState::Queued ||
            entry.state == AssetPreviewState::Preparing ||
            entry.state == AssetPreviewState::ReadyForGpu ||
            entry.state == AssetPreviewState::Rendering) {
            ++counters_.merged_requests;
        }
    } else {
        entry.request = request;
        entry.generation = request.request_generation;
        entry.handle = find_stale_handle_locked(request.key);
        entry.showing_stale_preview = entry.handle.valid();
    }

    const bool needs_schedule = inserted ||
        entry.state == AssetPreviewState::NotRequested ||
        entry.state == AssetPreviewState::Stale;
    if (needs_schedule) {
        if (request_queue_.size() >= config_.maximum_queued_tasks) {
            entry.state = AssetPreviewState::Failed;
            entry.error = make_error(AssetPreviewErrorType::InternalError,
                request.key.asset_uuid, "Asset preview queue is full.",
                "maximum_queued_tasks was reached.");
        } else {
            entry.request = request;
            entry.generation = std::max(entry.generation + (inserted ? 0u : 1u),
                request.request_generation);
            entry.request.request_generation = entry.generation;
            entry.in_flight_generation = entry.generation;
            entry.state = AssetPreviewState::Queued;
            entry.error = {};
            WorkItem item{entry.request,
                registry_->provider_for(request.asset_type), ++work_sequence_};
            item.session_id = gpu_session_id_;
            if(request.key.preview_type==AssetPreviewType::Material)
                item.not_before=std::chrono::steady_clock::now()+config_.material_debounce;
            const auto position = std::find_if(request_queue_.begin(),
                request_queue_.end(), [&](const WorkItem& queued) {
                    if (item.request.priority != queued.request.priority)
                        return item.request.priority < queued.request.priority;
                    return item.sequence < queued.sequence;
                });
            request_queue_.insert(position, std::move(item));
            work_available_.notify_one();
        }
    }
    query.state = entry.state;
    query.handle = entry.handle;
    query.error = entry.error;
    query.generation = entry.generation;
    query.ready_generation = entry.ready_generation;
    query.in_flight_generation = entry.in_flight_generation;
    query.showing_stale_preview = entry.showing_stale_preview;
    query.metadata_payload = entry.metadata_payload;
    query.gpu_publication = entry.gpu_publication;
    enforce_cache_budget_locked();
    return query;
}

AssetPreviewQueryResult AssetPreviewService::peek_cached(const AssetPreviewKey& key) const {
    std::lock_guard lock(mutex_);
    AssetPreviewQueryResult query;
    if (key.project_uuid != active_project_uuid_) return query;
    const auto found = cache_.find(key);
    if (found == cache_.end()) return query;
    const auto& entry = found->second;
    query.state = entry.state;
    query.handle = entry.handle;
    query.error = entry.error;
    query.generation = entry.generation;
    query.ready_generation = entry.ready_generation;
    query.in_flight_generation = entry.in_flight_generation;
    query.showing_stale_preview = entry.showing_stale_preview;
    query.gpu_publication = entry.gpu_publication;
    return query;
}

void AssetPreviewService::begin_frame() {
    std::lock_guard lock(mutex_);
    uploaded_bytes_this_frame_ = 0;
    rendered_previews_this_frame_ = 0;
}

void AssetPreviewService::replace_registry(
    std::shared_ptr<AssetPreviewRegistry> registry) {
    if (!registry) return;
    std::lock_guard lock(mutex_);
    registry_ = std::move(registry);
}

void AssetPreviewService::worker_loop() {
    for (;;) {
        WorkItem work;
        {
            std::unique_lock lock(mutex_);
            work_available_.wait(lock,
                [this] { return stopping_ || !request_queue_.empty(); });
            if (stopping_ && request_queue_.empty()) return;
            const auto now=std::chrono::steady_clock::now();
            const auto ready=std::find_if(request_queue_.begin(),request_queue_.end(),
                [&](const WorkItem& item){return item.not_before<=now;});
            if(ready==request_queue_.end()) {
                const auto next=std::min_element(request_queue_.begin(),request_queue_.end(),
                    [](const WorkItem& a,const WorkItem& b){return a.not_before<b.not_before;});
                const auto deadline=next->not_before;
                work_available_.wait_until(lock,deadline);continue;
            }
            work = std::move(*ready);
            request_queue_.erase(ready);
            const auto found = cache_.find(work.request.key);
            if (found == cache_.end() ||
                found->second.in_flight_generation !=
                    work.request.request_generation)
                continue;
            found->second.state = AssetPreviewState::Preparing;
            ++active_worker_count_;
        }

        AssetPreviewCpuResult result;
        try {
            result = work.provider->prepare_cpu(work.request);
        } catch (const std::exception& exception) {
            result.key = work.request.key;
            result.request_generation = work.request.request_generation;
            result.state = AssetPreviewState::Failed;
            result.error = make_error(AssetPreviewErrorType::InternalError,
                work.request.key.asset_uuid, "Asset preview preparation failed.",
                exception.what());
        } catch (...) {
            result.key = work.request.key;
            result.request_generation = work.request.request_generation;
            result.state = AssetPreviewState::Failed;
            result.error = make_error(AssetPreviewErrorType::InternalError,
                work.request.key.asset_uuid, "Asset preview preparation failed.",
                "Provider threw an unknown exception.");
        }
        std::lock_guard lock(mutex_);
        result_queue_.push_back({std::move(result),work.session_id});
        --active_worker_count_;
        idle_available_.notify_all();
    }
}

std::size_t AssetPreviewService::pump_cpu_completions(std::size_t budget) {
    std::lock_guard lock(mutex_);
    if (budget == 0) budget = config_.completion_budget_per_pump;
    std::size_t consumed = 0;
    while (consumed < budget && !result_queue_.empty()) {
        auto completion = std::move(result_queue_.front());
        auto& result = completion.result;
        result_queue_.pop_front();
        ++consumed;
        const auto found = cache_.find(result.key);
        if (completion.session_id != gpu_session_id_ || found == cache_.end() || !accepting_requests_ ||
            result.key.project_uuid != active_project_uuid_ ||
            found->second.in_flight_generation != result.request_generation) {
            ++counters_.stale_results;
            continue;
        }
        CacheEntry& entry = found->second;
        entry.in_flight_generation = 0;
        if (result.ready_for_gpu()) {
            result.model_camera=entry.request.model_camera;
            entry.state = AssetPreviewState::ReadyForGpu;
            entry.metadata_payload = result.render_payload;
            entry.cpu_pixel_bytes = result.rgba8_pixels.size() +
                (result.render_payload
                    ? result.render_payload->estimated_bytes() : 0);
            entry.memory_bytes = entry.cpu_pixel_bytes + entry.gpu_image_bytes;
            ready_for_gpu_queue_.push_back(std::move(result));
        } else {
            entry.state = result.state == AssetPreviewState::Cancelled
                ? AssetPreviewState::Cancelled : AssetPreviewState::Failed;
            entry.error = std::move(result.error);
        }
    }
    enforce_cache_budget_locked();
    return consumed;
}

std::vector<AssetPreviewCpuResult> AssetPreviewService::take_ready_for_gpu(
    std::size_t budget, std::optional<AssetPreviewType> type) {
    std::lock_guard lock(mutex_);
    std::vector<AssetPreviewCpuResult> results;
    results.reserve(std::min(budget, ready_for_gpu_queue_.size()));
    while (results.size() < budget && !ready_for_gpu_queue_.empty() &&
        rendered_previews_this_frame_ <
            config_.maximum_offscreen_renders_per_frame) {
        const auto eligible=[&](const auto& result){
            const auto entry=cache_.find(result.key);
            return (!type || result.key.preview_type==*type) && (entry==cache_.end() ||
                !entry->second.request.realtime || entry->second.model_visible);
        };
        auto best = std::find_if(ready_for_gpu_queue_.begin(), ready_for_gpu_queue_.end(),eligible);
        if (best == ready_for_gpu_queue_.end()) break;
        for (auto it = std::next(best); it != ready_for_gpu_queue_.end(); ++it) {
            if(!eligible(*it))continue;
            const auto left = cache_.find(it->key);
            const auto right = cache_.find(best->key);
            if (left != cache_.end() && right != cache_.end() &&
                left->second.request.priority < right->second.request.priority)
                best = it;
        }
        const std::size_t upload_bytes = best->rgba8_pixels.size();
        if (upload_bytes > 0 && uploaded_bytes_this_frame_ + upload_bytes >
                config_.maximum_upload_bytes_per_frame)
            break;
        auto result = std::move(*best);
        ready_for_gpu_queue_.erase(best);
        const auto found = cache_.find(result.key);
        if (found == cache_.end() ||
            found->second.generation != result.request_generation) {
            ++counters_.stale_results;
            continue;
        }
        found->second.state = AssetPreviewState::Rendering;
        uploaded_bytes_this_frame_ += upload_bytes;
        ++rendered_previews_this_frame_;
        results.push_back(std::move(result));
    }
    return results;
}

std::vector<AssetPreviewHandle>
AssetPreviewService::take_retired_gpu_handles(std::optional<bool> model_handles) {
    std::lock_guard lock(mutex_);
    std::vector<AssetPreviewHandle> handles;
    handles.reserve(retired_gpu_handles_.size());
    for(auto it=retired_gpu_handles_.begin();it!=retired_gpu_handles_.end();)
        if(!model_handles || bool(it->id&(uint64_t{1}<<63))==*model_handles){handles.push_back(*it);it=retired_gpu_handles_.erase(it);}
        else ++it;
    return handles;
}

bool AssetPreviewService::publish_ready(
    const AssetPreviewKey& key,
    std::uint64_t request_generation,
    AssetPreviewHandle handle,
    std::size_t gpu_bytes, AssetPreviewGpuPublication publication) {
    std::lock_guard lock(mutex_);
    const auto found = cache_.find(key);
    if (!handle.valid() || found == cache_.end() || !accepting_requests_ ||
        found->second.generation != request_generation ||
        found->second.state != AssetPreviewState::Rendering ||
        (found->second.request.realtime && !found->second.model_visible))
        return false;
    CacheEntry& entry = found->second;
    if (entry.handle.valid() && entry.handle != handle)
        retired_gpu_handles_.push_back(entry.handle);
    entry.handle = handle;
    publication.published=true;
    entry.gpu_publication=publication;
    entry.ready_generation = request_generation;
    entry.state = AssetPreviewState::Ready;
    entry.showing_stale_preview = false;
    entry.gpu_image_bytes = gpu_bytes;
    entry.memory_bytes = entry.cpu_pixel_bytes + entry.gpu_image_bytes;
    enforce_cache_budget_locked();
    return true;
}

bool AssetPreviewService::ready_handle_current(const AssetPreviewKey& key,uint64_t generation,AssetPreviewHandle handle) const {
    std::lock_guard lock(mutex_);const auto found=cache_.find(key);
    return accepting_requests_ && key.project_uuid==active_project_uuid_ && found!=cache_.end() &&
        found->second.state==AssetPreviewState::Ready && found->second.generation==generation && found->second.handle==handle;
}
bool AssetPreviewService::gpu_request_current(const AssetPreviewKey& key, uint64_t generation) const {
    std::lock_guard lock(mutex_);
    const auto found=cache_.find(key);
    return accepting_requests_ && active_project_uuid_==key.project_uuid &&
        found!=cache_.end() && found->second.generation==generation &&
        found->second.state==AssetPreviewState::Rendering &&
        (!found->second.request.realtime || found->second.model_visible);
}
void AssetPreviewService::set_model_preview_visible(const AssetPreviewKey& key,bool visible) {
    std::lock_guard lock(mutex_);const auto found=cache_.find(key);
    if(found!=cache_.end() && key.preview_type==AssetPreviewType::Model)found->second.model_visible=visible;
}
void AssetPreviewService::fail_gpu_request(const AssetPreviewKey& key, uint64_t generation, AssetPreviewError error) {
    std::lock_guard lock(mutex_);
    const auto found=cache_.find(key);
    if(found!=cache_.end() && found->second.generation==generation &&
       found->second.state==AssetPreviewState::Rendering) {
        found->second.state=AssetPreviewState::Failed;
        found->second.error=std::move(error);
    }
}

void AssetPreviewService::record_gpu_timings(
    double upload_ms, double render_ms) {
    std::lock_guard lock(mutex_);
    counters_.preview_upload_ms += std::max(0.0, upload_ms);
    counters_.preview_render_ms += std::max(0.0, render_ms);
}

void AssetPreviewService::invalidate_asset(
    std::string_view project_uuid,
    std::string_view asset_uuid,
    AssetPreviewInvalidationReason reason) {
    std::lock_guard lock(mutex_);
    for (auto& [key, entry] : cache_) {
        if (key.project_uuid != project_uuid || key.asset_uuid != asset_uuid)
            continue;
        // Ready content remains UUID-identical on move. Pending/failed work may
        // still hold an old immutable path snapshot: reject and rebind it.
        if (reason == AssetPreviewInvalidationReason::Moved && entry.state == AssetPreviewState::Ready) continue;
        ++entry.generation;
        entry.in_flight_generation = 0;
        entry.showing_stale_preview = entry.handle.valid() &&
            reason != AssetPreviewInvalidationReason::Deleted;
        if (reason == AssetPreviewInvalidationReason::Deleted) {
            if (entry.handle.valid()) retired_gpu_handles_.push_back(entry.handle);
            entry.handle = {};
            entry.state = AssetPreviewState::Cancelled;
            entry.error = make_error(AssetPreviewErrorType::AssetMissing,
                key.asset_uuid, "Asset was deleted.",
                "Preview invalidated by asset deletion.");
        } else {
            entry.state = AssetPreviewState::Stale;
        }
    }
}

void AssetPreviewService::invalidate_resolved_path(std::string_view project_uuid,
    const std::filesystem::path& path, AssetPreviewInvalidationReason reason) {
    std::vector<std::string> uuids;
    {
        std::lock_guard lock(mutex_);
        const auto normalized=path.lexically_normal();
        if(normalized.empty())return;
        for(const auto& [key,entry]:cache_) {
            if(key.project_uuid!=project_uuid || entry.request.resolved_input_path.empty())continue;
            const auto source=entry.request.resolved_input_path.lexically_normal();
            const auto relative=source.lexically_relative(normalized);
            const bool child=!relative.empty() && !relative.is_absolute() &&
                std::none_of(relative.begin(),relative.end(),[](const auto& part){return part=="..";});
            if((source==normalized || child) && std::find(uuids.begin(),uuids.end(),key.asset_uuid)==uuids.end())
                uuids.push_back(key.asset_uuid);
        }
    }
    // Path is only an event reconciliation hint. All invalidation remains UUID-based.
    for(const auto& uuid:uuids)invalidate_asset(project_uuid,uuid,reason);
}

void AssetPreviewService::invalidate_dependency(
    std::string_view project_uuid,
    std::string_view asset_uuid) {
    invalidate_asset(project_uuid, asset_uuid,
        AssetPreviewInvalidationReason::DependencyChanged);
}

void AssetPreviewService::begin_project_close(
    std::string_view project_uuid) {
    std::lock_guard lock(mutex_);
    if (project_uuid != active_project_uuid_) return;
    accepting_requests_ = false;
    counters_.cancelled_requests += request_queue_.size();
    request_queue_.clear();
    ready_for_gpu_queue_.clear();
    for (auto& [key, entry] : cache_) {
        ++entry.generation;
        entry.in_flight_generation = 0;
        entry.state = AssetPreviewState::Cancelled;
        if (entry.handle.valid()) retired_gpu_handles_.push_back(entry.handle);
        entry.handle = {};
    }
    cache_.clear();
}

bool AssetPreviewService::wait_for_idle(std::chrono::milliseconds timeout) {
    std::unique_lock lock(mutex_);
    return idle_available_.wait_for(lock, timeout, [this] {
        return request_queue_.empty() && active_worker_count_ == 0;
    });
}

void AssetPreviewService::shutdown() {
    {
        std::lock_guard lock(mutex_);
        if (stopping_) return;
        accepting_requests_ = false;
        stopping_ = true;
        counters_.cancelled_requests += request_queue_.size();
        request_queue_.clear();
    }
    work_available_.notify_all();
    for (auto& worker : workers_)
        if (worker.joinable()) worker.join();
    workers_.clear();
    std::lock_guard lock(mutex_);
    result_queue_.clear();
    ready_for_gpu_queue_.clear();
    for (const auto& [key, entry] : cache_)
        if (entry.handle.valid()) retired_gpu_handles_.push_back(entry.handle);
    cache_.clear();
}

AssetPreviewServiceStats AssetPreviewService::stats() const {
    std::lock_guard lock(mutex_);
    auto result = counters_;
    result.queued = request_queue_.size();
    result.cache_entries = cache_.size();
    for (const auto& [key, entry] : cache_) {
        result.cache_bytes += entry.memory_bytes;
        result.preview_cpu_bytes += entry.cpu_pixel_bytes;
        result.preview_gpu_bytes += entry.gpu_image_bytes;
        switch (entry.state) {
        case AssetPreviewState::Preparing:
            ++result.preparing;
            ++result.preview_in_flight;
            break;
        case AssetPreviewState::ReadyForGpu:
            ++result.ready_for_gpu;
            ++result.preview_in_flight;
            break;
        case AssetPreviewState::Rendering:
            ++result.preview_in_flight;
            break;
        case AssetPreviewState::Ready: ++result.ready; break;
        case AssetPreviewState::Failed: ++result.failed; break;
        default: break;
        }
    }
    return result;
}

std::optional<EditorTaskViewModel> AssetPreviewService::task_view_model() const {
    const auto current = stats();
    const std::size_t active = current.queued + current.preparing +
        current.ready_for_gpu;
    if (active == 0 && current.failed == 0) return std::nullopt;
    EditorTaskViewModel task;
    task.task_id = "asset-preview:summary";
    task.task_type = EditorTaskType::AssetPreview;
    task.display_name = "Asset previews";
    task.state = current.failed > 0 && active == 0
        ? EditorTaskState::Failed : EditorTaskState::Running;
    task.progress_known = false;
    task.can_cancel = false;
    if (task.state == EditorTaskState::Failed)
        task.error = "One or more asset previews failed.";
    return task;
}

void AssetPreviewService::enforce_cache_budget_locked() {
    auto bytes = [this](bool gpu) {
        std::size_t total = 0;
        for (const auto& [key, entry] : cache_)
            total += gpu ? entry.gpu_image_bytes : entry.cpu_pixel_bytes;
        return total;
    };
    while (cache_.size() > config_.maximum_cache_entries ||
        (config_.maximum_cache_bytes > 0 &&
         bytes(false) + bytes(true) > config_.maximum_cache_bytes) ||
        bytes(false) > config_.maximum_cpu_pixel_bytes ||
        bytes(true) > config_.maximum_gpu_image_bytes) {
        auto victim = cache_.end();
        for (auto it = cache_.begin(); it != cache_.end(); ++it) {
            const bool in_flight = it->second.state == AssetPreviewState::Queued ||
                it->second.state == AssetPreviewState::Preparing ||
                it->second.state == AssetPreviewState::Rendering;
            if (in_flight) continue;
            if (victim == cache_.end() ||
                it->second.request.priority > victim->second.request.priority ||
                (it->second.request.priority == victim->second.request.priority &&
                 it->second.last_access < victim->second.last_access))
                victim = it;
        }
        if (victim == cache_.end()) break;
        // ReadyForGpu owns its pixels in this queue as well as cache metadata.
        // Without an attached GPU consumer, eviction must release both owners
        // or the newly-driven application session could exceed its CPU budget.
        std::erase_if(ready_for_gpu_queue_, [&](const AssetPreviewCpuResult& result) {
            return result.key == victim->first;
        });
        if (victim->second.handle.valid())
            retired_gpu_handles_.push_back(victim->second.handle);
        cache_.erase(victim);
        ++counters_.evicted_entries;
    }
}

AssetPreviewHandle AssetPreviewService::find_stale_handle_locked(
    const AssetPreviewKey& key) const {
    for (const auto& [candidate_key, entry] : cache_) {
        if (candidate_key.project_uuid == key.project_uuid &&
            candidate_key.asset_uuid == key.asset_uuid &&
            candidate_key.preview_type == key.preview_type &&
            candidate_key.preview_settings_generation == key.preview_settings_generation &&
            candidate_key.width == key.width &&
            candidate_key.height == key.height && entry.handle.valid())
            return entry.handle;
    }
    return {};
}

AssetPreviewError AssetPreviewService::make_error(
    AssetPreviewErrorType type,
    std::string_view asset_uuid,
    std::string user_message,
    std::string trace_detail) {
    return {type, std::move(user_message), std::string(asset_uuid),
        std::move(trace_detail)};
}

} // namespace nexus::editor::preview

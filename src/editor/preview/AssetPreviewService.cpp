#include "AssetPreviewService.h"
#include "../../core/ResourceCommitBudget.h"
#include "../../core/FrameDiagnostics.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <iterator>
#include <set>
#include <utility>
#include <limits>

namespace sentwin::editor::preview {
namespace {
size_t request_bytes(const AssetPreviewRequest& r) {
    size_t bytes=sizeof(r)+r.key.project_uuid.capacity()+r.key.asset_uuid.capacity()+r.resolved_input_path.native().capacity()*sizeof(std::filesystem::path::value_type)+
        r.dependencies.capacity()*sizeof(std::string);
    for(const auto& id:r.dependencies)bytes+=id.capacity();
    return bytes;
}
struct BudgetedPayload {
    std::shared_ptr<PreviewMemoryLease> lease;
    std::shared_ptr<const IAssetPreviewCpuPayload> payload;
};
}

AssetPreviewService::AssetPreviewService(
    std::shared_ptr<AssetPreviewRegistry> registry,
    AssetPreviewServiceConfig config)
    : registry_(std::move(registry)), config_(config) {
    if (!registry_) registry_ = std::make_shared<AssetPreviewRegistry>();
    if(!config_.resource_admission)config_.resource_admission=core::resource_work_admission();
    const auto admission_limits=config_.resource_admission->limits();
    config_.worker_count=std::clamp<std::size_t>(config_.worker_count,1,
        std::min({admission_limits.total,admission_limits.cpu,admission_limits.concurrent[size_t(core::ResourceWorkKind::PreviewPrepare)]}));
    config_.maximum_queued_tasks =
        std::max<std::size_t>(1, config_.maximum_queued_tasks);
    config_.maximum_cache_entries =
        std::max<std::size_t>(1, config_.maximum_cache_entries);
    config_.maximum_failed_entries=std::clamp<size_t>(config_.maximum_failed_entries,1,config_.maximum_cache_entries);
    config_.failed_eviction_cooldown=std::max(std::chrono::milliseconds(1),config_.failed_eviction_cooldown);
    if(!config_.admission_clock)config_.admission_clock=std::chrono::steady_clock::now;
    config_.demand_grace=std::max(std::chrono::milliseconds(1),config_.demand_grace);
    config_.prefetch_keepalive=std::max(config_.demand_grace,config_.prefetch_keepalive);
    config_.demand_expirations_per_frame=std::max<size_t>(1,config_.demand_expirations_per_frame);
    config_.maximum_consumer_leases=std::max<size_t>(1,config_.maximum_consumer_leases);
    config_.completion_budget_per_pump =
        std::max<std::size_t>(1, config_.completion_budget_per_pump);
    config_.maximum_offscreen_renders_per_frame =
        std::max<std::size_t>(1, config_.maximum_offscreen_renders_per_frame);
    workers_.reserve(config_.worker_count);
    preparation_memory_->limit=config_.maximum_preparation_bytes;
    output_memory_->limit=config_.maximum_cpu_pixel_bytes;
    if(config_.maximum_cache_bytes)output_memory_->limit=std::min(output_memory_->limit,config_.maximum_cache_bytes);
    for (std::size_t i = 0; i < config_.worker_count; ++i)
        workers_.emplace_back([this] { worker_loop(); });
}

AssetPreviewService::~AssetPreviewService() { shutdown(); }

AssetPreviewService::Totals AssetPreviewService::contribution(const CacheEntry& e) {
    Totals v{};
    v[CpuBytes]=e.cpu_pixel_bytes;v[GpuBytes]=e.gpu_image_bytes;v[CacheBytes]=e.memory_bytes;
    v[WaitingBytes]=e.state==AssetPreviewState::Waiting?e.cpu_pixel_bytes:0;
    v[ReadyGpu]=e.state==AssetPreviewState::ReadyForGpu;v[ReadyCount]=e.state==AssetPreviewState::Ready;
    v[FailedCount]=e.state==AssetPreviewState::Failed;v[WaitingCount]=e.state==AssetPreviewState::Waiting;
    v[InFlightCount]=e.state==AssetPreviewState::Preparing||e.state==AssetPreviewState::ReadyForGpu||
        e.state==AssetPreviewState::Rendering||(e.state==AssetPreviewState::Waiting&&e.gpu_waiting);
    v[TerminalCount]=e.state==AssetPreviewState::Failed||(e.state==AssetPreviewState::Cancelled&&!e.demand_cancelled)||
        (e.state==AssetPreviewState::Waiting&&!e.queue_waiting&&!e.gpu_waiting);
    v[DemandKeys]=!e.consumers.empty();return v;
}

void AssetPreviewService::account_entry_locked(CacheEntry& e) {
    const auto next=contribution(e);
    for(size_t i=0;i<TotalCount;++i){totals_[i]-=e.accounted[i];totals_[i]+=next[i];}
    e.accounted=next;
}

void AssetPreviewService::erase_entry_locked(const AssetPreviewKey& key) {
    const auto found=cache_.find(key);if(found==cache_.end())return;
    forget_demands_locked(found->second);
    for(size_t i=0;i<TotalCount;++i)totals_[i]-=found->second.accounted[i];
    maintenance_order_.erase(found->second.maintenance_position);
    queue_waiters_.erase(key);cache_.erase(found);
}

void AssetPreviewService::activate_project(
    std::string project_uuid,
    std::uint64_t lifecycle_operation_token) {
    std::lock_guard lock(mutex_);
    if (active_project_uuid_ != project_uuid ||
        lifecycle_operation_token_ != lifecycle_operation_token) {
        static std::atomic<uint64_t> next_gpu_session{1};
        gpu_session_id_=next_gpu_session.fetch_add(1);
        for (auto& [key, entry] : cache_) {
            cancel_entry_locked(key,entry,AssetPreviewCancelReason::ProjectClose);
            if (entry.handle.valid()) retired_gpu_handles_.push_back(entry.handle);
        }
        cache_.clear();totals_={};maintenance_order_.clear();queued_bytes_=0;cache_checks_left_=64;
        demand_deadlines_.clear();queue_waiters_.clear();gpu_work_.clear();
        failed_admission_not_before_={};
    }
    active_project_uuid_ = std::move(project_uuid);
    lifecycle_operation_token_ = lifecycle_operation_token;
    accepting_requests_ = !active_project_uuid_.empty() && !stopping_;
}

AssetPreviewQueryResult AssetPreviewService::query_or_schedule(
    AssetPreviewRequest request) {
    core::diagnostics::Scope profile(core::diagnostics::Stage::PreviewQuery);
    std::lock_guard lock(mutex_);
    return query_or_schedule_locked(std::move(request));
}

void AssetPreviewService::renew_demand_locked(const AssetPreviewKey& key,CacheEntry& entry,const AssetPreviewRequest& request) {
    const auto old_priority=entry.request.priority;
    const auto expires=config_.admission_clock()+(request.consumer_id?config_.demand_grace:config_.prefetch_keepalive);
    auto found=entry.consumers.find(request.consumer_id);
    if(found!=entry.consumers.end())demand_deadlines_.erase(found->second.deadline);
    auto deadline=demand_deadlines_.emplace(expires,std::pair{key,request.consumer_id});
    entry.consumers.insert_or_assign(request.consumer_id,Demand{request.priority,deadline});
    entry.request.priority=request.priority;
    for(const auto& [id,demand]:entry.consumers)entry.request.priority=std::min(entry.request.priority,demand.priority);
    account_entry_locked(entry);
    if(old_priority!=entry.request.priority) {
        if(entry.admission)entry.admission->priority(entry.request.priority==AssetPreviewPriority::Inspector?core::ResourceWorkPriority::Foreground:
            entry.request.priority==AssetPreviewPriority::ProjectVisible?core::ResourceWorkPriority::Visible:core::ResourceWorkPriority::Background);
        for(auto& work:request_queue_)if(work.request.key==key)work.request.priority=entry.request.priority;
        std::stable_sort(request_queue_.begin(),request_queue_.end(),[](const auto& a,const auto& b){
            return a.request.priority!=b.request.priority?a.request.priority<b.request.priority:a.sequence<b.sequence;
        });
    }
}

void AssetPreviewService::forget_demands_locked(CacheEntry& entry) {
    for(const auto& [id,demand]:entry.consumers)demand_deadlines_.erase(demand.deadline);
    entry.consumers.clear();
    account_entry_locked(entry);
}

void AssetPreviewService::release_consumer(uint64_t consumer_id) {
    std::lock_guard lock(mutex_);
    // Release is an occasional UI event, visiting live leases only, never cached history.
    const auto expires=config_.admission_clock()+config_.demand_grace;
    for(auto it=demand_deadlines_.begin();it!=demand_deadlines_.end();) {
        if(it->second.second!=consumer_id || it->first<=expires){++it;continue;}
        const auto identity=it->second;auto found=cache_.find(identity.first);
        it=demand_deadlines_.erase(it);
        if(found!=cache_.end()) {
            auto deadline=demand_deadlines_.emplace(expires,identity);
            found->second.consumers.at(consumer_id).deadline=deadline;
        }
    }
}

void AssetPreviewService::cancel_entry_locked(const AssetPreviewKey& key,CacheEntry& entry,AssetPreviewCancelReason reason) {
    if(entry.admission){entry.admission->cancel();entry.admission.reset();}
    if (entry.diagnostics) {
        const auto why = reason == AssetPreviewCancelReason::NoConsumers ? core::diagnostics::TaskReason::NoConsumers :
            reason == AssetPreviewCancelReason::Superseded ? core::diagnostics::TaskReason::Superseded : core::diagnostics::TaskReason::UserOrLifecycle;
        entry.diagnostics->cancel_requested(why);
        if (entry.diagnostics->status() != core::diagnostics::TaskState::Running) entry.diagnostics->finish(core::diagnostics::TaskState::Cancelled, why);
    }
    const auto stage=entry.state==AssetPreviewState::Queued || entry.queue_waiting?0u:
        entry.state==AssetPreviewState::Preparing?1u:
        entry.state==AssetPreviewState::ReadyForGpu || entry.state==AssetPreviewState::Rendering || entry.gpu_waiting?2u:3u;
    ++counters_.cancellations[static_cast<size_t>(reason)];++counters_.cancellation_stages[stage];
    ++counters_.cancelled_requests;
    if(entry.request.preparation_cancelled)entry.request.preparation_cancelled->store(true);
    entry.generation=++request_generation_sequence_;entry.in_flight_generation=0;
    entry.queue_waiting=entry.gpu_waiting=false;queue_waiters_.erase(key);
    std::erase_if(request_queue_,[&](const auto& item){if(item.request.key!=key)return false;queued_bytes_-=request_bytes(item.request);return true;});
    counters_.stale_results+=std::erase_if(result_queue_,[&](const auto& item){
        if(item.result.key!=key)return false;completion_bytes_-=item.bytes;return true;});
    counters_.stale_results+=std::erase_if(ready_for_gpu_queue_,[&](const auto& item){return item.key==key;});
    entry.metadata_payload.reset();entry.memory_lease.reset();entry.cpu_pixel_bytes=0;entry.memory_bytes=entry.gpu_image_bytes;
    entry.request.material_override.reset();
    entry.state=AssetPreviewState::Cancelled;entry.demand_cancelled=reason==AssetPreviewCancelReason::NoConsumers;
    entry.error=make_error(AssetPreviewErrorType::Cancelled,key.asset_uuid,"Preview demand ended.","No CPU/GPU publication is allowed for this cancelled request.");
    account_entry_locked(entry);
    work_available_.notify_all();idle_available_.notify_all();
}

bool AssetPreviewService::retry(AssetPreviewRequest request,uint64_t observed_generation) {
    std::lock_guard lock(mutex_);
    if(!accepting_requests_ || !request.valid() || request.key.project_uuid!=active_project_uuid_ ||
        request.project_lifecycle_operation_token!=lifecycle_operation_token_)return false;
    const auto found=cache_.find(request.key);
    if(found==cache_.end()) {if(observed_generation!=0)return false;}
    else {
        AssetPreviewQueryResult current;current.state=found->second.state;current.error=found->second.error;
        if(found->second.superseded || found->second.generation!=observed_generation || !preview_request_retryable(current))return false;
    }
    const auto result=query_or_schedule_locked(std::move(request),true);
    return result.generation!=0 && result.generation!=observed_generation;
}

AssetPreviewQueryResult AssetPreviewService::query_or_schedule_locked(AssetPreviewRequest request,bool explicit_retry,bool renew_demand) {
    AssetPreviewQueryResult query;
    if (!request.valid()) {
        query.state = AssetPreviewState::Failed;
        query.error = make_error(AssetPreviewErrorType::InvalidRequest,
            request.key.asset_uuid, "Invalid asset preview request.",
            "The preview key or request generation is invalid.");
        return query;
    }
    if(request.request_generation==std::numeric_limits<uint64_t>::max() ||
        request_generation_sequence_>=std::numeric_limits<uint64_t>::max()-1) {
        query.state=AssetPreviewState::Failed;query.error=make_error(AssetPreviewErrorType::GenerationExpired,
            request.key.asset_uuid,"Preview request generation exhausted.","Refusing identity wraparound.");return query;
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
    if(renew_demand && demand_deadlines_.size()>=config_.maximum_consumer_leases) {
        const auto existing=cache_.find(request.key);
        if(existing==cache_.end() || !existing->second.consumers.contains(request.consumer_id)) {
            query.state=AssetPreviewState::Waiting;
            query.error=make_error(AssetPreviewErrorType::CapacityUnavailable,request.key.asset_uuid,
                "Preview consumer capacity is occupied.","No new consumer or task registered; existing leases can still renew.");
            return query;
        }
    }

    if(request.key.preview_type==AssetPreviewType::Material && !cache_.contains(request.key))
        for(const auto& [key,cached]:cache_)if(key.project_uuid==request.key.project_uuid && key.asset_uuid==request.key.asset_uuid &&
            key.preview_type==request.key.preview_type && key.content_generation>request.key.content_generation) {
            query.state=AssetPreviewState::Stale;query.error=make_error(AssetPreviewErrorType::GenerationExpired,
                key.asset_uuid,"Material preview request expired.","A newer content publication exists.");return query;
        }
    AssetPreviewHandle stale_material;
    size_t stale_material_bytes=0;
    if(auto found=cache_.find(request.key);found!=cache_.end() && found->second.superseded) {
        query.state=AssetPreviewState::Stale;query.error=make_error(AssetPreviewErrorType::GenerationExpired,request.key.asset_uuid,
            "Preview content generation was superseded.","Build a request from the current asset/dependency identity.");return query;
    }
    if(!explicit_retry)if(auto found=cache_.find(request.key);found!=cache_.end()) {
        auto& e=found->second;
        if(e.demand_cancelled && e.consumers.empty()) {
            e.schedule_reason="DemandReturn";
            // A newly visible consumer can resume a demand cancellation, not a failure.
            e.demand_cancelled=false;e.state=AssetPreviewState::Stale;e.error={};
        }
        if(e.state==AssetPreviewState::Failed || e.state==AssetPreviewState::Cancelled ||
            (e.state==AssetPreviewState::Waiting && !e.queue_waiting && !e.gpu_waiting)) {
            if(renew_demand)renew_demand_locked(request.key,e,request);
            e.last_access=++access_sequence_;e.request.priority=std::min(e.request.priority,request.priority);
            query.state=e.state;query.error=e.error;query.generation=e.generation;query.handle=e.handle;
            query.ready_generation=e.ready_generation;query.showing_stale_preview=e.showing_stale_preview;
            query.gpu_publication=e.gpu_publication;return query;
        }
    }
    if(!explicit_retry && !cache_.contains(request.key) && config_.admission_clock()<failed_admission_not_before_) {
        const bool changed=std::any_of(cache_.begin(),cache_.end(),[&](const auto& row) {
            const auto& k=row.first;return k.project_uuid==request.key.project_uuid && k.asset_uuid==request.key.asset_uuid &&
                (k.artifact_generation!=request.key.artifact_generation || k.content_generation!=request.key.content_generation ||
                 k.dependency_generation!=request.key.dependency_generation);
        });
        if(!changed) {
            ++counters_.suppressed_admissions;query.state=AssetPreviewState::Waiting;
            query.error=make_error(AssetPreviewErrorType::AdmissionSuppressed,request.key.asset_uuid,
                "Preview admission is cooling down after failure-record eviction.","No job scheduled; retry explicitly or wait for the Project admission cooldown.");return query;
        }
    }
    if(!cache_.contains(request.key) && cache_.size()>=config_.maximum_cache_entries) {
        enforce_cache_budget_locked(1);
        if(cache_.size()>=config_.maximum_cache_entries) {
            query.state=AssetPreviewState::Waiting;
            query.error=make_error(AssetPreviewErrorType::CapacityUnavailable,request.key.asset_uuid,
                "Preview cache capacity is occupied.","Bounded maintenance resumes on a later frame; no worker or result allocated.");
            return query;
        }
    }
    auto [found, inserted] = cache_.try_emplace(request.key);
    CacheEntry& entry = found->second;
    if(inserted){maintenance_order_.push_back(request.key);entry.maintenance_position=std::prev(maintenance_order_.end());}
    if(renew_demand)renew_demand_locked(request.key,entry,request);
    request.priority=entry.request.priority;
    if(explicit_retry){++entry.retries;entry.schedule_reason="ExplicitRetry";}
    if(explicit_retry && !inserted) {
        if(entry.request.preparation_cancelled)entry.request.preparation_cancelled->store(true);
        std::erase_if(request_queue_,[&](const auto& item){if(item.request.key!=request.key)return false;queued_bytes_-=request_bytes(item.request);return true;});
        std::erase_if(ready_for_gpu_queue_,[&](const auto& item){return item.key==request.key;});
        entry.in_flight_generation=0;entry.state=AssetPreviewState::Stale;entry.error={};
        entry.queue_waiting=entry.gpu_waiting=false;
        entry.demand_cancelled=false;queue_waiters_.erase(request.key);
        entry.metadata_payload.reset();entry.memory_lease.reset();entry.cpu_pixel_bytes=0;entry.memory_bytes=entry.gpu_image_bytes;
    }
    if (!inserted && request.priority < entry.request.priority) {
        entry.request.priority = request.priority;
        for (auto& work : request_queue_)
            if (work.request.key == request.key) work.request.priority = request.priority;
        std::stable_sort(request_queue_.begin(),request_queue_.end(),[](const WorkItem& a,const WorkItem& b) {
            return a.request.priority != b.request.priority ? a.request.priority < b.request.priority : a.sequence < b.sequence;
        });
    }
    const bool resume_render=!entry.model_visible && (entry.state==AssetPreviewState::Rendering || entry.gpu_waiting);
    if(request.realtime && request.key.preview_type==AssetPreviewType::Model) {
        entry.model_visible=true;entry.request.realtime=true;
    }
    if(!inserted && request.key.preview_type==AssetPreviewType::Model && request.realtime &&
        (entry.request.model_camera!=request.model_camera || resume_render)) {
        entry.request.model_camera=request.model_camera;
        if(entry.metadata_payload && (entry.state==AssetPreviewState::Ready ||
            entry.state==AssetPreviewState::Rendering || entry.state==AssetPreviewState::ReadyForGpu || entry.gpu_waiting)) {
            // Camera-only redraw reuses immutable low-LOD geometry: no worker I/O.
            entry.schedule_reason="CameraRedraw";
            entry.generation=std::max(entry.generation+1,++request_generation_sequence_);
            request_generation_sequence_=entry.generation;
            entry.in_flight_generation=0;entry.state=AssetPreviewState::ReadyForGpu;
            entry.gpu_waiting=false;entry.error={};
            entry.showing_stale_preview=entry.handle.valid();
            std::erase_if(ready_for_gpu_queue_,[&](const auto& result){return result.key==request.key;});
            AssetPreviewCpuResult redraw;redraw.key=request.key;redraw.request_generation=entry.generation;
            redraw.state=AssetPreviewState::ReadyForGpu;redraw.render_payload=entry.metadata_payload;
            redraw.model_camera=request.model_camera;ready_for_gpu_queue_.push_back(std::move(redraw));
        }
    }
    if(inserted) {
        // Retain the last image, but expire every obsolete CPU/GPU binding attempt.
        for(auto& [key,older]:cache_)
            if(key!=request.key && key.project_uuid==request.key.project_uuid &&
                key.asset_uuid==request.key.asset_uuid && key.preview_type==request.key.preview_type &&
                (key.content_generation!=request.key.content_generation || key.dependency_generation!=request.key.dependency_generation ||
                 key.artifact_generation!=request.key.artifact_generation)) {
                cancel_entry_locked(key,older,AssetPreviewCancelReason::Superseded);
                forget_demands_locked(older);older.state=AssetPreviewState::Stale;
                older.superseded=true;older.queue_waiting=older.gpu_waiting=false;
                if(older.request.preparation_cancelled)older.request.preparation_cancelled->store(true);
                older.metadata_payload.reset();older.memory_lease.reset();older.cpu_pixel_bytes=0;older.memory_bytes=older.gpu_image_bytes;
                if(key.preview_type==AssetPreviewType::Material && older.handle.valid() &&
                    key.width==request.key.width && key.height==request.key.height && key.preview_settings_generation==request.key.preview_settings_generation) {
                    // Transfer (not alias) the last image while the new key is
                    // Queued/Rendering. It is explicitly stale, never a Ready
                    // hit for the edited value; only one cache entry owns it.
                    stale_material=older.handle;stale_material_bytes=older.gpu_image_bytes;
                    older.handle={};older.gpu_image_bytes=0;older.showing_stale_preview=false;
                    older.memory_bytes=older.cpu_pixel_bytes;
                }
                account_entry_locked(older);
            }
        std::erase_if(request_queue_,[&](const WorkItem& work) {
            const bool obsolete=work.request.key.asset_uuid==request.key.asset_uuid &&
                work.request.key.project_uuid==request.key.project_uuid &&
                work.request.key.preview_type==request.key.preview_type &&
                (work.request.key.content_generation!=request.key.content_generation || work.request.key.artifact_generation!=request.key.artifact_generation ||
                 work.request.key.dependency_generation!=request.key.dependency_generation);
            if(obsolete)queued_bytes_-=request_bytes(work.request);return obsolete;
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
        entry.handle = request.key.preview_type==AssetPreviewType::Material?stale_material:find_stale_handle_locked(request.key);
        if(stale_material.valid()){entry.gpu_image_bytes=stale_material_bytes;entry.memory_bytes=entry.cpu_pixel_bytes+entry.gpu_image_bytes;}
        entry.showing_stale_preview = entry.handle.valid();
    }

    const bool needs_schedule = inserted ||
        entry.state == AssetPreviewState::NotRequested ||
        entry.state == AssetPreviewState::Stale;
    if (needs_schedule) {
        if(!entry.queue_waiting || explicit_retry) {
            entry.generation = std::max({entry.generation + (inserted ? 0u : 1u),
                request.request_generation,++request_generation_sequence_});
            request_generation_sequence_=entry.generation;
        }
        entry.request=request;entry.request.request_generation=entry.generation;
        entry.queue_waiting=entry.gpu_waiting=false;
        const auto queued_bytes=queued_bytes_;
        const auto incoming_bytes=request_bytes(request);
        if (request_queue_.size() >= config_.maximum_queued_tasks ||
            queued_bytes>config_.maximum_queued_request_bytes || incoming_bytes>config_.maximum_queued_request_bytes-queued_bytes) {
            const bool hard=incoming_bytes>config_.maximum_queued_request_bytes;
            entry.state = hard?AssetPreviewState::Failed:AssetPreviewState::Waiting;
            entry.queue_waiting=!hard;
            if(!hard)queue_waiters_.insert(request.key);
            entry.error = make_error(hard?AssetPreviewErrorType::BudgetExceeded:AssetPreviewErrorType::CapacityUnavailable,
                request.key.asset_uuid, "Asset preview queue is full.",
                "maximum_queued_tasks was reached.");
            ++counters_.budget_rejections;
        } else {
            queue_waiters_.erase(request.key);
            entry.request = request;
            entry.request.preparation_limits.working_bytes=std::min(config_.maximum_preparation_bytes_per_request,config_.maximum_preparation_bytes);
            entry.request.preparation_limits.result_bytes=output_memory_->limit;
            entry.request.preparation_limits.geometry_bytes=std::min(config_.maximum_model_geometry_bytes,config_.maximum_upload_bytes_per_frame);
            entry.request.preparation_cancelled=std::make_shared<std::atomic<bool>>(false);
            entry.request.preparation_limits.cancelled=entry.request.preparation_cancelled;
            entry.request.request_generation = entry.generation;
            entry.in_flight_generation = entry.generation;
            entry.state = AssetPreviewState::Queued;
            entry.error = {};
            WorkItem item{entry.request,
                registry_->provider_for(request.asset_type), ++work_sequence_};
            item.session_id = gpu_session_id_;
            entry.diagnostics = item.diagnostics = core::diagnostics::make_task_trace();
            if (item.diagnostics) item.diagnostics->queue(core::diagnostics::TaskType::PreviewCpu,
                {core::diagnostics::diagnostic_identity(request.key.project_uuid.c_str()),0,request.project_lifecycle_operation_token,entry.generation},
                entry.request.preparation_limits.working_bytes);
            if(request.key.preview_type==AssetPreviewType::Material && !request.material_override)
                item.not_before=std::chrono::steady_clock::now()+config_.material_debounce;
            const auto position = std::find_if(request_queue_.begin(),
                request_queue_.end(), [&](const WorkItem& queued) {
                    if (item.request.priority != queued.request.priority)
                        return item.request.priority < queued.request.priority;
                    return item.sequence < queued.sequence;
                });
            queued_bytes_+=request_bytes(item.request);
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
    account_entry_locked(entry);
    if(inserted || explicit_retry)enforce_cache_budget_locked();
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
    core::diagnostics::Scope profile(core::diagnostics::Stage::PreviewMaintenance);
    std::lock_guard lock(mutex_);
    uploaded_bytes_this_frame_ = 0;
    rendered_previews_this_frame_ = 0;
    cache_checks_left_=64;
    const auto now=config_.admission_clock();
    size_t expired=0;
    while(!demand_deadlines_.empty() && demand_deadlines_.begin()->first<=now && expired++<config_.demand_expirations_per_frame) {
        const auto identity=demand_deadlines_.begin()->second;
        demand_deadlines_.erase(demand_deadlines_.begin());++counters_.demand_deadline_visits;++counters_.demand_expirations;
        auto found=cache_.find(identity.first);if(found==cache_.end())continue;
        auto& entry=found->second;entry.consumers.erase(identity.second);account_entry_locked(entry);
        if(entry.consumers.empty()) {
            if(entry.state==AssetPreviewState::Queued || entry.state==AssetPreviewState::Preparing ||
                entry.state==AssetPreviewState::ReadyForGpu || entry.state==AssetPreviewState::Rendering || entry.state==AssetPreviewState::Waiting)
                cancel_entry_locked(identity.first,entry,AssetPreviewCancelReason::NoConsumers);
        } else {
            entry.request.priority=AssetPreviewPriority::WarmCache;
            for(const auto& [id,demand]:entry.consumers)entry.request.priority=std::min(entry.request.priority,demand.priority);
            for(auto& work:request_queue_)if(work.request.key==identity.first)work.request.priority=entry.request.priority;
        }
    }
    if(expired)std::stable_sort(request_queue_.begin(),request_queue_.end(),[](const auto& a,const auto& b){
        return a.request.priority!=b.request.priority?a.request.priority<b.request.priority:a.sequence<b.sequence;
    });
    // Only queue-slot waits progress automatically. Provider/capacity failures
    // require explicit retry or content invalidation; queries never poll them.
    std::vector<AssetPreviewRequest> available;
    if(accepting_requests_ && request_queue_.size()<config_.maximum_queued_tasks)
        for(const auto& key:queue_waiters_)if(auto found=cache_.find(key);found!=cache_.end() && !found->second.consumers.empty())available.push_back(found->second.request);
    std::stable_sort(available.begin(),available.end(),[](const auto& a,const auto& b){return a.priority!=b.priority?a.priority<b.priority:a.request_generation<b.request_generation;});
    for(auto& request:available) {
        auto found=cache_.find(request.key);if(found==cache_.end())continue;
        const auto bytes=queued_bytes_;
        if(request_queue_.size()>=config_.maximum_queued_tasks || bytes>config_.maximum_queued_request_bytes ||
            request_bytes(request)>config_.maximum_queued_request_bytes-bytes)continue;
        found->second.state=AssetPreviewState::Stale;
        query_or_schedule_locked(std::move(request),false,false);
    }
    enforce_cache_budget_locked();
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
        std::shared_ptr<PreviewMemoryLease> preparation;
        core::ResourceWorkPermit permit;
        {
            std::unique_lock lock(mutex_);
            work_available_.wait(lock,
                [this] { return stopping_ || !request_queue_.empty(); });
            if (stopping_ && request_queue_.empty()) return;
            if(result_queue_.size()>=std::max(size_t(1),config_.completion_high_water_count) ||
                completion_bytes_>=std::max(size_t(1),config_.completion_high_water_bytes)) {
                // No provider/validation rerun and no new task while commit is
                // congested. Existing owner/cancel CV wakes us after drain.
                work_available_.wait(lock,[this]{return stopping_||request_queue_.empty()||
                    (result_queue_.size()<std::max(size_t(1),config_.completion_high_water_count)&&
                     completion_bytes_<std::max(size_t(1),config_.completion_high_water_bytes));});
                continue;
            }
            const auto now=std::chrono::steady_clock::now();
            auto ready=std::find_if(request_queue_.begin(),request_queue_.end(),
                [&](const WorkItem& item){return item.not_before<=now;});
            if(ready==request_queue_.end()) {
                const auto next=std::min_element(request_queue_.begin(),request_queue_.end(),
                    [](const WorkItem& a,const WorkItem& b){return a.not_before<b.not_before;});
                const auto deadline=next->not_before;
                work_available_.wait_until(lock,deadline);continue;
            }
            // Preserve priority, but give an older lower class one turn after
            // eight higher-priority starts under continuous Inspector traffic.
            if(cpu_priority_streak_>=8) {
                auto lower=request_queue_.end();
                for(auto it=request_queue_.begin();it!=request_queue_.end();++it)
                    if(it->not_before<=now && it->request.priority>ready->request.priority &&
                        (lower==request_queue_.end() || it->sequence<lower->sequence))lower=it;
                if(lower!=request_queue_.end())ready=lower;
            }
            // A previously granted lower-priority task cannot be stranded by a
            // newer Inspector request waiting for that very same category slot.
            const auto granted=std::find_if(request_queue_.begin(),request_queue_.end(),[&](const WorkItem& item){
                return item.not_before<=now&&item.admission&&item.admission->phase()==core::ResourceAdmissionPhase::Granted;});
            if(granted!=request_queue_.end())ready=granted;
            const auto owner=cache_.find(ready->request.key);
            if(owner==cache_.end() || owner->second.in_flight_generation!=ready->request.request_generation) {
                queued_bytes_-=request_bytes(ready->request);request_queue_.erase(ready);continue;
            }
            const auto demand_now=config_.admission_clock();
            if(std::none_of(owner->second.consumers.begin(),owner->second.consumers.end(),
                [&](const auto& row){return row.second.deadline->first>demand_now;})) {
                // Do not start expensive preparation merely because a bounded
                // main-thread expiration batch has not reached this lease yet.
                const auto key=ready->request.key;
                forget_demands_locked(owner->second);cancel_entry_locked(key,owner->second,AssetPreviewCancelReason::NoConsumers);
                continue;
            }
            const auto reservation=ready->request.preparation_limits.working_bytes;
            preparation=PreviewMemoryLease::acquire(preparation_memory_,reservation);
            if(reservation && !preparation) {
                work_available_.wait_for(lock,std::chrono::milliseconds(5));continue;
            }
            if(ready->admission&&ready->admission->cancelled())ready->admission.reset();
            if(!ready->admission){
                core::ResourceWorkSpec spec;spec.kind=core::ResourceWorkKind::PreviewPrepare;
                spec.priority=ready->request.priority==AssetPreviewPriority::Inspector?core::ResourceWorkPriority::Foreground:
                    ready->request.priority==AssetPreviewPriority::ProjectVisible?core::ResourceWorkPriority::Visible:core::ResourceWorkPriority::Background;
                spec.project=core::diagnostics::diagnostic_identity(ready->request.key.project_uuid.c_str());
                spec.operation=ready->request.project_lifecycle_operation_token;spec.generation=ready->request.request_generation;
                spec.descriptor_bytes=sizeof(WorkItem)+request_bytes(ready->request);spec.working_bytes=reservation;spec.working_estimate_known=true;
                ready->admission=config_.resource_admission->request(spec,&ready->admission_error);
                owner->second.admission=ready->admission;
            }
            if(ready->admission)permit=ready->admission->try_start();
            if(!permit&&(ready->admission||ready->admission_error==core::ResourceAdmissionError::QueueCapacity)){
                // Keep the original bounded queue/state. No Failed->Queued
                // transition and no provider execution while capacity waits.
                preparation.reset();work_available_.wait_for(lock,std::chrono::milliseconds(5));continue;
            }
            if(cpu_priority_streak_>=8)cpu_priority_streak_=0;else ++cpu_priority_streak_;
            queued_bytes_-=request_bytes(ready->request);
            work = std::move(*ready);
            request_queue_.erase(ready);
            const auto found = cache_.find(work.request.key);
            if (found == cache_.end() ||
                found->second.in_flight_generation !=
                    work.request.request_generation)
                continue;
            found->second.state = AssetPreviewState::Preparing;
            account_entry_locked(found->second);
            ++counters_.preparation_starts;
            if(found->second.preparation_starts++)++counters_.repeated_preparations;
            active_preparations_.emplace(work.request.request_generation,ActiveWorker{work.request.key,reservation,work.request.preparation_cancelled});
            ++active_worker_count_;
        }

        std::optional<core::diagnostics::TaskExecution> diagnostic_execution;
        core::ResourceWorkExecution resource_execution(permit);
        if (work.diagnostics) diagnostic_execution.emplace(*work.diagnostics);
        const auto preparation_started=std::chrono::steady_clock::now();
        AssetPreviewCpuResult result;
        try {
            if(work.admission_error!=core::ResourceAdmissionError::None){
                result.key=work.request.key;result.request_generation=work.request.request_generation;result.state=AssetPreviewState::Failed;
                result.error=make_error(AssetPreviewErrorType::BudgetExceeded,work.request.key.asset_uuid,"Preview resource admission rejected.",
                    core::resource_admission_error_name(work.admission_error));
            } else if(!work.request.preparation_limits.working_bytes) {
                result.key=work.request.key;result.request_generation=work.request.request_generation;result.state=AssetPreviewState::Failed;
                result.error=make_error(AssetPreviewErrorType::BudgetExceeded,work.request.key.asset_uuid,"Preview preparation budget is disabled.","No working-set reservation available.");
            } else result = work.provider->prepare_cpu(work.request);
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
        const double preparation_ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-preparation_started).count();
        std::lock_guard lock(mutex_);
        const auto current=cache_.find(work.request.key);
        if(current!=cache_.end()&&current->second.in_flight_generation==work.request.request_generation)current->second.admission.reset();
        counters_.worker_prepare_ms+=preparation_ms;counters_.validation_ms+=result.validation_elapsed_ms;
        if(current!=cache_.end() && work.session_id==gpu_session_id_) {
            current->second.preparation_ms+=preparation_ms;current->second.validation_ms+=result.validation_elapsed_ms;
        }
        active_preparations_.erase(work.request.request_generation);
        counters_.full_geometry_validations+=result.full_geometry_validations;
        if(current!=cache_.end() && work.session_id==gpu_session_id_) {
            if(current->second.full_validations && result.full_geometry_validations)counters_.repeated_full_validations+=result.full_geometry_validations;
            current->second.full_validations+=result.full_geometry_validations;
        }
        if(work.session_id!=gpu_session_id_ || !accepting_requests_ || current==cache_.end() ||
            (work.request.preparation_cancelled && work.request.preparation_cancelled->load()) ||
            current->second.in_flight_generation!=work.request.request_generation) {
            if (work.diagnostics) work.diagnostics->finish(core::diagnostics::TaskState::Cancelled,
                work.diagnostics->cancellation_requested() ? work.diagnostics->cancellation_reason() : core::diagnostics::TaskReason::Superseded);
            preparation.reset();permit.finish();work.admission.reset();--active_worker_count_;++counters_.stale_results;idle_available_.notify_all();continue;
        }
        if(result.ready_for_gpu()) {
            const size_t payload=result.render_payload?result.render_payload->estimated_bytes():0;
            const size_t pixels=result.rgba8_pixels.capacity();
            const bool overflow=payload>std::numeric_limits<size_t>::max()-pixels;
            const size_t bytes=overflow?std::numeric_limits<size_t>::max():payload+pixels;
            const size_t geometry=result.render_payload?result.render_payload->gpu_upload_bytes():0;
            // Evict only completed CPU owners before admission, never pending
            // outputs or failure records. External aliases remain charged.
            while(!overflow && bytes<=output_memory_->limit && output_memory_->bytes.load()>output_memory_->limit-bytes) {
                auto victim=cache_.end();
                const auto checks=std::min(cache_checks_left_,maintenance_order_.size());
                for(size_t n=0;n<checks;++n) {
                    const auto position=maintenance_order_.begin();
                    const auto it=cache_.find(*position);
                    maintenance_order_.splice(maintenance_order_.end(),maintenance_order_,position);
                    --cache_checks_left_;++counters_.budget_checks;
                    core::diagnostics::count(core::diagnostics::Counter::PreviewBudgetVisit);
                    const auto& e=it->second;
                    if(!e.cpu_pixel_bytes || e.state==AssetPreviewState::Preparing || e.state==AssetPreviewState::Queued ||
                        e.state==AssetPreviewState::ReadyForGpu || e.state==AssetPreviewState::Rendering || e.gpu_waiting || e.request.priority<work.request.priority)continue;
                    if(victim==cache_.end() || e.last_access<victim->second.last_access)victim=it;
                }
                if(victim==cache_.end())break;
                if(victim->second.handle.valid())retired_gpu_handles_.push_back(victim->second.handle);
                forget_demands_locked(victim->second);queue_waiters_.erase(victim->first);
                const auto victim_key=victim->first;erase_entry_locked(victim_key);++counters_.evicted_entries;
            }
            const bool fits_hard=!overflow && bytes<=output_memory_->limit && geometry<=work.request.preparation_limits.geometry_bytes &&
                geometry<=config_.maximum_upload_bytes_per_frame && result.rgba8_pixels.size()<=config_.maximum_upload_bytes_per_frame-geometry;
            if(fits_hard)
                result.memory_lease=PreviewMemoryLease::acquire(output_memory_,bytes);
            if(!result.memory_lease) {
                result.render_payload.reset();std::vector<std::byte>{}.swap(result.rgba8_pixels);result.state=fits_hard?AssetPreviewState::Waiting:AssetPreviewState::Failed;
                result.error=make_error(fits_hard?AssetPreviewErrorType::CapacityUnavailable:AssetPreviewErrorType::BudgetExceeded,work.request.key.asset_uuid,
                    fits_hard?"Waiting for retained CPU preview capacity.":"Preview exceeds CPU retention or single-frame upload budget.",
                    "Actual output="+std::to_string(bytes)+"; CPU limit="+std::to_string(output_memory_->limit)+
                    (fits_hard?". Release consumers, then retry explicitly.":". Change resource/budget configuration or retry explicitly; queries do not restart it."));
            } else if(result.render_payload) {
                auto holder=std::make_shared<BudgetedPayload>(BudgetedPayload{result.memory_lease,result.render_payload});
                result.render_payload=std::shared_ptr<const IAssetPreviewCpuPayload>(holder,holder->payload.get());
            }
        }
        if(!result.ready_for_gpu()) {
            result.render_payload.reset();std::vector<std::byte>{}.swap(result.rgba8_pixels);result.memory_lease.reset();
        }
        if(result.error.type==AssetPreviewErrorType::BudgetExceeded)++counters_.budget_rejections;
        if (work.diagnostics) work.diagnostics->awaiting_commit(
            result.rgba8_pixels.capacity() + (result.render_payload ? result.render_payload->estimated_bytes() : 0),
            result.rgba8_pixels.size() + (result.render_payload ? result.render_payload->estimated_bytes() : 0));
        const size_t completion_bytes=result.rgba8_pixels.capacity()+(result.render_payload?result.render_payload->estimated_bytes():0);
        result_queue_.push_back({std::move(result),work.session_id,work.diagnostics,completion_bytes,std::chrono::steady_clock::now()});
        completion_bytes_+=completion_bytes;
        preparation.reset();
        permit.finish();work.admission.reset(); // output now belongs to the original bounded output lease
        --active_worker_count_;
        idle_available_.notify_all();
    }
}

std::size_t AssetPreviewService::pump_cpu_completions(std::size_t budget) {
    core::diagnostics::Scope profile(core::diagnostics::Stage::PreviewMaintenance);
    std::lock_guard lock(mutex_);
    if (budget == 0) budget = config_.completion_budget_per_pump;
    std::size_t consumed = 0;
    while (consumed < budget && !result_queue_.empty()) {
        const auto& next=result_queue_.front();
        const auto owner=cache_.find(next.result.key);
        const bool expired=next.session_id!=gpu_session_id_||owner==cache_.end()||!accepting_requests_||
            next.result.key.project_uuid!=active_project_uuid_||owner->second.in_flight_generation!=next.result.request_generation;
        core::CommitStep step(core::CommitLane::Preview,expired?core::CommitReason::Cleanup:core::CommitReason::PreviewAccept,next.bytes,expired);
        if(!step)break; // keep original AwaitingCommit payload/lease in-place
        auto completion = std::move(result_queue_.front());
        auto& result = completion.result;
        result_queue_.pop_front();
        completion_bytes_-=completion.bytes;
        ++consumed;
        const auto found = cache_.find(result.key);
        if (completion.session_id != gpu_session_id_ || found == cache_.end() || !accepting_requests_ ||
            result.key.project_uuid != active_project_uuid_ ||
            found->second.in_flight_generation != result.request_generation) {
            ++counters_.stale_results;
            continue;
        }
        CacheEntry& entry = found->second;
        std::optional<core::diagnostics::TaskCommit> diagnostic_commit;
        if (completion.diagnostics) diagnostic_commit.emplace(*completion.diagnostics);
        entry.in_flight_generation = 0;
        if (result.ready_for_gpu()) {
            if (completion.diagnostics) completion.diagnostics->finish(core::diagnostics::TaskState::Completed);
            result.model_camera=entry.request.model_camera;
            entry.state = AssetPreviewState::ReadyForGpu;
            entry.metadata_payload = result.render_payload;
            entry.memory_lease=result.memory_lease;
            entry.cpu_pixel_bytes = result.rgba8_pixels.capacity() +
                (result.render_payload
                    ? result.render_payload->estimated_bytes() : 0);
            entry.memory_bytes = entry.cpu_pixel_bytes + entry.gpu_image_bytes;
            ready_for_gpu_queue_.push_back(std::move(result));
        } else {
            entry.state = result.state == AssetPreviewState::Cancelled || result.error.type==AssetPreviewErrorType::Cancelled
                || result.error.type==AssetPreviewErrorType::GenerationExpired?AssetPreviewState::Cancelled :
                result.state==AssetPreviewState::Waiting || result.error.type==AssetPreviewErrorType::ResourcePending ||
                result.error.type==AssetPreviewErrorType::CapacityUnavailable?AssetPreviewState::Waiting:AssetPreviewState::Failed;
            if (completion.diagnostics && entry.state == AssetPreviewState::Waiting) completion.diagnostics->wait(
                result.error.type == AssetPreviewErrorType::ResourcePending ? core::diagnostics::TaskReason::None : core::diagnostics::TaskReason::Budget);
            else if (completion.diagnostics) completion.diagnostics->finish(
                entry.state == AssetPreviewState::Cancelled ? core::diagnostics::TaskState::Cancelled : core::diagnostics::TaskState::Failed,
                result.error.type == AssetPreviewErrorType::BudgetExceeded || result.error.type == AssetPreviewErrorType::CapacityUnavailable ?
                    core::diagnostics::TaskReason::Budget : entry.state == AssetPreviewState::Cancelled ?
                    core::diagnostics::TaskReason::UserOrLifecycle : core::diagnostics::TaskReason::DataOrIoError);
            if(result.error.type==AssetPreviewErrorType::None) {
                const auto type=entry.state==AssetPreviewState::Cancelled?AssetPreviewErrorType::Cancelled:
                    entry.state==AssetPreviewState::Waiting?AssetPreviewErrorType::ResourcePending:AssetPreviewErrorType::InternalError;
                result.error=make_error(type,result.key.asset_uuid,"Preview request did not complete.","Provider returned no additional recovery information.");
            }
            entry.error = classify_preview_error(std::move(result.error));
            entry.metadata_payload.reset();entry.memory_lease.reset();entry.cpu_pixel_bytes=0;
            entry.memory_bytes=entry.gpu_image_bytes;
        }
        account_entry_locked(entry);
    }
    if(consumed){
        core::CommitStep cleanup(core::CommitLane::Preview,core::CommitReason::Cleanup,0,true);
        enforce_cache_budget_locked();work_available_.notify_all();
    }
    if(auto* ledger=core::active_resource_commit_budget){
        const auto oldest=result_queue_.empty()?0.:std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-result_queue_.front().ready_at).count();
        const bool congested=result_queue_.size()>=std::max(size_t(1),config_.completion_high_water_count)||completion_bytes_>=std::max(size_t(1),config_.completion_high_water_bytes);
        ledger->observe(core::CommitLane::Preview,result_queue_.size(),completion_bytes_,oldest,congested?request_queue_.size():0);
        if(result_queue_.empty())ledger->idle(core::CommitLane::Preview);
    }
    return consumed;
}

std::vector<AssetPreviewCpuResult> AssetPreviewService::take_ready_for_gpu(
    std::size_t budget, std::optional<AssetPreviewType> type) {
    core::diagnostics::Scope profile(core::diagnostics::Stage::PreviewDispatch);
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
        const auto fits=[&](const auto& r){return r.rgba8_pixels.size()+(r.render_payload?r.render_payload->gpu_upload_bytes():0)<=
            config_.maximum_upload_bytes_per_frame-uploaded_bytes_this_frame_;};
        auto best = std::find_if(ready_for_gpu_queue_.begin(), ready_for_gpu_queue_.end(),[&](const auto& r){return eligible(r)&&fits(r);});
        if (best == ready_for_gpu_queue_.end()) break;
        for (auto it = std::next(best); it != ready_for_gpu_queue_.end(); ++it) {
            if(!eligible(*it) || !fits(*it))continue;
            const auto left = cache_.find(it->key);
            const auto right = cache_.find(best->key);
            if (left != cache_.end() && right != cache_.end() &&
                left->second.request.priority < right->second.request.priority)
                best = it;
        }
        if(gpu_priority_streak_>=8) {
            const auto lower=std::find_if(ready_for_gpu_queue_.begin(),ready_for_gpu_queue_.end(),[&](const auto& r){
                const auto left=cache_.find(r.key),right=cache_.find(best->key);
                return eligible(r) && fits(r) && left!=cache_.end() && right!=cache_.end() && left->second.request.priority>right->second.request.priority;
            });
            if(lower!=ready_for_gpu_queue_.end())best=lower;
            gpu_priority_streak_=0;
        } else ++gpu_priority_streak_;
        const std::size_t upload_bytes = best->rgba8_pixels.size()+(best->render_payload?best->render_payload->gpu_upload_bytes():0);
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
        account_entry_locked(found->second);
        gpu_work_.insert_or_assign(result.request_generation,GpuWork{result.key,found->second.cpu_pixel_bytes});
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
        (key.preview_type==AssetPreviewType::Model && !publication.upload_complete) ||
        found->second.generation != request_generation ||
        (found->second.state != AssetPreviewState::Rendering && !found->second.gpu_waiting) ||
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
    entry.error={};entry.gpu_waiting=false;
    entry.showing_stale_preview = false;
    entry.gpu_image_bytes = gpu_bytes;
    entry.memory_bytes = entry.cpu_pixel_bytes + entry.gpu_image_bytes;
    gpu_work_.erase(request_generation);
    account_entry_locked(entry);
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
        (found->second.state==AssetPreviewState::Rendering || found->second.gpu_waiting) &&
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
       (found->second.state==AssetPreviewState::Rendering || found->second.gpu_waiting)) {
        found->second.state=AssetPreviewState::Failed;
        found->second.gpu_waiting=false;
        found->second.error=classify_preview_error(std::move(error));
        if(found->second.error.type==AssetPreviewErrorType::BudgetExceeded)++counters_.budget_rejections;
        found->second.metadata_payload.reset();found->second.memory_lease.reset();found->second.cpu_pixel_bytes=0;
        found->second.memory_bytes=found->second.gpu_image_bytes;
        gpu_work_.erase(generation);
        account_entry_locked(found->second);
        enforce_cache_budget_locked();
    }
}

void AssetPreviewService::finish_gpu_request(const AssetPreviewKey& key,uint64_t generation) {
    std::lock_guard lock(mutex_);
    auto work=gpu_work_.find(generation);if(work==gpu_work_.end() || work->second.key!=key)return;
    const auto entry=cache_.find(key);
    if(entry==cache_.end() || entry->second.generation!=generation)++counters_.stale_results;
    gpu_work_.erase(work);
}

void AssetPreviewService::wait_gpu_request(const AssetPreviewKey& key,uint64_t generation,bool capacity) {
    std::lock_guard lock(mutex_);const auto found=cache_.find(key);
    if(found==cache_.end() || found->second.generation!=generation ||
        (found->second.state!=AssetPreviewState::Rendering && !found->second.gpu_waiting))return;
    if(found->second.gpu_waiting && found->second.error.type==(capacity?AssetPreviewErrorType::CapacityUnavailable:AssetPreviewErrorType::ResourcePending))return;
    auto& e=found->second;e.state=AssetPreviewState::Waiting;e.gpu_waiting=true;
    e.error=make_error(capacity?AssetPreviewErrorType::CapacityUnavailable:AssetPreviewErrorType::ResourcePending,key.asset_uuid,
        capacity?"Waiting for GPU preview capacity.":"Waiting for preview upload completion.",
        capacity?"The existing validated GPU request resumes within its bounded deferral window; no CPU reprepare.":
            "The existing submitted ticket retains ownership until completion; no CPU reprepare or premature release.");
    e.error.recovery=AssetPreviewRecovery::ExistingGpuRequest;
    account_entry_locked(e);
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
        cancel_entry_locked(key,entry,AssetPreviewCancelReason::Invalidated);
        entry.showing_stale_preview = entry.handle.valid() &&
            reason != AssetPreviewInvalidationReason::Deleted;
        if (reason == AssetPreviewInvalidationReason::Deleted) {
            forget_demands_locked(entry);
            if (entry.handle.valid()) retired_gpu_handles_.push_back(entry.handle);
            entry.handle = {};
            entry.gpu_image_bytes=0;entry.memory_bytes=entry.cpu_pixel_bytes;
            entry.state = AssetPreviewState::Cancelled;
            entry.error = make_error(AssetPreviewErrorType::AssetMissing,
                key.asset_uuid, "Asset was deleted.",
                "Preview invalidated by asset deletion.");
        } else {
            entry.state = AssetPreviewState::Stale;
            entry.schedule_reason="Invalidation";
        }
        account_entry_locked(entry);
    }
    enforce_cache_budget_locked();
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
    std::set<std::string> affected;
    {std::lock_guard lock(mutex_);for(const auto& [key,entry]:cache_)
        if(key.project_uuid==project_uuid && std::find(entry.request.dependencies.begin(),entry.request.dependencies.end(),asset_uuid)!=entry.request.dependencies.end())
            affected.insert(key.asset_uuid);}
    for(const auto& id:affected)invalidate_asset(project_uuid,id,AssetPreviewInvalidationReason::DependencyChanged);
    invalidate_asset(project_uuid,asset_uuid,AssetPreviewInvalidationReason::DependencyChanged);
}

void AssetPreviewService::begin_project_close(
    std::string_view project_uuid) {
    std::lock_guard lock(mutex_);
    if (project_uuid != active_project_uuid_) return;
    accepting_requests_ = false;
    for (auto& [key, entry] : cache_) {
        cancel_entry_locked(key,entry,AssetPreviewCancelReason::ProjectClose);
        if (entry.handle.valid()) retired_gpu_handles_.push_back(entry.handle);
        entry.handle = {};
    }
    cache_.clear();totals_={};maintenance_order_.clear();queued_bytes_=0;
    demand_deadlines_.clear();queue_waiters_.clear();result_queue_.clear();completion_bytes_=0;gpu_work_.clear();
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
        for(auto& [key,entry]:cache_)cancel_entry_locked(key,entry,AssetPreviewCancelReason::Shutdown);
    }
    work_available_.notify_all();
    for (auto& worker : workers_)
        if (worker.joinable()) worker.join();
    workers_.clear();
    std::lock_guard lock(mutex_);
    result_queue_.clear();
    completion_bytes_=0;
    ready_for_gpu_queue_.clear();
    for (const auto& [key, entry] : cache_)
        if (entry.handle.valid()) retired_gpu_handles_.push_back(entry.handle);
    cache_.clear();totals_={};maintenance_order_.clear();queued_bytes_=0;
    demand_deadlines_.clear();queue_waiters_.clear();gpu_work_.clear();
}

AssetPreviewServiceStats AssetPreviewService::stats() const {
    namespace fd=sentwin::core::diagnostics;
    fd::Scope profile(fd::Stage::PreviewStatistics);
    fd::count(fd::Counter::PreviewStatisticsCalls);
    std::lock_guard lock(mutex_);
    auto result = counters_;
    result.preparation_reserved_bytes=preparation_memory_->bytes.load();
    result.retained_cpu_bytes=output_memory_->bytes.load();
    result.queued = request_queue_.size();
    result.preparing=active_preparations_.size(); // CPU work, not completed results awaiting the pump
    result.cache_entries = cache_.size();
    result.demand_deadlines=demand_deadlines_.size();
    const auto now=config_.admission_clock();
    result.queued_bytes=queued_bytes_;
    result.effective_consumers=demand_deadlines_.size();result.demand_keys=totals_[DemandKeys];
    result.demand_expiration_pending=!demand_deadlines_.empty()&&demand_deadlines_.begin()->first<=now;
    result.waiting_bytes=totals_[WaitingBytes];result.cache_bytes=totals_[CacheBytes];
    result.preview_cpu_bytes=totals_[CpuBytes];result.preview_gpu_bytes=totals_[GpuBytes];
    result.preview_in_flight=totals_[InFlightCount];result.ready_for_gpu=totals_[ReadyGpu];
    result.ready=totals_[ReadyCount];result.failed=totals_[FailedCount];result.waiting=totals_[WaitingCount];
    result.cpu_completion_bytes=completion_bytes_;result.cpu_completion_count=result_queue_.size();
    result.oldest_completion_ms=result_queue_.empty()?0.:std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-result_queue_.front().ready_at).count();
    if(result_queue_.size()>=std::max(size_t(1),config_.completion_high_water_count)||completion_bytes_>=std::max(size_t(1),config_.completion_high_water_bytes))
        result.commit_backpressured=request_queue_.size();
    result.gpu_work_items=gpu_work_.size();
    for(const auto& [generation,work]:gpu_work_) {
        fd::count(fd::Counter::PreviewLiveWorkVisit);
        result.gpu_in_flight_bytes+=work.bytes;
        const auto entry=cache_.find(work.key);
        if(entry==cache_.end() || entry->second.generation!=generation || std::none_of(entry->second.consumers.begin(),entry->second.consumers.end(),
            [&](const auto& row){return row.second.deadline->first>now;}))++result.no_consumer_gpu_work;
    }
    for(const auto& [generation,worker]:active_preparations_) {
        fd::count(fd::Counter::PreviewLiveWorkVisit);
        result.preparing_bytes+=worker.bytes;
        auto entry=cache_.find(worker.key);
        if(entry==cache_.end() || entry->second.generation!=generation || std::none_of(entry->second.consumers.begin(),entry->second.consumers.end(),
            [&](const auto& row){return row.second.deadline->first>now;}))++result.no_consumer_workers;
    }
    return result;
}

bool AssetPreviewService::debug_validate() const {
    std::lock_guard lock(mutex_);Totals expected{};size_t leases=0,bytes=0;
    for(const auto& [key,e]:cache_){const auto next=contribution(e);if(e.accounted!=next||*e.maintenance_position!=key)return false;
        for(size_t i=0;i<TotalCount;++i)expected[i]+=next[i];leases+=e.consumers.size();}
    for(const auto& w:request_queue_)bytes+=request_bytes(w.request);
    return expected==totals_&&leases==demand_deadlines_.size()&&bytes==queued_bytes_&&maintenance_order_.size()==cache_.size();
}

std::optional<EditorTaskViewModel> AssetPreviewService::task_view_model() const {
    const auto current = stats();
    const std::size_t active = current.queued + current.preparing +
        current.ready_for_gpu + current.cpu_completion_count;
    if (active == 0 && current.failed == 0 && current.waiting==0) return std::nullopt;
    EditorTaskViewModel task;
    task.task_id = "asset-preview:summary";
    task.task_type = EditorTaskType::AssetPreview;
    task.display_name = "Asset previews";
    task.state = active>0?EditorTaskState::Running:current.waiting>0?EditorTaskState::Waiting:EditorTaskState::Failed;
    task.progress_known = false;
    task.can_cancel = false;
    if (task.state == EditorTaskState::Failed)
        task.error = "One or more asset previews failed.";
    return task;
}

std::vector<AssetPreviewRequestDiagnostic> AssetPreviewService::request_diagnostics() const {
    std::lock_guard lock(mutex_);std::vector<AssetPreviewRequestDiagnostic> result;result.reserve(cache_.size());
    for(const auto& [key,e]:cache_)result.push_back({key,e.state,e.error,e.generation,e.preparation_starts,
        e.full_validations,e.retries,e.consumers.size(),e.preparation_ms,e.validation_ms,e.schedule_reason});
    return result;
}

void AssetPreviewService::enforce_cache_budget_locked(size_t reserved_entries) {
    const auto terminal=[](const CacheEntry& e){return e.state==AssetPreviewState::Failed || (e.state==AssetPreviewState::Cancelled && !e.demand_cancelled) ||
        (e.state==AssetPreviewState::Waiting && !e.queue_waiting && !e.gpu_waiting);};
    while (cache_checks_left_ && (cache_.size()+reserved_entries > config_.maximum_cache_entries || totals_[TerminalCount]>config_.maximum_failed_entries ||
        (config_.maximum_cache_bytes > 0 &&
         totals_[CpuBytes]+totals_[GpuBytes] > config_.maximum_cache_bytes) ||
        totals_[CpuBytes] > config_.maximum_cpu_pixel_bytes ||
        totals_[GpuBytes] > config_.maximum_gpu_image_bytes)) {
        auto victim = cache_.end();
        const bool failure_pressure=totals_[TerminalCount]>config_.maximum_failed_entries;
        const auto checks=std::min(cache_checks_left_,maintenance_order_.size());
        for (size_t n=0;n<checks;++n) {
            const auto position=maintenance_order_.begin();const auto it=cache_.find(*position);
            maintenance_order_.splice(maintenance_order_.end(),maintenance_order_,position);
            --cache_checks_left_;++counters_.budget_checks;
            core::diagnostics::count(core::diagnostics::Counter::PreviewBudgetVisit);
            if(failure_pressure && !terminal(it->second))continue;
            const bool in_flight = it->second.state == AssetPreviewState::Queued ||
                it->second.state == AssetPreviewState::Preparing ||
                it->second.state == AssetPreviewState::ReadyForGpu ||
                it->second.state == AssetPreviewState::Rendering || it->second.gpu_waiting;
            if (in_flight) continue;
            // Byte pressure must not erase a zero-byte BudgetExceeded result,
            // otherwise a visible oversize model is immediately prepared again.
            if(!failure_pressure && cache_.size()+reserved_entries<=config_.maximum_cache_entries && !it->second.cpu_pixel_bytes && !it->second.gpu_image_bytes)continue;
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
        if(terminal(victim->second))note_failed_eviction_locked();
        forget_demands_locked(victim->second);queue_waiters_.erase(victim->first);
        const auto victim_key=victim->first;erase_entry_locked(victim_key);
        ++counters_.evicted_entries;
    }
}

void AssetPreviewService::note_failed_eviction_locked() {
    ++counters_.failed_record_evictions;
    failed_admission_not_before_=config_.admission_clock()+config_.failed_eviction_cooldown;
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
    return classify_preview_error({type, std::move(user_message), std::string(asset_uuid),
        std::move(trace_detail)});
}

} // namespace sentwin::editor::preview

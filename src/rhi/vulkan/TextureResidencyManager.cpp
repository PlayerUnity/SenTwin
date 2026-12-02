#include "TextureResidencyManager.h"
#include "../../core/ResourceCommitBudget.h"
#include "../../core/FrameDiagnostics.h"

#include <algorithm>
#include <chrono>
#include <limits>

namespace sentwin::rhi::vulkan {
namespace fd = sentwin::core::diagnostics;
namespace {
constexpr auto maximum = std::numeric_limits<uint64_t>::max();
size_t index(TextureResidencyState state) { return static_cast<size_t>(state); }
void increment(uint64_t& value) { if (value != maximum) ++value; }
}
const char* texture_residency_state_name(TextureResidencyState state) {
    switch (state) {
    case TextureResidencyState::Unloaded: return "Unloaded";
    case TextureResidencyState::LoadingArtifact: return "LoadingArtifact";
    case TextureResidencyState::Decoding: return "Decoding";
    case TextureResidencyState::ReadyForUpload: return "ReadyForUpload";
    case TextureResidencyState::Uploading: return "Uploading";
    case TextureResidencyState::Resident: return "Resident";
    case TextureResidencyState::Evicting: return "Evicting";
    case TextureResidencyState::Failed: return "Failed";
    case TextureResidencyState::Queued: return "Queued";
    }
    return "Unknown";
}
TextureResidencyManager::TextureResidencyManager(uint64_t budget, uint64_t cooldown, uint64_t entries,
    std::shared_ptr<core::ResourceWorkAdmission> admission, ArtifactRead reader)
    : admission_(std::move(admission)), reader_(std::move(reader)), maximum_entries_(entries), budget_bytes_(budget), cooldown_frames_(cooldown) {
    if(!admission_)admission_=core::resource_work_admission();
    if(!reader_)reader_=[](const auto& path,auto& asset,auto* error){return assets::ModelArtifactReader::read(path,asset,error);};
}
TextureResidencyManager::~TextureResidencyManager() { cancel_all(); }

void TextureResidencyManager::set_state(Entry& entry, TextureResidencyState state) {
    auto& old = state_counts_[index(entry.snapshot.state)];
    if (!old) accounting_valid_ = false; else --old;
    ++state_counts_[index(state)];
    entry.snapshot.state = state;
    entry.snapshot.pending_upload = state == TextureResidencyState::Uploading;
}
bool TextureResidencyManager::set_bytes(Entry& entry, uint64_t bytes) {
    const auto old = entry.snapshot.resident_bytes;
    if (old > resident_bytes_ || bytes > maximum - (resident_bytes_ - old)) {
        accounting_valid_ = false; return false;
    }
    resident_bytes_ = resident_bytes_ - old + bytes;
    entry.snapshot.resident_bytes = bytes; return true;
}
uint32_t TextureResidencyManager::references(const Entry& entry) const {
    return entry.reference_epoch == reference_epoch_ ? entry.snapshot.reference_count : 0;
}
void TextureResidencyManager::remove_accounting(const Entry& entry) {
    auto& count = state_counts_[index(entry.snapshot.state)];
    if (!count || entry.snapshot.resident_bytes > resident_bytes_ || references(entry) > reference_count_) {
        accounting_valid_ = false; return;
    }
    --count; resident_bytes_ -= entry.snapshot.resident_bytes; reference_count_ -= references(entry);
}
bool TextureResidencyManager::protected_default(const Entry& entry) const {
    return entry.snapshot.key.uuid.starts_with("texture:default-") || entry.snapshot.key.uuid == "texture:white";
}
bool TextureResidencyManager::unused(const Entry& entry, uint64_t grace) const {
    return !protected_default(entry) && !references(entry) && current_frame_ >= entry.snapshot.last_used_frame &&
        current_frame_ - entry.snapshot.last_used_frame > grace;
}
void TextureResidencyManager::begin_frame(uint64_t frame) {
    fd::Scope profile(fd::Stage::TextureHistoryMaintenance);
    current_frame_ = frame;
    // Independent of host frame numbering (including repeated begin_frame).
    if (reference_epoch_ == maximum) { accounting_valid_ = false; return; }
    ++reference_epoch_; reference_count_ = 0;
}
TextureResidencyManager::LoadResult TextureResidencyManager::load_artifact(
    TextureResidencyKey key, std::filesystem::path path, std::shared_ptr<LoadControl> control, core::ResourceWorkPermit permit, ArtifactRead reader) {
    core::ResourceWorkExecution execution(permit);
    fd::TaskExecution diagnostic_execution(control->diagnostics);
    struct Completion {
        LoadControl& control;
        ~Completion(){
            control.ready_ns.store(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()));
            control.diagnostics.awaiting_commit(control.ready_bytes.load(),control.ready_bytes.load());
        }
    } completion{*control};
    LoadResult result; result.key = std::move(key);
    if (control->cancelled.load()) { result.cancelled = true; return result; }
    control->state.store(TextureResidencyState::Decoding);
    auto asset = std::make_shared<assets::TextureAsset>();
    if (!reader(path, *asset, &result.error)) return result;
    if (control->cancelled.load()) { result.cancelled = true; return result; }
    if (asset->handle.uuid != result.key.uuid) {
        result.error = "Texture Artifact UUID changed while loading"; return result;
    }
    control->ready_bytes.store(asset->data.capacity());
    result.asset = std::move(asset); return result;
}
const TextureResidencyManager::Entry* TextureResidencyManager::find_uuid(const std::string& uuid) const {
    fd::count(fd::Counter::TextureLookupVisit);
    const auto it = entries_.lower_bound({uuid, 0, {}, 0});
    return it != entries_.end() && it->first.uuid == uuid ? &it->second : nullptr;
}
TextureResidencyManager::Entry* TextureResidencyManager::find_key(const TextureResidencyKey& key) {
    const auto found = entries_.find(key); return found == entries_.end() ? nullptr : &found->second;
}
bool TextureResidencyManager::is_current(const TextureResidencyKey& key, uint64_t generation) const {
    const auto it = entries_.find(key);
    return it != entries_.end() && generation && it->second.snapshot.generation == generation;
}
void TextureResidencyManager::detach_load(Entry& entry) {
    if (!entry.load_control) return;
    entry.load_control->cancelled.store(true);
    if(entry.load_control->admission)entry.load_control->admission->cancel();
    entry.load_control->diagnostics.cancel_requested();
    if (!entry.load_future.valid()) {
        loading_.erase(entry.snapshot.key);
        entry.load_control->diagnostics.finish(fd::TaskState::Cancelled,fd::TaskReason::UserOrLifecycle);
        entry.load_control.reset();return;
    }
    // The last async future may join. Move it to the bounded pending drain,
    // never destroy it during invalidation on the rendering thread.
    cancelled_loads_.emplace_back();
    auto& detached = cancelled_loads_.back();
    detached.control = std::move(entry.load_control); detached.future = std::move(entry.load_future);
    loading_.erase(entry.snapshot.key); // only after the drain owner was allocated successfully
}
void TextureResidencyManager::start_admitted(Entry& entry) {
    if(entry.load_future.valid()||!entry.load_control||!entry.load_control->admission)return;
    if(commit_congested())return; // retain Queued token; no decode thread/result producer
    auto permit=entry.load_control->admission->try_start();if(!permit)return;
    entry.load_control->state.store(TextureResidencyState::LoadingArtifact);
    set_state(entry,TextureResidencyState::LoadingArtifact);
    try {
        // Move into the executing stack, not an async closure retained by a future.
        entry.load_future=std::async(std::launch::async,&TextureResidencyManager::load_artifact,
            entry.snapshot.key,entry.artifact_path,entry.load_control,std::move(permit),reader_);
    }catch(const std::exception& e){
        entry.load_control->diagnostics.finish(fd::TaskState::Failed,fd::TaskReason::DataOrIoError);
        entry.load_control.reset();loading_.erase(entry.snapshot.key);
        entry.snapshot.error=e.what();set_state(entry,TextureResidencyState::Failed);
    }
}
void TextureResidencyManager::invalidate(const std::string& uuid) {
    auto it = entries_.lower_bound({uuid, 0, {}, 0});
    while (it != entries_.end() && it->first.uuid == uuid) {
        detach_load(it->second); remove_ready(it->first); remove_accounting(it->second);
        it = entries_.erase(it);
    }
}
bool TextureResidencyManager::request(TextureResidencyKey key, const std::filesystem::path& path) {
    if (!accepting_ || key.uuid.empty() || path.empty() || next_generation_ == maximum) return false;
    bool evicted = false;
    if (const auto* current = find_uuid(key.uuid)) {
        if (current->snapshot.key == key && current->snapshot.state != TextureResidencyState::Unloaded) return true;
        evicted = current->was_evicted; invalidate(key.uuid);
    }
    Entry entry; entry.snapshot.key = key; entry.snapshot.generation = next_generation_++;
    entry.snapshot.state = TextureResidencyState::Queued;
    entry.snapshot.last_used_frame = current_frame_; entry.artifact_path = path; entry.was_evicted = evicted;
    entry.load_control = std::make_shared<LoadControl>();
    core::ResourceWorkSpec spec;spec.kind=core::ResourceWorkKind::TextureDecode;
    spec.project=diagnostic_project_;spec.generation=entry.snapshot.generation;
    spec.descriptor_bytes=sizeof(Entry)+512+6*(key.uuid.capacity()+key.content_hash.capacity()+path.native().capacity()*sizeof(std::filesystem::path::value_type));
    // Current binary reader retains a section copy while constructing the asset.
    // This is an estimate, NOT a claim about legacy JSON/allocator peak RAM.
    std::error_code ec;const auto file_bytes=std::filesystem::file_size(path,ec);
    if(!ec)spec.working_bytes=file_bytes<(maximum-core::resource_mib)/2?file_bytes*2+core::resource_mib:maximum;
    core::ResourceAdmissionError admission_error;
    entry.load_control->admission=admission_->request(spec,&admission_error);
    if(!entry.load_control->admission){
        // Full queues retain no heavy request and start no thread. The original
        // TextureSystem still reports Loading and may retry this cheap admission.
        if(admission_error==core::ResourceAdmissionError::QueueCapacity)return false;
        entry.snapshot.state=TextureResidencyState::Failed;
        entry.snapshot.error=std::string("Texture resource admission rejected: ")+core::resource_admission_error_name(admission_error)+". Invalidate after content/configuration changes to retry.";
        entry.load_control.reset();
    }
    if(entry.load_control)entry.load_control->diagnostics.queue(fd::TaskType::TextureDecode, {diagnostic_project_,0,0,entry.snapshot.generation});
    auto [it, inserted] = entries_.emplace(key, std::move(entry)); if (!inserted) return false;
    ++state_counts_[index(it->second.snapshot.state)];
    if(!it->second.load_control)return true;
    try {
        loading_.insert(key);
        start_admitted(it->second);
    } catch (...) {
        loading_.erase(key); remove_accounting(it->second); entries_.erase(it); throw;
    }
    return true;
}
void TextureResidencyManager::register_decoded(TextureResidencyKey key, std::filesystem::path path,
    std::shared_ptr<assets::TextureAsset> asset) {
    if (!asset || key.uuid.empty() || asset->handle.uuid != key.uuid || next_generation_ == maximum) return;
    invalidate(key.uuid);
    Entry entry; entry.snapshot.key = key; entry.snapshot.generation = next_generation_++;
    entry.snapshot.state = TextureResidencyState::ReadyForUpload; entry.snapshot.last_used_frame = current_frame_;
    entry.snapshot.total_mip_count = asset->mip_count; entry.artifact_path = std::move(path); entry.cpu_asset = std::move(asset);
    auto [it, inserted] = entries_.emplace(key, std::move(entry)); if (!inserted) return;
    ++state_counts_[index(TextureResidencyState::ReadyForUpload)];
    try { add_ready(it->second); } catch (...) { remove_accounting(it->second); entries_.erase(it); throw; }
}
void TextureResidencyManager::update() {
    fd::Scope profile(fd::Stage::TextureHistoryMaintenance);
    const auto count = std::min<uint64_t>(kMaximumMaintenanceChecks, loading_.size());
    for (uint64_t n = 0; n < count && !loading_.empty(); ++n) {
        auto it = loading_cursor_ ? loading_.upper_bound(*loading_cursor_) : loading_.begin();
        if (it == loading_.end()) it = loading_.begin();
        const auto key = *it; loading_cursor_ = key; fd::count(fd::Counter::TextureUpdateVisit);
        Entry& entry = entries_.at(key);
        if (unused(entry, kUnusedLoadGraceFrames)) {
            detach_load(entry); set_state(entry, TextureResidencyState::Unloaded); continue;
        }
        start_admitted(entry);
        if(!entry.load_future.valid())continue;
        set_state(entry, entry.load_control->state.load());
        if (entry.load_future.wait_for(std::chrono::seconds(0)) != std::future_status::ready) continue;
        core::CommitStep accept(core::CommitLane::Texture,core::CommitReason::TextureAccept,entry.load_control->ready_bytes.load(),!accepting_||entry.load_control->cancelled.load());
        if(!accept)continue;
        auto diagnostic_control = entry.load_control;
        fd::TaskCommit diagnostic_commit(diagnostic_control->diagnostics);
        LoadResult result;
        try { result = entry.load_future.get(); }
        catch (const std::exception& error) { result.error = error.what(); }
        const bool cancelled = entry.load_control->cancelled.load() || result.cancelled;
        loading_.erase(key);
        // Successful ready output retains its lease until upload handoff has
        // completed. It cannot escape staging accounting by sitting in ready_.
        if(cancelled||!result.asset)entry.load_control.reset();
        if (cancelled) { increment(cancelled_load_results_); set_state(entry, TextureResidencyState::Unloaded);
            diagnostic_control->diagnostics.finish(fd::TaskState::Cancelled,fd::TaskReason::UserOrLifecycle); }
        else if (!result.asset) { set_state(entry, TextureResidencyState::Failed); entry.snapshot.error = std::move(result.error);
            diagnostic_control->diagnostics.finish(fd::TaskState::Failed,fd::TaskReason::DataOrIoError); }
        else {
            entry.cpu_asset = std::move(result.asset);
            try { add_ready(entry); }
            catch (const std::exception& error) {
                diagnostic_control->diagnostics.finish(fd::TaskState::Failed,fd::TaskReason::DataOrIoError);
                entry.load_control.reset();
                entry.cpu_asset.reset();
                set_state(entry, TextureResidencyState::Failed); entry.snapshot.error = error.what(); continue;
            }
            entry.snapshot.total_mip_count = entry.cpu_asset->mip_count;
            set_state(entry, TextureResidencyState::ReadyForUpload); entry.ready_taken = false;
            if (entry.was_evicted) increment(reload_count_);
            diagnostic_control->diagnostics.finish(fd::TaskState::Completed);
        }
    }
    const auto cancelled_count = std::min<uint64_t>(kMaximumMaintenanceChecks, cancelled_loads_.size());
    for (uint64_t n = 0; n < cancelled_count; ++n) {
        auto it = cancelled_loads_.begin(); fd::count(fd::Counter::TextureUpdateVisit);
        if (it->future.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try { (void)it->future.get(); } catch (...) { /* cancelled result cannot publish */ }
            increment(cancelled_load_results_); cancelled_loads_.erase(it);
        } else cancelled_loads_.splice(cancelled_loads_.end(), cancelled_loads_, it);
    }
}
void TextureResidencyManager::add_ready(Entry& entry) {
    const auto when=std::chrono::steady_clock::now();
    const auto time=ready_times_.emplace(when,entry.snapshot.key);
    try{if(!ready_.insert(entry.snapshot.key).second){ready_times_.erase(time);return;}}
    catch(...){ready_times_.erase(time);throw;}
    entry.ready_at=when;entry.ready_bytes=entry.cpu_asset?entry.cpu_asset->data.capacity():0;ready_bytes_+=entry.ready_bytes;
}
void TextureResidencyManager::remove_ready(const TextureResidencyKey& key) {
    if(!ready_.erase(key))return;
    const auto& entry=entries_.at(key);ready_bytes_-=entry.ready_bytes;
    auto [time,end]=ready_times_.equal_range(entry.ready_at);
    for(;time!=end;++time)if(time->second==key){ready_times_.erase(time);break;}
}
uint64_t TextureResidencyManager::next_ready_bytes()const{return ready_times_.empty()?0:entries_.at(ready_times_.begin()->second).ready_bytes;}
std::vector<TextureReadyForUpload> TextureResidencyManager::take_ready_uploads(size_t limit) {
    fd::Scope profile(fd::Stage::TextureHistoryMaintenance);
    std::vector<TextureReadyForUpload> result;
    const auto count = std::min({uint64_t(limit),kMaximumReadyUploads,uint64_t(ready_.size())});
    for (uint64_t n = 0; n < count; ++n) {
        const auto key=ready_times_.begin()->second;auto& entry = entries_.at(key); fd::count(fd::Counter::TextureReadyVisit);
        if (unused(entry, kUnusedLoadGraceFrames)) {
            set_state(entry, TextureResidencyState::Unloaded); entry.cpu_asset.reset();entry.load_control.reset();
        } else { result.push_back({key, entry.cpu_asset,entry.snapshot.generation}); entry.ready_taken = true; }
        remove_ready(entry.snapshot.key);
    }
    return result;
}
bool TextureResidencyManager::mark_uploading(const TextureResidencyKey& key, uint64_t generation) {
    auto* entry = find_key(key);
    if (!entry || (generation && entry->snapshot.generation != generation) || entry->snapshot.state != TextureResidencyState::ReadyForUpload) return false;
    remove_ready(key); set_state(*entry, TextureResidencyState::Uploading); return true;
}
bool TextureResidencyManager::mark_resident(const TextureResidencyKey& key, uint64_t bytes, uint32_t mips, uint64_t generation) {
    auto* entry = find_key(key);
    if (!entry || (generation && entry->snapshot.generation != generation) ||
        (entry->snapshot.state != TextureResidencyState::Uploading && entry->snapshot.state != TextureResidencyState::Evicting)) return false;
    if (!set_bytes(*entry, bytes)) return false;
    set_state(*entry, TextureResidencyState::Resident); entry->snapshot.resident_mip_count = mips; entry->snapshot.error.clear();
    entry->load_control.reset();return true; // ownership transfers to existing residency/cache budget
}
bool TextureResidencyManager::mark_upload_failed(const TextureResidencyKey& key, std::string error, uint64_t generation) {
    auto* entry = find_key(key);
    if (!entry || (generation && entry->snapshot.generation != generation)) return false;
    remove_ready(key);entry->load_control.reset();entry->cpu_asset.reset(); set_state(*entry, TextureResidencyState::Failed); entry->snapshot.error = std::move(error); return true;
}
bool TextureResidencyManager::touch(const std::string& uuid) {
    fd::count(fd::Counter::TextureLookupVisit);
    auto it = entries_.lower_bound({uuid, 0, {}, 0}); if (it == entries_.end() || it->first.uuid != uuid) return false;
    auto& entry = it->second; entry.snapshot.last_used_frame = current_frame_;
    if (entry.reference_epoch != reference_epoch_) { entry.reference_epoch = reference_epoch_; entry.snapshot.reference_count = 0; }
    if (entry.snapshot.reference_count == std::numeric_limits<uint32_t>::max() || reference_count_ == maximum) accounting_valid_ = false;
    else { ++entry.snapshot.reference_count; ++reference_count_; }
    return entry.snapshot.state == TextureResidencyState::Resident;
}
TextureResidencyManager::Storage::iterator TextureResidencyManager::next_candidate(
    std::optional<TextureResidencyKey>& cursor, Storage& storage) {
    auto it = cursor ? storage.upper_bound(*cursor) : storage.begin();
    if (it == storage.end()) it = storage.begin(); cursor = it->first; return it;
}
std::vector<TextureEvictionRequest> TextureResidencyManager::collect_evictions() {
    fd::Scope profile(fd::Stage::TextureHistoryMaintenance);
    std::vector<TextureEvictionRequest> result;
    if (!accounting_valid_ || (resident_bytes_ <= budget_bytes_ && entries_.size() <= maximum_entries_)) return result;
    auto estimate = resident_bytes_;
    const auto count = std::min<uint64_t>(kMaximumMaintenanceChecks, entries_.size());
    for (uint64_t n = 0; n < count && !entries_.empty() && result.size() < kMaximumReadyUploads; ++n) {
        if (estimate <= budget_bytes_ && entries_.size() <= maximum_entries_) break;
        auto it = next_candidate(eviction_cursor_, entries_); auto& entry = it->second;
        fd::count(fd::Counter::TextureBudgetVisit); const auto& s = entry.snapshot;
        if (protected_default(entry) || references(entry) || current_frame_ < s.last_used_frame ||
            current_frame_ - s.last_used_frame < cooldown_frames_) continue;
        const bool metadata_pressure = entries_.size() > maximum_entries_;
        if (metadata_pressure && (s.state == TextureResidencyState::Unloaded || s.state == TextureResidencyState::Failed)) {
            ready_.erase(it->first); remove_accounting(entry); entries_.erase(it); continue;
        }
        if (s.state != TextureResidencyState::Resident || s.pending_upload) continue;
        TextureEvictionRequest request{s.key, TextureEvictionKind::EntireTexture, 0, s.generation};
        // Environment roughness mips are a single semantic unit, not ordinary
        // image-resolution mips. Never shift their roughness mapping on eviction.
        if (!metadata_pressure && s.resident_mip_count > 1 &&
            (!entry.cpu_asset || entry.cpu_asset->dimension!=assets::TextureDimension::TextureCube)) {
            request.kind = TextureEvictionKind::DropHighestDetailMip; request.target_resident_mips = s.resident_mip_count - 1;
            estimate -= std::min(estimate, std::max<uint64_t>(1, s.resident_bytes / 4));
        } else estimate -= std::min(estimate, s.resident_bytes);
        result.push_back(std::move(request)); set_state(entry, TextureResidencyState::Evicting);
    }
    return result;
}
bool TextureResidencyManager::complete_eviction(const TextureEvictionRequest& request, uint64_t remaining) {
    auto* entry = find_key(request.key);
    if (!entry || (request.generation && entry->snapshot.generation != request.generation) ||
        entry->snapshot.state != TextureResidencyState::Evicting) return false;
    if (request.kind == TextureEvictionKind::DropHighestDetailMip && remaining && next_generation_ == maximum) return false;
    if (!set_bytes(*entry, remaining)) return false;
    if (request.kind == TextureEvictionKind::DropHighestDetailMip && remaining) {
        set_state(*entry, TextureResidencyState::Resident); entry->snapshot.resident_mip_count = request.target_resident_mips;
        entry->snapshot.generation = next_generation_++; // new Image, not the old descriptor's incarnation
        increment(mip_eviction_count_);
    } else {
        set_state(*entry, TextureResidencyState::Unloaded); entry->snapshot.resident_mip_count = 0;
        entry->cpu_asset.reset(); entry->ready_taken = false; entry->was_evicted = true; increment(eviction_count_);
    }
    return true;
}
void TextureResidencyManager::cancel_all() {
    const bool resume_admission=accepting_;
    accepting_=false;
    // Project close only; ordinary Scene changes never join disk jobs.
    for (const auto& key : loading_) { entries_.at(key).load_control->cancelled.store(true);
        entries_.at(key).load_control->admission->cancel();entries_.at(key).load_control->diagnostics.cancel_requested(); }
    // Queued requests have no async future. Remove them before explicit drain.
    for(auto it=loading_.begin();it!=loading_.end();){auto& entry=entries_.at(*it);++it;
        if(!entry.load_future.valid()){detach_load(entry);set_state(entry,TextureResidencyState::Unloaded);}}
    for (const auto& key : loading_) entries_.at(key).load_future.wait();
    for (auto& cancelled : cancelled_loads_) cancelled.future.wait();
    while (!loading_.empty() || !cancelled_loads_.empty()) update();
    accepting_=resume_admission; // cancel/drain is reusable; Project owner controls close/reopen
}
void TextureResidencyManager::clear() {
    cancel_all(); entries_.clear(); ready_.clear();ready_times_.clear();ready_bytes_=0; loading_.clear(); cancelled_loads_.clear();
    state_counts_ = {}; resident_bytes_ = reference_count_ = 0; accounting_valid_ = true;
    loading_cursor_.reset(); eviction_cursor_.reset();
    accepting_=true;
}
std::optional<TextureResidencySnapshot> TextureResidencyManager::find(const std::string& uuid) const {
    const auto* entry = find_uuid(uuid); if (!entry) return {};
    auto snapshot = entry->snapshot; snapshot.reference_count = references(*entry); return snapshot;
}
std::shared_ptr<assets::TextureAsset> TextureResidencyManager::cpu_asset(const std::string& uuid) const {
    const auto* entry = find_uuid(uuid); return entry ? entry->cpu_asset : nullptr;
}
TextureResidencyStatistics TextureResidencyManager::statistics() const {
    fd::Scope profile(fd::Stage::TextureStatistics);
    TextureResidencyStatistics result; result.resident_bytes = resident_bytes_; result.budget_bytes = budget_bytes_;
    result.entry_count = entries_.size(); result.reference_count = reference_count_; result.eviction_count = eviction_count_;
    result.mip_eviction_count = mip_eviction_count_; result.reload_count = reload_count_;
    result.failed_count = state_counts_[index(TextureResidencyState::Failed)];
    result.unloaded_count = state_counts_[index(TextureResidencyState::Unloaded)];
    result.artifact_jobs = loading_.size(); result.ready_count = state_counts_[index(TextureResidencyState::ReadyForUpload)];
    result.uploading_count = state_counts_[index(TextureResidencyState::Uploading)];
    result.pending_count = result.artifact_jobs + result.ready_count + result.uploading_count;
    result.cancellation_requested_jobs = cancelled_loads_.size(); result.cancelled_load_results = cancelled_load_results_;
    result.queued_jobs=state_counts_[index(TextureResidencyState::Queued)];
    result.awaiting_commit_bytes=ready_bytes_;
    result.awaiting_commit_count=ready_.size();
    result.oldest_commit_ms=ready_times_.empty()?0.:std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-ready_times_.begin()->first).count();
    if(commit_congested())result.commit_backpressured=result.queued_jobs;
    // Only current active loads (bounded by admission), not historical entries.
    // Ready futures remain charged even before their budgeted acceptance.
    for(const auto& key:loading_){const auto& entry=entries_.at(key);const auto ns=entry.load_control?entry.load_control->ready_ns.load():0;
        if(ns){++result.awaiting_commit_count;result.awaiting_commit_bytes+=entry.load_control->ready_bytes.load();
            const auto now=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
            if(uint64_t(now)>=ns)result.oldest_commit_ms=std::max(result.oldest_commit_ms,double(uint64_t(now)-ns)/1e6);}}
    result.accounting_valid = accounting_valid_; return result;
}
bool TextureResidencyManager::debug_validate() const {
    std::array<uint64_t, 9> states{}; uint64_t bytes = 0, refs = 0;
    for (const auto& [key, entry] : entries_) {
        ++states[index(entry.snapshot.state)];
        if (entry.snapshot.resident_bytes > maximum - bytes || references(entry) > maximum - refs) return false;
        bytes += entry.snapshot.resident_bytes; refs += references(entry);
        if (loading_.contains(key) != (entry.load_future.valid() || entry.snapshot.state==TextureResidencyState::Queued) ||
            ready_.contains(key) != (entry.snapshot.state == TextureResidencyState::ReadyForUpload && !entry.ready_taken)) return false;
    }
    uint64_t waiting=0;
    for(const auto& key:ready_)waiting+=entries_.at(key).ready_bytes;
    return accounting_valid_ && states == state_counts_ && bytes == resident_bytes_ && refs == reference_count_&&
        waiting==ready_bytes_&&ready_.size()==ready_times_.size();
}
} // namespace sentwin::rhi::vulkan

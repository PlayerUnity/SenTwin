#include "GpuMeshCache.h"
#include "../../core/FrameDiagnostics.h"
#include <algorithm>
#include <limits>

namespace sentwin::rhi::vulkan {
namespace fd=sentwin::core::diagnostics;
namespace {
constexpr auto maximum=std::numeric_limits<uint64_t>::max();
void increment(uint64_t& value) {if(value!=maximum)++value;}
uint64_t epoch_after(uint64_t epoch,uint64_t delay) {return delay>maximum-epoch?maximum:epoch+delay;}
}

struct GpuMeshCache::Accounting {
    std::mutex mutex;
    uint64_t tickets=0,meshes=0,allocated=0;
    bool valid=true;
};
struct GpuMeshCache::UploadSubscription final : GpuMeshUploadListener {
    std::weak_ptr<Accounting> accounting;
    uint64_t pending=0;
    uint64_t allocated=0;
    bool attached=false;
    explicit UploadSubscription(const std::shared_ptr<Accounting>& value):accounting(value){}
    void add(Accounting& a,uint64_t value) {
        if(value>maximum-a.tickets){a.valid=false;a.tickets=maximum;}else a.tickets+=value;
        if(value) {if(a.meshes==maximum)a.valid=false;else ++a.meshes;}
    }
    void subtract(Accounting& a,uint64_t value) {
        if(value>a.tickets){a.valid=false;a.tickets=0;}else a.tickets-=value;
        if(value){if(!a.meshes)a.valid=false;else --a.meshes;}
    }
    void uploads_changed(uint64_t value,uint64_t bytes,bool valid) override {
        if(auto a=accounting.lock()) {
            std::scoped_lock lock(a->mutex);
            if(attached){
                subtract(*a,pending);add(*a,value);
                if(allocated>a->allocated || bytes>maximum-(a->allocated-allocated))a->valid=false;
                else a->allocated=a->allocated-allocated+bytes;
                a->valid &= valid;
            }
            pending=value;allocated=bytes;source_valid=valid;
        }
    }
    bool source_valid=true;
    void attach() {
        auto a=accounting.lock();if(!a)return;
        std::scoped_lock lock(a->mutex);
        if(!attached){
            add(*a,pending);
            if(allocated>maximum-a->allocated)a->valid=false;else a->allocated+=allocated;
            a->valid &= source_valid;attached=true;
        }
    }
    void detach() {
        if(auto a=accounting.lock()) {
            std::scoped_lock lock(a->mutex);
            if(attached){
                subtract(*a,pending);
                if(allocated>a->allocated)a->valid=false;else a->allocated-=allocated;
                attached=false;
            }
        }
    }
    ~UploadSubscription(){detach();}
};

GpuMeshCache::GpuMeshCache():accounting_(std::make_shared<Accounting>()){}
GpuMeshCache::~GpuMeshCache() {
    Storage active,retired;
    {std::scoped_lock lock(mutex_);active.swap(active_);retired.swap(retired_);}
    // GPU/CPU resource destruction occurs after leaving the cache mutex.
}

std::shared_ptr<GpuMesh> GpuMeshCache::find(const GpuMeshCacheKey& key) const {
    std::scoped_lock lock(mutex_);
    const StorageKey first{key,0};
    if(const auto it=active_.lower_bound(first);it!=active_.end() && it->first.key==key)return it->second.mesh;
    if(const auto it=retired_.lower_bound(first);it!=retired_.end() && it->first.key==key)return it->second.mesh;
    return {};
}

std::shared_ptr<GpuMesh> GpuMeshCache::acquire(const GpuMeshCacheKey& key,uint64_t bytes,uint64_t epoch,
    Factory factory,bool* hit) {
    uint64_t generation;
    std::shared_ptr<Accounting> accounting;
    std::shared_ptr<std::mutex> gate;
    const StorageKey first{key,0};
    {
        std::scoped_lock lock(mutex_);
        const auto found=active_.lower_bound(first);
        if(found!=active_.end() && found->first.key==key) {
            increment(counters_.cache_hits);found->second.last_used_frame=epoch;
            if(hit)*hit=true;return found->second.mesh;
        }
        increment(counters_.cache_misses);if(hit)*hit=false;
        generation=mutation_generation_;accounting=accounting_;
        if(generation==maximum)return {}; // exhausted invalidation identity must never alias a late factory
        auto& weak=admission_gates_[key];gate=weak.lock();
        if(!gate){gate=std::make_shared<std::mutex>();weak=gate;}
    }
    std::unique_lock admission_lock(*gate); // CPU admission coalescing, never the cache mutex
    // Remove failed/throwing admissions too. Keep the gate while any waiter owns
    // it, otherwise a new caller could run a second same-key factory concurrently.
    struct GateCleanup {
        GpuMeshCache& cache;const GpuMeshCacheKey& key;const std::shared_ptr<std::mutex>& gate;
        ~GateCleanup(){
            std::scoped_lock lock(cache.mutex_);
            const auto it=cache.admission_gates_.find(key);
            if(it!=cache.admission_gates_.end() && gate.use_count()==1 &&
                !it->second.owner_before(gate) && !gate.owner_before(it->second))cache.admission_gates_.erase(it);
        }
    } cleanup{*this,key,gate};
    {
        std::scoped_lock lock(mutex_);
        if(generation!=mutation_generation_)return {};
        const auto found=active_.lower_bound(first);
        if(found!=active_.end() && found->first.key==key) {
            increment(counters_.cache_hits);found->second.last_used_frame=epoch;
            if(hit)*hit=true;return found->second.mesh;
        }
    }
    // Factories can allocate, enqueue uploads, fail, or re-enter the cache.
    // None of that work or destruction of a losing candidate holds mutex_.
    auto mesh=factory?factory():nullptr;
    if(!mesh)return {};
    auto uploads=std::make_shared<UploadSubscription>(accounting);
    mesh->observe_uploads(uploads,mesh);
    {
        std::scoped_lock lock(mutex_);
        if(generation!=mutation_generation_)return {};
        const auto found=active_.lower_bound(first);
        if(found!=active_.end() && found->first.key==key) {
            increment(counters_.cache_hits);found->second.last_used_frame=epoch;
            if(hit)*hit=true;return found->second.mesh;
        }
        if(next_token_==maximum || active_bytes_>maximum-retired_bytes_ ||
            bytes>maximum-(active_bytes_+retired_bytes_))return {};
        const auto token=next_token_;
        active_.emplace(StorageKey{key,token},Entry{mesh,uploads,bytes,0,epoch});
        ++next_token_;active_bytes_+=bytes;uploads->attach();
        retire_stale_locked(key,epoch_after(epoch,3));
        if(residency_evictions_.erase(key.mesh_uuid))increment(counters_.reload_count);
        increment(counters_.upload_count);increment(topology_generation_);
    }
    return mesh;
}

void GpuMeshCache::retire_locked(Storage::iterator it,uint64_t epoch) {
    const auto bytes=it->second.resident_bytes;
    it->second.retire_after_epoch=epoch;
    // Identical node types/allocators: transfer without allocation, copying GPU
    // ownership, or destroying an Entry while holding mutex_.
    retired_.insert(active_.extract(it));
    active_bytes_-=bytes;retired_bytes_+=bytes;
    increment(counters_.eviction_count);increment(topology_generation_);
}

void GpuMeshCache::invalidate(const std::string& uuid,uint64_t epoch,uint64_t safety) {
    std::scoped_lock lock(mutex_);
    increment(mutation_generation_);
    const StorageKey first{{uuid,{},0},0};
    for(auto it=active_.lower_bound(first);it!=active_.end() && it->first.key.mesh_uuid==uuid;) {
        auto current=it++;retire_locked(current,epoch_after(epoch,safety));
    }
}

void GpuMeshCache::retire_stale_locked(const GpuMeshCacheKey& key,uint64_t epoch) {
    const StorageKey first{{key.mesh_uuid,{},0},0};
    for(auto it=active_.lower_bound(first);it!=active_.end() && it->first.key.mesh_uuid==key.mesh_uuid;) {
        auto current=it++;
        if(current->first.key!=key){increment(counters_.stale_version_checks);retire_locked(current,epoch);}
    }
}

GpuMeshCleanupResult GpuMeshCache::collect_garbage(uint64_t epoch,uint64_t resources,uint64_t bytes,uint64_t checks) {
    fd::Scope profile(fd::Stage::MeshRetirement);
    Storage garbage;GpuMeshCleanupResult result;
    {
        std::scoped_lock lock(mutex_);
        const auto limit=std::min<uint64_t>({checks,kMaximumMaintenanceChecks,retired_.size()});
        if(!resources || !bytes)return result;
        while(!retired_.empty() && result.inspected<limit && result.resources<resources) {
            auto it=retired_cursor_?retired_.upper_bound(*retired_cursor_):retired_.begin();
            if(it==retired_.end())it=retired_.begin();
            retired_cursor_=it->first;
            ++result.inspected;fd::count(fd::Counter::MeshRetirementVisit);
            auto& e=it->second;
            if(e.retire_after_epoch>epoch || e.mesh.use_count()!=1)continue;
            {std::scoped_lock upload_lock(accounting_->mutex);
                if(!accounting_->valid || e.uploads->pending)continue;}
            if(result.resources && (result.bytes>=bytes || e.resident_bytes>bytes-result.bytes))continue;
            result.bytes+=e.resident_bytes;++result.resources;
            retired_bytes_-=e.resident_bytes;e.uploads->detach();
            garbage.insert(retired_.extract(it));
        }
    }
    return result; // garbage resources destruct outside the cache lock
}

void GpuMeshCache::set_residency_budget(uint64_t bytes,uint64_t cooldown) {
    std::scoped_lock lock(mutex_);budget_bytes_=bytes;cooldown_frames_=cooldown;
}

GpuMeshCleanupResult GpuMeshCache::collect_unused(uint64_t epoch,uint64_t resources,uint64_t bytes,uint64_t checks) {
    fd::Scope profile(fd::Stage::MeshBudgetMaintenance);
    GpuMeshCleanupResult result;
    std::scoped_lock lock(mutex_);
    if(active_bytes_<=budget_bytes_ || !resources || !bytes)return result;
    const auto limit=std::min<uint64_t>({checks,kMaximumMaintenanceChecks,active_.size()});
    while(!active_.empty() && active_bytes_>budget_bytes_ && result.inspected<limit && result.resources<resources) {
        auto it=active_cursor_?active_.upper_bound(*active_cursor_):active_.begin();
        if(it==active_.end())it=active_.begin();
        active_cursor_=it->first;
        ++result.inspected;fd::count(fd::Counter::MeshBudgetVisit);
        const auto& e=it->second;
        if(epoch<e.last_used_frame || epoch-e.last_used_frame<cooldown_frames_ || e.mesh.use_count()!=1)continue;
        {std::scoped_lock upload_lock(accounting_->mutex);
            if(!accounting_->valid || e.uploads->pending)continue;}
        if(result.resources && (result.bytes>=bytes || e.resident_bytes>bytes-result.bytes))continue;
        // Reserve eviction-history metadata before any state transition.
        residency_evictions_.insert_or_assign(it->first.key.mesh_uuid,epoch);
        result.bytes+=e.resident_bytes;++result.resources;
        retire_locked(it,epoch_after(epoch,3));
    }
    return result;
}

std::vector<std::shared_ptr<GpuMesh>> GpuMeshCache::snapshot() const {
    std::scoped_lock lock(mutex_);
    fd::count(fd::Counter::MeshSnapshotVisit,active_.size());
    std::vector<std::shared_ptr<GpuMesh>> result;result.reserve(active_.size());
    for(const auto& [key,e]:active_){(void)key;result.push_back(e.mesh);}
    return result;
}
uint64_t GpuMeshCache::active_entries() const {std::scoped_lock lock(mutex_);return active_.size();}
uint64_t GpuMeshCache::topology_generation() const {std::scoped_lock lock(mutex_);return topology_generation_;}

void GpuMeshCache::clear() {
    auto fresh=std::make_shared<Accounting>();
    Storage active,retired;std::map<std::string,uint64_t> evictions;
    decltype(admission_gates_) gates;
    std::shared_ptr<Accounting> old;
    {
        std::scoped_lock lock(mutex_);
        active.swap(active_);retired.swap(retired_);evictions.swap(residency_evictions_);
        gates.swap(admission_gates_);
        old=std::move(accounting_);accounting_=std::move(fresh);
        active_bytes_=retired_bytes_=0;active_cursor_.reset();retired_cursor_.reset();
        increment(mutation_generation_);increment(topology_generation_);
    }
    // Pending tickets retain a typed parent upload lease; clearing cache ownership
    // neither cancels shared uploads nor destroys incomplete/in-flight resources.
}

GpuMeshCacheStatistics GpuMeshCache::statistics_locked() const {
    auto result=counters_;
    result.active_entries=active_.size();result.retired_entries=retired_.size();
    result.active_estimated_bytes=active_bytes_;result.retired_estimated_bytes=retired_bytes_;
    result.resident_bytes=active_bytes_+retired_bytes_;result.budget_bytes=budget_bytes_;
    std::scoped_lock lock(accounting_->mutex);
    result.pending_upload_count=accounting_->meshes;result.pending_ticket_count=accounting_->tickets;
    result.recorded_allocation_bytes=accounting_->allocated;
    result.accounting_valid=accounting_->valid;
    return result;
}
GpuMeshCacheStatistics GpuMeshCache::statistics() const {
    fd::Scope profile(fd::Stage::MeshStatistics);fd::count(fd::Counter::MeshStatisticsCalls);
    std::scoped_lock lock(mutex_);return statistics_locked();
}
GpuMeshCacheStatistics GpuMeshCache::detailed_statistics() const {
    fd::Scope profile(fd::Stage::ResourceDiagnosticSnapshot);
    std::scoped_lock lock(mutex_);
    auto result=statistics_locked();result.references_sampled=result.residency_sampled=true;
    const auto visit=[&](const Storage& storage) {
        for(const auto& [key,e]:storage) {
            (void)key;fd::count(fd::Counter::MeshStatisticsVisit);
            const auto references=e.mesh.use_count()-1;
            if(uint64_t(references)>maximum-result.reference_count)result.accounting_valid=false;
            else result.reference_count+=references;
            if(!e.mesh->upload_complete())++result.not_fully_resident_count;
        }
    };
    visit(active_);visit(retired_);return result;
}
bool GpuMeshCache::debug_validate() const {
    std::scoped_lock lock(mutex_);std::scoped_lock upload_lock(accounting_->mutex);
    uint64_t active=0,retired=0,tickets=0,meshes=0,allocated=0;bool valid=accounting_->valid;
    const auto visit=[&](const Storage& storage,uint64_t& total) {
        for(const auto& [key,e]:storage) {
            (void)key;
            if(e.resident_bytes>maximum-total || e.uploads->pending>maximum-tickets ||
                e.uploads->allocated>maximum-allocated){valid=false;return;}
            total+=e.resident_bytes;tickets+=e.uploads->pending;meshes+=e.uploads->pending!=0;
            allocated+=e.uploads->allocated;
            const auto diagnostic=e.mesh->diagnostic_snapshot();
            valid &= e.uploads->attached && e.uploads->source_valid && bool(e.mesh) &&
                e.uploads->allocated==diagnostic.recorded_allocation_bytes &&
                e.uploads->pending==diagnostic.incomplete_tickets;
        }
    };
    visit(active_,active);visit(retired_,retired);
    return valid && active==active_bytes_ && retired==retired_bytes_ &&
        tickets==accounting_->tickets && meshes==accounting_->meshes && allocated==accounting_->allocated;
}
GpuMeshDiagnosticSnapshot GpuMeshCache::diagnostic_snapshot() const {
    fd::Scope profile(fd::Stage::ResourceDiagnosticSnapshot);std::scoped_lock lock(mutex_);
    GpuMeshDiagnosticSnapshot result;
    const auto visit=[&](const Storage& storage) {
        for(const auto& [key,e]:storage) {
            (void)key;fd::count(fd::Counter::DiagnosticMeshVisit);
            const auto d=e.mesh->diagnostic_snapshot();
            result.unloaded_chunks+=d.unloaded_chunks;result.uploading_chunks+=d.uploading_chunks;
            result.resident_chunks+=d.resident_chunks;result.failed_chunks+=d.failed_chunks;
            result.incomplete_tickets+=d.incomplete_tickets;result.failed_tickets+=d.failed_tickets;
            result.cancelled_tickets+=d.cancelled_tickets;result.recorded_allocation_bytes+=d.recorded_allocation_bytes;
        }
    };
    visit(active_);visit(retired_);return result;
}
} // namespace sentwin::rhi::vulkan

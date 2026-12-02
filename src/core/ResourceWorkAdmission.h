#pragma once
// A permit queue, NOT an executor. Owns no task callable, Scene or AssetManager.
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#include <algorithm>
#include <limits>
#include <stdexcept>
namespace sentwin::core {
inline constexpr uint64_t resource_mib=1024ull*1024;
enum class ResourceWorkKind:size_t { ModelRead,TextureDecode,PreviewPrepare,Count };
enum class ResourceWorkPriority { Foreground,Visible,Background };
enum class ResourceAdmissionError { None,Closed,Nested,QueueCapacity,DescriptorTooLarge,WorkEstimateTooLarge };
inline const char* resource_admission_error_name(ResourceAdmissionError error){
    switch(error){case ResourceAdmissionError::None:return "None";case ResourceAdmissionError::Closed:return "Closed";
    case ResourceAdmissionError::Nested:return "NestedResourceWait";case ResourceAdmissionError::QueueCapacity:return "QueueCapacity";
    case ResourceAdmissionError::DescriptorTooLarge:return "DescriptorTooLarge";case ResourceAdmissionError::WorkEstimateTooLarge:return "WorkEstimateTooLarge";}
    return "Unknown";
}
enum class ResourceAdmissionPhase { Queued,Granted,Running,Finished,Cancelled };
struct ResourceWorkLimits {
    uint32_t total=4,cpu=2,io=2,fair_burst=8;
    std::array<uint32_t,3> concurrent{2,2,1}, outstanding{16,256,16};
    std::array<uint64_t,3> descriptor_bytes{32*resource_mib,8*resource_mib,2*resource_mib};
    std::array<uint64_t,3> working_bytes{1024*resource_mib,2048*resource_mib,128*resource_mib};
    std::array<uint64_t,3> unknown_working{256*resource_mib,64*resource_mib,64*resource_mib};
    uint64_t total_descriptor_bytes=48*resource_mib,total_working_bytes=4096*resource_mib;
    uint64_t unknown_descriptor_bytes=64*1024;
    static ResourceWorkLimits for_hardware(unsigned threads){ResourceWorkLimits r;
        r.total=std::min(4u,threads>2?threads-2:1u);r.cpu=std::min(2u,r.total);r.io=std::min(2u,r.total);
        for(auto& n:r.concurrent)n=std::min(n,r.cpu);return r;}
};
struct ResourceWorkSpec {
    ResourceWorkKind kind{};ResourceWorkPriority priority=ResourceWorkPriority::Foreground;
    uint64_t descriptor_bytes=0,working_bytes=0; // zero means UNKNOWN, not free
    uint64_t project=0,operation=0,generation=0,task_id=0;
    bool cpu=true,io=true,working_estimate_known=false;
};
struct ResourceWorkStatistics {
    uint32_t granted=0,running=0,cpu=0,io=0,queued=0,outstanding=0;
    uint64_t descriptor_bytes=0,reserved_working_bytes=0,unknown_working=0;
    uint64_t cancelled_queued=0,cancelled_running=0,rejected=0,grants=0;
    std::array<uint32_t,3> category_active{},category_running{},category_queued{},category_outstanding{};
    std::array<uint64_t,3> category_descriptors{},category_working{};
};
class ResourceWorkAdmission;
class ResourceWorkRequest;
class ResourceWorkPermit;
inline thread_local unsigned resource_work_depth=0;
namespace resource_work_detail {
struct Record {
    ResourceWorkSpec spec;uint64_t sequence=0;
    uint32_t bypasses=0;
    ResourceAdmissionPhase phase=ResourceAdmissionPhase::Queued;
    bool cancelled=false,registered=false,memory=false;
};
struct State {
    std::mutex mutex;std::condition_variable changed;bool closed=false;
    ResourceWorkLimits limits;ResourceWorkStatistics stats;uint64_t sequence=0;
    std::vector<std::weak_ptr<Record>> records;
    explicit State(ResourceWorkLimits l):limits(l){
        if(!l.total||!l.cpu||!l.io||!l.fair_burst||!l.total_descriptor_bytes||!l.total_working_bytes||!l.unknown_descriptor_bytes)
            throw std::invalid_argument("Resource admission limits must be positive");
        size_t capacity=0;
        for(size_t i=0;i<3;++i){
            if(!l.concurrent[i]||!l.outstanding[i]||l.outstanding[i]>4096||!l.descriptor_bytes[i]||!l.working_bytes[i]||
                !l.unknown_working[i]||l.unknown_working[i]>l.working_bytes[i]||l.unknown_working[i]>l.total_working_bytes)
                throw std::invalid_argument("Invalid resource category limits");
            capacity+=l.outstanding[i];
        }
        records.reserve(capacity);
    }
    size_t k(const Record& r)const{return size_t(r.spec.kind);}
    bool fits(const Record& r)const{
        const auto t=k(r);return stats.granted+stats.running<limits.total&&stats.category_active[t]<limits.concurrent[t]&&
            (!r.spec.cpu||stats.cpu<limits.cpu)&&(!r.spec.io||stats.io<limits.io)&&
            r.spec.working_bytes<=limits.working_bytes[t]-stats.category_working[t]&&
            r.spec.working_bytes<=limits.total_working_bytes-stats.reserved_working_bytes;
    }
    bool leaves_headroom(const Record& next,const Record& aged)const{
        // Once an otherwise legal request has been bypassed often enough,
        // reserve the constrained ledgers while existing owners drain. A stream
        // of small requests must not keep a large one permanently ineligible.
        const auto n=k(next),a=k(aged);
        const auto room=[](uint64_t used,uint64_t limit,uint64_t one,uint64_t two){
            return used<=limit&&one<=limit-used&&two<=limit-used-one;};
        if(!room(stats.granted+stats.running,limits.total,1,1))return false;
        if(n==a&&(!room(stats.category_active[n],limits.concurrent[n],1,1)||
            !room(stats.category_working[n],limits.working_bytes[n],next.spec.working_bytes,aged.spec.working_bytes)))return false;
        if(next.spec.cpu&&aged.spec.cpu&&!room(stats.cpu,limits.cpu,1,1))return false;
        if(next.spec.io&&aged.spec.io&&!room(stats.io,limits.io,1,1))return false;
        return room(stats.reserved_working_bytes,limits.total_working_bytes,next.spec.working_bytes,aged.spec.working_bytes);
    }
    void unqueue(Record& r){--stats.queued;--stats.category_queued[k(r)];}
    void release_slot(Record& r){--stats.category_active[k(r)];if(r.spec.cpu)--stats.cpu;if(r.spec.io)--stats.io;
        if(r.phase==ResourceAdmissionPhase::Granted)--stats.granted;else {--stats.running;--stats.category_running[k(r)];}}
    void unregister(Record& r){if(!r.registered)return;r.registered=false;
        --stats.outstanding;--stats.category_outstanding[k(r)];stats.descriptor_bytes-=r.spec.descriptor_bytes;stats.category_descriptors[k(r)]-=r.spec.descriptor_bytes;
        if(r.memory){stats.reserved_working_bytes-=r.spec.working_bytes;stats.category_working[k(r)]-=r.spec.working_bytes;
            if(!r.spec.working_estimate_known)--stats.unknown_working;r.memory=false;}}
    void dispatch(){
        if(closed){changed.notify_all();return;}
        for(;;){std::shared_ptr<Record> best;
            for(auto it=records.begin();it!=records.end();){auto r=it->lock();if(!r){it=records.erase(it);continue;}++it;
                if(r->phase!=ResourceAdmissionPhase::Queued||!fits(*r))continue;
                if(!best||r->spec.priority<best->spec.priority||(r->spec.priority==best->spec.priority&&r->sequence<best->sequence))best=r;}
            if(!best)break;
            std::shared_ptr<Record> aged;
            for(auto& w:records)if(auto r=w.lock();r&&r->phase==ResourceAdmissionPhase::Queued&&r->bypasses>=limits.fair_burst&&
                (!aged||r->sequence<aged->sequence))aged=r;
            if(aged&&aged!=best){
                if(fits(*aged))best=aged;
                else if(!leaves_headroom(*best,*aged)){
                    std::shared_ptr<Record> other;
                    for(auto& w:records)if(auto r=w.lock();r&&r!=aged&&r->phase==ResourceAdmissionPhase::Queued&&fits(*r)&&leaves_headroom(*r,*aged)&&
                        (!other||r->spec.priority<other->spec.priority||(r->spec.priority==other->spec.priority&&r->sequence<other->sequence)))other=r;
                    if(!other)break;best=std::move(other);
                }
            }
            for(auto& w:records)if(auto r=w.lock();r&&r!=best&&r->phase==ResourceAdmissionPhase::Queued&&r->bypasses<limits.fair_burst)++r->bypasses;
            unqueue(*best);best->phase=ResourceAdmissionPhase::Granted;best->memory=true;
            ++stats.granted;++stats.category_active[k(*best)];if(best->spec.cpu)++stats.cpu;if(best->spec.io)++stats.io;
            stats.reserved_working_bytes+=best->spec.working_bytes;stats.category_working[k(*best)]+=best->spec.working_bytes;
            if(!best->spec.working_estimate_known)++stats.unknown_working;++stats.grants;
        }
        changed.notify_all();
    }
    void cancel(Record& r,bool schedule=true){if(r.cancelled)return;r.cancelled=true;
        if(r.phase==ResourceAdmissionPhase::Running){++stats.cancelled_running;changed.notify_all();return;}
        if(r.phase==ResourceAdmissionPhase::Queued||r.phase==ResourceAdmissionPhase::Granted){
            if(r.phase==ResourceAdmissionPhase::Queued)unqueue(r);else release_slot(r);
            r.phase=ResourceAdmissionPhase::Cancelled;++stats.cancelled_queued;unregister(r);if(schedule)dispatch();}
    }
};
struct Lease {
    std::shared_ptr<State> state;std::shared_ptr<Record> record;
    ~Lease(){if(!state||!record)return;std::lock_guard lock(state->mutex);auto& r=*record;if(!r.registered)return;
        if(r.phase==ResourceAdmissionPhase::Queued)state->unqueue(r);
        else if(r.phase==ResourceAdmissionPhase::Granted||r.phase==ResourceAdmissionPhase::Running)state->release_slot(r);
        state->unregister(r);state->dispatch();}
};
}
class ResourceWorkPermit {
public:
    ResourceWorkPermit()=default;ResourceWorkPermit(const ResourceWorkPermit&)=delete;
    ResourceWorkPermit& operator=(const ResourceWorkPermit&)=delete;
    ResourceWorkPermit(ResourceWorkPermit&& other)noexcept:lease_(std::move(other.lease_)){}
    ResourceWorkPermit& operator=(ResourceWorkPermit&& other)noexcept{finish();lease_=std::move(other.lease_);return *this;}
    ~ResourceWorkPermit(){finish();}
    explicit operator bool()const{return bool(lease_);}
    void finish(){if(!lease_)return;auto lease=std::move(lease_);std::lock_guard lock(lease->state->mutex);
        auto& r=*lease->record;if(r.phase==ResourceAdmissionPhase::Running){lease->state->release_slot(r);r.phase=ResourceAdmissionPhase::Finished;lease->state->dispatch();}}
private:
    friend class ResourceWorkRequest;
    explicit ResourceWorkPermit(std::shared_ptr<resource_work_detail::Lease> lease):lease_(std::move(lease)){}
    std::shared_ptr<resource_work_detail::Lease> lease_;
};
class ResourceWorkExecution {
public:
    explicit ResourceWorkExecution(const ResourceWorkPermit& p):active_(bool(p)){if(active_)++resource_work_depth;}
    ~ResourceWorkExecution(){if(active_)--resource_work_depth;}
    ResourceWorkExecution(const ResourceWorkExecution&)=delete;
private:bool active_;
};
class ResourceWorkRequest {
public:
    void cancel(){std::lock_guard lock(lease_->state->mutex);lease_->state->cancel(*lease_->record);}
    bool cancelled()const{std::lock_guard lock(lease_->state->mutex);return lease_->record->cancelled;}
    ResourceAdmissionPhase phase()const{std::lock_guard lock(lease_->state->mutex);return lease_->record->phase;}
    ResourceWorkPermit try_start(){if(resource_work_depth)return {};std::lock_guard lock(lease_->state->mutex);return start_locked();}
    ResourceWorkPermit wait(){if(resource_work_depth)return {};std::unique_lock lock(lease_->state->mutex);
        lease_->state->changed.wait(lock,[&]{return lease_->record->phase!=ResourceAdmissionPhase::Queued;});return start_locked();}
    void priority(ResourceWorkPriority p){std::lock_guard lock(lease_->state->mutex);lease_->record->spec.priority=p;lease_->state->dispatch();}
    // Explicit stage handoff: the existing cache/upload owner now accounts for
    // the result. Never use this to release memory while execution is running.
    void release_retained(){std::lock_guard lock(lease_->state->mutex);auto& r=*lease_->record;
        if(r.phase==ResourceAdmissionPhase::Finished){lease_->state->unregister(r);lease_->state->dispatch();}}
private:
    friend class ResourceWorkAdmission;
    explicit ResourceWorkRequest(std::shared_ptr<resource_work_detail::Lease> l):lease_(std::move(l)){}
    ResourceWorkPermit start_locked(){auto& r=*lease_->record;if(r.cancelled||r.phase!=ResourceAdmissionPhase::Granted)return {};
        r.phase=ResourceAdmissionPhase::Running;--lease_->state->stats.granted;++lease_->state->stats.running;
        ++lease_->state->stats.category_running[size_t(r.spec.kind)];return ResourceWorkPermit(lease_);}
    std::shared_ptr<resource_work_detail::Lease> lease_;
};
class ResourceWorkAdmission {
public:
    explicit ResourceWorkAdmission(ResourceWorkLimits l=ResourceWorkLimits::for_hardware(std::thread::hardware_concurrency()))
        :state_(std::make_shared<resource_work_detail::State>(l)){}
    ~ResourceWorkAdmission(){close();}
    ResourceWorkAdmission(const ResourceWorkAdmission&)=delete;
    std::shared_ptr<ResourceWorkRequest> request(ResourceWorkSpec spec,ResourceAdmissionError* error=nullptr){
        if(error)*error=ResourceAdmissionError::None;
        if(resource_work_depth){if(error)*error=ResourceAdmissionError::Nested;return {};}
        // Allocate outside the lock. An allocation failure must not destroy the
        // last lease under its own mutex, or roll back unregistered counters.
        auto r=std::make_shared<resource_work_detail::Record>();
        auto lease=std::make_shared<resource_work_detail::Lease>();lease->state=state_;lease->record=r;
        auto ticket=std::shared_ptr<ResourceWorkRequest>(new ResourceWorkRequest(lease));
        auto& s=*state_;std::lock_guard lock(s.mutex);
        const auto fail=[&](ResourceAdmissionError reason)->std::shared_ptr<ResourceWorkRequest>{++s.stats.rejected;if(error)*error=reason;return {};};
        if(s.closed)return fail(ResourceAdmissionError::Closed);
        const auto k=size_t(spec.kind);if(k>=3)return fail(ResourceAdmissionError::DescriptorTooLarge);
        spec.descriptor_bytes=spec.descriptor_bytes?spec.descriptor_bytes:s.limits.unknown_descriptor_bytes;
        spec.working_bytes=spec.working_bytes?spec.working_bytes:s.limits.unknown_working[k];
        if(spec.descriptor_bytes>s.limits.descriptor_bytes[k]||spec.descriptor_bytes>s.limits.total_descriptor_bytes||!spec.descriptor_bytes)return fail(ResourceAdmissionError::DescriptorTooLarge);
        if(spec.working_bytes>s.limits.working_bytes[k]||spec.working_bytes>s.limits.total_working_bytes||!spec.working_bytes)return fail(ResourceAdmissionError::WorkEstimateTooLarge);
        if(s.stats.category_outstanding[k]>=s.limits.outstanding[k]||spec.descriptor_bytes>s.limits.descriptor_bytes[k]-s.stats.category_descriptors[k]||
            spec.descriptor_bytes>s.limits.total_descriptor_bytes-s.stats.descriptor_bytes)return fail(ResourceAdmissionError::QueueCapacity);
        r->spec=spec;r->sequence=++s.sequence;
        // Expired/cancelled records cannot accumulate across repeated requests.
        std::erase_if(s.records,[](const auto& w){auto p=w.lock();return !p||!p->registered;});
        s.records.push_back(r);++s.stats.outstanding;++s.stats.category_outstanding[k];++s.stats.queued;++s.stats.category_queued[k];
        r->registered=true;s.stats.descriptor_bytes+=spec.descriptor_bytes;s.stats.category_descriptors[k]+=spec.descriptor_bytes;s.dispatch();return ticket;
    }
    void cancel_scope(uint64_t project,uint64_t operation){auto& s=*state_;std::lock_guard lock(s.mutex);
        for(auto& w:s.records)if(auto r=w.lock();r&&r->spec.project==project&&r->spec.operation==operation)s.cancel(*r,false);
        s.dispatch();
    }
    void close(){auto& s=*state_;std::lock_guard lock(s.mutex);if(s.closed)return;s.closed=true;
        for(auto& w:s.records)if(auto r=w.lock())s.cancel(*r,false);s.changed.notify_all();}
    ResourceWorkStatistics statistics()const{std::lock_guard lock(state_->mutex);return state_->stats;}
    ResourceWorkLimits limits()const{std::lock_guard lock(state_->mutex);return state_->limits;}
private:std::shared_ptr<resource_work_detail::State> state_;
};
inline std::shared_ptr<ResourceWorkAdmission> resource_work_admission(){static auto instance=std::make_shared<ResourceWorkAdmission>();return instance;}
}

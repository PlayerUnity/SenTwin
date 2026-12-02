#pragma once
#include "GpuUploadQueue.h"
#include <limits>
#include <mutex>
#include <stdexcept>

namespace sentwin::rhi::vulkan {
class GpuMesh;
struct GpuMeshUploadListener {
    virtual ~GpuMeshUploadListener()=default;
    virtual void uploads_changed(uint64_t pending,uint64_t allocated,bool valid)=0;
};
// Derived upload accounting, not residency or a second resource cache. Only
// existing queue ticket completion advances it; it never marks a ticket ready.
class GpuMeshUploadActivity : public std::enable_shared_from_this<GpuMeshUploadActivity> {
    std::mutex mutex_;
    uint64_t pending_=0;
    uint64_t allocated_=0;
    bool valid_=true;
    std::weak_ptr<GpuMesh> owner_;
    std::shared_ptr<GpuMesh> upload_lease_;
    std::vector<std::weak_ptr<GpuMeshUploadListener>> listeners_;
    void notify_locked() {
        for(auto it=listeners_.begin();it!=listeners_.end();)
            if(auto l=it->lock()){l->uploads_changed(pending_,allocated_,valid_);++it;}else it=listeners_.erase(it);
    }
    void completed() {
        std::shared_ptr<GpuMesh> release;
        {
            std::scoped_lock lock(mutex_);
            if(!pending_)std::terminate();
            --pending_;notify_locked();
            if(!pending_)release=std::move(upload_lease_);
        } // Last parent lease/destruction must not run under the activity mutex.
    }
public:
    // Recorded Mesh-owned ranges/buffers, not reserved page capacity. Transfers
    // between current/upgrade/retired slots must not change this accounting.
    void allocation_added(uint64_t bytes) {
        std::scoped_lock lock(mutex_);
        if(bytes>std::numeric_limits<uint64_t>::max()-allocated_)valid_=false;
        else allocated_+=bytes;
        notify_locked();
    }
    void allocation_removed(uint64_t bytes) {
        std::scoped_lock lock(mutex_);
        if(bytes>allocated_)valid_=false;
        else allocated_-=bytes;
        notify_locked();
    }
    void discard_allocation_records() {
        std::scoped_lock lock(mutex_);
        allocated_=0;notify_locked();
    }
    void track(const std::shared_ptr<GpuUploadTicket>& ticket,const std::shared_ptr<GpuMesh>& owner) {
        if(!ticket || ticket->complete)return;
        auto self=shared_from_this();
        std::function<void()> completion=[self]{self->completed();};
        std::scoped_lock lock(mutex_);
        if(ticket->completion_callback || pending_==std::numeric_limits<uint64_t>::max())
            throw std::overflow_error("Invalid/overflowing Mesh upload accounting");
        ticket->completion_callback=std::move(completion);
        if(owner)owner_=owner;
        ++pending_;
        if(!upload_lease_)upload_lease_=owner_.lock();
        notify_locked();
    }
    void subscribe(const std::shared_ptr<GpuMeshUploadListener>& listener,const std::shared_ptr<GpuMesh>& owner) {
        std::scoped_lock lock(mutex_);
        listeners_.push_back(listener);owner_=owner;
        if(pending_ && !upload_lease_)upload_lease_=owner;
        listener->uploads_changed(pending_,allocated_,valid_);
    }
};
}

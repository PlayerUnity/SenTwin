#pragma once
#include "FrameWorkBudget.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>

namespace sentwin::core {
enum class CommitLane : size_t { Texture, Model, Preview, Upload, Count };
enum class CommitReason : size_t { TextureAccept, TextureUpload, ModelHandoff, MeshPreparation,
    ResultRelease, ModelTexture, ModelPublish, PreviewAccept, UploadBatch, Cleanup, TexturePublish, SceneCandidate, SceneSwitch, Count };
inline constexpr std::array commit_reason_names{"Texture result acceptance", "Texture GPU registration", "Model result handoff",
    "Atomic Mesh preparation", "CPU result release", "Model texture registration", "Atomic ModelInstance publication",
    "Preview result acceptance", "GPU upload recording/submission", "Expired/cancelled result cleanup", "Texture resident publication", "Scene candidate construction", "Runtime Scene switch"};
static_assert(commit_reason_names.size()==size_t(CommitReason::Count));
struct CommitLaneSample {
    double cpu_ms=0, max_step_ms=0, oldest_ms=0;
    uint64_t steps=0, awaiting=0, awaiting_bytes=0, backpressured=0, deferred=0, overruns=0;
    CommitReason overrun_reason=CommitReason::Count;
};
struct CommitSample {
    uint64_t frame=0, project=0;
    double cpu_ms=0, budget_ms=18;
    uint64_t steps=0, overruns=0;
    std::array<CommitLaneSample,size_t(CommitLane::Count)> lanes{};
};

// Renderer-owned, main-thread-only accounting, not a scheduler/queue or another
// diagnostics clock. Supplied durations allow deterministic tests. Every actual
// execution segment consumes the SAME envelope; idle time between pumps does not.
class ResourceCommitBudget {
public:
    void begin_frame(uint64_t frame,uint64_t project=0) noexcept {
        previous_=sample_;
        if(sample_.project!=project)blocked_.fill(false);
        priority_=size_t(CommitLane::Count);
        for(size_t n=0;n<size_t(CommitLane::Count);++n) {
            const auto k=(cursor_+n)%size_t(CommitLane::Count);
            if(blocked_[k]) {priority_=k;cursor_=(k+1)%size_t(CommitLane::Count);break;}
        }
        blocked_.fill(false);sample_={};sample_.frame=frame;sample_.project=project;
        total_={512,UINT64_MAX,18};light_={32,UINT64_MAX,2};light_ms_=0;
    }
    bool admit(CommitLane lane, CommitReason reason, uint64_t bytes=0) noexcept {
        const auto k=size_t(lane);
        const bool light=is_light(reason);
        // Exactly one protected first step, rotated among last frame's blocked
        // lanes. An absent/hidden owner can waste at most this frame: protection
        // expires, and other blocked owners rotate next frame. No callback/wait.
        const bool allowed=(priority_==size_t(CommitLane::Count)||priority_==k) &&
            total_.can_start(0,sample_.cpu_ms) && (!light||light_.can_start(bytes,light_ms_));
        if(!allowed){blocked_[k]=true;++sample_.lanes[k].deferred;return false;}
        if(priority_==k)priority_=size_t(CommitLane::Count);
        return true;
    }
    void finish(CommitLane lane, CommitReason reason, uint64_t bytes, double ms) noexcept {
        ms=std::isfinite(ms)&&ms>=0?ms:0;
        auto& row=sample_.lanes[size_t(lane)];row.cpu_ms+=ms;++row.steps;
        const bool slowest=ms>=row.max_step_ms;
        row.max_step_ms=std::max(row.max_step_ms,ms);
        sample_.cpu_ms+=ms;++sample_.steps;total_.finish(0,sample_.cpu_ms);
        if(is_light(reason)){light_ms_+=ms;light_.finish(bytes,light_ms_);}
        if(total_.overrun || (is_light(reason)&&light_.overrun) ||
            (lane==CommitLane::Model&&ms>16) || (reason==CommitReason::UploadBatch&&ms>4)) {
            ++row.overruns;++sample_.overruns;
            if(slowest||row.overrun_reason==CommitReason::Count)row.overrun_reason=reason;
        }
    }
    void observe(CommitLane lane,uint64_t count,uint64_t bytes,double oldest_ms,uint64_t backpressured=0) noexcept {
        auto& r=sample_.lanes[size_t(lane)];r.awaiting=count;r.awaiting_bytes=bytes;
        r.oldest_ms=oldest_ms<0?-1:oldest_ms;r.backpressured=backpressured;
    }
    void idle(CommitLane lane) noexcept {if(priority_==size_t(lane))priority_=size_t(CommitLane::Count);}
    double remaining_ms()const noexcept{return std::max(0.,total_.time_limit_ms-sample_.cpu_ms);}
    const CommitSample& sample()const noexcept{return sample_;}
    const CommitSample& previous()const noexcept{return previous_;}
private:
    static bool is_light(CommitReason r) noexcept {return r==CommitReason::TextureAccept||r==CommitReason::TextureUpload||
        r==CommitReason::ModelHandoff||r==CommitReason::PreviewAccept||r==CommitReason::TexturePublish;}
    FrameWorkBudget total_{512,UINT64_MAX,18},light_{32,UINT64_MAX,2};
    double light_ms_=0;
    CommitSample sample_,previous_;
    std::array<bool,size_t(CommitLane::Count)> blocked_{};
    size_t priority_=size_t(CommitLane::Count),cursor_=0;
};

// Non-owning TLS routing only. The Renderer owns the ledger and a stack binding
// bounds its lifetime to draw_frame, including early return/exception. Workers,
// initialization and explicit shutdown/drain have no frame admission context.
inline thread_local ResourceCommitBudget* active_resource_commit_budget=nullptr;
class CommitBudgetSuspension {
public:
    CommitBudgetSuspension()noexcept:old_(active_resource_commit_budget){active_resource_commit_budget=nullptr;}
    ~CommitBudgetSuspension(){active_resource_commit_budget=old_;}
    CommitBudgetSuspension(const CommitBudgetSuspension&)=delete;
private:ResourceCommitBudget* old_;
};
class CommitFrameBinding {
public:
    CommitFrameBinding(ResourceCommitBudget& b,uint64_t frame,uint64_t project=0):old_(active_resource_commit_budget){
        b.begin_frame(frame,project);active_resource_commit_budget=&b;
    }
    ~CommitFrameBinding(){active_resource_commit_budget=old_;}
    CommitFrameBinding(const CommitFrameBinding&)=delete;
private:ResourceCommitBudget* old_;
};
class CommitStep {
public:
    CommitStep(CommitLane lane,CommitReason reason,uint64_t bytes=0,bool cleanup=false) noexcept
        :budget_(active_resource_commit_budget),lane_(lane),reason_(reason),bytes_(bytes),
         admitted_(!budget_||cleanup||budget_->admit(lane,reason,bytes)),started_(std::chrono::steady_clock::now()){}
    ~CommitStep(){finish();}
    CommitStep(const CommitStep&)=delete;
    explicit operator bool()const noexcept{return admitted_;}
    void finish() noexcept {if(admitted_&&budget_){budget_->finish(lane_,reason_,bytes_,
        std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started_).count());budget_=nullptr;}}
private:
    ResourceCommitBudget* budget_;CommitLane lane_;CommitReason reason_;uint64_t bytes_;
    bool admitted_;std::chrono::steady_clock::time_point started_;
};
} // namespace sentwin::core

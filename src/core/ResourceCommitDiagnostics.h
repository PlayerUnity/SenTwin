#pragma once
#include "FrameDiagnosticsResources.h"
#include "ResourceCommitBudget.h"
namespace sentwin::core::diagnostics {
inline void observe_resource_commits(ResourceSample& sample,const CommitSample& commit){
    if(!commit.frame||(commit.project&&commit.project!=sample.project))return; // N/A, never an old Project's zero/cost
    using M=ResourceMetric;
    auto& total=sample.add(ResourceKind::ResourceCommit);total.cpu_ms=commit.cpu_ms;total.cpu_budget_ms=commit.budget_ms;
    total.source_render_frame=commit.frame;total[M::CommitSteps]=commit.steps;total[M::Overruns]=commit.overruns;
    constexpr std::array kinds{ResourceKind::TextureCommit,ResourceKind::ModelCommit,ResourceKind::PreviewCommit,ResourceKind::UploadCommit};
    for(size_t i=0;i<kinds.size();++i){const auto& s=commit.lanes[i];auto& r=sample.add(kinds[i]);
        r.source_render_frame=commit.frame;r.cpu_ms=s.cpu_ms;r[M::CommitSteps]=s.steps;r[M::AwaitingCommit]=s.awaiting;
        r[M::AwaitingBytes]=s.awaiting_bytes;r[M::OldestWaitUs]=s.oldest_ms<0?UINT64_MAX:uint64_t(s.oldest_ms*1000);
        r[M::MaxStepUs]=uint64_t(s.max_step_ms*1000);r[M::Overruns]=s.overruns;
        r[M::Backpressured]=s.backpressured;r[M::Deferred]=s.deferred;
        if(s.overrun_reason<CommitReason::Count)r.overrun_reason=uint32_t(s.overrun_reason);
    }
}
}

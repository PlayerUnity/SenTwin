#include "../../src/core/ResourceCommitBudget.h"
#include <iostream>
#include <stdexcept>
using namespace sentwin::core;
void check(bool b,const char* s){if(!b)throw std::runtime_error(s);}
int main(){try{
    ResourceCommitBudget b;b.begin_frame(1);
    check(b.admit(CommitLane::Texture,CommitReason::TextureUpload),"first step");
    b.finish(CommitLane::Texture,CommitReason::TextureUpload,32,3);
    check(!b.admit(CommitLane::Preview,CommitReason::PreviewAccept),"light lanes share actual time");
    check(b.admit(CommitLane::Model,CommitReason::MeshPreparation),"model keeps legacy heavy lane");
    b.finish(CommitLane::Model,CommitReason::MeshPreparation,1024,16);
    check(!b.admit(CommitLane::Upload,CommitReason::UploadBatch),"one global CPU envelope, not per service");
    check(b.sample().cpu_ms==19&&b.sample().overruns==2,"atomic overshoot measured, not hidden");
    b.begin_frame(2);check(b.previous().frame==1&&b.previous().steps==2,"freeze completed frame");
    check(!b.admit(CommitLane::Texture,CommitReason::TextureUpload),"late deferred lane protected");
    check(b.admit(CommitLane::Preview,CommitReason::PreviewAccept,UINT64_MAX),"oversize old result progresses");
    b.finish(CommitLane::Preview,CommitReason::PreviewAccept,0,.1);
    check(b.admit(CommitLane::Texture,CommitReason::TextureAccept),"protection released by one step");
    for(int f=3;f<15;++f){
        b.begin_frame(f);
        // Fixed caller order plus a 20ms atomic step cannot starve later lanes.
        for(size_t k=0;k<4;++k)if(b.admit(CommitLane(k),CommitReason::MeshPreparation))
            b.finish(CommitLane(k),CommitReason::MeshPreparation,0,20);
    }
    std::array<int,4> advances{};
    for(int f=15;f<31;++f){b.begin_frame(f);for(size_t k=0;k<4;++k)
        if(b.admit(CommitLane(k),CommitReason::MeshPreparation)){++advances[k];b.finish(CommitLane(k),CommitReason::MeshPreparation,0,20);}}
    for(auto n:advances)check(n>=3,"bounded rotating fairness");
    b=ResourceCommitBudget{};b.begin_frame(32);
    for(int n=0;n<32;++n){check(b.admit(CommitLane::Preview,CommitReason::PreviewAccept),"32 light steps");b.finish(CommitLane::Preview,CommitReason::PreviewAccept,0,0);}
    check(!b.admit(CommitLane::Model,CommitReason::ModelHandoff),"one shared step quota");
    b.begin_frame(33);check(b.admit(CommitLane::Model,CommitReason::ModelHandoff),"next frame advances");
    b.observe(CommitLane::Model,2,4096,17,4);
    check(b.sample().lanes[1].awaiting_bytes==4096&&b.sample().lanes[1].backpressured==4,"queue observation no ownership");
    {CommitFrameBinding binding(b,34);{CommitStep step(CommitLane::Model,CommitReason::ModelPublish);check(bool(step),"RAII admission");}
     check(b.sample().steps==1,"scope charged on exit");}
    check(active_resource_commit_budget==nullptr,"no stale frame context");
    {CommitFrameBinding binding(b,35);b.finish(CommitLane::Model,CommitReason::ModelPublish,0,20);
        {CommitBudgetSuspension lifecycle;CommitStep step(CommitLane::Texture,CommitReason::TextureUpload);check(bool(step),"explicit bootstrap/drain bypass");}
        check(active_resource_commit_budget==&b,"suspension restored frame");
        {CommitStep cleanup(CommitLane::Model,CommitReason::Cleanup,0,true);}
        check(b.sample().lanes[1].overrun_reason==CommitReason::ModelPublish,"tiny cleanup hid expensive atomic overrun cause");}
    {CommitStep step(CommitLane::Texture,CommitReason::TextureUpload);check(bool(step),"initialization/drain unblocked");}
    std::cout<<"Resource commit budget tests passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}

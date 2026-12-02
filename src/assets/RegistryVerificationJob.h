#pragma once
#include "AssetLoadJob.h"
#include "artifact/PersistentArtifactRegistry.h"
#include "registry/AssetRegistryDiff.h"
#include <algorithm>

namespace sentwin::assets {
struct RegistryVerificationRequest {
    core::ProjectContext context;
    uint64_t operation_token=0, source_generation=0, artifact_generation=0;
    bool full_repair=false;
    uint32_t audit_limit=0;
    std::string audit_after;
    std::shared_ptr<PersistentArtifactRegistry> snapshot;
    AssetRegistry sources,artifacts;
};
struct RegistryVerificationResult {
    RegistryVerificationRequest request;
    RegistryVerificationReport report;
    std::vector<AssetRegistryChange> source_changes,artifact_changes;
    bool success=false;
    bool prepared=false;
    std::unique_ptr<PersistentArtifactRegistry> publication;
    AssetRegistry sources,artifacts;
};
// Same ticket/std::async/cancel/result-ready protocol as AssetLoadJob. The
// worker has only owned values and never dereferences a live AssetManager.
class RegistryVerificationJob {
    std::future<std::shared_ptr<RegistryVerificationResult>> future_;
    std::shared_ptr<AssetLoadTicket> ticket_=std::make_shared<AssetLoadTicket>();
    static void prepare_result(RegistryVerificationResult& result) {
        result.source_changes=diff_asset_registries(result.request.sources,result.request.snapshot->indexed_sources());
        result.sources=result.request.snapshot->indexed_sources();result.artifacts=result.request.snapshot->indexed_artifacts();
        // ScriptAssembly rows belong to the compilation session and are rooted
        // at Library, not Artifacts. Disk discovery must not remove them or
        // persist them as ordinary Artifact identity rows.
        for(const auto& row:result.request.artifacts.entries())if(row.type==AssetType::ScriptAssembly)result.artifacts.register_asset(row);
        result.artifact_changes=diff_asset_registries(result.request.artifacts,result.artifacts);
        const auto add_content_changes=[](const auto& ids,const AssetRegistry& before,const AssetRegistry& after,auto& changes) {
            for(const auto& id:ids) {
                if(std::any_of(changes.begin(),changes.end(),[&](const auto& c){return c.uuid()==id;}))continue;
                const auto* old=before.find_by_uuid(id);const auto* current=after.find_by_uuid(id);
                if(old && current)changes.push_back({AssetRegistryChangeType::Modified,*old,*current,true});
            }
            std::sort(changes.begin(),changes.end(),[](const auto& a,const auto& b){return a.uuid()<b.uuid();});
        };
        add_content_changes(result.report.source_content_changes,result.request.sources,result.request.snapshot->indexed_sources(),result.source_changes);
        add_content_changes(result.report.artifact_content_changes,result.request.artifacts,result.artifacts,result.artifact_changes);
        result.publication=std::make_unique<PersistentArtifactRegistry>(*result.request.snapshot);result.prepared=true;
    }
public:
    std::shared_ptr<RegistryVerificationControl> control=std::make_shared<RegistryVerificationControl>();
    ~RegistryVerificationJob(){cancel();if(future_.valid())future_.wait();}
    void cancel(){control->cancelled.store(true);ticket_->cancel();}
    std::shared_ptr<AssetLoadTicket> ticket()const{return ticket_;}
    void start(RegistryVerificationRequest request) {
        ticket_->asset_uuid_=request.context.project_uuid;
        ticket_->diagnostics.queue(core::diagnostics::TaskType::RegistryVerify,
            {core::diagnostics::diagnostic_identity(request.context.project_uuid.c_str()), 0, request.operation_token, request.artifact_generation});
        auto ticket=ticket_;auto progress=control;
        future_=std::async(std::launch::async,[request=std::move(request),ticket,progress]()mutable {
            core::diagnostics::TaskExecution diagnostic_execution(ticket->diagnostics);
            auto result=std::make_shared<RegistryVerificationResult>();result->request=std::move(request);
            ticket->state_.store(AssetLoadState::Loading);
            // Load the same persistent authority off-thread; no O(N) main-thread
            // copy of dependencies/fingerprints or synchronous cache file reload.
            result->request.snapshot=std::make_shared<PersistentArtifactRegistry>();
            std::string error;
            diagnostics::Session load_telemetry(true);load_telemetry.phase(diagnostics::Phase::Load);
            result->request.snapshot->load(result->request.context.artifact_registry_path(),&error);
            const auto load_report=load_telemetry.finish();
            result->success=result->request.snapshot->verify_index(result->request.context,result->request.full_repair,false,progress,result->report,&result->request.sources);
            result->report.phases.phases[size_t(diagnostics::Phase::Load)]=load_report.phases[size_t(diagnostics::Phase::Load)];
            result->report.phases.total_ms+=load_report.total_ms;
            if(result->success && result->report.needs_metadata.empty())prepare_result(*result);
            ticket->progress_.store(1.f);
            ticket->state_.store(progress->cancelled.load()?AssetLoadState::Cancelled:result->success?AssetLoadState::ReadyToCommit:AssetLoadState::Failed);
            if (result->success && !progress->cancelled.load()) ticket->diagnostics.awaiting_commit();
            return result;
        });
    }
    void prepare(std::shared_ptr<RegistryVerificationResult> result) {
        auto ticket = ticket_;
        future_=std::async(std::launch::async,[result=std::move(result),ticket]{
            core::diagnostics::TaskExecution diagnostic_execution(ticket->diagnostics);
            prepare_result(*result); ticket->diagnostics.awaiting_commit(); return result;});
    }
    bool ready()const{return future_.valid()&&future_.wait_for(std::chrono::seconds(0))==std::future_status::ready;}
    std::shared_ptr<RegistryVerificationResult> take(){return ready()?future_.get():nullptr;}
};
} // namespace sentwin::assets

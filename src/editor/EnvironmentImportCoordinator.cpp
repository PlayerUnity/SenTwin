#include "EnvironmentImportCoordinator.h"
#include "../assets/AssetManager.h"
#include "../core/Log.h"
namespace sentwin::editor {
void EnvironmentImportCoordinator::pump(AssetManager& manager,uint64_t operation) {
    const auto& project=manager.project_context();
    if((!project_.empty()&&project_!=project.project_uuid)||(operation_&&operation_!=operation)){reset();return;}
    const auto fail=[&](std::string error){
        if (job_ && job_->ticket()) job_->ticket()->diagnostics.finish(core::diagnostics::TaskState::Failed,core::diagnostics::TaskReason::PublicationRejected);
        error_=std::move(error);state_=State::Failed;result_.reset();SENTWIN_WARN("Environment import failed: {}",error_);};
    if(state_==State::Queued) {
        source_=*queued_;
        if(project.runtime_read_only){fail("Environment import requires an editable Project");return;}
        // Source identity is revalidated at admission AND at publish by the job.
        const auto* row=manager.asset_registry().find_by_uuid(queued_->handle.uuid);
        if(!row||row->missing||row->type!=assets::AssetType::Texture||row->relative_path.extension()!=".hdr") {
            fail("A registered Radiance HDR source is required");return;
        }
        source_=*row;queued_.reset();project_=project.project_uuid;operation_=operation;
        assets::EnvironmentImportRequest request{project,*source_,settings_,operation,++generation_};
        job_=std::make_unique<assets::EnvironmentImportJob>();std::string error;
        if(!job_->start(std::move(request),&error)){fail(error);return;}state_=State::Preparing;
    }
    if(state_==State::Preparing && job_->ready()) {
        result_=job_->take();
        if(!result_||!result_->success){fail(result_?result_->error:"Environment import returned no result");return;}
        state_=State::Publishing;
    }
    if(state_==State::Publishing && manager.prepare_environment_commit()) {
        auto registry=manager.persistent_artifact_registry();std::string error;
        if(!job_->publish(*result_,project,operation,generation_,registry,&error)||
            !manager.apply_environment_import_completed(registry,result_->prepared.asset,&error)){fail(error);return;}
        environment_uuid_=result_->prepared.asset.handle.uuid;result_.reset();state_=State::Ready;
        SENTWIN_INFO("Environment import ready: {}",environment_uuid_);
    }
}
}

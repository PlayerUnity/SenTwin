#include "ProjectCreationJob.h"
#include "../core/Log.h"
#include "../core/Utf8Path.h"

#include <chrono>

namespace sentwin::hub {

namespace {
HubProjectCreationState map_stage(core::ProjectCreationStage stage) {
    switch (stage) {
    case core::ProjectCreationStage::CopyTemplate:
        return HubProjectCreationState::CopyingTemplate;
    case core::ProjectCreationStage::ValidateTemporaryProject:
    case core::ProjectCreationStage::ValidatePublishedProject:
        return HubProjectCreationState::Validating;
    case core::ProjectCreationStage::Publish:
        return HubProjectCreationState::Publishing;
    case core::ProjectCreationStage::Completed:
        return HubProjectCreationState::Completed;
    default:
        return HubProjectCreationState::Preparing;
    }
}
}

ProjectCreationJob::~ProjectCreationJob() {
    if (future_.valid()) future_.wait();
}

bool ProjectCreationJob::start(core::ProjectCreationRequest request,
    core::EditorRuntimeContext editor_context) {
    if (future_.valid()) return false;
    ticket_ = std::make_shared<HubProjectCreationTicket>();
    future_ = std::async(std::launch::async, &ProjectCreationJob::run,
        std::move(request), std::move(editor_context), ticket_);
    return true;
}

std::optional<HubProjectCreationResult>
ProjectCreationJob::take_ready_result() {
    if (!future_.valid() ||
        future_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return std::nullopt;
    return future_.get();
}

HubProjectCreationResult ProjectCreationJob::run(
    core::ProjectCreationRequest request,
    core::EditorRuntimeContext editor_context,
    std::shared_ptr<HubProjectCreationTicket> ticket) {
    HubProjectCreationResult result;
    if (Log::core())
        SENTWIN_INFO("Hub.ProjectCreation: worker started project='{}' parent='{}' template='{}'",
            request.project_name, core::path_to_utf8(request.parent_directory),
            request.template_name);
    try {
        auto last_stage = std::make_shared<std::atomic<core::ProjectCreationStage>>(
            core::ProjectCreationStage::ValidateRequest);
        result.creation = core::ProjectCreationService::create(
            request, editor_context,
            [ticket, last_stage](core::ProjectCreationStage stage) {
                ticket->state_.store(map_stage(stage),
                    std::memory_order_release);
                const auto previous = last_stage->exchange(stage);
                if (previous != stage && Log::core())
                    SENTWIN_INFO("Hub.ProjectCreation: stage={}",
                        hub_project_creation_stage_name(stage));
            });
        result.state = result.creation.success
            ? HubProjectCreationState::Completed
            : HubProjectCreationState::Failed;
    } catch (const std::exception& exception) {
        result.creation.success = false;
        result.creation.error = core::ProjectCreationError::ProjectValidationFailed;
        result.creation.message = "Project creation failed unexpectedly";
        result.creation.underlying_error = exception.what();
        result.state = HubProjectCreationState::Failed;
    }
    ticket->state_.store(result.state, std::memory_order_release);
    if (Log::core())
        SENTWIN_INFO("Hub.ProjectCreation: worker finished state={}",
            hub_project_creation_state_name(result.state));
    return result;
}

const char* hub_project_creation_state_name(HubProjectCreationState state) {
    switch (state) {
    case HubProjectCreationState::Preparing: return "Preparing";
    case HubProjectCreationState::CopyingTemplate: return "Copying Template";
    case HubProjectCreationState::Validating: return "Validating";
    case HubProjectCreationState::Publishing: return "Publishing";
    case HubProjectCreationState::Completed: return "Completed";
    case HubProjectCreationState::Failed: return "Failed";
    default: return "Idle";
    }
}

const char* hub_project_creation_stage_name(core::ProjectCreationStage stage) {
    switch (stage) {
    case core::ProjectCreationStage::ValidateRequest: return "Preparing";
    case core::ProjectCreationStage::CreateTemporaryDirectory: return "Preparing";
    case core::ProjectCreationStage::CreateDirectories: return "Preparing";
    case core::ProjectCreationStage::CopyTemplate: return "Copying Template";
    case core::ProjectCreationStage::WriteDescriptor: return "Preparing";
    case core::ProjectCreationStage::ValidateTemporaryProject: return "Validating";
    case core::ProjectCreationStage::Publish: return "Publishing";
    case core::ProjectCreationStage::ValidatePublishedProject: return "Validating Published Project";
    case core::ProjectCreationStage::Completed: return "Completed";
    }
    return "Unknown";
}

} // namespace sentwin::hub

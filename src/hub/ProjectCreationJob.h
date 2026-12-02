#pragma once

#include "../core/ProjectCreationService.h"

#include <atomic>
#include <future>
#include <memory>
#include <optional>

namespace sentwin::hub {

enum class HubProjectCreationState : uint8_t {
    Idle,
    Preparing,
    CopyingTemplate,
    Validating,
    Publishing,
    Completed,
    Failed,
};

struct HubProjectCreationResult {
    core::ProjectCreationResult creation;
    HubProjectCreationState state = HubProjectCreationState::Failed;
};

class HubProjectCreationTicket {
public:
    HubProjectCreationState state() const {
        return state_.load(std::memory_order_acquire);
    }
private:
    friend class ProjectCreationJob;
    std::atomic<HubProjectCreationState> state_{
        HubProjectCreationState::Preparing};
};

class ProjectCreationJob {
public:
    ~ProjectCreationJob();
    bool start(core::ProjectCreationRequest request,
        core::EditorRuntimeContext editor_context);
    std::optional<HubProjectCreationResult> take_ready_result();
    std::shared_ptr<HubProjectCreationTicket> ticket() const { return ticket_; }
    bool active() const { return future_.valid(); }

private:
    static HubProjectCreationResult run(
        core::ProjectCreationRequest request,
        core::EditorRuntimeContext editor_context,
        std::shared_ptr<HubProjectCreationTicket> ticket);
    std::shared_ptr<HubProjectCreationTicket> ticket_;
    std::future<HubProjectCreationResult> future_;
};

const char* hub_project_creation_state_name(HubProjectCreationState state);
const char* hub_project_creation_stage_name(core::ProjectCreationStage stage);

} // namespace sentwin::hub

#pragma once
#include <cstdint>
#include <string>
#include <string_view>
namespace sentwin::runtime {
struct SceneSwitchRequestId {
    std::uint64_t value = 0;
    bool operator==(const SceneSwitchRequestId&) const = default;
};
enum class SceneSwitchPhase { Idle, Queued, Reading, Validating, AwaitingCommit, Failed, Cancelled, Committed, Committing, FailedAfterCommit };
inline std::string_view scene_switch_phase_name(SceneSwitchPhase phase) noexcept {
    switch (phase) {
    case SceneSwitchPhase::Idle: return "Idle";
    case SceneSwitchPhase::Queued: return "Queued";
    case SceneSwitchPhase::Reading: return "Reading";
    case SceneSwitchPhase::Validating: return "Validating";
    case SceneSwitchPhase::AwaitingCommit: return "AwaitingCommit";
    case SceneSwitchPhase::Failed: return "Failed";
    case SceneSwitchPhase::Cancelled: return "Cancelled";
    case SceneSwitchPhase::Committed: return "Committed";
    case SceneSwitchPhase::Committing: return "Committing";
    case SceneSwitchPhase::FailedAfterCommit: return "FailedAfterCommit";
    }
    return "Unknown";
}
enum class SceneSwitchCode { Accepted, Reused, Busy, NoChange, NotRunning, InvalidTarget,
    AdmissionRejected, InvalidScene, MissingResource, Cancelled, Closed, InternalError, CommitPreparationFailed, InitializationFailed, Committed, NotSupported, RequestUnavailable, CancellationRejected };
struct SceneSwitchResult {
    SceneSwitchRequestId request_id;
    SceneSwitchPhase phase = SceneSwitchPhase::Idle;
    SceneSwitchCode code = SceneSwitchCode::Accepted;
    std::string target_scene_uuid;
    std::string message;
    bool required_data_ready = false;
    bool streaming_resources_pending = false;
    std::uint64_t candidate_object_count = 0;
    bool irreversible = false;
    double candidate_build_milliseconds = 0;
    double commit_milliseconds = 0;
    double first_valid_frame_milliseconds = -1; // From commit end to first successful new-scope presentation.
    // Committed means one active Runtime, not full model/texture/LOD residency.
    bool committed() const noexcept { return phase == SceneSwitchPhase::Committed; }
};
enum class SceneSwitchOperation : std::uint32_t { Request, Status, Cancel };
struct SceneSwitchCommand {
    SceneSwitchOperation operation = SceneSwitchOperation::Status;
    SceneSwitchRequestId request_id;
    std::string target_scene_uuid;
};
struct SceneSwitchReply {
    SceneSwitchResult result;
    std::string active_scene_uuid;
};
inline SceneSwitchReply scene_switch_not_supported() {
    SceneSwitchReply reply;
    reply.result.phase = SceneSwitchPhase::Failed;
    reply.result.code = SceneSwitchCode::NotSupported;
    reply.result.message = "Runtime Scene switching is not supported by this host (Editor Play is not connected)";
    return reply;
}
} // namespace sentwin::runtime

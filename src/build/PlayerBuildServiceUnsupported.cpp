#include "PlayerBuildService.h"

// Hub and Editor can run on Linux independently of the Windows-only Player
// distribution pipeline. Report unsupported export without staging any files.
namespace sentwin::build {
struct PlayerBuildService::Control {
    PlayerBuildResult result;
};
PlayerBuildService::~PlayerBuildService() = default;
bool PlayerBuildService::start(PlayerBuildRequest request) {
    if (control_) return false;
    control_ = std::make_shared<Control>();
    auto& result = control_->result;
    result.project_uuid = request.data.dependency_request.project.project_uuid;
    result.build_generation = request.build_generation;
    result.status = PlayerBuildStatus::PreparationFailed;
    result.failure_stage = PlayerBuildStage::PreparingInputs;
    result.message = "Player export is not available on this platform. Editor Play mode remains available.";
    return true;
}
void PlayerBuildService::cancel() {
    if (control_) control_->result.status = PlayerBuildStatus::Cancelled;
}
bool PlayerBuildService::busy() const { return false; }
PlayerBuildProgress PlayerBuildService::progress() const {
    if (!control_) return {};
    return {control_->result.project_uuid, control_->result.build_generation, PlayerBuildStage::Failed};
}
std::optional<PlayerBuildResult> PlayerBuildService::try_take_result(
    const std::string& project, std::uint64_t generation) {
    if (!control_) return {};
    auto result = std::move(control_->result);
    control_.reset();
    if (result.project_uuid != project || result.build_generation != generation)
        result.status = PlayerBuildStatus::AsyncResultExpired;
    return result;
}
} // namespace sentwin::build

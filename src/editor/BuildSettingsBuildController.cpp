#include "BuildSettingsBuildController.h"

namespace sentwin::editor {

const char* player_build_stage_name(build::PlayerBuildStage stage) {
    using Stage = build::PlayerBuildStage;
    switch (stage) {
    case Stage::Idle: return "Idle";
    case Stage::Preflight: return "Preflight";
    case Stage::CollectingDependencies: return "Collect dependencies";
    case Stage::PreparingInputs: return "Prepare inputs";
    case Stage::WritingOutput: return "Write output";
    case Stage::ValidatingOutput: return "Validate output";
    case Stage::AwaitingPublication: return "Ready to publish";
    case Stage::Publishing: return "Publish";
    case Stage::Completed: return "Completed";
    case Stage::Failed: return "Failed";
    case Stage::Cancelled: return "Cancelled";
    case Stage::Expired: return "Expired";
    }
    return "Unknown";
}

bool player_build_can_run(const build::PlayerBuildResult& result,
    bool run_requested, bool cancelled, const std::string& project_uuid,
    std::uint64_t generation) {
    return run_requested && !cancelled && result.success() &&
        !result.output_directory.empty() && result.project_uuid == project_uuid &&
        result.build_generation == generation;
}

bool BuildSettingsBuildController::start(build::PlayerBuildRequest request, bool run_after_build) {
    if (active_) return false;
    const auto uuid = request.data.dependency_request.project.project_uuid;
    if (uuid.empty()) return false;
    request.build_generation = ++generation_;
    request.data.dependency_request.request_generation = generation_;
    if (!service_.start(std::move(request))) return false;
    project_uuid_ = uuid;
    run_after_build_ = run_after_build;
    cancelling_ = false;
    active_ = true;
    last_.reset();
    started_ = std::chrono::steady_clock::now();
    return true;
}

void BuildSettingsBuildController::cancel() {
    if (!active_) return;
    cancelling_ = true;
    service_.cancel();
}

void BuildSettingsBuildController::project_closed() {
    cancel();
    ++generation_;
    project_uuid_.clear();
    run_after_build_ = false;
    last_.reset();
}

std::optional<BuildSettingsBuildCompletion> BuildSettingsBuildController::poll(const std::string& current_project_uuid) {
    if (!active_) return {};
    auto result = service_.try_take_result(current_project_uuid, generation_);
    if (!result) return {};
    BuildSettingsBuildCompletion completion{std::move(*result), false};
    completion.run_requested = player_build_can_run(completion.result, run_after_build_,
        cancelling_, current_project_uuid, generation_);
    active_ = false;
    run_after_build_ = false;
    cancelling_ = false;
    if (completion.result.status == build::PlayerBuildStatus::AsyncResultExpired)
        last_.reset();
    else
        last_ = completion;
    return completion;
}

double BuildSettingsBuildController::elapsed_seconds() const {
    if (!active_) return 0.0;
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - started_).count();
}

std::optional<EditorTaskViewModel> BuildSettingsBuildController::task() const {
    if (!active_ && !last_) return {};
    const auto progress = active_ ? service_.progress() : build::PlayerBuildProgress{};
    EditorTaskViewModel task;
    const auto& project = active_ ? project_uuid_ : last_->result.project_uuid;
    const auto generation = active_ ? progress.build_generation : last_->result.build_generation;
    task.task_id = "player-build:" + project + ":" + std::to_string(generation);
    task.task_type = EditorTaskType::PlayerBuild;
    task.display_name = std::string("Player Build — ") + player_build_stage_name(active_ ? progress.stage :
        last_->result.success() ? build::PlayerBuildStage::Completed :
        last_->result.status == build::PlayerBuildStatus::Cancelled ? build::PlayerBuildStage::Cancelled : build::PlayerBuildStage::Failed);
    task.state = active_ ? (cancelling_ ? EditorTaskState::CancelRequested : EditorTaskState::Running) :
        last_->result.success() ? EditorTaskState::Completed :
        last_->result.status == build::PlayerBuildStatus::Cancelled ? EditorTaskState::Cancelled : EditorTaskState::Failed;
    task.progress = active_ ? progress.fraction : last_->result.success() ? 1.0f : 0.0f;
    task.elapsed_seconds = elapsed_seconds();
    task.can_cancel = active_ && !cancelling_;
    if (!active_ && task.state == EditorTaskState::Failed) task.error = last_->result.message;
    return task;
}

} // namespace sentwin::editor

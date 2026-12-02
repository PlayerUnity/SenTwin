#include "ModelDeleteJob.h"

#include <chrono>

namespace {

using Clock = std::chrono::steady_clock;

double milliseconds(Clock::time_point begin, Clock::time_point end) {
    return std::chrono::duration<double, std::milli>(end - begin).count();
}

} // namespace

const char* model_delete_job_state_name(ModelDeleteJobState state) {
    switch (state) {
    case ModelDeleteJobState::Idle: return "Idle";
    case ModelDeleteJobState::Queued: return "Queued";
    case ModelDeleteJobState::Deleting: return "Deleting";
    case ModelDeleteJobState::Completed: return "Completed";
    case ModelDeleteJobState::Failed: return "Failed";
    }
    return "Unknown";
}

ModelDeleteJob::ModelDeleteJob()
    : control_(std::make_shared<Control>()) {}

ModelDeleteJob::~ModelDeleteJob() {
    if (future_.valid()) future_.wait();
}

bool ModelDeleteJob::start(
    ModelDeleteJobRequest request,
    std::string* error,
    sentwin::core::diagnostics::TaskOwner diagnostic_owner) {
    if (busy() || future_.valid()) {
        if (error) *error = "A Model delete job is already active";
        return false;
    }
    if (request.source_path.empty()) {
        if (error) *error = "Model delete path is empty";
        return false;
    }
    control_->state.store(ModelDeleteJobState::Queued);
    control_->diagnostics.queue(sentwin::core::diagnostics::TaskType::ModelDelete, diagnostic_owner);
    try {
        future_ = std::async(
            std::launch::async,
            &ModelDeleteJob::run,
            control_,
            std::move(request));
    } catch (const std::exception& exception) {
        control_->state.store(ModelDeleteJobState::Failed);
        control_->diagnostics.finish(sentwin::core::diagnostics::TaskState::Failed,sentwin::core::diagnostics::TaskReason::DataOrIoError);
        if (error) *error = exception.what();
        return false;
    }
    return true;
}

ModelDeleteJobState ModelDeleteJob::state() const {
    return control_->state.load();
}

bool ModelDeleteJob::busy() const {
    const ModelDeleteJobState current = state();
    return current == ModelDeleteJobState::Queued ||
        current == ModelDeleteJobState::Deleting;
}

bool ModelDeleteJob::result_ready() const {
    if (!future_.valid()) return false;
    return future_.wait_for(std::chrono::seconds(0)) ==
        std::future_status::ready;
}

std::optional<ModelDeleteJobResult> ModelDeleteJob::take_result() {
    if (!result_ready()) return std::nullopt;
    sentwin::core::diagnostics::TaskCommit diagnostic_commit(control_->diagnostics);
    ModelDeleteJobResult result = future_.get();
    control_->diagnostics.finish(result.success ? sentwin::core::diagnostics::TaskState::Completed : sentwin::core::diagnostics::TaskState::Failed,
        result.success ? sentwin::core::diagnostics::TaskReason::None : sentwin::core::diagnostics::TaskReason::DataOrIoError);
    control_->state.store(ModelDeleteJobState::Idle);
    return result;
}

ModelDeleteJobResult ModelDeleteJob::run(
    std::shared_ptr<Control> control,
    ModelDeleteJobRequest request) {
    ModelDeleteJobResult result;
    sentwin::core::diagnostics::TaskAttempt diagnostic_attempt(control->diagnostics, [&]() noexcept {
        return control->state.load() == ModelDeleteJobState::Completed ? sentwin::core::diagnostics::TaskState::AwaitingCommit : sentwin::core::diagnostics::TaskState::Failed;
    });
    result.source_path = request.source_path;
    try {
        control->state.store(ModelDeleteJobState::Deleting);
        const auto begin = Clock::now();
        sentwin::assets::ModelAssetDeletionService deletion_service;
        if (request.artifact_root.empty() || request.registry_path.empty()) {
            result.error = "Model delete Project paths are incomplete";
            control->state.store(ModelDeleteJobState::Failed);
            return result;
        }
        result.success = deletion_service.remove(
            request.source_path,
            result.deletion,
            &result.error,
            request.artifact_root,
            request.registry_path);
        result.milliseconds = milliseconds(begin, Clock::now());
        control->state.store(
            result.success ? ModelDeleteJobState::Completed
                           : ModelDeleteJobState::Failed);
        return result;
    } catch (const std::exception& exception) {
        result.error = exception.what();
        control->state.store(ModelDeleteJobState::Failed);
        return result;
    } catch (...) {
        result.error = "Unknown exception in background Model delete";
        control->state.store(ModelDeleteJobState::Failed);
        return result;
    }
}

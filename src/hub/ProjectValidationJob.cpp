#include "ProjectValidationJob.h"
#include "../core/Log.h"
#include "../core/Utf8Path.h"

#include <chrono>

namespace sentwin::hub {

ProjectValidationJob::ProjectValidationJob(Validator validator)
    : validator_(std::move(validator)) {
    if (!validator_) {
        validator_ = [](const std::filesystem::path& project_file) {
            return core::ProjectLoader::validate_read_only(project_file);
        };
    }
}

ProjectValidationJob::~ProjectValidationJob() {
    cancel_all();
    for (auto& task : tasks_)
        if (task.future.valid()) task.future.wait();
}

std::shared_ptr<ProjectValidationTicket> ProjectValidationJob::start(
    ProjectValidationRequest request) {
    auto ticket = std::make_shared<ProjectValidationTicket>();
    ticket->generation_ = request.generation;
    Task task;
    task.ticket = ticket;
    task.future = std::async(std::launch::async,
        &ProjectValidationJob::run, validator_, ticket, std::move(request));
    tasks_.push_back(std::move(task));
    return ticket;
}

std::vector<ProjectValidationResult>
ProjectValidationJob::take_ready_results() {
    std::vector<ProjectValidationResult> results;
    for (auto iterator = tasks_.begin(); iterator != tasks_.end();) {
        if (iterator->future.wait_for(std::chrono::seconds(0)) !=
            std::future_status::ready) {
            ++iterator;
            continue;
        }
        results.push_back(iterator->future.get());
        iterator = tasks_.erase(iterator);
    }
    return results;
}

void ProjectValidationJob::cancel_all() {
    for (auto& task : tasks_) task.ticket->cancel();
}

ProjectValidationResult ProjectValidationJob::run(
    Validator validator,
    std::shared_ptr<ProjectValidationTicket> ticket,
    ProjectValidationRequest request) {
    ProjectValidationResult result;
    result.request = std::move(request);
    if (ticket->cancel_requested_.load(std::memory_order_acquire)) {
        result.state = ProjectValidationJobState::Cancelled;
        ticket->state_.store(result.state, std::memory_order_release);
        return result;
    }
    ticket->state_.store(
        ProjectValidationJobState::Validating, std::memory_order_release);
    if (Log::core())
        SENTWIN_INFO("Hub.ProjectValidation: worker started uuid='{}' path='{}' generation={}",
            result.request.project_uuid,
            core::path_to_utf8(result.request.project_file),
            result.request.generation);
    result.load_result = validator(result.request.project_file);
    if (ticket->cancel_requested_.load(std::memory_order_acquire))
        result.state = ProjectValidationJobState::Cancelled;
    else
        result.state = result.load_result.success
            ? ProjectValidationJobState::Completed
            : ProjectValidationJobState::Failed;
    ticket->state_.store(result.state, std::memory_order_release);
    if (Log::core())
        SENTWIN_INFO("Hub.ProjectValidation: worker finished uuid='{}' state={} error={}",
            result.request.project_uuid,
            static_cast<unsigned>(result.state),
            core::project_load_error_name(result.load_result.error));
    return result;
}

bool project_validation_result_is_current(
    const ProjectValidationResult& result,
    uint64_t current_generation,
    std::string_view selected_project_uuid) {
    return result.request.generation == current_generation &&
        result.request.project_uuid == selected_project_uuid;
}

} // namespace sentwin::hub

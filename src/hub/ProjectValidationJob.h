#pragma once

#include "../core/ProjectLoader.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

namespace sentwin::hub {

enum class ProjectValidationJobState : uint8_t {
    Queued,
    Validating,
    Completed,
    Failed,
    Cancelled,
};

struct ProjectValidationRequest {
    std::string project_uuid;
    std::filesystem::path project_file;
    uint64_t generation = 0;
};

struct ProjectValidationResult {
    ProjectValidationRequest request;
    core::ProjectLoadResult load_result;
    ProjectValidationJobState state = ProjectValidationJobState::Queued;
};

class ProjectValidationTicket {
public:
    ProjectValidationJobState state() const {
        return state_.load(std::memory_order_acquire);
    }
    uint64_t generation() const { return generation_; }
    void cancel() { cancel_requested_.store(true, std::memory_order_release); }

private:
    friend class ProjectValidationJob;
    uint64_t generation_ = 0;
    std::atomic<ProjectValidationJobState> state_{
        ProjectValidationJobState::Queued};
    std::atomic_bool cancel_requested_{false};
};

class ProjectValidationJob {
public:
    using Validator = std::function<core::ProjectLoadResult(
        const std::filesystem::path&)>;

    explicit ProjectValidationJob(Validator validator = {});
    ~ProjectValidationJob();
    ProjectValidationJob(const ProjectValidationJob&) = delete;
    ProjectValidationJob& operator=(const ProjectValidationJob&) = delete;

    std::shared_ptr<ProjectValidationTicket> start(
        ProjectValidationRequest request);
    std::vector<ProjectValidationResult> take_ready_results();
    void cancel_all();
    size_t active_count() const { return tasks_.size(); }

private:
    struct Task {
        std::shared_ptr<ProjectValidationTicket> ticket;
        std::future<ProjectValidationResult> future;
    };

    static ProjectValidationResult run(
        Validator validator,
        std::shared_ptr<ProjectValidationTicket> ticket,
        ProjectValidationRequest request);

    Validator validator_;
    std::vector<Task> tasks_;
};

bool project_validation_result_is_current(
    const ProjectValidationResult& result,
    uint64_t current_generation,
    std::string_view selected_project_uuid);

} // namespace sentwin::hub

#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace sentwin::hub {

enum class HubTaskType : uint8_t {
    ProjectValidation,
    ProjectCreation,
    TemplateScan,
    EditorLaunch,
    EditorUninstall,
    EditorInstall,
};

enum class HubTaskState : uint8_t {
    Queued,
    Running,
    Completed,
    Failed,
    Cancelled,
};

struct HubTaskViewModel {
    uint64_t task_id = 0;
    HubTaskType type = HubTaskType::ProjectValidation;
    std::string display_name;
    HubTaskState state = HubTaskState::Queued;
    float progress = 0.0f;
    double elapsed_seconds = 0.0;
    std::string error;
    bool can_cancel = false;
};

struct HubTaskExecutionResult {
    bool success = true;
    std::string error;
};

class HubTaskContext {
public:
    bool cancellation_requested() const;
    void report_progress(float progress);
    void report_status(std::string display_name, float progress);

private:
    friend class HubTaskQueue;
    struct SharedState;
    explicit HubTaskContext(std::shared_ptr<SharedState> state);
    std::shared_ptr<SharedState> state_;
};

class HubTaskQueue {
public:
    using Work = std::function<HubTaskExecutionResult(HubTaskContext&)>;

    explicit HubTaskQueue(size_t completed_retention = 64);
    ~HubTaskQueue();
    HubTaskQueue(const HubTaskQueue&) = delete;
    HubTaskQueue& operator=(const HubTaskQueue&) = delete;

    uint64_t submit(HubTaskType type, std::string display_name,
        bool can_cancel, Work work);
    uint64_t begin_external(HubTaskType type, std::string display_name,
        bool can_cancel = false, std::function<void()> cancel = {});
    bool update_external(uint64_t task_id, HubTaskState state,
        float progress, std::string error = {});
    bool cancel(uint64_t task_id);
    void poll(size_t result_budget = 8);
    void cancel_all();
    void shutdown();
    size_t active_count() const;
    std::vector<HubTaskViewModel> snapshot() const;

private:
    struct Task;
    void trim_completed_locked();

    size_t completed_retention_ = 64;
    std::atomic<uint64_t> next_task_id_{1};
    mutable std::mutex mutex_;
    std::vector<std::shared_ptr<Task>> tasks_;
    bool accepting_ = true;
};

const char* hub_task_type_name(HubTaskType type);
const char* hub_task_state_name(HubTaskState state);

} // namespace sentwin::hub

#include "HubTaskQueue.h"

#include <algorithm>
#include <thread>

namespace sentwin::hub {

struct HubTaskContext::SharedState {
    std::atomic_bool cancel_requested{false};
    std::atomic<float> progress{0.0f};
    std::mutex status_mutex;
    std::string display_name;
};

struct HubTaskQueue::Task {
    HubTaskViewModel view;
    std::shared_ptr<HubTaskContext::SharedState> shared;
    std::future<HubTaskExecutionResult> future;
    std::chrono::steady_clock::time_point started;
    bool external = false;
    std::function<void()> external_cancel;
};

HubTaskContext::HubTaskContext(std::shared_ptr<SharedState> state)
    : state_(std::move(state)) {}

bool HubTaskContext::cancellation_requested() const {
    return state_->cancel_requested.load(std::memory_order_acquire);
}

uint64_t HubTaskQueue::begin_external(HubTaskType type,
    std::string display_name, bool can_cancel, std::function<void()> cancel) {
    auto task = std::make_shared<Task>();
    task->view.task_id = next_task_id_.fetch_add(1);
    task->view.type = type;
    task->view.display_name = std::move(display_name);
    task->view.state = HubTaskState::Running;
    task->view.can_cancel = can_cancel;
    task->shared = std::make_shared<HubTaskContext::SharedState>();
    task->started = std::chrono::steady_clock::now();
    task->external = true;
    task->external_cancel = std::move(cancel);
    std::lock_guard lock(mutex_);
    if (!accepting_) return 0;
    tasks_.push_back(std::move(task));
    return tasks_.back()->view.task_id;
}

bool HubTaskQueue::update_external(uint64_t task_id, HubTaskState state,
    float progress, std::string error) {
    std::lock_guard lock(mutex_);
    const auto found = std::find_if(tasks_.begin(), tasks_.end(),
        [&](const auto& task) { return task->view.task_id == task_id; });
    if (found == tasks_.end() || !(*found)->external) return false;
    (*found)->view.state = state;
    (*found)->view.progress = std::clamp(progress, 0.0f, 1.0f);
    (*found)->view.error = std::move(error);
    (*found)->view.elapsed_seconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - (*found)->started).count();
    if (state == HubTaskState::Completed || state == HubTaskState::Failed ||
        state == HubTaskState::Cancelled)
        (*found)->view.can_cancel = false;
    trim_completed_locked();
    return true;
}

void HubTaskContext::report_progress(float progress) {
    state_->progress.store(std::clamp(progress, 0.0f, 1.0f),
        std::memory_order_release);
}

void HubTaskContext::report_status(std::string display_name, float progress) {
    report_progress(progress);
    std::lock_guard lock(state_->status_mutex);
    state_->display_name = std::move(display_name);
}

HubTaskQueue::HubTaskQueue(size_t completed_retention)
    : completed_retention_(completed_retention) {}

HubTaskQueue::~HubTaskQueue() { shutdown(); }

uint64_t HubTaskQueue::submit(HubTaskType type, std::string display_name,
    bool can_cancel, Work work) {
    auto task = std::make_shared<Task>();
    task->view.task_id = next_task_id_.fetch_add(1);
    task->view.type = type;
    task->view.display_name = std::move(display_name);
    task->view.can_cancel = can_cancel;
    task->shared = std::make_shared<HubTaskContext::SharedState>();
    task->shared->display_name = task->view.display_name;
    task->started = std::chrono::steady_clock::now();
    {
        std::lock_guard lock(mutex_);
        if (!accepting_) return 0;
        tasks_.push_back(task);
    }
    task->future = std::async(std::launch::async,
        [task, work = std::move(work)]() mutable {
            HubTaskContext context(task->shared);
            if (context.cancellation_requested())
                return HubTaskExecutionResult{false, "Cancelled"};
            return work(context);
        });
    return task->view.task_id;
}

bool HubTaskQueue::cancel(uint64_t task_id) {
    std::lock_guard lock(mutex_);
    const auto found = std::find_if(tasks_.begin(), tasks_.end(),
        [&](const auto& task) { return task->view.task_id == task_id; });
    if (found == tasks_.end() || !(*found)->view.can_cancel ||
        (*found)->view.state == HubTaskState::Completed ||
        (*found)->view.state == HubTaskState::Failed ||
        (*found)->view.state == HubTaskState::Cancelled)
        return false;
    (*found)->shared->cancel_requested.store(true, std::memory_order_release);
    if ((*found)->external_cancel) (*found)->external_cancel();
    return true;
}

void HubTaskQueue::poll(size_t result_budget) {
    std::lock_guard lock(mutex_);
    size_t consumed = 0;
    const auto now = std::chrono::steady_clock::now();
    for (auto& task : tasks_) {
        if (task->view.state == HubTaskState::Queued)
            task->view.state = HubTaskState::Running;
        if (task->view.state != HubTaskState::Running) continue;
        task->view.progress = task->shared->progress.load(
            std::memory_order_acquire);
        {
            std::lock_guard status_lock(task->shared->status_mutex);
            task->view.display_name = task->shared->display_name;
        }
        task->view.elapsed_seconds =
            std::chrono::duration<double>(now - task->started).count();
        if (task->external || consumed >= result_budget || !task->future.valid() ||
            task->future.wait_for(std::chrono::seconds(0)) !=
                std::future_status::ready)
            continue;
        const auto result = task->future.get();
        ++consumed;
        if (task->shared->cancel_requested.load(std::memory_order_acquire)) {
            task->view.state = HubTaskState::Cancelled;
        } else if (result.success) {
            task->view.state = HubTaskState::Completed;
            task->view.progress = 1.0f;
        } else {
            task->view.state = HubTaskState::Failed;
            task->view.error = result.error;
        }
        task->view.can_cancel = false;
    }
    trim_completed_locked();
}

void HubTaskQueue::cancel_all() {
    std::lock_guard lock(mutex_);
    for (auto& task : tasks_)
        if (task->view.can_cancel) {
            task->shared->cancel_requested.store(true, std::memory_order_release);
            if (task->external_cancel) task->external_cancel();
        }
}

void HubTaskQueue::shutdown() {
    std::vector<std::shared_ptr<Task>> tasks;
    {
        std::lock_guard lock(mutex_);
        if (!accepting_ && tasks_.empty()) return;
        accepting_ = false;
        for (auto& task : tasks_)
            if (task->view.can_cancel) {
                task->shared->cancel_requested.store(true,
                    std::memory_order_release);
                if (task->external_cancel) task->external_cancel();
                if (task->external) {
                    task->view.state = HubTaskState::Cancelled;
                    task->view.can_cancel = false;
                }
            }
        tasks = tasks_;
    }
    for (auto& task : tasks)
        if (task->future.valid()) task->future.wait();
    poll(tasks.size());
}

size_t HubTaskQueue::active_count() const {
    std::lock_guard lock(mutex_);
    return std::count_if(tasks_.begin(), tasks_.end(), [](const auto& task) {
        return task->view.state == HubTaskState::Queued ||
            task->view.state == HubTaskState::Running;
    });
}

std::vector<HubTaskViewModel> HubTaskQueue::snapshot() const {
    std::lock_guard lock(mutex_);
    std::vector<HubTaskViewModel> result;
    result.reserve(tasks_.size());
    for (const auto& task : tasks_) result.push_back(task->view);
    return result;
}

void HubTaskQueue::trim_completed_locked() {
    size_t completed = std::count_if(tasks_.begin(), tasks_.end(),
        [](const auto& task) {
            return task->view.state != HubTaskState::Queued &&
                task->view.state != HubTaskState::Running;
        });
    for (auto it = tasks_.begin();
         completed > completed_retention_ && it != tasks_.end();) {
        if ((*it)->view.state != HubTaskState::Queued &&
            (*it)->view.state != HubTaskState::Running) {
            it = tasks_.erase(it);
            --completed;
        } else ++it;
    }
}

const char* hub_task_type_name(HubTaskType type) {
    switch (type) {
    case HubTaskType::ProjectValidation: return "ProjectValidation";
    case HubTaskType::ProjectCreation: return "ProjectCreation";
    case HubTaskType::TemplateScan: return "TemplateScan";
    case HubTaskType::EditorLaunch: return "EditorLaunch";
    case HubTaskType::EditorUninstall: return "EditorUninstall";
    case HubTaskType::EditorInstall: return "EditorInstall";
    }
    return "Unknown";
}

const char* hub_task_state_name(HubTaskState state) {
    switch (state) {
    case HubTaskState::Queued: return "Queued";
    case HubTaskState::Running: return "Running";
    case HubTaskState::Completed: return "Completed";
    case HubTaskState::Failed: return "Failed";
    case HubTaskState::Cancelled: return "Cancelled";
    }
    return "Unknown";
}

} // namespace sentwin::hub

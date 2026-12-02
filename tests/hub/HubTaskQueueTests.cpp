#include "../../src/hub/HubTaskQueue.h"

#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

void wait_until_idle(sentwin::hub::HubTaskQueue& queue) {
    for (size_t i = 0; i < 500 && queue.active_count() != 0; ++i) {
        queue.poll(2);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    queue.poll(16);
}
}

int main() {
    using namespace sentwin::hub;
    HubTaskQueue queue(2);
    const auto completed_id = queue.submit(HubTaskType::TemplateScan,
        "Scan templates", true, [](HubTaskContext& context) {
            context.report_progress(0.5f);
            return HubTaskExecutionResult{};
        });
    const auto failed_id = queue.submit(HubTaskType::EditorLaunch,
        "Launch Editor", false, [](HubTaskContext&) {
            return HubTaskExecutionResult{false, "simulated failure"};
        });
    require(completed_id != 0 && failed_id != 0,
        "Task submission failed");
    wait_until_idle(queue);
    auto tasks = queue.snapshot();
    require(tasks.size() == 2, "Completed task retention is incorrect");
    require(tasks[0].state == HubTaskState::Completed &&
            tasks[0].progress == 1.0f,
        "Successful task state is incorrect");
    require(tasks[1].state == HubTaskState::Failed &&
            tasks[1].error == "simulated failure",
        "Failed task error was not retained");

    const auto cancelled_id = queue.submit(HubTaskType::ProjectValidation,
        "Validate Project", true, [](HubTaskContext& context) {
            while (!context.cancellation_requested())
                std::this_thread::yield();
            return HubTaskExecutionResult{false, "Cancelled"};
        });
    require(queue.cancel(cancelled_id), "Cancellable task was not cancelled");
    wait_until_idle(queue);
    tasks = queue.snapshot();
    require(tasks.size() == 2,
        "Old completed tasks were not trimmed to the retention limit");
    require(tasks.back().state == HubTaskState::Cancelled,
        "Cancelled task state is incorrect");

    const auto external_id = queue.begin_external(
        HubTaskType::ProjectCreation, "External creation");
    require(queue.update_external(external_id, HubTaskState::Running, 0.5f),
        "External task progress was not accepted");
    require(queue.update_external(external_id, HubTaskState::Completed, 1.0f),
        "External task completion was not accepted");

    HubTaskQueue shutdown_queue;
    shutdown_queue.submit(HubTaskType::ProjectCreation, "Create Project", true,
        [](HubTaskContext& context) {
            while (!context.cancellation_requested())
                std::this_thread::yield();
            return HubTaskExecutionResult{};
        });
    shutdown_queue.shutdown();
    require(shutdown_queue.active_count() == 0,
        "Shutdown left an active task");
    require(shutdown_queue.submit(HubTaskType::TemplateScan, "Late task",
            true, [](HubTaskContext&) { return HubTaskExecutionResult{}; }) == 0,
        "Shutdown queue accepted a new task");

    std::cout << "HubTaskQueue tests passed\n";
    return 0;
}

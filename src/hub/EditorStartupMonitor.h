#pragma once
#include "../core/EditorStartupProgress.h"
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

namespace sentwin::hub {
enum class StartupOutcome { Waiting, Ready, Failed, Exited, TimedOut };
inline StartupOutcome startup_outcome(const std::optional<core::startup::Status>& status,
    const std::string& token, const std::string& project, uint64_t pid, bool running, double seconds) {
    if (status && core::startup::matches(*status, token, project, pid)) {
        if (status->state == "failed") return StartupOutcome::Failed;
        if (status->state == "ready" && running) return StartupOutcome::Ready;
    }
    if (!running) return StartupOutcome::Exited;
    if (seconds >= 180.0) return StartupOutcome::TimedOut;
    return StartupOutcome::Waiting;
}

// One reader per active launch. Both the Hub and the independent splash
// consume the same matched snapshot, never a result from a different launch.
class EditorStartupWatch {
public:
    struct Snapshot {
        std::optional<core::startup::Status> status;
        std::chrono::steady_clock::time_point observed{};
        bool finished = false;
    };

    EditorStartupWatch(std::filesystem::path path, std::string token,
        std::string project, uint64_t pid)
        : worker_([this, path = std::move(path), token = std::move(token),
              project = std::move(project), pid](std::stop_token stop) {
            std::unique_lock lock(mutex_);
            while (!stop.stop_requested()) {
                const bool final = final_read_;
                lock.unlock();
                core::startup::Status status;
                const bool matched = core::startup::read(path, status) &&
                    core::startup::matches(status, token, project, pid);
                lock.lock();
                if (stop.stop_requested()) break;
                if (matched) {
                    snapshot_.status = std::move(status);
                    snapshot_.observed = std::chrono::steady_clock::now();
                }
                if (final || (matched && snapshot_.status->state != "initializing")) break;
                wake_.wait_for(lock, stop, std::chrono::milliseconds(200),
                    [this] { return final_read_; });
            }
            snapshot_.finished = true;
        }) {}

    Snapshot snapshot() const {
        std::lock_guard lock(mutex_);
        return snapshot_;
    }

    // An exit that races a read still gets one read started AFTER exit.
    void request_final_read() {
        {
            std::lock_guard lock(mutex_);
            final_read_ = true;
        }
        wake_.notify_one();
    }

    void stop() noexcept { worker_.request_stop(); }

private:
    mutable std::mutex mutex_;
    std::condition_variable_any wake_;
    Snapshot snapshot_;
    bool final_read_ = false;
    std::jthread worker_; // joins before destroying the snapshot and wake event
};
}

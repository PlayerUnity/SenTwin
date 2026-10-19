#pragma once
#include "../core/EditorStartupProgress.h"
#include <optional>

namespace nexus::hub {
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
}

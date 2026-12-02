#pragma once

#include "../core/ProjectLoader.h"

#include <future>
#include <optional>

namespace sentwin::hub {

enum class OpenExistingProjectState : uint8_t {
    Idle,
    Loading,
    Completed,
    Failed,
};

struct OpenExistingProjectResult {
    core::ProjectLoadResult load_result;
    OpenExistingProjectState state = OpenExistingProjectState::Failed;
};

class OpenExistingProjectJob {
public:
    ~OpenExistingProjectJob();
    bool start(const std::filesystem::path& project_file);
    std::optional<OpenExistingProjectResult> take_ready_result();
    bool active() const { return future_.valid(); }

private:
    static OpenExistingProjectResult run(std::filesystem::path project_file);
    std::future<OpenExistingProjectResult> future_;
};

} // namespace sentwin::hub

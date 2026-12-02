#pragma once

#include "../build/PlayerBuildService.h"
#include "EditorTaskViewModel.h"
#include <chrono>
#include <optional>

namespace sentwin::editor {

struct BuildSettingsBuildCompletion {
    build::PlayerBuildResult result;
    bool run_requested = false;
};

// Editor-owned orchestration only. The build service owns value snapshots and
// performs all project reads, copies, hashes and validation on its worker.
class BuildSettingsBuildController {
public:
    bool start(build::PlayerBuildRequest request, bool run_after_build);
    void cancel();
    void project_closed();
    std::optional<BuildSettingsBuildCompletion> poll(const std::string& current_project_uuid);
    [[nodiscard]] bool active() const { return active_; }
    [[nodiscard]] build::PlayerBuildProgress progress() const { return service_.progress(); }
    [[nodiscard]] double elapsed_seconds() const;
    [[nodiscard]] std::optional<EditorTaskViewModel> task() const;
    [[nodiscard]] const std::optional<BuildSettingsBuildCompletion>& last_completion() const { return last_; }
    [[nodiscard]] std::uint64_t next_generation() const { return generation_ + 1; }
private:
    build::PlayerBuildService service_;
    std::string project_uuid_;
    std::uint64_t generation_ = 0;
    std::chrono::steady_clock::time_point started_{};
    bool active_ = false;
    bool run_after_build_ = false;
    bool cancelling_ = false;
    std::optional<BuildSettingsBuildCompletion> last_;
};

const char* player_build_stage_name(build::PlayerBuildStage stage);
bool player_build_can_run(const build::PlayerBuildResult& result,
    bool run_requested, bool cancelled, const std::string& project_uuid,
    std::uint64_t generation);

} // namespace sentwin::editor

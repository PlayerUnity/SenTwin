#pragma once
#include "PlayerBuildPreflight.h"
#include "PlayerDataBuilder.h"
#include <memory>
#include <optional>

namespace sentwin::build {
enum class PlayerBuildStage {
    Idle, Preflight, CollectingDependencies, PreparingInputs, WritingOutput,
    ValidatingOutput, AwaitingPublication, Publishing, Completed, Failed, Cancelled, Expired
};
enum class PlayerBuildStatus {
    Success, InvalidRequest, PreflightFailed, DependencyFailed, PreparationFailed,
    TargetExists, IoError, ValidationFailed, Cancelled, AsyncResultExpired, InternalError
};
struct PlayerBuildFileInput {
    std::filesystem::path source; // Explicit installed Player exe/native dependency.
    std::filesystem::path package_relative_path; // Outside Data, no overriding Manifest.
};
struct PlayerBuildDirectoryInput {
    std::filesystem::path source_directory;
    std::filesystem::path data_relative_directory;
};
struct PlayerBuildRequest {
    PlayerDataBuildRequest data;
    std::vector<PlayerBuildFileInput> player_files;
    std::vector<PlayerBuildDirectoryInput> runtime_directories;
    std::vector<std::filesystem::path> player_file_roots;
    std::uint64_t build_generation = 0;
};
struct PlayerBuildProgress {
    std::string project_uuid;
    std::uint64_t build_generation = 0;
    PlayerBuildStage stage = PlayerBuildStage::Idle;
    float fraction = 0;
    std::uint64_t copied_bytes = 0;
};
struct PlayerBuildResult {
    PlayerBuildStatus status = PlayerBuildStatus::Success;
    std::string project_uuid;
    std::uint64_t build_generation = 0;
    std::string message;
    std::filesystem::path error_path;
    std::filesystem::path output_directory;
    PlayerBuildStage failure_stage = PlayerBuildStage::Idle;
    PlayerBuildPreflightReport preflight;
    player::PlayerPackageResult package_result;
    player::PlayerManifest manifest;
    bool success() const noexcept { return status == PlayerBuildStatus::Success; }
};
class PlayerBuildService {
    struct Control;
public:
    PlayerBuildService() = default;
    ~PlayerBuildService();
    PlayerBuildService(const PlayerBuildService&) = delete;
    PlayerBuildService& operator=(const PlayerBuildService&) = delete;
    bool start(PlayerBuildRequest request);
    void cancel();
    bool busy() const;
    PlayerBuildProgress progress() const;
    // Owning thread validates current identity here BEFORE atomic publication.
    // Only a short rename runs here; all reads, hashes and validation run on worker.
    std::optional<PlayerBuildResult> try_take_result(const std::string& current_project_uuid,
        std::uint64_t current_build_generation);
private:
    std::shared_ptr<Control> control_;
};
} // namespace sentwin::build

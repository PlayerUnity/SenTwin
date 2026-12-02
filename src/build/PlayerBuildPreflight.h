#pragma once

#include "../core/BuildSettings.h"
#include "../core/ProjectContext.h"
#include "../assets/registry/AssetRegistry.h"
#include "../assets/artifact/PersistentArtifactRegistry.h"
#include "../editor/ScriptCompilationQuery.h"

#include <memory>
#include <optional>
#include <stop_token>

namespace sentwin::build {
enum class PreflightSeverity { Error, Warning };
enum class PreflightCode {
    InvalidProject, InvalidBuildSettings, StartupSceneMissing, SceneMissing,
    InvalidScene, MissingAsset, InvalidAsset, DependencyMetadataMissing,
    ScriptCompileFailed, ScriptCompilePending, ScriptAssemblyInvalid,
    UnsafeOutputDirectory, VersionMismatch, VersionWarning, Cancelled,
    AsyncResultExpired, InternalError
};
struct PreflightDiagnostic {
    PreflightSeverity severity = PreflightSeverity::Error;
    PreflightCode code = PreflightCode::InternalError;
    std::string message;
    std::filesystem::path path;
    std::string scene_uuid;
    std::string asset_uuid;
    std::string game_object_id;
};
struct PreflightScene {
    std::string asset_uuid;
    std::filesystem::path relative_path; // ProjectRoot relative, refreshed by UUID.
    std::filesystem::path file;          // Resolved input only; not persistent identity.
    std::uint32_t format_version = 0;
    bool startup = false;
};
struct PlayerBuildPreflightRequest {
    core::ProjectContext project;
    core::BuildSettings settings;
    // Captured on the owning thread. Workers never borrow live registries.
    assets::AssetRegistry asset_registry;
    assets::AssetRegistry artifact_registry;
    std::vector<assets::PersistentArtifactEntry> artifact_dependencies;
    editor::ScriptCompilationSnapshot scripts;
    bool script_compile_pending = false;
    std::filesystem::path output_directory;
    std::filesystem::path editor_installation_root;
    std::filesystem::path hub_installation_root;
    std::string player_build_version; // Required; current build::EngineVersion for this phase.
    std::string input_action_asset_uuid; // Optional selected project Input Action asset.
    std::uint64_t request_generation = 0;
};
struct PlayerBuildPreflightReport {
    std::string project_uuid;
    std::uint64_t request_generation = 0;
    std::vector<PreflightDiagnostic> errors;
    std::vector<PreflightDiagnostic> warnings;
    std::vector<PreflightScene> scenes; // Valid enabled documents, original list order.
    bool cancelled = false;
    bool can_build() const { return !cancelled && errors.empty() && !scenes.empty(); }
};

// One value-owned background request per job. No UI, Scene, AssetManager or GPU
// pointers. Destruction cancels publication without joining on the UI thread.
class PlayerBuildPreflight {
    struct Control;
public:
    // Synchronous worker entry, shared with the standalone preflight job.
    static PlayerBuildPreflightReport evaluate(const PlayerBuildPreflightRequest&, std::stop_token = {});
    PlayerBuildPreflight() = default;
    ~PlayerBuildPreflight();
    PlayerBuildPreflight(const PlayerBuildPreflight&) = delete;
    PlayerBuildPreflight& operator=(const PlayerBuildPreflight&) = delete;
    bool start(PlayerBuildPreflightRequest request);
    void cancel();
    bool busy() const;
    std::optional<PlayerBuildPreflightReport> try_take_result(
        const std::string& expected_project_uuid, std::uint64_t expected_generation);
private:
    std::shared_ptr<Control> control_;
};
} // namespace sentwin::build

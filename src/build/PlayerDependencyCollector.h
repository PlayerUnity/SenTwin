#pragma once
#include "../core/BuildSettings.h"
#include "../core/ProjectContext.h"
#include "../assets/registry/AssetRegistry.h"
#include "../assets/artifact/PersistentArtifactRegistry.h"
#include <map>
#include <stop_token>

namespace sentwin::build {
enum class DependencyCode {
    Missing, Cycle, DuplicateUuid, TypeMismatch, InvalidDocument, UnsafePath,
    StaleArtifact, ReimportRequired, ReadinessUnverified, ScriptAssemblyMissing,
    ProjectMismatch, Cancelled, LimitExceeded, InternalError
};
enum class DependencySeverity { Warning, Error };
enum class DependencyStorage { Asset, Artifact, Builtin, PublishedScriptAssembly };
struct PlayerDependencyDiagnostic {
    DependencySeverity severity = DependencySeverity::Error;
    DependencyCode code = DependencyCode::InternalError;
    std::string asset_uuid;
    std::vector<std::string> reference_chain;
    std::string message;
};
struct PlayerDependency {
    std::string asset_uuid;
    assets::AssetType type = assets::AssetType::Unknown;
    DependencyStorage storage = DependencyStorage::Asset;
    // Relative to AssetsRoot or artifact_root(), according to storage. Never an identity.
    std::filesystem::path relative_path;
    std::uint64_t file_bytes = 0;
    std::uint32_t format_version = 0;
    std::vector<std::string> dependencies; // Sorted, unique UUIDs.
    std::string model_prefab_uuid;
    std::string model_generation;
};
struct PlayerDependencyRequest {
    // Owned registry snapshots: invoke collect on a build worker, not in UI drawing.
    core::ProjectContext project;
    core::BuildSettings settings;
    assets::AssetRegistry asset_registry;
    assets::AssetRegistry artifact_registry;
    std::vector<assets::PersistentArtifactEntry> artifact_dependencies;
    std::vector<std::string> input_action_asset_uuids;
    // Offline publication roots, prior to Scene environment/Renderer integration.
    std::vector<std::string> environment_asset_uuids;
    // Supplied by the successful Script compilation catalog; never guess DLL paths.
    std::map<std::string, std::string> script_assembly_dependencies;
    // Published catalog UUID -> Library/ScriptAssemblies relative path. Not a synthetic AssetRegistry entry.
    std::map<std::string, std::filesystem::path> published_script_assemblies;
    std::uint64_t request_generation = 1;
    std::size_t max_dependencies = 100000;
    std::size_t max_reference_depth = 256;
};
struct PlayerDependencyReport {
    std::string project_uuid;
    std::uint64_t request_generation = 0;
    std::vector<std::string> enabled_scene_uuids; // BuildSettings order.
    std::map<assets::AssetType, std::vector<PlayerDependency>> by_type;
    std::vector<PlayerDependency> compilation_sources; // Evidence only; must not be copied into Data.
    std::vector<PlayerDependencyDiagnostic> diagnostics;
    bool cancelled = false;
    [[nodiscard]] bool complete() const noexcept;
};
class PlayerDependencyCollector {
public:
    // Read-only, no scanning, copying, import, Vulkan or Scene runtime allocation.
    static PlayerDependencyReport collect(const PlayerDependencyRequest& request,
        std::stop_token cancellation = {});
};
} // namespace sentwin::build

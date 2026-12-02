#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

namespace sentwin::editor {

struct DiagnosticsProjectScope {
    std::string project_uuid;
    std::uint64_t operation_token = 0;
    bool operator==(const DiagnosticsProjectScope&) const = default;
};

struct DiagnosticsProjectInfo {
    std::string name;
    std::filesystem::path project_file, assets, library, logs, temp;
    std::filesystem::path project_settings, current_scene;
};

struct DiagnosticsRegistryInfo {
    bool asset_indices_valid = false, artifact_indices_valid = false;
    std::size_t assets = 0, artifacts = 0, persistent = 0, lifecycle_issues = 0;
    std::string asset_error, artifact_error;
};

struct DiagnosticsPhysicsInfo {
    std::size_t bodies = 0, statics = 0, dynamics = 0, kinematics = 0;
    std::size_t sleeping = 0, contact_pairs = 0;
    std::uint64_t fixed_steps = 0, dropped_substeps = 0;
    double step_ms = 0;
};

struct PhysicsDebugOptions {
    bool draw = false, contacts = false, raycast = true;
};

enum class DiagnosticsOperationKind {
    OpenProjectDirectory, OpenLogsDirectory, RebuildRegistry, CleanCache
};
struct DiagnosticsOperation {
    DiagnosticsProjectScope scope;
    DiagnosticsOperationKind kind;
};

struct ProjectDiagnosticsView {
    DiagnosticsProjectScope scope;
    DiagnosticsProjectInfo project;
    std::optional<DiagnosticsRegistryInfo> registry;
    std::optional<DiagnosticsPhysicsInfo> physics;
    PhysicsDebugOptions physics_debug;
    std::string status;
};

class ProjectDiagnosticsPanel {
public:
    using ViewProvider = std::function<ProjectDiagnosticsView()>;
    // A value result updates the status immediately; no result preserves it.
    using OperationHandler = std::function<std::optional<std::string>(const DiagnosticsOperation&)>;
    using DebugOptionsHandler = std::function<void(const PhysicsDebugOptions&)>;

    bool is_open() const { return open_; }
    void set_open(bool open) { open_ = open; }
    void reset_project();
    // All arguments/callbacks are borrowed only for this synchronous draw.
    // The provider is called once only when the window contents are visible.
    void draw(const DiagnosticsProjectScope& scope, const ViewProvider& visible_view,
        const OperationHandler& operation, const DebugOptionsHandler& debug_options);

private:
    bool open_ = false;
    std::optional<DiagnosticsProjectScope> clean_confirmation_scope_;
};

} // namespace sentwin::editor

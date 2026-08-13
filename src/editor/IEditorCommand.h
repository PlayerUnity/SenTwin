#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <utility>

namespace nexus::editor {

using EditorCommandClock = std::chrono::steady_clock;

class IEditorCommandTargetResolver {
public:
    virtual ~IEditorCommandTargetResolver() = default;
};

struct EditorCommandContext {
    std::string project_id;
    std::string scene_id;
    uint64_t scene_generation = 0;
    // Transient execution-only access. Commands may use this resolver with
    // stable IDs, but must never retain the pointer in command history.
    IEditorCommandTargetResolver* target_resolver = nullptr;

    bool valid() const noexcept {
        return !project_id.empty() && !scene_id.empty();
    }
};

struct EditorCommandResult {
    bool success = false;
    std::string error;

    static EditorCommandResult ok() { return {true, {}}; }
    static EditorCommandResult failed(std::string message) {
        return {false, std::move(message)};
    }
};

struct EditorCommandMetadata {
    std::string name;
    std::string target_scene_id;
    std::string merge_key;
    EditorCommandClock::time_point timestamp = EditorCommandClock::now();
};

// Commands are retained by the history stack. Implementations must therefore
// store stable GameObjectId/asset UUID values and data snapshots, never raw
// GameObject, Component, Asset, Scene, or Project pointers.
class IEditorCommand {
public:
    virtual ~IEditorCommand() = default;

    virtual const EditorCommandMetadata& metadata() const noexcept = 0;
    virtual EditorCommandResult execute(EditorCommandContext& context) = 0;
    virtual EditorCommandResult undo(EditorCommandContext& context) = 0;
    virtual EditorCommandResult redo(EditorCommandContext& context) = 0;

    // Called only after the newer command has already executed. On success,
    // this command must absorb the newer command's final snapshot so one undo
    // restores the state from before the first command. A false result must not
    // mutate this command.
    virtual bool try_merge(const IEditorCommand& newer) { return false; }
};

} // namespace nexus::editor

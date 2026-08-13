#pragma once

#include "EditorCommandStack.h"

#include <memory>

namespace nexus::editor {

class EditorTransaction {
public:
    bool active() const noexcept { return command_ != nullptr; }
    const std::string& name() const noexcept;

    EditorCommandResult begin(
        std::unique_ptr<IEditorCommand> command,
        EditorCommandContext& context);
    EditorCommandResult update(
        std::unique_ptr<IEditorCommand> command,
        EditorCommandContext& context);
    EditorCommandResult commit(
        EditorCommandStack& stack,
        EditorCommandContext& context);
    EditorCommandResult cancel(EditorCommandContext& context);

private:
    std::unique_ptr<IEditorCommand> command_;
    std::string project_id_;
    std::string scene_id_;
};

} // namespace nexus::editor

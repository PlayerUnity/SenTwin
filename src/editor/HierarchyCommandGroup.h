#pragma once

#include "IEditorCommand.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace sentwin::editor {

// One user gesture with several independent Scene roots. Child commands own
// only stable IDs/snapshots; the group never retains a Scene or resolver.
class HierarchyCommandGroup final : public IEditorCommand {
public:
    HierarchyCommandGroup(std::string name, std::string scene_id,
        std::vector<std::unique_ptr<IEditorCommand>> commands)
        : commands_(std::move(commands)) {
        metadata_.name = std::move(name);
        metadata_.target_scene_id = std::move(scene_id);
    }

    const EditorCommandMetadata& metadata() const noexcept override {
        return metadata_;
    }
    std::string diagnostic_target_id() const override {
        return commands_.empty() ? std::string{}
            : commands_.front()->diagnostic_target_id();
    }
    bool has_effect() const noexcept override { return !commands_.empty(); }
    std::size_t estimated_memory_bytes() const noexcept override {
        std::size_t bytes = sizeof(*this) + metadata_.name.capacity() +
            metadata_.target_scene_id.capacity() +
            commands_.capacity() * sizeof(commands_[0]);
        for (const auto& command : commands_)
            bytes += command->estimated_snapshot_bytes();
        return bytes;
    }

    EditorCommandResult execute(EditorCommandContext& context) override {
        if (commands_.empty()) return EditorCommandResult::no_change();
        std::size_t completed = 0;
        for (auto& command : commands_) {
            auto result = command->execute(context);
            if (!result.success || result.no_change_result() ||
                result.category == EditorCommandStatus::Cancelled) {
                while (completed > 0) {
                    if (!commands_[--completed]->undo(context).success)
                        return EditorCommandResult::failed(
                            "Batch execute rollback failed",
                            EditorCommandStatus::InternalError);
                }
                return result;
            }
            ++completed;
        }
        return EditorCommandResult::ok();
    }
    EditorCommandResult undo(EditorCommandContext& context) override {
        std::size_t index = commands_.size();
        while (index > 0) {
            auto result = commands_[--index]->undo(context);
            if (!result.success || result.no_change_result() ||
                result.category == EditorCommandStatus::Cancelled) {
                for (std::size_t redo = index + 1;
                     redo < commands_.size(); ++redo) {
                    if (!commands_[redo]->redo(context).success)
                        return EditorCommandResult::failed(
                            "Batch undo rollback failed",
                            EditorCommandStatus::InternalError);
                }
                return result;
            }
        }
        return EditorCommandResult::ok();
    }
    EditorCommandResult redo(EditorCommandContext& context) override {
        std::size_t completed = 0;
        for (auto& command : commands_) {
            auto result = command->redo(context);
            if (!result.success || result.no_change_result() ||
                result.category == EditorCommandStatus::Cancelled) {
                while (completed > 0) {
                    if (!commands_[--completed]->undo(context).success)
                        return EditorCommandResult::failed(
                            "Batch redo rollback failed",
                            EditorCommandStatus::InternalError);
                }
                return result;
            }
            ++completed;
        }
        return EditorCommandResult::ok();
    }

private:
    EditorCommandMetadata metadata_;
    std::vector<std::unique_ptr<IEditorCommand>> commands_;
};

} // namespace sentwin::editor

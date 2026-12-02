#include "SetModelReferenceCommand.h"
#include <utility>

namespace sentwin::editor {
SetModelReferenceCommand::SetModelReferenceCommand(
    std::string project_uuid, std::string scene_id,
    std::uint64_t scene_generation, GameObjectId game_object_id,
    sentwin::scene::AssetReferenceSlot model_slot,
    sentwin::scene::AssetReferenceValue before,
    sentwin::scene::AssetReferenceValue after)
    : project_uuid_(std::move(project_uuid)), scene_generation_(scene_generation),
      game_object_id_(std::move(game_object_id)), model_slot_(model_slot),
      before_(std::move(before)), after_(std::move(after)) {
    metadata_.name = "Set Model Reference";
    metadata_.target_scene_id = std::move(scene_id);
}
EditorCommandResult SetModelReferenceCommand::execute(EditorCommandContext& context) {
    return has_effect() ? apply(context, after_) : EditorCommandResult::ok();
}
EditorCommandResult SetModelReferenceCommand::undo(EditorCommandContext& context) { return apply(context, before_); }
EditorCommandResult SetModelReferenceCommand::redo(EditorCommandContext& context) { return apply(context, after_); }
std::size_t SetModelReferenceCommand::estimated_memory_bytes() const noexcept {
    return sizeof(*this) + project_uuid_.capacity() + metadata_.name.capacity() +
        metadata_.target_scene_id.capacity() + game_object_id_.value().capacity() +
        before_.uuid.capacity() + after_.uuid.capacity();
}
EditorCommandResult SetModelReferenceCommand::validate_scope(const EditorCommandContext& context) const {
    if (auto result = validate_command_scope(
            {project_uuid_, metadata_.target_scene_id, scene_generation_},
            context.command_scope()); !result.success) return result;
    if (!game_object_id_.valid())
        return EditorCommandResult::failed("Model reference target GameObjectId is invalid", EditorCommandError::TargetMissing);
    if (model_slot_.asset_type != sentwin::scene::AssetReferenceType::Model)
        return EditorCommandResult::failed("Model command received a non-Model reference slot", EditorCommandError::InvalidProperty);
    return EditorCommandResult::ok();
}
EditorCommandResult SetModelReferenceCommand::apply(
    EditorCommandContext& context, const sentwin::scene::AssetReferenceValue& value) {
    if (auto scope = validate_scope(context); !scope.success) return scope;
    auto* target = dynamic_cast<ISetModelReferenceCommandTargetResolver*>(context.target_resolver);
    if (!target) return EditorCommandResult::failed("Model reference command resolver is unavailable");
    if (auto valid = target->validate_model_reference(game_object_id_, model_slot_, value); !valid.success) return valid;
    return target->switch_model_reference(game_object_id_, model_slot_, value, &request_generation_);
}
} // namespace sentwin::editor

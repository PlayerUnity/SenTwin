#include "SetMaterialReferenceCommand.h"

#include <utility>

namespace sentwin::editor {

SetMaterialReferenceCommand::SetMaterialReferenceCommand(
    std::string project_uuid, std::string scene_id,
    std::uint64_t scene_generation, GameObjectId game_object_id,
    sentwin::scene::AssetReferenceSlot material_slot,
    sentwin::scene::AssetReferenceValue before,
    sentwin::scene::AssetReferenceValue after)
    : project_uuid_(std::move(project_uuid)),
      scene_generation_(scene_generation),
      game_object_id_(std::move(game_object_id)),
      material_slot_(material_slot),
      before_(std::move(before)), after_(std::move(after)) {
    metadata_.name = "Set Material Reference";
    metadata_.target_scene_id = std::move(scene_id);
}

EditorCommandResult SetMaterialReferenceCommand::execute(
    EditorCommandContext& context) {
    if (!has_effect()) return EditorCommandResult::ok();
    return apply(context, after_);
}

EditorCommandResult SetMaterialReferenceCommand::undo(
    EditorCommandContext& context) {
    return apply(context, before_);
}

EditorCommandResult SetMaterialReferenceCommand::redo(
    EditorCommandContext& context) {
    return apply(context, after_);
}

std::size_t SetMaterialReferenceCommand::estimated_memory_bytes() const noexcept {
    return sizeof(*this) + project_uuid_.capacity() +
        metadata_.name.capacity() + metadata_.target_scene_id.capacity() +
        game_object_id_.value().capacity() + before_.uuid.capacity() +
        after_.uuid.capacity() + material_slot_.stable_slot_id.capacity();
}

EditorCommandResult SetMaterialReferenceCommand::validate_scope(
    const EditorCommandContext& context) const {
    if (auto result = validate_command_scope(
            {project_uuid_, metadata_.target_scene_id, scene_generation_},
            context.command_scope()); !result.success) return result;
    if (!game_object_id_.valid())
        return EditorCommandResult::failed(
            "Material reference target GameObjectId is invalid",
            EditorCommandError::TargetMissing);
    if (material_slot_.asset_type != sentwin::scene::AssetReferenceType::Material)
        return EditorCommandResult::failed(
            "Material command received a non-Material reference slot",
            EditorCommandError::InvalidProperty);
    return EditorCommandResult::ok();
}

EditorCommandResult SetMaterialReferenceCommand::apply(
    EditorCommandContext& context,
    const sentwin::scene::AssetReferenceValue& value) const {
    if (auto scope = validate_scope(context); !scope.success) return scope;
    auto* target = dynamic_cast<ISetMaterialReferenceCommandTargetResolver*>(
        context.target_resolver);
    if (target == nullptr)
        return EditorCommandResult::failed(
            "Material reference command resolver is unavailable");
    if (auto validation = target->validate_material_reference(
            game_object_id_, material_slot_, value);
        !validation.success) return validation;
    return target->write_material_reference(
        game_object_id_, material_slot_, value);
}

} // namespace sentwin::editor

#include "InstantiatePrefabCommand.h"

namespace sentwin::editor {
InstantiatePrefabCommand::InstantiatePrefabCommand(EditorCommandScope scope,
    sentwin::scene::PreparedPrefabInstance instance)
    : scope_(std::move(scope)), instance_(std::move(instance)) {
    metadata_.name = "Instantiate Prefab";
    metadata_.target_scene_id = scope_.scene_identity;
}
IInstantiatePrefabCommandTargetResolver* InstantiatePrefabCommand::resolver(EditorCommandContext& c) const {
    return dynamic_cast<IInstantiatePrefabCommandTargetResolver*>(c.target_resolver);
}
EditorCommandResult InstantiatePrefabCommand::restore(EditorCommandContext& c) {
    if (auto valid = validate_command_scope(scope_, c.command_scope()); !valid.success) return valid;
    auto* target = resolver(c);
    if (!target) return EditorCommandResult::failed("Prefab Scene resolver is unavailable");
    for (const auto& link : instance_.identity.nodes)
        if (target->prefab_game_object_exists(link.game_object_id))
            return EditorCommandResult::failed("Prefab stable GameObjectId already exists", EditorCommandStatus::InvalidSnapshot);
    auto result = target->restore_prefab_instance(instance_);
    if (result.success) target->select_prefab_instance(instance_.identity.instance_root_id);
    return result;
}
EditorCommandResult InstantiatePrefabCommand::execute(EditorCommandContext& c) {
    if (executed_) return EditorCommandResult::failed("Prefab command already executed", EditorCommandStatus::InvalidSnapshot);
    auto result = restore(c); if (result.success) executed_ = true; return result;
}
EditorCommandResult InstantiatePrefabCommand::undo(EditorCommandContext& c) {
    if (auto valid = validate_command_scope(scope_, c.command_scope()); !valid.success) return valid;
    auto* target = resolver(c);
    if (!target) return EditorCommandResult::failed("Prefab Scene resolver is unavailable");
    if (!target->prefab_game_object_exists(instance_.identity.instance_root_id))
        return EditorCommandResult::failed("Prefab instance is missing", EditorCommandStatus::TargetMissing);
    return target->remove_prefab_instance(instance_.identity.instance_root_id);
}
EditorCommandResult InstantiatePrefabCommand::redo(EditorCommandContext& c) { return restore(c); }
std::size_t InstantiatePrefabCommand::estimated_memory_bytes() const noexcept {
    std::size_t bytes = sizeof(*this) + sentwin::scene::estimate_memory_bytes(instance_.snapshot) +
        sentwin::scene::estimate_prefab_data_bytes(instance_.source_prefab);
    for (const auto& link : instance_.identity.nodes)
        bytes += link.prefab_node_id.value.capacity() + link.game_object_id.value().capacity();
    return bytes;
}
} // namespace sentwin::editor

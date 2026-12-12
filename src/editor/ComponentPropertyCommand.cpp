#include "ComponentPropertyCommand.h"

#include <functional>
#include <utility>

namespace sentwin::editor {

ComponentPropertyCommand::ComponentPropertyCommand(
    std::string project_uuid,
    std::string scene_id,
    std::uint64_t scene_generation,
    GameObjectId game_object_id,
    ComponentType component_type,
    sentwin::scene::ComponentPropertyId property_id,
    sentwin::scene::ComponentPropertyValue before,
    sentwin::scene::ComponentPropertyValue after,
    std::string merge_key,
    EditorCommandClock::time_point timestamp,
    Comparison comparison)
    : project_uuid_(std::move(project_uuid)),
      scene_generation_(scene_generation),
      game_object_id_(std::move(game_object_id)),
      component_type_(component_type),
      property_id_(property_id),
      before_(std::move(before)),
      after_(std::move(after)), comparison_(comparison) {
    metadata_.name = "Change Component Property";
    metadata_.target_scene_id = std::move(scene_id);
    metadata_.merge_key = std::move(merge_key);
    metadata_.timestamp = timestamp;
}

ComponentPropertyCommand::ComponentPropertyCommand(
    std::string project_uuid,
    std::string scene_id,
    std::uint64_t scene_generation,
    GameObjectId game_object_id,
    std::string script_property_id,
    sentwin::scene::ScriptSnapshot before,
    sentwin::scene::ScriptSnapshot after,
    std::string merge_key,
    EditorCommandClock::time_point timestamp)
    : project_uuid_(std::move(project_uuid)),
      scene_generation_(scene_generation),
      game_object_id_(std::move(game_object_id)),
      component_type_(ComponentType::Script),
      property_id_(sentwin::scene::ComponentPropertyId::BehaviorEnabled),
      before_(false), after_(false), script_mode_(true),
      script_property_id_(std::move(script_property_id)),
      script_before_(std::move(before)), script_after_(std::move(after)) {
    metadata_.name = "Change Script Property";
    metadata_.target_scene_id = std::move(scene_id);
    metadata_.merge_key = std::move(merge_key);
    metadata_.timestamp = timestamp;
}

EditorCommandResult ComponentPropertyCommand::execute(
    EditorCommandContext& context) {
    if (auto scope = validate_scope(context); !scope.success) return scope;
    auto* target = resolver(context);
    if (target == nullptr)
        return EditorCommandResult::failed(
            "Component property command resolver is unavailable",
            EditorCommandError::InternalError);
    if (script_mode_) {
        if (auto validation = target->validate_script_component_snapshot(
                game_object_id_, script_before_); !validation.success)
            return validation;
        if (auto validation = target->validate_script_component_snapshot(
                game_object_id_, script_after_); !validation.success)
            return validation;
        if (!has_effect()) return EditorCommandResult::ok();
        return target->write_script_component_snapshot(
            game_object_id_, script_after_);
    }
    if (auto before_validation = target->validate_component_property(
            game_object_id_, component_type_, property_id_, before_);
        !before_validation.success) return before_validation;
    if (auto after_validation = target->validate_component_property(
            game_object_id_, component_type_, property_id_, after_);
        !after_validation.success) return after_validation;
    if (!has_effect()) return EditorCommandResult::ok();
    return write_value(*target, after_);
}

EditorCommandResult ComponentPropertyCommand::undo(
    EditorCommandContext& context) {
    return validate_and_apply(context, before_);
}

EditorCommandResult ComponentPropertyCommand::redo(
    EditorCommandContext& context) {
    return validate_and_apply(context, after_);
}

bool ComponentPropertyCommand::try_merge(const IEditorCommand& newer) {
    const auto* property = dynamic_cast<const ComponentPropertyCommand*>(&newer);
    if (property == nullptr || metadata_.merge_key.empty() ||
        property->metadata_.merge_key != metadata_.merge_key ||
        property->project_uuid_ != project_uuid_ ||
        property->metadata_.target_scene_id != metadata_.target_scene_id ||
        property->scene_generation_ != scene_generation_ ||
        property->game_object_id_ != game_object_id_ ||
        property->component_type_ != component_type_ ||
        property->property_id_ != property_id_ ||
        property->comparison_ != comparison_ ||
        property->script_mode_ != script_mode_ ||
        property->script_property_id_ != script_property_id_) return false;
    if (script_mode_) {
        script_after_ = property->script_after_;
        metadata_.timestamp = property->metadata_.timestamp;
        return true;
    }
    after_ = property->after_;
    metadata_.timestamp = property->metadata_.timestamp;
    return true;
}

bool ComponentPropertyCommand::allows_automatic_merge() const noexcept {
    return !metadata_.merge_key.empty();
}

std::optional<EditorCommandMergeIdentity>
ComponentPropertyCommand::merge_identity() const {
    EditorCommandMergeIdentity identity;
    identity.project_uuid = project_uuid_;
    identity.scene_id = metadata_.target_scene_id;
    identity.scene_generation = scene_generation_;
    identity.game_object_id = game_object_id_.value();
    identity.component_type = static_cast<uint16_t>(component_type_);
    identity.property_id = script_mode_
        ? static_cast<std::uint32_t>(std::hash<std::string>{}(
              script_property_id_))
        : static_cast<uint32_t>(property_id_);
    identity.merge_key = metadata_.merge_key;
    identity.source = EditorCommandMergeSource::Discrete;
    return identity.valid()
        ? std::optional<EditorCommandMergeIdentity>(std::move(identity))
        : std::nullopt;
}

bool ComponentPropertyCommand::has_effect() const noexcept {
    if (script_mode_)
        return !sentwin::scene::script_snapshot_equal(
            script_before_, script_after_);
    return !sentwin::scene::component_property_values_equal(before_, after_,
        comparison_ == Comparison::Exact ? 0.0f : sentwin::scene::component_property_default_tolerance);
}

std::size_t ComponentPropertyCommand::estimated_memory_bytes() const noexcept {
    const auto value_bytes = [](const auto& value) {
        const auto* text = std::get_if<std::string>(&value);
        const auto* asset = std::get_if<sentwin::scene::ComponentAssetUuid>(&value);
        return text ? text->capacity() : asset ? asset->uuid.capacity() : 0u;
    };
    return sizeof(*this) + project_uuid_.capacity() +
        metadata_.name.capacity() + metadata_.target_scene_id.capacity() +
        metadata_.merge_key.capacity() + game_object_id_.value().capacity() +
        value_bytes(before_) + value_bytes(after_) +
        script_property_id_.capacity() +
        sentwin::scene::estimate_memory_bytes(script_before_) +
        sentwin::scene::estimate_memory_bytes(script_after_);
}

EditorCommandResult ComponentPropertyCommand::validate_scope(
    const EditorCommandContext& context) const {
    if (auto result = validate_command_scope(
            {project_uuid_, metadata_.target_scene_id, scene_generation_},
            context.command_scope()); !result.success) return result;
    if (!game_object_id_.valid())
        return EditorCommandResult::failed(
            "Component property target GameObjectId is invalid",
            EditorCommandError::TargetMissing);
    return EditorCommandResult::ok();
}

EditorCommandResult ComponentPropertyCommand::validate_and_apply(
    EditorCommandContext& context,
    const sentwin::scene::ComponentPropertyValue& value) const {
    if (auto scope = validate_scope(context); !scope.success) return scope;
    auto* target = resolver(context);
    if (target == nullptr)
        return EditorCommandResult::failed(
            "Component property command resolver is unavailable");
    if (script_mode_) {
        const auto& snapshot = &value == &before_ ? script_before_ : script_after_;
        if (auto validation = target->validate_script_component_snapshot(
                game_object_id_, snapshot); !validation.success)
            return validation;
        return target->write_script_component_snapshot(game_object_id_, snapshot);
    }
    if (auto validation = target->validate_component_property(
            game_object_id_, component_type_, property_id_, value);
        !validation.success) return validation;
    return write_value(*target, value);
}

EditorCommandResult ComponentPropertyCommand::write_value(IComponentPropertyCommandTargetResolver& target,
    const sentwin::scene::ComponentPropertyValue& value) const {
    if (comparison_ == Comparison::Exact)
        return target.write_component_property_exact(game_object_id_, component_type_, property_id_, value);
    return target.write_component_property(game_object_id_, component_type_, property_id_, value);
}

IComponentPropertyCommandTargetResolver* ComponentPropertyCommand::resolver(
    EditorCommandContext& context) const {
    return dynamic_cast<IComponentPropertyCommandTargetResolver*>(
        context.target_resolver);
}

} // namespace sentwin::editor

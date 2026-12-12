#include "InspectorSelectionEdit.h"
#include "ComponentPropertyCommand.h"
#include "CreateGameObjectCommand.h"
#include "EditorSelection.h"
#include "GameObjectPropertyCommands.h"
#include "HierarchyCommandGroup.h"
#include "../scene/ComponentPropertyRegistry.h"
#include "../scene/Scene.h"

#include <algorithm>
#include <vector>

namespace sentwin::editor {
namespace {
using Property = InspectorSelectionProperty;
using Value = InspectorSelectionValue;
using scene::ComponentPropertyId;
constexpr auto intensity = ComponentPropertyId::DirectionalLightIntensity;
constexpr auto light = ComponentType::DirectionalLight;
constexpr auto intensity_key = "inspector-selection-light-intensity";

struct Entry {
    GameObjectId id;
    Value value;
};
struct BeforeEdit {
    std::uint64_t selection_serial;
    std::vector<Entry> entries;
};

EditorCommandResult unavailable() {
    return EditorCommandResult::failed("Inspector selection property target is unavailable",
        EditorCommandError::TargetMissing);
}

std::optional<Value> read_value(const Scene& scene, const GameObjectId& id, Property property) {
    const auto* object = scene.game_object(id);
    if (!object) return {};
    if (property == Property::Active) return object->active();
    if (property == Property::Layer) return object->layer();
    const auto value = scene::read_property(scene, id, light, intensity);
    if (!value.success || !value.value) return {};
    return std::get<float>(*value.value);
}

std::optional<std::vector<Entry>> capture(const Scene& scene, const EditorSelection& selection, Property property) {
    std::vector<Entry> entries;
    entries.reserve(selection.size());
    for (const auto& id : selection.selected_ids()) {
        const auto value = read_value(scene, id, property);
        if (!value) return {};
        entries.push_back({id, *value});
    }
    return entries;
}

bool allowed(const EditorSelection& selection, const EditorCommandStack& stack, const EditorCommandContext& context) {
    return selection.size() > 1 && !selection.model_node() && stack.accepting_commands() &&
        !stack.dangerous_operations_blocked() && context.command_scope().valid() &&
        stack.current_command_scope() == context.command_scope();
}

// All targets are preflighted. The existing group executes only the writes
// and rolls them back if a later child fails.
class SelectionPropertyCommand final : public IEditorCommand {
public:
    SelectionPropertyCommand(EditorCommandScope scope, Property property, std::vector<Entry> before,
        std::optional<Value> after)
        : scope_(std::move(scope)), property_(property), before_(std::move(before)), after_(after) {
        switch (property_) {
        case Property::Active: metadata_.name = "Set Selected GameObjects Active"; break;
        case Property::Layer: metadata_.name = "Set Selected GameObjects Layer"; break;
        case Property::LightIntensity:
            metadata_.name = "Set Selected Directional Light Intensity";
            metadata_.merge_key = intensity_key;
            break;
        }
        metadata_.target_scene_id = scope_.scene_identity;
    }

    const EditorCommandMetadata& metadata() const noexcept override { return metadata_; }
    std::string diagnostic_target_id() const override {
        return before_.empty() ? std::string{} : before_.front().id.value();
    }
    bool has_effect() const noexcept override {
        return after_ && std::any_of(before_.begin(), before_.end(),
            [&](const Entry& entry) { return entry.value != *after_; });
    }
    std::size_t estimated_memory_bytes() const noexcept override {
        std::size_t size = sizeof(*this) + before_.capacity() * sizeof(Entry) +
            scope_.project_uuid.capacity() + scope_.scene_identity.capacity() +
            metadata_.name.capacity() + metadata_.target_scene_id.capacity() + metadata_.merge_key.capacity();
        for (const auto& entry : before_) size += entry.id.value().capacity();
        return size;
    }
    EditorCommandResult execute(EditorCommandContext& context) override { return apply(context, false); }
    EditorCommandResult undo(EditorCommandContext& context) override { return apply(context, true); }
    EditorCommandResult redo(EditorCommandContext& context) override { return apply(context, false); }

    bool try_merge(const IEditorCommand& newer) override {
        const auto* next = dynamic_cast<const SelectionPropertyCommand*>(&newer);
        if (!next || !next->after_ || scope_ != next->scope_ || property_ != next->property_ ||
            before_.size() != next->before_.size()) return false;
        for (std::size_t i = 0; i < before_.size(); ++i)
            if (before_[i].id != next->before_[i].id ||
                after_.value_or(before_[i].value) != next->before_[i].value) return false;
        after_ = next->after_;
        return true;
    }

    EditorCommandResult validate_preview_commit(EditorCommandContext& context) const override {
        if (auto result = validate_command_scope(scope_, context.command_scope()); !result.success) return result;
        for (const auto& entry : before_) {
            auto result = validate_entry(context, entry, after_.value_or(entry.value));
            if (!result.success) return result;
        }
        return EditorCommandResult::ok();
    }

    EditorCommandResult rollback_unrecorded(EditorCommandContext& context) override {
        if (auto result = validate_command_scope(scope_, context.command_scope()); !result.success) return result;
        if (!after_) return EditorCommandResult::no_change();
        // Cancellation is different from history Undo. A removed component
        // cannot be restored by a property write, but all surviving edits can.
        auto result = EditorCommandResult::ok();
        for (auto it = before_.rbegin(); it != before_.rend(); ++it) {
            if (it->value == *after_) continue;
            auto restored = child(it->id, *after_, it->value)->redo(context);
            if (!restored.success && restored.category != EditorCommandStatus::TargetMissing &&
                restored.category != EditorCommandStatus::ComponentMissing && result.success)
                result = std::move(restored);
        }
        return result;
    }

private:
    EditorCommandResult validate_entry(EditorCommandContext& context, const Entry& entry, const Value& next) const {
        if (property_ == Property::LightIntensity) {
            const auto* resolver = dynamic_cast<const IComponentPropertyCommandTargetResolver*>(context.target_resolver);
            if (!resolver) return unavailable();
            const auto* original = std::get_if<float>(&entry.value);
            const auto* value = std::get_if<float>(&next);
            if (!original || !value)
                return EditorCommandResult::failed("Expected a light intensity", EditorCommandError::InvalidProperty);
            auto result = resolver->validate_component_property(entry.id, light, intensity, *original);
            if (!result.success || *original == *value) return result;
            return resolver->validate_component_property(entry.id, light, intensity, *value);
        }
        const auto* resolver = dynamic_cast<const ICreateGameObjectCommandTargetResolver*>(context.target_resolver);
        if (!resolver || !entry.id.valid() || !resolver->game_object_exists(entry.id)) return unavailable();
        if (property_ == Property::Active && std::holds_alternative<bool>(next)) return EditorCommandResult::ok();
        if (property_ == Property::Layer) {
            if (const auto* layer = std::get_if<std::uint8_t>(&next); layer && *layer <= 31)
                return EditorCommandResult::ok();
        }
        return EditorCommandResult::failed("Invalid GameObject property value", EditorCommandError::InvalidProperty);
    }

    std::unique_ptr<IEditorCommand> child(const GameObjectId& id, const Value& before, const Value& after) const {
        if (property_ == Property::Active)
            return std::make_unique<SetGameObjectActiveCommand>(scope_.scene_identity, id,
                std::get<bool>(before), std::get<bool>(after));
        if (property_ == Property::Layer)
            return std::make_unique<SetGameObjectLayerCommand>(scope_.scene_identity, id,
                std::get<std::uint8_t>(before), std::get<std::uint8_t>(after));
        return std::make_unique<ComponentPropertyCommand>(scope_.project_uuid, scope_.scene_identity,
            scope_.scene_generation, id, light, intensity, std::get<float>(before), std::get<float>(after),
            std::string{}, EditorCommandClock::now(), ComponentPropertyCommand::Comparison::Exact);
    }

    EditorCommandResult apply(EditorCommandContext& context, bool restoring) const {
        if (auto result = validate_preview_commit(context); !result.success) return result;
        std::vector<std::unique_ptr<IEditorCommand>> writes;
        if (after_) for (const auto& entry : before_) {
            if (entry.value == *after_) continue;
            writes.push_back(restoring ? child(entry.id, *after_, entry.value) : child(entry.id, entry.value, *after_));
        }
        if (writes.empty()) return EditorCommandResult::no_change();
        HierarchyCommandGroup group(metadata_.name, scope_.scene_identity, std::move(writes));
        auto result = group.execute(context);
        if (result.success && !result.changed())
            return EditorCommandResult::failed("Selection property write did not complete", EditorCommandError::InvalidProperty);
        return result;
    }

    EditorCommandScope scope_;
    Property property_;
    std::vector<Entry> before_;
    std::optional<Value> after_;
    EditorCommandMetadata metadata_;
};
} // namespace

InspectorSelectionField InspectorSelectionEdit::read(const Scene& scene, std::span<const GameObjectId> ids, Property property) {
    if (ids.empty()) return {};
    InspectorSelectionField field{true, read_value(scene, ids.front(), property)};
    if (!field.common) return {};
    for (const auto& id : ids.subspan(1)) {
        const auto value = read_value(scene, id, property);
        if (!value) return {};
        if (field.common != value) field.common.reset();
    }
    return field;
}

InspectorEditResult InspectorSelectionEdit::assign(const Scene& scene, const EditorSelection& selection,
    EditorCommandStack& stack, EditorEditSession& session, EditorCommandContext& context, Property property, Value value) {
    if (!allowed(selection, stack, context) || property == Property::LightIntensity) return {unavailable()};
    const auto serial = selection.change_serial();
    auto result = InspectorEditController::finish_active(&scene, stack, session, context);
    if (!result.command.success) return result;
    auto before = capture(scene, selection, property);
    result.command = before && serial == selection.change_serial()
        ? stack.execute(std::make_unique<SelectionPropertyCommand>(context.command_scope(), property, std::move(*before), value), context)
        : unavailable();
    return result;
}

bool InspectorSelectionEdit::active(const EditorEditSession& session) {
    return session.active() && session.descriptor().source == EditorEditSource::InspectorSelection;
}

EditorCommandResult InspectorSelectionEdit::reconcile(const Scene* scene, const EditorSelection& selection,
    const EditorCommandStack& stack, EditorEditSession& session, EditorCommandContext& context, bool editable) {
    if (!active(session)) return EditorCommandResult::no_change();
    const auto& descriptor = session.descriptor();
    const auto* before = std::any_cast<BeforeEdit>(&descriptor.before_value);
    if (!editable || !scene || !before || before->selection_serial != selection.change_serial() ||
        !allowed(selection, stack, context) || descriptor.project_uuid != context.project_id ||
        descriptor.scene_id != context.scene_id || descriptor.scene_generation != context.scene_generation ||
        !read(*scene, selection.selected_ids(), Property::LightIntensity).available)
        return session.cancel_edit(context);
    return EditorCommandResult::no_change();
}

InspectorEditResult InspectorSelectionEdit::intensity(const Scene& scene, const EditorSelection& selection,
    EditorCommandStack& stack, EditorEditSession& session, EditorCommandContext& context,
    const InspectorPropertyItemEvent& event, std::optional<float> requested) {
    InspectorEditResult result;
    if (!event.activated && !event.changed && !event.deactivated && !event.enter && !event.escape) return result;
    if (event.activated && !event.escape) {
        if (!allowed(selection, stack, context)) return {unavailable()};
        const auto serial = selection.change_serial();
        result = InspectorEditController::finish_active(&scene, stack, session, context);
        if (!result.command.success) return result;
        auto before = capture(scene, selection, Property::LightIntensity);
        if (!before || serial != selection.change_serial()) return {unavailable(), result.cancelled_ui_drag};
        auto command = std::make_unique<SelectionPropertyCommand>(context.command_scope(),
            Property::LightIntensity, *before, std::nullopt);
        result.command = session.begin_edit({
            .game_object_id = selection.primary_id(),
            .component_type = light,
            .property_id = ComponentPropertyId::DirectionalLightIntensity,
            .merge_key = intensity_key,
            .source = EditorEditSource::InspectorSelection,
            .before_value = BeforeEdit{serial, std::move(*before)}
        }, std::move(command), context);
        if (!result.command.success) return result;
    }
    if (!active(session)) return result;
    result.command = reconcile(&scene, selection, stack, session, context, !event.escape);
    if (!active(session)) return result;
    if (event.changed && requested) {
        auto previous = std::any_cast<const BeforeEdit&>(session.descriptor().before_value).entries;
        if (const auto* value = std::any_cast<float>(&session.preview_value()))
            for (auto& entry : previous) entry.value = *value;
        result.command = session.preview_update(*requested,
            std::make_unique<SelectionPropertyCommand>(context.command_scope(), Property::LightIntensity,
                std::move(previous), Value{*requested}), context);
        if (!result.command.success) {
            auto rollback = session.cancel_edit(context);
            if (!rollback.success) result.command = std::move(rollback);
            return result;
        }
    }
    if (event.deactivated || event.enter) {
        result.command = requested && session.changed() ? session.commit_edit(stack, context) : session.cancel_edit(context);
        if (!result.command.success && active(session)) {
            auto rollback = session.cancel_edit(context);
            if (!rollback.success) result.command = std::move(rollback);
        }
    }
    return result;
}
} // namespace sentwin::editor

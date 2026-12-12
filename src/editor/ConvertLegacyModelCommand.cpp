#include "ConvertLegacyModelCommand.h"
#include "EditorCommandStack.h"
#include "../scene/Scene.h"

namespace sentwin::editor {
namespace {
class ConvertLegacyModelCommand final : public IEditorCommand {
public:
    ConvertLegacyModelCommand(EditorCommandScope scope, scene::LegacyModelConversionPlan plan)
        : scope_(std::move(scope)), plan_(std::move(plan)) {
        metadata_.name = "Convert Legacy Model Instance";
        metadata_.target_scene_id = scope_.scene_identity;
    }
    const EditorCommandMetadata& metadata() const noexcept override { return metadata_; }
    std::string diagnostic_target_id() const override { return plan_.owner.value(); }
    bool requires_reserved_history() const noexcept override { return true; }
    std::size_t estimated_memory_bytes() const noexcept override {
        return sizeof(*this) + plan_.history_bytes();
    }
    EditorCommandResult execute(EditorCommandContext& context) override {
        return apply(context, scene::LegacyModelConversionAction::Convert);
    }
    EditorCommandResult undo(EditorCommandContext& context) override {
        return apply(context, scene::LegacyModelConversionAction::Restore);
    }
    EditorCommandResult redo(EditorCommandContext& context) override {
        return apply(context, scene::LegacyModelConversionAction::ConvertAgain);
    }
private:
    EditorCommandResult apply(EditorCommandContext& context, scene::LegacyModelConversionAction action) {
        auto valid = validate_command_scope(scope_, context.command_scope());
        if (!valid.success) return EditorCommandResult::failed(valid.error, EditorCommandStatus::AsyncResultExpired);
        auto* target = dynamic_cast<ILegacyModelConversionResolver*>(context.target_resolver);
        auto* scene = target ? target->legacy_model_conversion_scene() : nullptr;
        if (!scene || (action == scene::LegacyModelConversionAction::Convert &&
                !target->legacy_model_conversion_selected(plan_.owner)))
            return EditorCommandResult::failed("Select the original editable legacy model owner and preview again.",
                EditorCommandStatus::AsyncResultExpired);
        auto selection = target->prepare_legacy_model_owner_selection(plan_.owner);
        const auto result = scene::LegacyModelConversion::apply(*scene, plan_, action, [&] {
            return target->allow_legacy_model_conversion_publication();
        });
        // Scene preparation refused publication. The current state and the
        // history cursor are still valid, so a refreshed operation can retry.
        if (!result.success) return EditorCommandResult::failed(result.error, EditorCommandStatus::InvalidProperty);
        target->publish_legacy_model_owner_selection(std::move(selection));
        return EditorCommandResult::ok();
    }
    EditorCommandScope scope_;
    scene::LegacyModelConversionPlan plan_;
    EditorCommandMetadata metadata_;
};
} // namespace

EditorCommandResult submit_legacy_model_conversion(EditorCommandStack& stack, EditorCommandContext& context,
    const EditorCommandScope& scope, scene::LegacyModelConversionPlan plan) {
    if (!plan.ready()) return EditorCommandResult::failed(plan.diagnostic, EditorCommandStatus::InvalidSnapshot);
    return stack.execute(std::make_unique<ConvertLegacyModelCommand>(scope, std::move(plan)), context);
}

} // namespace sentwin::editor

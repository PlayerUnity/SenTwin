#include "../../src/editor/TransformCommand.h"
#include "../../src/editor/EditorCommandStack.h"
#include "../../src/editor/EditorTransaction.h"

#include <cmath>
#include <iostream>
#include <limits>
#include <memory>
#include <unordered_map>

namespace {

class TransformResolver final :
    public sentwin::editor::ITransformCommandTargetResolver {
public:
    void begin_editor_edit_preview() override { ++preview_begin_count; }
    void commit_editor_edit_preview() override { ++preview_commit_count; }
    void cancel_editor_edit_preview() override { ++preview_cancel_count; }
    sentwin::editor::EditorCommandResult apply_transform(
        const GameObjectId& id,
        const Transform& transform) override {
        auto found = transforms.find(id);
        if (found == transforms.end())
            return sentwin::editor::EditorCommandResult::failed(
                "GameObject is missing");
        found->second = transform;
        ++apply_count;
        ++scene_sync_count;
        return sentwin::editor::EditorCommandResult::ok();
    }

    std::unordered_map<GameObjectId, Transform> transforms;
    int apply_count = 0;
    int scene_sync_count = 0;
    int preview_begin_count = 0;
    int preview_commit_count = 0;
    int preview_cancel_count = 0;
};

bool near(float left, float right) {
    return std::abs(left - right) < 1.0e-5f;
}

bool check(bool value, const char* message) {
    if (value) return true;
    std::cerr << "FAILED: " << message << '\n';
    return false;
}

std::unique_ptr<sentwin::editor::TransformCommand> position_command(
    const GameObjectId& id,
    const Transform& before,
    const Transform& after) {
    return std::make_unique<sentwin::editor::TransformCommand>(
        "scene-a", id, before, after,
        sentwin::editor::TransformCommandOperation::Position);
}

} // namespace

int main() {
    using namespace sentwin::editor;
    bool passed = true;
    const GameObjectId object_id = GameObjectId::from_string("object-a");
    Transform initial;
    TransformResolver resolver;
    resolver.transforms.emplace(object_id, initial);
    EditorCommandContext context{
        "project-a", "scene-a", 1, &resolver};
    EditorCommandStack stack(16);
    stack.set_scope("project-a", "scene-a");

    // A complete Inspector drag/text edit produces one history entry even
    // though it publishes multiple live values through the shared resolver.
    EditorEditSession inspector;
    passed &= check(
        inspector.begin_edit(
            EditorEditDescriptor{
                .project_uuid = context.project_id,
                .scene_id = context.scene_id,
                .scene_generation = context.scene_generation,
                .game_object_id = object_id,
                .component_type = ComponentType::Transform,
                .transform_operation = TransformCommandOperation::Position,
                .merge_key = "transform:object-a:position",
                .source = EditorEditSource::Inspector,
                .before_value = initial},
            position_command(object_id, initial, initial), context).success,
        "Inspector transaction should begin");
    passed &= check(
        inspector.state() == EditorEditSessionState::Editing &&
            inspector.descriptor().game_object_id == object_id &&
            inspector.descriptor().source == EditorEditSource::Inspector,
        "EditSession did not retain its stable target and source");
    passed &= check(!inspector.begin(
            position_command(object_id, initial, initial), context).success,
        "A second target began while an EditSession was active");
    passed &= check(resolver.apply_count == 0,
        "Activating a Transform field without editing must not dirty the Scene");
    Transform intermediate = initial;
    intermediate.position.x = 2.0f;
    passed &= check(
        inspector.preview_update(intermediate,
            position_command(object_id, initial, intermediate), context).success,
        "Inspector transaction should accept the first live value");
    Transform final = intermediate;
    final.position.x = 8.0f;
    passed &= check(
        inspector.preview_update(final,
            position_command(object_id, initial, final), context).success,
        "Inspector transaction should merge continuous input");
    passed &= check(
        inspector.commit_edit(stack, context).success,
        "Inspector transaction should commit");
    passed &= check(stack.undo_count() == 1,
        "Continuous Inspector input must create one command");
    passed &= check(
        resolver.preview_begin_count == 1 &&
            resolver.preview_commit_count == 1 &&
            resolver.preview_cancel_count == 0,
        "Preview updates advanced commit Revision more than once");
    passed &= check(inspector.state() == EditorEditSessionState::Idle,
        "Committed EditSession did not return to Idle");
    passed &= check(inspector.stats().began == 1 &&
        inspector.stats().committed == 1,
        "EditSession lifecycle counters did not record begin/commit");
    passed &= check(!inspector.commit_edit(stack, context).success &&
        inspector.stats().duplicate_commit_prevented == 1,
        "Duplicate commit was not rejected and counted");
    passed &= check(near(resolver.transforms[object_id].position.x, 8.0f),
        "Committed Inspector value should remain applied");

    passed &= check(stack.undo(context).success,
        "Inspector Transform should undo");
    passed &= check(near(resolver.transforms[object_id].position.x, 0.0f),
        "Undo should restore the Before snapshot");
    passed &= check(stack.redo(context).success,
        "Inspector Transform should redo");
    passed &= check(near(resolver.transforms[object_id].position.x, 8.0f),
        "Redo should restore the After snapshot");

    // Cancelled edits restore Before and never enter command history.
    stack.clear();
    EditorTransaction cancelled;
    const Transform cancel_before = resolver.transforms[object_id];
    Transform cancel_after = cancel_before;
    cancel_after.scale = {3.0f, 3.0f, 3.0f};
    passed &= check(
        cancelled.begin(
            std::make_unique<TransformCommand>(
                "scene-a", object_id, cancel_before, cancel_before,
                TransformCommandOperation::Scale), context).success,
        "Cancelled transaction should begin");
    passed &= check(
        cancelled.update(
            std::make_unique<TransformCommand>(
                "scene-a", object_id, cancel_before, cancel_after,
                TransformCommandOperation::Scale), context).success,
        "Cancelled transaction should publish a live value");
    passed &= check(cancelled.cancel(context).success,
        "Cancelled transaction should restore its snapshot");
    passed &= check(stack.undo_count() == 0,
        "Cancelled Inspector edit must not enter history");
    passed &= check(near(resolver.transforms[object_id].scale.x, 1.0f),
        "Cancelled Inspector edit should restore Scale");
    passed &= check(resolver.preview_cancel_count == 1,
        "Escape/cancel did not produce exactly one preview rollback");
    passed &= check(cancelled.stats().cancelled == 1,
        "Cancelled lifecycle event was not counted");

    // Scope invalidation closes the preview marker without applying an old
    // Scene command to the newly active Scene.
    EditorTransaction invalid_scope;
    resolver.transforms.emplace(object_id, Transform{});
    passed &= check(invalid_scope.begin(
        position_command(object_id, Transform{}, Transform{}), context).success,
        "Invalid-scope transaction should begin in its original Scene");
    EditorCommandContext changed_scope{
        "project-a", "scene-a", 2, &resolver};
    Transform scope_preview;
    scope_preview.position.x = 9.0f;
    passed &= check(!invalid_scope.update(
        position_command(object_id, Transform{}, scope_preview), changed_scope).success &&
        !invalid_scope.active() && invalid_scope.stats().invalid_scope == 1,
        "Scene generation change did not invalidate and close the session");

    // Reset is a normal TransformCommand and follows the same synchronization
    // path as Inspector and Gizmo edits.
    const Transform reset_before = resolver.transforms[object_id];
    Transform changed = reset_before;
    changed.position = {4.0f, 5.0f, 6.0f};
    resolver.transforms[object_id] = changed;
    const int sync_before_reset = resolver.scene_sync_count;
    passed &= check(
        stack.execute(
            std::make_unique<TransformCommand>(
                "scene-a", object_id, changed, Transform{},
                TransformCommandOperation::Reset), context).success,
        "Reset should execute through TransformCommand");
    passed &= check(resolver.scene_sync_count == sync_before_reset + 1,
        "Reset should use the shared Scene synchronization path");
    passed &= check(stack.undo(context).success,
        "Reset should be undoable");
    passed &= check(near(resolver.transforms[object_id].position.x, 4.0f),
        "Undo Reset should restore the full Transform snapshot");

    // Invalid text/drag results are rejected before they can mutate the Scene
    // or enter command history.
    stack.clear();
    Transform invalid = changed;
    invalid.position.x = std::numeric_limits<float>::quiet_NaN();
    const int apply_before_invalid = resolver.apply_count;
    const auto invalid_result = stack.execute(
        position_command(object_id, changed, invalid), context);
    passed &= check(!invalid_result.success,
        "Non-finite Transform input should be rejected");
    passed &= check(resolver.apply_count == apply_before_invalid,
        "Invalid Transform input must not reach the Scene resolver");
    passed &= check(stack.undo_count() == 0,
        "Invalid Transform input must not enter history");

    // Stable IDs fail safely after deletion; no raw pointer is retained.
    resolver.transforms.erase(object_id);
    const auto missing_result = stack.execute(
        position_command(object_id, changed, final), context);
    passed &= check(!missing_result.success,
        "Deleted target should fail safely by stable GameObjectId");

    return passed ? 0 : 1;
}

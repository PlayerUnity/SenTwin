#include "TransformCommand.h"

#include <cmath>
#include <utility>

namespace sentwin::editor {
namespace {

bool finite(float value) noexcept {
    return std::isfinite(value);
}

const char* operation_name(TransformCommandOperation operation) noexcept {
    switch (operation) {
    case TransformCommandOperation::Position:
        return "Change Position";
    case TransformCommandOperation::Rotation:
        return "Change Rotation";
    case TransformCommandOperation::Scale:
        return "Change Scale";
    case TransformCommandOperation::Reset:
        return "Reset Transform";
    }
    return "Change Transform";
}

const char* operation_key(TransformCommandOperation operation) noexcept {
    switch (operation) {
    case TransformCommandOperation::Position:
        return "position";
    case TransformCommandOperation::Rotation:
        return "rotation";
    case TransformCommandOperation::Scale:
        return "scale";
    case TransformCommandOperation::Reset:
        return "reset";
    }
    return "transform";
}

} // namespace

bool valid_transform_snapshot(const Transform& transform) noexcept {
    return finite(transform.position.x) && finite(transform.position.y) &&
        finite(transform.position.z) && finite(transform.rotation.w) &&
        finite(transform.rotation.x) && finite(transform.rotation.y) &&
        finite(transform.rotation.z) && finite(transform.scale.x) &&
        finite(transform.scale.y) && finite(transform.scale.z);
}

bool equal_transform_snapshot(
    const Transform& left,
    const Transform& right,
    float epsilon) noexcept {
    const auto near = [epsilon](float a, float b) {
        return std::abs(a - b) <= epsilon;
    };
    return near(left.position.x, right.position.x) &&
        near(left.position.y, right.position.y) &&
        near(left.position.z, right.position.z) &&
        near(left.rotation.w, right.rotation.w) &&
        near(left.rotation.x, right.rotation.x) &&
        near(left.rotation.y, right.rotation.y) &&
        near(left.rotation.z, right.rotation.z) &&
        near(left.scale.x, right.scale.x) &&
        near(left.scale.y, right.scale.y) &&
        near(left.scale.z, right.scale.z);
}

TransformCommand::TransformCommand(
    std::string scene_id,
    GameObjectId game_object_id,
    Transform before,
    Transform after,
    TransformCommandOperation operation,
    EditorCommandClock::time_point timestamp)
    : game_object_id_(std::move(game_object_id)),
      before_(std::move(before)),
      after_(std::move(after)),
      operation_(operation) {
    metadata_.name = operation_name(operation_);
    metadata_.target_scene_id = std::move(scene_id);
    metadata_.merge_key = "transform:" + game_object_id_.value() + ":" +
        operation_key(operation_);
    metadata_.timestamp = timestamp;
}

EditorCommandResult TransformCommand::execute(EditorCommandContext& context) {
    // Transactions begin with identical Before/After snapshots. Treat that as
    // a validation-only no-op so activating an Inspector field or Gizmo does
    // not dirty Scene generations before the user changes a value.
    if (equal_transform_snapshot(before_, after_)) {
        if (!game_object_id_.valid())
            return EditorCommandResult::failed(
                "Transform target GameObjectId is invalid",
                EditorCommandError::TargetMissing);
        if (!valid_transform_snapshot(after_))
            return EditorCommandResult::failed(
                "Transform snapshot contains a non-finite value");
        if (dynamic_cast<ITransformCommandTargetResolver*>(
                context.target_resolver) == nullptr)
            return EditorCommandResult::failed(
                "Transform command resolver is unavailable");
        return EditorCommandResult::ok();
    }
    return apply(context, after_);
}

EditorCommandResult TransformCommand::undo(EditorCommandContext& context) {
    return apply(context, before_);
}

EditorCommandResult TransformCommand::redo(EditorCommandContext& context) {
    return apply(context, after_);
}

bool TransformCommand::try_merge(const IEditorCommand& newer) {
    const auto* transform = dynamic_cast<const TransformCommand*>(&newer);
    if (transform == nullptr ||
        transform->game_object_id_ != game_object_id_ ||
        transform->operation_ != operation_ ||
        transform->metadata_.target_scene_id != metadata_.target_scene_id ||
        !valid_transform_snapshot(transform->after_)) {
        return false;
    }
    after_ = transform->after_;
    metadata_.timestamp = transform->metadata_.timestamp;
    return true;
}

EditorCommandResult TransformCommand::apply(
    EditorCommandContext& context,
    const Transform& transform) const {
    if (!game_object_id_.valid())
        return EditorCommandResult::failed(
            "Transform target GameObjectId is invalid",
            EditorCommandError::TargetMissing);
    if (!valid_transform_snapshot(transform))
        return EditorCommandResult::failed("Transform snapshot contains a non-finite value");
    auto* resolver = dynamic_cast<ITransformCommandTargetResolver*>(
        context.target_resolver);
    if (resolver == nullptr)
        return EditorCommandResult::failed("Transform command resolver is unavailable");
    return resolver->apply_transform(game_object_id_, transform);
}

} // namespace sentwin::editor

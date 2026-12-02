#include "EditorTransformEditTransaction.h"

namespace sentwin::editor {

void EditorTransformEditTransaction::begin(
    const GameObjectId& game_object_id,
    const Transform& initial,
    TransformEditOperation operation) {
    active_ = game_object_id.valid();
    game_object_id_ = game_object_id;
    before_ = initial;
    after_ = initial;
    operation_ = operation;
}

void EditorTransformEditTransaction::update(const Transform& current) {
    if (active_) after_ = current;
}

std::optional<TransformEditTransactionResult>
EditorTransformEditTransaction::finish() {
    if (!active_) return std::nullopt;
    active_ = false;
    return TransformEditTransactionResult{
        game_object_id_, before_, after_, operation_};
}

void EditorTransformEditTransaction::cancel() {
    active_ = false;
    game_object_id_ = {};
}

} // namespace sentwin::editor

#include "../../src/editor/EditorTransformEditTransaction.h"

#include <iostream>

namespace {
bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}
} // namespace

int main() {
    using namespace sentwin::editor;
    bool passed = true;
    EditorTransformEditTransaction transaction;
    Transform before;
    Transform updated = before;
    updated.position = {3.0f, 4.0f, 5.0f};
    const GameObjectId object = GameObjectId::from_string("gizmo-object");

    transaction.begin(object, before, TransformEditOperation::Position);
    transaction.update(updated);
    const auto result = transaction.finish();
    passed &= require(
        result && result->game_object_id == object &&
        result->operation == TransformEditOperation::Position &&
        result->before.position == before.position &&
        result->after.position == updated.position,
        "Gizmo transaction did not preserve before/after Transform");
    passed &= require(
        !transaction.active() && !transaction.finish(),
        "Gizmo transaction committed more than once");

    transaction.begin(object, before, TransformEditOperation::Scale);
    transaction.cancel();
    passed &= require(
        !transaction.active() && !transaction.finish(),
        "Cancelled Gizmo transaction was committed");
    return passed ? 0 : 1;
}

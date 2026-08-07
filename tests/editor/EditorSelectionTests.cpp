#include "../../src/editor/EditorSelection.h"

#include <iostream>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

} // namespace

int main() {
    bool passed = true;
    EditorSelection selection;
    const GameObjectId cube = GameObjectId::from_string("cube-id");
    const GameObjectId model = GameObjectId::from_string("model-id");
    const GameObjectId camera = GameObjectId::from_string("camera-id");
    const GameObjectId light = GameObjectId::from_string("light-id");

    selection.select(cube);
    passed &= require(
        selection.size() == 1 &&
        selection.primary_id() == cube &&
        selection.contains(cube),
        "Single GameObject selection failed");

    selection.select(model, true);
    passed &= require(
        selection.size() == 2 &&
        selection.primary_id() == model &&
        selection.contains(cube) &&
        selection.contains(model),
        "Additive selection is not ready for multi-select");

    selection.select_model_node(model, 7);
    passed &= require(
        selection.size() == 1 &&
        selection.primary_id() == model &&
        selection.model_node() &&
        selection.model_node()->game_object_id == model &&
        selection.model_node()->node_index == 7,
        "ModelNode sub-selection failed");

    selection.remove(model);
    passed &= require(
        selection.empty() &&
        !selection.primary_id().valid() &&
        !selection.model_node(),
        "Removing a deleted GameObject left dangling selection state");

    selection.select(cube);
    selection.clear();
    passed &= require(
        selection.empty() && !selection.primary_id().valid(),
        "Selection clear failed");

    selection.select(cube);
    selection.select(model, true);
    selection.select_model_node(model, 3);
    selection.remove(model);
    passed &= require(
        selection.empty() && !selection.model_node() &&
        !selection.primary_id().valid(),
        "Deleting a ModelNode owner left a dangling sub-selection");

    selection.select(cube);
    selection.select(model, true);
    selection.remove(model);
    passed &= require(
        selection.size() == 1 && selection.primary_id() == cube &&
        selection.contains(cube) && !selection.contains(model),
        "Removing the primary GameObject did not select a valid survivor");

    selection.select_model_node(model, 9);
    selection.select(camera);
    passed &= require(
        selection.primary_id() == camera && !selection.model_node(),
        "Switching from a ModelNode to Camera kept stale sub-selection");
    selection.select(light);
    passed &= require(
        selection.primary_id() == light && !selection.model_node(),
        "Camera to Light Inspector selection switch failed");
    return passed ? 0 : 1;
}

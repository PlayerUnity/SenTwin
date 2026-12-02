#include "../../src/editor/ScenePickingPolicy.h"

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
    passed &= require(
        scene_picking_candidate_allowed({}),
        "Active visible runtime object was rejected by Picking");
    passed &= require(
        !scene_picking_candidate_allowed({false, false, false, true}),
        "Active=false object remained pickable");
    passed &= require(
        !scene_picking_candidate_allowed({true, true, false, true}),
        "Hidden object remained pickable");
    passed &= require(
        !scene_picking_candidate_allowed({true, false, true, true}),
        "RuntimeDetached object remained pickable");
    passed &= require(
        !scene_picking_candidate_allowed({true, false, false, false}),
        "Model without a ready runtime remained pickable");
    return passed ? 0 : 1;
}

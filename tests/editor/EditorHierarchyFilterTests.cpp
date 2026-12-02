#include "editor/EditorHierarchyFilter.h"
#include "scene/ModelInstance.h"

#include <iostream>
#include <vector>

namespace {
bool require(bool condition, const char* message) {
    if (!condition) std::cerr << "FAILED: " << message << '\n';
    return condition;
}
}

int main() {
    bool passed = true;
    passed &= require(
        sentwin::editor::hierarchy_name_matches(
            "Industrial Pump", "PUMP"),
        "Hierarchy search must be case insensitive");
    passed &= require(
        !sentwin::editor::hierarchy_name_matches(
            "Industrial Pump", "Valve"),
        "Hierarchy search returned an unrelated name");

    std::vector<ModelInstanceNode> nodes(500);
    nodes[0].name = "Factory";
    nodes[0].parent_index = sentwin::assets::kInvalidModelNodeIndex;
    nodes[0].children.reserve(nodes.size() - 1);
    for (uint32_t index = 1; index < nodes.size(); ++index) {
        nodes[index].name = "Part " + std::to_string(index);
        nodes[index].parent_index = 0;
        nodes[0].children.push_back(index);
    }
    nodes[321].name = "Main Valve";
    const auto visible =
        sentwin::editor::hierarchy_model_node_paths(nodes, "valve");
    passed &= require(
        visible.size() == 2 && visible.contains(0) &&
        visible.contains(321),
        "ModelNode search did not retain the necessary parent path");
    passed &= require(
        sentwin::editor::hierarchy_should_virtualize(
            500, false, false) &&
        !sentwin::editor::hierarchy_should_virtualize(
            500, true, false) &&
        !sentwin::editor::hierarchy_should_virtualize(
            500, false, true),
        "Large-node virtualization policy is invalid");
    return passed ? 0 : 1;
}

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
    using namespace sentwin::editor;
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

    std::vector<ModelInstanceNode> imported(5);
    imported[0].name = "Bracket_$AssimpFbx$_Translation";
    imported[0].children = {1};
    imported[1].name = "Bracket_$AssimpFbx$_RotationPivotInverse";
    imported[1].parent_index = 0;
    imported[1].children = {2};
    imported[2].name = "Bracket";
    imported[2].parent_index = 1;
    imported[2].children = {3, 4};
    imported[3].name = "Bracket_$AssimpFbx$_GeometricTranslationInverse";
    imported[3].parent_index = 2;
    imported[4].name = "Custom_$AssimpFbx$_Translation";
    imported[4].parent_index = 2;
    passed &= require(
        hierarchy_model_node_is_helper(imported, 0) &&
        hierarchy_model_node_is_helper(imported, 1) &&
        hierarchy_model_node_is_helper(imported, 3) &&
        !hierarchy_model_node_is_helper(imported, 2) &&
        !hierarchy_model_node_is_helper(imported, 4),
        "Only transform nodes anchored to their authored FBX node are hidden");
    passed &= require(
        hierarchy_model_node_paths(imported, "RotationPivotInverse").empty() &&
        hierarchy_model_node_paths(imported, "Custom").contains(4),
        "Search ignores internal helper names and matches real names with a similar suffix");
    imported[2].children.pop_back();
    passed &= require(
        !hierarchy_model_node_has_visible_children(imported, imported[2]) &&
        hierarchy_model_node_has_visible_children(imported, imported[0]),
        "Foldouts depend on visible descendants through the helper chain");

    imported.push_back({});
    imported[5].name = "RootNode";
    imported[5].parent_index = sentwin::assets::kInvalidModelNodeIndex;
    imported[5].children = {0};
    imported[0].parent_index = 5;
    imported[3].children = {4};
    imported[4].parent_index = 3;
    const auto part_path = hierarchy_model_node_paths(imported, "custom");
    passed &= require(hierarchy_model_display_root(imported, 5) == 2 &&
        part_path.contains(2) && part_path.contains(3) && part_path.contains(4),
        "The owner row stands in for a single FBX grouping root and search keeps its descendants");
    imported[2].meshes.resize(1);
    passed &= require(hierarchy_model_display_root(imported, 5) == 5,
        "Keep a source root group that has selectable geometry");
    imported[2].meshes.clear();
    imported[5].name = "Authored Root";
    passed &= require(hierarchy_model_display_root(imported, 5) == 5,
        "An authored outer group is not a synthetic FBX root");
    imported[5].name = "RootNode";
    imported[5].children.push_back(4);
    passed &= require(hierarchy_model_display_root(imported, 5) == 5,
        "Keep all source root branches when there is more than one");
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

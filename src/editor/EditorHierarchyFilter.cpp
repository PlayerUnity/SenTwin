#include "EditorHierarchyFilter.h"

#include "../scene/ModelInstance.h"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <optional>
#include <string>

namespace sentwin::editor {

namespace {

std::string lowercase(std::string_view value) {
    std::string result(value);
    std::transform(result.begin(), result.end(), result.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
    return result;
}

struct AssimpFbxTransform {
    std::string_view owner_name;
    bool geometric_inverse;
    bool operator==(const AssimpFbxTransform&) const = default;
};

std::optional<AssimpFbxTransform> assimp_fbx_transform(const ModelInstanceNode& node) {
    constexpr std::string_view marker = "_$AssimpFbx$_";
    constexpr std::string_view components[] = {
        "Translation", "RotationOffset", "RotationPivot", "PreRotation", "Rotation",
        "PostRotation", "RotationPivotInverse", "ScalingOffset", "ScalingPivot", "Scaling",
        "ScalingPivotInverse", "GeometricScaling", "GeometricRotation", "GeometricTranslation",
        "GeometricScalingInverse", "GeometricRotationInverse", "GeometricTranslationInverse",
    };
    const std::string_view name = node.name;
    const auto split = name.rfind(marker);
    if (split == name.npos || split == 0 || !node.meshes.empty()) return std::nullopt;
    const auto component = name.substr(split + marker.size());
    if (std::ranges::find(components, component) == std::end(components)) return std::nullopt;
    return AssimpFbxTransform{name.substr(0, split),
        component.starts_with("Geometric") && component.ends_with("Inverse")};
}

} // namespace

bool hierarchy_name_matches(
    std::string_view name,
    std::string_view query) {
    if (query.empty()) return true;
    return lowercase(name).find(lowercase(query)) != std::string::npos;
}

bool hierarchy_model_node_is_helper(std::span<const ModelInstanceNode> nodes, uint32_t index) {
    if (index >= nodes.size()) return false;
    const auto transform = assimp_fbx_transform(nodes[index]);
    if (!transform) return false;

    // Assimp places the forward transforms in a single-child chain ending at the
    // authored node. Geometric inverses are attached below that node instead.
    for (size_t step = 0; step < nodes.size(); ++step) {
        const auto& node = nodes[index];
        if (!transform->geometric_inverse && node.children.size() != 1) return false;
        index = transform->geometric_inverse ? node.parent_index : node.children.front();
        if (index >= nodes.size()) return false;
        if (nodes[index].name == transform->owner_name) return true;
        if (assimp_fbx_transform(nodes[index]) != transform) return false;
    }
    return false;
}

uint32_t hierarchy_model_display_root(std::span<const ModelInstanceNode> nodes, uint32_t root) {
    if (root >= nodes.size()) return root;
    const auto& source_root = nodes[root];
    if (source_root.name != "RootNode" || source_root.parent_index != sentwin::assets::kInvalidModelNodeIndex ||
        !source_root.meshes.empty() || source_root.children.size() != 1) return root;

    auto current = source_root.children.front();
    if (current >= nodes.size() || nodes[current].parent_index != root) return root;
    const auto transform = assimp_fbx_transform(nodes[current]);
    if (!transform || transform->geometric_inverse) return root;

    // The legacy owner supplies the root row for this FBX presentation.
    // Follow a single forward chain to its authored group without touching model data.
    for (size_t step = 0; step < nodes.size(); ++step) {
        const auto& node = nodes[current];
        if (node.name == transform->owner_name)
            return node.meshes.empty() && hierarchy_model_node_has_visible_children(nodes, node) ? current : root;
        if (assimp_fbx_transform(node) != transform || node.children.size() != 1) return root;
        const auto child = node.children.front();
        if (child >= nodes.size() || nodes[child].parent_index != current) return root;
        current = child;
    }
    return root;
}

bool hierarchy_model_node_has_visible_children(
    std::span<const ModelInstanceNode> nodes, const ModelInstanceNode& node) {
    return std::ranges::any_of(node.children, [&](uint32_t child) {
        return child < nodes.size() && (!hierarchy_model_node_is_helper(nodes, child) ||
            hierarchy_model_node_has_visible_children(nodes, nodes[child]));
    });
}

std::unordered_set<uint32_t> hierarchy_model_node_paths(
    std::span<const ModelInstanceNode> nodes,
    std::string_view query) {
    std::unordered_set<uint32_t> result;
    if (query.empty()) return result;
    for (uint32_t index = 0; index < nodes.size(); ++index) {
        if (!hierarchy_name_matches(nodes[index].name, query) ||
            hierarchy_model_node_is_helper(nodes, index)) continue;
        uint32_t current = index;
        while (current != sentwin::assets::kInvalidModelNodeIndex &&
               current < nodes.size() && result.insert(current).second) {
            current = nodes[current].parent_index;
        }
    }
    return result;
}

bool hierarchy_should_virtualize(
    size_t sibling_count,
    bool any_sibling_expanded,
    bool filter_active,
    size_t threshold) {
    return sibling_count >= threshold &&
        !any_sibling_expanded && !filter_active;
}

} // namespace sentwin::editor

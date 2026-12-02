#include "EditorHierarchyFilter.h"

#include "../scene/ModelInstance.h"

#include <algorithm>
#include <cctype>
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

} // namespace

bool hierarchy_name_matches(
    std::string_view name,
    std::string_view query) {
    if (query.empty()) return true;
    return lowercase(name).find(lowercase(query)) != std::string::npos;
}

std::unordered_set<uint32_t> hierarchy_model_node_paths(
    std::span<const ModelInstanceNode> nodes,
    std::string_view query) {
    std::unordered_set<uint32_t> result;
    if (query.empty()) return result;
    for (uint32_t index = 0; index < nodes.size(); ++index) {
        if (!hierarchy_name_matches(nodes[index].name, query)) continue;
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

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <unordered_set>

struct ModelInstanceNode;

namespace sentwin::editor {

bool hierarchy_name_matches(
    std::string_view name,
    std::string_view query);

bool hierarchy_model_node_is_helper(
    std::span<const ModelInstanceNode> nodes,
    uint32_t index);

uint32_t hierarchy_model_display_root(
    std::span<const ModelInstanceNode> nodes, uint32_t root);

bool hierarchy_model_node_has_visible_children(
    std::span<const ModelInstanceNode> nodes,
    const ModelInstanceNode& node);

std::unordered_set<uint32_t> hierarchy_model_node_paths(
    std::span<const ModelInstanceNode> nodes,
    std::string_view query);

bool hierarchy_should_virtualize(
    size_t sibling_count,
    bool any_sibling_expanded,
    bool filter_active,
    size_t threshold = 128);

} // namespace sentwin::editor

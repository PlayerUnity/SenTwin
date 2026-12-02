#include "ModelAsset.h"

#include <algorithm>
#include <functional>
#include <unordered_set>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) {
        *error = message;
    }
}

bool handles_are_valid_and_unique(
    const std::vector<AssetHandle>& handles,
    const char* collection_name,
    std::string* error) {
    std::unordered_set<std::string> uuids;
    for (const AssetHandle& handle : handles) {
        if (!handle.valid()) {
            set_error(error, std::string(collection_name) + " contains an empty AssetHandle");
            return false;
        }
        if (!uuids.insert(handle.uuid).second) {
            set_error(error, std::string(collection_name) + " contains duplicate uuid '" +
                handle.uuid + "'");
            return false;
        }
    }
    return true;
}

} // namespace

namespace sentwin::assets {

bool ModelAsset::validate(std::string* error) const {
    if (!handle.valid()) {
        set_error(error, "ModelAsset handle cannot be empty");
        return false;
    }
    if (name.empty()) {
        set_error(error, "ModelAsset name cannot be empty");
        return false;
    }
    if (nodes.empty()) {
        set_error(error, "ModelAsset must contain at least one ModelNode");
        return false;
    }
    if (!bounds.valid()) {
        set_error(error, "ModelAsset bounds are invalid");
        return false;
    }
    if (!handles_are_valid_and_unique(mesh_refs, "ModelAsset mesh_refs", error) ||
        !handles_are_valid_and_unique(material_refs, "ModelAsset material_refs", error) ||
        !handles_are_valid_and_unique(animation_refs, "ModelAsset animation_refs", error)) {
        return false;
    }

    for (const ModelNode& node : nodes) {
        if (node.name.empty()) {
            set_error(error, "ModelNode name cannot be empty");
            return false;
        }
        if (!handles_are_valid_and_unique(node.mesh_refs, "ModelNode mesh_refs", error)) {
            return false;
        }
        for (const AssetHandle& mesh_ref : node.mesh_refs) {
            const bool belongs_to_model = std::any_of(
                mesh_refs.begin(),
                mesh_refs.end(),
                [&](const AssetHandle& model_mesh_ref) {
                    return model_mesh_ref == mesh_ref;
                });
            if (!belongs_to_model) {
                set_error(error, "ModelNode references MeshAsset uuid '" + mesh_ref.uuid +
                    "' that is absent from ModelAsset mesh_refs");
                return false;
            }
        }
    }

    return validate_hierarchy(error);
}

bool ModelAsset::validate_hierarchy(std::string* error) const {
    if (root_node >= nodes.size()) {
        set_error(error, "ModelAsset root_node is outside the node array");
        return false;
    }
    if (nodes[root_node].parent_index != kInvalidModelNodeIndex) {
        set_error(error, "ModelAsset root node must not have a parent");
        return false;
    }

    std::vector<uint8_t> visit_state(nodes.size(), 0);
    std::function<bool(uint32_t)> visit = [&](uint32_t node_index) {
        if (node_index >= nodes.size()) {
            set_error(error, "ModelNode child index is outside the node array");
            return false;
        }
        if (visit_state[node_index] == 1) {
            set_error(error, "ModelAsset hierarchy contains a cycle");
            return false;
        }
        if (visit_state[node_index] == 2) {
            set_error(error, "ModelNode is referenced more than once in the hierarchy");
            return false;
        }

        visit_state[node_index] = 1;
        const ModelNode& node = nodes[node_index];
        std::unordered_set<uint32_t> child_indices;
        for (uint32_t child_index : node.children) {
            if (!child_indices.insert(child_index).second) {
                set_error(error, "ModelNode children contains a duplicate index");
                return false;
            }
            if (child_index >= nodes.size()) {
                set_error(error, "ModelNode child index is outside the node array");
                return false;
            }
            if (nodes[child_index].parent_index != node_index) {
                set_error(error, "ModelNode parent/child links are inconsistent");
                return false;
            }
            if (!visit(child_index)) {
                return false;
            }
        }
        visit_state[node_index] = 2;
        return true;
    };

    if (!visit(root_node)) {
        return false;
    }
    if (std::any_of(visit_state.begin(), visit_state.end(), [](uint8_t state) {
            return state != 2;
        })) {
        set_error(error, "ModelAsset contains nodes that are unreachable from root_node");
        return false;
    }
    return true;
}

void ModelAsset::recalculate_hierarchy_bounds() {
    if (root_node >= nodes.size()) {
        bounds.reset();
        return;
    }

    std::function<Aabb(uint32_t)> calculate = [&](uint32_t node_index) {
        ModelNode& node = nodes[node_index];
        Aabb result = node.local_bounds;
        for (uint32_t child_index : node.children) {
            if (child_index >= nodes.size()) {
                continue;
            }
            const Aabb child_bounds =
                calculate(child_index).transformed(nodes[child_index].local_transform);
            result.expand(child_bounds);
        }
        node.hierarchy_bounds = result;
        return result;
    };

    bounds = calculate(root_node).transformed(nodes[root_node].local_transform);
}

} // namespace sentwin::assets

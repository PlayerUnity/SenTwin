#include "PrefabInstantiationService.h"

#include <algorithm>
#include <functional>
#include <unordered_map>

namespace sentwin::scene {
namespace {
bool fail(std::string* error, std::string message) {
    if (error) *error = std::move(message);
    return false;
}
}

std::optional<PreparedPrefabInstance> PrefabInstantiationService::prepare(
    const PrefabData& prefab, const GameObjectId& parent_id,
    std::size_t sibling_index, const std::optional<Transform>& root_transform,
    std::string* error, const GameObjectId& existing_root) {
    const auto valid = validate_prefab_data(prefab);
    if (!valid.success()) { fail(error, valid.diagnostic); return std::nullopt; }
    PreparedPrefabInstance result;
    result.source_prefab = prefab;
    result.identity.prefab_asset_uuid = prefab.asset_uuid;
    std::unordered_map<std::string, GameObjectId> ids;
    for (const auto& node : prefab.nodes)
        ids.emplace(node.id.value, existing_root.valid() && node.id == prefab.root_node_id
            ? existing_root : GameObjectId::generate());
    result.identity.instance_root_id = ids.at(prefab.root_node_id.value);
    result.snapshot.root_id = result.identity.instance_root_id;
    result.snapshot.original_parent_id = parent_id;
    result.snapshot.original_sibling_index = sibling_index;
    const auto nested_owners = prefab_nested_owners(prefab);
    std::unordered_map<std::string, std::vector<const PrefabNodeData*>> children;
    for (const auto& node : prefab.nodes) {
        children[node.parent_id.value].push_back(&node);
        if (!nested_owners.contains(node.id.value))
            result.identity.nodes.push_back({node.id, ids.at(node.id.value)});
    }
    for (const auto& nested : prefab.nested_models) {
        const auto& root = ids.at(nested.occurrence.value);
        for (const auto& entry : nested.nodes) {
            const auto& id = ids.at(entry.outer_node.value);
            PrefabInstanceLink link{nested.source->asset_uuid, entry.source_node, root, false, 1,
                nested.source, entry.orphan};
            if (id == root) {
                link.generated_overrides = std::make_shared<GeneratedPrefabOverrides>(nested.overrides);
                link.outer_instance_root_id = result.identity.instance_root_id;
                link.outer_occurrence = nested.occurrence;
            }
            result.snapshot.generated_prefab_links.emplace(id, std::move(link));
        }
    }
    for (auto& [parent, values] : children)
        std::sort(values.begin(), values.end(), [](auto* a, auto* b) {
            return a->sibling_index < b->sibling_index;
        });
    std::function<GameObjectSubtreeNodeSnapshot(const PrefabNodeData&)> build =
        [&](const PrefabNodeData& source) {
            GameObjectSubtreeNodeSnapshot node;
            node.id = ids.at(source.id.value);
            node.parent_id = source.parent_id.valid() ? ids.at(source.parent_id.value) : parent_id;
            node.name = source.name; node.active = source.active;
            node.layer = source.layer; node.components = source.components;
            if (source.id == prefab.root_node_id && root_transform) {
                for (auto& component : node.components)
                    if (auto* transform = std::get_if<TransformSnapshot>(&component))
                        transform->local = *root_transform;
            }
            for (auto* child : children[source.id.value]) node.children.push_back(build(*child));
            return node;
        };
    result.snapshot.root = build(*std::find_if(prefab.nodes.begin(), prefab.nodes.end(),
        [&](const auto& node) { return node.id == prefab.root_node_id; }));
    for (const auto& reference : prefab.object_references) {
        std::function<GameObjectSubtreeNodeSnapshot*(GameObjectSubtreeNodeSnapshot&)> find =
            [&](GameObjectSubtreeNodeSnapshot& node) -> GameObjectSubtreeNodeSnapshot* {
                if (node.id == ids.at(reference.owner_node_id.value)) return &node;
                for (auto& child : node.children) if (auto* value = find(child)) return value;
                return nullptr;
            };
        auto* owner = find(result.snapshot.root);
        if (!owner) { fail(error, "Prefab reference owner is missing"); return std::nullopt; }
        for (auto& component : owner->components) {
            if (reference.component_type == ComponentType::UIButton)
                if (auto* button = std::get_if<UIButtonSnapshot>(&component))
                    button->data.target_graphic_id = ids.at(reference.target_node_id.value);
            auto* properties = std::get_if<BehaviorSnapshot>(&component)
                ? &std::get<BehaviorSnapshot>(component).serialized_properties
                : std::get_if<ScriptSnapshot>(&component)
                    ? &std::get<ScriptSnapshot>(component).serialized_properties : nullptr;
            if (!properties || component_type(component) != reference.component_type) continue;
            for (auto& property : *properties)
                if (property.property_id == reference.property_id)
                    property.value = ids.at(reference.target_node_id.value);
        }
    }
    const auto snapshot_valid = validate_snapshot(result.snapshot);
    if (!snapshot_valid.success) { fail(error, snapshot_valid.error); return std::nullopt; }
    return result;
}
} // namespace sentwin::scene

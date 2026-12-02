#include "PrefabDataBuilder.h"

#include "GameObjectSubtreeSnapshot.h"
#include "Scene.h"

#include <functional>
#include <unordered_set>

namespace sentwin::scene {
namespace {

PrefabDataBuildResult fail(PrefabDataBuildStatus status, std::string diagnostic) {
    PrefabDataBuildResult result;
    result.status = status;
    result.diagnostic = std::move(diagnostic);
    return result;
}

PrefabNodeId generate_node_id(std::unordered_set<std::string>& used) {
    PrefabNodeId result;
    do {
        result.value = "prefab-node-" + GameObjectId::generate().value();
    } while (!used.insert(result.value).second);
    return result;
}

std::vector<SerializedBehaviorProperty>* serialized_properties(
    ComponentSnapshot& snapshot) {
    if (auto* behavior = std::get_if<BehaviorSnapshot>(&snapshot))
        return &behavior->serialized_properties;
    if (auto* script = std::get_if<ScriptSnapshot>(&snapshot))
        return &script->serialized_properties;
    return nullptr;
}

} // namespace

PrefabDataBuildResult PrefabDataBuilder::build(
    const Scene& scene,
    const GameObjectId& root_id,
    AssetHandle prefab_asset_uuid) {
    if (scene.game_object(root_id) == nullptr)
        return fail(PrefabDataBuildStatus::TargetMissing,
            "Prefab source GameObject does not exist");
    if (!prefab_asset_uuid.valid())
        return fail(PrefabDataBuildStatus::InvalidAssetUuid,
            "Prefab AssetUuid is empty");

    std::string capture_error;
    auto snapshot = capture_subtree(scene, root_id, &capture_error);
    if (!snapshot) {
        const auto status = capture_error.find("unsupported component") != std::string::npos
            ? PrefabDataBuildStatus::UnsupportedComponent
            : PrefabDataBuildStatus::InvalidSubtree;
        return fail(status, std::move(capture_error));
    }

    PrefabData candidate;
    candidate.asset_uuid = std::move(prefab_asset_uuid);
    std::unordered_map<GameObjectId, PrefabNodeId> mapping;
    std::unordered_set<std::string> used_node_ids;
    std::function<void(const GameObjectSubtreeNodeSnapshot&)> assign_ids =
        [&](const GameObjectSubtreeNodeSnapshot& node) {
            mapping.emplace(node.id, generate_node_id(used_node_ids));
            for (const auto& child : node.children) assign_ids(child);
        };
    assign_ids(snapshot->root);
    candidate.root_node_id = mapping.at(snapshot->root_id);

    bool external_reference = false;
    std::string external_diagnostic;
    std::function<void(const GameObjectSubtreeNodeSnapshot&, const PrefabNodeId&, std::size_t)> append =
        [&](const GameObjectSubtreeNodeSnapshot& source,
            const PrefabNodeId& parent_id,
            std::size_t sibling_index) {
            if (external_reference) return;
            PrefabNodeData node;
            node.id = mapping.at(source.id);
            node.parent_id = parent_id;
            node.sibling_index = sibling_index;
            node.name = source.name;
            node.active = source.active;
            node.layer = source.layer;
            node.components = source.components;

            for (auto& component : node.components) {
                auto* properties = serialized_properties(component);
                if (!properties) continue;
                for (auto& property : *properties) {
                    auto* object_id = std::get_if<GameObjectId>(&property.value);
                    if (!object_id || !object_id->valid()) continue;
                    const auto target = mapping.find(*object_id);
                    if (target == mapping.end()) {
                        external_reference = true;
                        external_diagnostic = "Property '" + property.property_id +
                            "' references a GameObject outside the Prefab subtree";
                        return;
                    }
                    candidate.object_references.push_back({
                        node.id, component_type(component), property.property_id,
                        target->second});
                    property.value = GameObjectId{};
                }
            }

            candidate.nodes.push_back(std::move(node));
            for (std::size_t index = 0; index < source.children.size(); ++index)
                append(source.children[index], mapping.at(source.id), index);
        };
    append(snapshot->root, {}, 0);
    if (external_reference)
        return fail(PrefabDataBuildStatus::UnsupportedExternalReference,
            std::move(external_diagnostic));

    const auto validation = validate_prefab_data(candidate);
    if (!validation.success()) {
        return fail(validation.status == PrefabDataStatus::InvalidAssetUuid
                ? PrefabDataBuildStatus::InvalidAssetUuid
                : PrefabDataBuildStatus::InvalidPrefab,
            validation.diagnostic);
    }

    PrefabDataBuildResult result;
    result.status = PrefabDataBuildStatus::Success;
    result.data = std::move(candidate);
    result.game_object_to_prefab_node = std::move(mapping);
    return result;
}

} // namespace sentwin::scene

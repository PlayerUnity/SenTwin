#include "PrefabData.h"

#include <algorithm>
#include <cctype>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace sentwin::scene {
namespace {

PrefabDataResult fail(PrefabDataStatus status, std::string reason) {
    return {status, std::move(reason)};
}

bool valid_uuid(const std::string& value) {
    if (value.empty() || value.size() > 256) return false;
    return std::ranges::none_of(value, [](unsigned char c) {
        return std::iscntrl(c) || std::isspace(c) || c == '/' || c == '\\';
    });
}

const std::vector<SerializedBehaviorProperty>* properties(
    const ComponentSnapshot& snapshot) {
    if (const auto* behavior = std::get_if<BehaviorSnapshot>(&snapshot))
        return &behavior->serialized_properties;
    if (const auto* script = std::get_if<ScriptSnapshot>(&snapshot))
        return &script->serialized_properties;
    return nullptr;
}

} // namespace

std::unordered_map<std::string, std::string> prefab_nested_owners(const PrefabData& data) {
    std::unordered_map<std::string, std::string> owners;
    if (data.nested_models.empty()) return owners;
    std::unordered_map<std::string, std::vector<std::string>> children;
    for (const auto& node : data.nodes) children[node.parent_id.value].push_back(node.id.value);
    for (const auto& nested : data.nested_models) {
        std::vector<std::string> pending{nested.occurrence.value};
        while (!pending.empty()) {
            auto id = std::move(pending.back());
            pending.pop_back();
            if (!owners.emplace(id, nested.occurrence.value).second) continue;
            if (const auto it = children.find(id); it != children.end())
                pending.insert(pending.end(), it->second.begin(), it->second.end());
        }
    }
    return owners;
}

PrefabDataResult validate_prefab_data(const PrefabData& data) {
    if (data.version != (data.nested_models.empty() ? kPrefabDataVersion : kNestedPrefabDataVersion))
        return fail(PrefabDataStatus::InvalidVersion, "Unsupported Prefab version");
    if (!valid_uuid(data.asset_uuid.uuid))
        return fail(PrefabDataStatus::InvalidAssetUuid, "Invalid Prefab AssetUuid");
    if (!data.root_node_id.valid() || data.nodes.empty())
        return fail(PrefabDataStatus::InvalidNodeId, "Missing Prefab root node");

    std::unordered_map<std::string, const PrefabNodeData*> by_id;
    for (const auto& node : data.nodes) {
        if (node.layer > 31)
            return fail(PrefabDataStatus::InvalidComponent,
                "Prefab node contains an invalid GameObject layer");
        if (!valid_uuid(node.id.value))
            return fail(PrefabDataStatus::InvalidNodeId, "Invalid PrefabNodeId");
        if (!by_id.emplace(node.id.value, &node).second)
            return fail(PrefabDataStatus::DuplicateNodeId,
                "Duplicate PrefabNodeId: " + node.id.value);
        std::unordered_set<ComponentType> types;
        bool has_transform = false;
        for (const auto& component : node.components) {
            const auto checked = validate_component_snapshot(component);
            if (!checked.success || !types.insert(component_type(component)).second)
                return fail(PrefabDataStatus::InvalidComponent,
                    checked.success ? "Duplicate Component type" : checked.error);
            has_transform |= component_type(component) == ComponentType::Transform;
            if (const auto* mesh = std::get_if<MeshRendererSnapshot>(&component)) {
                if ((!mesh->mesh_ref.uuid.empty() &&
                        !valid_uuid(mesh->mesh_ref.uuid)) ||
                    (!mesh->material_ref.uuid.empty() &&
                        !valid_uuid(mesh->material_ref.uuid)))
                    return fail(PrefabDataStatus::InvalidAssetUuid,
                        "Invalid Mesh/Material UUID");
            } else if (const auto* model = std::get_if<ModelSnapshot>(&component)) {
                if (!model->model_ref.uuid.empty() &&
                    !valid_uuid(model->model_ref.uuid))
                    return fail(PrefabDataStatus::InvalidAssetUuid,
                        "Invalid Model UUID");
                for(const auto& [slot,uuid]:model->material_overrides)
                    if(!slot.starts_with("model-slot-v1 ")||!valid_uuid(uuid))
                        return fail(PrefabDataStatus::InvalidAssetUuid,"Invalid Model material override");
            }
            if (const auto* values = properties(component)) {
                for (const auto& property : *values) {
                    if (const auto* object = std::get_if<GameObjectId>(&property.value);
                        object && object->valid())
                        return fail(PrefabDataStatus::InvalidReference,
                            "Prefab property contains a Scene GameObjectId");
                    if (const auto* asset = std::get_if<BehaviorAssetUuid>(
                            &property.value); asset && !asset->value.empty() &&
                        !valid_uuid(asset->value))
                        return fail(PrefabDataStatus::InvalidAssetUuid,
                            "Invalid Behavior asset UUID");
                }
            }
            if (const auto* script = std::get_if<ScriptSnapshot>(&component);
                script && !script->script_asset_uuid.empty() &&
                !valid_uuid(script->script_asset_uuid))
                return fail(PrefabDataStatus::InvalidAssetUuid,
                    "Invalid Script asset UUID");
            if (data.version == kNestedPrefabDataVersion)
                if (const auto* button = std::get_if<UIButtonSnapshot>(&component); button && button->data.target_graphic_id.valid())
                    return fail(PrefabDataStatus::InvalidReference, "Prefab UI Button contains a Scene GameObjectId");
        }
        if (!has_transform)
            return fail(PrefabDataStatus::InvalidComponent,
                "Prefab node is missing Transform");
        if (types.contains(ComponentType::BoxCollider) &&
            types.contains(ComponentType::SphereCollider))
            return fail(PrefabDataStatus::InvalidComponent,
                "Prefab node contains conflicting Collider shapes");
        if (types.contains(ComponentType::UIImage) &&
            !types.contains(ComponentType::UIRect))
            return fail(PrefabDataStatus::InvalidComponent,
                "Prefab UI Image requires a UI Rect");
        if (types.contains(ComponentType::UIText) &&
            !types.contains(ComponentType::UIRect))
            return fail(PrefabDataStatus::InvalidComponent,
                "Prefab UI Text requires a UI Rect");
        if (types.contains(ComponentType::UIButton) &&
            (!types.contains(ComponentType::UIRect) ||
             !types.contains(ComponentType::UIImage)))
            return fail(PrefabDataStatus::InvalidComponent,
                "Prefab UI Button requires UI Rect and UI Image");
    }

    std::unordered_map<std::string, std::vector<std::size_t>> siblings;
    std::size_t root_count = 0;
    for (const auto& node : data.nodes) {
        if (!node.parent_id.valid()) {
            ++root_count;
            if (node.id != data.root_node_id || node.sibling_index != 0)
                return fail(PrefabDataStatus::InvalidHierarchy,
                    "Prefab root identity or index is invalid");
        } else {
            if (!by_id.contains(node.parent_id.value))
                return fail(PrefabDataStatus::InvalidHierarchy,
                    "Prefab parent node is missing");
            siblings[node.parent_id.value].push_back(node.sibling_index);
        }
        std::unordered_set<std::string> visited;
        const PrefabNodeData* current = &node;
        while (current->parent_id.valid()) {
            if (!visited.insert(current->id.value).second)
                return fail(PrefabDataStatus::InvalidHierarchy,
                    "Prefab hierarchy contains a cycle");
            current = by_id.at(current->parent_id.value);
        }
        if (current->id != data.root_node_id)
            return fail(PrefabDataStatus::InvalidHierarchy,
                "Prefab node is disconnected from root");
    }
    if (root_count != 1)
        return fail(PrefabDataStatus::InvalidHierarchy,
            "Prefab must contain exactly one root");
    for (auto& [parent, indices] : siblings) {
        (void)parent;
        std::ranges::sort(indices);
        for (std::size_t index = 0; index < indices.size(); ++index)
            if (indices[index] != index)
                return fail(PrefabDataStatus::InvalidHierarchy,
                    "Prefab sibling indices must be contiguous");
    }

    const auto owners = prefab_nested_owners(data);
    std::unordered_set<std::string> occurrences;
    for (const auto& nested : data.nested_models) {
        const auto& id = nested.occurrence.value;
        const auto* binding = nested.source ? model_prefab_binding(*nested.source) : nullptr;
        if (!binding || !nested.source->nested_models.empty() || model_prefab_has_skin(*nested.source) ||
            nested.source->asset_uuid == data.asset_uuid || binding->prefab == data.asset_uuid ||
            !by_id.contains(id) || nested.occurrence == data.root_node_id ||
            !occurrences.insert(id).second || owners.contains(by_id.at(id)->parent_id.value) ||
            !validate_prefab_data(*nested.source).success())
            return fail(PrefabDataStatus::InvalidInstance,
                "Nested occurrence requires a distinct static Model Prefab or Model Variant at depth one");
        std::unordered_map<std::string, const PrefabNodeData*> template_nodes;
        for (const auto& node : nested.source->nodes) template_nodes.emplace(node.id.value, &node);
        std::unordered_map<std::string, std::string> mapped;
        std::unordered_set<std::string> outer_nodes;
        for (const auto& entry : nested.nodes) {
            if (!owners.contains(entry.outer_node.value) || owners.at(entry.outer_node.value) != id ||
                !valid_uuid(entry.source_node.value) ||
                !outer_nodes.insert(entry.outer_node.value).second ||
                !mapped.emplace(entry.source_node.value, entry.outer_node.value).second ||
                template_nodes.contains(entry.source_node.value) == entry.orphan)
                return fail(PrefabDataStatus::InvalidInstance, "Invalid nested Prefab node mapping at " + id);
            for (const auto& component : by_id.at(entry.outer_node.value)->components) {
                const auto* mesh = std::get_if<MeshRendererSnapshot>(&component);
                if (!mesh || !mesh->embedded_model) continue;
                const auto& actual = *mesh->embedded_model;
                if (actual.model != binding->model || actual.prefab != binding->prefab)
                    return fail(PrefabDataStatus::InvalidInstance, "Nested Prefab references another model's geometry");
                if (entry.orphan) continue;
                const auto& components = template_nodes.at(entry.source_node.value)->components;
                const auto renderer = std::ranges::find_if(components, [](const auto& entry) {
                    return std::holds_alternative<MeshRendererSnapshot>(entry);
                });
                if (renderer == components.end()) {
                    if (actual.generation == binding->generation)
                        return fail(PrefabDataStatus::InvalidInstance, "Unexpected nested embedded renderer");
                } else {
                    const auto& expected = std::get<MeshRendererSnapshot>(*renderer).embedded_model;
                    if (!expected || expected->generation != actual.generation || expected->slots != actual.slots)
                        return fail(PrefabDataStatus::InvalidInstance, "Nested Prefab mesh or slot mapping differs from its baseline");
                }
            }
        }
        const auto& source_root = nested.source->root_node_id.value;
        if (!mapped.contains(source_root) || mapped.at(source_root) != id ||
            nested.overrides.removed_nodes.contains(source_root))
            return fail(PrefabDataStatus::InvalidInstance, "Invalid nested Prefab root mapping at " + id);
        for (const auto& [source, node] : template_nodes) {
            bool suppressed = false;
            for (auto* current = node; current; current = current->parent_id.valid()
                ? template_nodes.at(current->parent_id.value) : nullptr)
                suppressed |= nested.overrides.removed_nodes.contains(current->id.value);
            if (mapped.contains(source) == suppressed ||
                (!suppressed && source != source_root && (!mapped.contains(node->parent_id.value) ||
                    by_id.at(mapped.at(source))->parent_id.value != mapped.at(node->parent_id.value))))
                return fail(PrefabDataStatus::InvalidInstance, "Nested Prefab mapping disagrees with its source tree");
        }
    }
    const auto boundary = [&](const PrefabNodeId& node) -> std::string_view {
        const auto row = owners.find(node.value);
        return row == owners.end() ? std::string_view{} : row->second;
    };
    std::set<std::tuple<std::string, ComponentType, std::string>> slots;
    for (const auto& reference : data.object_references) {
        const bool graphic = data.version == kNestedPrefabDataVersion &&
            reference.component_type == ComponentType::UIButton && reference.property_id == "target_graphic_id";
        if (!by_id.contains(reference.owner_node_id.value) ||
            !by_id.contains(reference.target_node_id.value) ||
            reference.property_id.empty() ||
            (reference.component_type != ComponentType::Behavior &&
             reference.component_type != ComponentType::Script && !graphic))
            return fail(PrefabDataStatus::InvalidReference,
                "Invalid prefab-local GameObject reference");
        if (boundary(reference.owner_node_id) != boundary(reference.target_node_id))
            return fail(PrefabDataStatus::InvalidReference, "A GameObject reference crosses a nested Prefab boundary");
        if (!slots.emplace(reference.owner_node_id.value,
                reference.component_type, reference.property_id).second)
            return fail(PrefabDataStatus::InvalidReference,
                "Duplicate prefab-local reference slot");
        bool found = false;
        for (const auto& component : by_id.at(reference.owner_node_id.value)->components) {
            if (component_type(component) != reference.component_type) continue;
            if (graphic) { found = true; continue; }
            if (const auto* values = properties(component))
                for (const auto& property : *values)
                    if (property.property_id == reference.property_id &&
                        std::holds_alternative<GameObjectId>(property.value))
                        found = true;
        }
        if (!found)
            return fail(PrefabDataStatus::InvalidReference,
                "Reference slot has no GameObject-valued property");
    }
    return {};
}

PrefabDataResult validate_prefab_instance_identity(
    const PrefabData& data, const PrefabInstanceIdentity& identity) {
    if (auto result = validate_prefab_data(data); !result.success()) return result;
    if (identity.prefab_asset_uuid != data.asset_uuid ||
        !identity.instance_root_id.valid() ||
        identity.nodes.size() != data.nodes.size() - prefab_nested_owners(data).size())
        return fail(PrefabDataStatus::InvalidInstance,
            "Prefab instance asset/root or mapping count is invalid");
    std::unordered_set<std::string> template_ids;
    std::unordered_set<GameObjectId> scene_ids;
    for (const auto& link : identity.nodes) {
        if (!link.game_object_id.valid() ||
            !template_ids.insert(link.prefab_node_id.value).second ||
            !scene_ids.insert(link.game_object_id).second)
            return fail(PrefabDataStatus::InvalidInstance,
                "Invalid or duplicate instance node mapping");
    }
    const auto owners = prefab_nested_owners(data);
    for (const auto& node : data.nodes) {
        if (template_ids.contains(node.id.value) == owners.contains(node.id.value))
            return fail(PrefabDataStatus::InvalidInstance,
                "Instance is missing a PrefabNodeId mapping");
    }
    const auto root = std::ranges::find_if(identity.nodes, [&](const auto& link) {
        return link.prefab_node_id == data.root_node_id;
    });
    if (root == identity.nodes.end() ||
        root->game_object_id != identity.instance_root_id)
        return fail(PrefabDataStatus::InvalidInstance,
            "Instance root does not match the Prefab root mapping");
    return {};
}

std::size_t estimate_prefab_data_bytes(const PrefabData& data) noexcept {
    std::size_t bytes = sizeof(data) + data.asset_uuid.uuid.capacity() +
        data.root_node_id.value.capacity() +
        data.nodes.capacity() * sizeof(PrefabNodeData) +
        data.object_references.capacity() * sizeof(PrefabObjectReference);
    for (const auto& node : data.nodes) {
        bytes += node.id.value.capacity() + node.parent_id.value.capacity() +
            node.name.capacity() +
            node.components.capacity() * sizeof(ComponentSnapshot);
        for (const auto& component : node.components)
            bytes += estimate_memory_bytes(component) - sizeof(ComponentSnapshot);
    }
    for (const auto& reference : data.object_references)
        bytes += reference.owner_node_id.value.capacity() +
            reference.target_node_id.value.capacity() +
            reference.property_id.capacity();
    for (const auto& nested : data.nested_models) {
        bytes += sizeof(nested) + nested.occurrence.value.capacity();
        for (const auto& entry : nested.nodes)
            bytes += sizeof(entry) + entry.outer_node.value.capacity() + entry.source_node.value.capacity();
        if (nested.source && nested.source->version == kPrefabDataVersion && nested.source->nested_models.empty())
            bytes += estimate_prefab_data_bytes(*nested.source);
    }
    return bytes;
}

} // namespace sentwin::scene

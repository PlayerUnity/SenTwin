#include "PrefabInstanceSyncService.h"
#include "Scene.h"
#include "GameObject.h"
#include "ComponentSnapshot.h"

#include <algorithm>
#include <cmath>
#include <type_traits>
#include <unordered_map>

namespace sentwin::scene {
namespace {
const PrefabNodeData* node(const PrefabData& data, const std::string& id) {
    const auto found = std::find_if(data.nodes.begin(), data.nodes.end(),
        [&](const auto& value) { return value.id.value == id; });
    return found == data.nodes.end() ? nullptr : &*found;
}
const ComponentSnapshot* component(const PrefabNodeData& value, ComponentType type) {
    const auto found = std::find_if(value.components.begin(), value.components.end(),
        [&](const auto& item) { return component_type(item) == type; });
    return found == value.components.end() ? nullptr : &*found;
}
bool same_component(const ComponentSnapshot& a, const ComponentSnapshot& b) {
    if (component_type(a) != component_type(b)) return false;
    // Clone validation already has exact typed comparison, including resource UUIDs.
    GameObjectSubtreeSnapshot source, clone;
    source.root_id = GameObjectId::from_string("source"); source.root.id = source.root_id;
    clone.root_id = GameObjectId::from_string("clone"); clone.root.id = clone.root_id;
    source.root.components = {a}; clone.root.components = {b};
    GameObjectIdRemap remap{{source.root_id, clone.root_id}};
    return validate_cloned_snapshot(source, clone, remap).success;
}

bool behavior_value_equal(const BehaviorPropertyValue& lhs,
                          const BehaviorPropertyValue& rhs) {
    if (lhs.index() != rhs.index()) return false;
    return std::visit([](const auto& a, const auto& b) {
        using A = std::decay_t<decltype(a)>;
        using B = std::decay_t<decltype(b)>;
        if constexpr (!std::is_same_v<A, B>) return false;
        else if constexpr (std::is_same_v<A, float>) return std::abs(a - b) <= 1.0e-5f;
        else if constexpr (std::is_same_v<A, glm::vec2> || std::is_same_v<A, glm::vec3>)
            return glm::all(glm::lessThanEqual(glm::abs(a - b), A(1.0e-5f)));
        else return a == b;
    }, lhs, rhs);
}

ComponentSnapshot merge_component_properties(const ComponentSnapshot& current,
                                             const ComponentSnapshot& baseline,
                                             const ComponentSnapshot& updated,
                                             bool preserve_transform) {
    const ComponentType type = component_type(updated);
    if (type == ComponentType::Transform)
        return preserve_transform ? current : updated;
    if (type == ComponentType::Camera) {
        auto result = std::get<CameraSnapshot>(updated);
        const auto& now = std::get<CameraSnapshot>(current);
        const auto& old = std::get<CameraSnapshot>(baseline);
        if (now.field_of_view_degrees != old.field_of_view_degrees) result.field_of_view_degrees = now.field_of_view_degrees;
        if (now.near_plane != old.near_plane) result.near_plane = now.near_plane;
        if (now.far_plane != old.far_plane) result.far_plane = now.far_plane;
        return result;
    }
    if (type == ComponentType::DirectionalLight) {
        auto result = std::get<DirectionalLightSnapshot>(updated);
        const auto& now = std::get<DirectionalLightSnapshot>(current);
        const auto& old = std::get<DirectionalLightSnapshot>(baseline);
        if (!glm::all(glm::equal(now.color, old.color))) result.color = now.color;
        if (now.intensity != old.intensity) result.intensity = now.intensity;
        if (now.cast_shadows != old.cast_shadows) result.cast_shadows = now.cast_shadows;
        if (now.shadow_strength != old.shadow_strength) result.shadow_strength = now.shadow_strength;
        if (now.shadow_bias != old.shadow_bias) result.shadow_bias = now.shadow_bias;
        if (now.shadow_normal_bias != old.shadow_normal_bias) result.shadow_normal_bias = now.shadow_normal_bias;
        if (now.shadow_distance != old.shadow_distance) result.shadow_distance = now.shadow_distance;
        if (now.shadow_resolution != old.shadow_resolution) result.shadow_resolution = now.shadow_resolution;
        return result;
    }
    if (type == ComponentType::PointLight) {
        auto result = std::get<PointLightSnapshot>(updated);
        const auto& now = std::get<PointLightSnapshot>(current).data;
        const auto& old = std::get<PointLightSnapshot>(baseline).data;
        if (now.color != old.color) result.data.color = now.color;
        if (now.intensity != old.intensity) result.data.intensity = now.intensity;
        if (now.range != old.range) result.data.range = now.range;
        result.data.shadow=merge_local_shadow_overrides(result.data.shadow,now.shadow,old.shadow);
        return result;
    }
    if (type == ComponentType::SpotLight) {
        auto result = std::get<SpotLightSnapshot>(updated);
        const auto& now = std::get<SpotLightSnapshot>(current).data;
        const auto& old = std::get<SpotLightSnapshot>(baseline).data;
        if (now.color != old.color) result.data.color = now.color;
        if (now.intensity != old.intensity) result.data.intensity = now.intensity;
        if (now.range != old.range) result.data.range = now.range;
        result.data.shadow=merge_local_shadow_overrides(result.data.shadow,now.shadow,old.shadow);
        if (now.inner_spot_angle != old.inner_spot_angle || now.outer_spot_angle != old.outer_spot_angle) {
            result.data.inner_spot_angle = now.inner_spot_angle;
            result.data.outer_spot_angle = now.outer_spot_angle;
        }
        return result;
    }
    if (type == ComponentType::Model) {
        auto result = std::get<ModelSnapshot>(updated);
        const auto& now = std::get<ModelSnapshot>(current);
        const auto& old = std::get<ModelSnapshot>(baseline);
        if (now.model_ref.uuid != old.model_ref.uuid) result.model_ref = now.model_ref;
        // Merge per stable slot; removals are explicit inheritance overrides.
        for(const auto& [slot,uuid]:old.material_overrides)
            if(!now.material_overrides.contains(slot))result.material_overrides.erase(slot);
        for(const auto& [slot,uuid]:now.material_overrides) {
            const auto found=old.material_overrides.find(slot);
            if(found==old.material_overrides.end()||found->second!=uuid)result.material_overrides[slot]=uuid;
        }
        return result;
    }
    if (type == ComponentType::MeshRenderer) {
        auto result = std::get<MeshRendererSnapshot>(updated);
        const auto& now = std::get<MeshRendererSnapshot>(current);
        const auto& old = std::get<MeshRendererSnapshot>(baseline);
        if (now.mesh_ref.uuid != old.mesh_ref.uuid) result.mesh_ref = now.mesh_ref;
        if (now.material_ref.uuid != old.material_ref.uuid) result.material_ref = now.material_ref;
        return result;
    }
    if (type == ComponentType::Behavior) {
        auto result = std::get<BehaviorSnapshot>(updated);
        const auto& now = std::get<BehaviorSnapshot>(current);
        const auto& old = std::get<BehaviorSnapshot>(baseline);
        if (now.enabled != old.enabled) result.enabled = now.enabled;
        for (auto& property : result.serialized_properties) {
            const auto current_property = std::find_if(now.serialized_properties.begin(),
                now.serialized_properties.end(), [&](const auto& value) {
                    return value.property_id == property.property_id;
                });
            const auto old_property = std::find_if(old.serialized_properties.begin(),
                old.serialized_properties.end(), [&](const auto& value) {
                    return value.property_id == property.property_id;
                });
            if (current_property != now.serialized_properties.end() &&
                old_property != old.serialized_properties.end() &&
                !behavior_value_equal(current_property->value, old_property->value))
                property.value = current_property->value;
        }
        return result;
    }
    return updated;
}
}

PrefabSyncResult PrefabInstanceSyncService::synchronize(
    Scene& scene, const PrefabData& updated, std::uint64_t generation) {
    PrefabSyncResult result;
    const auto valid = validate_prefab_data(updated);
    if (!valid.success()) { result.status = PrefabSyncStatus::InvalidData; return result; }
    const auto roots = scene.prefab_instance_roots(updated.asset_uuid.uuid);
    if (roots.empty()) { result.status = PrefabSyncStatus::NoChange; return result; }
    for (const auto& root : roots) {
        const auto* root_link = scene.prefab_instance_link(root);
        if (!root_link || !root_link->source_prefab) {
            result.conflicts.push_back({root, {}, "Instance has no Prefab source baseline"}); continue;
        }
        if (generation <= root_link->source_generation) {
            result.status = PrefabSyncStatus::AsyncResultExpired; return result;
        }
        const PrefabData& baseline = *root_link->source_prefab;
        std::unordered_map<std::string, GameObjectId> mapping;
        for (const auto& object : scene.game_objects()) {
            if (!object) continue;
            const auto* link = scene.prefab_instance_link(object->id());
            if (link && link->instance_root_id == root) mapping[link->prefab_node_id.value] = object->id();
        }
        bool structural = baseline.nodes.size() != updated.nodes.size() || mapping.size() != updated.nodes.size();
        for (const auto& next : updated.nodes) {
            const auto* old = node(baseline, next.id.value);
            if (!old || !mapping.contains(next.id.value) || old->parent_id != next.parent_id ||
                old->components.size() != next.components.size()) structural = true;
            if (old) for (const auto& c : next.components)
                if (!component(*old, component_type(c))) structural = true;
        }
        if (structural) {
            result.conflicts.push_back({root, {},
                "Prefab node/component structure changed; instance was preserved"});
            continue;
        }
        PrefabInstanceIdentity identity{updated.asset_uuid, root, {}};
        for (const auto& next : updated.nodes) {
            const auto* old = node(baseline, next.id.value);
            GameObject* object = scene.game_object(mapping.at(next.id.value));
            identity.nodes.push_back({next.id, object->id()});
            if (object->name() == old->name && object->name() != next.name) {
                object->set_name(next.name); ++result.fields_updated;
            }
            if (object->active() == old->active && object->active() != next.active) {
                object->set_active(next.active); ++result.fields_updated;
            }
            if (object->layer() == old->layer && object->layer() != next.layer) {
                object->set_layer(next.layer); ++result.fields_updated;
            }
            for (const auto& next_component : next.components) {
                const auto type = component_type(next_component);
                const auto* old_component = component(*old, type);
                Component* live = object->component(type);
                std::string capture_error;
                auto current = live ? capture_component_snapshot(*live, &capture_error) : std::nullopt;
                if (current) {
                    const auto merged = merge_component_properties(*current, *old_component,
                        next_component, type == ComponentType::Transform && object->id() == root);
                    if (same_component(*current, merged)) continue;
                    const auto restored = restore_component_snapshot(*live, merged);
                    if (restored.success) {
                        scene.notify_component_changed(object->id(), type,
                            type == ComponentType::PointLight || type == ComponentType::SpotLight ?
                            (ComponentPropertyChangeImpact::SceneOnly | ComponentPropertyChangeImpact::LocalLighting) :
                            (ComponentPropertyChangeImpact::SceneOnly |
                            ComponentPropertyChangeImpact::RenderData |
                            ComponentPropertyChangeImpact::RenderProxy |
                            ComponentPropertyChangeImpact::Bounds |
                            ComponentPropertyChangeImpact::Picking |
                            ComponentPropertyChangeImpact::Visibility));
                        ++result.fields_updated;
                    }
                }
            }
        }
        scene.notify_game_object_changed(root);
        scene.attach_prefab_instance(identity, false,
            std::make_shared<PrefabData>(updated), generation);
        ++result.instances_updated;
    }
    if (!result.conflicts.empty()) result.status = PrefabSyncStatus::StructuralConflict;
    else result.status = result.instances_updated ? PrefabSyncStatus::Success : PrefabSyncStatus::NoChange;
    return result;
}
} // namespace sentwin::scene

#include "GameObjectSubtreeSnapshot.h"

#include <glm/common.hpp>

#include <algorithm>
#include <type_traits>
#include <unordered_set>

namespace sentwin::scene {
namespace {

void collect_ids(const GameObjectSubtreeNodeSnapshot& node,
                 std::vector<GameObjectId>& ids) {
    ids.push_back(node.id);
    for (const auto& child : node.children) collect_ids(child, ids);
}

bool has_skinned_renderer(const GameObjectSubtreeNodeSnapshot& node) {
    for (const auto& component : node.components)
        if (const auto* mesh = std::get_if<MeshRendererSnapshot>(&component);
            mesh && mesh->embedded_model && mesh->embedded_model->skeleton.valid())
            return true;
    return std::ranges::any_of(node.children, has_skinned_renderer);
}

SnapshotResult validate_node(
    const GameObjectSubtreeNodeSnapshot& node,
    const GameObjectId& expected_parent,
    std::unordered_set<GameObjectId>& ids) {
    if (!node.id.valid())
        return SnapshotResult::failed(
            "Snapshot contains an invalid GameObjectId");
    if (!ids.insert(node.id).second)
        return SnapshotResult::failed(
            "Snapshot contains duplicate GameObjectIds");
    if (node.parent_id != expected_parent)
        return SnapshotResult::failed(
            "Snapshot parent/child relationship is inconsistent");
    if (node.name.empty())
        return SnapshotResult::failed(
            "Snapshot contains an empty GameObject name");
    if (node.layer > 31)
        return SnapshotResult::failed("Snapshot contains an invalid GameObject layer");
    std::unordered_set<std::size_t> component_types;
    for (const ComponentSnapshot& component : node.components) {
        if (!component_types.insert(component.index()).second)
            return SnapshotResult::failed(
                "Snapshot contains duplicate component types");
        auto component_validation = validate_component_snapshot(component);
        if (!component_validation.success)
            return SnapshotResult::failed(component_validation.error);
    }
    if (component_types.contains(ComponentSnapshot{BoxColliderSnapshot{}}.index()) &&
        component_types.contains(ComponentSnapshot{SphereColliderSnapshot{}}.index()))
        return SnapshotResult::failed("Snapshot contains conflicting Collider shapes");
    for (const auto& child : node.children) {
        auto result = validate_node(child, node.id, ids);
        if (!result.success) return result;
    }
    return SnapshotResult::ok();
}

SnapshotResult remap_node(
    GameObjectSubtreeNodeSnapshot& node, const GameObjectIdRemap& remap,
    const std::unordered_set<GameObjectId>& internal_ids) {
    const auto id = remap.find(node.id);
    if (id == remap.end() || !id->second.valid())
        return SnapshotResult::failed(
            "Clone mapping is missing a valid GameObjectId");
    node.id = id->second;
    if (internal_ids.contains(node.parent_id)) {
        const auto parent = remap.find(node.parent_id);
        if (parent == remap.end() || !parent->second.valid())
            return SnapshotResult::failed(
                "Clone mapping is missing an internal parent GameObjectId");
        node.parent_id = parent->second;
    }
    for (ComponentSnapshot& component : node.components) {
        auto* behavior = std::get_if<BehaviorSnapshot>(&component);
        if (!behavior) continue;
        for (SerializedBehaviorProperty& property :
             behavior->serialized_properties) {
            auto* reference = std::get_if<GameObjectId>(&property.value);
            if (!reference || !internal_ids.contains(*reference)) continue;
            const auto mapped = remap.find(*reference);
            if (mapped == remap.end() || !mapped->second.valid())
                return SnapshotResult::failed(
                    "Clone mapping is missing an internal Behavior GameObjectId");
            *reference = mapped->second;
        }
    }
    for (auto& child : node.children) {
        auto result = remap_node(child, remap, internal_ids);
        if (!result.success) return result;
    }
    return SnapshotResult::ok();
}

bool same_transform(const Transform& left, const Transform& right) {
    return glm::all(glm::equal(left.position, right.position)) &&
        glm::all(glm::equal(left.rotation, right.rotation)) &&
        glm::all(glm::equal(left.scale, right.scale));
}

bool same_component(
    const ComponentSnapshot& left, const ComponentSnapshot& right,
    const GameObjectIdRemap& remap) {
    if (left.index() != right.index()) return false;
    return std::visit([&](const auto& left_value) {
        using T = std::decay_t<decltype(left_value)>;
        const T* right_value = std::get_if<T>(&right);
        if (right_value == nullptr) return false;
        if constexpr (std::is_same_v<T, TransformSnapshot>) {
            return same_transform(left_value.local, right_value->local);
        } else if constexpr (std::is_same_v<T, MeshRendererSnapshot>) {
            return left_value.mesh_ref == right_value->mesh_ref &&
                left_value.material_ref == right_value->material_ref &&
                glm::all(glm::equal(left_value.material.base_color,
                                    right_value->material.base_color)) &&
                left_value.material.roughness == right_value->material.roughness &&
                left_value.material.metallic == right_value->material.metallic &&
                left_value.material.texture_slot == right_value->material.texture_slot;
        } else if constexpr (std::is_same_v<T, ModelSnapshot>) {
            return left_value.model_ref == right_value->model_ref &&
                left_value.material_overrides == right_value->material_overrides;
        } else if constexpr (std::is_same_v<T, CameraSnapshot>) {
            return left_value.field_of_view_degrees == right_value->field_of_view_degrees &&
                left_value.near_plane == right_value->near_plane &&
                left_value.far_plane == right_value->far_plane;
        } else if constexpr (std::is_same_v<T, DirectionalLightSnapshot>) {
            return glm::all(glm::equal(left_value.color, right_value->color)) &&
                left_value.intensity == right_value->intensity &&
                left_value.cast_shadows == right_value->cast_shadows &&
                left_value.shadow_strength == right_value->shadow_strength &&
                left_value.shadow_bias == right_value->shadow_bias &&
                left_value.shadow_normal_bias == right_value->shadow_normal_bias &&
                left_value.shadow_distance == right_value->shadow_distance &&
                left_value.shadow_resolution == right_value->shadow_resolution;
        } else if constexpr (std::is_same_v<T, PointLightSnapshot> || std::is_same_v<T, SpotLightSnapshot>) {
            return left_value.data == right_value->data;
        } else if constexpr (std::is_same_v<T, BehaviorSnapshot>) {
            if (left_value.behavior_type_id != right_value->behavior_type_id ||
                left_value.enabled != right_value->enabled ||
                left_value.execution_order != right_value->execution_order ||
                left_value.serialized_properties.size() !=
                    right_value->serialized_properties.size())
                return false;
            for (std::size_t index = 0;
                 index < left_value.serialized_properties.size(); ++index) {
                const auto& l = left_value.serialized_properties[index];
                const auto& r = right_value->serialized_properties[index];
                if (l.property_id != r.property_id)
                    return false;
                if (const auto* source_id = std::get_if<GameObjectId>(&l.value)) {
                    GameObjectId expected = *source_id;
                    if (const auto mapped = remap.find(*source_id);
                        mapped != remap.end()) expected = mapped->second;
                    const auto* cloned_id = std::get_if<GameObjectId>(&r.value);
                    if (!cloned_id || *cloned_id != expected) return false;
                } else if (!behavior_property_value_equal(l.value, r.value)) {
                    return false;
                }
            }
            return true;
        } else if constexpr (std::is_same_v<T, BoxColliderSnapshot>) {
            return left_value.common.enabled == right_value->common.enabled &&
                left_value.common.center == right_value->common.center &&
                left_value.common.is_trigger == right_value->common.is_trigger &&
                left_value.common.layer == right_value->common.layer &&
                left_value.common.contact_enabled == right_value->common.contact_enabled &&
                left_value.common.friction == right_value->common.friction &&
                left_value.common.restitution == right_value->common.restitution &&
                left_value.size == right_value->size;
        } else if constexpr (std::is_same_v<T, SphereColliderSnapshot>) {
            return left_value.common.enabled == right_value->common.enabled &&
                left_value.common.center == right_value->common.center &&
                left_value.common.is_trigger == right_value->common.is_trigger &&
                left_value.common.layer == right_value->common.layer &&
                left_value.common.contact_enabled == right_value->common.contact_enabled &&
                left_value.common.friction == right_value->common.friction &&
                left_value.common.restitution == right_value->common.restitution &&
                left_value.radius == right_value->radius;
        } else if constexpr (std::is_same_v<T, UIRectSnapshot>) {
            const auto& a = left_value.data;
            const auto& b = right_value->data;
            return left_value.data_version == right_value->data_version &&
                a.enabled == b.enabled && a.anchor_min == b.anchor_min &&
                a.anchor_max == b.anchor_max && a.pivot == b.pivot &&
                a.anchored_position == b.anchored_position &&
                a.size_delta == b.size_delta && a.minimum_size == b.minimum_size && a.rotation_degrees == b.rotation_degrees;
        } else if constexpr (std::is_same_v<T, UIImageSnapshot>) {
            return left_value.data_version == right_value->data_version &&
                left_value.data.enabled == right_value->data.enabled &&
                left_value.data.color == right_value->data.color &&
                left_value.data.opacity == right_value->data.opacity &&
                left_value.data.texture_ref == right_value->data.texture_ref &&
                left_value.data.maintain_aspect == right_value->data.maintain_aspect &&
                left_value.data.raycast_target == right_value->data.raycast_target;
        } else if constexpr (std::is_same_v<T, UITextSnapshot>) {
            const auto& a = left_value.data;
            const auto& b = right_value->data;
            return left_value.data_version == right_value->data_version &&
                a.enabled == b.enabled && a.utf8_text == b.utf8_text &&
                a.font_ref == b.font_ref && a.font_size == b.font_size &&
                a.color == b.color && a.horizontal_align == b.horizontal_align &&
                a.vertical_align == b.vertical_align && a.wrap == b.wrap &&
                a.clip == b.clip && a.raycast_target == b.raycast_target;
        } else if constexpr (std::is_same_v<T, UIInputFieldSnapshot>) {
            return left_value.data_version == right_value->data_version && left_value.data == right_value->data;
        } else if constexpr (std::is_same_v<T, UIButtonSnapshot>) {
            return left_value.data_version == right_value->data_version &&
                left_value.data == right_value->data;
        } else if constexpr (std::is_same_v<T, UICanvasSnapshot>) {
            const auto& a = left_value.data;
            const auto& b = right_value->data;
            return left_value.data_version == right_value->data_version &&
                a == b;
        } else if constexpr (std::is_same_v<T, RigidbodySnapshot>) {
            return left_value.motion_type == right_value->motion_type &&
                left_value.mass == right_value->mass &&
                left_value.use_gravity == right_value->use_gravity &&
                left_value.linear_damping == right_value->linear_damping &&
                left_value.angular_damping == right_value->angular_damping &&
                left_value.initial_linear_velocity == right_value->initial_linear_velocity &&
                left_value.initial_angular_velocity == right_value->initial_angular_velocity &&
                left_value.freeze_rotation == right_value->freeze_rotation &&
                left_value.enabled == right_value->enabled &&
                left_value.allow_sleep == right_value->allow_sleep &&
                left_value.interpolation == right_value->interpolation &&
                left_value.collision_detection == right_value->collision_detection &&
                left_value.max_linear_velocity == right_value->max_linear_velocity &&
                left_value.max_angular_velocity == right_value->max_angular_velocity;
        } else {
            if (left_value.script_asset_uuid != right_value->script_asset_uuid ||
                left_value.script_type_id != right_value->script_type_id ||
                left_value.enabled != right_value->enabled ||
                left_value.serialized_properties.size() !=
                    right_value->serialized_properties.size())
                return false;
            for (std::size_t index = 0;
                 index < left_value.serialized_properties.size(); ++index) {
                const auto& l = left_value.serialized_properties[index];
                const auto& r = right_value->serialized_properties[index];
                if (l.property_id != r.property_id)
                    return false;
                if (const auto* source_id = std::get_if<GameObjectId>(&l.value)) {
                    GameObjectId expected = *source_id;
                    if (const auto mapped = remap.find(*source_id);
                        mapped != remap.end()) expected = mapped->second;
                    const auto* cloned_id = std::get_if<GameObjectId>(&r.value);
                    if (!cloned_id || *cloned_id != expected) return false;
                } else if (!behavior_property_value_equal(l.value, r.value)) {
                    return false;
                }
            }
            return true;
        }
    }, left);
}

SnapshotResult validate_clone_node(
    const GameObjectSubtreeNodeSnapshot& source,
    const GameObjectSubtreeNodeSnapshot& cloned,
    const GameObjectIdRemap& remap, bool root) {
    const auto mapped_id = remap.find(source.id);
    if (mapped_id == remap.end() || cloned.id != mapped_id->second)
        return SnapshotResult::failed(
            "Cloned snapshot GameObjectId does not match its mapping");
    GameObjectId expected_parent = source.parent_id;
    if (const auto mapped_parent = remap.find(source.parent_id);
        mapped_parent != remap.end())
        expected_parent = mapped_parent->second;
    if (cloned.parent_id != expected_parent)
        return SnapshotResult::failed(
            "Cloned snapshot parent relationship was not remapped");
    if ((!root && source.name != cloned.name) || cloned.name.empty() ||
        source.active != cloned.active || source.layer != cloned.layer ||
        source.components.size() != cloned.components.size() ||
        source.children.size() != cloned.children.size())
        return SnapshotResult::failed(
            "Cloned snapshot did not preserve node data");
    for (std::size_t index = 0; index < source.components.size(); ++index)
        if (!same_component(source.components[index], cloned.components[index], remap))
            return SnapshotResult::failed(
                "Cloned snapshot did not preserve component data");
    for (std::size_t index = 0; index < source.children.size(); ++index) {
        auto result = validate_clone_node(
            source.children[index], cloned.children[index], remap, false);
        if (!result.success) return result;
    }
    return SnapshotResult::ok();
}

} // namespace

SnapshotResult validate_snapshot(const GameObjectSubtreeSnapshot& snapshot) {
    if (!snapshot.root_id.valid() || snapshot.root.id != snapshot.root_id)
        return SnapshotResult::failed("Snapshot root identity is invalid");
    if (snapshot.root.parent_id != snapshot.original_parent_id)
        return SnapshotResult::failed(
            "Snapshot original parent does not match root parent");
    std::unordered_set<GameObjectId> ids;
    return validate_node(snapshot.root, snapshot.original_parent_id, ids);
}

SnapshotResult validate_snapshot_for_restore(
    const GameObjectSubtreeSnapshot& snapshot,
    const std::function<bool(const GameObjectId&)>& id_exists) {
    auto validation = validate_snapshot(snapshot);
    if (!validation.success) return validation;
    if (!id_exists)
        return SnapshotResult::failed(
            "Snapshot restore ID validator is unavailable");
    std::vector<GameObjectId> ids;
    collect_ids(snapshot.root, ids);
    for (const GameObjectId& id : ids)
        if (id_exists(id))
            return SnapshotResult::failed(
                "Snapshot stable GameObjectId already exists in Scene: " +
                id.value());
    return SnapshotResult::ok();
}

SnapshotResult remap_internal_references(
    GameObjectSubtreeSnapshot& snapshot,
    const GameObjectIdRemap& source_to_duplicate) {
    auto validation = validate_snapshot(snapshot);
    if (!validation.success) return validation;
    std::vector<GameObjectId> ids;
    collect_ids(snapshot.root, ids);
    std::unordered_set<GameObjectId> internal_ids(ids.begin(), ids.end());
    if (source_to_duplicate.size() != internal_ids.size())
        return SnapshotResult::failed(
            "Clone mapping size does not match the snapshot subtree");
    const auto root = source_to_duplicate.find(snapshot.root_id);
    if (root == source_to_duplicate.end() || !root->second.valid())
        return SnapshotResult::failed(
            "Clone mapping is missing the root GameObjectId");
    auto result = remap_node(snapshot.root, source_to_duplicate, internal_ids);
    if (!result.success) return result;
    snapshot.root_id = root->second;
    return SnapshotResult::ok();
}

SnapshotResult validate_cloned_snapshot(
    const GameObjectSubtreeSnapshot& source,
    const GameObjectSubtreeSnapshot& cloned,
    const GameObjectIdRemap& source_to_duplicate) {
    auto source_validation = validate_snapshot(source);
    if (!source_validation.success) return source_validation;
    auto clone_validation = validate_snapshot(cloned);
    if (!clone_validation.success) return clone_validation;
    std::vector<GameObjectId> source_ids;
    collect_ids(source.root, source_ids);
    if (source_to_duplicate.size() != source_ids.size())
        return SnapshotResult::failed(
            "Clone mapping does not cover the complete subtree");
    std::unordered_set<GameObjectId> source_set(source_ids.begin(), source_ids.end());
    std::unordered_set<GameObjectId> duplicate_ids;
    for (const GameObjectId& source_id : source_ids) {
        const auto mapped = source_to_duplicate.find(source_id);
        if (mapped == source_to_duplicate.end() || !mapped->second.valid() ||
            source_set.contains(mapped->second) ||
            !duplicate_ids.insert(mapped->second).second)
            return SnapshotResult::failed(
                "Clone mapping contains an invalid or reused GameObjectId");
    }
    if (cloned.original_parent_id != source.original_parent_id ||
        cloned.original_sibling_index != source.original_sibling_index)
        return SnapshotResult::failed(
            "Cloned snapshot changed its external placement");
    return validate_clone_node(source.root, cloned.root, source_to_duplicate, true);
}

std::optional<ClonedGameObjectSubtreeSnapshot> clone_subtree_snapshot(
    const GameObjectSubtreeSnapshot& source, std::string duplicate_root_name,
    std::string* error) {
    auto validation = validate_snapshot(source);
    if (!validation.success) {
        if (error) *error = validation.error;
        return std::nullopt;
    }
    if (duplicate_root_name.empty()) {
        if (error) *error = "Duplicate root name cannot be empty";
        return std::nullopt;
    }
    if (has_skinned_renderer(source.root)) {
        if (error) *error = "Place another rigged Model Prefab to retain joint links.";
        return std::nullopt;
    }
    ClonedGameObjectSubtreeSnapshot result;
    result.snapshot = source;
    std::vector<GameObjectId> source_ids;
    collect_ids(source.root, source_ids);
    std::unordered_set<GameObjectId> generated;
    for (const GameObjectId& source_id : source_ids) {
        GameObjectId duplicate_id;
        do duplicate_id = GameObjectId::generate();
        while (!duplicate_id.valid() || source_ids.end() !=
                   std::find(source_ids.begin(), source_ids.end(), duplicate_id) ||
               generated.contains(duplicate_id));
        generated.insert(duplicate_id);
        result.source_to_duplicate.emplace(source_id, std::move(duplicate_id));
    }
    auto remapped = remap_internal_references(
        result.snapshot, result.source_to_duplicate);
    if (!remapped.success) {
        if (error) *error = remapped.error;
        return std::nullopt;
    }
    result.snapshot.root.name = std::move(duplicate_root_name);
    auto cloned_validation = validate_cloned_snapshot(
        source, result.snapshot, result.source_to_duplicate);
    if (!cloned_validation.success) {
        if (error) *error = cloned_validation.error;
        return std::nullopt;
    }
    return result;
}

} // namespace sentwin::scene

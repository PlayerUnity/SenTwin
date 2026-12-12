#include "GameObjectSubtreeSnapshot.h"

#include "CameraComponent.h"
#include "BehaviorComponent.h"
#include "DirectionalLightComponent.h"
#include "PointLightComponent.h"
#include "SpotLightComponent.h"
#include "GameObject.h"
#include "MeshRendererComponent.h"
#include "ModelComponent.h"
#include "ScriptComponent.h"
#include "Scene.h"
#include "TransformComponent.h"
#include "ColliderComponent.h"
#include "RigidbodyComponent.h"
#include "UICanvasComponent.h"
#include "UIRectComponent.h"
#include "UIImageComponent.h"
#include "UITextComponent.h"

#include <algorithm>
#include <type_traits>
#include <unordered_set>

namespace sentwin::scene {
namespace {

std::optional<GameObjectSubtreeNodeSnapshot> capture_node(
    const Scene& scene,
    const GameObject& object,
    std::string* error) {
    GameObjectSubtreeNodeSnapshot node;
    node.id = object.id();
    node.parent_id = object.parent_id();
    node.name = object.name();
    node.active = object.active();
    node.layer = object.layer();
    if (const auto* value = object.component<TransformComponent>())
        node.components.emplace_back(TransformSnapshot{value->local_transform()});
    if (const auto* value = object.component<MeshRendererComponent>())
        node.components.emplace_back(MeshRendererSnapshot{
            value->mesh().handle, value->material_ref().handle,
            value->material(), kComponentSnapshotVersion, value->embedded_model()});
    if (const auto* value = object.component<ModelComponent>())
        node.components.emplace_back(ModelSnapshot{value->model_ref(),kComponentSnapshotVersion,value->material_overrides()});
    if (const auto* value = object.component<CameraComponent>())
        node.components.emplace_back(CameraSnapshot{
            value->field_of_view_degrees(), value->near_plane(),
            value->far_plane()});
    if (const auto* value = object.component<DirectionalLightComponent>())
        node.components.emplace_back(DirectionalLightSnapshot{
            value->color(), value->intensity(), value->cast_shadows(),
            value->shadow_strength(), value->shadow_bias(),
            value->shadow_normal_bias(), value->shadow_distance(),
            value->shadow_resolution()});
    if (const auto* value = object.component<PointLightComponent>())
        node.components.emplace_back(PointLightSnapshot{value->data()});
    if (const auto* value = object.component<SpotLightComponent>())
        node.components.emplace_back(SpotLightSnapshot{value->data()});
    if (const auto* value = object.component<BehaviorComponent>())
        node.components.emplace_back(BehaviorSnapshot{
            value->behavior_type_id(), value->enabled(),
            value->serialized_properties(), value->execution_order()});
    if (const auto* value = object.component<ScriptComponent>())
        node.components.emplace_back(ScriptSnapshot{
            value->script_asset_uuid(), value->script_type_id(), value->enabled(),
            value->serialized_properties()});
    if (const auto* value = object.component<BoxColliderComponent>())
        node.components.emplace_back(BoxColliderSnapshot{{value->enabled(),
            value->center(), value->is_trigger(), value->layer(),
            value->contact_enabled()}, value->size()});
    if (const auto* value = object.component<SphereColliderComponent>())
        node.components.emplace_back(SphereColliderSnapshot{{value->enabled(),
            value->center(), value->is_trigger(), value->layer(),
            value->contact_enabled()}, value->radius()});
    if (const auto* value = object.component<RigidbodyComponent>())
        node.components.emplace_back(RigidbodySnapshot{value->motion_type(),
            value->mass(), value->use_gravity(), value->linear_damping(),
            value->angular_damping(), value->initial_linear_velocity(),
            value->initial_angular_velocity(), value->freeze_rotation(), value->enabled()});
    if (const auto* value = object.component<UICanvasComponent>())
        node.components.emplace_back(UICanvasSnapshot{value->data()});
    if (const auto* value = object.component<UIRectComponent>())
        node.components.emplace_back(UIRectSnapshot{value->data()});
    if (const auto* value = object.component<UIImageComponent>())
        node.components.emplace_back(UIImageSnapshot{value->data()});
    if (const auto* value = object.component<UITextComponent>())
        node.components.emplace_back(UITextSnapshot{value->data()});
    if (const auto* value = object.component<UIButtonComponent>())
        node.components.emplace_back(UIButtonSnapshot{value->data()});
    if (const auto* value = object.component<UIInputFieldComponent>())
        node.components.emplace_back(UIInputFieldSnapshot{value->data()});
    if (node.components.size() != object.component_count()) {
        if (error) *error = "GameObject contains an unsupported component type";
        return std::nullopt;
    }
    for (const GameObjectId& child_id : object.children()) {
        const GameObject* child = scene.game_object(child_id);
        if (child == nullptr) {
            if (error) *error = "GameObject hierarchy contains a missing child";
            return std::nullopt;
        }
        auto captured = capture_node(scene, *child, error);
        if (!captured) return std::nullopt;
        node.children.push_back(std::move(*captured));
    }
    return node;
}

SnapshotResult restore_node(
    Scene& scene,
    const GameObjectSubtreeNodeSnapshot& node,
    const GameObjectId& parent_id,
    std::size_t sibling_index) {
    auto* restored = scene.restore_subtree_object(node.name, node.id, parent_id, sibling_index);
    if (!restored)
        return SnapshotResult::failed("Cannot restore stable GameObjectId");
    auto& object = *restored;
    object.set_active(node.active);
    if (!object.set_layer(node.layer))
        return SnapshotResult::failed("Snapshot GameObject layer is invalid");
    for (const ComponentSnapshot& component : node.components) {
        std::visit([&](const auto& value) {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, TransformSnapshot>)
                object.add_component<TransformComponent>(value.local);
            else if constexpr (std::is_same_v<T, MeshRendererSnapshot>) {
                MeshRef mesh; mesh.handle = value.mesh_ref;
                MaterialRef material; material.handle = value.material_ref;
                object.add_component<MeshRendererComponent>(
                    std::move(mesh), std::move(material), value.material)->set_embedded_model(value.embedded_model);
            } else if constexpr (std::is_same_v<T, ModelSnapshot>) {
                object.add_component<ModelComponent>(value.model_ref, nullptr);
                object.component<ModelComponent>()->set_material_overrides(value.material_overrides);
            }
            else if constexpr (std::is_same_v<T, CameraSnapshot>)
                object.add_component<CameraComponent>(
                    value.field_of_view_degrees, value.near_plane, value.far_plane);
            else if constexpr (std::is_same_v<T, DirectionalLightSnapshot>)
            {
                auto* light = object.add_component<DirectionalLightComponent>(
                    value.color, value.intensity);
                if (!light) return;
                light->set_cast_shadows(value.cast_shadows);
                light->set_shadow_strength(value.shadow_strength);
                light->set_shadow_bias(value.shadow_bias);
                light->set_shadow_normal_bias(value.shadow_normal_bias);
                light->set_shadow_distance(value.shadow_distance);
                light->set_shadow_resolution(value.shadow_resolution);
            }
            else if constexpr (std::is_same_v<T, PointLightSnapshot>) {
                auto* light = object.add_component<PointLightComponent>();
                if (light) (void)light->set_data(value.data);
            }
            else if constexpr (std::is_same_v<T, SpotLightSnapshot>) {
                auto* light = object.add_component<SpotLightComponent>();
                if (light) (void)light->set_data(value.data);
            }
            else if constexpr (std::is_same_v<T, BehaviorSnapshot>)
                object.add_component<BehaviorComponent>(
                    value.behavior_type_id, value.enabled,
                    value.serialized_properties, value.execution_order);
            else if constexpr (std::is_same_v<T, ScriptSnapshot>)
                object.add_component<ScriptComponent>(value.script_asset_uuid,
                    value.script_type_id, value.enabled, value.serialized_properties);
            else if constexpr (std::is_same_v<T, BoxColliderSnapshot>) {
                auto* collider = object.add_component<BoxColliderComponent>();
                if (collider)
                    (void)restore_component_snapshot(*collider, component);
            } else if constexpr (std::is_same_v<T, SphereColliderSnapshot>) {
                auto* collider = object.add_component<SphereColliderComponent>();
                if (collider)
                    (void)restore_component_snapshot(*collider, component);
            } else if constexpr (std::is_same_v<T, RigidbodySnapshot>) {
                auto* body = object.add_component<RigidbodyComponent>();
                if (body)
                    (void)restore_component_snapshot(*body, component);
            } else if constexpr (std::is_same_v<T, UICanvasSnapshot>) {
                auto* canvas = object.add_component<UICanvasComponent>();
                if (canvas)
                    (void)restore_component_snapshot(*canvas, component);
            } else if constexpr (std::is_same_v<T, UIRectSnapshot>) {
                auto* rect = object.add_component<UIRectComponent>();
                if (rect)
                    (void)restore_component_snapshot(*rect, component);
            } else if constexpr (std::is_same_v<T, UIImageSnapshot>) {
                auto* image = object.add_component<UIImageComponent>();
                if (image)
                    (void)restore_component_snapshot(*image, component);
            } else if constexpr (std::is_same_v<T, UITextSnapshot>) {
                auto* text = object.add_component<UITextComponent>();
                if (text)
                    (void)restore_component_snapshot(*text, component);
            } else if constexpr (std::is_same_v<T, UIInputFieldSnapshot>) {
                auto* field = object.add_component<UIInputFieldComponent>();
                if (field) (void)restore_component_snapshot(*field, component);
            } else if constexpr (std::is_same_v<T, UIButtonSnapshot>) {
                auto* button = object.add_component<UIButtonComponent>();
                if (button)
                    (void)restore_component_snapshot(*button, component);
            }
        }, component);
    }
    for (std::size_t index = 0; index < node.children.size(); ++index) {
        auto result = restore_node(scene, node.children[index], object.id(), index);
        if (!result.success) return result;
    }
    return SnapshotResult::ok();
}

std::size_t node_bytes(const GameObjectSubtreeNodeSnapshot& node) noexcept {
    std::size_t bytes = sizeof(node) + node.id.value().capacity() +
        node.parent_id.value().capacity() + node.name.capacity() +
        node.components.capacity() * sizeof(ComponentSnapshot) +
        node.children.capacity() * sizeof(GameObjectSubtreeNodeSnapshot);
    for (const auto& component : node.components) {
        bytes += estimate_memory_bytes(component) - sizeof(ComponentSnapshot);
    }
    for (const auto& child : node.children) bytes += node_bytes(child);
    return bytes;
}

} // namespace

std::optional<GameObjectSubtreeSnapshot> capture_subtree(
    const Scene& scene, const GameObjectId& root_id, std::string* error) {
    const GameObject* root = scene.game_object(root_id);
    if (root == nullptr) {
        if (error) *error = "GameObject subtree root does not exist";
        return std::nullopt;
    }
    GameObjectSubtreeSnapshot snapshot;
    snapshot.root_id = root_id;
    snapshot.original_parent_id = root->parent_id();
    if (const GameObject* parent = scene.game_object(root->parent_id())) {
        const auto found = std::find(parent->children().begin(), parent->children().end(), root_id);
        snapshot.original_sibling_index = static_cast<std::size_t>(
            std::distance(parent->children().begin(), found));
    } else {
        snapshot.original_sibling_index = scene.game_object_index(root_id);
    }
    auto captured = capture_node(scene, *root, error);
    if (!captured) return std::nullopt;
    snapshot.root = std::move(*captured);
    auto validation = validate_snapshot(snapshot);
    if (!validation.success) {
        if (error) *error = validation.error;
        return std::nullopt;
    }
    return snapshot;
}

std::optional<ClonedGameObjectSubtreeSnapshot> clone_subtree_snapshot(
    const Scene& scene, const GameObjectSubtreeSnapshot& source,
    std::string* error) {
    return clone_subtree_snapshot(
        source, scene.make_unique_duplicate_name(source.root.name), error);
}

SnapshotResult restore_subtree(
    Scene& scene, const GameObjectSubtreeSnapshot& snapshot,
    const GameObjectId& parent_id, std::size_t sibling_index) {
    auto validation = validate_snapshot(snapshot);
    if (!validation.success) return validation;
    if (parent_id.valid() && scene.game_object(parent_id) == nullptr)
        return SnapshotResult::failed("Snapshot restore parent does not exist");
    std::unordered_set<GameObjectId> ids;
    std::function<void(const GameObjectSubtreeNodeSnapshot&)> collect =
        [&](const auto& node) { ids.insert(node.id); for (const auto& child : node.children) collect(child); };
    collect(snapshot.root);
    for (const auto& id : ids)
        if (scene.game_object(id) != nullptr)
            return SnapshotResult::failed("Snapshot GameObjectId already exists in Scene");
    SnapshotResult result;
    try {
        result = restore_node(scene, snapshot.root, parent_id, sibling_index);
    } catch (const std::exception& error) {
        scene.remove_game_object_for_command(snapshot.root_id);
        return SnapshotResult::failed(error.what());
    }
    if (!result.success) {
        scene.remove_game_object_for_command(snapshot.root_id);
        return result;
    }
    scene.notify_game_object_changed(snapshot.root_id);
    scene.resolve_restored_asset_references(snapshot.root_id);
    scene.queue_restored_model_runtime(snapshot.root_id);
    return SnapshotResult::ok();
}

std::size_t estimate_memory_bytes(
    const GameObjectSubtreeSnapshot& snapshot) noexcept {
    auto bytes = sizeof(snapshot) + snapshot.root_id.value().capacity() +
        snapshot.original_parent_id.value().capacity() + node_bytes(snapshot.root);
    for (const auto& [id, link] : snapshot.generated_prefab_links) {
        bytes += sizeof(id) + sizeof(link) + id.value().capacity() + link.prefab_node_id.value.capacity();
        if (id == link.instance_root_id && link.source_prefab)
            bytes += estimate_prefab_data_bytes(*link.source_prefab);
    }
    return bytes;
}

} // namespace sentwin::scene

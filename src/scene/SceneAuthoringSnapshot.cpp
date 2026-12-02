#include "SceneAuthoringSnapshot.h"

#include "GameObject.h"
#include "Scene.h"

#include <algorithm>
#include <array>
#include <unordered_map>
#include <unordered_set>

namespace sentwin::scene {

namespace {

constexpr std::array<ComponentType, 18> persistent_component_types{
    ComponentType::Transform,
    ComponentType::MeshRenderer,
    ComponentType::Model,
    ComponentType::Camera,
    ComponentType::DirectionalLight,
    ComponentType::Behavior,
    ComponentType::Script,
    ComponentType::BoxCollider,
    ComponentType::SphereCollider,
    ComponentType::Rigidbody,
    ComponentType::UICanvas,
    ComponentType::UIRect,
    ComponentType::UIImage,
    ComponentType::UIText,
    ComponentType::UIButton,
    ComponentType::UIInputField,
    ComponentType::PointLight,
    ComponentType::SpotLight,
};

SceneAuthoringSnapshotResult failed(
    SceneAuthoringSnapshotStatus status,
    std::string diagnostic) {
    return {status, std::move(diagnostic)};
}

} // namespace

SceneAuthoringSnapshotResult capture_authoring_snapshot(
    const Scene& scene,
    SceneAuthoringSnapshot& snapshot) {
    SceneAuthoringSnapshot candidate;
    candidate.configuration.display_settings = scene.display_settings();
    candidate.game_objects.reserve(scene.game_objects().size());

    for (const std::unique_ptr<GameObject>& object : scene.game_objects()) {
        if (!object) {
            return failed(SceneAuthoringSnapshotStatus::InternalError,
                "Scene contains a null GameObject slot");
        }
        const auto location = scene.query_hierarchy_location(object->id());
        if (!location) {
            return failed(SceneAuthoringSnapshotStatus::InvalidHierarchy,
                "GameObject has no hierarchy location: " +
                    object->id().value());
        }

        SceneAuthoringGameObjectSnapshot captured{
            object->id(), location->parent_id, location->sibling_index,
            object->name(), object->active(), {}};
        captured.layer = object->layer();
        for (ComponentType type : persistent_component_types) {
            const Component* component = object->component(type);
            if (!component) continue;
            std::string error;
            auto component_snapshot =
                capture_component_snapshot(*component, &error);
            if (!component_snapshot) {
                return failed(SceneAuthoringSnapshotStatus::InvalidComponent,
                    error.empty() ? "Component snapshot capture failed" :
                                    std::move(error));
            }
            captured.components.push_back(std::move(*component_snapshot));
        }
        if (captured.components.size() != object->component_count()) {
            return failed(SceneAuthoringSnapshotStatus::UnsupportedComponent,
                "GameObject contains a Component without a persistent "
                "ComponentSnapshot representation: " + object->id().value());
        }
        candidate.game_objects.push_back(std::move(captured));
    }

    if (const GameObject* camera = scene.game_object_for_camera())
        candidate.configuration.active_camera_id = camera->id();
    if (const GameObject* light = scene.game_object_for_directional_light())
        candidate.configuration.directional_light_id = light->id();

    const SceneAuthoringSnapshotResult validation =
        validate_authoring_snapshot(candidate);
    if (!validation.success()) return validation;
    snapshot = std::move(candidate);
    return {};
}

SceneAuthoringSnapshotResult validate_authoring_snapshot(
    const SceneAuthoringSnapshot& snapshot) {
    if (snapshot.version != kSceneAuthoringSnapshotVersion) {
        return failed(SceneAuthoringSnapshotStatus::InvalidVersion,
            "Unsupported SceneAuthoringSnapshot version");
    }
    if (!valid_display_settings(snapshot.configuration.display_settings))
        return failed(SceneAuthoringSnapshotStatus::InvalidComponent, "Invalid Scene display settings");

    std::unordered_map<GameObjectId,
        const SceneAuthoringGameObjectSnapshot*> objects;
    objects.reserve(snapshot.game_objects.size());
    for (const SceneAuthoringGameObjectSnapshot& object :
         snapshot.game_objects) {
        if (object.layer > 31)
            return failed(SceneAuthoringSnapshotStatus::InvalidComponent,
                "Scene snapshot contains an invalid GameObject layer");
        if (!object.id.valid()) {
            return failed(SceneAuthoringSnapshotStatus::InvalidStableId,
                "Scene snapshot contains an invalid GameObjectId");
        }
        if (!objects.emplace(object.id, &object).second) {
            return failed(SceneAuthoringSnapshotStatus::DuplicateStableId,
                "Scene snapshot contains duplicate GameObjectId: " +
                    object.id.value());
        }

        std::unordered_set<ComponentType> component_types;
        bool has_transform = false;
        for (const ComponentSnapshot& component : object.components) {
            const auto validation = validate_component_snapshot(component);
            if (!validation.success) {
                return failed(SceneAuthoringSnapshotStatus::InvalidComponent,
                    validation.error);
            }
            const ComponentType type = component_type(component);
            if (!component_types.insert(type).second) {
                return failed(SceneAuthoringSnapshotStatus::InvalidComponent,
                    "GameObject contains a duplicate ComponentSnapshot");
            }
            has_transform |= type == ComponentType::Transform;
        }
        if (!has_transform) {
            return failed(SceneAuthoringSnapshotStatus::InvalidComponent,
                "GameObject is missing its required Transform snapshot: " +
                    object.id.value());
        }
        if (component_types.contains(ComponentType::BoxCollider) &&
            component_types.contains(ComponentType::SphereCollider))
            return failed(SceneAuthoringSnapshotStatus::InvalidComponent,
                "GameObject cannot contain Box and Sphere Colliders together");
        if (component_types.contains(ComponentType::UIImage) &&
            !component_types.contains(ComponentType::UIRect))
            return failed(SceneAuthoringSnapshotStatus::InvalidComponent,
                "UI Image requires a UI Rect on the same GameObject");
        if (component_types.contains(ComponentType::UIText) &&
            !component_types.contains(ComponentType::UIRect))
            return failed(SceneAuthoringSnapshotStatus::InvalidComponent,
                "UI Text requires a UI Rect on the same GameObject");
        if (component_types.contains(ComponentType::UIButton) &&
            (!component_types.contains(ComponentType::UIRect) ||
             !component_types.contains(ComponentType::UIImage)))
            return failed(SceneAuthoringSnapshotStatus::InvalidComponent,
                "UI Button requires UI Rect and UI Image on the same GameObject");
    }

    std::unordered_map<GameObjectId, std::vector<std::size_t>> sibling_indices;
    for (const SceneAuthoringGameObjectSnapshot& object :
         snapshot.game_objects) {
        if (object.parent_id.valid() && !objects.contains(object.parent_id)) {
            return failed(SceneAuthoringSnapshotStatus::ParentMissing,
                "Scene snapshot ParentId does not exist: " +
                    object.parent_id.value());
        }
        sibling_indices[object.parent_id].push_back(object.sibling_index);

        std::unordered_set<GameObjectId> ancestors;
        GameObjectId parent = object.parent_id;
        while (parent.valid()) {
            if (!ancestors.insert(parent).second || parent == object.id) {
                return failed(SceneAuthoringSnapshotStatus::InvalidHierarchy,
                    "Scene snapshot hierarchy contains a cycle");
            }
            const auto found = objects.find(parent);
            if (found == objects.end()) break;
            parent = found->second->parent_id;
        }
    }
    for (auto& [parent, indices] : sibling_indices) {
        (void)parent;
        std::ranges::sort(indices);
        for (std::size_t index = 0; index < indices.size(); ++index) {
            if (indices[index] != index) {
                return failed(SceneAuthoringSnapshotStatus::InvalidHierarchy,
                    "Sibling indices must be unique and contiguous");
            }
        }
    }

    const auto validate_selected_component =
        [&](const GameObjectId& id, ComponentType expected,
            const char* label) -> SceneAuthoringSnapshotResult {
        if (!id.valid()) return {};
        const auto found = objects.find(id);
        if (found == objects.end()) {
            return failed(SceneAuthoringSnapshotStatus::InvalidStableId,
                std::string(label) + " selection references a missing object");
        }
        const bool component_found = std::ranges::any_of(
            found->second->components,
            [expected](const ComponentSnapshot& component) {
                return component_type(component) == expected;
            });
        if (!component_found) {
            return failed(SceneAuthoringSnapshotStatus::InvalidComponent,
                std::string(label) +
                    " selection references an object without that Component");
        }
        return {};
    };
    if (auto result = validate_selected_component(
            snapshot.configuration.active_camera_id,
            ComponentType::Camera, "Camera");
        !result.success()) return result;
    if (auto result = validate_selected_component(
            snapshot.configuration.directional_light_id,
            ComponentType::DirectionalLight, "DirectionalLight");
        !result.success()) return result;
    return {};
}

std::size_t estimate_snapshot_bytes(
    const SceneAuthoringSnapshot& snapshot) noexcept {
    std::size_t bytes = sizeof(snapshot) +
        snapshot.game_objects.capacity() *
            sizeof(SceneAuthoringGameObjectSnapshot);
    for (const SceneAuthoringGameObjectSnapshot& object :
         snapshot.game_objects) {
        bytes += object.name.capacity();
        bytes += object.id.value().capacity();
        bytes += object.parent_id.value().capacity();
        bytes += object.components.capacity() * sizeof(ComponentSnapshot);
        for (const ComponentSnapshot& component : object.components)
            bytes += sentwin::scene::estimate_memory_bytes(component);
    }
    bytes += snapshot.configuration.active_camera_id.value().capacity();
    bytes += snapshot.configuration.directional_light_id.value().capacity();
    bytes += snapshot.configuration.display_settings.environment.environment_uuid.capacity();
    return bytes;
}

} // namespace sentwin::scene

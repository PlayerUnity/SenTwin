#include "CandidateSceneState.h"

#include "CameraComponent.h"
#include "BehaviorComponent.h"
#include "DirectionalLightComponent.h"
#include "MeshRendererComponent.h"
#include "ModelComponent.h"
#include "TransformComponent.h"
#include "ScriptComponent.h"
#include "ColliderComponent.h"
#include "RigidbodyComponent.h"
#include "UICanvasComponent.h"
#include "UIRectComponent.h"
#include "UIImageComponent.h"
#include "UITextComponent.h"
#include "UIButtonComponent.h"

#include <algorithm>
#include <cctype>

namespace sentwin::scene {

namespace {

CandidateSceneStateResult failed(
    CandidateSceneStateStatus status,
    std::string diagnostic) {
    return {status, std::move(diagnostic)};
}

bool valid_resource_uuid(const std::string& uuid) {
    if (uuid.empty()) return true;
    if (uuid.size() > 256 || uuid.find('/') != std::string::npos ||
        uuid.find('\\') != std::string::npos) return false;
    return std::ranges::none_of(uuid, [](unsigned char character) {
        return std::iscntrl(character) || std::isspace(character);
    });
}

CandidateSceneStateResult add_binding(
    CandidateSceneState& candidate,
    const CandidateAssetResolver& resolver,
    const GameObjectId& object_id,
    ComponentType component_type,
    CandidateAssetType asset_type,
    const std::string& uuid) {
    if (!valid_resource_uuid(uuid)) {
        return failed(CandidateSceneStateStatus::InvalidResourceUuid,
            "Resource identity is not an empty UUID, stable UUID, or built-in "
            "resource identity: " + uuid);
    }
    CandidateAssetBindingState state = CandidateAssetBindingState::Empty;
    if (!uuid.empty()) {
        state = resolver
            ? (resolver(asset_type, uuid)
                    ? CandidateAssetBindingState::Resolved
                    : CandidateAssetBindingState::Missing)
            : CandidateAssetBindingState::Unresolved;
    }
    candidate.asset_bindings.push_back(
        {object_id, component_type, asset_type, 0, uuid, state});
    return {};
}

Component* add_component_for_snapshot(
    GameObject& object,
    ComponentType type) {
    switch (type) {
    case ComponentType::Transform:
        return object.add_component<TransformComponent>();
    case ComponentType::MeshRenderer:
        return object.add_component<MeshRendererComponent>();
    case ComponentType::Model:
        return object.add_component<ModelComponent>();
    case ComponentType::Camera:
        return object.add_component<CameraComponent>();
    case ComponentType::DirectionalLight:
        return object.add_component<DirectionalLightComponent>();
    case ComponentType::PointLight:
        return object.add_component<PointLightComponent>();
    case ComponentType::SpotLight:
        return object.add_component<SpotLightComponent>();
    case ComponentType::Behavior:
        return object.add_component<BehaviorComponent>();
    case ComponentType::Script:
        return object.add_component<ScriptComponent>();
    case ComponentType::BoxCollider:
        return object.add_component<BoxColliderComponent>();
    case ComponentType::SphereCollider:
        return object.add_component<SphereColliderComponent>();
    case ComponentType::Rigidbody:
        return object.add_component<RigidbodyComponent>();
    case ComponentType::UICanvas:
        return object.add_component<UICanvasComponent>();
    case ComponentType::UIRect:
        return object.add_component<UIRectComponent>();
    case ComponentType::UIImage:
        return object.add_component<UIImageComponent>();
    case ComponentType::UIText:
        return object.add_component<UITextComponent>();
    case ComponentType::UIButton:
        return object.add_component<UIButtonComponent>();
    case ComponentType::UIInputField:
        return object.add_component<UIInputFieldComponent>();
    case ComponentType::Unknown:
    case ComponentType::Custom:
        return nullptr;
    }
    return nullptr;
}

} // namespace

CandidateSceneStateResult build_candidate_scene_state(
    const SceneAuthoringSnapshot& snapshot,
    CandidateSceneState& candidate,
    const CandidateAssetResolver& resolver) {
    if (const auto validation = validate_authoring_snapshot(snapshot);
        !validation.success()) {
        return failed(CandidateSceneStateStatus::InvalidSnapshot,
            validation.diagnostic);
    }

    CandidateSceneState built;
    built.snapshot_version = snapshot.version;
    built.configuration = snapshot.configuration;
    built.prefab_links = snapshot.prefab_links;

    try {
        for (const SceneAuthoringGameObjectSnapshot& source :
             snapshot.game_objects) {
            auto* restored = built.game_objects.restore(source.name, source.id);
            if (!restored) return failed(CandidateSceneStateStatus::InvalidSnapshot,
                "Candidate GameObject identity is not unique");
            auto& object = *restored;
            object.set_active(source.active);
            if (!object.set_layer(source.layer))
                return failed(CandidateSceneStateStatus::InvalidSnapshot,
                    "Candidate GameObject layer is invalid");
            for (const ComponentSnapshot& component_snapshot :
                 source.components) {
                const ComponentType type = component_type(component_snapshot);
                Component* component = add_component_for_snapshot(object, type);
                if (!component) {
                    return failed(
                        CandidateSceneStateStatus::ComponentBuildFailed,
                        "Candidate Component could not be created for object: " +
                            source.id.value());
                }
                const auto restored = restore_component_snapshot(
                    *component, component_snapshot);
                if (!restored.success) {
                    return failed(
                        CandidateSceneStateStatus::ComponentBuildFailed,
                        restored.error);
                }

                if (const auto* mesh =
                        std::get_if<MeshRendererSnapshot>(&component_snapshot)) {
                    if (mesh->embedded_model) continue;
                    if (auto result = add_binding(built, resolver, source.id,
                            ComponentType::MeshRenderer,
                            CandidateAssetType::Mesh, mesh->mesh_ref.uuid);
                        !result.success()) return result;
                    if (auto result = add_binding(built, resolver, source.id,
                            ComponentType::MeshRenderer,
                            CandidateAssetType::Material,
                            mesh->material_ref.uuid);
                        !result.success()) return result;
                } else if (const auto* model =
                               std::get_if<ModelSnapshot>(
                                   &component_snapshot)) {
                    if (auto result = add_binding(built, resolver, source.id,
                            ComponentType::Model,
                            CandidateAssetType::Model, model->model_ref.uuid);
                        !result.success()) return result;
                    for(const auto& [slot,uuid]:model->material_overrides)
                        if(auto result=add_binding(built,resolver,source.id,ComponentType::Model,CandidateAssetType::Material,uuid);
                            !result.success())return result;
                }
            }
        }

        std::vector<const SceneAuthoringGameObjectSnapshot*> ordered;
        ordered.reserve(snapshot.game_objects.size());
        for (const auto& object : snapshot.game_objects)
            ordered.push_back(&object);
        std::ranges::sort(ordered, [](const auto* left, const auto* right) {
            if (left->parent_id.valid() != right->parent_id.valid())
                return left->parent_id.valid();
            if (left->parent_id.value() != right->parent_id.value())
                return left->parent_id.value() < right->parent_id.value();
            return left->sibling_index < right->sibling_index;
        });
        for (const auto* source : ordered) {
            if (source->parent_id.valid()) {
                const auto* parent = built.game_objects.find(source->parent_id);
                if (!parent || parent->children().size() != source->sibling_index ||
                    !built.game_objects.attach_restored_child(source->id, source->parent_id, source->sibling_index)) {
                    return failed(CandidateSceneStateStatus::HierarchyBuildFailed,
                        "Candidate child hierarchy could not be restored for " + source->id.value());
                }
                continue;
            }
            const auto before = built.game_objects.location_of(source->id);
            if (!before) {
                return failed(
                    CandidateSceneStateStatus::HierarchyBuildFailed,
                    "Candidate object disappeared during hierarchy build");
            }
            if (*before != GameObjectHierarchyLocation{
                               source->parent_id, source->sibling_index}) {
                (void)built.game_objects.set_parent_at(source->id,
                    source->parent_id, source->sibling_index);
            }
            const auto after = built.game_objects.location_of(source->id);
            if (!after || after->parent_id != source->parent_id ||
                after->sibling_index != source->sibling_index) {
                return failed(
                    CandidateSceneStateStatus::HierarchyBuildFailed,
                    "Candidate hierarchy location could not be reproduced for " +
                        source->id.value());
            }
        }
        built.game_objects.update_world_transforms();
    } catch (const std::exception& error) {
        return failed(CandidateSceneStateStatus::InternalError, error.what());
    }

    candidate = std::move(built);
    return {};
}

} // namespace sentwin::scene

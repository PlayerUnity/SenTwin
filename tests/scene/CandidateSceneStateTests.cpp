#include "scene/CandidateSceneState.h"

#include "scene/MeshRendererComponent.h"
#include "scene/ModelComponent.h"
#include "scene/TransformComponent.h"

#include <iostream>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

sentwin::scene::SceneAuthoringGameObjectSnapshot object_snapshot(
    GameObjectId id,
    GameObjectId parent,
    std::size_t sibling,
    std::string name) {
    sentwin::scene::SceneAuthoringGameObjectSnapshot result;
    result.id = std::move(id);
    result.parent_id = std::move(parent);
    result.sibling_index = sibling;
    result.name = std::move(name);
    result.components.emplace_back(sentwin::scene::TransformSnapshot{});
    return result;
}

} // namespace

int main() {
    using namespace sentwin::scene;
    bool passed = true;

    const GameObjectId root_id = GameObjectId::from_string("root-id");
    const GameObjectId child_id = GameObjectId::from_string("child-id");
    SceneAuthoringSnapshot snapshot;
    snapshot.game_objects.push_back(
        object_snapshot(root_id, {}, 0, "Root"));
    snapshot.game_objects.push_back(
        object_snapshot(child_id, root_id, 0, "Child"));
    MeshRendererSnapshot mesh;
    mesh.mesh_ref.uuid = "missing-mesh-uuid";
    mesh.material_ref.uuid = "material-uuid";
    snapshot.game_objects[1].components.emplace_back(mesh);
    ModelSnapshot model;
    model.model_ref.uuid = "missing-model-uuid";
    snapshot.game_objects[1].components.emplace_back(model);

    int resolver_calls = 0;
    CandidateSceneState candidate;
    const auto built = build_candidate_scene_state(snapshot, candidate,
        [&](CandidateAssetType, const std::string& uuid) {
            ++resolver_calls;
            return uuid == "material-uuid";
        });
    passed &= require(built.success(), built.diagnostic.c_str());
    passed &= require(candidate.game_objects.size() == 2,
        "Candidate did not contain every snapshot object");
    const auto child_location = candidate.game_objects.location_of(child_id);
    passed &= require(child_location &&
            child_location->parent_id == root_id &&
            child_location->sibling_index == 0,
        "Candidate did not reproduce Parent/Children hierarchy");
    const GameObject* child = candidate.game_objects.find(child_id);
    const auto* candidate_mesh = child
        ? child->component<MeshRendererComponent>() : nullptr;
    const auto* candidate_model = child
        ? child->component<ModelComponent>() : nullptr;
    passed &= require(candidate_mesh && candidate_model &&
            candidate_mesh->mesh().handle.uuid == "missing-mesh-uuid" &&
            candidate_mesh->material_ref().handle.uuid == "material-uuid" &&
            candidate_model->model_ref().uuid == "missing-model-uuid",
        "Candidate did not preserve resource UUIDs");
    passed &= require(candidate_model->runtime_instance() == nullptr,
        "Candidate created/restored a runtime ModelInstance");
    passed &= require(resolver_calls == 3 &&
            candidate.asset_bindings.size() == 3,
        "Candidate resource binding plan is incomplete");
    passed &= require(
        candidate.asset_bindings[0].state ==
            CandidateAssetBindingState::Missing &&
        candidate.asset_bindings[1].state ==
            CandidateAssetBindingState::Resolved &&
        candidate.asset_bindings[2].state ==
            CandidateAssetBindingState::Missing,
        "Resolved/Missing asset classification is incorrect");

    CandidateSceneState unchanged;
    unchanged.snapshot_version = 77;
    SceneAuthoringSnapshot duplicate = snapshot;
    duplicate.game_objects.push_back(duplicate.game_objects.front());
    const auto duplicate_result =
        build_candidate_scene_state(duplicate, unchanged);
    passed &= require(
        duplicate_result.status == CandidateSceneStateStatus::InvalidSnapshot &&
            unchanged.snapshot_version == 77 &&
            unchanged.game_objects.size() == 0,
        "Duplicate GameObjectId partially published a candidate");

    SceneAuthoringSnapshot missing_parent = snapshot;
    missing_parent.game_objects[1].parent_id =
        GameObjectId::from_string("absent-parent");
    passed &= require(
        build_candidate_scene_state(missing_parent, unchanged).status ==
            CandidateSceneStateStatus::InvalidSnapshot,
        "Missing Parent was accepted by candidate builder");

    SceneAuthoringSnapshot cycle = snapshot;
    cycle.game_objects[0].parent_id = child_id;
    cycle.game_objects[0].sibling_index = 0;
    passed &= require(
        build_candidate_scene_state(cycle, unchanged).status ==
            CandidateSceneStateStatus::InvalidSnapshot,
        "Hierarchy cycle was accepted by candidate builder");

    SceneAuthoringSnapshot invalid_uuid = snapshot;
    auto& invalid_mesh = std::get<MeshRendererSnapshot>(
        invalid_uuid.game_objects[1].components[1]);
    invalid_mesh.mesh_ref.uuid = "C:\\Project\\mesh.mesh";
    passed &= require(
        build_candidate_scene_state(invalid_uuid, unchanged).status ==
            CandidateSceneStateStatus::InvalidResourceUuid,
        "Resource path was accepted as a persistent UUID");

    CandidateSceneState unresolved;
    passed &= require(build_candidate_scene_state(snapshot, unresolved).success() &&
            unresolved.asset_bindings.front().state ==
                CandidateAssetBindingState::Unresolved,
        "Builder without Registry resolver did not retain unresolved UUID");

    return passed ? 0 : 1;
}

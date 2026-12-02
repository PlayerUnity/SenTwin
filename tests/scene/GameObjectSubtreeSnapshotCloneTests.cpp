#include "../../src/scene/GameObjectSubtreeSnapshot.h"

#include <iostream>

namespace {
using namespace sentwin::scene;

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

GameObjectSubtreeSnapshot make_snapshot() {
    GameObjectSubtreeSnapshot snapshot;
    snapshot.root_id = GameObjectId::from_string("source-root");
    snapshot.original_parent_id = GameObjectId::from_string("external-parent");
    snapshot.original_sibling_index = 3;
    snapshot.root.id = snapshot.root_id;
    snapshot.root.parent_id = snapshot.original_parent_id;
    snapshot.root.name = "Assembly";
    snapshot.root.active = false;
    Transform local;
    local.position = {1.0f, 2.0f, 3.0f};
    snapshot.root.components.emplace_back(TransformSnapshot{local});
    snapshot.root.components.emplace_back(
        ModelSnapshot{AssetHandle{"model-uuid"}});
    snapshot.root.components.emplace_back(BehaviorSnapshot{
        BehaviorTypeId{"behavior.follow"}, true,
        {{"internal_target", GameObjectId::from_string("source-child")},
         {"external_target", GameObjectId::from_string("external-target")},
         {"asset", BehaviorAssetUuid{"asset-uuid"}}}, 5});

    GameObjectSubtreeNodeSnapshot child;
    child.id = GameObjectId::from_string("source-child");
    child.parent_id = snapshot.root_id;
    child.name = "Part";
    MeshRendererSnapshot renderer;
    renderer.mesh_ref.uuid = "mesh-uuid";
    renderer.material_ref.uuid = "material-uuid";
    renderer.material.texture_slot = "texture-uuid";
    child.components.emplace_back(std::move(renderer));
    snapshot.root.children.push_back(std::move(child));
    return snapshot;
}
} // namespace

int main() {
    bool passed = true;
    const GameObjectSubtreeSnapshot source = make_snapshot();
    std::string error;
    auto first = clone_subtree_snapshot(source, "Assembly Copy", &error);
    passed &= require(first.has_value(), error.c_str());
    if (!first) return 1;
    passed &= require(
        validate_cloned_snapshot(
            source, first->snapshot, first->source_to_duplicate).success,
        "Cloned snapshot validation failed");
    passed &= require(first->source_to_duplicate.size() == 2,
                      "Clone mapping is incomplete");
    passed &= require(
        first->snapshot.root.parent_id == source.original_parent_id &&
            first->snapshot.root.children[0].parent_id == first->snapshot.root_id,
        "Internal/external IDs were remapped incorrectly");
    const auto& model =
        std::get<ModelSnapshot>(first->snapshot.root.components[1]);
    const auto& renderer = std::get<MeshRendererSnapshot>(
        first->snapshot.root.children[0].components[0]);
    passed &= require(
        model.model_ref.uuid == "model-uuid" &&
            renderer.mesh_ref.uuid == "mesh-uuid" &&
            renderer.material_ref.uuid == "material-uuid" &&
            renderer.material.texture_slot == "texture-uuid",
        "Clone changed resource UUIDs");
    const auto& behavior =
        std::get<BehaviorSnapshot>(first->snapshot.root.components[2]);
    passed &= require(
        std::get<GameObjectId>(behavior.serialized_properties[0].value) ==
            first->snapshot.root.children[0].id &&
        std::get<GameObjectId>(behavior.serialized_properties[1].value) ==
            GameObjectId::from_string("external-target") &&
        std::get<BehaviorAssetUuid>(behavior.serialized_properties[2].value).value ==
            "asset-uuid",
        "Behavior internal GameObjectId or resource identity was remapped incorrectly");

    const GameObjectSubtreeSnapshot reusable = first->snapshot;
    passed &= require(reusable.root_id == first->snapshot.root_id,
                      "Reusing a clone changed its stable IDs");
    auto second = clone_subtree_snapshot(source, "Assembly Copy 2", &error);
    passed &= require(
        second && second->snapshot.root_id != first->snapshot.root_id &&
            second->snapshot.root.children[0].id !=
                first->snapshot.root.children[0].id,
        "A new clone operation reused duplicate IDs");

    GameObjectIdRemap broken = first->source_to_duplicate;
    broken.erase(source.root.children[0].id);
    GameObjectSubtreeSnapshot invalid = source;
    passed &= require(!remap_internal_references(invalid, broken).success,
                      "Incomplete clone mapping was accepted");
    return passed ? 0 : 1;
}

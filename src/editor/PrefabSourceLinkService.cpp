#include "PrefabSourceLinkService.h"

#include "../scene/PrefabOverrideService.h"
#include "../scene/Scene.h"

#include <memory>

namespace sentwin::editor {
namespace {

PrefabSourceLinkResult fail(PrefabSourceLinkStatus status, std::string diagnostic) {
    PrefabSourceLinkResult result;
    result.status = status;
    result.diagnostic = std::move(diagnostic);
    return result;
}

} // namespace

PrefabSourceLinkResult PrefabSourceLinkService::link_existing_subtree(
    Scene& scene,
    const sentwin::assets::PrefabCreationResult& creation,
    std::uint64_t source_generation) {
    if (!creation.success() || !creation.prefab_data)
        return fail(PrefabSourceLinkStatus::InvalidCreationResult,
            "Prefab file and Registry must both be committed before linking");

    const auto& prefab = *creation.prefab_data;
    sentwin::scene::PrefabInstanceIdentity identity;
    identity.prefab_asset_uuid = creation.prefab_asset_uuid;
    identity.nodes.reserve(prefab.nodes.size());
    const auto nested_owners = sentwin::scene::prefab_nested_owners(prefab);
    for (const auto& node : prefab.nodes) {
        if (nested_owners.contains(node.id.value)) continue;
        GameObjectId object_id;
        for (const auto& [candidate, node_id] : creation.game_object_to_prefab_node) {
            if (node_id == node.id) { object_id = candidate; break; }
        }
        if (!object_id.valid() || !scene.game_object(object_id))
            return fail(PrefabSourceLinkStatus::TargetMissing,
                "A source GameObject from the Prefab mapping no longer exists");
        if (scene.prefab_instance_link(object_id))
            return fail(PrefabSourceLinkStatus::AlreadyLinked,
                "A source GameObject is already linked to a Prefab instance");
        identity.nodes.push_back({node.id, object_id});
        if (node.id == prefab.root_node_id) identity.instance_root_id = object_id;
    }

    const auto valid = sentwin::scene::validate_prefab_instance_identity(prefab, identity);
    if (!valid.success())
        return fail(PrefabSourceLinkStatus::InvalidIdentity, valid.diagnostic);

    auto baseline = std::make_shared<sentwin::scene::PrefabData>(prefab);
    const bool attached = nested_owners.empty()
        ? scene.attach_prefab_instance(identity, false, std::move(baseline), source_generation)
        : scene.attach_nested_prefab_source(identity, std::move(baseline), source_generation,
            creation.game_object_to_prefab_node);
    if (!attached)
        return fail(PrefabSourceLinkStatus::AttachFailed,
            "Scene rejected the Prefab instance identity");

    const auto overrides = sentwin::scene::inspect_prefab_overrides(
        scene, identity.instance_root_id);
    if (!overrides || !overrides->entries.empty()) {
        scene.detach_prefab_instance(identity.instance_root_id);
        return fail(PrefabSourceLinkStatus::BaselineMismatch,
            !overrides ? "Cannot inspect the saved Prefab baseline" :
            "The source subtree differs from the saved Prefab baseline at " +
                overrides->entries.front().property_id);
    }

    PrefabSourceLinkResult result;
    result.status = PrefabSourceLinkStatus::Success;
    result.identity = std::move(identity);
    return result;
}

} // namespace sentwin::editor

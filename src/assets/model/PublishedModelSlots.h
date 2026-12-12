#pragma once

#include "../artifact/ModelContainerArtifact.h"
#include "../../scene/EmbeddedModelMesh.h"

#include <map>

namespace sentwin::assets {

// The package owns the model container. Mesh and slot IDs identify its
// immutable ranges, so resolving them never goes through the file Registry.
class PublishedModelSlots {
public:
    explicit PublishedModelSlots(const ModelContainerIndex& index)
        : model_(index.model_ref.uuid), prefab_(index.prefab.uuid), skeleton_(index.skeleton_ref) {
        for (std::size_t i = 0; i < index.meshes.size(); ++i)
            slots_.emplace(index.meshes[i].mesh_ref.uuid, index.prefab.mesh_slots.at(i));
        if (skeleton_.valid())
            for (std::size_t i = 0; i < index.nodes.size(); ++i)
                for (const auto mesh : index.nodes[i].mesh_indices)
                    if (index.meshes.at(mesh).skinned)
                        skin_owners_.emplace(index.meshes[mesh].mesh_ref.uuid, index.prefab.node_ids.at(i));
    }

    bool contains(const scene::EmbeddedModelMesh& binding) const {
        if (binding.model.uuid != model_ || binding.prefab.uuid != prefab_) return false;
        bool has_skin = false;
        for (const auto& slot : binding.slots) {
            const auto mesh = slots_.find(slot.mesh.uuid);
            if (mesh == slots_.end() || slot.submesh_index >= mesh->second.size() ||
                mesh->second[slot.submesh_index] != slot.slot_id) return false;
            if (const auto owner = skin_owners_.find(slot.mesh.uuid); owner != skin_owners_.end()) {
                if (binding.skeleton != skeleton_ || binding.skin_owner != owner->second) return false;
                has_skin = true;
            }
        }
        return has_skin == binding.skeleton.valid();
    }

private:
    std::string model_, prefab_;
    AssetHandle skeleton_;
    std::map<std::string, std::vector<std::string>> slots_;
    std::map<std::string, std::string> skin_owners_;
};

} // namespace sentwin::assets

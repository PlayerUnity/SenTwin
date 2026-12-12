#pragma once

#include "SkeletonAsset.h"
#include "AnimationAsset.h"
#include "../artifact/ModelContainerArtifact.h"

namespace sentwin::assets {

inline bool validate_skeleton_container(const SkeletonAsset& skeleton, const ModelContainerIndex& model,
    std::string* error) {
    const auto reject = [&](const char* why) { if (error) *error = why; return false; };
    if (!skeleton.validate(error)) return false;
    if (skeleton.handle != model.skeleton_ref || skeleton.model != model.model_ref ||
        skeleton.prefab.uuid != model.prefab.uuid || model.prefab.node_ids.size() != model.nodes.size())
        return reject("Skeleton identity disagrees with the Model container");
    std::map<std::string_view, std::size_t> nodes;
    std::vector<glm::mat4> world(model.nodes.size());
    for (std::size_t i = 0; i < model.nodes.size(); ++i) {
        nodes.emplace(model.prefab.node_ids[i], i);
        const auto& node = model.nodes[i];
        world[i] = node.parent_index == kInvalidModelNodeIndex ? node.local_transform :
            world.at(node.parent_index) * node.local_transform;
    }
    const auto same_matrix = [](const glm::mat4& lhs, const glm::mat4& rhs) {
        if (!valid_skin_matrix(lhs) || !valid_skin_matrix(rhs)) return false;
        for (unsigned c = 0; c < 4; ++c)
            for (unsigned r = 0; r < 4; ++r)
                if (std::abs(lhs[c][r] - rhs[c][r]) > 1e-4f * std::max(1.f, std::abs(lhs[c][r]))) return false;
        return true;
    };
    std::set<std::string_view> bone_ids;
    for (const auto& bone : skeleton.bones) bone_ids.insert(bone.node);
    for (const auto& bone : skeleton.bones) {
        const auto index = nodes.find(bone.node);
        if (index == nodes.end() || !same_matrix(world[index->second], bone.bind_model))
            return reject("Skeleton bone is missing or differs from the model bind pose");
        auto parent = model.nodes[index->second].parent_index;
        while (parent != kInvalidModelNodeIndex && !bone_ids.contains(model.prefab.node_ids.at(parent)))
            parent = model.nodes.at(parent).parent_index;
        if ((parent == kInvalidModelNodeIndex ? std::string_view{} : model.prefab.node_ids.at(parent)) != bone.parent)
            return reject("Skeleton parent differs from the source hierarchy");
    }
    if (std::ranges::count(model.meshes, true, &ModelContainerMeshEntry::skinned) !=
            static_cast<std::ptrdiff_t>(skeleton.meshes.size()))
        return reject("Skeleton and Model mesh counts differ");
    for (const auto& binding : skeleton.meshes) {
        const auto owner = nodes.find(binding.owner_node);
        const auto mesh = std::ranges::find(model.meshes, binding.mesh, &ModelContainerMeshEntry::mesh_ref);
        if (owner == nodes.end() || mesh == model.meshes.end() || !mesh->skinned ||
            !same_matrix(world[owner->second], binding.bind_model))
            return reject("Skeleton mesh owner or bind transform is invalid");
        const auto index = static_cast<uint32_t>(mesh - model.meshes.begin());
        for (std::size_t i = 0; i < model.nodes.size(); ++i) {
            const auto& indices = model.nodes[i].mesh_indices;
            if ((std::ranges::find(indices, index) != indices.end()) != (i == owner->second))
                return reject("Skeleton mesh must belong only to its recorded owner");
        }
        for (const auto& joint : binding.joints)
            for (auto p = static_cast<uint32_t>(nodes.at(joint.bone)); p != kInvalidModelNodeIndex; p = model.nodes.at(p).parent_index)
                if (p == owner->second) return reject("Skinned renderer contains a joint ancestor");
    }
    return true;
}

inline bool validate_animation_container(const AnimationAsset& clip, const SkeletonAsset& skeleton,
    const ModelContainerIndex& model) {
    if (!clip.binds(skeleton)) return false;
    for (const auto& mesh : skeleton.meshes) {
        const auto owner = std::ranges::find(model.prefab.node_ids, mesh.owner_node);
        if (owner == model.prefab.node_ids.end()) return false;
        for (auto p = static_cast<uint32_t>(owner - model.prefab.node_ids.begin()); p != kInvalidModelNodeIndex;
             p = model.nodes.at(p).parent_index)
            if (std::ranges::find(clip.tracks, model.prefab.node_ids.at(p), &AnimationTrack::bone) != clip.tracks.end())
                return false;
    }
    return true;
}
} // namespace sentwin::assets

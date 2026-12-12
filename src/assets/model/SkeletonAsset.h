#pragma once

#include "ModelAsset.h"
#include "ModelMeshAsset.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <span>

namespace sentwin::assets {

inline constexpr std::size_t kSkinBoneLimit = 64;
inline constexpr std::size_t kSkinVertexLimit = 65536;

inline bool valid_skin_matrix(const glm::mat4& value) {
    for (unsigned column = 0; column < 4; ++column)
        for (unsigned row = 0; row < 4; ++row)
            if (!std::isfinite(value[column][row])) return false;
    const float determinant = glm::determinant(glm::mat3(value));
    return std::isfinite(determinant) && std::abs(determinant) > 1e-8f &&
        std::abs(value[0][3]) < 1e-5f && std::abs(value[1][3]) < 1e-5f &&
        std::abs(value[2][3]) < 1e-5f && std::abs(value[3][3] - 1.f) < 1e-5f;
}

struct SkeletonBone {
    // The stable generated Prefab node UUID also identifies the joint.
    std::string node;
    std::string parent;
    glm::mat4 bind_model{1.f};
};

struct SkinJoint {
    std::string bone;
    glm::mat4 inverse_bind{1.f};
};

struct SkinMeshBinding {
    AssetHandle mesh;
    std::string owner_node;
    glm::mat4 bind_model{1.f};
    // Vertex indices are slots into this table, ordered by stable Bone ID.
    std::vector<SkinJoint> joints;
};

struct SkeletonAsset {
    AssetHandle handle;
    std::string name;
    AssetHandle model;
    AssetHandle prefab;
    std::vector<SkeletonBone> bones;
    std::vector<SkinMeshBinding> meshes;

    bool validate(std::string* error = nullptr) const {
        const auto reject = [&](const char* why) { if (error) *error = why; return false; };
        if (!handle.valid() || !model.valid() || !prefab.valid() || handle == model || handle == prefab ||
            model == prefab || bones.empty() || bones.size() > kSkinBoneLimit || meshes.empty())
            return reject("Invalid Skeleton identity or bone budget");
        std::map<std::string_view, glm::mat4> used;
        for (const auto& bone : bones)
            if (bone.node.empty() || bone.node == bone.parent || (!bone.parent.empty() && !used.contains(bone.parent)) ||
                !valid_skin_matrix(bone.bind_model) || !used.emplace(bone.node, bone.bind_model).second)
                return reject("Invalid, duplicate or unparented Skeleton bone");
        std::set<std::string> mesh_ids;
        for (const auto& mesh : meshes) {
            if (!mesh.mesh.valid() || !mesh_ids.insert(mesh.mesh.uuid).second || mesh.owner_node.empty() ||
                !valid_skin_matrix(mesh.bind_model) || mesh.joints.empty() || mesh.joints.size() > bones.size())
                return reject("Invalid Skeleton mesh binding");
            std::string_view previous;
            for (const auto& joint : mesh.joints) {
                const auto bone = used.find(joint.bone);
                if (joint.bone <= previous || bone == used.end() || !valid_skin_matrix(joint.inverse_bind))
                    return reject("Invalid Skeleton palette or inverse bind matrix");
                previous = joint.bone;
                const auto bind = bone->second * joint.inverse_bind;
                for (unsigned c = 0; c < 4; ++c)
                    for (unsigned r = 0; r < 4; ++r)
                        if (!std::isfinite(bind[c][r]) ||
                            std::abs(bind[c][r] - mesh.bind_model[c][r]) > 1e-3f * std::max(1.f, std::abs(mesh.bind_model[c][r])))
                            return reject("Inverse bind does not reproduce the mesh bind pose");
            }
        }
        return true;
    }
};

inline bool valid_skin_weights(const MeshVertexStreams& vertices, std::size_t palette_size) {
    if (vertices.positions.empty() || vertices.positions.size() > kSkinVertexLimit ||
        vertices.bone_weights.size() != vertices.positions.size() || vertices.bone_indices.size() != vertices.positions.size())
        return false;
    for (std::size_t i = 0; i < vertices.positions.size(); ++i) {
        float sum = 0.f;
        for (unsigned j = 0; j < 4; ++j) {
            const float weight = vertices.bone_weights[i][j];
            if (!std::isfinite(weight) || weight < 0.f || vertices.bone_indices[i][j] >= palette_size) return false;
            sum += weight;
        }
        if (std::abs(sum - 1.f) > 1e-4f) return false;
    }
    return true;
}

inline glm::vec3 skin_position(const MeshVertexStreams& vertices, std::size_t i, std::span<const glm::mat4> palette) {
    glm::vec4 position(0.f);
    for (unsigned j = 0; j < 4; ++j)
        position += vertices.bone_weights[i][j] * (palette[vertices.bone_indices[i][j]] * glm::vec4(vertices.positions[i], 1.f));
    return glm::vec3(position);
}

} // namespace sentwin::assets

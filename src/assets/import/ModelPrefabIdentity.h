#pragma once

#include "ModelSourceMeta.h"
#include "../AssetUuid.h"

#include <algorithm>
#include <array>
#include <bit>
#include <map>
#include <set>
#include <span>
#include <unordered_map>

namespace sentwin::assets::model_prefab_identity {

class EvidenceDigest {
public:
    void add(uint32_t value) {
        for (int i = 0; i < 4; ++i) {
            hash_ ^= static_cast<uint8_t>(value >> (i * 8));
            hash_ *= 1099511628211ull;
        }
    }
    void add(float value) { add(std::bit_cast<uint32_t>(value == 0 ? 0.f : value)); }
    void add(uint64_t value) {
        add(static_cast<uint32_t>(value));
        add(static_cast<uint32_t>(value >> 32));
    }
    void add(std::string_view value) {
        add(static_cast<uint32_t>(value.size()));
        for (unsigned char byte : value) {
            hash_ ^= byte;
            hash_ *= 1099511628211ull;
        }
    }
    uint64_t value() const { return hash_; }
    std::string get() const { return std::to_string(value()); }
private:
    uint64_t hash_ = 14695981039346656037ull;
};

inline std::string combined(std::vector<std::string> tokens) {
    std::ranges::sort(tokens);
    EvidenceDigest digest;
    for (const auto& token : tokens) digest.add(token);
    return digest.get();
}

inline std::string range_evidence(const MeshAsset& mesh, const SubMesh& range) {
    // Triangle order and cyclic vertex order are importer implementation details.
    // Include local positions and winding, independently of Chunk/LOD sorting.
    std::vector<uint64_t> triangles;
    triangles.reserve(range.index_count / 3);
    const auto& positions = mesh.geometry.vertices.positions;
    for (size_t i = range.first_index; i + 2 < size_t(range.first_index) + range.index_count; i += 3) {
        std::array<std::array<float, 3>, 3> vertices;
        for (size_t k = 0; k < 3; ++k) {
            const auto& p = positions.at(static_cast<size_t>(
                int64_t(mesh.geometry.indices.at(i + k)) + range.base_vertex));
            vertices[k] = {p.x, p.y, p.z};
        }
        const auto first = std::min_element(vertices.begin(), vertices.end());
        std::rotate(vertices.begin(), first, vertices.end());
        EvidenceDigest digest;
        for (const auto& vertex : vertices)
            for (float axis : vertex) digest.add(axis);
        triangles.push_back(digest.value());
    }
    std::ranges::sort(triangles);
    EvidenceDigest digest;
    for (auto triangle : triangles) digest.add(triangle);
    return digest.get();
}

inline std::string material_evidence(const MaterialAsset& material) {
    EvidenceDigest digest;
    for (const auto factor : {material.base_color.r, material.base_color.g,
            material.base_color.b, material.base_color.a, material.metallic,
            material.roughness, material.emissive.x, material.emissive.y,
            material.emissive.z, material.alpha_cutoff, material.normal_scale,
            material.occlusion_strength}) digest.add(factor);
    digest.add(static_cast<uint32_t>(material.alpha_mode));
    digest.add(static_cast<uint32_t>(material.double_sided));
    return digest.get();
}

// Map only 1:1 evidence groups. Never use a path or a compacted array ordinal
// to break a tie in an edited source. The ordinal is admissible only when the
// source, structural dependencies, settings and ordered evidence are unchanged.
inline bool match(
    std::string_view kind, const std::vector<ModelIdentityEvidence>& previous,
    std::vector<ModelIdentityEvidence>& next, bool same_input, std::string* error) {
    const auto reject = [&] {
        if (error) *error = "Model Prefab identity conflict (" + std::string(kind) +
            "): source, geometry and binding evidence cannot prove a one-to-one match";
        return false;
    };
    std::map<std::string, size_t> old_keys, new_keys;
    for (size_t i = 0; i < previous.size(); ++i)
        if (!previous[i].source_key.empty() && !old_keys.emplace(previous[i].source_key, i).second)
            return reject();
    for (size_t i = 0; i < next.size(); ++i)
        if (!next[i].source_key.empty() && !new_keys.emplace(next[i].source_key, i).second)
            return reject();

    if (same_input && previous.size() == next.size() &&
        std::ranges::equal(previous, next, [](const auto& a, const auto& b) {
            return a.source_key == b.source_key && a.content == b.content &&
                a.context == b.context && a.anchor == b.anchor;
        })) {
        for (size_t i = 0; i < next.size(); ++i) next[i].id = previous[i].id;
        return true;
    }

    std::set<size_t> used;
    for (const auto& [key, index] : new_keys) {
        if (auto old = old_keys.find(key); old != old_keys.end()) {
            next[index].id = previous[old->second].id;
            used.insert(old->second);
        }
    }
    using Signature = std::pair<std::string, std::string>;
    std::map<Signature, std::vector<size_t>> old_groups, new_groups;
    for (size_t i = 0; i < previous.size(); ++i)
        if (!used.contains(i) && previous[i].source_key.empty())
            old_groups[{previous[i].content, previous[i].context}].push_back(i);
    for (size_t i = 0; i < next.size(); ++i)
        if (next[i].id.empty() && next[i].source_key.empty())
            new_groups[{next[i].content, next[i].context}].push_back(i);
    for (const auto& [key, indices] : new_groups) {
        const auto old = old_groups.find(key);
        if (old == old_groups.end()) continue;
        if (indices.size() != 1 || old->second.size() != 1) return reject();
        next[indices.front()].id = previous[old->second.front()].id;
        used.insert(old->second.front());
    }
    // A material can change factors while its declared name and uniquely
    // proven geometry bindings stay the same. Neither is sufficient alone.
    std::map<std::string, std::vector<size_t>> old_anchors, new_anchors;
    for (size_t i = 0; i < previous.size(); ++i)
        if (!used.contains(i) && previous[i].source_key.empty() && !previous[i].anchor.empty())
            old_anchors[previous[i].anchor].push_back(i);
    for (size_t i = 0; i < next.size(); ++i)
        if (next[i].id.empty() && next[i].source_key.empty() && !next[i].anchor.empty())
            new_anchors[next[i].anchor].push_back(i);
    for (const auto& [anchor, indices] : new_anchors) {
        const auto old = old_anchors.find(anchor);
        if (old == old_anchors.end()) continue;
        if (indices.size() != 1 || old->second.size() != 1) return reject();
        next[indices.front()].id = previous[old->second.front()].id;
        used.insert(old->second.front());
    }
    const bool unknown_old = std::ranges::any_of(old_groups, [&](const auto& entry) {
        return std::ranges::any_of(entry.second, [&](size_t i) { return !used.contains(i); });
    });
    const bool unknown_new = std::ranges::any_of(next, [](const auto& item) {
        return item.id.empty() && item.source_key.empty();
    });
    if (unknown_old && unknown_new) return reject();
    for (auto& item : next)
        if (item.id.empty()) item.id = generate_asset_uuid();
    return true;
}

inline bool prepare(
    const ModelImportResult& result, ModelSourceMeta& meta, bool same_input,
    bool legacy_positions_proven, std::string* error) {
    const auto& model = *result.model;
    std::unordered_map<std::string, size_t> mesh_index;
    std::vector<ModelIdentityEvidence> meshes, materials, nodes(model.nodes.size()), slots;
    std::vector<std::vector<std::string>> range_digests;
    for (const auto& mesh : result.meshes) {
        mesh_index.emplace(mesh->handle.uuid, meshes.size());
        auto& ranges = range_digests.emplace_back();
        for (const auto& range : mesh->submeshes) ranges.push_back(range_evidence(*mesh, range));
        meshes.push_back({{}, {}, combined(ranges), {}});
    }
    // Postorder subtree evidence, independent of display names and sibling order.
    std::vector<std::string> local_evidence(model.nodes.size());
    const auto collect = [&](const auto& visit, uint32_t i) -> std::string {
        const auto& node = model.nodes[i];
        EvidenceDigest local;
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r) local.add(node.local_transform[c][r]);
        local_evidence[i] = local.get();
        std::vector<std::string> parts;
        for (const auto& mesh : node.mesh_refs)
            parts.push_back("mesh:" + meshes.at(mesh_index.at(mesh.uuid)).content);
        for (auto child : node.children) parts.push_back("child:" + visit(visit, child));
        nodes[i].content = combined(std::move(parts));
        if (i < result.persistent_node_keys.size() && !result.persistent_node_keys[i].empty())
            nodes[i].source_key = "source:" + result.persistent_node_keys[i];
        return local.get() + ":" + nodes[i].content;
    };
    collect(collect, model.root_node);
    const auto contextualize = [&](const auto& visit, uint32_t i, const std::string& parent) -> void {
        const auto& node = model.nodes[i];
        nodes[i].context = combined({parent, local_evidence[i]});
        if (node.mesh_refs.empty() && node.local_transform != glm::mat4(1))
            nodes[i].anchor = combined({nodes[i].context, node.name});
        const auto ancestry = nodes[i].source_key.empty() ? nodes[i].context : nodes[i].source_key;
        for (auto child : node.children) visit(visit, child, ancestry);
    };
    contextualize(contextualize, model.root_node, "model");
    if (nodes[model.root_node].source_key.empty())
        nodes[model.root_node].source_key = "model root";

    const bool first = meta.prefab_identities.empty();
    if (!match("nodes", meta.prefab_identities["nodes"], nodes, same_input, error)) return false;
    std::vector<std::vector<std::string>> owners(meshes.size());
    for (size_t i = 0; i < model.nodes.size(); ++i)
        for (const auto& handle : model.nodes[i].mesh_refs)
            owners[mesh_index.at(handle.uuid)].push_back(nodes[i].id);
    for (size_t i = 0; i < meshes.size(); ++i) meshes[i].context = combined(std::move(owners[i]));
    if (!match("meshes", meta.prefab_identities["meshes"], meshes, same_input, error)) return false;
    const auto preserve_legacy = [&](auto& records, const auto& ids, const char* kind) {
        if (!first || ids.empty()) return true;
        if (!legacy_positions_proven || ids.size() != records.size()) {
            if (error) *error = std::string("Model Prefab cannot prove legacy ") + kind +
                " identities. Reimport the previously published source and settings before editing.";
            return false;
        }
        for (size_t i = 0; i < ids.size(); ++i) records[i].id = ids[i];
        return true;
    };
    if (!preserve_legacy(meshes, meta.mesh_artifact_uuids, "Mesh")) return false;
    std::map<std::string, std::vector<std::string>> usages;
    for (size_t i = 0; i < meshes.size(); ++i)
        for (size_t j = 0; j < result.meshes[i]->submeshes.size(); ++j) {
            const auto& range = result.meshes[i]->submeshes[j];
            if (range.material_ref.valid())
                usages[range.material_ref.uuid].push_back(meshes[i].id + ":" + range_digests[i][j]);
            slots.push_back({{}, {}, range_digests[i][j], meshes[i].id});
        }
    for (const auto& material : result.materials) {
        auto& bindings = usages[material->handle.uuid];
        const auto context = combined(bindings);
        materials.push_back({{}, {}, material_evidence(*material), context,
            bindings.empty() ? std::string{} : combined({material->name, context})});
    }
    if (!match("materials", meta.prefab_identities["materials"], materials, same_input, error) ||
        !preserve_legacy(materials, meta.material_artifact_uuids, "Material") ||
        !match("slots", meta.prefab_identities["slots"], slots, same_input, error))
        return false;

    const auto assign_ids = [](const auto& identities, auto& ids) {
        ids.clear();
        for (const auto& item : identities) ids.push_back(item.id);
    };
    assign_ids(meshes, meta.mesh_artifact_uuids);
    assign_ids(materials, meta.material_artifact_uuids);
    meta.prefab_identities["nodes"] = std::move(nodes);
    meta.prefab_identities["meshes"] = std::move(meshes);
    meta.prefab_identities["materials"] = std::move(materials);
    meta.prefab_identities["slots"] = std::move(slots);
    if (meta.model_prefab_uuid.empty()) meta.model_prefab_uuid = generate_asset_uuid();
    return true;
}

} // namespace sentwin::assets::model_prefab_identity

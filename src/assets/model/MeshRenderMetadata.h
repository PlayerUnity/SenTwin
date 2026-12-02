#pragma once

#include "ModelMeshAsset.h"
#include <algorithm>
#include <memory>

namespace sentwin::assets {

// Immutable CPU topology only: no vertex payload, Vulkan object, residency or
// resource owner. Can outlive both the loaded MeshAsset and a GPU allocation.
struct MeshRenderMetadata {
    struct Chunk { Aabb bounds; std::uint32_t lowest_lod = 0; };
    AssetHandle handle;
    std::string name;
    std::uint32_t index_count = 0;
    std::uint32_t texcoord_set_count = 1;
    std::vector<SubMesh> submeshes;
    std::vector<Chunk> chunks;
};

inline std::shared_ptr<const MeshRenderMetadata> make_mesh_render_metadata(const MeshAsset& source) {
    auto result=std::make_shared<MeshRenderMetadata>();
    result->handle=source.handle; result->name=source.name;
    result->index_count=static_cast<std::uint32_t>(source.geometry.indices.size());
    result->texcoord_set_count=source.geometry.vertices.texcoord1.empty()?1u:2u;
    result->submeshes=source.submeshes;
    result->chunks.reserve(source.chunks.size());
    for(const auto& chunk:source.chunks) {
        std::uint32_t lowest=0;
        for(const auto& lod:chunk.lods)lowest=std::max(lowest,lod.level);
        result->chunks.push_back({chunk.bounds,lowest});
    }
    return result;
}
} // namespace sentwin::assets

#pragma once

#include "DirectionalShadowViewBuilder.h"
#include "SceneRenderData.h"

#include <cstdint>
#include <compare>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace sentwin::scene {

inline constexpr std::uint32_t kWholeMeshShadowChunkIndex =
    std::numeric_limits<std::uint32_t>::max();

enum class ShadowCasterKind : std::uint8_t {
    Primitive,
    MeshRenderer,
    ModelMesh,
    ModelChunkIndexed,
};

struct ShadowCasterKey {
    GameObjectId game_object_id;
    std::string mesh_uuid;
    std::uint32_t chunk_index = kWholeMeshShadowChunkIndex;
    std::uint32_t node_index = kInvalidRenderProxyNodeIndex;
    std::uint32_t submesh_index = 0;
    std::uint32_t mesh_binding_index = 0;

    auto operator<=>(const ShadowCasterKey&) const = default;
};

// A residency snapshot supplied by the existing streaming system. The
// collector never queries caches and never creates residency demand.
struct ShadowResidentChunkLod {
    std::uint32_t lod = 0;
    std::uint32_t first_index = 0;
    std::uint32_t index_count = 0;
};

struct ShadowChunkLodState {
    std::string mesh_uuid;
    std::uint32_t chunk_index = 0;
    std::uint32_t target_lod = 0;
    std::optional<std::uint32_t> last_valid_lod;
    std::optional<std::uint32_t> outline_lod;
    std::vector<ShadowResidentChunkLod> resident_lods;
    std::string content_version;
    std::uint32_t submesh_index=0;
    AssetHandle material_ref;
};

struct ShadowCaster {
    ShadowCasterKey key;
    ShadowCasterKind kind = ShadowCasterKind::MeshRenderer;
    glm::mat4 world_transform{1.0f};
    Aabb world_bounds = Aabb::invalid();
    AssetHandle material_ref;
    std::uint32_t node_index = kInvalidRenderProxyNodeIndex;
    std::uint32_t first_index = 0;
    std::uint32_t index_count = 0;
    std::uint32_t selected_lod = 0;
    std::uint32_t mesh_binding_index=0,submesh_index=0;
};

struct ShadowCasterStats {
    std::uint32_t caster_count = 0;
    std::uint32_t culled_caster_count = 0;
    std::uint32_t shadow_chunk_count = 0;
    std::uint32_t instance_count = 0;
};

struct ShadowCasterList {
    std::vector<ShadowCaster> casters;
    ShadowCasterStats stats;
};

struct ShadowCasterCollectInput {
    const SceneRenderData& render_data;
    const DirectionalShadowView& shadow_view;
    std::span<const ShadowChunkLodState> chunk_lod_states{};
};

class ShadowCasterCollector {
public:
    // Frame-scoped, all-Scene candidates. Never the camera-visible list.
    static ShadowCasterList prepare(const SceneRenderData&,
        std::span<const ShadowChunkLodState> = {});
    static ShadowCasterList filter(const ShadowCasterList&, const DirectionalShadowView&);
    // Indices borrow the unchanged candidate array, in the same order as
    // filter(). Only callers that need an owning list (Directional) copy it.
    static std::vector<std::size_t> filter_indices(const ShadowCasterList&,
        const DirectionalShadowView&, ShadowCasterList* owning = nullptr);
    static ShadowCasterList collect(
        const ShadowCasterCollectInput& input);
};

} // namespace sentwin::scene

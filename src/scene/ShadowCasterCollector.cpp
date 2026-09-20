#include "ShadowCasterCollector.h"

#include <algorithm>
#include <set>

namespace nexus::scene {
namespace {

bool is_primitive(const std::string& uuid) {
    return uuid.starts_with("mesh:primitive:");
}

bool visible_to_shadow(const DirectionalShadowView& view,
                       const Aabb& bounds) {
    return view.valid && bounds.valid() &&
        view.light_frustum.intersects(bounds);
}

const ShadowChunkLodState* find_chunk_state(
    std::span<const ShadowChunkLodState> states,
    const std::string& mesh_uuid,
    std::uint32_t chunk_index) {
    const auto found = std::find_if(states.begin(), states.end(),
        [&](const ShadowChunkLodState& state) {
            return state.mesh_uuid == mesh_uuid &&
                state.chunk_index == chunk_index;
        });
    return found == states.end() ? nullptr : &*found;
}

const ShadowResidentChunkLod* find_resident(
    const ShadowChunkLodState& state,
    std::uint32_t lod) {
    const auto found = std::find_if(
        state.resident_lods.begin(), state.resident_lods.end(),
        [&](const ShadowResidentChunkLod& resident) {
            return resident.lod == lod && resident.index_count != 0;
        });
    return found == state.resident_lods.end() ? nullptr : &*found;
}

const ShadowResidentChunkLod* select_lod(
    const ShadowChunkLodState& state) {
    if (const auto* target = find_resident(state, state.target_lod))
        return target;
    if (state.last_valid_lod) {
        if (const auto* previous = find_resident(
                state, *state.last_valid_lod))
            return previous;
    }
    if (state.outline_lod)
        return find_resident(state, *state.outline_lod);
    return nullptr;
}

} // namespace

ShadowCasterList ShadowCasterCollector::collect(
    const ShadowCasterCollectInput& input) {
    ShadowCasterList result;
    if (!input.shadow_view.valid) return result;

    std::set<ShadowCasterKey> emitted;
    std::set<GameObjectId> instances;
    auto emit = [&](ShadowCaster caster) {
        if (!emitted.insert(caster.key).second) return;
        instances.insert(caster.key.game_object_id);
        if (caster.kind == ShadowCasterKind::ModelChunkIndexed)
            ++result.stats.shadow_chunk_count;
        result.casters.push_back(std::move(caster));
    };

    for (const SceneMeshRenderData& mesh :
         input.render_data.mesh_renderers) {
        if (!mesh.active || !mesh.mesh_ready ||
            !mesh.mesh_ref.valid() || !mesh.world_bounds.valid())
            continue;
        if (!visible_to_shadow(input.shadow_view, mesh.world_bounds)) {
            ++result.stats.culled_caster_count;
            continue;
        }
        emit({
            {mesh.game_object_id, mesh.mesh_ref.uuid,
             kWholeMeshShadowChunkIndex},
            is_primitive(mesh.mesh_ref.uuid)
                ? ShadowCasterKind::Primitive
                : ShadowCasterKind::MeshRenderer,
            mesh.world_transform,
            mesh.world_bounds
        });
    }

    for (const ModelRenderProxy& model : input.render_data.models) {
        if (!model.active || model.runtime_detached ||
            !model.render_ready)
            continue;
        for (const RenderProxyMeshRange& range : model.mesh_ranges) {
            if (!range.mesh_ref.valid() || !range.geometry_ready ||
                range.node_index >= model.nodes.size())
                continue;
            const RenderProxyNode& node = model.nodes[range.node_index];
            if (range.chunk_world_bounds.empty()) {
                if (!node.world_bounds.valid()) continue;
                if (!visible_to_shadow(
                        input.shadow_view, node.world_bounds)) {
                    ++result.stats.culled_caster_count;
                    continue;
                }
                emit({
                    {model.game_object_id, range.mesh_ref.uuid,
                     kWholeMeshShadowChunkIndex},
                    ShadowCasterKind::ModelMesh,
                    node.transform,
                    node.world_bounds,
                    range.material_key,
                    range.node_index,
                    range.first_index,
                    range.index_count,
                    0
                });
                continue;
            }

            // Chunk bounds are attached only to the first range for a mesh
            // binding. One indexed draw is emitted per selected chunk LOD.
            for (std::uint32_t chunk = 0;
                 chunk < range.chunk_world_bounds.size(); ++chunk) {
                const Aabb& bounds = range.chunk_world_bounds[chunk];
                if (!visible_to_shadow(input.shadow_view, bounds)) {
                    ++result.stats.culled_caster_count;
                    continue;
                }
                const ShadowChunkLodState* state = find_chunk_state(
                    input.chunk_lod_states, range.mesh_ref.uuid, chunk);
                if (state == nullptr) continue;
                const ShadowResidentChunkLod* selected = select_lod(*state);
                if (selected == nullptr) continue;
                emit({
                    {model.game_object_id, range.mesh_ref.uuid, chunk},
                    ShadowCasterKind::ModelChunkIndexed,
                    node.transform,
                    bounds,
                    range.material_key,
                    range.node_index,
                    selected->first_index,
                    selected->index_count,
                    selected->lod
                });
            }
        }
    }

    result.stats.caster_count =
        static_cast<std::uint32_t>(result.casters.size());
    result.stats.instance_count =
        static_cast<std::uint32_t>(instances.size());
    return result;
}

} // namespace nexus::scene

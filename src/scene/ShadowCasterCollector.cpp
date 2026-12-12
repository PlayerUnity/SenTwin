#include "ShadowCasterCollector.h"
#include "../core/FrameDiagnostics.h"

#include <algorithm>
#include <set>
#include <map>
#include <tuple>

namespace sentwin::scene {
namespace {

bool is_primitive(const std::string& uuid) {
    return uuid.starts_with("mesh:primitive:");
}

bool visible_to_shadow(const DirectionalShadowView& view,
                       const Aabb& bounds) {
    core::diagnostics::count(core::diagnostics::Counter::ShadowFrustumTests);
    return view.valid && bounds.valid() &&
        view.light_frustum.intersects(bounds);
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

template<class Visible, class Culled>
void visit_shadow_view(const ShadowCasterList& candidates, const DirectionalShadowView& view,
    Visible visible, Culled culled) {
    if (!view.valid) return;
    for (std::size_t i = 0; i < candidates.casters.size(); ++i) {
        const auto& caster = candidates.casters[i];
        core::diagnostics::count(core::diagnostics::Counter::ShadowCandidateFilterVisit);
        if (visible_to_shadow(view, caster.world_bounds)) visible(i, caster);
        else culled();
    }
}

void copy_caster(ShadowCasterList& result, std::set<GameObjectId>& instances,
    const ShadowCaster& caster) {
    namespace fd=core::diagnostics;
    if(fd::state.detailed)fd::count(fd::Counter::ShadowOwningCasterCopy);
    result.casters.push_back(caster);
    instances.insert(caster.key.game_object_id);
    if (caster.kind == ShadowCasterKind::ModelChunkIndexed) ++result.stats.shadow_chunk_count;
}

void finish_selection(ShadowCasterList& result, const std::set<GameObjectId>& instances) {
    result.stats.caster_count = static_cast<uint32_t>(result.casters.size());
    result.stats.instance_count = static_cast<uint32_t>(instances.size());
}

} // namespace

ShadowCasterList ShadowCasterCollector::collect(
    const ShadowCasterCollectInput& input) {
    if (!input.shadow_view.valid) return {};
    return filter(prepare(input.render_data,input.chunk_lod_states),input.shadow_view);
}

ShadowCasterList ShadowCasterCollector::prepare(const SceneRenderData& data,
    std::span<const ShadowChunkLodState> chunk_lod_states) {
    namespace fd=core::diagnostics;
    fd::Scope profile(fd::Stage::ShadowCasterCollect);
    fd::count(fd::Counter::ShadowCollectCalls);
    ShadowCasterList result;

    std::set<ShadowCasterKey> emitted;
    std::map<std::tuple<std::string,std::string,std::uint32_t>,const ShadowChunkLodState*> states;
    for(const auto& s:chunk_lod_states){fd::count(fd::Counter::ShadowResidencyVisit);states.emplace(std::tuple{s.mesh_uuid,s.content_version,s.chunk_index},&s);}
    std::set<GameObjectId> instances;
    auto emit = [&](ShadowCaster caster) {
        caster.key.node_index=caster.node_index;caster.key.submesh_index=caster.submesh_index;caster.key.mesh_binding_index=caster.mesh_binding_index;
        if (!emitted.insert(caster.key).second) return;
        instances.insert(caster.key.game_object_id);
        if (caster.kind == ShadowCasterKind::ModelChunkIndexed)
            ++result.stats.shadow_chunk_count;
        result.casters.push_back(std::move(caster));
    };

    for (const SceneMeshRenderData& mesh :
         data.mesh_renderers) {
        fd::count(fd::Counter::ShadowMeshVisit);
        if (!mesh.active || !mesh.mesh_ready ||
            !mesh.mesh_ref.valid() || !mesh.world_bounds.valid())
            continue;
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

    for (const ModelRenderProxy& model : data.models) {
        fd::count(fd::Counter::ShadowModelVisit);
        if (!model.active || model.runtime_detached ||
            !model.render_ready)
            continue;
        std::set<std::tuple<std::uint32_t,std::uint32_t,std::string>> chunked_bindings;
        for(const auto& range:model.mesh_ranges) {
            fd::count(fd::Counter::ShadowRangeVisit);
            if(!range.chunk_world_bounds.empty())
                chunked_bindings.emplace(range.node_index,range.mesh_binding_index,range.mesh_ref.uuid);
        }
        for (const RenderProxyMeshRange& range : model.mesh_ranges) {
            if (range.skin_palette) continue;
            fd::count(fd::Counter::ShadowRangeVisit);
            if (!range.mesh_ref.valid() || !range.geometry_ready ||
                range.node_index >= model.nodes.size())
                continue;
            const RenderProxyNode& node = model.nodes[range.node_index];
            if (range.chunk_world_bounds.empty()) {
                // Only the first submesh range owns the binding's Chunk bounds.
                // Later ranges are not independent whole-mesh fallback draws.
                if(chunked_bindings.contains({range.node_index,range.mesh_binding_index,range.mesh_ref.uuid}))continue;
                if (!node.world_bounds.valid()) continue;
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
                    0,range.mesh_binding_index,range.submesh_index
                });
                continue;
            }

            // Chunk bounds are attached only to the first range for a mesh
            // binding. One indexed draw is emitted per selected chunk LOD.
            for (std::uint32_t chunk = 0;
                 chunk < range.chunk_world_bounds.size(); ++chunk) {
                fd::count(fd::Counter::ShadowChunkVisit);
                const Aabb& bounds = range.chunk_world_bounds[chunk];
                if (!bounds.valid()) continue;
                auto found=states.find({range.mesh_ref.uuid,range.content_version,chunk});
                if(found==states.end())found=states.find({range.mesh_ref.uuid,"",chunk});
                const ShadowChunkLodState* state=found==states.end()?nullptr:found->second;
                if (state == nullptr) continue;
                const ShadowResidentChunkLod* selected = select_lod(*state);
                if (selected == nullptr) continue;
                emit({
                    {model.game_object_id, range.mesh_ref.uuid, chunk},
                    ShadowCasterKind::ModelChunkIndexed,
                    node.transform,
                    bounds,
                    state->material_ref.valid()?state->material_ref:range.material_key,
                    range.node_index,
                    selected->first_index,
                    selected->index_count,
                    selected->lod,range.mesh_binding_index,state->submesh_index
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

ShadowCasterList ShadowCasterCollector::filter(const ShadowCasterList& candidates,
    const DirectionalShadowView& view) {
    core::diagnostics::Scope profile(core::diagnostics::Stage::ShadowCasterCollect);
    ShadowCasterList result;
    std::set<GameObjectId> instances;
    visit_shadow_view(candidates, view,
        [&](std::size_t, const ShadowCaster& caster) { copy_caster(result, instances, caster); },
        [&] { ++result.stats.culled_caster_count; });
    finish_selection(result, instances);
    return result;
}

std::vector<std::size_t> ShadowCasterCollector::filter_indices(const ShadowCasterList& candidates,
    const DirectionalShadowView& view, ShadowCasterList* owning) {
    core::diagnostics::Scope profile(core::diagnostics::Stage::ShadowCasterCollect);
    std::vector<std::size_t> indices;
    if (owning) *owning = {};
    if (!view.valid) return indices;
    if (owning) {
        std::set<GameObjectId> instances;
        visit_shadow_view(candidates, view,
            [&](std::size_t i, const ShadowCaster& caster) {
                indices.push_back(i);
                copy_caster(*owning, instances, caster);
            },
            [&] { ++owning->stats.culled_caster_count; });
        finish_selection(*owning, instances);
    } else {
        visit_shadow_view(candidates, view,
            [&](std::size_t i, const ShadowCaster&) { indices.push_back(i); }, [] {});
    }
    return indices;
}

} // namespace sentwin::scene

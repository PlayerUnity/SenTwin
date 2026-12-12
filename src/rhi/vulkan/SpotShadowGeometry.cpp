#include "SpotShadowGeometry.h"
#include "GpuMesh.h"
#include "../../scene/MeshRendererComponent.h"
#include "../../assets/MaterialAsset.h"
#include "../../scene/MeshAsset.h"
#include "ModelMaterialFlags.h"
#include "../../core/FrameDiagnostics.h"
#include <map>
#include <algorithm>
#include <set>
namespace sentwin::rhi::vulkan {
const scene::ShadowCasterList& ShadowGeometrySnapshot::candidates() {
    if(prepared_)return candidates_;
    namespace fd=core::diagnostics;
    fd::DetailScope profile(fd::Stage::ShadowGeometryPrepare);
    fd::count(fd::Counter::ShadowSnapshotBuilds);
    const auto& data=data_;std::vector<scene::ShadowChunkLodState> states;
    std::set<std::pair<std::string,std::string>> visited;
    for(const auto& model:data.models){fd::count(fd::Counter::ShadowPreparationModelVisit);if(model.active && model.render_ready && !model.runtime_detached)
        for(const auto& range:model.mesh_ranges){fd::count(fd::Counter::ShadowPreparationRangeVisit);if(range.gpu_mesh && range.geometry_ready && !range.chunk_world_bounds.empty() &&
            visited.emplace(range.mesh_ref.uuid,range.content_version).second) {
            const auto& gpu=*range.gpu_mesh;
            for(std::uint32_t c=0;c<gpu.chunks().size();++c){const auto& chunk=gpu.chunks()[c];
                fd::count(fd::Counter::ShadowPreparationChunkVisit);
                // Cached residency observation, not upload_complete() or a load request.
                if(gpu.uses_chunk_resources()?chunk.residency!=GpuMeshChunk::ResidencyState::Resident:!gpu.indexed_binding_ready())continue;
                scene::ShadowChunkLodState s;s.mesh_uuid=range.mesh_ref.uuid;s.chunk_index=c;s.content_version=range.content_version;
                s.material_ref=chunk.material_ref;s.submesh_index=chunk.submesh_index;
                // Conservative first version: coarsest resident representation.
                for(std::size_t l=chunk.lods.size();l>0;--l)if(chunk.lods[l-1].index_count){s.target_lod=std::uint32_t(l-1);
                    s.resident_lods.push_back({s.target_lod,s.target_lod?chunk.lods[l-1].first_index:chunk.first_index,s.target_lod?chunk.lods[l-1].index_count:chunk.index_count});break;}
                if(s.resident_lods.empty() && chunk.index_count)s.resident_lods.push_back({0,chunk.first_index,chunk.index_count});
                states.push_back(std::move(s));}
        }}}
    candidates_=scene::ShadowCasterCollector::prepare(data,states);
    for(const auto& model:data.models){fd::count(fd::Counter::ShadowLookupVisit);models_.emplace(model.game_object_id,&model);
        for(const auto& range:model.mesh_ranges){fd::count(fd::Counter::ShadowLookupVisit);
            ranges_.emplace(RangeKey{model.game_object_id,range.mesh_ref.uuid,range.node_index,range.mesh_binding_index,range.submesh_index},&range);
            // Chunk bounds have a single owning range; submesh comes from the Chunk.
            if(!range.chunk_world_bounds.empty())ranges_.emplace(RangeKey{model.game_object_id,range.mesh_ref.uuid,range.node_index,range.mesh_binding_index,UINT32_MAX},&range);}}
    for(const auto& mesh:data.mesh_renderers){fd::count(fd::Counter::ShadowLookupVisit);meshes_.emplace(mesh.game_object_id,&mesh);}
    prepared_=true;return candidates_;
}
const SpotShadowDrawItem* ShadowGeometrySnapshot::resolve(const scene::ShadowCaster& caster,ShadowGeometryMode mode,bool& ready) {
    candidates();namespace fd=core::diagnostics;
    fd::DetailScope resolve(fd::Stage::ShadowDrawResolve);
    if(fd::state.detailed)fd::count(fd::Counter::ShadowKeyedResolveLookup);
    auto [entry,inserted]=resolved_.try_emplace(caster.key);
    return resolve_entry(caster,mode,ready,entry->second,inserted);
}
const SpotShadowDrawItem* ShadowGeometrySnapshot::resolve(std::size_t index,ShadowGeometryMode mode,bool& ready) {
    const auto& caster=candidates().casters[index];
    if(path_==ShadowGeometryPath::Reference)return resolve(caster,mode,ready);
    namespace fd=core::diagnostics;
    fd::DetailScope resolve(fd::Stage::ShadowDrawResolve);
    constexpr auto unresolved=std::numeric_limits<std::size_t>::max();
    if(resolved_slots_.empty())resolved_slots_.resize(candidates_.casters.size(),unresolved);
    auto& slot=resolved_slots_[index];
    const bool inserted=slot==unresolved;
    if(inserted){
        resolved_draws_.emplace_back();
        slot=resolved_draws_.size()-1;
    }
    return resolve_entry(caster,mode,ready,resolved_draws_[slot],inserted);
}
const SpotShadowDrawItem* ShadowGeometrySnapshot::resolve_entry(const scene::ShadowCaster& caster,ShadowGeometryMode mode,
    bool& ready,Resolved& cached,bool inserted) {
    namespace fd=core::diagnostics;
    ready=true;
    if(inserted) {
        fd::count(fd::Counter::ShadowDrawResolveVisit);
        auto build=[&]() -> std::optional<SpotShadowDrawItem> {
        SpotShadowDrawItem item;auto& g=item.geometry;g.caster_key=caster.key;g.model=caster.world_transform;
        if(caster.kind==scene::ShadowCasterKind::Primitive || caster.kind==scene::ShadowCasterKind::MeshRenderer) {
            const auto found=meshes_.find(caster.key.game_object_id);if(found==meshes_.end()||!found->second->component)return std::nullopt;
            const auto* component=found->second->component;const auto mesh=component->mesh().asset?component->mesh().asset->vulkan_mesh():nullptr;
            if(fd::state.detailed && mesh)fd::count(fd::Counter::ShadowGeometryReadyQuery);
            if(!mesh||!mesh->binding_ready())return std::nullopt;
            item.geometry_identity=mesh->resource_identity();item.geometry_kind=1;
            g.vertex_buffer=mesh->vertex_buffer();g.index_buffer=mesh->index_buffer();g.index_type=VK_INDEX_TYPE_UINT16;g.index_count=mesh->index_count();
            ::MaterialAsset fallback;fallback.material=component->material();const auto& authored=component->material_ref().asset?*component->material_ref().asset:fallback;
            if(fd::state.detailed)fd::count(fd::Counter::ShadowMaterialResolve);
            item.material=resolve_model_material(material_surface_data(authored));
        } else {
            const auto found=models_.find(caster.key.game_object_id);if(found==models_.end()||!found->second->runtime_instance)return std::nullopt;
            const auto& model=*found->second;
            const auto r=ranges_.find(RangeKey{model.game_object_id,caster.key.mesh_uuid,caster.node_index,caster.mesh_binding_index,
                caster.kind==scene::ShadowCasterKind::ModelChunkIndexed?UINT32_MAX:caster.submesh_index});
            if(r==ranges_.end() || !r->second->gpu_mesh)return std::nullopt;const auto& range=*r->second;const auto& gpu=*range.gpu_mesh;
            item.geometry_identity=gpu.resource_identity();item.geometry_version=range.content_version;item.geometry_kind=2;item.geometry_lod=caster.selected_lod;
            g.index_type=VK_INDEX_TYPE_UINT32;g.first_index=caster.first_index;g.index_count=caster.index_count;
            if(fd::state.detailed)fd::count(fd::Counter::ShadowGeometryReadyQuery);
            if(caster.kind==scene::ShadowCasterKind::ModelChunkIndexed && gpu.uses_chunk_resources()) {
                const auto c=caster.key.chunk_index;if(c>=gpu.chunks().size()||!gpu.validate_chunk_ranges(c))return std::nullopt;
                const auto& chunk=gpu.chunks()[c];if(chunk.residency!=GpuMeshChunk::ResidencyState::Resident)return std::nullopt;
                g.vertex_buffer=chunk.vertex_range.buffer;g.vertex_offset=chunk.vertex_range.offset;
                g.index_buffer=chunk.index_range.buffer;g.index_offset=chunk.index_range.offset;
            } else {if(!gpu.indexed_binding_ready())return std::nullopt;g.vertex_buffer=gpu.vertex_buffer();g.index_buffer=gpu.index_buffer();
                if(caster.kind!=scene::ShadowCasterKind::ModelChunkIndexed && caster.submesh_index<gpu.submeshes().size())g.vertex_offset_indices=gpu.submeshes()[caster.submesh_index].base_vertex;}
            if(fd::state.detailed)fd::count(fd::Counter::ShadowMaterialResolve);
            const auto* override = find_model_render_material_override(model.embedded_materials,
                caster.key.mesh_uuid, caster.submesh_index);
            item.material = override ? *override->surface :
                model.runtime_instance->material(caster.node_index,caster.key.mesh_uuid,caster.submesh_index,caster.material_ref);
        }
        if(item.material.alpha_mode==assets::AlphaMode::Blend)return std::nullopt;
        return item;};cached.draw=build();
    }
    if(!cached.draw)return nullptr;
    auto& item=*cached.draw;
    item.geometry.double_sided = item.material.double_sided;
    if(mode==ShadowGeometryMode::DirectionalOpaqueFastPath&&item.material.alpha_mode==assets::AlphaMode::Opaque)return &item;
    if(!cached.bound){
        VulkanMaterialTextureDemand demand;demand.texture_refs[0]=item.material.base_color_texture_ref;
        demand.texcoord_sets[0]=item.material.base_color_uv.texcoord_set;demand.uv_transforms[0]=item.material.base_color_uv.transform;
        if(fd::state.detailed)fd::count(fd::Counter::ShadowMaterialBinding);
        const auto binding=textures_.request_shadow_material(demand,item.material.alpha_mode==assets::AlphaMode::Mask,cached.ready);
        cached.ready=cached.ready&&binding.valid();cached.bound=true;
        item.alpha_generation=item.material.alpha_mode==assets::AlphaMode::Mask&&item.material.base_color_texture_ref.valid()?
            textures_.shadow_texture_generation(item.material.base_color_texture_ref):0;
        item.descriptor=binding.bindable_descriptor();
    }
    ready=cached.ready;return ready?&item:nullptr;
}
SpotShadowGeometry collect_spot_shadow_geometry(const SceneRenderData& data,const scene::DirectionalShadowView& view,VulkanTextureSystem& textures,
    ShadowGeometryMode mode,scene::ShadowCasterList* collected,ShadowGeometrySnapshot* shared) {
    namespace fd=core::diagnostics;fd::DetailScope profile(fd::Stage::ShadowGeometryPrepare);
    fd::count(fd::Counter::ShadowGeometryCollectCalls);
    ShadowGeometrySnapshot local(data,textures);auto& snapshot=shared?*shared:local;
    SpotShadowGeometry out;
    auto append=[&](const SpotShadowDrawItem* item,bool ready){
        if(!ready)out.alpha_incomplete=true;
        if(item)out.draws.push_back(*item);
    };
    const auto full=[&]{
        if(out.draws.size()<VulkanSpotShadowDepthPass::kMaxInstances)return false;
        out.overflow=true;out.draws.clear();return true;
    };
    if(snapshot.path()==ShadowGeometryPath::Indexed && view.valid){
        const auto indices=scene::ShadowCasterCollector::filter_indices(snapshot.candidates(),view,collected);
        for(auto index:indices){
            if(full())break;
            bool ready;const auto* item=snapshot.resolve(index,mode,ready);
            append(item,ready);
        }
    }else{
        auto casters=view.valid?scene::ShadowCasterCollector::filter(snapshot.candidates(),view):scene::ShadowCasterList{};
        for(const auto& caster:casters.casters){
            if(full())break;
            bool ready;const auto* item=snapshot.resolve(caster,mode,ready);
            append(item,ready);
        }
        if(collected)*collected=std::move(casters);
    }
    return out;
}
ShadowDepthPassResult record_directional_shadow_geometry(VulkanDirectionalShadowDepthPass& pass,VkCommandBuffer command,uint32_t frame,
    const SceneRenderData& data,const scene::DirectionalShadowView& view,const ShadowMapResources& target,VulkanTextureSystem& textures,ShadowGeometrySnapshot* shared) {
    scene::ShadowCasterList casters;SpotShadowGeometry geometry;
    if(view.valid)geometry=collect_spot_shadow_geometry(data,view,textures,ShadowGeometryMode::DirectionalOpaqueFastPath,&casters,shared);
    std::vector<ShadowGpuDrawItem> opaque;std::vector<SpotShadowDrawItem> masked;
    for(auto& draw:geometry.draws){if(draw.material.alpha_mode==assets::AlphaMode::Opaque)opaque.push_back(draw.geometry);
        else if(draw.material.alpha_mode==assets::AlphaMode::Mask)masked.push_back(std::move(draw));}
    auto pass_view=view;if(!pass_view.valid){pass_view.valid=true;pass_view.light_view_projection=glm::mat4(1);}
    return pass.execute({command,frame,&pass_view,&casters,opaque,masked,geometry.alpha_incomplete||geometry.overflow},target);
}
}

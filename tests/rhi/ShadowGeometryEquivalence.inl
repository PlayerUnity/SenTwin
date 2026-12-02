#include "rhi/vulkan/SpotShadowGeometry.h"
#include "rhi/vulkan/PointShadowDepthDependency.h"

namespace {
// Test only: compare ordered caster membership and actual draw inputs. Both
// snapshots read the same current state; no cache or GPU results cross a frame.
void check_shadow_geometry_equivalence(const SceneRenderData& data, VulkanTextureSystem& textures,
    ShadowGeometrySnapshot& reference, ShadowGeometrySnapshot& indexed,
    const DirectionalShadowView& view, ShadowGeometryMode mode=ShadowGeometryMode::Local) {
    const auto expected=ShadowCasterCollector::filter(reference.candidates(),view);
    const auto& current=indexed.candidates();
    const auto selected=ShadowCasterCollector::filter_indices(current,view);
    check(expected.casters.size()==selected.size());
    for(std::size_t i=0;i<selected.size();++i){
        const auto& old=expected.casters[i];const auto& now=current.casters[selected[i]];
        check(old.key==now.key&&old.kind==now.kind&&old.world_transform==now.world_transform);
        check(old.world_bounds.min==now.world_bounds.min&&old.world_bounds.max==now.world_bounds.max);
        check(old.material_ref==now.material_ref&&old.selected_lod==now.selected_lod&&
            old.first_index==now.first_index&&old.index_count==now.index_count);
    }
    ShadowCasterList directional;
    auto* owning=mode==ShadowGeometryMode::DirectionalOpaqueFastPath?&directional:nullptr;
    const auto old=collect_spot_shadow_geometry(data,view,textures,mode,nullptr,&reference);
    const auto now=collect_spot_shadow_geometry(data,view,textures,mode,owning,&indexed);
    if(owning){
        check(directional.casters.size()==expected.casters.size());
        check(directional.stats.instance_count==expected.stats.instance_count&&
            directional.stats.shadow_chunk_count==expected.stats.shadow_chunk_count&&
            directional.stats.culled_caster_count==expected.stats.culled_caster_count);
        for(std::size_t i=0;i<directional.casters.size();++i)
            check(directional.casters[i].key==expected.casters[i].key);
    }
    check(old.overflow==now.overflow&&old.alpha_incomplete==now.alpha_incomplete&&old.draws.size()==now.draws.size());
    for(std::size_t i=0;i<old.draws.size();++i)
        check(point_shadow_dependency(old.draws[i])==point_shadow_dependency(now.draws[i])&&
            old.draws[i].material==now.draws[i].material&&old.draws[i].descriptor==now.draws[i].descriptor);
}
}

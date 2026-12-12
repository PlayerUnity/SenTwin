#pragma once

#include "GpuMeshCache.h"
#include "../../scene/SceneRenderData.h"
#include "../../scene/ModelInstance.h"

namespace sentwin::rhi::vulkan {

// Renderer-owned resolved publication, not an asset/residency authority.
// Scene's publication remains CPU-only; all GPU leases live in this copy or
// the existing cache/upload/draw systems. No disk access or upload here.
class VulkanModelBindings {
public:
    const SceneRenderData& resolve(const SceneRenderData& source, const GpuMeshCache& cache) {
        const auto topology=cache.topology_generation();
        const bool scope_changed=!initialized_ || bound_.extraction_scope!=source.extraction_scope;
        const bool publication_changed=scope_changed || !source.generation || bound_.generation!=source.generation;
        const bool bindings_changed=scope_changed || topology_!=topology;
        if(publication_changed || bindings_changed) {
            // Keep old leases alive while resolving retired exact versions.
            std::vector<ModelRenderProxy> previous;
            if(scope_changed || bound_.models.size()!=source.models.size())previous=std::move(bound_.models);
            bound_.models.resize(source.models.size());
            for(std::size_t i=0;i<source.models.size();++i) {
                const auto& from=source.models[i];auto& to=bound_.models[i];
                const bool replaced=scope_changed || to.game_object_id!=from.game_object_id ||
                    to.source_resource_binding_version!=from.source_resource_binding_version ||
                    to.runtime_instance!=from.runtime_instance || to.nodes.size()!=from.nodes.size() ||
                    to.mesh_ranges.size()!=from.mesh_ranges.size();
                if(replaced)to=from;
                else if(to.source_update_generation!=from.source_update_generation ||
                    to.published_pose_generation!=from.published_pose_generation) {
                    // No repeated topology/string copies when only a few nodes move.
                    for(std::size_t n=0;n<from.nodes.size();++n) {
                        const auto& node=from.nodes[n];auto& target=to.nodes[n];
                        if(target.world_transform_generation==node.world_transform_generation &&
                            target.bounds_generation==node.bounds_generation && target.transform_generation==node.transform_generation &&
                            target.transform==node.transform && target.world_bounds.min==node.world_bounds.min &&
                            target.world_bounds.max==node.world_bounds.max &&
                            target.hierarchy_world_bounds.min==node.hierarchy_world_bounds.min &&
                            target.hierarchy_world_bounds.max==node.hierarchy_world_bounds.max)continue;
                        target=node;
                        for(std::size_t r=node.mesh_range_begin;r<node.mesh_range_begin+node.mesh_range_count;++r) {
                            to.mesh_ranges[r].chunk_world_bounds=from.mesh_ranges[r].chunk_world_bounds;
                            to.mesh_ranges[r].skin_palette=from.mesh_ranges[r].skin_palette;
                        }
                    }
                    to.source_update_generation=from.source_update_generation;
                    to.published_pose_generation=from.published_pose_generation;
                }
                if(replaced || bindings_changed)for(auto& range:to.mesh_ranges) {
                    range.gpu_mesh=cache.find({range.mesh_ref.uuid,range.content_version,kGpuMeshLayoutVersion});
                    range.geometry_ready=range.gpu_mesh!=nullptr;
                }
                if (to.embedded_material_generation != from.embedded_material_generation) {
                    to.embedded_material_generation = from.embedded_material_generation;
                    to.embedded_materials = from.embedded_materials;
                }
                to.active=from.active;to.runtime_detached=from.runtime_detached;to.render_ready=from.render_ready;
            }
            bound_.extraction_scope=source.extraction_scope;bound_.generation=source.generation;
            bound_.camera_generation=source.camera_generation;bound_.lighting_generation=source.lighting_generation;
            bound_.local_lighting_generation=source.local_lighting_generation;
            bound_.shadow_settings_generation=source.shadow_settings_generation;
            bound_.mesh_renderer_generation=source.mesh_renderer_generation;
            bound_.camera=source.camera;bound_.directional_light=source.directional_light;
            bound_.local_lights=source.local_lights;bound_.mesh_renderers=source.mesh_renderers;
            topology_=topology;initialized_=true;
        }
        // Initial-coverage feedback can advance without an authoring revision.
        for(auto& model:bound_.models)if(model.runtime_instance) {
            model.render_ready=model.runtime_instance->render_ready();
            model.runtime_detached=model.runtime_instance->runtime_detached();
        }
        return bound_;
    }
    void clear() { bound_={};topology_=0;initialized_=false; }
private:
    SceneRenderData bound_;
    std::uint64_t topology_=0;
    bool initialized_=false;
};
} // namespace sentwin::rhi::vulkan

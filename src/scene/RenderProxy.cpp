#include "RenderProxy.h"
#include "../core/FrameDiagnostics.h"

#include "GameObject.h"
#include "ModelComponent.h"
#include "ModelInstance.h"

bool ModelRenderProxy::runtime_ready() const {
    return runtime_instance != nullptr &&
           !runtime_instance->runtime_detached() &&
           runtime_instance->render_ready();
}

RenderProxySelectionId ModelRenderProxy::node_selection(
    uint32_t node_index) const {
    if (node_index >= nodes.size()) return selection_id;
    return {game_object_id, node_index};
}

const RenderProxyNode* ModelRenderProxy::node_from_source_path(
    const std::string& source_node_path) const {
    const auto found = source_node_lookup.find(source_node_path);
    if (found == source_node_lookup.end() ||
        found->second >= nodes.size())
        return nullptr;
    return &nodes[found->second];
}

ModelRenderProxy extract_model_render_proxy(
    const GameObject& game_object,
    const ModelComponent& component) {
    const ModelInstance* instance = component.runtime_instance();
    ModelRenderProxy result{
        game_object.id(),
        {game_object.id(), kInvalidRenderProxyNodeIndex},
        game_object.active(),
        component.model_ref(),
        instance,
        instance != nullptr ? instance->update_generation() : 0
    };
    result.runtime_detached =
        instance != nullptr && instance->runtime_detached();
    result.render_ready =
        instance != nullptr && instance->render_ready();
    if (instance == nullptr) return result;
    result.source_resource_binding_version = instance->resource_binding_version();

    const auto& instance_nodes = instance->nodes();
    result.nodes.reserve(instance_nodes.size());
    size_t mesh_range_capacity = 0;
    for (const ModelInstanceNode& node : instance_nodes) {
        for (const ModelInstanceMeshBinding& binding : node.meshes) {
            mesh_range_capacity += binding.metadata &&
                    !binding.metadata->submeshes.empty()
                ? binding.metadata->submeshes.size()
                : 1;
        }
    }
    result.mesh_ranges.reserve(mesh_range_capacity);

    for (uint32_t node_index = 0;
         node_index < instance_nodes.size();
         ++node_index) {
        const ModelInstanceNode& node = instance_nodes[node_index];
        RenderProxyNode proxy_node;
        proxy_node.node_index = node_index;
        proxy_node.name = node.name;
        proxy_node.source_node_path = node.source_node_path;
        proxy_node.mesh_range_begin =
            static_cast<uint32_t>(result.mesh_ranges.size());
        proxy_node.transform = node.world_transform;
        proxy_node.world_bounds = node.world_bounds;
        proxy_node.hierarchy_world_bounds =
            node.hierarchy_world_bounds;
        proxy_node.transform_generation =
            node.transform_generation;
        proxy_node.world_transform_generation =
            node.world_transform_generation;
        proxy_node.bounds_generation = node.bounds_generation;
        proxy_node.selection_id = {game_object.id(), node_index};
        if (!proxy_node.source_node_path.empty()) {
            result.source_node_lookup.emplace(
                proxy_node.source_node_path, node_index);
        }

        for (uint32_t binding_index = 0;
             binding_index < node.meshes.size();
             ++binding_index) {
            const ModelInstanceMeshBinding& binding =
                node.meshes[binding_index];
            const auto* metadata = binding.metadata.get();
            RenderProxyMeshRange range;
            range.mesh_ref=binding.mesh_ref;range.node_index=node_index;range.mesh_binding_index=binding_index;
            range.metadata=binding.metadata;range.content_version=binding.content_version;
            if (metadata == nullptr || metadata->submeshes.empty()) {
                range.index_count=metadata?metadata->index_count:0;
                result.mesh_ranges.push_back(std::move(range));
                continue;
            }
            const auto& submeshes = metadata->submeshes;
            for (uint32_t submesh_index = 0;
                 submesh_index < submeshes.size();
                 ++submesh_index) {
                const auto& submesh = submeshes[submesh_index];
                range.material_key=submesh.material_ref;range.submesh_index=submesh_index;
                range.first_index=submesh.first_index;range.index_count=submesh.index_count;
                result.mesh_ranges.push_back(range);
            }
        }
        proxy_node.mesh_range_count =
            static_cast<uint32_t>(result.mesh_ranges.size()) -
            proxy_node.mesh_range_begin;
        result.nodes.push_back(std::move(proxy_node));
    }
    for (RenderProxyMeshRange& range : result.mesh_ranges) {
        range.geometry_ready = range.metadata != nullptr;
        if (!range.metadata || range.submesh_index != 0 ||
            range.node_index >= result.nodes.size())
            continue;
        const auto& chunks = range.metadata->chunks;
        range.chunk_world_bounds.reserve(chunks.size());
        for (const auto& chunk : chunks) {
            range.chunk_world_bounds.push_back(
                chunk.bounds.transformed(
                    result.nodes[range.node_index].transform));
        }
    }
    return result;
}

bool update_model_render_proxy(
    ModelRenderProxy& proxy,
    const GameObject& game_object,
    const ModelComponent& component) {
    const ModelInstance* instance = component.runtime_instance();
    if (proxy.runtime_instance != instance ||
        proxy.model_ref != component.model_ref() || !instance ||
        proxy.source_resource_binding_version != instance->resource_binding_version() ||
        proxy.nodes.size() != instance->nodes().size()) {
        proxy = extract_model_render_proxy(game_object, component);
        return true;
    }
    bool changed = proxy.active != game_object.active();
    proxy.active = game_object.active();
    proxy.game_object_id = game_object.id();
    proxy.selection_id.game_object_id = game_object.id();
    proxy.runtime_detached = instance->runtime_detached();
    proxy.render_ready = instance->render_ready();
    if (proxy.source_update_generation ==
        instance->update_generation())
        return changed;
    for (uint32_t node_index : instance->last_updated_nodes()) {
        if (node_index >= proxy.nodes.size()) continue;
        const ModelInstanceNode& source = instance->nodes()[node_index];
        RenderProxyNode& target = proxy.nodes[node_index];
        sentwin::core::diagnostics::count(sentwin::core::diagnostics::Counter::ProxyNodeUpdate);
        const bool world_transform_changed =
            target.world_transform_generation !=
            source.world_transform_generation;
        target.transform = source.world_transform;
        target.world_bounds = source.world_bounds;
        target.hierarchy_world_bounds = source.hierarchy_world_bounds;
        target.transform_generation = source.transform_generation;
        target.world_transform_generation =
            source.world_transform_generation;
        target.bounds_generation = source.bounds_generation;
        target.selection_id = {game_object.id(), node_index};
        for (uint32_t range_index = target.mesh_range_begin;
             range_index < target.mesh_range_begin +
                 target.mesh_range_count;
             ++range_index) {
            RenderProxyMeshRange& range =
                proxy.mesh_ranges[range_index];
            if (!world_transform_changed || !range.metadata ||
                range.submesh_index != 0)
                continue;
            const auto& chunks = range.metadata->chunks;
            range.chunk_world_bounds.resize(chunks.size());
            for (size_t chunk = 0; chunk < chunks.size(); ++chunk) {
                sentwin::core::diagnostics::count(sentwin::core::diagnostics::Counter::ProxyChunkBoundsRecompute);
                range.chunk_world_bounds[chunk] =
                    chunks[chunk].bounds.transformed(
                        target.transform);
            }
        }
        changed = true;
    }
    proxy.source_update_generation = instance->update_generation();
    if (changed) ++proxy.published_pose_generation;
    return changed;
}

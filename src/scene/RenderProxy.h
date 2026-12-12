#pragma once

#include "GameObjectId.h"
#include "../assets/AssetHandle.h"
#include "../assets/core/AssetBounds.h"

#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <glm/mat4x4.hpp>

class GameObject;
class ModelComponent;
class ModelInstance;
struct ModelInstanceMaterial;
namespace sentwin::assets { struct MeshRenderMetadata; }
namespace sentwin::rhi::vulkan {
class GpuMesh;
}

inline constexpr uint32_t kInvalidRenderProxyNodeIndex =
    std::numeric_limits<uint32_t>::max();

struct RenderProxySelectionId {
    GameObjectId game_object_id;
    uint32_t model_node_index = kInvalidRenderProxyNodeIndex;

    bool valid() const { return game_object_id.valid(); }
    bool selects_model_node() const {
        return model_node_index != kInvalidRenderProxyNodeIndex;
    }

    bool operator==(const RenderProxySelectionId&) const = default;
};

struct RenderProxyMeshRange {
    AssetHandle mesh_ref;
    AssetHandle material_key;
    std::shared_ptr<sentwin::rhi::vulkan::GpuMesh> gpu_mesh;
    uint32_t node_index = kInvalidRenderProxyNodeIndex;
    uint32_t mesh_binding_index = 0;
    uint32_t submesh_index = 0;
    uint32_t first_index = 0;
    uint32_t index_count = 0;
    std::vector<Aabb> chunk_world_bounds;
    bool geometry_ready = false;
    std::shared_ptr<const sentwin::assets::MeshRenderMetadata> metadata;
    std::string content_version;
    std::shared_ptr<const std::vector<glm::mat4>> skin_palette;
};

struct RenderProxyNode {
    uint32_t node_index = kInvalidRenderProxyNodeIndex;
    std::string name;
    // Stable importer path retained as the bridge between a rendered node
    // and digital-twin/business metadata attached to the source hierarchy.
    std::string source_node_path;
    uint32_t mesh_range_begin = 0;
    uint32_t mesh_range_count = 0;
    glm::mat4 transform{1.0f};
    Aabb world_bounds;
    Aabb hierarchy_world_bounds;
    uint64_t transform_generation = 0;
    uint64_t world_transform_generation = 0;
    uint64_t bounds_generation = 0;
    RenderProxySelectionId selection_id;
};

struct ModelRenderMaterialOverride {
    AssetHandle reference;
    std::shared_ptr<const ModelInstanceMaterial> surface;
};
using ModelRenderMaterialOverrides = std::map<
    std::string, std::map<uint32_t, ModelRenderMaterialOverride>, std::less<>>;

inline const ModelRenderMaterialOverride* find_model_render_material_override(
    const std::shared_ptr<const ModelRenderMaterialOverrides>& overrides,
    std::string_view mesh, uint32_t submesh) {
    if (!overrides) return nullptr;
    const auto ranges = overrides->find(mesh);
    if (ranges == overrides->end()) return nullptr;
    const auto range = ranges->second.find(submesh);
    return range == ranges->second.end() ? nullptr : &range->second;
}

// A frame-scoped, flattened representation of one renderable model
// GameObject. Scene owns CPU instances/metadata and publishes null gpu_mesh.
// Renderer owns the resolved copy and its GPU leases (transitional shared type).
struct ModelRenderProxy {
    GameObjectId game_object_id;
    RenderProxySelectionId selection_id;
    bool active = true;
    AssetHandle model_ref;
    const ModelInstance* runtime_instance = nullptr;
    uint64_t source_update_generation = 0;
    // Resolved runtime state copied into the frame proxy. Read-only render
    // consumers do not need to retain or dereference ModelInstance.
    bool runtime_detached = false;
    bool render_ready = false;
    std::vector<RenderProxyNode> nodes;
    std::vector<RenderProxyMeshRange> mesh_ranges;
    std::unordered_map<std::string, uint32_t> source_node_lookup;
    uint64_t source_resource_binding_version = 0;
    // Includes render-only interpolation not represented by instance generation.
    uint64_t published_pose_generation = 1;
    std::string embedded_generation;
    // Shared resource/material/coverage state. The proxy uses GameObject world
    // matrices and real IDs, never the resource's source node poses.
    std::shared_ptr<ModelInstance> embedded_resources;
    std::shared_ptr<const ModelRenderMaterialOverrides> embedded_materials;
    uint64_t embedded_material_generation = 0;

    bool runtime_ready() const;
    RenderProxySelectionId node_selection(uint32_t node_index) const;
    const RenderProxyNode* node_from_source_path(
        const std::string& source_node_path) const;
};

ModelRenderProxy extract_model_render_proxy(
    const GameObject& game_object,
    const ModelComponent& component);
bool update_model_render_proxy(
    ModelRenderProxy& proxy,
    const GameObject& game_object,
    const ModelComponent& component);

// Transitional name retained while renderer call sites migrate to the
// explicit ModelRenderProxy terminology.
using SceneModelRenderData = ModelRenderProxy;

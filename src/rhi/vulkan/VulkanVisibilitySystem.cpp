#include "VulkanVisibilitySystem.h"

#include "../../core/Log.h"
#include "../../scene/Frustum.h"
#include "../../scene/MeshRendererComponent.h"
#include "../../scene/ModelInstance.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <optional>
#include <unordered_set>

namespace nexus::rhi::vulkan {
namespace {

constexpr size_t kMaximumNewChunksPerFrame = 8;

void hash_combine(uint64_t& seed, uint64_t value) {
    seed ^= value + 0x9e3779b97f4a7c15ull +
        (seed << 6) + (seed >> 2);
}

void hash_matrix(uint64_t& seed, const glm::mat4& matrix) {
    for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 4; ++row)
            hash_combine(
                seed,
                std::hash<float>{}(matrix[column][row]));
}

ChunkPriorityView priority_view(const VisibilityView& view) {
    ChunkPriorityView result;
    result.enabled = view.enabled;
    result.view_projection = view.view_projection;
    result.camera_position = view.camera_position;
    result.camera_velocity = view.camera_velocity;
    result.viewport_width = view.viewport_width;
    result.viewport_height = view.viewport_height;
    return result;
}

} // namespace

struct VisibilityFrameCacheKey {
    uint64_t scene_generation = 0;
    uint64_t camera_view_projection = 0;
    uint32_t viewport_width = 0;
    uint32_t viewport_height = 0;
    uint64_t model_transform_generation = 0;
    uint64_t chunk_residency_generation = 0;
    uint64_t lod_generation = 0;
    uint64_t material_generation = 0;
    bool hi_z_valid = false;

    bool operator==(const VisibilityFrameCacheKey&) const = default;
};

struct VulkanVisibilitySystem::VisibilityCacheEntry {
    VisibilityFrameCacheKey key;
    VisibleDrawList draws;
};

struct VulkanVisibilitySystem::Candidate {
    std::shared_ptr<GpuMesh> mesh;
    size_t chunk = 0;
    float distance = std::numeric_limits<float>::max();
    uint64_t bytes = 0;
    bool desired = false;
    bool visible = false;
    bool loading = false;
    bool selected = false;
    bool initial_coverage_required = false;
    float priority = -std::numeric_limits<float>::max();
    std::string history_key;
    ChunkResidencyKey residency_key;
};

struct VulkanVisibilitySystem::DemandCacheEntry {
    uint64_t topology_key = 0;
    std::vector<Candidate> candidates;
    std::unordered_map<std::string, size_t> mesh_offsets;
    std::unordered_set<std::string> active_history_keys;
};

VisibilityFrameCacheKey make_visibility_cache_key(
    const SceneRenderData& scene,
    const VulkanVisibilityViewInput& input,
    uint64_t lod_generation) {
    VisibilityFrameCacheKey key;
    key.scene_generation =
        scene.generation != 0
        ? scene.generation
        : input.scene_generation;
    key.viewport_width = input.camera.viewport_width;
    key.viewport_height = input.camera.viewport_height;
    key.hi_z_valid = input.depth_history_valid;
    key.lod_generation = lod_generation;
    key.camera_view_projection = 1469598103934665603ull;
    hash_matrix(
        key.camera_view_projection,
        input.camera.view_projection);
    key.model_transform_generation = 1469598103934665603ull;
    key.chunk_residency_generation = 1469598103934665603ull;
    key.material_generation = 1469598103934665603ull;
    for (const SceneMeshRenderData& mesh :
         scene.mesh_renderers) {
        hash_combine(
            key.model_transform_generation,
            std::hash<std::string>{}(
                mesh.game_object_id.value()));
        hash_matrix(
            key.model_transform_generation,
            mesh.world_transform);
        hash_combine(
            key.material_generation,
            mesh.active ? 1 : 0);
        if (mesh.component) {
            const Material& material = mesh.component->material();
            hash_combine(
                key.material_generation,
                std::hash<float>{}(material.base_color.r));
            hash_combine(
                key.material_generation,
                std::hash<float>{}(material.base_color.g));
            hash_combine(
                key.material_generation,
                std::hash<float>{}(material.base_color.b));
            hash_combine(
                key.material_generation,
                std::hash<float>{}(material.metallic));
            hash_combine(
                key.material_generation,
                std::hash<float>{}(material.roughness));
            hash_combine(
                key.material_generation,
                std::hash<std::string>{}(
                    material.texture_slot));
            hash_combine(
                key.material_generation,
                std::hash<std::string>{}(
                    mesh.component->material_ref().handle.uuid));
        }
    }
    for (const SceneModelRenderData& model : scene.models) {
        hash_combine(
            key.model_transform_generation,
            std::hash<std::string>{}(
                model.game_object_id.value()));
        hash_combine(
            key.model_transform_generation,
            model.active ? 1 : 0);
        const ModelInstance* instance = model.runtime_instance;
        if (!instance) continue;
        hash_combine(
            key.model_transform_generation,
            instance->active() ? 1 : 0);
        hash_combine(
            key.model_transform_generation,
            instance->render_ready() ? 1 : 0);
        hash_combine(
            key.model_transform_generation,
            static_cast<uint64_t>(
                instance->initial_load_state()));
        for (const RenderProxyNode& node : model.nodes) {
            hash_combine(
                key.model_transform_generation,
                node.world_transform_generation);
            hash_combine(
                key.model_transform_generation,
                node.bounds_generation);
            uint32_t previous_binding = UINT32_MAX;
            for (uint32_t range_index = node.mesh_range_begin;
                 range_index < node.mesh_range_begin +
                     node.mesh_range_count;
                 ++range_index) {
                const RenderProxyMeshRange& binding =
                    model.mesh_ranges[range_index];
                if (binding.mesh_binding_index == previous_binding)
                    continue;
                previous_binding = binding.mesh_binding_index;
                if (!binding.gpu_mesh) continue;
                hash_combine(
                    key.chunk_residency_generation,
                    std::hash<std::string>{}(
                        binding.gpu_mesh->source_handle().uuid));
                for (size_t chunk_index = 0;
                     chunk_index <
                         binding.gpu_mesh->chunks().size();
                     ++chunk_index) {
                    const auto& chunk =
                        binding.gpu_mesh->chunks()[chunk_index];
                    hash_combine(
                        key.chunk_residency_generation,
                        chunk_index);
                    hash_combine(
                        key.chunk_residency_generation,
                        static_cast<uint64_t>(chunk.residency));
                    hash_combine(
                        key.chunk_residency_generation,
                        chunk.vertex_range.generation);
                    hash_combine(
                        key.chunk_residency_generation,
                        chunk.index_range.generation);
                    hash_combine(
                        key.chunk_residency_generation,
                        chunk.meshlet_range.generation);
                    hash_combine(
                        key.chunk_residency_generation,
                        chunk.meshlet_vertex_remap_range.generation);
                    hash_combine(
                        key.chunk_residency_generation,
                        chunk.meshlet_primitive_range.generation);
                    hash_combine(
                        key.chunk_residency_generation,
                        chunk.lods.size());
                    const ModelInstanceMaterial& material =
                        instance->material(chunk.material_ref);
                    hash_combine(
                        key.material_generation,
                        std::hash<std::string>{}(
                            chunk.material_ref.uuid));
                    for (glm::length_t component = 0;
                         component < material.base_color.length();
                         ++component) {
                        hash_combine(
                            key.material_generation,
                            std::hash<float>{}(
                                material.base_color[component]));
                    }
                    hash_combine(
                        key.material_generation,
                        std::hash<float>{}(material.metallic));
                    hash_combine(
                        key.material_generation,
                        std::hash<float>{}(material.roughness));
                    hash_combine(
                        key.material_generation,
                        std::hash<float>{}(
                            material.alpha_cutoff));
                    hash_combine(
                        key.material_generation,
                        static_cast<uint64_t>(
                            material.alpha_mode));
                    hash_combine(
                        key.material_generation,
                        material.double_sided ? 1 : 0);
                    hash_combine(
                        key.material_generation,
                        material.packed_metallic_roughness
                            ? 1 : 0);
                    const std::array<AssetHandle, 6> textures{
                        material.base_color_texture_ref,
                        material.normal_texture_ref,
                        material.metallic_texture_ref,
                        material.roughness_texture_ref,
                        material.occlusion_texture_ref,
                        material.emissive_texture_ref,
                    };
                    for (const AssetHandle& texture : textures)
                        hash_combine(
                            key.material_generation,
                            std::hash<std::string>{}(
                                texture.uuid));
                    const std::array<ModelInstanceTextureUv, 6>
                        texture_uvs{
                            material.base_color_uv,
                            material.normal_uv,
                            material.metallic_uv,
                            material.roughness_uv,
                            material.occlusion_uv,
                            material.emissive_uv,
                        };
                    for (const ModelInstanceTextureUv& uv :
                         texture_uvs) {
                        hash_combine(
                            key.material_generation,
                            uv.texcoord_set);
                        for (glm::length_t column = 0;
                             column < uv.transform.length();
                             ++column) {
                            for (glm::length_t row = 0;
                                 row <
                                     uv.transform[column].length();
                                 ++row) {
                                hash_combine(
                                    key.material_generation,
                                    std::hash<float>{}(
                                        uv.transform[column][row]));
                            }
                        }
                    }
                }
            }
        }
    }
    return key;
}

uint64_t visible_meshlet_candidates(
    const VisibleDrawList& draws) {
    uint64_t result = 0;
    for (const VisibleChunkDraw& draw : draws.chunk_models) {
        if (!draw.gpu_mesh) continue;
        const auto& chunks = draw.gpu_mesh->chunks();
        if (draw.chunk >= chunks.size()) continue;
        const auto& lods = chunks[draw.chunk].lods;
        if (draw.lod >= lods.size()) continue;
        result += lods[draw.lod].meshlets.size();
    }
    return result;
}

uint64_t visibility_cache_key_hash(
    const VisibilityFrameCacheKey& key) {
    uint64_t result = 1469598103934665603ull;
    hash_combine(result, key.scene_generation);
    hash_combine(result, key.camera_view_projection);
    hash_combine(result, key.viewport_width);
    hash_combine(result, key.viewport_height);
    hash_combine(result, key.model_transform_generation);
    hash_combine(result, key.chunk_residency_generation);
    hash_combine(result, key.lod_generation);
    hash_combine(result, key.material_generation);
    hash_combine(result, key.hi_z_valid ? 1 : 0);
    return result;
}

bool VulkanVisibilitySystem::init(
    VkPhysicalDevice physical_device,
    VkDevice device,
    GpuUploadQueue& upload_queue) {
    shutdown();
    if (physical_device == VK_NULL_HANDLE ||
        device == VK_NULL_HANDLE ||
        !upload_queue.accepting_uploads())
        return false;
    physical_device_ = physical_device;
    device_ = device;
    upload_queue_ = &upload_queue;
    return true;
}

void VulkanVisibilitySystem::shutdown() {
    reset();
    chunk_residency_manager_.clear();
    physical_device_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
    upload_queue_ = nullptr;
}

void VulkanVisibilitySystem::reset() {
    chunk_demand_set_.begin_frame(0);
    lod_residency_controller_.reset();
    scene_hi_z_controller_.reset();
    game_hi_z_controller_.reset();
    chunk_last_visible_frames_.clear();
    chunk_load_requested_frames_.clear();
    preload_requests_.clear();
    scene_camera_speed_ = 0.0f;
    game_camera_speed_ = 0.0f;
    previous_scene_camera_position_ = glm::vec3(0.0f);
    previous_game_camera_position_ = glm::vec3(0.0f);
    camera_history_valid_ = false;
    selected_game_object_ = {};
    statistics_ = {};
    accumulated_statistics_ = {};
    statistics_frame_count_ = 0;
    scene_visibility_cache_.reset();
    game_visibility_cache_.reset();
    demand_cache_.reset();
    visibility_cache_hits_ = 0;
    visibility_cache_misses_ = 0;
    chunk_demand_cache_hits_ = 0;
    chunk_demand_cache_misses_ = 0;
    visibility_build_ms_ = 0.0;
}

ChunkDemandMeshKey VulkanVisibilitySystem::demand_key(
    const std::shared_ptr<GpuMesh>& mesh) {
    return {
        mesh ? mesh->source_handle().uuid : std::string{},
        kGpuMeshLayoutVersion,
        reinterpret_cast<uintptr_t>(mesh.get())};
}

void VulkanVisibilitySystem::register_preload(
    std::shared_ptr<GpuMesh> mesh) {
    if (!mesh) return;
    preload_requests_[demand_key(mesh).value()] = std::move(mesh);
}

void VulkanVisibilitySystem::unregister_preload(
    const std::string& mesh_uuid) {
    std::erase_if(
        preload_requests_,
        [&mesh_uuid](const auto& entry) {
            return entry.second &&
                entry.second->source_handle().uuid == mesh_uuid;
        });
}

void VulkanVisibilitySystem::update(
    const VulkanVisibilityFrameInput& input) {
    if (!upload_queue_ || !input.scene) return;
    frame_ = input.frame;
    selected_game_object_ = input.selected_game_object;
    VisibilityView scene_frame = input.scene_view;
    VisibilityView game_frame = input.game_view;
    scene_frame.camera_velocity =
        camera_history_valid_
        ? (scene_frame.camera_position -
           previous_scene_camera_position_) * 60.0f
        : glm::vec3(0.0f);
    game_frame.camera_velocity =
        camera_history_valid_
        ? (game_frame.camera_position -
           previous_game_camera_position_) * 60.0f
        : glm::vec3(0.0f);
    previous_scene_camera_position_ =
        scene_frame.camera_position;
    previous_game_camera_position_ =
        game_frame.camera_position;
    camera_history_valid_ = true;
    scene_camera_speed_ =
        glm::length(scene_frame.camera_velocity);
    game_camera_speed_ =
        glm::length(game_frame.camera_velocity);
    const ChunkPriorityView scene_view =
        priority_view(scene_frame);
    const ChunkPriorityView game_view =
        priority_view(game_frame);

    chunk_demand_set_.begin_frame(input.warm_cache_meshes);
    uint64_t demand_topology_key = 1469598103934665603ull;
    for (const VisibilityMeshDemand& demand :
         input.external_demands) {
        hash_combine(
            demand_topology_key,
            reinterpret_cast<uintptr_t>(demand.mesh.get()));
        hash_combine(
            demand_topology_key,
            static_cast<uint64_t>(demand.source));
        hash_combine(
            demand_topology_key,
            demand.active ? 1 : 0);
    }
    for (const auto& [key, mesh] : preload_requests_) {
        hash_combine(
            demand_topology_key,
            std::hash<std::string>{}(key));
        hash_combine(
            demand_topology_key,
            reinterpret_cast<uintptr_t>(mesh.get()));
    }
    for (const SceneModelRenderData& model : input.scene->models) {
        hash_combine(
            demand_topology_key,
            std::hash<std::string>{}(
                model.game_object_id.value()));
        hash_combine(
            demand_topology_key,
            model.active ? 1 : 0);
        if (!model.runtime_instance) continue;
        hash_combine(
            demand_topology_key,
            model.runtime_instance->active() ? 1 : 0);
        for (const RenderProxyMeshRange& binding :
             model.mesh_ranges) {
            if (binding.submesh_index != 0) continue;
                hash_combine(
                    demand_topology_key,
                    reinterpret_cast<uintptr_t>(
                        binding.gpu_mesh.get()));
                if (binding.gpu_mesh)
                    hash_combine(
                        demand_topology_key,
                        binding.gpu_mesh->chunks().size());
        }
    }
    const bool demand_cache_hit =
        demand_cache_ &&
        demand_cache_->topology_key == demand_topology_key;
    std::unordered_map<std::string, size_t> mesh_offsets;
    std::unordered_set<std::string> active_history_keys;
    std::vector<Candidate> candidates;
    if (demand_cache_hit) {
        mesh_offsets = demand_cache_->mesh_offsets;
        active_history_keys =
            demand_cache_->active_history_keys;
        candidates = demand_cache_->candidates;
        for (Candidate& candidate : candidates) {
            candidate.distance =
                std::numeric_limits<float>::max();
            candidate.desired = false;
            candidate.visible = false;
            candidate.loading = false;
            candidate.selected = false;
            candidate.initial_coverage_required = false;
            candidate.priority =
                -std::numeric_limits<float>::max();
        }
        ++chunk_demand_cache_hits_;
    } else {
        ++chunk_demand_cache_misses_;
    }
    const auto add_mesh_candidates =
        [&](const std::shared_ptr<GpuMesh>& mesh,
            ChunkDemandSource source,
            bool active) -> std::optional<size_t> {
            if (!mesh || !mesh->uses_chunk_resources())
                return std::nullopt;
            const ChunkDemandMeshKey key = demand_key(mesh);
            const std::string key_value = key.value();
            const bool inserted = chunk_demand_set_.add(
                key, mesh->chunks().size(), source, active);
            if (!active) return std::nullopt;
            const auto existing = mesh_offsets.find(key_value);
            if (existing != mesh_offsets.end())
                return existing->second;
            if (!inserted) return std::nullopt;
            const size_t offset = candidates.size();
            mesh_offsets.emplace(key_value, offset);
            for (size_t chunk = 0;
                 chunk < mesh->chunks().size();
                 ++chunk) {
                const std::string history_key =
                    key_value + ":chunk:" + std::to_string(chunk);
                active_history_keys.insert(history_key);
                candidates.push_back({
                    mesh,
                    chunk,
                    std::numeric_limits<float>::max(),
                    mesh->chunk_gpu_bytes(chunk),
                    false,
                    false,
                    false,
                    false,
                    false,
                    -std::numeric_limits<float>::max(),
                    history_key,
                    {
                        key.mesh_uuid.empty()
                            ? key_value : key.mesh_uuid,
                        static_cast<uint32_t>(chunk),
                    },
                });
            }
            return offset;
        };

    for (const VisibilityMeshDemand& demand :
         input.external_demands) {
        const auto offset = add_mesh_candidates(
            demand.mesh, demand.source, demand.active);
        if (!offset || !demand.active) continue;
        for (size_t chunk = 0;
             chunk < demand.mesh->chunks().size();
             ++chunk) {
            Candidate& candidate = candidates[*offset + chunk];
            candidate.visible = true;
            candidate.initial_coverage_required |=
                demand.initial_coverage_required;
            const float source_priority =
                demand.source == ChunkDemandSource::PendingUpload
                ? 100000.0f : 50000.0f;
            candidate.priority =
                std::max(candidate.priority, source_priority);
        }
    }
    for (const auto& [key, mesh] : preload_requests_) {
        (void)key;
        const auto offset = add_mesh_candidates(
            mesh, ChunkDemandSource::Preload, true);
        if (!offset) continue;
        for (size_t chunk = 0;
             chunk < mesh->chunks().size();
             ++chunk) {
            Candidate& candidate = candidates[*offset + chunk];
            candidate.visible = true;
            candidate.priority =
                std::max(candidate.priority, 50000.0f);
        }
    }

    std::unordered_set<std::string> active_game_objects;
    for (const SceneModelRenderData& model_data :
         input.scene->models) {
        const ModelInstance* instance =
            model_data.runtime_instance;
        const bool active =
            model_data.active && instance && instance->active();
        if (!active) continue;
        active_game_objects.insert(
            model_data.game_object_id.value());
        for (const RenderProxyNode& node : model_data.nodes) {
            uint32_t previous_binding = UINT32_MAX;
            for (uint32_t range_index = node.mesh_range_begin;
                 range_index < node.mesh_range_begin +
                     node.mesh_range_count;
                 ++range_index) {
                const RenderProxyMeshRange& binding =
                    model_data.mesh_ranges[range_index];
                if (binding.mesh_binding_index == previous_binding)
                    continue;
                previous_binding = binding.mesh_binding_index;
                if (!binding.gpu_mesh ||
                    !binding.gpu_mesh->uses_chunk_resources())
                    continue;
                const auto offset = add_mesh_candidates(
                    binding.gpu_mesh,
                    ChunkDemandSource::SceneInstance,
                    active);
                if (!offset) continue;
                for (size_t chunk = 0;
                     chunk < binding.gpu_mesh->chunks().size();
                     ++chunk) {
                    Candidate& candidate =
                        candidates[*offset + chunk];
                    ChunkPriorityCandidate priority_candidate;
                    priority_candidate.world_bounds =
                        chunk < binding.chunk_world_bounds.size()
                        ? binding.chunk_world_bounds[chunk]
                        : binding.gpu_mesh->chunks()[chunk]
                            .bounds.transformed(node.transform);
                    priority_candidate.active = true;
                    priority_candidate.selected =
                        input.selected_game_object ==
                        model_data.game_object_id;
                    candidate.selected |=
                        priority_candidate.selected;
                    candidate.initial_coverage_required |=
                        !instance->render_ready();
                    priority_candidate.current_frame = frame_;
                    priority_candidate.last_visible_frame =
                        chunk_last_visible_frames_[
                            candidate.history_key];
                    priority_candidate.load_requested_frame =
                        chunk_load_requested_frames_[
                            candidate.history_key];
                    priority_candidate.lod_geometric_errors
                        .push_back(0.0f);
                    for (const auto& lod :
                         binding.gpu_mesh->chunks()[chunk].lods) {
                        if (priority_candidate
                                .lod_geometric_errors.size() <=
                            lod.level) {
                            priority_candidate
                                .lod_geometric_errors.resize(
                                    static_cast<size_t>(
                                        lod.level) + 1U,
                                    lod.geometric_error);
                        }
                        priority_candidate
                            .lod_geometric_errors[lod.level] =
                            lod.geometric_error;
                    }
                    const ChunkPriorityResult priority =
                        chunk_priority_calculator_.calculate(
                            priority_candidate,
                            scene_view,
                            game_view);
                    if (!priority.demanded) continue;
                    chunk_last_visible_frames_[
                        candidate.history_key] = frame_;
                    candidate.visible = true;
                    candidate.distance = std::min(
                        candidate.distance, priority.distance);
                    candidate.priority = std::max(
                        candidate.priority, priority.priority);
                }
            }
        }
    }
    if (!demand_cache_hit) {
        demand_cache_ = std::make_shared<DemandCacheEntry>(
            DemandCacheEntry{
                demand_topology_key,
                candidates,
                mesh_offsets,
                active_history_keys,
            });
    }

    std::erase_if(
        chunk_last_visible_frames_,
        [&active_history_keys](const auto& entry) {
            return !active_history_keys.contains(entry.first);
        });
    std::erase_if(
        chunk_load_requested_frames_,
        [&active_history_keys](const auto& entry) {
            return !active_history_keys.contains(entry.first);
        });
    lod_residency_controller_.retain_game_objects(
        active_game_objects);
    std::sort(
        candidates.begin(), candidates.end(),
        [](const Candidate& left, const Candidate& right) {
            if (left.priority != right.priority)
                return left.priority > right.priority;
            return left.distance < right.distance;
        });

    std::vector<ChunkBudgetDemand> budget_demands;
    budget_demands.reserve(candidates.size());
    for (Candidate& candidate : candidates) {
        const bool resident =
            candidate.mesh->chunk_resident(candidate.chunk);
        const auto residency =
            candidate.mesh->chunks()[candidate.chunk].residency;
        candidate.loading =
            residency ==
            GpuMeshChunk::ResidencyState::Uploading;
        budget_demands.push_back({
            candidate.residency_key,
            candidate.bytes,
            candidate.priority,
            chunk_last_visible_frames_[candidate.history_key],
            candidate.visible,
            resident,
            candidate.loading,
            residency == GpuMeshChunk::ResidencyState::Failed,
            candidate.visible && resident,
            candidate.selected,
            candidate.initial_coverage_required,
        });
        if (candidate.visible &&
            !chunk_load_requested_frames_.contains(
                candidate.history_key)) {
            chunk_load_requested_frames_[
                candidate.history_key] = frame_;
        }
    }
    ChunkBudgetPolicy policy;
    policy.cooldown_frames =
        chunk_residency_manager_.cooldown_frames();
    const ChunkBudgetPlan plan =
        chunk_residency_manager_.plan_budget(
            std::move(budget_demands), frame_, policy);
    for (Candidate& candidate : candidates) {
        const ChunkBudgetDecision* decision =
            plan.find(candidate.residency_key);
        candidate.desired = decision &&
            (decision->action == ChunkBudgetAction::Load ||
             decision->action ==
                ChunkBudgetAction::KeepResident);
    }

    size_t new_chunks = 0;
    for (Candidate& candidate : candidates) {
        const bool resident =
            candidate.mesh->chunk_resident(candidate.chunk);
        const auto residency =
            candidate.mesh->chunks()[candidate.chunk].residency;
        const bool needs_load =
            candidate.desired && !resident &&
            residency != GpuMeshChunk::ResidencyState::Uploading;
        if (needs_load &&
            new_chunks >= kMaximumNewChunksPerFrame)
            continue;
        if (needs_load) ++new_chunks;
        std::string error;
        if (!candidate.mesh->set_chunk_resident(
                candidate.chunk,
                candidate.desired,
                physical_device_,
                device_,
                *upload_queue_,
                &error)) {
            NEXUS_ERROR(
                "Chunk streaming failed: mesh='{}' chunk={}: {}",
                candidate.mesh->name(),
                candidate.chunk,
                error);
        }
    }

    statistics_.demand = chunk_demand_set_.statistics();
    statistics_.residency = plan.statistics;
    statistics_.lods = lod_residency_controller_.statistics();
    statistics_.visibility_history_entries =
        chunk_last_visible_frames_.size();
    statistics_.request_history_entries =
        chunk_load_requested_frames_.size();
    statistics_.runtime_detached_models =
        input.runtime_detached_models;
    statistics_.chunk_demand_cache_hits =
        chunk_demand_cache_hits_;
    statistics_.chunk_demand_cache_misses =
        chunk_demand_cache_misses_;
    if (frame_ % 120 == 0) {
        const auto& demand = statistics_.demand;
        NEXUS_TRACE(
            "Chunk Demand: ActiveDemandMesh={}, RuntimeDetachedModel={}, "
            "WarmCachedMesh={}, "
            "ChunkCandidate={}, SceneSources={}, PendingSources={}, "
            "PreloadSources={}",
            demand.active_demand_meshes,
            statistics_.runtime_detached_models,
            demand.warm_cached_meshes,
            demand.chunk_candidates,
            demand.scene_sources,
            demand.pending_sources,
            demand.preload_sources);
        NEXUS_TRACE(
            "Chunk Demand Cache: Hit={} Miss={}",
            chunk_demand_cache_hits_,
            chunk_demand_cache_misses_);
        chunk_demand_cache_hits_ = 0;
        chunk_demand_cache_misses_ = 0;
        const auto& residency = statistics_.residency;
        NEXUS_TRACE(
            "Chunk Residency: Requested={}, Loading={}, Resident={}, "
            "Evicted={}, BudgetBlocked={}, Failed={}, Bytes={}/{}",
            residency.requested,
            residency.loading,
            residency.resident,
            residency.evicted,
            residency.budget_blocked,
            residency.failed,
            residency.selected_bytes,
            residency.budget_bytes);
        for (size_t lod = 0;
             lod < statistics_.lods.size();
             ++lod) {
            NEXUS_TRACE(
                "LOD Residency: LOD{} Resident={}, Requested={}, "
                "DrawCount={}",
                lod,
                statistics_.lods[lod].resident,
                statistics_.lods[lod].requested,
                statistics_.lods[lod].draw_count);
        }
        lod_residency_controller_.clear_statistics();
    }
}

VisibleDrawList VulkanVisibilitySystem::build_visible_draw_list(
    const SceneRenderData& scene,
    const VulkanVisibilityViewInput& input) {
    const auto build_begin = std::chrono::steady_clock::now();
    const VisibilityFrameCacheKey cache_key =
        make_visibility_cache_key(
            scene,
            input,
            lod_residency_controller_.generation());
    const uint64_t cache_key_hash =
        visibility_cache_key_hash(cache_key);
    std::shared_ptr<VisibilityCacheEntry>& cache =
        input.view == VisibilityViewKind::Scene
        ? scene_visibility_cache_
        : game_visibility_cache_;
    if (cache && cache->key == cache_key) {
        VisibleDrawList result = cache->draws;
        result.visibility_cache_hit = true;
        result.cache_key_hash = cache_key_hash;
        result.hi_z = controller(input.view).begin_frame({
            input.hi_z_requested,
            input.depth_history_valid,
            result.model_loading,
            input.camera.viewport_width,
            input.camera.viewport_height,
            input.scene_generation,
            result.content_signature,
            visible_meshlet_candidates(result),
            input.camera.camera_position,
            input.camera.view_projection,
        });
        ++visibility_cache_hits_;
        visibility_build_ms_ +=
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - build_begin)
                .count();
        statistics_.visibility_cache_hits =
            visibility_cache_hits_;
        statistics_.visibility_cache_misses =
            visibility_cache_misses_;
        statistics_.visibility_build_ms =
            visibility_build_ms_;
        if (input.view == VisibilityViewKind::Scene &&
            frame_ != 0 && frame_ % 120 == 0) {
            NEXUS_TRACE(
                "Visibility Frame Cache: VisibilityCacheHit={} "
                "VisibilityCacheMiss={} BuildMs={:.3f}",
                visibility_cache_hits_,
                visibility_cache_misses_,
                visibility_build_ms_);
            visibility_cache_hits_ = 0;
            visibility_cache_misses_ = 0;
            visibility_build_ms_ = 0.0;
        }
        return result;
    }
    ++visibility_cache_misses_;
    VisibleDrawList result;
    result.content_signature = 1469598103934665603ull;
    result.cache_key_hash = cache_key_hash;
    const Frustum frustum =
        Frustum::from_view_projection(input.camera.view_projection);
    for (const SceneMeshRenderData& mesh :
         scene.mesh_renderers) {
        hash_combine(
            result.content_signature,
            std::hash<std::string>{}(
                mesh.game_object_id.value()));
        hash_combine(
            result.content_signature,
            mesh.active ? 1 : 0);
        hash_matrix(
            result.content_signature,
            mesh.world_transform);
        if (mesh.active && mesh.mesh_ready && mesh.world_bounds.valid() &&
            frustum.intersects(mesh.world_bounds))
            result.mesh_renderers.push_back(mesh);
    }

    LodDrawItemRegistry visible_lod_draw_items;
    for (const SceneModelRenderData& model : scene.models) {
        hash_combine(
            result.content_signature,
            std::hash<std::string>{}(
                model.game_object_id.value()));
        hash_combine(
            result.content_signature,
            model.active ? 1 : 0);
        if (!model.runtime_instance) continue;
        const ModelInstance* instance = model.runtime_instance;
        const bool active =
            model.active && instance->active();
        const bool ready = instance->render_ready();
        hash_combine(
            result.content_signature, ready ? 1 : 0);
        for (const RenderProxyNode& proxy_node : model.nodes)
            hash_matrix(result.content_signature, proxy_node.transform);
        result.model_loading |= active && !ready;
        // InitialCoverage is an atomic presentation gate. Never expose the
        // subset of low-LOD chunks which happened to finish first.
        if (!active || !ready)
            continue;
        for (const RenderProxyNode& node : model.nodes) {
            uint32_t previous_binding = UINT32_MAX;
            for (uint32_t range_index = node.mesh_range_begin;
                 range_index < node.mesh_range_begin +
                     node.mesh_range_count;
                 ++range_index) {
                const RenderProxyMeshRange& binding =
                    model.mesh_ranges[range_index];
                if (binding.mesh_binding_index == previous_binding)
                    continue;
                previous_binding = binding.mesh_binding_index;
                if (!binding.gpu_mesh ||
                    !binding.gpu_mesh->valid())
                    continue;
                if (!binding.gpu_mesh->uses_chunk_resources()) {
                    result.legacy_models.push_back({
                        model.game_object_id,
                        node.selection_id,
                        instance,
                        node.node_index,
                        node.transform,
                        binding.gpu_mesh,
                        selected_game_object_ ==
                            model.game_object_id,
                    });
                    continue;
                }
                const auto& chunks = binding.gpu_mesh->chunks();
                for (size_t chunk_index = 0;
                     chunk_index < chunks.size();
                     ++chunk_index) {
                    if (!binding.gpu_mesh->chunk_resident(
                            chunk_index))
                        continue;
                    const auto& chunk = chunks[chunk_index];
                    const Aabb world_bounds =
                        chunk_index <
                            binding.chunk_world_bounds.size()
                        ? binding.chunk_world_bounds[chunk_index]
                        : chunk.bounds.transformed(node.transform);
                    if (!frustum.intersects(world_bounds))
                        continue;
                    const float radius = std::max(
                        glm::length(world_bounds.extent()),
                        0.01f);
                    const float distance = std::max(
                        glm::length(
                            world_bounds.center() -
                            input.camera.camera_position),
                        0.01f);
                    const float local_radius = std::max(
                        glm::length(chunk.bounds.extent()),
                        0.01f);
                    size_t lod_level = 0;
                    if (!chunk.lods.empty()) {
                        LodSelectionInput lod_input;
                        lod_input.consumer_key = make_lod_consumer_key(
                            input.view == VisibilityViewKind::Scene,
                            model.game_object_id.value(),
                            binding.gpu_mesh->source_handle().uuid,
                            static_cast<uint32_t>(chunk_index));
                        lod_input.frame = frame_;
                        lod_input.distance = distance;
                        lod_input.world_scale =
                            radius / local_radius;
                        lod_input.viewport_height =
                            static_cast<float>(
                                input.camera.viewport_height);
                        lod_input.projected_radius_pixels =
                            radius * lod_input.viewport_height /
                            std::max(distance, 0.01f);
                        lod_input.camera_speed =
                            camera_speed(input.view);
                        lod_input.geometric_errors.resize(
                            chunk.lods.size(), 0.0f);
                        lod_input.resident.resize(
                            chunk.lods.size(), false);
                        lod_input.failed.resize(
                            chunk.lods.size(), false);
                        for (size_t lod = 0;
                             lod < chunk.lods.size();
                             ++lod) {
                            lod_input.geometric_errors[lod] =
                                chunk.lods[lod].geometric_error;
                            lod_input.resident[lod] =
                                binding.gpu_mesh->lod_resident(
                                    chunk_index, lod);
                            lod_input.failed[lod] =
                                binding.gpu_mesh->lod_failed(
                                    chunk_index, lod);
                        }
                        const LodSelectionResult selection =
                            lod_residency_controller_.select(
                                lod_input);
                        if (!selection.drawable)
                            continue;
                        lod_level = selection.draw_lod;
                    }
                    const LodDrawItemKey draw_key{
                        model.game_object_id.value(),
                        binding.gpu_mesh->source_handle().uuid,
                        static_cast<uint32_t>(chunk_index),
                    };
                    uint32_t previous_lod = 0;
                    const LodDrawItemInsertResult insert_result =
                        visible_lod_draw_items.insert(
                            draw_key,
                            static_cast<uint32_t>(lod_level),
                            &previous_lod);
                    if (insert_result !=
                        LodDrawItemInsertResult::Added) {
                        NEXUS_ERROR(
                            "Duplicate VisibleDrawList Chunk rejected: "
                            "object='{}' mesh='{}' chunk={} "
                            "previousLod={} duplicateLod={} reason='{}'",
                            model.game_object_id.value(),
                            binding.gpu_mesh->source_handle().uuid,
                            chunk_index,
                            previous_lod,
                            lod_level,
                            insert_result ==
                                    LodDrawItemInsertResult::
                                        DuplicateDifferentLod
                                ? "multiple LOD selections"
                                : "duplicate Draw Item");
                        continue;
                    }
                    result.chunk_models.push_back({
                        model.game_object_id,
                        node.selection_id,
                        instance,
                        node.node_index,
                        node.transform,
                        binding.gpu_mesh,
                        chunk_index,
                        lod_level,
                        world_bounds,
                        selected_game_object_ ==
                            model.game_object_id,
                    });
                }
            }
        }
    }

    result.hi_z = controller(input.view).begin_frame({
        input.hi_z_requested,
        input.depth_history_valid,
        result.model_loading,
        input.camera.viewport_width,
        input.camera.viewport_height,
        input.scene_generation,
        result.content_signature,
        visible_meshlet_candidates(result),
        input.camera.camera_position,
        input.camera.view_projection,
    });
    VisibilityFrameCacheKey committed_cache_key = cache_key;
    committed_cache_key.lod_generation =
        lod_residency_controller_.generation();
    result.cache_key_hash =
        visibility_cache_key_hash(committed_cache_key);
    cache = std::make_shared<VisibilityCacheEntry>(
        VisibilityCacheEntry{committed_cache_key, result});
    const double build_ms =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - build_begin)
            .count();
    visibility_build_ms_ += build_ms;
    statistics_.visibility_cache_hits = visibility_cache_hits_;
    statistics_.visibility_cache_misses = visibility_cache_misses_;
    statistics_.visibility_build_ms = visibility_build_ms_;
    if (input.view == VisibilityViewKind::Scene &&
        frame_ != 0 && frame_ % 120 == 0) {
        NEXUS_TRACE(
            "Visibility Frame Cache: VisibilityCacheHit={} "
            "VisibilityCacheMiss={} BuildMs={:.3f}",
            visibility_cache_hits_,
            visibility_cache_misses_,
            visibility_build_ms_);
        visibility_cache_hits_ = 0;
        visibility_cache_misses_ = 0;
        visibility_build_ms_ = 0.0;
    }
    return result;
}

HiZOcclusionController& VulkanVisibilitySystem::controller(
    VisibilityViewKind view) {
    return view == VisibilityViewKind::Scene
        ? scene_hi_z_controller_ : game_hi_z_controller_;
}

void VulkanVisibilitySystem::end_view(
    VisibilityViewKind view,
    bool depth_written) {
    controller(view).end_frame(depth_written);
}

void VulkanVisibilitySystem::report_hi_z_performance(
    VisibilityViewKind view,
    uint64_t candidates,
    uint64_t visible,
    double total_cost_milliseconds) {
    controller(view).report_performance(
        candidates, visible, total_cost_milliseconds);
}

void VulkanVisibilitySystem::invalidate_depth_history() {
    scene_hi_z_controller_.reset();
    game_hi_z_controller_.reset();
}

MeshletVisibilityResult VulkanVisibilitySystem::evaluate_meshlet(
    const GpuMeshChunk::Meshlet& meshlet,
    const glm::mat4& model,
    const glm::vec3& camera_position,
    const Frustum* frustum,
    bool double_sided) const {
    return evaluate_meshlet_visibility(
        meshlet,
        model,
        camera_position,
        frustum,
        double_sided);
}

bool VulkanVisibilitySystem::validate_meshlet_ranges(
    const GpuMesh& mesh,
    size_t chunk,
    size_t lod,
    std::string* error) const {
    if (!mesh.validate_chunk_ranges(chunk, error))
        return false;
    if (chunk >= mesh.chunks().size()) {
        if (error) *error = "Chunk index is out of range";
        return false;
    }
    return validate_meshlet_draw_ranges(
        mesh.chunks()[chunk], lod, error);
}

void VulkanVisibilitySystem::begin_render_frame() {
    statistics_.meshlet_candidates = 0;
    statistics_.meshlet_visible = 0;
    statistics_.meshlet_culled = 0;
    statistics_.meshlet_occluded = 0;
    statistics_.meshlet_fallback = 0;
    statistics_.meshlet_submitted = 0;
}

void VulkanVisibilitySystem::record_meshlet_candidates(
    uint64_t count) {
    statistics_.meshlet_candidates += count;
}

void VulkanVisibilitySystem::record_meshlet_visible(
    uint64_t count) {
    statistics_.meshlet_visible += count;
}

void VulkanVisibilitySystem::record_meshlet_culled(
    uint64_t count) {
    statistics_.meshlet_culled += count;
}

void VulkanVisibilitySystem::record_meshlet_occluded(
    uint64_t count) {
    statistics_.meshlet_occluded += count;
}

void VulkanVisibilitySystem::record_meshlet_fallback(
    uint64_t count) {
    statistics_.meshlet_fallback += count;
}

void VulkanVisibilitySystem::record_meshlet_submitted(
    uint64_t count) {
    statistics_.meshlet_submitted += count;
}

void VulkanVisibilitySystem::finish_render_frame(
    bool automatic_lod,
    bool meshlet_culling,
    bool hi_z) {
    accumulated_statistics_.meshlet_candidates +=
        statistics_.meshlet_candidates;
    accumulated_statistics_.meshlet_visible +=
        statistics_.meshlet_visible;
    accumulated_statistics_.meshlet_culled +=
        statistics_.meshlet_culled;
    accumulated_statistics_.meshlet_occluded +=
        statistics_.meshlet_occluded;
    accumulated_statistics_.meshlet_fallback +=
        statistics_.meshlet_fallback;
    accumulated_statistics_.meshlet_submitted +=
        statistics_.meshlet_submitted;
    if (++statistics_frame_count_ < 120) return;
    NEXUS_TRACE(
        "Meshlet Visibility [120 frames]: Candidate={}, Visible={}, "
        "Culled={}, Occluded={}, Fallback={}, Submitted={}, "
        "automaticLOD={}, meshletCulling={}, hiZ={}",
        accumulated_statistics_.meshlet_candidates,
        accumulated_statistics_.meshlet_visible,
        accumulated_statistics_.meshlet_culled,
        accumulated_statistics_.meshlet_occluded,
        accumulated_statistics_.meshlet_fallback,
        accumulated_statistics_.meshlet_submitted,
        automatic_lod,
        meshlet_culling,
        hi_z);
    accumulated_statistics_ = {};
    statistics_frame_count_ = 0;
}

float VulkanVisibilitySystem::camera_speed(
    VisibilityViewKind view) const {
    return view == VisibilityViewKind::Scene
        ? scene_camera_speed_ : game_camera_speed_;
}

} // namespace nexus::rhi::vulkan

#include "VulkanVisibilitySystem.h"
#include "VisibilityFrameCacheKey.h"
#include "../../core/FrameDiagnostics.h"

namespace fd = sentwin::core::diagnostics;

#include "../../core/Log.h"
#include "../../scene/Frustum.h"
#include "../../scene/MeshRendererComponent.h"
#include "../../scene/ModelInstance.h"
#include "../../scene/ChunkPriorityGeometryCache.h"
#include <numeric>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <optional>
#include <unordered_set>

namespace sentwin::rhi::vulkan {
namespace {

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


struct VulkanVisibilitySystem::VisibilityCacheEntry {
    VisibilityFrameCacheKey key;
    VisibleDrawList draws;
};

struct VulkanVisibilitySystem::Candidate {
    std::weak_ptr<GpuMesh> mesh;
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
    bool resident_snapshot = false;
    GpuMeshChunk::ResidencyState residency_snapshot = GpuMeshChunk::ResidencyState::Unloaded;
    float previous_priority = -std::numeric_limits<float>::max();
    float previous_distance = std::numeric_limits<float>::max();
};

struct VulkanVisibilitySystem::DemandCacheEntry {
    struct Binding {
        uint32_t node = 0;
        uint32_t range = 0;
        size_t candidate_offset = 0;
        uint64_t bounds_version = 0;
        std::vector<ChunkPriorityCandidate> geometry_inputs;
    };
    struct Contribution {
        size_t candidate = 0;
        ChunkPriorityResult geometry;
    };
    struct Source {
        uint64_t bindings_version = 0;
        uint64_t topology_epoch = 0;
        uint64_t mesh_signature = 0;
        std::vector<Binding> bindings;
        std::vector<Contribution> contributions;
        ChunkPriorityGeometryCache geometry;
    };
    uint64_t scene_scope = 0;
    uint64_t topology_key = 0;
    std::vector<Candidate> candidates;
    std::unordered_map<std::string, size_t> mesh_offsets;
    std::unordered_map<std::string, size_t> mesh_counts;
    std::vector<std::pair<size_t, size_t>> free_ranges;
    std::unordered_map<std::string, Source> sources;
    std::unordered_set<std::string> active_history_keys;
    std::unordered_set<std::string> active_game_objects;
    std::vector<size_t> order;
    std::vector<size_t> canonical_order;
    ChunkBudgetWorkingSet budget;
    // Read once per Scene working set, only for controlled measurement A/B.
    bool force_budget_rebuild = std::getenv("SENTWIN_PERF_BASELINE") &&
        std::getenv("SENTWIN_DISABLE_BUDGET_CACHE");
};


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
    hash_combine(result, key.candidate_membership);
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

uint64_t draw_layout_signature(
    const VisibleDrawList& draws,
    uint64_t material_generation,
    uint64_t chunk_residency_generation) {
    uint64_t result = 1469598103934665603ull;
    hash_combine(result, material_generation);
    // A re-upload can keep the same mesh pointer and visible chunk list,
    // while replacing the GPU buffer ranges stored in a static batch.
    hash_combine(result, chunk_residency_generation);
    hash_combine(result, draws.chunk_models.size());
    for (const VisibleChunkDraw& draw : draws.chunk_models) {
        hash_combine(result, std::hash<std::string>{}(
            draw.game_object_id.value()));
        hash_combine(result, reinterpret_cast<uintptr_t>(draw.instance));
        hash_combine(result, reinterpret_cast<uintptr_t>(draw.gpu_mesh.get()));
        hash_combine(result, draw.node_index);
        hash_combine(result, draw.chunk);
        hash_combine(result, draw.lod);
        // Mirrored transforms select a different culling pipeline.
        const float determinant =
            glm::determinant(glm::mat3(draw.transform));
        hash_combine(result,
            !std::isfinite(determinant) || determinant <= 0.0f);
    }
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

void VulkanVisibilitySystem::init_for_testing(GpuUploadQueue& upload_queue) {
    shutdown();
    upload_queue_ = &upload_queue;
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
    visibility_miss_reasons_.fill(0);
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
    std::shared_ptr<GpuMesh> mesh, uint64_t scene_scope) {
    if (!mesh) return;
    if (!scene_scope && demand_cache_) scene_scope = demand_cache_->scene_scope;
    preload_requests_[demand_key(mesh).value()] = {std::move(mesh), scene_scope};
}

void VulkanVisibilitySystem::unregister_preload(
    const std::string& mesh_uuid) {
    std::erase_if(
        preload_requests_,
        [&mesh_uuid](const auto& entry) {
            return entry.second.mesh &&
                entry.second.mesh->source_handle().uuid == mesh_uuid;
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

    fd::Scope source_profile(fd::Stage::DemandSources);
    if (!demand_cache_ || demand_cache_->scene_scope != input.scene->extraction_scope) {
        // Explicit preloads carry the caller's Scene scope, not cache ownership.
        // A new-Scene registration made before its first update must survive.
        std::erase_if(preload_requests_, [&](auto& request) {
            return request.second.scene_scope && request.second.scene_scope != input.scene->extraction_scope;
        });
        for (auto& [key, request] : preload_requests_) request.scene_scope = input.scene->extraction_scope;
        demand_cache_ = std::make_shared<DemandCacheEntry>();
        demand_cache_->scene_scope = input.scene->extraction_scope;
        chunk_last_visible_frames_.clear();
        chunk_load_requested_frames_.clear();
        lod_residency_controller_.reset();
    }
    auto& working = *demand_cache_;
    const uint64_t topology_epoch = GpuMesh::topology_epoch();
    uint64_t demand_topology_key = 1469598103934665603ull;
    hash_combine(demand_topology_key, input.scene->extraction_scope);
    ChunkPriorityGeometryKey geometry_key;
    geometry_key.camera = geometry_key.viewport = geometry_key.transform = geometry_key.lod_metadata =
        1469598103934665603ull;
    const auto hash_view = [&](const ChunkPriorityView& view) {
        hash_combine(geometry_key.camera, view.enabled);
        hash_combine(geometry_key.viewport, view.enabled);
        if (!view.enabled) return;
        hash_matrix(geometry_key.camera, view.view_projection);
        hash_combine(geometry_key.viewport, view.viewport_width);
        hash_combine(geometry_key.viewport, view.viewport_height);
        hash_combine(geometry_key.camera, std::hash<float>{}(view.base_margin_ratio));
        hash_combine(geometry_key.camera, std::hash<float>{}(view.fast_motion_threshold));
        hash_combine(geometry_key.camera, std::hash<float>{}(view.fast_motion_margin_seconds));
        for (int axis = 0; axis < 3; ++axis) {
            hash_combine(geometry_key.camera, std::hash<float>{}(view.camera_position[axis]));
            hash_combine(geometry_key.camera, std::hash<float>{}(view.camera_velocity[axis]));
        }
    };
    hash_view(scene_view);
    hash_view(game_view);
    for (const VisibilityMeshDemand& demand :
         input.external_demands) {
        hash_combine(
            demand_topology_key,
            demand.mesh ? demand.mesh->resource_identity() : 0);
        hash_combine(
            demand_topology_key,
            static_cast<uint64_t>(demand.source));
        hash_combine(
            demand_topology_key,
            demand.active ? 1 : 0);
    }
    for (const auto& [key, request] : preload_requests_) {
        const auto& mesh = request.mesh;
        hash_combine(
            demand_topology_key,
            std::hash<std::string>{}(key));
        hash_combine(
            demand_topology_key,
            mesh ? mesh->resource_identity() : 0);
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
        auto& source = working.sources[model.game_object_id.value()];
        // Cache versions must describe the proxy snapshot actually consumed,
        // not a newer live pose/binding that has not been extracted yet.
        const uint64_t bindings_version = model.source_resource_binding_version
            ? model.source_resource_binding_version : model.runtime_instance->resource_binding_version();
        if (!input.scene->extraction_scope || source.bindings_version != bindings_version || source.topology_epoch != topology_epoch) {
            // Revalidate only on binding replacement or a mesh topology event.
            // Numeric identities detect in-place destroy/re-upload without retaining resources.
            std::vector<DemandCacheEntry::Binding> bindings;
            uint64_t signature = 1469598103934665603ull;
            for (uint32_t n = 0; n < model.nodes.size(); ++n) {
                const auto& node = model.nodes[n];
                uint32_t previous = UINT32_MAX;
                for (uint32_t r = node.mesh_range_begin; r < node.mesh_range_begin + node.mesh_range_count; ++r) {
                    const auto& binding = model.mesh_ranges[r];
                    if (binding.mesh_binding_index == previous) continue;
                    previous = binding.mesh_binding_index;
                    fd::count(fd::Counter::DemandSourceVisit);
                    if (!binding.gpu_mesh || !binding.gpu_mesh->uses_chunk_resources()) continue;
                    bindings.push_back({n, r});
                    hash_combine(signature, n);
                    hash_combine(signature, r);
                    hash_combine(signature, binding.gpu_mesh->resource_identity());
                    // This walk is event-driven, never on a stable hit. Staged
                    // outline promotion changes LOD metadata in the same mesh.
                    for (const auto& chunk : binding.gpu_mesh->chunks()) {
                        hash_combine(signature, chunk.lods.size());
                        for (const auto& lod : chunk.lods) {
                            hash_combine(signature, lod.level);
                            hash_combine(signature, std::hash<float>{}(lod.geometric_error));
                        }
                    }
                }
            }
            if (source.bindings_version != bindings_version || source.mesh_signature != signature) {
                if (source.bindings_version == bindings_version && source.geometry.valid())
                    fd::count(fd::Counter::DemandLodMetadataMiss);
                source.bindings = std::move(bindings);
                source.mesh_signature = signature;
                source.geometry.reset();
                fd::count(fd::Counter::DemandSourceRebuild);
            } else {
                fd::count(fd::Counter::DemandSourceReuse);
            }
            source.bindings_version = bindings_version;
            source.topology_epoch = topology_epoch;
        } else {
            fd::count(fd::Counter::DemandSourceReuse);
        }
        hash_combine(demand_topology_key, bindings_version);
        hash_combine(demand_topology_key, source.mesh_signature);
        hash_combine(
            demand_topology_key,
            model.runtime_instance->active() ? 1 : 0);
    }
    const bool demand_cache_hit = working.topology_key == demand_topology_key;
    fd::count(demand_cache_hit ? fd::Counter::DemandHit : fd::Counter::DemandMiss);
    source_profile.finish();
    fd::Scope candidates_profile(fd::Stage::DemandCandidates);
    if (!demand_cache_hit) {
        demand_cache_->topology_key = demand_topology_key;
        demand_cache_->active_history_keys.clear();
        demand_cache_->active_game_objects.clear();
        chunk_demand_set_.begin_frame(input.warm_cache_meshes);
        fd::count(fd::Counter::DemandWorkingSetRebuild);
        ++chunk_demand_cache_misses_;
    } else {
        chunk_demand_set_.reuse_frame(input.warm_cache_meshes);
        fd::count(fd::Counter::DemandWorkingSetReuse);
        ++chunk_demand_cache_hits_;
    }
    auto& candidates = demand_cache_->candidates;
    auto& mesh_offsets = demand_cache_->mesh_offsets;
    auto& active_history_keys = demand_cache_->active_history_keys;
    for (size_t index : working.order) {
        Candidate& candidate = candidates[index];
        fd::count(fd::Counter::DemandCandidateReset);
        candidate.previous_priority = candidate.priority;
        candidate.previous_distance = candidate.distance;
        candidate.distance = std::numeric_limits<float>::max();
        candidate.visible = candidate.loading = candidate.selected = false;
        candidate.initial_coverage_required = false;
        candidate.priority = -std::numeric_limits<float>::max();
    }
    if (!demand_cache_hit) fd::count(fd::Counter::DemandMembershipMiss);
    PreparedChunkPriorityView prepared_scene, prepared_game;
    bool prepared = false;
    std::unordered_set<std::string> used_meshes;
    std::vector<size_t> membership_order;
    candidates_profile.finish();
    const auto add_mesh_candidates =
        [&](const std::shared_ptr<GpuMesh>& mesh,
            ChunkDemandSource source,
            bool active) -> std::optional<size_t> {
            if (source != ChunkDemandSource::SceneInstance) fd::count(fd::Counter::DemandSourceVisit);
            if (!mesh || !mesh->uses_chunk_resources())
                return std::nullopt;
            const std::string key_value = std::to_string(mesh->resource_identity());
            if (demand_cache_hit) {
                const auto found = mesh_offsets.find(key_value);
                return active && found != mesh_offsets.end()
                    ? std::optional<size_t>(found->second) : std::nullopt;
            }
            const ChunkDemandMeshKey key = demand_key(mesh);
            auto member_key = key;
            member_key.mesh_uuid += ":resource:" + key_value;
            const bool inserted = chunk_demand_set_.add(
                member_key, mesh->chunks().size(), source, active);
            if (!active) return std::nullopt;
            const bool first_source = used_meshes.insert(key_value).second;
            const auto existing = mesh_offsets.find(key_value);
            if (existing != mesh_offsets.end()) {
                if (first_source)
                    for (size_t chunk = 0; chunk < mesh->chunks().size(); ++chunk)
                        membership_order.push_back(existing->second + chunk);
                for (size_t chunk = 0; chunk < mesh->chunks().size(); ++chunk)
                    active_history_keys.insert(candidates[existing->second + chunk].history_key);
                return existing->second;
            }
            if (!inserted) return std::nullopt;
            size_t offset = candidates.size();
            const size_t count = mesh->chunks().size();
            auto free = std::find_if(working.free_ranges.begin(), working.free_ranges.end(),
                [count](const auto& range) { return range.second >= count; });
            if (free != working.free_ranges.end()) {
                offset = free->first;
                free->first += count;
                free->second -= count;
                if (!free->second) working.free_ranges.erase(free);
            } else {
                candidates.resize(offset + count);
            }
            mesh_offsets.emplace(key_value, offset);
            working.mesh_counts.emplace(key_value, count);
            for (size_t chunk = 0; chunk < count; ++chunk) membership_order.push_back(offset + chunk);
            const std::string history_prefix = key.value() + ":resource:" + key_value;
            for (size_t chunk = 0;
                 chunk < mesh->chunks().size();
                 ++chunk) {
                const std::string history_key =
                    history_prefix + ":chunk:" + std::to_string(chunk);
                active_history_keys.insert(history_key);
                candidates[offset + chunk] = Candidate{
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
                        member_key.mesh_uuid,
                        static_cast<uint32_t>(chunk),
                    },
                };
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
    for (const auto& [key, request] : preload_requests_) {
        const auto& mesh = request.mesh;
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

    fd::Scope priority_profile(fd::Stage::DemandPriority);
    auto& active_game_objects = demand_cache_->active_game_objects;
    for (const SceneModelRenderData& model_data :
         input.scene->models) {
        const ModelInstance* instance =
            model_data.runtime_instance;
        const bool active =
            model_data.active && instance && instance->active();
        if (!active) continue;
        if (!demand_cache_hit) active_game_objects.insert(
            model_data.game_object_id.value());
        auto& source = working.sources.at(model_data.game_object_id.value());
        auto local_key = geometry_key;
        local_key.membership = source.bindings_version;
        local_key.transform = model_data.source_update_generation;
        local_key.lod_metadata = source.mesh_signature;
        // Scope zero is used by synthetic/ad-hoc callers without Scene lifetime/version guarantees.
        if (!input.scene->extraction_scope || !model_data.source_update_generation) source.geometry.reset();
        const bool valid = source.geometry.valid();
        const auto previous_key = source.geometry.key();
        const bool geometry_hit = source.geometry.begin(local_key);
        fd::count(geometry_hit ? fd::Counter::DemandGeometryHit : fd::Counter::DemandGeometryMiss);
        if (valid) {
            if (previous_key.camera != local_key.camera) fd::count(fd::Counter::DemandCameraMiss);
            if (previous_key.viewport != local_key.viewport) fd::count(fd::Counter::DemandViewportMiss);
            if (previous_key.transform != local_key.transform) fd::count(fd::Counter::DemandTransformMiss);
            if (previous_key.lod_metadata != local_key.lod_metadata) fd::count(fd::Counter::DemandLodMetadataMiss);
        }
        bool remapped = false;
        if (!demand_cache_hit) {
            for (auto& entry : source.bindings) {
                const auto& binding = model_data.mesh_ranges[entry.range];
                const auto offset = add_mesh_candidates(binding.gpu_mesh, ChunkDemandSource::SceneInstance, true);
                const size_t current = offset.value_or(SIZE_MAX);
                remapped |= entry.candidate_offset != current;
                entry.candidate_offset = current;
            }
        }
        // A different instance's Active/membership change does not rewrite this
        // source's geometry/contribution vector when its stable slots survived.
        if (!geometry_hit || remapped) {
            if (!geometry_hit && !prepared) {
                prepared_scene = chunk_priority_calculator_.prepare_view(scene_view);
                prepared_game = chunk_priority_calculator_.prepare_view(game_view);
                prepared = true;
            }
            source.contributions.clear();
            size_t geometry_index = 0;
            for (auto& entry : source.bindings) {
                const auto& binding = model_data.mesh_ranges[entry.range];
                const auto& node = model_data.nodes[entry.node];
                if (entry.candidate_offset == SIZE_MAX) continue;
                if (entry.geometry_inputs.size() != binding.gpu_mesh->chunks().size()) {
                    entry.geometry_inputs.resize(binding.gpu_mesh->chunks().size());
                    for (size_t chunk = 0; chunk < entry.geometry_inputs.size(); ++chunk) {
                        auto& errors = entry.geometry_inputs[chunk].lod_geometric_errors;
                        errors.push_back(0.0f);
                        for (const auto& lod : binding.gpu_mesh->chunks()[chunk].lods) {
                            if (errors.size() <= lod.level)
                                errors.resize(static_cast<size_t>(lod.level) + 1U, lod.geometric_error);
                            errors[lod.level] = lod.geometric_error;
                        }
                    }
                }
                if (!input.scene->extraction_scope || !entry.bounds_version ||
                    entry.bounds_version != model_data.source_update_generation) {
                    for (size_t chunk = 0; chunk < entry.geometry_inputs.size(); ++chunk)
                        entry.geometry_inputs[chunk].world_bounds = chunk < binding.chunk_world_bounds.size()
                            ? binding.chunk_world_bounds[chunk]
                            : binding.gpu_mesh->chunks()[chunk].bounds.transformed(node.transform);
                    entry.bounds_version = model_data.source_update_generation;
                }
                for (size_t chunk = 0; chunk < binding.gpu_mesh->chunks().size(); ++chunk) {
                    const auto& priority_candidate = entry.geometry_inputs[chunk];
                    const auto geometry = source.geometry.resolve(geometry_index++, [&] {
                        return chunk_priority_calculator_.calculate_geometry(
                            priority_candidate, prepared_scene, prepared_game);
                    });
                    source.contributions.push_back({entry.candidate_offset + chunk, geometry});
                }
            }
            source.geometry.finish(geometry_index);
        }
        if (geometry_hit) fd::count(fd::Counter::PriorityGeometryReuse, source.contributions.size());
        // Time-dependent loading age/recent history and selection retain their original
        // source order and per-frame semantics, even with completely stationary geometry.
        for (const auto& contribution : source.contributions) {
            Candidate& candidate = candidates[contribution.candidate];
            ChunkPriorityCandidate dynamic;
            dynamic.active = true;
            dynamic.selected = input.selected_game_object == model_data.game_object_id;
            candidate.selected |= dynamic.selected;
            candidate.initial_coverage_required |= !instance->render_ready();
            dynamic.current_frame = frame_;
            dynamic.last_visible_frame = chunk_last_visible_frames_[candidate.history_key];
            dynamic.load_requested_frame = chunk_load_requested_frames_[candidate.history_key];
            const auto priority = chunk_priority_calculator_.apply_history(dynamic, contribution.geometry);
            if (!priority.demanded) continue;
            chunk_last_visible_frames_[candidate.history_key] = frame_;
            candidate.visible = true;
            candidate.distance = std::min(candidate.distance, priority.distance);
            candidate.priority = std::max(candidate.priority, priority.priority);
        }
    }

    if (!demand_cache_hit) {
        // Unchanged meshes keep their slots and candidates. Reclaim only removed
        // mesh ranges; no GPU ownership is kept by these value/weak caches.
        std::erase_if(mesh_offsets, [&](const auto& entry) {
            if (used_meshes.contains(entry.first)) return false;
            const size_t count = working.mesh_counts.at(entry.first);
            for (size_t c = 0; c < count; ++c) candidates[entry.second + c] = {};
            working.free_ranges.emplace_back(entry.second, count);
            working.mesh_counts.erase(entry.first);
            return true;
        });
        working.canonical_order = std::move(membership_order);
        working.order = working.canonical_order;
        // Merge free ranges and return unused tail storage; repeated replacement
        // must not grow a tombstone cache without bound.
        std::sort(working.free_ranges.begin(), working.free_ranges.end());
        std::vector<std::pair<size_t, size_t>> merged;
        for (const auto& range : working.free_ranges) {
            if (!merged.empty() && merged.back().first + merged.back().second == range.first)
                merged.back().second += range.second;
            else merged.push_back(range);
        }
        while (!merged.empty() && merged.back().first + merged.back().second == candidates.size()) {
            candidates.resize(merged.back().first);
            merged.pop_back();
        }
        working.free_ranges = std::move(merged);
        std::erase_if(working.sources, [&](const auto& entry) {
            return std::none_of(input.scene->models.begin(), input.scene->models.end(),
                [&](const auto& model) { return model.game_object_id.value() == entry.first; });
        });
    }

    priority_profile.finish();
    fd::Scope history_profile(fd::Stage::DemandHistorySort);
    if (!demand_cache_hit) {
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
    }
    auto& order = demand_cache_->order;
    const bool order_changed = !demand_cache_hit ||
        std::any_of(order.begin(), order.end(), [&](size_t i) {
            const auto& candidate = candidates[i];
            return candidate.previous_priority != candidate.priority ||
                candidate.previous_distance != candidate.distance;
        });
    if (order_changed) {
        order = working.canonical_order;
        fd::count(fd::Counter::DemandSortItems, order.size());
        std::sort(order.begin(), order.end(), [&](size_t l, size_t r) {
            const Candidate& left = candidates[l];
            const Candidate& right = candidates[r];
            if (left.priority != right.priority) return left.priority > right.priority;
            return left.distance < right.distance;
        });
    } else {
        fd::count(fd::Counter::DemandOrderReuse);
    }

    history_profile.finish();
    fd::Scope residency_profile(fd::Stage::DemandResidency);
    size_t budget_input_count = 0;
    {
    fd::ResidencyDetails details;
    for (const size_t candidate_index : order) {
        Candidate& candidate = candidates[candidate_index];
        const auto mesh = candidate.mesh.lock();
        if (!mesh) continue;
        fd::count(fd::Counter::DemandResidencyChecks);
        const bool resident = mesh->chunk_resident(candidate.chunk);
        // Residency polling can publish a completed staged-detail upgrade here.
        // Budget its current payload, not the original outline's byte count.
        candidate.bytes = mesh->chunk_gpu_bytes(candidate.chunk);
        fd::Scope state_profile(fd::Stage::ResidencyState);
        const auto residency = mesh->chunks()[candidate.chunk].residency;
        candidate.resident_snapshot = resident;
        candidate.residency_snapshot = residency;
        candidate.loading =
            residency ==
            GpuMeshChunk::ResidencyState::Uploading;
        state_profile.finish();
        fd::Scope history_lookup(fd::Stage::ResidencyHistory);
        working.budget.update(budget_input_count++, candidate.residency_key, {
            {},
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
    }
    working.budget.finish_inputs(budget_input_count);
    residency_profile.finish();
    fd::Scope budget_profile(fd::Stage::DemandBudget);
    ChunkBudgetPolicy policy;
    policy.cooldown_frames =
        chunk_residency_manager_.cooldown_frames();
    const ChunkBudgetPlan& plan =
        chunk_residency_manager_.plan_budget(
            working.budget, frame_, policy, working.force_budget_rebuild);
    // A Demand sort attempt may be caused only by an age priority increment.
    // Actual input reordering is already detected by the budget identities.
    if (!working.budget.reused() || !demand_cache_hit) {
    for (size_t i : order) {
        fd::count(fd::Counter::BudgetDesiredApply);
        Candidate& candidate = candidates[i];
        const ChunkBudgetDecision* decision =
            plan.find(candidate.residency_key);
        candidate.desired = decision &&
            (decision->action == ChunkBudgetAction::Load ||
             decision->action ==
                ChunkBudgetAction::KeepResident);
    }
    }

    budget_profile.finish();
    fd::Scope restore_profile(fd::Stage::DemandRestore);
    ChunkRestoreFrameBudget restore_budget;
    const auto restore_started = std::chrono::steady_clock::now();
    double restore_enqueue_milliseconds = 0.0;
    for (const size_t candidate_index : order) {
        Candidate& candidate = candidates[candidate_index];
        const bool resident = candidate.resident_snapshot;
        const auto residency = candidate.residency_snapshot;
        if (!chunk_residency_update_required(resident, candidate.desired)) {
            fd::count(fd::Counter::DemandResidentReuse);
            continue;
        }
        const auto mesh = candidate.mesh.lock();
        if (!mesh) continue;
        const bool needs_load =
            candidate.desired && !resident &&
            residency != GpuMeshChunk::ResidencyState::Uploading;
        if (needs_load && !restore_budget.try_admit(
                candidate.bytes, restore_enqueue_milliseconds))
            continue;
        std::string error;
        const auto enqueue_started = std::chrono::steady_clock::now();
        fd::count(fd::Counter::DemandRestoreCalls);
        if (!mesh->set_chunk_resident(
                candidate.chunk,
                candidate.desired,
                physical_device_,
                device_,
                *upload_queue_,
                &error)) {
            SENTWIN_ERROR(
                "Chunk streaming failed: mesh='{}' chunk={}: {}",
                mesh->name(),
                candidate.chunk,
                error);
        }
        if (needs_load) {
            restore_enqueue_milliseconds += std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - enqueue_started).count();
        }
    }

    restore_profile.finish();
    statistics_.demand = chunk_demand_set_.statistics();
    if (frame_ % 120 == 0 && !candidates.empty()) {
        SENTWIN_TRACE("Chunk restore budget: Candidates={} Admitted={} Bytes={} CpuMs={}",
            candidates.size(), restore_budget.admitted_chunks, restore_budget.admitted_bytes,
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - restore_started).count());
    }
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
        SENTWIN_TRACE(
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
        SENTWIN_TRACE(
            "Chunk Demand Cache: Hit={} Miss={}",
            chunk_demand_cache_hits_,
            chunk_demand_cache_misses_);
        chunk_demand_cache_hits_ = 0;
        chunk_demand_cache_misses_ = 0;
        const auto& residency = statistics_.residency;
        SENTWIN_TRACE(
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
            SENTWIN_TRACE(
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

const VisibleDrawList& VulkanVisibilitySystem::build_visible_draw_list(
    const SceneRenderData& scene,
    const VulkanVisibilityViewInput& input) {
    fd::Scope profile(fd::Stage::Visibility);
    const auto build_begin = std::chrono::steady_clock::now();
    fd::Scope key_profile(fd::Stage::VisibilityKey);
    const VisibilityFrameCacheKey cache_key =
        make_visibility_cache_key(
            scene,
            input,
            lod_residency_controller_.generation());
    const uint64_t cache_key_hash =
        visibility_cache_key_hash(cache_key);
    key_profile.finish();
    std::shared_ptr<VisibilityCacheEntry>& cache =
        input.view == VisibilityViewKind::Scene
        ? scene_visibility_cache_
        : game_visibility_cache_;
    if (scene.extraction_scope != 0 && cache && cache->key == cache_key) {
        fd::count(fd::Counter::VisibilityHit);
        VisibleDrawList& result = cache->draws;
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
            SENTWIN_TRACE(
                "Visibility Frame Cache: VisibilityCacheHit={} "
                "VisibilityCacheMiss={} BuildMs={:.3f} "
                "MissReason[Scene,Camera,Viewport,Transform,Residency,"
                "LOD,Material,HiZ]=[{},{},{},{},{},{},{},{}]",
                visibility_cache_hits_,
                visibility_cache_misses_,
                visibility_build_ms_,
                visibility_miss_reasons_[0],
                visibility_miss_reasons_[1],
                visibility_miss_reasons_[2],
                visibility_miss_reasons_[3],
                visibility_miss_reasons_[4],
                visibility_miss_reasons_[5],
                visibility_miss_reasons_[6],
                visibility_miss_reasons_[7]);
            visibility_cache_hits_ = 0;
            visibility_cache_misses_ = 0;
            visibility_build_ms_ = 0.0;
            visibility_miss_reasons_.fill(0);
        }
        return result;
    }
    ++visibility_cache_misses_;
    if (cache) {
        const VisibilityFrameCacheKey& previous = cache->key;
        visibility_miss_reasons_[0] +=
            previous.candidate_membership != cache_key.candidate_membership;
        visibility_miss_reasons_[1] +=
            previous.camera_view_projection !=
            cache_key.camera_view_projection;
        visibility_miss_reasons_[2] +=
            previous.viewport_width != cache_key.viewport_width ||
            previous.viewport_height != cache_key.viewport_height;
        visibility_miss_reasons_[3] +=
            previous.model_transform_generation !=
            cache_key.model_transform_generation;
        visibility_miss_reasons_[4] +=
            previous.chunk_residency_generation !=
            cache_key.chunk_residency_generation;
        visibility_miss_reasons_[5] +=
            previous.lod_generation != cache_key.lod_generation;
        visibility_miss_reasons_[6] +=
            previous.material_generation !=
            cache_key.material_generation;
        visibility_miss_reasons_[7] +=
            previous.hi_z_valid != cache_key.hi_z_valid;
    }
    fd::count(fd::Counter::VisibilityMiss);
    fd::Scope candidate_profile(fd::Stage::VisibilityCandidates);
    VisibleDrawList result;
    result.content_signature = 1469598103934665603ull;
    result.cache_key_hash = cache_key_hash;
    result.model_transform_generation =
        cache_key.model_transform_generation;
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
                    if (binding.skin_palette && (!node.world_bounds.valid() || !frustum.intersects(node.world_bounds))) continue;
                    result.legacy_models.push_back({
                        model.game_object_id,
                        node.selection_id,
                        instance,
                        node.node_index,
                        node.transform,
                        binding.gpu_mesh,
                        selected_game_object_ ==
                            model.game_object_id,
                        model.embedded_materials,
                        binding.skin_palette,
                    });
                    continue;
                }
                const auto& chunks = binding.gpu_mesh->chunks();
                for (size_t chunk_index = 0;
                     chunk_index < chunks.size();
                     ++chunk_index) {
                    const auto lod_state = binding.gpu_mesh->chunk_lod_state(chunk_index);
                    if (!lod_state.resident)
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
                                lod_state.lod_resident(lod);
                            lod_input.failed[lod] =
                                lod_state.lod_failed(lod);
                            fd::count(fd::Counter::VisibilityLodStateReuse);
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
                        SENTWIN_ERROR(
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
                        model.embedded_materials,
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
    result.draw_layout_signature = draw_layout_signature(
        result, committed_cache_key.material_generation,
        committed_cache_key.chunk_residency_generation);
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
        SENTWIN_TRACE(
            "Visibility Frame Cache: VisibilityCacheHit={} "
            "VisibilityCacheMiss={} BuildMs={:.3f} "
            "MissReason[Scene,Camera,Viewport,Transform,Residency,"
            "LOD,Material,HiZ]=[{},{},{},{},{},{},{},{}]",
            visibility_cache_hits_,
            visibility_cache_misses_,
            visibility_build_ms_,
            visibility_miss_reasons_[0],
            visibility_miss_reasons_[1],
            visibility_miss_reasons_[2],
            visibility_miss_reasons_[3],
            visibility_miss_reasons_[4],
            visibility_miss_reasons_[5],
            visibility_miss_reasons_[6],
            visibility_miss_reasons_[7]);
        visibility_cache_hits_ = 0;
        visibility_cache_misses_ = 0;
        visibility_build_ms_ = 0.0;
        visibility_miss_reasons_.fill(0);
    }
    return cache->draws;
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
    SENTWIN_TRACE(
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

} // namespace sentwin::rhi::vulkan

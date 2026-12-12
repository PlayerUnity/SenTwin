#include "LegacyModelConversion.h"

#include "../assets/model/ModelPrefabData.h"
#include "CandidateSceneState.h"
#include "Scene.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_set>

namespace sentwin::scene {
namespace {
bool same_matrix(const glm::mat4& a, const glm::mat4& b) {
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row) {
            const auto left = a[col][row];
            const auto right = b[col][row];
            const auto rounding = 8 * std::numeric_limits<float>::epsilon() *
                std::max(std::abs(left), std::abs(right));
            if (!std::isfinite(left) || !std::isfinite(right) ||
                std::abs(left - right) > std::max(1e-5f, rounding))
                return false;
        }
    return true;
}

bool same_bounds(const Aabb& a, const Aabb& b) {
    if (!a.valid() || !b.valid()) return a.valid() == b.valid();
    return glm::all(glm::lessThanEqual(glm::abs(a.min - b.min), 1e-4f * glm::max(glm::abs(a.min), glm::vec3(1)))) &&
        glm::all(glm::lessThanEqual(glm::abs(a.max - b.max), 1e-4f * glm::max(glm::abs(a.max), glm::vec3(1))));
}

const TransformSnapshot& pose(const GameObjectSubtreeNodeSnapshot& node) {
    return std::get<TransformSnapshot>(node.components.front());
}

const assets::PersistentArtifactEntry* source_row(Scene& scene, const std::string& model) {
    const auto* row = scene.asset_manager().persistent_artifact_registry().find(model);
    return row && row->type == assets::AssetType::Model &&
        row->state == assets::ArtifactLifecycleState::Valid && !row->source_uuid.empty() &&
        !row->model_generation.empty() && !row->model_prefab.uuid.empty() ? row : nullptr;
}

bool read_hash(Scene& scene, const assets::PersistentArtifactEntry& row, std::string& hash) {
    auto& assets = scene.asset_manager();
    assets::CpuAssetCacheKey key;
    if (!assets.cpu_artifact_key(assets.project_context().artifact_root() / row.relative_path,
            assets::AssetType::Model, key) || key.uuid != row.uuid || key.content_hash.empty()) return false;
    hash = std::move(key.content_hash);
    return true;
}

bool read_source_stamp(const assets::PersistentArtifactEntry& row, std::uintmax_t& size,
    std::filesystem::file_time_type& modified) {
    assets::ModelSourceMeta meta;
    if (row.source_path.empty() || !assets::load_model_source_meta(assets::model_meta_path(row.source_path), meta) ||
        meta.source_uuid != row.source_uuid || meta.model_artifact_uuid != row.uuid ||
        meta.model_prefab_uuid != row.model_prefab.uuid || meta.generation != row.model_generation) return false;
    std::error_code error;
    size = std::filesystem::file_size(row.source_path, error);
    if (error) return false;
    modified = std::filesystem::last_write_time(row.source_path, error);
    return !error;
}

bool eligible_hierarchy(const Scene& scene, const GameObject& owner) {
    for (const auto* object = &owner; object;
         object = object->parent_id().valid() ? scene.game_object(object->parent_id()) : nullptr) {
        if (object->runtime_only() || scene.prefab_instance_link(object->id()) ||
            (object->parent_id().valid() && !scene.game_object(object->parent_id()))) return false;
    }
    return true;
}

bool same_binding(const ModelInstanceNode& live, const assets::ModelContainerNodeEntry& node,
    const assets::ModelContainerIndex& index) {
    if (live.parent_index != node.parent_index || live.source_node_path != node.source_node_path ||
        live.meshes.size() != node.mesh_indices.size() || !same_matrix(live.local_transform, node.local_transform))
        return false;
    for (std::size_t i = 0; i < live.meshes.size(); ++i) {
        const auto& mesh = index.meshes.at(node.mesh_indices[i]);
        const auto& binding = live.meshes[i];
        if (binding.mesh_ref != mesh.mesh_ref || !binding.metadata || binding.content_version.empty() ||
            binding.metadata->submeshes.size() != mesh.submeshes.size()) return false;
        for (std::size_t j = 0; j < mesh.submeshes.size(); ++j) {
            const auto& a = binding.metadata->submeshes[j];
            const auto& b = mesh.submeshes[j];
            if (a.first_index != b.first_index || a.index_count != b.index_count ||
                a.base_vertex != b.base_vertex || a.material_ref != b.material_ref ||
                !same_bounds(a.bounds, b.bounds)) return false;
        }
    }
    return true;
}

bool references_removed(const ComponentSnapshot& component, const std::unordered_set<GameObjectId>& removed) {
    return std::visit([&](const auto& value) {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, BehaviorSnapshot> || std::is_same_v<T, ScriptSnapshot>) {
            return std::ranges::any_of(value.serialized_properties, [&](const auto& property) {
                const auto* id = std::get_if<GameObjectId>(&property.value);
                return id && removed.contains(*id);
            });
        } else if constexpr (std::is_same_v<T, UIButtonSnapshot>) {
            return removed.contains(value.data.target_graphic_id);
        }
        return false;
    }, component);
}

bool same_generated_node(const SceneAuthoringGameObjectSnapshot& current,
    const GameObjectSubtreeNodeSnapshot& expected, std::size_t index) {
    if (current.parent_id != expected.parent_id || current.sibling_index != index ||
        current.name != expected.name || current.active != expected.active || current.layer != expected.layer ||
        current.components.size() != expected.components.size()) return false;
    for (const auto& component : current.components) {
        if (const auto* transform = std::get_if<TransformSnapshot>(&component)) {
            const auto& before = pose(expected).local;
            if (transform->local.position != before.position || transform->local.rotation != before.rotation ||
                transform->local.scale != before.scale) return false;
        } else if (const auto* mesh = std::get_if<MeshRendererSnapshot>(&component)) {
            const auto* source = std::get_if<MeshRendererSnapshot>(&expected.components.back());
            if (!source || mesh->embedded_model != source->embedded_model ||
                mesh->mesh_ref != source->mesh_ref || mesh->material_ref != source->material_ref) return false;
        } else return false;
    }
    return true;
}
} // namespace

std::size_t LegacyModelConversionPlan::history_bytes() const noexcept {
    auto size = sizeof(*this) + estimate_memory_bytes(generated.snapshot) +
        estimate_prefab_data_bytes(generated.source_prefab);
    for (const auto& [key, uuid] : legacy.material_overrides)
        size += sizeof(ModelMaterialOverrides::value_type) + key.capacity() + uuid.capacity();
    for (const auto& link : generated.identity.nodes)
        size += sizeof(link) + link.prefab_node_id.value.capacity() + link.game_object_id.value().capacity();
    for (const auto& id : scene_children) size += sizeof(id) + id.value().capacity();
    for (const auto& name : scene_child_names) size += sizeof(name) + name.capacity();
    return size + artifact_content_hash.capacity() + legacy.model_ref.uuid.capacity() + source_uuid.capacity() +
        project_uuid.capacity() + scene_uuid.capacity();
}

LegacyModelConversionPlan LegacyModelConversion::preview(Scene& scene, const GameObjectId& id) {
    LegacyModelConversionPlan plan;
    const auto reject = [&](std::string reason) {
        plan.diagnostic = std::move(reason);
        return std::move(plan);
    };
    try {
        auto& assets = scene.asset_manager();
        const auto& project = assets.project_context();
        if (!scene.runtime_requests_allowed_ || scene.runtime_updates_enabled() || scene.play_session_generation() ||
            project.project_uuid.empty() || scene.project_context_.project_uuid != project.project_uuid ||
            project.runtime_read_only || scene.project_context_.runtime_read_only)
            return reject("Conversion requires an editable Scene in the active Project.");
        const auto* owner = scene.game_object(id);
        const auto location = scene.query_hierarchy_location(id);
        const auto* model = owner ? owner->component<ModelComponent>() : nullptr;
        const auto* transform = owner ? owner->component<TransformComponent>() : nullptr;
        if (!model || !transform || !location) return reject("Select one legacy model GameObject.");
        if (!eligible_hierarchy(scene, *owner))
            return reject("This owner or its parent belongs to a Prefab or is runtime-only.");
        if (scene.embedded_model_renderer(id))
            return reject("An embedded MeshRenderer already owns rendering for this GameObject.");
        if (std::ranges::any_of(scene.pending_parent_bindings_,
                [&](const auto& pending) { return pending.child_id == id || pending.parent_id == id; }))
            return reject("The Scene is still resolving the model hierarchy.");
        const auto* row = source_row(scene, model->model_ref().uuid);
        if (!row) {
            const auto* unavailable = assets.persistent_artifact_registry().find(model->model_ref().uuid);
            if (unavailable && !unavailable->model_prefab.diagnostic.empty())
                return reject(unavailable->model_prefab.diagnostic);
            return reject("The model has no current static Prefab. Check the source and reimport it.");
        }
        if (!read_source_stamp(*row, plan.source_size, plan.source_write_time))
            return reject("The model source or its publishing metadata is unavailable. Check the Project asset and reimport it.");
        const auto* live = model->runtime_instance();
        if (!live || live->runtime_detached() || !live->render_ready())
            return reject("The legacy model must finish loading before it can be converted.");
        if (!read_hash(scene, *row, plan.artifact_content_hash) ||
            live->artifact_content_hash() != plan.artifact_content_hash)
            return reject("The loaded model and published Artifact differ. Reopen or reload the Scene and preview again.");
        if (live->model_ref() != model->model_ref() || live->game_object_id() != id ||
            !same_matrix(live->transform().matrix(), transform->world_transform()))
            return reject("The legacy render pose cannot be represented by this GameObject hierarchy.");

        assets::ModelContainerIndex index;
        PrefabData prefab;
        std::string error;
        if (!assets.persistent_artifact_registry().read_model_prefab(
                row->model_prefab.uuid, project.artifact_root(), index, &error) ||
            !assets::prepare_model_prefab_template(index, row->model_generation, owner->name(), prefab, &error))
            return reject("Static Model Prefab could not be read: " + error);
        if (index.skeleton_ref.valid())
            return reject("Rigged Models require explicit generated Prefab placement.");
        if (live->nodes().size() != index.nodes.size() || live->root_node() != index.root_node ||
            live->material_remaps() != index.material_remaps)
            return reject("The loaded model does not match the current template topology or material mapping.");
        auto prepared = PrefabInstantiationService::prepare(prefab, location->parent_id, location->sibling_index,
            transform->local_transform(), &error, id);
        if (!prepared || !model_prefab_binding(prefab)) return reject("Invalid generated model tree: " + error);

        std::unordered_map<std::string, GameObjectSubtreeNodeSnapshot*> nodes;
        const auto identify = [&](auto&& self, GameObjectSubtreeNodeSnapshot& node) -> void {
            nodes.emplace(node.id.value(), &node);
            for (auto& child : node.children) self(self, child);
        };
        identify(identify, prepared->snapshot.root);
        std::unordered_map<std::string, GameObjectSubtreeNodeSnapshot*> by_prefab_id;
        for (const auto& link : prepared->identity.nodes)
            by_prefab_id.emplace(link.prefab_node_id.value, nodes.at(link.game_object_id.value()));

        // Array positions here pair two views of one verified Artifact. Only
        // the generated PrefabNodeId and slot ID are written to the Scene.
        const auto verify = [&](auto&& self, std::uint32_t i, const glm::mat4& parent) -> bool {
            const auto& runtime = live->nodes().at(i);
            const auto& node = index.nodes.at(i);
            const auto* target = by_prefab_id.at(index.prefab.node_ids.at(i));
            const auto world = parent * pose(*target).local.matrix();
            if (!same_binding(runtime, node, index) || !same_matrix(world, runtime.world_transform)) return false;
            Aabb local_bounds = Aabb::invalid();
            for (const auto mesh : node.mesh_indices)
                for (const auto& range : index.meshes[mesh].submeshes)
                    local_bounds.expand(range.bounds);
            if (!node.mesh_indices.empty() && !same_bounds(local_bounds.transformed(world), runtime.world_bounds))
                return false;
            for (const auto child : runtime.children) {
                if (index.nodes.at(child).parent_index != i || !self(self, child, world)) return false;
            }
            return true;
        };
        if (!verify(verify, index.root_node, transform->world_transform()))
            return reject("The template cannot preserve the legacy geometry, world matrices or rendered bounds.");

        plan.legacy = {model->model_ref(), kComponentSnapshotVersion, model->material_overrides()};
        for (const auto& [key, uuid] : plan.legacy.material_overrides) {
            const auto* slot = live->material_slot(key);
            if (!slot || slot->node_index >= index.nodes.size() || !EmbeddedModelMesh::valid_identity(uuid)) {
                plan.unmapped_materials.emplace(key, uuid);
                continue;
            }
            auto* target = by_prefab_id.at(index.prefab.node_ids[slot->node_index]);
            auto* mesh = std::get_if<MeshRendererSnapshot>(&target->components.back());
            const auto matches = [&](const auto& entry) {
                return entry.mesh.uuid == slot->mesh_uuid && entry.submesh_index == slot->submesh_index;
            };
            if (mesh && mesh->embedded_model) {
                auto& binding = *mesh->embedded_model;
                const auto stable = std::ranges::find_if(binding.slots, matches);
                if (stable != binding.slots.end() && binding.material_overrides.emplace(stable->slot_id, uuid).second) {
                    ++plan.migrated_materials;
                    continue;
                }
            }
            plan.unmapped_materials.emplace(key, uuid);
        }

        plan.owner = id;
        plan.source_uuid = row->source_uuid;
        plan.project_uuid = project.project_uuid;
        plan.scene_uuid = scene.runtime_scene_uuid();
        plan.scene_scope = scene.runtime_scene_scope();
        plan.scene_lifetime = scene.lifetime_generation();
        plan.scene_content = scene.content_generation();
        plan.registry_generation = assets.artifact_registry_generation();
        plan.model_runtime_generation = scene.model_runtime_generation(id);
        plan.resource_binding_version = live->resource_binding_version();
        plan.generated = std::move(*prepared);
        plan.scene_children = owner->children();
        for (const auto& child : plan.scene_children)
            plan.scene_child_names.push_back(scene.game_object(child)->name());
        if (!plan.unmapped_materials.empty())
            plan.diagnostic = "Unmatched material overrides must be resolved on the legacy model before converting.";
        return plan;
    } catch (const std::exception& error) {
        return reject(error.what());
    }
}

SnapshotResult LegacyModelConversion::apply(Scene& scene, const LegacyModelConversionPlan& plan,
    LegacyModelConversionAction action, const std::function<bool()>& allow_publication) {
    using Result = SnapshotResult;
    const bool undo = action == LegacyModelConversionAction::Restore;
    const bool confirming = action == LegacyModelConversionAction::Convert;
    auto& assets = scene.asset_manager();
    const auto content = scene.content_generation();
    const auto registry = assets.artifact_registry_generation();
    const auto epoch = scene.runtime_epoch();
    const auto lifetime = scene.lifetime_generation();
    const auto scope_matches = [&] {
        return scene.runtime_requests_allowed_ && !scene.runtime_updates_enabled() &&
            !scene.play_session_generation() && !scene.project_context_.runtime_read_only &&
            !assets.project_context().runtime_read_only && scene.project_context_.project_uuid == plan.project_uuid &&
            assets.project_context().project_uuid == plan.project_uuid &&
            scene.runtime_scene_uuid() == plan.scene_uuid && scene.runtime_scene_scope() == plan.scene_scope &&
            scene.lifetime_generation() == lifetime && scene.runtime_epoch() == epoch;
    };
    try {
        if (!plan.ready() || !scope_matches())
            return Result::failed("Conversion requires the original editable Scene.");
        if (confirming && (lifetime != plan.scene_lifetime || content != plan.scene_content || registry != plan.registry_generation ||
                scene.model_runtime_generation(plan.owner) != plan.model_runtime_generation))
            return Result::failed("The conversion preview expired. Open a new preview.");
        const auto* binding = model_prefab_binding(plan.generated.source_prefab);
        const auto identity = validate_prefab_instance_identity(plan.generated.source_prefab, plan.generated.identity);
        if (!identity.success()) return Result::failed(identity.diagnostic);
        const auto* row = source_row(scene, plan.legacy.model_ref.uuid);
        std::string hash;
        const auto source_matches = [&] {
            std::uintmax_t size;
            std::filesystem::file_time_type modified;
            return read_source_stamp(*row, size, modified) && size == plan.source_size &&
                modified == plan.source_write_time && read_hash(scene, *row, hash) && hash == plan.artifact_content_hash;
        };
        if (!binding || !row || row->source_uuid != plan.source_uuid || row->model_generation != binding->generation ||
            row->model_prefab.uuid != binding->prefab.uuid || !source_matches())
            return Result::failed("The published model changed. Conversion cannot be replayed for this version.");
        auto* owner = scene.game_object(plan.owner);
        const auto location = scene.query_hierarchy_location(plan.owner);
        const auto* transform = owner ? owner->component<TransformComponent>() : nullptr;
        const auto& root = plan.generated.snapshot.root;
        if (!transform || !location || owner->runtime_only() ||
            *location != GameObjectHierarchyLocation{root.parent_id, plan.generated.snapshot.original_sibling_index} ||
            !same_matrix(transform->local_transform().matrix(), pose(root).local.matrix()))
            return Result::failed("The model owner or its placement changed.");

        auto expected_children = plan.scene_children;
        if (undo)
            for (const auto& child : root.children) expected_children.push_back(child.id);
        if (owner->children() != expected_children)
            return Result::failed("The owner now has a different set of Scene children.");
        auto* model = owner->component<ModelComponent>();
        auto* live = model ? model->runtime_instance() : nullptr;
        const auto* live_link = scene.prefab_instance_link(plan.owner);
        if (undo) {
            if (model || !live_link || live_link->instance_root_id != plan.owner ||
                live_link->prefab_node_id != plan.generated.source_prefab.root_node_id ||
                live_link->prefab_asset_uuid != binding->prefab || !live_link->source_prefab ||
                live_link->generated_overrides)
                return Result::failed("The converted Prefab association changed.");
        } else if (!eligible_hierarchy(scene, *owner) || scene.embedded_model_renderer(plan.owner) ||
            !model || model->model_ref() != plan.legacy.model_ref ||
            model->material_overrides() != plan.legacy.material_overrides || !live || !live->render_ready() ||
            live->runtime_detached() || live->artifact_content_hash() != hash ||
            !same_matrix(live->transform().matrix(), transform->world_transform()) ||
            (confirming && live->resource_binding_version() != plan.resource_binding_version)) {
            return Result::failed("The legacy model binding, render pose or material overrides changed.");
        }
        const auto old_instance = std::ranges::find_if(scene.model_instances_,
            [&](const auto& instance) { return instance.get() == live; });
        if (!undo && old_instance == scene.model_instances_.end())
            return Result::failed("The legacy runtime no longer belongs to this Scene.");

        SceneAuthoringSnapshot snapshot;
        const auto captured = capture_authoring_snapshot(scene, snapshot);
        if (!captured.success()) return Result::failed(captured.diagnostic);
        auto owner_data = std::ranges::find(snapshot.game_objects, plan.owner, &SceneAuthoringGameObjectSnapshot::id);
        if (undo) owner_data->components.emplace_back(plan.legacy);
        else std::erase_if(owner_data->components, [](const auto& component) {
            return std::holds_alternative<ModelSnapshot>(component);
        });
        std::unordered_set<GameObjectId> generated_ids;
        const auto baseline = std::make_shared<const PrefabData>(plan.generated.source_prefab);
        const auto append_or_verify = [&](auto&& self, const GameObjectSubtreeNodeSnapshot& node,
                                          std::size_t sibling) -> bool {
            if (undo) {
                const auto current = std::ranges::find(snapshot.game_objects, node.id, &SceneAuthoringGameObjectSnapshot::id);
                if (current == snapshot.game_objects.end() || !same_generated_node(*current, node, sibling)) return false;
                generated_ids.insert(node.id);
            } else {
                if (scene.game_object(node.id)) return false;
                snapshot.game_objects.push_back({node.id, node.parent_id, sibling, node.name,
                    node.active, node.components, node.layer});
            }
            for (std::size_t i = 0; i < node.children.size(); ++i)
                if (!self(self, node.children[i], i)) return false;
            return true;
        };
        for (std::size_t i = 0; i < root.children.size(); ++i)
            if (!append_or_verify(append_or_verify, root.children[i], plan.scene_children.size() + i))
                return Result::failed("A generated object ID is occupied or a converted object was edited.");
        for (const auto& link : plan.generated.identity.nodes) {
            if (undo) {
                const auto i = snapshot.prefab_links.find(link.game_object_id);
                if (i == snapshot.prefab_links.end() || i->second.prefab_node_id != link.prefab_node_id ||
                    i->second.instance_root_id != plan.owner || i->second.orphan ||
                    i->second.source_prefab != live_link->source_prefab)
                    return Result::failed("The generated node mapping changed.");
                snapshot.prefab_links.erase(i);
            } else if (!snapshot.prefab_links.emplace(link.game_object_id,
                    PrefabInstanceLink{binding->prefab, link.prefab_node_id, plan.owner,
                        false, plan.generated.source_generation, baseline}).second) {
                return Result::failed("A generated node already has a Prefab association.");
            }
        }
        if (undo) {
            for (const auto& pending : scene.pending_parent_bindings_)
                if (generated_ids.contains(pending.parent_id) || generated_ids.contains(pending.child_id))
                    return Result::failed("Undo would remove a converted part with a pending parent binding.");
            for (const auto& object : snapshot.game_objects) {
                if (generated_ids.contains(object.id)) continue;
                if (generated_ids.contains(object.parent_id) ||
                    std::ranges::any_of(object.components, [&](const auto& component) {
                        return references_removed(component, generated_ids);
                    })) return Result::failed("Undo would remove a converted part used by another Scene object.");
            }
            std::erase_if(snapshot.game_objects, [&](const auto& object) { return generated_ids.contains(object.id); });
        }
        CandidateSceneState candidate;
        const auto built = build_candidate_scene_state(snapshot, candidate);
        if (!built.success()) return Result::failed(built.diagnostic);

        // Prepare resource ownership alongside the CPU candidate. Mesh metadata
        // and the renderer's content keys are shared with the existing cache.
        const auto key = std::make_pair(binding->model.uuid, binding->generation);
        auto& embedded = scene.embedded_models_;
        const auto current_resources = embedded.find(key);
        decltype(scene.embedded_models_) new_resources;
        std::unique_ptr<ModelInstance> restored;
        if (undo) {
            if (current_resources == embedded.end() || !current_resources->second.resources->render_ready() ||
                current_resources->second.resources->artifact_content_hash() != hash)
                return Result::failed("The exact model resources are no longer available for Undo.");
            restored = current_resources->second.resources->clone_for_owner(owner->name(), plan.owner, root.parent_id);
            restored->set_active(owner->active());
            if (!restored->transform().set_from_matrix(transform->world_transform()) ||
                !same_matrix(restored->transform().matrix(), transform->world_transform()))
                return Result::failed("The legacy world pose could not be restored.");
            restored->update_world_transforms();
            restored->set_material_overrides(plan.legacy.material_overrides);
            for (const auto& [slot, uuid] : plan.legacy.material_overrides) {
                const auto material = assets.loaded_material_asset(uuid);
                restored->publish_material(uuid, material_surface_data(material ? *material : *assets.missing_material_asset(), true));
            }
            candidate.game_objects.find(plan.owner)->component<ModelComponent>()->set_runtime_instance(restored.get());
            scene.model_instances_.reserve(scene.model_instances_.size() + 1);
        } else if (current_resources == embedded.end()) {
            auto resources = live->clone_for_owner(live->name(), {}, {});
            resources->set_active(true);
            resources->set_material_overrides({});
            Scene::EmbeddedModelResources prepared;
            prepared.resources = std::move(resources);
            for (const auto& node : live->nodes())
                for (const auto& mesh : node.meshes) prepared.meshes.try_emplace(mesh.mesh_ref.uuid, mesh);
            for (const auto& node : baseline->nodes)
                for (const auto& component : node.components)
                    if (const auto* mesh = std::get_if<MeshRendererSnapshot>(&component)) {
                        for (const auto& slot : mesh->embedded_model->slots) {
                            auto& slots = prepared.slots[slot.mesh.uuid];
                            if (slots.size() == slot.submesh_index) slots.push_back(slot.slot_id);
                            else if (slots.size() < slot.submesh_index || slots[slot.submesh_index] != slot.slot_id)
                                return Result::failed("The generated mesh slot table is inconsistent.");
                        }
                    }
            new_resources.emplace(key, std::move(prepared));
        } else if (!current_resources->second.resources->render_ready() ||
            current_resources->second.resources->artifact_content_hash() != hash) {
            return Result::failed("The existing generated resource is not ready for this Artifact.");
        }
        auto generations = scene.model_runtime_generations_;
        ++generations[plan.owner];
        if ((allow_publication && !allow_publication()) || !scope_matches() ||
            scene.content_generation() != content || assets.artifact_registry_generation() != registry ||
            !source_matches())
            return Result::failed("The conversion candidate could not be published. Preview the model again.");

        // No renderer callback or resource retirement runs between these swaps.
        // The next extraction sees either the legacy owner or the complete tree.
        for (const auto& next : candidate.game_objects.objects())
            if (auto* old = scene.game_object(next->id())) next->take_unchanged_components(*old, false);
        embedded.merge(new_resources);
        scene.game_objects_.swap(candidate.game_objects);
        scene.prefab_instance_links_.swap(candidate.prefab_links);
        scene.model_runtime_generations_.swap(generations);
        if (undo) scene.model_instances_.push_back(std::move(restored));
        else scene.model_instances_.erase(old_instance);
        for (const auto& id : generated_ids) {
            scene.mesh_reference_generations_.erase(id);
            scene.material_reference_generations_.erase(id);
        }
        std::erase_if(scene.pending_model_instances_, [&](const auto& item) { return item.game_object_id == plan.owner; });
        std::erase_if(scene.missing_model_instances_, [&](const auto& item) { return item.game_object_id == plan.owner; });
        ++scene.content_generation_;
        ++scene.mesh_renderer_generation_;
        ++scene.material_binding_generation_;
        scene.render_data_cache_dirty_ = true;
        return Result::ok();
    } catch (const std::exception& error) {
        return Result::failed(error.what());
    }
}

} // namespace sentwin::scene

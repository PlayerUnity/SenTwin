#include "PrefabInstanceSyncService.h"
#include "Scene.h"
#include "GameObject.h"
#include "ComponentSnapshot.h"
#include "PrefabInstantiationService.h"
#include "../assets/prefab/PrefabAssetSerializer.h"
#include "../assets/prefab/ModelPrefabVariant.h"
#include "../assets/model/ModelPrefabData.h"
#include "../core/Log.h"

#include <algorithm>
#include <cmath>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <limits>

namespace sentwin::scene {
namespace {
using sentwin::assets::PrefabAssetSerializer;
const PrefabNodeData* node(const PrefabData& data, const std::string& id) {
    const auto found = std::find_if(data.nodes.begin(), data.nodes.end(),
        [&](const auto& value) { return value.id.value == id; });
    return found == data.nodes.end() ? nullptr : &*found;
}
const ComponentSnapshot* component(const PrefabNodeData& value, ComponentType type) {
    const auto found = std::find_if(value.components.begin(), value.components.end(),
        [&](const auto& item) { return component_type(item) == type; });
    return found == value.components.end() ? nullptr : &*found;
}
bool same_component(const ComponentSnapshot& a, const ComponentSnapshot& b) {
    if (component_type(a) != component_type(b)) return false;
    // Clone validation already has exact typed comparison, including resource UUIDs.
    GameObjectSubtreeSnapshot source, clone;
    source.root_id = GameObjectId::from_string("source"); source.root.id = source.root_id;
    clone.root_id = GameObjectId::from_string("clone"); clone.root.id = clone.root_id;
    source.root.components = {a}; clone.root.components = {b};
    GameObjectIdRemap remap{{source.root_id, clone.root_id}};
    return validate_cloned_snapshot(source, clone, remap).success;
}

bool baseline_matches(const PrefabData& baseline, std::string_view expected) {
    std::string bytes;
    return PrefabAssetSerializer::serialize_to_utf8(baseline, bytes) && bytes == expected;
}

const CameraSnapshot* camera_snapshot(const PrefabNodeData& value) {
    const auto* snapshot = component(value, ComponentType::Camera);
    return snapshot ? std::get_if<CameraSnapshot>(snapshot) : nullptr;
}

bool behavior_value_equal(const BehaviorPropertyValue& lhs,
                          const BehaviorPropertyValue& rhs) {
    if (lhs.index() != rhs.index()) return false;
    return std::visit([](const auto& a, const auto& b) {
        using A = std::decay_t<decltype(a)>;
        using B = std::decay_t<decltype(b)>;
        if constexpr (!std::is_same_v<A, B>) return false;
        else if constexpr (std::is_same_v<A, float>) return std::abs(a - b) <= 1.0e-5f;
        else if constexpr (std::is_same_v<A, glm::vec2> || std::is_same_v<A, glm::vec3>)
            return glm::all(glm::lessThanEqual(glm::abs(a - b), A(1.0e-5f)));
        else return a == b;
    }, lhs, rhs);
}

ComponentSnapshot merge_component_properties(const ComponentSnapshot& current,
                                             const ComponentSnapshot& baseline,
                                             const ComponentSnapshot& updated,
                                             bool preserve_transform) {
    const ComponentType type = component_type(updated);
    if (type == ComponentType::Transform)
        return preserve_transform ? current : updated;
    if (type == ComponentType::Camera) {
        auto result = std::get<CameraSnapshot>(updated);
        const auto& now = std::get<CameraSnapshot>(current);
        const auto& old = std::get<CameraSnapshot>(baseline);
        if (now.field_of_view_degrees != old.field_of_view_degrees) result.field_of_view_degrees = now.field_of_view_degrees;
        if (now.near_plane != old.near_plane) result.near_plane = now.near_plane;
        if (now.far_plane != old.far_plane) result.far_plane = now.far_plane;
        return result;
    }
    if (type == ComponentType::DirectionalLight) {
        auto result = std::get<DirectionalLightSnapshot>(updated);
        const auto& now = std::get<DirectionalLightSnapshot>(current);
        const auto& old = std::get<DirectionalLightSnapshot>(baseline);
        if (!glm::all(glm::equal(now.color, old.color))) result.color = now.color;
        if (now.intensity != old.intensity) result.intensity = now.intensity;
        if (now.cast_shadows != old.cast_shadows) result.cast_shadows = now.cast_shadows;
        if (now.shadow_strength != old.shadow_strength) result.shadow_strength = now.shadow_strength;
        if (now.shadow_bias != old.shadow_bias) result.shadow_bias = now.shadow_bias;
        if (now.shadow_normal_bias != old.shadow_normal_bias) result.shadow_normal_bias = now.shadow_normal_bias;
        if (now.shadow_distance != old.shadow_distance) result.shadow_distance = now.shadow_distance;
        if (now.shadow_resolution != old.shadow_resolution) result.shadow_resolution = now.shadow_resolution;
        return result;
    }
    if (type == ComponentType::PointLight) {
        auto result = std::get<PointLightSnapshot>(updated);
        const auto& now = std::get<PointLightSnapshot>(current).data;
        const auto& old = std::get<PointLightSnapshot>(baseline).data;
        if (now.color != old.color) result.data.color = now.color;
        if (now.intensity != old.intensity) result.data.intensity = now.intensity;
        if (now.range != old.range) result.data.range = now.range;
        result.data.shadow=merge_local_shadow_overrides(result.data.shadow,now.shadow,old.shadow);
        return result;
    }
    if (type == ComponentType::SpotLight) {
        auto result = std::get<SpotLightSnapshot>(updated);
        const auto& now = std::get<SpotLightSnapshot>(current).data;
        const auto& old = std::get<SpotLightSnapshot>(baseline).data;
        if (now.color != old.color) result.data.color = now.color;
        if (now.intensity != old.intensity) result.data.intensity = now.intensity;
        if (now.range != old.range) result.data.range = now.range;
        result.data.shadow=merge_local_shadow_overrides(result.data.shadow,now.shadow,old.shadow);
        if (now.inner_spot_angle != old.inner_spot_angle || now.outer_spot_angle != old.outer_spot_angle) {
            result.data.inner_spot_angle = now.inner_spot_angle;
            result.data.outer_spot_angle = now.outer_spot_angle;
        }
        return result;
    }
    if (type == ComponentType::Model) {
        auto result = std::get<ModelSnapshot>(updated);
        const auto& now = std::get<ModelSnapshot>(current);
        const auto& old = std::get<ModelSnapshot>(baseline);
        if (now.model_ref.uuid != old.model_ref.uuid) result.model_ref = now.model_ref;
        // Merge per stable slot; removals are explicit inheritance overrides.
        for(const auto& [slot,uuid]:old.material_overrides)
            if(!now.material_overrides.contains(slot))result.material_overrides.erase(slot);
        for(const auto& [slot,uuid]:now.material_overrides) {
            const auto found=old.material_overrides.find(slot);
            if(found==old.material_overrides.end()||found->second!=uuid)result.material_overrides[slot]=uuid;
        }
        return result;
    }
    if (type == ComponentType::MeshRenderer) {
        auto result = std::get<MeshRendererSnapshot>(updated);
        const auto& now = std::get<MeshRendererSnapshot>(current);
        const auto& old = std::get<MeshRendererSnapshot>(baseline);
        if (now.mesh_ref.uuid != old.mesh_ref.uuid) result.mesh_ref = now.mesh_ref;
        if (now.material_ref.uuid != old.material_ref.uuid) result.material_ref = now.material_ref;
        return result;
    }
    if (type == ComponentType::Behavior) {
        auto result = std::get<BehaviorSnapshot>(updated);
        const auto& now = std::get<BehaviorSnapshot>(current);
        const auto& old = std::get<BehaviorSnapshot>(baseline);
        if (now.enabled != old.enabled) result.enabled = now.enabled;
        for (auto& property : result.serialized_properties) {
            const auto current_property = std::find_if(now.serialized_properties.begin(),
                now.serialized_properties.end(), [&](const auto& value) {
                    return value.property_id == property.property_id;
                });
            const auto old_property = std::find_if(old.serialized_properties.begin(),
                old.serialized_properties.end(), [&](const auto& value) {
                    return value.property_id == property.property_id;
                });
            if (current_property != now.serialized_properties.end() &&
                old_property != old.serialized_properties.end() &&
                !behavior_value_equal(current_property->value, old_property->value))
                property.value = current_property->value;
        }
        return result;
    }
    return updated;
}
}

namespace {
using SceneNode = SceneAuthoringGameObjectSnapshot;
using SceneNodes = std::unordered_map<GameObjectId, SceneNode>;
using TemplateNodes = std::unordered_map<std::string, const PrefabNodeData*>;
using TemplateMapping = std::unordered_map<std::string, GameObjectId>;
using Children = std::unordered_map<GameObjectId, std::vector<GameObjectId>>;

template <class T>
auto* typed_component(T& data, ComponentType type) {
    const auto it = std::ranges::find_if(data.components,
        [type](const auto& value) { return component_type(value) == type; });
    using Pointer = decltype(&*it);
    return it == data.components.end() ? Pointer{} : &*it;
}

bool same_vec(glm::vec3 a, glm::vec3 b) {
    return glm::all(glm::lessThanEqual(glm::abs(a - b), glm::vec3(1e-5f)));
}

bool same_rotation(glm::quat a, glm::quat b) {
    const glm::vec4 lhs{a.x, a.y, a.z, a.w}, rhs{b.x, b.y, b.z, b.w};
    return std::min(glm::length(lhs - rhs), glm::length(lhs + rhs)) <= 1e-5f;
}

bool has_model_authoring(const SceneNode& current, const PrefabNodeData& old) {
    if (current.name != old.name || current.active != old.active || current.layer != old.layer ||
        current.components.size() != old.components.size()) return true;
    for (const auto& value : current.components) {
        const auto* baseline = typed_component(old, component_type(value));
        if (!baseline) return true;
        if (const auto* transform = std::get_if<TransformSnapshot>(&value)) {
            const auto& before = std::get<TransformSnapshot>(*baseline).local;
            if (!same_vec(transform->local.position, before.position) ||
                !same_rotation(transform->local.rotation, before.rotation) ||
                !same_vec(transform->local.scale, before.scale)) return true;
        } else if (const auto* mesh = std::get_if<MeshRendererSnapshot>(&value)) {
            if (mesh->embedded_model != std::get<MeshRendererSnapshot>(*baseline).embedded_model) return true;
        } else return true;
    }
    return false;
}

void collect_model_merge_references(const SceneNode& object, std::set<GameObjectId>& refs) {
    const auto add = [&](const GameObjectId& id) { if (id.valid()) refs.insert(id); };
    for (const auto& value : object.components) {
        std::visit([&](const auto& snapshot) {
            using T = std::decay_t<decltype(snapshot)>;
            if constexpr (std::is_same_v<T, BehaviorSnapshot> || std::is_same_v<T, ScriptSnapshot>) {
                for (const auto& property : snapshot.serialized_properties)
                    if (const auto* id = std::get_if<GameObjectId>(&property.value)) add(*id);
            } else if constexpr (std::is_same_v<T, UIButtonSnapshot>) {
                add(snapshot.data.target_graphic_id);
            }
        }, value);
    }
}

bool suppressed(const PrefabNodeData& source, const TemplateNodes& tree,
                const GeneratedPrefabOverrides& overrides) {
    auto* node = &source;
    while (node) {
        if (overrides.removed_nodes.contains(node->id.value)) return true;
        const auto parent = tree.find(node->parent_id.value);
        node = parent == tree.end() ? nullptr : parent->second;
    }
    return false;
}

bool merge_model_node(SceneNode& local, const PrefabNodeData& old, const PrefabNodeData& remote,
                      bool root, const GeneratedPrefabOverrides& overrides, bool& mesh_changed,
                      std::vector<PrefabSyncConflict>& conflicts, const GameObjectId& root_id) {
    if (local.name == old.name) local.name = remote.name;
    if (local.active == old.active) local.active = remote.active;
    if (local.layer == old.layer) local.layer = remote.layer;
    auto* local_transform = typed_component(local, ComponentType::Transform);
    if (!local_transform) return false;
    auto& transform = std::get<TransformSnapshot>(*local_transform).local;
    const auto& before = std::get<TransformSnapshot>(*typed_component(old, ComponentType::Transform)).local;
    const auto& next = std::get<TransformSnapshot>(*typed_component(remote, ComponentType::Transform)).local;
    if (!root && same_vec(transform.position, before.position)) transform.position = next.position;
    if (!root && same_rotation(transform.rotation, before.rotation)) transform.rotation = next.rotation;
    if (same_vec(transform.scale, before.scale)) transform.scale = next.scale;

    auto* current = typed_component(local, ComponentType::MeshRenderer);
    const auto* previous = typed_component(old, ComponentType::MeshRenderer);
    const auto* incoming = typed_component(remote, ComponentType::MeshRenderer);
    if (overrides.removed_mesh_renderers.contains(remote.id.value))
        return current == nullptr;
    if (!current && previous) return false; // unexplained loss, not a recorded removal
    if (!current && incoming) {
        if (typed_component(local, ComponentType::Model)) return false;
        local.components.push_back(*incoming);
        mesh_changed = true;
    } else if (current && previous && incoming) {
        auto replacement = std::get<MeshRendererSnapshot>(*incoming);
        const auto& actual = std::get<MeshRendererSnapshot>(*current).embedded_model;
        const auto& baseline = std::get<MeshRendererSnapshot>(*previous).embedded_model;
        if (!actual || !baseline || !replacement.embedded_model || actual->model != baseline->model || actual->prefab != baseline->prefab ||
            actual->generation != baseline->generation || actual->slots != baseline->slots) return false;
        for (const auto& [slot_id, uuid] : actual->material_overrides) {
            const auto* old_slot = baseline->find_slot(slot_id);
            const auto* new_slot = replacement.embedded_model->find_slot(slot_id);
            if (new_slot && (!old_slot || old_slot->mesh != new_slot->mesh)) return false;
            replacement.embedded_model->material_overrides.emplace(slot_id, uuid);
            if (!new_slot) conflicts.push_back({root_id, remote.id, "Material override retained for a removed slot"});
        }
        mesh_changed = true;
        *current = std::move(replacement);
    } else if (current && previous && !incoming) {
        const auto& actual = std::get<MeshRendererSnapshot>(*current).embedded_model;
        if (!actual) return false;
        if (!actual->material_overrides.empty()) {
            conflicts.push_back({root_id, remote.id, "Removed source renderer retained with authored material bindings"});
        } else {
            std::erase_if(local.components, [](const auto& value) { return component_type(value) == ComponentType::MeshRenderer; });
            mesh_changed = true;
        }
    } else if (current && incoming) {
        return false; // user component and new source component occupy the same type
    }
    return true;
}

bool merge_model_tree(const GameObjectId& root, const PrefabInstanceLink& instance,
    std::shared_ptr<const PrefabData> updated, SceneNodes& objects, Children& children,
    std::vector<GameObjectId>& order, PrefabInstanceLinks& links,
    const std::set<GameObjectId>& refs, std::set<GameObjectId>& replaced_meshes,
    std::set<GameObjectId>& deleted, PrefabSyncResult& result, std::string& error) {
    const auto fail = [&](std::string why) { error = std::move(why); return false; };
    const auto& old = *instance.source_prefab;
    if (old.asset_uuid != updated->asset_uuid || old.root_node_id != updated->root_node_id ||
        !validate_prefab_data(old).success() || !validate_prefab_data(*updated).success() ||
        instance.source_generation == std::numeric_limits<uint64_t>::max())
        return fail("Invalid or mismatched saved Model Prefab baseline");
    const GeneratedPrefabOverrides empty;
    const auto& overrides = instance.generated_overrides ? *instance.generated_overrides : empty;
    TemplateNodes before, after;
    TemplateMapping mapped;
    std::unordered_map<GameObjectId, const PrefabNodeData*> old_by_object;
    for (const auto& source : old.nodes) before.emplace(source.id.value, &source);
    for (const auto& source : updated->nodes) after.emplace(source.id.value, &source);
    for (const auto& [id, link] : links) {
        if (link.instance_root_id != root) continue;
        const auto baseline = before.find(link.prefab_node_id.value);
        if (!link.prefab_node_id.valid() || link.prefab_asset_uuid != instance.prefab_asset_uuid ||
            link.source_prefab != instance.source_prefab || link.source_generation != instance.source_generation ||
            !objects.contains(id) || !mapped.emplace(link.prefab_node_id.value, id).second ||
            (baseline == before.end() && !link.orphan))
            return fail("Ambiguous Model Prefab node mapping");
        if (baseline != before.end()) old_by_object.emplace(id, baseline->second);
    }
    if (!mapped.contains(old.root_node_id.value) || mapped.at(old.root_node_id.value) != root ||
        overrides.removed_nodes.contains(old.root_node_id.value)) return fail("Invalid Model Prefab root mapping");
    for (const auto& base : old.nodes)
        if (mapped.contains(base.id.value) == suppressed(base, before, overrides))
            return fail("Model Prefab mapping does not match the saved removal records");
    for (const auto& [id, base] : old_by_object) {
        if (id != root && (!mapped.contains(base->parent_id.value) ||
                objects.at(id).parent_id != mapped.at(base->parent_id.value)))
            return fail("An inherited node has an unrecorded hierarchy change");
    }

    // Evaluate the entire pre-merge subtree before moving any surviving nodes.
    // Unmapped children are authored objects. Referenced nodes and authored
    // descendants retain every removed ancestor that held their placement.
    std::unordered_map<GameObjectId, bool> authored;
    const auto has_authored = [&](auto&& self, const GameObjectId& id) -> bool {
        if (const auto found = authored.find(id); found != authored.end()) return found->second;
        const auto source = old_by_object.find(id);
        bool keep = source == old_by_object.end() || refs.contains(id) ||
            (source != old_by_object.end() && (has_model_authoring(objects.at(id), *source->second) ||
                overrides.removed_mesh_renderers.contains(source->second->id.value)));
        if (!keep)
            for (const auto& child : children[id])
                if (self(self, child)) { keep = true; break; }
        authored.emplace(id, keep);
        return keep;
    };
    for (const auto& [source_id, id] : mapped) {
        if (after.contains(source_id)) continue;
        if (has_authored(has_authored, id)) {
            links.at(id).orphan = true;
            result.conflicts.push_back({root, {source_id}, "Removed source node retained with authored data or references"});
        } else {
            deleted.insert(id);
            links.erase(id);
        }
    }

    for (const auto& source : updated->nodes) {
        if (suppressed(source, after, overrides)) continue;
        if (mapped.contains(source.id.value)) {
            const auto id = mapped.at(source.id.value);
            const auto baseline = before.find(source.id.value);
            if (baseline == before.end() || links.at(id).orphan)
                return fail("New source cannot assume identity of a retained conflict");
            bool mesh_changed = false;
            if (!merge_model_node(objects.at(id), *baseline->second, source, id == root,
                overrides, mesh_changed, result.conflicts, root))
                return fail("Model Prefab component or material slot identity conflicts at " + source.id.value);
            if (mesh_changed) replaced_meshes.insert(id);
        } else {
            auto id = GameObjectId::generate();
            if (objects.contains(id)) return fail("New Model Prefab node ID collision");
            mapped.emplace(source.id.value, id);
            objects.emplace(id, SceneNode{id, {}, source.sibling_index, source.name, source.active,
                source.components, source.layer});
            if (overrides.removed_mesh_renderers.contains(source.id.value))
                std::erase_if(objects.at(id).components, [](const auto& value) {
                    return component_type(value) == ComponentType::MeshRenderer;
                });
            links.emplace(id, PrefabInstanceLink{updated->asset_uuid, source.id, root});
            order.push_back(id);
        }
    }
    for (const auto& source : updated->nodes) {
        if (suppressed(source, after, overrides)) continue;
        const auto id = mapped.at(source.id.value);
        if (id != root) {
            objects.at(id).parent_id = mapped.at(source.parent_id.value);
            objects.at(id).sibling_index = source.sibling_index;
        }
    }
    for (auto& [id, link] : links) {
        if (link.instance_root_id != root) continue;
        link.source_prefab = updated;
        link.source_generation = instance.source_generation + 1;
        link.missing_prefab = false;
    }
    ++result.instances_updated;
    return true;
}

enum class NestedSource { Ready, Missing, Invalid };

NestedSource read_nested_source(const AssetManager& assets, const PrefabData& baseline,
    PrefabData& output, std::string& error) {
    using namespace sentwin::assets;
    const auto* binding = model_prefab_binding(baseline);
    if (!binding) { error = "Invalid nested Model Prefab baseline"; return NestedSource::Invalid; }
    const auto& registry = assets.persistent_artifact_registry();
    const auto& project = assets.project_context();
    if (baseline.asset_uuid != binding->prefab) {
        const auto* asset = assets.asset_registry().find_by_uuid(baseline.asset_uuid.uuid);
        if (asset && asset->type != AssetType::Prefab) {
            error = "Nested Model Variant UUID belongs to an asset of the wrong type";
            return NestedSource::Invalid;
        }
        const auto path = model_variant_path(assets.asset_registry(), project.assets_root, baseline.asset_uuid);
        if (path.empty()) { error = "Nested Model Variant source is missing"; return NestedSource::Missing; }
        ModelPrefabVariant variant;
        if (!PrefabAssetSerializer::load_variant(path, variant, &error) ||
            variant.asset != baseline.asset_uuid || variant.base != binding->prefab) {
            if (error.empty()) error = "Nested Model Variant identity or base changed";
            return NestedSource::Invalid;
        }
        return resolve_model_prefab_variant(variant, registry, project.artifact_root(), output, &error)
            ? NestedSource::Ready : NestedSource::Missing;
    }
    const auto* row = registry.find_model_prefab(binding->prefab.uuid);
    if (!row) {
        if (assets.asset_registry().find_by_uuid(binding->prefab.uuid)) {
            error = "Nested generated Model Prefab UUID belongs to a Project asset";
            return NestedSource::Invalid;
        }
        error = "Nested generated Model Prefab source is missing";
        return NestedSource::Missing;
    }
    if (row->uuid != binding->model.uuid) {
        error = "Nested generated Model Prefab has a mismatched container";
        return NestedSource::Invalid;
    }
    ModelContainerIndex index;
    const auto* root = node(baseline, baseline.root_node_id.value);
    return root && registry.read_model_prefab(binding->prefab.uuid, project.artifact_root(), index, &error) &&
        prepare_model_prefab_template(index, row->model_generation, root->name, output, &error)
        ? NestedSource::Ready : NestedSource::Missing;
}
} // namespace

bool PrefabInstanceSyncService::prepare_nested_placement(GameObjectSubtreeSnapshot& snapshot,
    const AssetManager& assets, std::string& error) {
    auto& all_links = snapshot.generated_prefab_links;
    const auto visit = [&](auto&& self, GameObjectSubtreeNodeSnapshot& root) -> bool {
        const auto occurrence = all_links.find(root.id);
        if (occurrence == all_links.end() || !occurrence->second.outer_instance_root_id.valid()) {
            for (auto& child : root.children) if (!self(self, child)) return false;
            return true;
        }
        const auto original = occurrence->second;
        auto next = std::make_shared<PrefabData>();
        const auto resolved = read_nested_source(assets, *original.source_prefab, *next, error);
        if (resolved == NestedSource::Invalid) return false;
        const auto mark_missing = [&] {
            for (auto& [id, link] : all_links)
                if (link.instance_root_id == root.id) link.missing_prefab = true;
        };
        if (resolved == NestedSource::Missing) { mark_missing(); return true; }
        std::string before, after;
        if (!PrefabAssetSerializer::serialize_to_utf8(*original.source_prefab, before, &error) ||
            !PrefabAssetSerializer::serialize_to_utf8(*next, after, &error)) return false;
        if (before == after) return true;

        SceneNodes objects;
        Children children;
        PrefabInstanceLinks links;
        std::set<GameObjectId> refs, replaced, deleted;
        std::vector<GameObjectId> order;
        const auto flatten = [&](auto&& flatten, const GameObjectSubtreeNodeSnapshot& object, std::size_t index) -> void {
            auto& row = objects.emplace(object.id, SceneNode{object.id, object.parent_id, index, object.name,
                object.active, object.components, object.layer}).first->second;
            order.push_back(object.id);
            children[object.parent_id].push_back(object.id);
            collect_model_merge_references(row, refs);
            if (const auto found = all_links.find(object.id); found != all_links.end())
                links.emplace(object.id, found->second);
            for (std::size_t i = 0; i < object.children.size(); ++i) flatten(flatten, object.children[i], i);
        };
        flatten(flatten, root, 0);
        PrefabSyncResult result;
        if (!merge_model_tree(root.id, original, next, objects, children, order, links, refs, replaced, deleted, result, error)) {
            mark_missing();
            return true;
        }
        children.clear();
        for (const auto& id : order)
            if (!deleted.contains(id)) children[objects.at(id).parent_id].push_back(id);
        const auto build = [&](auto&& build, const GameObjectId& id) -> GameObjectSubtreeNodeSnapshot {
            const auto& row = objects.at(id);
            GameObjectSubtreeNodeSnapshot object;
            object.id = id; object.parent_id = row.parent_id; object.name = row.name;
            object.active = row.active; object.components = row.components; object.layer = row.layer;
            auto& ids = children[id];
            const auto inherited = [&](const GameObjectId& child) {
                const auto found = links.find(child);
                return found != links.end() && !found->second.orphan;
            };
            std::ranges::stable_sort(ids, [&](const auto& a, const auto& b) {
                if (inherited(a) != inherited(b)) return inherited(a);
                return objects.at(a).sibling_index < objects.at(b).sibling_index;
            });
            // Recursion may grow the hash table.
            const auto child_ids = ids;
            for (const auto& child : child_ids) object.children.push_back(build(build, child));
            return object;
        };
        const auto root_id = root.id;
        root = build(build, root_id);
        std::erase_if(all_links, [&](const auto& item) { return item.second.instance_root_id == root_id; });
        all_links.merge(links);
        return true;
    };
    return visit(visit, snapshot.root);
}

bool PrefabInstanceSyncService::nested_placement_sources_current(const GameObjectSubtreeSnapshot& snapshot,
    const AssetManager& assets, std::string& error) {
    for (const auto& [id, link] : snapshot.generated_prefab_links) {
        if (!link.outer_instance_root_id.valid()) continue;
        PrefabData current;
        const auto resolved = read_nested_source(assets, *link.source_prefab, current, error);
        if (resolved == NestedSource::Invalid) return false;
        if (link.missing_prefab) continue;
        std::string before, after;
        if (resolved != NestedSource::Ready ||
            !PrefabAssetSerializer::serialize_to_utf8(*link.source_prefab, before, &error) ||
            !PrefabAssetSerializer::serialize_to_utf8(current, after, &error) || before != after) {
            if (error.empty()) error = "Nested Prefab source changed since placement was prepared";
            return false;
        }
    }
    return true;
}

PrefabSyncResult PrefabInstanceSyncService::prepare_generated_models(Scene& scene, PreparedModelPrefabSync& output) {
    output = {};
    if (scene.runtime_updates_enabled() || scene.play_session_generation() || scene.project_context_.runtime_read_only ||
        scene.asset_manager().project_context().runtime_read_only)
        return {PrefabSyncStatus::AsyncResultExpired};
    PreparedModelPrefabSync plan;
    auto& assets = scene.asset_manager();
    plan.scene_ = &scene;
    plan.project_ = assets.project_context().project_uuid;
    plan.scene_identity_ = scene.runtime_scene_uuid();
    plan.extraction_scope_ = scene.runtime_scene_scope();
    plan.lifetime_ = scene.lifetime_generation();
    plan.content_ = scene.content_generation();
    plan.registry_ = assets.artifact_registry_generation();
    plan.runtime_epoch_ = scene.runtime_epoch();
    const auto fail = [](const GameObjectId& root, std::string reason) -> PrefabSyncResult {
        return {PrefabSyncStatus::InvalidData, 0, 0, {{root, {}, std::move(reason)}}};
    };
    try {
        std::map<GameObjectId, std::shared_ptr<const PrefabData>> updates;
        std::set<GameObjectId> missing_nested;
        const auto& registry = assets.persistent_artifact_registry();
        for (const auto& [id, link] : scene.prefab_instance_links_) {
            if (id != link.instance_root_id) continue;
            const auto* binding = link.source_prefab ? model_prefab_binding(*link.source_prefab) : nullptr;
            if (link.outer_instance_root_id.valid()) {
                auto next = std::make_shared<PrefabData>();
                std::string error, before, after;
                if (!binding || read_nested_source(assets, *link.source_prefab, *next, error) != NestedSource::Ready) {
                    plan.result_.conflicts.push_back({id, link.prefab_node_id, "Nested Model Prefab unavailable: " + error});
                    if (!link.missing_prefab) missing_nested.insert(id);
                    continue;
                }
                if (!PrefabAssetSerializer::serialize_to_utf8(*link.source_prefab, before, &error) ||
                    !PrefabAssetSerializer::serialize_to_utf8(*next, after, &error)) return fail(id, error);
                if (before != after || link.missing_prefab) {
                    for (const auto& node : next->nodes)
                        for (const auto& component : node.components)
                            if (const auto* mesh = std::get_if<MeshRendererSnapshot>(&component); mesh && mesh->embedded_model)
                                for (const auto& slot : mesh->embedded_model->slots)
                                    if (const auto* material = assets.asset_registry().find_by_uuid(slot.material.uuid);
                                        material && material->type == sentwin::assets::AssetType::Material)
                                        (void)assets.material_asset(slot.material.uuid);
                    updates.emplace(id, std::move(next));
                }
                continue;
            }
            if (binding && binding->prefab != link.prefab_asset_uuid) {
                using namespace sentwin::assets;
                ModelPrefabVariant variant;
                auto next = std::make_shared<PrefabData>();
                const auto path = model_variant_path(assets.asset_registry(), assets.project_context().assets_root,
                    link.prefab_asset_uuid);
                std::string error, before, after;
                if (path.empty()) return fail(id, "The registered Model Prefab Variant file is missing.");
                if (!PrefabAssetSerializer::load_variant(path, variant, &error))
                    return fail(id, "Cannot read Model Prefab Variant: " + error);
                if (variant.asset != link.prefab_asset_uuid || variant.base != binding->prefab)
                    return fail(id, "Model Prefab Variant identity or base changed outside the Scene.");
                if (
                    !resolve_model_prefab_variant(variant, registry, assets.project_context().artifact_root(), *next, &error) ||
                    !PrefabAssetSerializer::serialize_to_utf8(*link.source_prefab, before, &error) ||
                    !PrefabAssetSerializer::serialize_to_utf8(*next, after, &error))
                    return fail(id, "Cannot synchronize Model Prefab Variant: " + error);
                if (before != after || link.missing_prefab) {
                    for (const auto& patch : variant.materials) (void)assets.material_asset(patch.material.uuid);
                    updates.emplace(id, std::move(next));
                }
                continue;
            }
            const auto* published = registry.find_model_prefab(link.prefab_asset_uuid.uuid);
            if (!published) continue;
            if (!binding || binding->model.uuid != published->uuid)
                return fail(id, "Missing or mismatched Model Prefab merge baseline");
            if (binding->generation == published->model_generation) continue;
            auto next = std::make_shared<PrefabData>();
            assets::ModelContainerIndex index;
            std::string error;
            const auto* base_root = node(*link.source_prefab, link.source_prefab->root_node_id.value);
            if (!base_root || !registry.read_model_prefab(published->model_prefab.uuid,
                    assets.project_context().artifact_root(), index, &error) ||
                !assets::prepare_model_prefab_template(index, published->model_generation,
                    base_root->name, *next, &error))
                return fail(id, "Published Model Prefab could not be prepared: " + error);
            updates.emplace(id, std::move(next));
        }
        if (updates.empty() && missing_nested.empty()) {
            if (!plan.result_.conflicts.empty()) plan.result_.status = PrefabSyncStatus::StructuralConflict;
            return plan.result_;
        }
        SceneAuthoringSnapshot snapshot;
        const auto captured = capture_authoring_snapshot(scene, snapshot);
        if (!captured.success()) return fail({}, captured.diagnostic);

        SceneNodes objects;
        Children children;
        std::vector<GameObjectId> order;
        std::set<GameObjectId> refs;
        for (auto& object : snapshot.game_objects) {
            collect_model_merge_references(object, refs);
            order.push_back(object.id);
            children[object.parent_id].push_back(object.id);
            objects.emplace(object.id, std::move(object));
        }
        for (const auto& parent : scene.pending_parent_bindings_) {
            refs.insert(parent.parent_id);
            refs.insert(parent.child_id);
        }
        plan.links_ = scene.prefab_instance_links_;
        for (auto& [id, link] : plan.links_)
            if (missing_nested.contains(link.instance_root_id)) link.missing_prefab = true;
        for (const auto& [root, updated] : updates) {
            std::string error;
            if (!merge_model_tree(root, scene.prefab_instance_links_.at(root), updated, objects, children,
                    order, plan.links_, refs, plan.replaced_meshes_, plan.deleted_, plan.result_, error))
                return fail(root, std::move(error));
        }
        children.clear();
        for (const auto& id : order)
            if (!plan.deleted_.contains(id)) children[objects.at(id).parent_id].push_back(id);
        for (auto& [parent, ids] : children) {
            const auto inherited = [&](const GameObjectId& id) {
                const auto found = plan.links_.find(id);
                return found != plan.links_.end() && !found->second.orphan &&
                    id != found->second.instance_root_id && updates.contains(found->second.instance_root_id);
            };
            std::ranges::stable_sort(ids, [&](const auto& a, const auto& b) {
                if (inherited(a) != inherited(b)) return inherited(a);
                return objects.at(a).sibling_index < objects.at(b).sibling_index;
            });
            for (std::size_t i = 0; i < ids.size(); ++i) objects.at(ids[i]).sibling_index = i;
        }
        snapshot.game_objects.clear();
        snapshot.prefab_links = plan.links_;
        for (const auto& id : order)
            if (!plan.deleted_.contains(id)) snapshot.game_objects.push_back(std::move(objects.at(id)));
        const auto built = build_candidate_scene_state(snapshot, plan.candidate_);
        if (!built.success()) return fail({}, "Model Prefab candidate rejected: " + built.diagnostic);
        plan.result_.status = plan.result_.conflicts.empty() ? PrefabSyncStatus::Success : PrefabSyncStatus::StructuralConflict;
        output = std::move(plan);
        return output.result_;
    } catch (const std::exception& error) {
        return fail({}, error.what());
    }
}

PrefabSyncResult PreparedModelPrefabSync::commit(Scene& scene) {
    if (!scene_) return {};
    const auto& assets = scene.asset_manager();
    if (scene_ != &scene || assets.project_context().project_uuid != project_ ||
        scene.project_context_.project_uuid != project_ || scene.project_context_.runtime_read_only ||
        scene.runtime_scene_uuid() != scene_identity_ || scene.runtime_scene_scope() != extraction_scope_ ||
        assets.project_context().runtime_read_only || assets.artifact_registry_generation() != registry_ ||
        scene.content_generation() != content_ || scene.lifetime_generation() != lifetime_ ||
        scene.runtime_epoch() != runtime_epoch_ || scene.play_session_generation() ||
        scene.runtime_updates_enabled()) return {PrefabSyncStatus::AsyncResultExpired};

    // Prepare the legacy camera/light mirrors before the ownership swap. These
    // may belong to authored descendants and can inherit a new world matrix.
    auto camera = scene.game_camera_;
    auto light = scene.directional_light_;
    const auto update = [&](auto& value) {
        if (const auto* object = candidate_.game_objects.find(value.game_object_id)) {
            value.name = object->name();
            value.active = object->active();
            if (const auto* tf = object->template component<TransformComponent>()) {
                auto world = value.transform;
                if (world.set_from_matrix(tf->world_transform())) value.transform = world;
            }
        }
    };
    update(camera);
    update(light);
    std::vector<std::pair<ModelInstance*, std::unique_ptr<ModelInstance>>> model_poses;
    for (const auto& next : candidate_.game_objects.objects()) {
        auto* old = scene.game_object(next->id());
        auto* model = old ? old->component<ModelComponent>() : nullptr;
        if (!model || !model->runtime_instance()) continue;
        const auto* before = old->component<TransformComponent>();
        const auto* after = next->component<TransformComponent>();
        if (before->world_transform() == after->world_transform()) continue;
        auto* instance = model->runtime_instance();
        auto candidate = std::make_unique<ModelInstance>(*instance);
        if (!candidate->transform().set_from_matrix(after->world_transform()))
            return {PrefabSyncStatus::InvalidData, 0, 0, {{{}, {},
                "Reimport would give an authored model child an unrepresentable world Transform"}}};
        candidate->update_world_transforms();
        model_poses.emplace_back(instance, std::move(candidate));
    }
    for (const auto& next : candidate_.game_objects.objects())
        if (auto* old = scene.game_object(next->id()))
            next->take_unchanged_components(*old, replaced_meshes_.contains(next->id()));
    using std::swap;
    for (const auto& [live, pose] : model_poses) live->adopt_prepared_pose(*pose);
    scene.game_objects_.swap(candidate_.game_objects);
    scene.prefab_instance_links_.swap(links_);
    swap(scene.game_camera_, camera);
    swap(scene.directional_light_, light);
    for (const auto& id : deleted_) {
        scene.detach_mesh_renderer_runtime_references(id);
        scene.mesh_reference_generations_.erase(id);
        scene.material_reference_generations_.erase(id);
    }
    ++scene.content_generation_;
    ++scene.camera_generation_;
    ++scene.lighting_generation_;
    ++scene.local_lighting_generation_;
    ++scene.mesh_renderer_generation_;
    ++scene.material_binding_generation_;
    scene.render_data_cache_dirty_ = true;
    scene_ = nullptr;
    return std::move(result_);
}

PrefabSyncResult PrefabInstanceSyncService::synchronize_generated_models(Scene& scene) {
    PreparedModelPrefabSync plan;
    auto result = prepare_generated_models(scene, plan);
    try {
        if (result.instances_updated) result = plan.commit(scene);
    } catch (const std::exception& error) {
        result = {PrefabSyncStatus::InvalidData, 0, 0, {{{}, {}, error.what()}}};
    }
    if (result.status == PrefabSyncStatus::InvalidData && !result.conflicts.empty())
        scene.generated_prefab_sync_error_ = result.conflicts.front().diagnostic;
    else if (result.instances_updated || result.status == PrefabSyncStatus::NoChange)
        scene.generated_prefab_sync_error_.clear();
    return result;
}

PrefabSyncResult PrefabInstanceSyncService::synchronize(
    Scene& scene, const PrefabData& updated, std::uint64_t generation) {
    if (model_prefab_binding(updated)) return synchronize_generated_models(scene);
    PrefabSyncResult result;
    const auto valid = validate_prefab_data(updated);
    if (!valid.success()) { result.status = PrefabSyncStatus::InvalidData; return result; }
    const auto roots = scene.prefab_instance_roots(updated.asset_uuid.uuid);
    if (roots.empty()) { result.status = PrefabSyncStatus::NoChange; return result; }
    std::string updated_bytes;
    const bool has_updated_bytes = PrefabAssetSerializer::serialize_to_utf8(updated, updated_bytes);
    for (const auto& root : roots) {
        const auto* root_link = scene.prefab_instance_link(root);
        if (!root_link || !root_link->source_prefab) {
            result.conflicts.push_back({root, {}, "Instance has no Prefab source baseline"}); continue;
        }
        if (generation <= root_link->source_generation) {
            result.status = PrefabSyncStatus::AsyncResultExpired; return result;
        }
        const PrefabData& baseline = *root_link->source_prefab;
        if (model_prefab_binding(baseline)) {
            result.conflicts.push_back({root, {}, "A generated Model Prefab or Variant cannot change to an ordinary Prefab"});
            continue;
        }
        // The watcher can observe a source write already committed together
        // with the live instances. Do not re-merge unrelated overrides.
        if (has_updated_bytes && baseline_matches(baseline, updated_bytes)) continue;
        if (!baseline.nested_models.empty() || !updated.nested_models.empty()) {
            result.conflicts.push_back({root, {}, "External outer Prefab edits cannot replace nested occurrence data"});
            continue;
        }
        std::unordered_map<std::string, GameObjectId> mapping;
        for (const auto& object : scene.game_objects()) {
            if (!object) continue;
            const auto* link = scene.prefab_instance_link(object->id());
            if (link && link->instance_root_id == root) mapping[link->prefab_node_id.value] = object->id();
        }
        bool structural = baseline.nodes.size() != updated.nodes.size() || mapping.size() != updated.nodes.size();
        for (const auto& next : updated.nodes) {
            const auto* old = node(baseline, next.id.value);
            if (!old || !mapping.contains(next.id.value) || old->parent_id != next.parent_id ||
                old->components.size() != next.components.size()) structural = true;
            if (old) for (const auto& c : next.components)
                if (!component(*old, component_type(c))) structural = true;
        }
        if (structural) {
            result.conflicts.push_back({root, {},
                "Prefab node/component structure changed; instance was preserved"});
            continue;
        }
        PrefabInstanceIdentity identity{updated.asset_uuid, root, {}};
        for (const auto& next : updated.nodes) {
            const auto* old = node(baseline, next.id.value);
            GameObject* object = scene.game_object(mapping.at(next.id.value));
            identity.nodes.push_back({next.id, object->id()});
            if (object->name() == old->name && object->name() != next.name) {
                object->set_name(next.name); ++result.fields_updated;
            }
            if (object->active() == old->active && object->active() != next.active) {
                object->set_active(next.active); ++result.fields_updated;
            }
            if (object->layer() == old->layer && object->layer() != next.layer) {
                object->set_layer(next.layer); ++result.fields_updated;
            }
            for (const auto& next_component : next.components) {
                const auto type = component_type(next_component);
                const auto* old_component = component(*old, type);
                Component* live = object->component(type);
                std::string capture_error;
                auto current = live ? capture_component_snapshot(*live, &capture_error) : std::nullopt;
                if (current) {
                    const auto merged = merge_component_properties(*current, *old_component,
                        next_component, type == ComponentType::Transform && object->id() == root);
                    if (same_component(*current, merged)) continue;
                    const auto restored = restore_component_snapshot(*live, merged);
                    if (restored.success) {
                        scene.notify_component_changed(object->id(), type,
                            type == ComponentType::PointLight || type == ComponentType::SpotLight ?
                            (ComponentPropertyChangeImpact::SceneOnly | ComponentPropertyChangeImpact::LocalLighting) :
                            (ComponentPropertyChangeImpact::SceneOnly |
                            ComponentPropertyChangeImpact::RenderData |
                            ComponentPropertyChangeImpact::RenderProxy |
                            ComponentPropertyChangeImpact::Bounds |
                            ComponentPropertyChangeImpact::Picking |
                            ComponentPropertyChangeImpact::Visibility));
                        ++result.fields_updated;
                    }
                }
            }
        }
        scene.notify_game_object_changed(root);
        scene.attach_prefab_instance(identity, false,
            std::make_shared<PrefabData>(updated), generation);
        ++result.instances_updated;
    }
    if (!result.conflicts.empty()) result.status = PrefabSyncStatus::StructuralConflict;
    else result.status = result.instances_updated ? PrefabSyncStatus::Success : PrefabSyncStatus::NoChange;
    return result;
}

std::uint64_t PrefabInstanceSyncService::next_source_generation(const Scene& scene, const AssetHandle& asset) {
    std::uint64_t latest = 0;
    for (const auto& [id, link] : scene.prefab_instance_links_)
        if (link.prefab_asset_uuid == asset) latest = std::max(latest, link.source_generation);
    return latest == std::numeric_limits<std::uint64_t>::max() ? 0 : latest + 1;
}

bool PrefabInstanceSyncService::prepare_camera_sync(Scene& scene, std::string_view expected_baseline,
    std::shared_ptr<const PrefabData> next, std::span<const PrefabCameraChange> changes,
    PreparedPrefabCameraSync& prepared, std::string& error) {
    const auto fail = [&](std::string why) { error = std::move(why); return false; };
    if (!next || changes.empty())
        return fail("Missing Prefab Camera sync target");
    PreparedPrefabCameraSync pending;
    pending.scene_ = &scene;
    pending.next_ = std::move(next);
    pending.generation_ = next_source_generation(scene, pending.next_->asset_uuid);
    if (!pending.generation_) return fail("Prefab source generation is exhausted");

    std::unordered_map<GameObjectId, const PrefabInstanceLink*> roots;
    std::unordered_set<const PrefabData*> verified;
    std::unordered_set<GameObjectId> camera_objects;
    for (const auto& change : changes) {
        auto* object = scene.game_object(change.object_id);
        const auto* root = scene.prefab_instance_link(change.instance_root_id);
        const auto* member = scene.prefab_instance_link(change.object_id);
        auto* camera = object ? object->component<CameraComponent>() : nullptr;
        if (!root || root->instance_root_id != change.instance_root_id ||
            root->prefab_asset_uuid != pending.next_->asset_uuid || !root->source_prefab ||
            root->missing_prefab || !member || member->instance_root_id != change.instance_root_id ||
            member->prefab_node_id != change.node_id || !camera ||
            !camera_objects.insert(change.object_id).second)
            return fail("Prefab Camera sync target changed: " + change.object_id.value());
        if (verified.insert(root->source_prefab.get()).second &&
            !baseline_matches(*root->source_prefab, expected_baseline))
            return fail("Prefab instance baseline changed: " + change.instance_root_id.value());
        if (camera->field_of_view_degrees() != change.expected_fov || !std::isfinite(change.next_fov) ||
            change.next_fov < 1.0f || change.next_fov > 179.0f)
            return fail("Camera value changed or is invalid: " + change.object_id.value());
        roots.emplace(change.instance_root_id, root);
        if (change.expected_fov != change.next_fov)
            pending.writes_.push_back({camera, change.next_fov, scene.game_camera_.game_object_id == change.object_id});
    }
    std::unordered_map<GameObjectId, PrefabInstanceIdentity> identities;
    for (auto& [object_id, link] : scene.prefab_instance_links_) {
        const auto root = roots.find(link.instance_root_id);
        if (root == roots.end()) continue;
        const auto& expected = *root->second;
        if (link.prefab_asset_uuid != expected.prefab_asset_uuid || link.source_prefab != expected.source_prefab ||
            link.source_generation != expected.source_generation || link.missing_prefab || !scene.game_object(object_id))
            return fail("Prefab instance member baseline changed: " + object_id.value());
        auto& identity = identities[link.instance_root_id];
        identity.prefab_asset_uuid = link.prefab_asset_uuid;
        identity.instance_root_id = link.instance_root_id;
        identity.nodes.push_back({link.prefab_node_id, object_id});
        pending.links_.push_back(&link);
    }
    for (const auto& [root, identity] : identities) {
        const auto valid = validate_prefab_instance_identity(*pending.next_, identity);
        if (!valid.success()) return fail(valid.diagnostic + ": " + root.value());
    }
    prepared = std::move(pending);
    return true;
}

void PreparedPrefabCameraSync::commit() noexcept {
    if (!scene_) return;
    for (const auto& write : writes_) {
        write.camera->set_field_of_view_degrees(write.fov);
        if (write.active) scene_->game_camera_.field_of_view_degrees = write.fov;
    }
    for (auto* link : links_) {
        link->source_prefab = next_;
        link->source_generation = generation_;
    }
    if (!writes_.empty()) {
        ++scene_->camera_generation_;
        scene_->render_data_cache_dirty_ = true;
    }
    ++scene_->content_generation_;
    scene_ = nullptr;
}

bool PrefabInstanceSyncService::prepare_variant_material_sync(Scene& scene, const PrefabData& before,
    std::shared_ptr<const PrefabData> next, const PrefabNodeId& node_id, const std::string& slot_id,
    std::span<const PrefabMaterialChange> changes, PreparedPrefabMaterialSync& prepared, std::string& error) {
    const auto fail = [&](std::string why) { error = std::move(why); return false; };
    const auto* old_mesh = assets::prefab_node_mesh(before, node_id);
    const auto* new_mesh = next ? assets::prefab_node_mesh(*next, node_id) : nullptr;
    const auto* old_slot = old_mesh ? old_mesh->find_slot(slot_id) : nullptr;
    const auto* new_slot = new_mesh ? new_mesh->find_slot(slot_id) : nullptr;
    if (!old_slot || !new_slot || old_slot->mesh != new_slot->mesh ||
        before.asset_uuid != next->asset_uuid || old_mesh->prefab == before.asset_uuid ||
        changes.empty())
        return fail("The Variant material slot has expired");

    PreparedPrefabMaterialSync pending;
    pending.scene_ = &scene;
    pending.next_ = std::move(next);
    pending.generation_ = next_source_generation(scene, before.asset_uuid);
    if (!pending.generation_) return fail("Prefab source generation is exhausted");
    auto roots = scene.prefab_instance_roots(before.asset_uuid.uuid);
    std::ranges::sort(roots, {}, &GameObjectId::value);
    if (!std::ranges::equal(roots, changes, {}, std::identity{}, &PrefabMaterialChange::instance_root_id))
        return fail("The Variant instances in the open Scene have changed");
    std::string baseline;
    if (!PrefabAssetSerializer::serialize_to_utf8(before, baseline, &error)) return false;
    std::unordered_set<const PrefabData*> baselines;
    for (const auto& change : changes) {
        const auto* root = scene.prefab_instance_link(change.instance_root_id);
        const auto* member = scene.prefab_instance_link(change.object_id);
        auto* object = scene.game_object(change.object_id);
        auto* renderer = object ? object->component<MeshRendererComponent>() : nullptr;
        if (!root || !root->source_prefab || root->missing_prefab || !member || member->orphan ||
            member->instance_root_id != change.instance_root_id || member->prefab_node_id != node_id ||
            !renderer || !renderer->embedded_model())
            return fail("Variant material target changed: " + change.object_id.value());
        if (baselines.insert(root->source_prefab.get()).second && !baseline_matches(*root->source_prefab, baseline))
            return fail("Variant instance baseline changed: " + change.instance_root_id.value());
        auto binding = *renderer->embedded_model();
        const auto slot = std::ranges::find(binding.slots, slot_id, &EmbeddedModelSlot::slot_id);
        const auto override = binding.material_overrides.find(slot_id);
        if (slot == binding.slots.end() || *slot != *old_slot || binding.model != old_mesh->model ||
            binding.prefab != old_mesh->prefab || binding.generation != old_mesh->generation ||
            (override == binding.material_overrides.end() ? std::string{} : override->second) != change.expected_override)
            return fail("Variant material value has changed: " + change.object_id.value());
        slot->material = new_slot->material;
        if (change.next_override.empty()) binding.material_overrides.erase(slot_id);
        else binding.material_overrides.insert_or_assign(slot_id, change.next_override);
        pending.writes_.emplace_back(renderer, std::move(binding));
    }
    for (auto& [id, member] : scene.prefab_instance_links_) {
        if (!std::ranges::binary_search(roots, member.instance_root_id.value(), {}, &GameObjectId::value)) continue;
        const auto* root = scene.prefab_instance_link(member.instance_root_id);
        if (!scene.game_object(id) || member.missing_prefab ||
            member.prefab_asset_uuid != before.asset_uuid || member.source_prefab != root->source_prefab ||
            member.source_generation != root->source_generation)
            return fail("Variant instance member has changed: " + id.value());
        pending.links_.push_back(&member);
    }
    if (new_slot->material.valid()) {
        const auto* row = scene.asset_manager_.asset_registry().find_by_uuid(new_slot->material.uuid);
        if (row && row->type == assets::AssetType::Material)
            (void)scene.asset_manager_.material_asset(new_slot->material.uuid);
    }
    prepared = std::move(pending);
    return true;
}

void PreparedPrefabMaterialSync::commit() noexcept {
    if (!scene_) return;
    for (auto& [renderer, binding] : writes_) renderer->set_embedded_model(std::move(binding));
    for (auto* link : links_) {
        link->source_prefab = next_;
        link->source_generation = generation_;
    }
    ++scene_->material_binding_generation_;
    ++scene_->content_generation_;
    scene_->render_data_cache_dirty_ = true;
    scene_ = nullptr;
}

void PrefabInstanceSyncService::refresh_saved_camera_baselines(Scene& scene) {
    std::unordered_map<std::string, std::shared_ptr<const PrefabData>> sources;
    const auto& assets = scene.asset_manager();
    for (auto& [id, link] : scene.prefab_instance_links_) {
        if (id != link.instance_root_id || !link.source_prefab || link.missing_prefab) continue;
        auto [source, first] = sources.try_emplace(link.prefab_asset_uuid.uuid);
        if (first) {
            const auto* asset = assets.asset_registry().find_by_uuid(link.prefab_asset_uuid.uuid);
            if (asset && !asset->missing && asset->type == sentwin::assets::AssetType::Prefab && asset->validate()) {
                auto data = std::make_shared<PrefabData>();
                if (PrefabAssetSerializer::load_for_apply_plan(assets.project_context().assets_root / asset->relative_path,
                        *data) && data->asset_uuid == link.prefab_asset_uuid)
                    source->second = std::move(data);
            }
        }
        if (!source->second) continue;
        auto patched = *link.source_prefab;
        std::vector<PrefabCameraChange> changes;
        for (auto& old_node : patched.nodes) {
            const auto* next_node = node(*source->second, old_node.id.value);
            const auto* next_camera = next_node ? camera_snapshot(*next_node) : nullptr;
            if (!next_camera) continue;
            for (auto& snapshot : old_node.components) {
                auto* old_camera = std::get_if<CameraSnapshot>(&snapshot);
                if (!old_camera || old_camera->field_of_view_degrees == next_camera->field_of_view_degrees) continue;
                const auto member = std::ranges::find_if(scene.prefab_instance_links_, [&](const auto& entry) {
                    return entry.second.instance_root_id == id && entry.second.prefab_node_id == old_node.id;
                });
                auto* object = member == scene.prefab_instance_links_.end() ? nullptr : scene.game_object(member->first);
                auto* camera = object ? object->component<CameraComponent>() : nullptr;
                if (!camera) continue;
                const float current = camera->field_of_view_degrees();
                const float next_value = current == old_camera->field_of_view_degrees
                    ? next_camera->field_of_view_degrees : current;
                changes.push_back({id, member->first, old_node.id, current, next_value});
                old_camera->field_of_view_degrees = next_camera->field_of_view_degrees;
            }
        }
        // An older Scene can refresh these fields without replaying a general
        // full-Prefab merge over saved instance overrides.
        std::string next_bytes, old_bytes, error;
        if (changes.empty() || !PrefabAssetSerializer::serialize_to_utf8(*source->second, next_bytes) ||
            !baseline_matches(patched, next_bytes) ||
            !PrefabAssetSerializer::serialize_to_utf8(*link.source_prefab, old_bytes)) continue;
        PreparedPrefabCameraSync prepared;
        if (prepare_camera_sync(scene, old_bytes, source->second, changes, prepared, error))
            prepared.commit();
    }
}
} // namespace sentwin::scene

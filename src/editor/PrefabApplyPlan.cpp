#include "PrefabApplyPlan.h"

#include "../assets/AssetManager.h"
#include "../assets/MaterialAssetSerializer.h"
#include "../assets/prefab/PrefabAssetSerializer.h"
#include "../assets/prefab/ModelPrefabVariant.h"
#include "../scene/MeshRendererComponent.h"
#include "../scene/ComponentPropertyRegistry.h"
#include "../scene/Scene.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <unordered_map>
#include <unordered_set>

namespace sentwin::editor {
namespace {
namespace fs = std::filesystem;
using namespace sentwin::scene;
using sentwin::assets::AssetType;
using sentwin::assets::PrefabAssetSerializer;
using Status = PrefabApplyStatus;
constexpr auto fov = ComponentPropertyId::CameraFieldOfViewDegrees;

PrefabApplyPlanResult reject(Status status, std::string diagnostic) {
    return {status, std::move(diagnostic), std::nullopt};
}

bool reference_override(const std::string& id) {
    for (auto reference : {ComponentPropertyId::ModelReference, ComponentPropertyId::ModelMaterialReference,
            ComponentPropertyId::MeshRendererMeshReference, ComponentPropertyId::MeshRendererMaterialReference})
        if (id == prefab_component_override_id(reference)) return true;
    return false;
}

bool has_write_permission(fs::file_status status) {
    constexpr auto write_bits = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
    return status.permissions() != fs::perms::unknown && (status.permissions() & write_bits) != fs::perms::none;
}

using InstanceNodes = std::unordered_map<std::string_view, const GameObject*>;

bool matches_structure(const Scene& scene, const PrefabData& source,
    const GameObjectId& root, const InstanceNodes& mapping) {
    const auto root_node = mapping.find(source.root_node_id.value);
    const auto nested = prefab_nested_owners(source);
    if (mapping.size() != source.nodes.size() - nested.size() || root_node == mapping.end() || root_node->second->id() != root)
        return false;
    // Scene placement outside another Prefab is allowed. A linked ancestor
    // would make this a nested instance.
    for (const auto* parent = scene.game_object(root_node->second->parent_id()); parent;
            parent = scene.game_object(parent->parent_id()))
        if (scene.prefab_instance_link(parent->id())) return false;

    std::size_t child_count = 0;
    for (const auto& node : source.nodes) {
        if (nested.contains(node.id.value)) continue;
        const auto member = mapping.find(node.id.value);
        if (member == mapping.end()) return false;
        const auto& object = *member->second;
        if (object.component_count() != node.components.size() ||
            std::ranges::any_of(node.components, [&](const auto& snapshot) {
                return !object.has_component(component_type(snapshot));
            })) return false;
        if (node.parent_id.valid()) {
            const auto parent = mapping.find(node.parent_id.value);
            if (parent == mapping.end() || object.parent_id() != parent->second->id()) return false;
            const auto& siblings = parent->second->children();
            if (node.sibling_index >= siblings.size() || siblings[node.sibling_index] != object.id()) return false;
        }
        child_count += std::ranges::count_if(object.children(), [&](const auto& child) {
            const auto* link = scene.prefab_instance_link(child);
            return !link || link->outer_instance_root_id != root;
        });
    }
    return child_count == mapping.size() - 1;
}

std::optional<float> read_fov(const Scene& scene, const GameObjectId& id) {
    const auto read = read_property(scene, id, ComponentType::Camera, fov);
    if (!read.success || !read.value) return std::nullopt;
    if (const auto* value = std::get_if<float>(&*read.value); value && std::isfinite(*value)) return *value;
    return std::nullopt;
}

PrefabApplyPlanResult build_variant_plan(const Scene& scene, const EditorCommandScope& scope,
    const PrefabOverrideState& inspection, const PrefabApplyTarget& target) {
    constexpr auto property = ComponentPropertyId::MeshRendererMaterialReference;
    if (target.property_id != prefab_component_override_id(property) || target.stable_slot_id.empty())
        return reject(Status::UnsupportedProperty, "Only embedded material slot overrides support Variant Apply.");
    const auto selected = std::ranges::find_if(inspection.entries, [&](const auto& row) {
        return row.node_id == target.node_id && row.property_id == target.property_id &&
            row.stable_slot_id == target.stable_slot_id && !row.orphan;
    });
    if (selected == inspection.entries.end())
        return reject(Status::NoOverride, "Choose an available material override to apply.");

    const auto& assets = scene.asset_manager();
    const auto& identity = inspection.identity;
    const auto& asset = identity.prefab_asset_uuid;
    fs::path path;
    std::string error, bytes, baseline;
    const auto status = resolve_prefab_apply_source(scene, asset, path, error);
    if (status != Status::Ready) return reject(status, error);
    if (!PrefabAssetSerializer::supports_apply_transaction(path))
        return reject(Status::ReadOnly, "This source volume does not support guarded Prefab writes.");
    assets::ModelPrefabVariant variant;
    PrefabData effective;
    if (!PrefabAssetSerializer::load_variant(path, variant, &error, &bytes) || variant.asset != asset ||
        !resolve_model_prefab_variant(variant, assets.persistent_artifact_registry(),
            assets.project_context().artifact_root(), effective, &error) ||
        !PrefabAssetSerializer::serialize_to_utf8(effective, baseline, &error))
        return reject(Status::InvalidSource, "Invalid Variant source: " + error);
    const auto* mesh = assets::prefab_node_mesh(effective, target.node_id);
    const auto* slot = mesh ? mesh->find_slot(target.stable_slot_id) : nullptr;
    if (!slot) return reject(Status::FieldMismatch, "The Variant base material slot has changed.");

    auto roots = scene.prefab_instance_roots(asset.uuid);
    std::ranges::sort(roots, {}, &GameObjectId::value);
    PrefabVariantApply material{target.stable_slot_id, mesh->generation, slot->material};
    std::vector<PrefabApplyImpact> impact;
    for (const auto& root_id : roots) {
        const auto state = inspect_prefab_overrides(scene, root_id);
        const auto* root = scene.prefab_instance_link(root_id);
        std::string current;
        if (!state || !root || root->missing_prefab ||
            !PrefabAssetSerializer::serialize_to_utf8(*state->baseline, current) || current != baseline)
            return reject(Status::StaleBaseline, "Reload or synchronize the Variant before applying: " + root_id.value());
        const auto member = std::ranges::find(state->identity.nodes, target.node_id, &PrefabInstanceNodeLink::prefab_node_id);
        const auto* renderer = member == state->identity.nodes.end() ? nullptr :
            scene.embedded_model_renderer(member->game_object_id);
        const auto* binding = renderer ? &*renderer->embedded_model() : nullptr;
        const auto* live_slot = binding ? binding->find_slot(target.stable_slot_id) : nullptr;
        const auto* link = renderer ? scene.prefab_instance_link(member->game_object_id) : nullptr;
        if (!live_slot || *live_slot != *slot || !link || link->orphan ||
            binding->model != mesh->model || binding->prefab != mesh->prefab || binding->generation != mesh->generation)
            return reject(Status::FieldMismatch, "A Scene instance has no matching material slot: " + root_id.value());
        const auto authored = binding->material_overrides.find(target.stable_slot_id);
        const auto value = authored == binding->material_overrides.end() ? std::string{} : authored->second;
        const bool initiating = root_id == identity.instance_root_id;
        if (initiating) material.proposed_material = AssetHandle{value};
        material.changes.push_back({root_id, member->game_object_id, value, initiating ? std::string{} : value});
        impact.push_back({root_id, member->game_object_id,
            initiating || value.empty() ? PrefabApplyImpactKind::Inherits : PrefabApplyImpactKind::KeepsOverride, 0, 0});
    }
    const auto* asset_row = assets.asset_registry().find_by_uuid(material.proposed_material.uuid);
    MaterialAsset checked_material;
    if (!asset_row || asset_row->missing || asset_row->type != AssetType::Material || !asset_row->validate() ||
        asset_row->relative_path.extension() != ".mat" ||
        !MaterialAssetSerializer::load(assets.project_context().assets_root / asset_row->relative_path, checked_material) ||
        checked_material.handle != material.proposed_material)
        return reject(Status::UnsafeReference, "Choose an available Project material before applying.");
    const auto existing = std::ranges::find_if(variant.materials, [&](const auto& row) {
        return row.node == target.node_id && row.slot == target.stable_slot_id;
    });
    if (existing == variant.materials.end())
        variant.materials.push_back({target.node_id, target.stable_slot_id, slot->mesh, material.proposed_material});
    else
        existing->material = material.proposed_material;
    variant.base_generation = mesh->generation;
    material.replacement_bytes = assets::model_prefab_variant_json(variant).dump(2) + '\n';
    return {Status::Ready, {}, PrefabApplyPlan{scope, asset, target.node_id, property, identity.instance_root_id,
        inspection.generation, std::move(baseline), 0, 0, std::move(impact), std::move(bytes), std::move(material)}};
}
} // namespace

PrefabApplyStatus resolve_prefab_apply_source(const Scene& scene, const AssetHandle& uuid,
    fs::path& resolved, std::string& diagnostic) {
    const auto report = [&](Status status, std::string message) {
        diagnostic = std::move(message);
        return status;
    };
    const auto& assets = scene.asset_manager();
    const auto& project = assets.project_context();
    if (assets.persistent_artifact_registry().find_model_prefab(uuid.uuid))
        return report(Status::ReadOnly, "Generated Model Prefabs are read-only. Change import settings in Project.");
    const auto* asset = assets.asset_registry().find_by_uuid(uuid.uuid);
    if (!asset || asset->missing)
        return report(Status::SourceMissing, "The Prefab Asset UUID has no available source in the Project registry");
    if (asset->type != AssetType::Prefab || !asset->validate())
        return report(Status::InvalidSource, "The registered source is not a valid Prefab asset");
    if (asset->relative_path.extension() != PrefabAssetSerializer::kFileExtension)
        return report(Status::ReadOnly, "Apply requires a canonical .prefab source");
    const auto path = project.assets_root / asset->relative_path;
    std::error_code file_error;
    const auto file_status = fs::symlink_status(path, file_error);
    if (file_status.type() == fs::file_type::not_found || file_error == std::errc::no_such_file_or_directory)
        return report(Status::SourceMissing, "The registered .prefab file is missing");
    if (file_error || !fs::is_regular_file(file_status))
        return report(Status::InvalidSource, "The registered Prefab source is not an accessible regular file");
    const auto source_path = fs::canonical(path, file_error);
    if (file_error || !assets::variant_directory_in_assets(source_path.parent_path(), project.assets_root))
        return report(Status::InvalidSource, "The Prefab source could not be resolved inside the Project Assets directory");
    const auto directory_status = fs::status(source_path.parent_path(), file_error);
    if (file_error || !has_write_permission(file_status) || !has_write_permission(directory_status))
        return report(Status::ReadOnly, "The Prefab source file or its parent directory is read-only");

    resolved = source_path;
    return Status::Ready;
}

std::optional<PrefabApplySourceStamp> inspect_prefab_apply_source(
    const Scene& scene, const AssetHandle& asset, std::string& diagnostic) {
    PrefabApplySourceStamp source;
    if (resolve_prefab_apply_source(scene, asset, source.path, diagnostic) != Status::Ready)
        return std::nullopt;
    if (!PrefabAssetSerializer::supports_apply_transaction(source.path)) {
        diagnostic = "This source volume does not support guarded Prefab writes.";
        return std::nullopt;
    }
    std::error_code error;
    source.file_size = fs::file_size(source.path, error);
    if (!error) source.write_time = fs::last_write_time(source.path, error);
    if (error) {
        diagnostic = "The Prefab source became unavailable. Check the source file and preview again.";
        return std::nullopt;
    }
    return source;
}

PrefabApplyPlanResult build_prefab_apply_plan(const Scene& scene, const EditorCommandScope& current_scope,
    const PrefabOverrideState& inspection, const PrefabApplyTarget& target, bool editable) {
    const auto checked_scope = validate_command_scope(target.scope, current_scope);
    if (!checked_scope.success) return reject(Status::ScopeExpired, checked_scope.error);
    const auto& assets = scene.asset_manager();
    const auto& project = assets.project_context();
    if (project.project_uuid != current_scope.project_uuid)
        return reject(Status::ScopeExpired, "The open Scene no longer belongs to the inspected Project");
    if (!editable || project.runtime_read_only)
        return reject(Status::ReadOnly, "Prefab Apply requires an editable Project and Scene");

    const auto& origin = inspection.identity.instance_root_id;
    const auto& uuid = inspection.identity.prefab_asset_uuid;
    const auto* origin_link = scene.prefab_instance_link(origin);
    if (!scene.game_object(origin) || !origin_link || origin_link->instance_root_id != origin ||
        !uuid.valid() || origin_link->prefab_asset_uuid != uuid)
        return reject(Status::InstanceMissing, "The initiating Prefab instance root is no longer available");
    const auto* binding = origin_link->source_prefab ? model_prefab_binding(*origin_link->source_prefab) : nullptr;
    if (binding && binding->prefab == uuid)
        return reject(Status::ReadOnly, "Generated Model Prefabs are read-only. Change import settings in Project.");
    if (origin_link->missing_prefab)
        return reject(Status::SourceMissing, "The initiating instance's Prefab source is missing");
    if (!inspection.baseline || !origin_link->source_prefab ||
        origin_link->source_generation != inspection.generation)
        return reject(Status::StaleBaseline, "The initiating instance's Prefab baseline has changed or is unavailable");
    if (binding) return build_variant_plan(scene, current_scope, inspection, target);

    if (target.property_id != prefab_component_override_id(fov)) {
        if (target.property_id == "transform.local")
            return reject(Status::UnsupportedProperty, "Root Transform belongs to the instance's Scene placement");
        if (reference_override(target.property_id))
            return reject(Status::UnsafeReference, "Reference overrides cannot be written back by this Apply plan");
        return reject(Status::UnsupportedProperty, "Only Camera Field of View overrides can be applied");
    }
    const auto inspected_node = std::ranges::find(inspection.identity.nodes, target.node_id,
        &PrefabInstanceNodeLink::prefab_node_id);
    if (inspected_node == inspection.identity.nodes.end())
        return reject(Status::FieldMismatch, "The selected PrefabNodeId is absent from the inspected instance");
    const auto* member_link = scene.prefab_instance_link(inspected_node->game_object_id);
    if (!member_link || member_link->instance_root_id != origin ||
        member_link->prefab_asset_uuid != uuid || member_link->prefab_node_id != target.node_id)
        return reject(Status::FieldMismatch, "The inspected PrefabNodeId no longer maps to the same instance member");

    fs::path source_path;
    std::string diagnostic;
    const auto source_status = resolve_prefab_apply_source(scene, uuid, source_path, diagnostic);
    if (source_status != Status::Ready) return reject(source_status, std::move(diagnostic));

    PrefabData source;
    std::string error, source_bytes, file_bytes;
    if (!PrefabAssetSerializer::load_for_apply_plan(source_path, source, &error, &file_bytes) ||
        !PrefabAssetSerializer::serialize_to_utf8(source, source_bytes, &error))
        return reject(Status::InvalidSource, std::move(error));
    if (source.asset_uuid != uuid)
        return reject(Status::InvalidSource, "The source document's Prefab Asset UUID differs from the registry identity");
    std::unordered_set<const PrefabData*> verified_baselines;
    const auto matches_source = [&](const std::shared_ptr<const PrefabData>& baseline) {
        if (!baseline) return false;
        if (verified_baselines.contains(baseline.get())) return true;
        std::string bytes;
        if (!PrefabAssetSerializer::serialize_to_utf8(*baseline, bytes) || bytes != source_bytes) return false;
        verified_baselines.insert(baseline.get());
        return true;
    };
    if (!matches_source(inspection.baseline) || !matches_source(origin_link->source_prefab))
        return reject(Status::StaleBaseline, "The source .prefab differs from the inspected instance baseline");

    const auto node = std::ranges::find(source.nodes, target.node_id, &PrefabNodeData::id);
    if (node == source.nodes.end())
        return reject(Status::FieldMismatch, "The selected PrefabNodeId is absent from the source");
    const auto camera = std::ranges::find_if(node->components, [](const auto& snapshot) {
        return std::holds_alternative<CameraSnapshot>(snapshot);
    });
    const auto proposed = read_fov(scene, inspected_node->game_object_id);
    if (camera == node->components.end() || !proposed)
        return reject(Status::FieldMismatch, "The source and instance must both contain the Camera field");
    const auto old_camera = std::get<CameraSnapshot>(*camera);
    const bool listed = std::ranges::any_of(inspection.entries, [&](const auto& entry) {
        return entry.node_id == target.node_id && entry.property_id == target.property_id;
    });
    if (!listed || *proposed == old_camera.field_of_view_degrees)
        return reject(Status::NoOverride, "The selected Camera field is not a current override from the inspected list");
    const auto valid_field = validate_property_value(scene, inspected_node->game_object_id,
        ComponentType::Camera, fov, *proposed);
    if (!valid_field.success) return reject(Status::FieldMismatch, valid_field.error);
    auto candidate_camera = old_camera;
    candidate_camera.field_of_view_degrees = *proposed;
    const auto valid_snapshot = validate_component_snapshot(candidate_camera);
    if (!valid_snapshot.success) return reject(Status::FieldMismatch, valid_snapshot.error);

    std::unordered_map<GameObjectId, InstanceNodes> instances;
    for (const auto& object : scene.game_objects()) {
        if (!object) continue;
        const auto* link = scene.prefab_instance_link(object->id());
        if (!link || link->prefab_asset_uuid != uuid) continue;
        if (!instances[link->instance_root_id].emplace(link->prefab_node_id.value, object.get()).second)
            return reject(Status::UnsupportedStructure, "An instance maps a PrefabNodeId more than once");
    }
    auto roots = scene.prefab_instance_roots(uuid.uuid);
    std::ranges::sort(roots, {}, &GameObjectId::value);
    if (roots.size() != instances.size())
        return reject(Status::UnsupportedStructure, "The current Scene contains an incomplete Prefab instance mapping");

    const float old_value = old_camera.field_of_view_degrees;
    std::vector<PrefabApplyImpact> impact;
    impact.reserve(roots.size());
    for (const auto& root : roots) {
        const auto* link = scene.prefab_instance_link(root);
        if (link->missing_prefab || !matches_source(link->source_prefab))
            return reject(Status::StaleBaseline, "Current Scene instance " + root.value() + " has an unavailable or outdated baseline");
        const auto instance = instances.find(root);
        if (instance == instances.end() || !matches_structure(scene, source, root, instance->second))
            return reject(Status::UnsupportedStructure, "Current Scene instance " + root.value() +
                " has structural changes or nested Prefabs");
        const auto& node_id = instance->second.at(target.node_id.value)->id();
        const auto current = read_fov(scene, node_id);
        if (!current)
            return reject(Status::FieldMismatch, "Camera field is unavailable on current Scene instance " + root.value());
        // Matches Prefab sync's exact comparison against the old FOV baseline.
        // A value already equal to the proposed baseline stops being an override.
        const bool inherits = *current == old_value || *current == *proposed;
        impact.push_back({root, node_id, inherits ? PrefabApplyImpactKind::Inherits : PrefabApplyImpactKind::KeepsOverride,
            *current, inherits ? *proposed : *current});
    }
    return {Status::Ready, {}, PrefabApplyPlan{current_scope, uuid, target.node_id, fov, origin,
        inspection.generation, std::move(source_bytes), old_value, *proposed, std::move(impact), std::move(file_bytes)}};
}

PrefabApplyPlanResult revalidate_prefab_apply_plan(
    const Scene& scene, const EditorCommandScope& scope, const PrefabApplyPlan& plan) {
    const auto checked_scope = validate_command_scope(plan.scope, scope);
    if (!checked_scope.success) return reject(Status::ScopeExpired, checked_scope.error);
    if (plan.property_id != fov && (!plan.variant || plan.property_id != ComponentPropertyId::MeshRendererMaterialReference))
        return reject(Status::UnsupportedProperty, "Prefab Apply supports only Camera Field of View");
    const auto inspection = inspect_prefab_overrides(scene, plan.initiating_instance_root_id);
    if (!inspection) return reject(Status::InstanceMissing, "The initiating Prefab instance has expired");
    const PrefabApplyTarget target{plan.scope, plan.node_id, prefab_component_override_id(plan.property_id),
        plan.variant ? plan.variant->slot_id : std::string{}};
    auto checked = build_prefab_apply_plan(scene, scope, *inspection, target, true);
    if (!checked.plan) return checked;
    const auto& current = *checked.plan;
    if (current.asset_uuid != plan.asset_uuid || current.source_generation != plan.source_generation ||
        current.source_file_bytes != plan.source_file_bytes || current.source_baseline_utf8 != plan.source_baseline_utf8 ||
        current.current_scene_impact != plan.current_scene_impact || current.template_old_value != plan.template_old_value ||
        current.proposed_value != plan.proposed_value || current.variant != plan.variant)
        return reject(Status::StaleBaseline, "The Prefab source or current Scene impact changed since the Apply preview");
    return checked;
}
} // namespace sentwin::editor

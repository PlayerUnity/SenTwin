#include "HierarchyTestTarget.h"
#include "assets/AssetLoadJob.h"
#include "assets/MaterialAssetSerializer.h"
#include "assets/import/ModelSourceMeta.h"
#include "assets/prefab/ModelPrefabVariant.h"
#include "assets/prefab/PrefabCreationService.h"
#include "editor/AddComponentCommand.h"
#include "editor/RemoveComponentCommand.h"
#include "editor/InspectorObjectController.h"
#include "editor/InspectorPrefabSection.h"
#include "editor/InspectorResourceController.h"
#include "editor/PrefabApplyCommand.h"
#include "editor/PrefabInstanceCommand.h"
#include "editor/PrefabSourceLinkService.h"
#include "editor/SetMaterialReferenceCommand.h"
#include "editor/TransformCommand.h"
#include "editor/ConvertLegacyModelCommand.h"
#include "scene/MeshRendererComponent.h"
#include "scene/CameraComponent.h"
#include "scene/ScriptComponent.h"
#include "scene/ColliderComponent.h"

#include <filesystem>
#include <fstream>
#include <set>
#include <thread>

namespace {
using namespace sentwin::editor;
using namespace sentwin::scene;
using sentwin::tests::HierarchyTestTarget;

void check(bool value, const std::string& reason) {
    if (!value) throw std::runtime_error(reason);
}

class PlacementTarget : public HierarchyTestTarget, public ITransformCommandTargetResolver,
    public ISetMaterialReferenceCommandTargetResolver, public IPrefabInstanceCommandResolver,
    public IPrefabApplyCommandResolver, public IAddComponentCommandTargetResolver,
    public IRemoveComponentCommandTargetResolver, public ILegacyModelConversionResolver {
public:
    bool deny_conversion_publication = false;
    bool deny_apply_publication = false;
    bool publish_prefab_apply_source(const std::filesystem::path& path, std::string_view expected,
        std::string_view replacement, std::string& error) override {
        if (deny_apply_publication) { error = "Injected Variant write failure"; return false; }
        return IPrefabApplyCommandResolver::publish_prefab_apply_source(path, expected, replacement, error);
    }
    Scene* legacy_model_conversion_scene() override { return &scene; }
    bool legacy_model_conversion_selected(const GameObjectId& owner) const override {
        return selection.size() == 1 && selection.primary_id() == owner && !selection.model_node();
    }
    EditorSelection prepare_legacy_model_owner_selection(const GameObjectId& owner) const override {
        auto next = selection;
        next.select(owner);
        return next;
    }
    void publish_legacy_model_owner_selection(EditorSelection&& next) noexcept override {
        selection = std::move(next);
    }
    bool allow_legacy_model_conversion_publication() const override { return !deny_conversion_publication; }
    std::optional<SceneRevisionState::Snapshot> capture_scene_revision_checkpoint() const override {
        return revision.snapshot();
    }
    void restore_scene_revision_checkpoint(const SceneRevisionState::Snapshot& snapshot) noexcept override {
        revision.restore_snapshot(snapshot);
    }
    EditorCommandResult remove_prefab_instance(const GameObjectId& id) override {
        auto result = HierarchyTestTarget::remove_prefab_instance(id);
        if (result.success && !scene.game_object(selection.primary_id())) selection.clear();
        return result;
    }
    EditorCommandResult apply_transform(const GameObjectId& id, const Transform& value) override {
        auto* object = scene.game_object(id);
        auto* transform = object ? object->component<TransformComponent>() : nullptr;
        if (!transform) return EditorCommandResult::failed("Transform disappeared");
        transform->local_transform() = value;
        scene.notify_game_object_changed(id);
        return EditorCommandResult::ok();
    }
    EditorCommandResult validate_material_reference(const GameObjectId& id, const AssetReferenceSlot& slot,
        const AssetReferenceValue& value) const override {
        const auto result = validate_asset_reference(scene, id, slot, value);
        return result.success ? EditorCommandResult::ok() : EditorCommandResult::failed(result.error);
    }
    EditorCommandResult write_material_reference(const GameObjectId& id, const AssetReferenceSlot& slot,
        const AssetReferenceValue& value) override {
        const auto result = write_asset_reference(scene, id, slot, value);
        if (!result.success) return EditorCommandResult::failed(result.error);
        if (result.changed && !scene.resolve_embedded_material_bindings(id))
            return EditorCommandResult::failed("Invalid embedded material target");
        return EditorCommandResult::ok();
    }
    EditorCommandResult apply_prefab_instance_state(const GameObjectSubtreeSnapshot& snapshot, const PrefabInstanceIdentity& id,
        std::shared_ptr<const PrefabData> baseline, uint64_t generation, bool unpack) override {
        if (baseline && !baseline->nested_models.empty())
            return scene.set_nested_prefab_unpacked(id, snapshot.generated_prefab_links, unpack)
                ? EditorCommandResult::ok() : EditorCommandResult::failed("Outer association changed");
        return scene.set_generated_model_prefab_unpacked(id, std::move(baseline), generation, unpack,
            &snapshot.generated_prefab_links)
            ? EditorCommandResult::ok() : EditorCommandResult::failed("Association changed");
    }
    Scene* prefab_apply_scene() override { return &scene; }
    EditorCommandResult restore_prefab_instance(const PreparedPrefabInstance& instance) override {
        if (instance.source_prefab.nested_models.empty()) return HierarchyTestTarget::restore_prefab_instance(instance);
        const auto restored = scene.restore_nested_prefab_instance(instance);
        return restored.success ? EditorCommandResult::ok() : EditorCommandResult::failed(restored.error);
    }
    std::optional<GameObjectSubtreeSnapshot> capture_delete_subtree(const GameObjectId& id, std::string* error) const override {
        auto state = capture_subtree(scene, id, error);
        if (state) scene.capture_generated_prefab_links(*state);
        return state;
    }
    EditorCommandResult delete_scene_subtree(const GameObjectId& id) override {
        return scene.delete_generated_prefab_subtree(id) ? EditorCommandResult::ok() : EditorCommandResult::failed("Delete failed");
    }
    EditorCommandResult restore_delete_subtree(const GameObjectSubtreeSnapshot& state, const GameObjectId& parent,
        std::size_t index) override {
        return restore_subtree(scene, state, parent, index).success && scene.restore_generated_prefab_links(state.generated_prefab_links)
            ? EditorCommandResult::ok() : EditorCommandResult::failed("Restore failed");
    }
    EditorCommandResult capture_component_for_command(const GameObjectId& id, ComponentType type,
        ComponentSnapshot& snapshot) const override {
        const auto* object = scene.game_object(id);
        const auto* component = object ? object->component(type) : nullptr;
        const auto captured = component ? capture_component_snapshot(*component) : std::nullopt;
        if (!captured) return EditorCommandResult::failed("No component snapshot");
        snapshot = *captured;
        return EditorCommandResult::ok();
    }
    EditorCommandResult add_component_for_command(const GameObjectId& id, ComponentType type,
        ComponentSnapshot& snapshot) override {
        return scene.add_component(id, type).success() ? capture_component_for_command(id, type, snapshot) :
            EditorCommandResult::failed("Add failed");
    }
    EditorCommandResult remove_component_for_command(const GameObjectId& id, ComponentType type) override {
        if (!scene.remove_component(id, type).success()) return EditorCommandResult::failed("Remove failed");
        if (type == ComponentType::MeshRenderer) scene.set_generated_prefab_mesh_removed(id, true);
        return EditorCommandResult::ok();
    }
    EditorCommandResult restore_component_for_command(const GameObjectId& id, const ComponentSnapshot& snapshot) override {
        if (!scene.restore_component(id, snapshot).success()) return EditorCommandResult::failed("Component restore failed");
        if (component_type(snapshot) == ComponentType::MeshRenderer) scene.set_generated_prefab_mesh_removed(id, false);
        return EditorCommandResult::ok();
    }
};
}

int run_model_prefab_variant_tests(const std::filesystem::path& root) {
    try {
        using namespace sentwin::assets;
        namespace fs = std::filesystem;
        Log::init(root / "Logs", "SenTwinModelPrefabVariantTests");
        PlacementTarget target;
        auto& scene = target.scene;
        const auto project = sentwin::core::ProjectContext::legacy_development(root, "Variant fixture", "test-variant");
        scene.set_project_context(project);
        scene.initialize_asset_manager();
        scene.initialize_asset_registry();
        const auto& manager = scene.asset_manager();
        const auto& registry = manager.persistent_artifact_registry();
        ModelSourceMeta old, next;
        check(load_model_source_meta(root / "Baseline.meta", old) &&
            load_model_source_meta(root / "Next.meta", next), "Variant fixture has no published generations");
        std::string error;
        ModelContainerIndex base;
        check(registry.read_model_prefab(old.model_prefab_uuid, project.artifact_root(), base, &error), error);
        PrefabData base_template;
        check(prepare_model_prefab_template(base, old.generation, "Parts", base_template, &error), error);
        const auto owner = std::ranges::find(base_template.nodes, "Bolt A", &PrefabNodeData::name);
        check(owner != base_template.nodes.end(), "Variant fixture has no stable Bolt A node");
        const auto& slots = prefab_node_mesh(base_template, owner->id)->slots;
        check(slots.size() == 2, "Variant fixture requires two slots");
        const auto slot = slots.front();
        const AssetHandle first = manager.asset_registry().find_by_path("Override.mat")->handle;
        const AssetHandle second = manager.asset_registry().find_by_path("Mapped.mat")->handle;
        ::MaterialAsset extra;
        extra.handle.uuid = generate_asset_uuid();
        extra.name = "Scene material";
        const auto suffix = generate_asset_uuid();
        const auto a_path = project.assets_root / ("Variant-A-" + suffix + ".prefab");
        const auto b_path = project.assets_root / ("Variant-B-" + suffix + ".prefab");
        const auto material_path = project.assets_root / ("Scene-" + suffix + ".mat");
        check(MaterialAssetSerializer::save(extra, material_path, &error), error);
        ModelPrefabVariant a{{generate_asset_uuid()}, {old.model_prefab_uuid}, "Variant A", old.generation,
            {{owner->id, slot.slot_id, slot.mesh, first}}};
        ModelPrefabVariant b{{generate_asset_uuid()}, a.base, "Variant B", old.generation,
            {{owner->id, slot.slot_id, slot.mesh, extra.handle}}};
        check(PrefabAssetSerializer::create_variant(a, a_path, &error) &&
            PrefabAssetSerializer::create_variant(b, b_path, &error) &&
            !PrefabAssetSerializer::create_variant(b, a_path, &error), "Variant creation or no-replace failed: " + error);
        PrefabData ordinary;
        check(!PrefabAssetSerializer::load(a_path, ordinary, &error), "Ordinary reader accepted the Variant envelope");
        auto& published = scene.asset_manager();
        check(published.apply_project_asset_created_or_modified(a_path, &error) &&
            published.apply_project_asset_created_or_modified(b_path, &error) &&
            published.apply_project_asset_created_or_modified(material_path, &error), error);
        check(manager.asset_registry().find_by_uuid(a.asset.uuid) && manager.asset_registry().find_by_uuid(b.asset.uuid),
            "Registry scan did not recover Variant identities from disk");
        auto invalid = a;
        invalid.base = invalid.asset;
        check(!PrefabAssetSerializer::create_variant(invalid, project.assets_root / "Cycle.prefab", &error),
            "Cyclic Variant was accepted");
        invalid.base = b.asset;
        check(!resolve_model_prefab_variant(invalid, registry, project.artifact_root(), ordinary, &error),
            "A Variant chain was accepted");
        invalid.base.uuid = generate_asset_uuid();
        check(!resolve_model_prefab_variant(invalid, registry, project.artifact_root(), ordinary, &error),
            "A missing base produced an effective template");
        invalid.base = a.base;
        invalid.materials.front().node.value = "deleted-node";
        check(!resolve_model_prefab_variant(invalid, registry, project.artifact_root(), ordinary, &error) &&
            error.find("conflict") != std::string::npos, "A lost stable authoring target was remapped");

        EditorCommandStack stack;
        EditorEditSession edit;
        EditorCommandContext context{"test-variant", "variant-scene", 1, &target};
        stack.set_scope(context.command_scope());
        HierarchyController hierarchy;
        const auto place = [&](const fs::path& path) {
            const auto result = hierarchy.instantiate_prefab(scene, target.selection, stack, context, path, {});
            check(result.success, result.error);
            const auto root_id = target.selection.primary_id();
            const auto state = inspect_prefab_overrides(scene, root_id);
            check(state.has_value(), "Variant instance has no baseline");
            const auto member = std::ranges::find(state->identity.nodes, owner->id, &PrefabInstanceNodeLink::prefab_node_id);
            check(member != state->identity.nodes.end(), "Variant did not preserve the authored node identity");
            return std::pair{root_id, member->game_object_id};
        };
        const auto [root_a, part_a] = place(a_path);
        const auto [root_b, part_b] = place(a_path);
        const auto [root_c, part_c] = place(b_path);
        const auto [root_d, part_d] = place(a_path);
        fs::path generated_path;
        check(resolve_prefab_apply_source(scene, a.base, generated_path, error) == PrefabApplyStatus::ReadOnly,
            "The generated base was offered as a writable source");
        const auto history_before_nesting = stack.undo_count();
        check(!hierarchy.instantiate_prefab(scene, target.selection, stack, context, b_path, root_a).success &&
            stack.undo_count() == history_before_nesting, "Variant nesting modified Scene history");
        const auto own = [&](const GameObjectId& id) {
            const auto& binding = *scene.embedded_model_renderer(id)->embedded_model();
            const auto row = binding.material_overrides.find(slot.slot_id);
            return row == binding.material_overrides.end() ? std::string{} : row->second;
        };
        const auto inherited = [&](const GameObjectId& id) {
            return scene.embedded_model_renderer(id)->embedded_model()->find_slot(slot.slot_id)->material;
        };
        const auto choose = [&](const GameObjectId& id, const AssetHandle& material) {
            const InspectorResourceTarget resource{context.command_scope(), id, InspectorResourceKind::Material,
                slot.slot_id, scene.embedded_model_renderer(id)->embedded_request_generation(),
                manager.artifact_registry_generation()};
            const auto result = material.valid() ?
                InspectorResourceController::choose(scene, stack, edit, context, resource, material.uuid, true) :
                InspectorResourceController::bind(scene, stack, edit, context, resource, {}, true);
            check(result.command.success, result.command.error);
        };
        check(inherited(part_a) == first && inherited(part_c) == extra.handle,
            "Independent Variant defaults were not resolved");
        choose(part_a, second);
        choose(part_d, extra.handle);
        choose(part_a, {});
        check(own(part_a).empty() && inherited(part_a) == first, "Clear did not return to Variant inheritance");
        choose(part_a, second);
        auto state = inspect_prefab_overrides(scene, root_a);
        const auto property = prefab_component_override_id(ComponentPropertyId::MeshRendererMaterialReference);
        const PrefabApplyTarget field{context.command_scope(), owner->id, property, slot.slot_id};
        const auto preview = build_prefab_apply_plan(scene, context.command_scope(), *state, field, true);
        check(preview.plan && preview.plan->variant && preview.plan->current_scene_impact.size() == 3 &&
            build_prefab_apply_plan(scene, context.command_scope(), *state, field, false).status == PrefabApplyStatus::ReadOnly,
            "Variant Apply preview failed: " + preview.diagnostic);
        const auto history = stack.undo_count();
        const auto before = preview.plan->source_file_bytes;
        const auto write_bytes = [&](const std::string& bytes) {
            std::ofstream out(a_path, std::ios::binary | std::ios::trunc);
            out << bytes;
            check(static_cast<bool>(out), "Cannot inject external write");
        };
        write_bytes(before + "\n");
        check(!submit_prefab_apply_plan(*preview.plan, stack, context).success && own(part_a) == second.uuid &&
            stack.undo_count() == history, "Stale preview overwrote external data or cleared the override");
        write_bytes(before);
        target.deny_apply_publication = true;
        check(!submit_prefab_apply_plan(*preview.plan, stack, context).success && inherited(part_b) == first &&
            own(part_a) == second.uuid && stack.undo_count() == history, "Failed file commit changed Scene or history");
        target.deny_apply_publication = false;
        const auto applied = submit_prefab_apply_plan(*preview.plan, stack, context);
        const auto after = preview.plan->variant->replacement_bytes;
        ModelPrefabVariant disk;
        std::string current;
        const auto reads = [&](const std::string& expected) {
            return PrefabAssetSerializer::load_variant(a_path, disk, &error, &current) && current == expected;
        };
        check(applied.success && reads(after) && own(part_a).empty() && inherited(part_b) == second &&
            own(part_d) == extra.handle.uuid && inherited(part_c) == extra.handle && stack.undo_count() == history + 1,
            "Apply did not publish both file and Scene: " + applied.error);
        write_bytes(after + "\n");
        check(!stack.undo(context).success && reads(after + "\n") && own(part_a).empty() &&
            stack.undo_count() == history + 1, "Undo overwrote external Variant content or moved history");
        write_bytes(after);
        check(stack.undo(context).success && reads(before) && inherited(part_b) == first && own(part_a) == second.uuid &&
            stack.redo(context).success && reads(after) && inherited(part_b) == second && own(part_a).empty(),
            "One Undo/Redo did not restore the Variant and its instance override");
        const auto scene_path = project.assets_root / ("Variant-" + suffix + ".scene");
        check(scene.save_to_file(scene_path) && scene.load_from_file(scene_path) && own(part_d) == extra.handle.uuid &&
            inherited(part_b) == second && scene.prefab_instance_link(part_c)->prefab_asset_uuid == b.asset,
            "Save/reopen lost Variant identity or Scene authoring");

        const auto former_parent = scene.game_object(part_a)->parent_id();
        fs::copy_file(root / "Next.registry", project.artifact_registry_path(), fs::copy_options::overwrite_existing);
        fs::copy_file(root / "Next.meta", model_meta_path(project.assets_root / "Parts.gltf"), fs::copy_options::overwrite_existing);
        check(scene.asset_manager().apply_model_import_completed(next, &error), error);
        const auto old_link = scene.prefab_instance_link(root_a)->source_prefab;
        const auto temporarily_missing = b_path.parent_path() / (b_path.stem().string() + ".backup");
        fs::rename(b_path, temporarily_missing);
        const auto refused_merge = PrefabInstanceSyncService::synchronize_generated_models(scene);
        fs::rename(temporarily_missing, b_path);
        check(refused_merge.status == PrefabSyncStatus::InvalidData && !refused_merge.conflicts.empty() &&
            scene.prefab_instance_link(root_a)->source_prefab == old_link &&
            scene.game_object(part_a)->parent_id() == former_parent &&
            own(part_d) == extra.handle.uuid, "A missing Variant partially advanced Scene reimport");
        auto lost = b;
        lost.materials.push_back({owner->id, slots.back().slot_id, slots.back().mesh, first});
        const auto write_b = [&](const ModelPrefabVariant& document) {
            std::ofstream out(b_path, std::ios::binary | std::ios::trunc);
            out << model_prefab_variant_json(document).dump(2) << '\n';
        };
        write_b(lost);
        const auto lost_merge = PrefabInstanceSyncService::synchronize_generated_models(scene);
        write_b(b);
        check(lost_merge.status == PrefabSyncStatus::InvalidData && !lost_merge.conflicts.empty() &&
            lost_merge.conflicts.front().diagnostic.find("conflict") != std::string::npos &&
            scene.prefab_instance_link(root_a)->source_prefab == old_link,
            "A removed stable slot was silently remapped during reimport");
        const auto merged = PrefabInstanceSyncService::synchronize_generated_models(scene);
        check(merged.instances_updated == 4 && scene.game_object(part_a)->parent_id() != former_parent &&
            inherited(part_b) == second && inherited(part_c) == extra.handle && own(part_d) == extra.handle.uuid &&
            scene.embedded_model_renderer(part_a)->embedded_model()->generation == next.generation && reads(after),
            "Base reimport lost a Variant authoring layer, Scene override or stable object ID" +
                (merged.conflicts.empty() ? std::string{} : ": " + merged.conflicts.front().diagnostic));
        check(!stack.undo(context).success && reads(after), "Stale Apply history rewrote the new generation");
        check(scene.load_from_file(scene_path) && inherited(part_b) == second &&
            scene.embedded_model_renderer(part_a)->embedded_model()->generation == next.generation &&
            own(part_d) == extra.handle.uuid, "Reopen did not perform the same Variant rebase");
        std::cout << "One-level Variant identity, independent material layers, guarded Apply and base Reimport passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

int run_nested_model_prefab_tests(const std::filesystem::path& root) {
    try {
        using namespace sentwin::assets;
        namespace fs = std::filesystem;
        Log::init(root / "Logs", "SenTwinNestedModelPrefabTests");
        PlacementTarget target;
        auto& scene = target.scene;
        const auto project = sentwin::core::ProjectContext::legacy_development(root, "Nested fixture", "test-nesting");
        scene.set_project_context(project);
        scene.initialize_asset_manager();
        scene.initialize_asset_registry();
        auto& assets = scene.asset_manager();
        ModelSourceMeta old, next;
        check(load_model_source_meta(root / "Baseline.meta", old) &&
            load_model_source_meta(root / "Next.meta", next), "Nested fixture generations are missing");
        EditorCommandContext context{"test-nesting", "scene", 1, &target};
        EditorCommandStack stack;
        stack.set_scope(context.command_scope());
        EditorEditSession edit;
        HierarchyController hierarchy;
        auto& outer = scene.create_game_object("Assembly");
        const auto original_outer = outer.id();
        outer.add_component<TransformComponent>();
        outer.add_component<CameraComponent>();
        scene.notify_game_object_changed(original_outer);
        const auto drop = [&](std::size_t index) {
            const auto result = hierarchy.place_model_prefab(scene, stack, context, old.model_artifact_uuid, "Parts",
                {original_outer, index}, glm::vec3(static_cast<float>(index * 3), 0, 0),
                assets.artifact_registry_generation());
            check(result.success, result.error);
            return target.selection.primary_id();
        };
        const auto bolt = [&](const GameObjectId& inner) -> GameObjectId {
            for (const auto& object : scene.game_objects()) {
                const auto* link = scene.prefab_instance_link(object->id());
                if (link && link->instance_root_id == inner && object->name() == "Bolt A") return object->id();
            }
            throw std::runtime_error("Cannot locate the stable Bolt A part");
        };
        const auto inner_a = drop(0);
        const auto inner_b = drop(1);
        const auto part_a = bolt(inner_a);
        const auto part_b = bolt(inner_b);
        const auto slot = scene.embedded_model_renderer(part_a)->embedded_model()->slots.front();
        const auto first = assets.asset_registry().find_by_path("Override.mat")->handle;
        const auto second = assets.asset_registry().find_by_path("Mapped.mat")->handle;
        const auto edited = InspectorResourceController::choose(scene, stack, edit, context,
            {context.command_scope(), part_a, InspectorResourceKind::Material, slot.slot_id,
                scene.embedded_model_renderer(part_a)->embedded_request_generation(), assets.artifact_registry_generation()},
            first.uuid, true);
        check(edited.command.success, edited.command.error);
        const auto node_id = scene.prefab_instance_link(part_a)->prefab_node_id;
        std::string error;
        const auto suffix = generate_asset_uuid();
        const auto variant_path = project.assets_root / ("Nested-Variant-" + suffix + ".prefab");
        const ModelPrefabVariant variant{{generate_asset_uuid()}, {old.model_prefab_uuid}, "Nested Variant",
            old.generation, {{node_id, slot.slot_id, slot.mesh, second}}};
        check(PrefabAssetSerializer::create_variant(variant, variant_path, &error) &&
            assets.apply_project_asset_created_or_modified(variant_path, &error), error);
        const auto placed_variant = hierarchy.instantiate_prefab(scene, target.selection, stack, context, variant_path, original_outer);
        check(placed_variant.success, placed_variant.error);

        ScriptSnapshot script;
        script.script_asset_uuid = "fixture-reference-script";
        script.script_type_id = "Fixture.Reference";
        script.serialized_properties.push_back({"target", part_a});
        check(scene.restore_component(inner_a, script).success(), "Could not create an occurrence-local reference");
        script.serialized_properties.front().value = part_b;
        auto* component = scene.game_object(inner_a)->component<ScriptComponent>();
        component->serialized_properties().front().value = part_b;
        const auto rejected_capture = PrefabDataBuilder::build(scene, original_outer, {generate_asset_uuid()});
        check(!rejected_capture.success(), "Cross-occurrence reference escaped capture");
        component->serialized_properties().front().value = part_a;

        const auto outer_path = project.assets_root / ("Assembly-" + suffix + ".prefab");
        const auto created = PrefabCreationService::create(project, scene, original_outer, outer_path);
        check(created.success() && created.prefab_data->version == kNestedPrefabDataVersion &&
            created.prefab_data->nested_models.size() == 3 &&
            assets.apply_project_asset_created_or_modified(outer_path, &error), created.diagnostic + error);
        const auto linked = PrefabSourceLinkService::link_existing_subtree(scene, created, 1);
        check(linked.success(), linked.diagnostic);
        check(scene.prefab_instance_link(inner_a)->outer_instance_root_id == original_outer &&
            scene.prefab_instance_link(inner_b)->outer_occurrence != scene.prefab_instance_link(inner_a)->outer_occurrence,
            "Saving the parent lost one of the repeated occurrences");
        const auto saved_prefab = *created.prefab_data;
        check(saved_prefab.nested_models[0].source->asset_uuid == saved_prefab.nested_models[1].source->asset_uuid &&
            saved_prefab.nested_models[0].occurrence != saved_prefab.nested_models[1].occurrence,
            "Repeated source lost its distinct occurrence IDs");
        auto malformed = saved_prefab;
        malformed.nested_models[0].nodes.back().outer_node = malformed.nested_models[1].occurrence;
        check(!PrefabAssetSerializer::save(malformed, outer_path, &error), "Cross-occurrence node mapping reached disk");
        malformed = saved_prefab;
        malformed.nested_models[1].occurrence = malformed.nested_models[0].occurrence;
        check(!validate_prefab_data(malformed).success(), "Duplicate occurrence ID was accepted");
        malformed = saved_prefab;
        malformed.nested_models[0].source = std::make_shared<PrefabData>(saved_prefab);
        check(!validate_prefab_data(malformed).success(), "Unsupported nesting depth was accepted");
        malformed = saved_prefab;
        malformed.asset_uuid = malformed.nested_models[0].source->asset_uuid;
        check(!validate_prefab_data(malformed).success(), "Recursive source UUID was accepted");
        PrefabData remains;
        check(PrefabAssetSerializer::load(outer_path, remains, &error) &&
            remains.nested_models.front().nodes.size() == saved_prefab.nested_models.front().nodes.size(),
            "Rejected outer save changed the original file");

        const auto place = [&] {
            const auto result = hierarchy.instantiate_prefab(scene, target.selection, stack, context, outer_path, {});
            check(result.success, result.error);
            return target.selection.primary_id();
        };
        const auto placed = place();
        const auto placed_children = scene.game_object(placed)->children();
        check(placed_children.size() == 3 && placed_children[0] != inner_a && placed_children[1] != inner_b,
            "Placement reused Scene object identity");
        const auto placed_part = bolt(placed_children[0]);
        const auto placed_other = bolt(placed_children[1]);
        const auto placed_variant_part = bolt(placed_children[2]);
        const auto binding = [&](const GameObjectId& id) -> const EmbeddedModelMesh& {
            return *scene.embedded_model_renderer(id)->embedded_model();
        };
        const auto own = [&](const GameObjectId& id) {
            const auto found = binding(id).material_overrides.find(slot.slot_id);
            return found == binding(id).material_overrides.end() ? std::string{} : found->second;
        };
        const auto local_reference = [&](const GameObjectId& owner_id) {
            return std::get<GameObjectId>(scene.game_object(owner_id)->component<ScriptComponent>()->serialized_properties().front().value);
        };
        const auto occurrence = scene.prefab_instance_link(placed_children[0])->outer_occurrence;
        check(own(placed_part) == first.uuid && own(placed_other).empty() &&
            binding(placed_part).slots.front().mesh == binding(placed_other).slots.front().mesh &&
            binding(placed_variant_part).find_slot(slot.slot_id)->material == second &&
            scene.prefab_instance_link(placed_variant_part)->prefab_asset_uuid == variant.asset &&
            local_reference(placed_children[0]) == placed_part,
            "Placement lost independent overrides, geometry identity or an occurrence-local reference");
        check(stack.undo(context).success && !scene.game_object(placed) && stack.redo(context).success &&
            scene.game_object(placed_part) && scene.prefab_instance_link(placed_children[0])->outer_occurrence == occurrence,
            "Placement Undo/Redo lost the occurrence identity");

        const auto model_state = inspect_prefab_overrides(scene, placed_children[0]);
        const auto material_property = prefab_component_override_id(ComponentPropertyId::MeshRendererMaterialReference);
        const auto denied = build_prefab_apply_plan(scene, context.command_scope(), *model_state,
            {context.command_scope(), node_id, material_property, slot.slot_id}, true);
        const auto outer_state = inspect_prefab_overrides(scene, placed);
        const auto misdirected = build_prefab_apply_plan(scene, context.command_scope(), *outer_state,
            {context.command_scope(), saved_prefab.nested_models[0].nodes.back().outer_node,
                prefab_component_override_id(ComponentPropertyId::CameraFieldOfViewDegrees)}, true);
        check(denied.status == PrefabApplyStatus::ReadOnly && !misdirected.plan,
            "Apply crossed a nested template boundary");
        const auto variant_edit = InspectorResourceController::choose(scene, stack, edit, context,
            {context.command_scope(), placed_variant_part, InspectorResourceKind::Material, slot.slot_id,
                scene.embedded_model_renderer(placed_variant_part)->embedded_request_generation(), assets.artifact_registry_generation()},
            first.uuid, true);
        check(variant_edit.command.success, variant_edit.command.error);
        const auto variant_state = inspect_prefab_overrides(scene, placed_children[2]);
        const auto variant_apply = build_prefab_apply_plan(scene, context.command_scope(), *variant_state,
            {context.command_scope(), node_id, material_property, slot.slot_id}, true);
        check(variant_apply.plan && variant_apply.plan->asset_uuid == variant.asset &&
            submit_prefab_apply_plan(*variant_apply.plan, stack, context).success &&
            own(placed_variant_part).empty() && binding(placed_variant_part).find_slot(slot.slot_id)->material == first &&
            own(placed_part) == first.uuid && own(placed_other).empty(), "Nested Variant did not target its writable template");
        check(stack.undo(context).success && own(placed_variant_part) == first.uuid &&
            binding(placed_variant_part).find_slot(slot.slot_id)->material == second,
            "Nested Variant Apply Undo disturbed the outer or inner association");
        check(stack.undo(context).success && own(placed_variant_part).empty(), "Could not restore fixture inheritance");
        auto* camera = scene.game_object(placed)->component<CameraComponent>();
        camera->set_field_of_view_degrees(76.f);
        const auto camera_state = inspect_prefab_overrides(scene, placed);
        const auto camera_plan = build_prefab_apply_plan(scene, context.command_scope(), *camera_state,
            {context.command_scope(), saved_prefab.root_node_id,
                prefab_component_override_id(ComponentPropertyId::CameraFieldOfViewDegrees)}, true);
        check(camera_plan.plan.has_value(), camera_plan.diagnostic);
        target.deny_apply_publication = true;
        const auto cursor = stack.undo_count();
        const auto write_failed = submit_prefab_apply_plan(*camera_plan.plan, stack, context);
        target.deny_apply_publication = false;
        check(!write_failed.success && stack.undo_count() == cursor &&
            own(placed_part) == first.uuid && scene.prefab_instance_link(placed_children[0])->outer_occurrence == occurrence,
            "Failed outer Apply changed links, values or history");
        check(camera_plan.plan && submit_prefab_apply_plan(*camera_plan.plan, stack, context).success &&
            scene.game_object(original_outer)->component<CameraComponent>()->field_of_view_degrees() == 76.f &&
            own(placed_part) == first.uuid, "Outer Camera Apply touched an occurrence: " + camera_plan.diagnostic);
        check(stack.undo(context).success && stack.redo(context).success,
            "Outer Camera Apply could not be undone and redone");
        const auto unpack = apply_inspector_prefab(scene, stack, edit, context, context.command_scope(), placed,
            InspectorPrefabAction::Unpack, true);
        check(unpack.edit.command.success && !scene.prefab_instance_link(placed) &&
            !scene.prefab_instance_link(placed_children[0])->outer_instance_root_id.valid() &&
            scene.prefab_instance_link(placed_part)->instance_root_id == placed_children[0] &&
            local_reference(placed_children[0]) == placed_part &&
            stack.undo(context).success && scene.prefab_instance_link(placed_children[0])->outer_occurrence == occurrence &&
            stack.redo(context).success && !scene.prefab_instance_link(placed) && stack.undo(context).success,
            "Outer-only Unpack did not preserve and restore the correct links");
        const auto scene_path = project.assets_root / ("Assembly-" + suffix + ".scene");
        check(scene.save_to_file(scene_path) && scene.load_from_file(scene_path) &&
            local_reference(placed_children[0]) == placed_part &&
            scene.prefab_instance_link(placed_children[0])->outer_occurrence == occurrence,
            "Scene save/reopen lost nested identity or references");
        std::ifstream in(scene_path);
        auto corrupt = nlohmann::json::parse(in);
        in.close();
        for (auto& row : corrupt.at("game_objects"))
            if (row.at("id") == placed_children[1].value())
                row.at("prefab_instance")["outer_occurrence_id"] = occurrence.value;
        const auto content = scene.content_generation();
        check(!scene.load_from_document(std::move(corrupt), scene_path) && scene.content_generation() == content &&
            scene.game_object(placed_part), "Invalid nested Scene committed partial state");

        fs::copy_file(root / "Next.registry", project.artifact_registry_path(), fs::copy_options::overwrite_existing);
        fs::copy_file(root / "Next.meta", model_meta_path(project.assets_root / "Parts.gltf"), fs::copy_options::overwrite_existing);
        check(assets.apply_model_import_completed(next, &error), error);
        const auto update = PrefabInstanceSyncService::synchronize_generated_models(scene);
        check(update.instances_updated == 6 && binding(placed_part).generation == next.generation &&
            own(placed_part) == first.uuid && own(placed_other).empty() &&
            local_reference(placed_children[0]) == placed_part &&
            scene.prefab_instance_link(placed_children[0])->outer_occurrence == occurrence,
            "Reimport lost an occurrence's authored values or identity" +
                (update.conflicts.empty() ? std::string{} : ": " + update.conflicts.front().diagnostic));
        check(scene.load_from_file(scene_path) && binding(placed_part).generation == next.generation &&
            scene.prefab_instance_link(placed_children[0])->outer_occurrence == occurrence &&
            local_reference(placed_children[0]) == placed_part, "Closed Scene did not rebase its nested occurrences");
        const auto fresh = place();
        const auto fresh_part = bolt(scene.game_object(fresh)->children().front());
        check(binding(fresh_part).generation == next.generation && own(fresh_part) == first.uuid,
            "Placement from an older outer file did not rebase its occurrence");
        auto backup = variant_path; backup += ".backup";
        fs::rename(variant_path, backup);
        const auto missing = place();
        fs::rename(backup, variant_path);
        const auto missing_inner = scene.game_object(missing)->children().back();
        check(scene.prefab_instance_link(missing_inner)->missing_prefab &&
            scene.prefab_instance_link(missing_inner)->prefab_asset_uuid == variant.asset &&
            scene.game_object(bolt(missing_inner)), "Missing Variant was flattened or assigned to the outer source");
        fs::rename(variant_path, backup);
        PrefabData wrong_type;
        wrong_type.asset_uuid = variant.asset;
        wrong_type.root_node_id = {"ordinary-root"};
        wrong_type.nodes.push_back({wrong_type.root_node_id, {}, 0, "Ordinary", true, {TransformSnapshot{}}});
        check(PrefabAssetSerializer::save(wrong_type, variant_path, &error), error);
        const auto count_before_wrong_type = scene.game_objects().size();
        const auto wrong_type_placement = hierarchy.instantiate_prefab(scene, target.selection, stack, context, outer_path, {});
        fs::remove(variant_path);
        fs::rename(backup, variant_path);
        check(!wrong_type_placement.success && scene.game_objects().size() == count_before_wrong_type,
            "An ordinary Prefab was accepted as a nested Model Variant");
        std::cout << "Nested occurrences, independent overrides, Apply scopes, Unpack and Reimport passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

int run_model_prefab_placement_tests(const std::filesystem::path& root) {
    try {
        Log::init(root / "Logs", "SenTwinModelPrefabPlacementTests");
        PlacementTarget target;
        auto& scene = target.scene;
        const auto project = sentwin::core::ProjectContext::legacy_development(root, "Placement fixture", "test-placement");
        scene.set_project_context(project);
        scene.initialize_asset_manager();
        scene.initialize_asset_registry();
        sentwin::assets::ModelSourceMeta meta;
        check(sentwin::assets::load_model_source_meta(project.assets_root / "Parts.gltf.meta", meta),
            "Placement fixture has no published source sidecar");
        auto& parent = scene.create_game_object("Parent");
        const auto parent_id = parent.id();
        parent.add_component<TransformComponent>();
        auto& sibling = scene.create_game_object("Sibling");
        sibling.add_component<TransformComponent>();
        check(scene.set_game_object_parent_at(sibling.id(), parent.id(), 0), "Cannot create sibling fixture");
        scene.notify_game_object_changed(parent.id());
        target.selection.select(sibling.id());
        target.revision_enabled = true;
        target.revision.initialize_clean();
        const auto revision = target.revision.snapshot();
        const auto generation = scene.asset_manager().artifact_registry_generation();
        EditorCommandStack stack;
        EditorCommandContext scope{"test-placement", "fixture", 1, &target};
        stack.set_scope(scope.command_scope());
        HierarchyController controller;
        const auto drop = [&](const GameObjectId& id, uint64_t expected_generation) {
            return controller.place_model_prefab(scene, stack, scope, meta.model_artifact_uuid,
                "Parts", {id, 0}, glm::vec3(3, 0, 0), expected_generation);
        };
        const auto unchanged = [&] {
            return scene.game_objects().size() == 2 && stack.undo_count() == 0 &&
                target.selection.primary_id() == sibling.id() &&
                target.revision.current_state_id() == revision.current_state_id;
        };
        check(!drop(parent.id(), generation + 1).success && unchanged(), "Stale generation changed Scene");
        check(!drop(GameObjectId::generate(), generation).success && unchanged(), "Missing parent changed Scene");
        parent.component<TransformComponent>()->local_transform().scale.x = 0;
        scene.notify_game_object_changed(parent.id());
        check(!drop(parent.id(), generation).success && unchanged(), "Singular parent changed Scene");
        parent.component<TransformComponent>()->local_transform().scale.x = 1;
        scene.notify_game_object_changed(parent.id());
        stack.set_history_memory_budget(1);
        check(!drop(parent.id(), generation).success && unchanged(), "Unrecordable placement changed Scene");
        stack.set_history_memory_budget(8 * 1024 * 1024);

        const auto placed = drop(parent.id(), generation);
        check(placed.success, "Production placement: " + placed.error);
        const auto root_id = target.selection.primary_id();
        const auto source_root = scene.game_object(root_id)->children().at(0);
        const auto pivot = scene.game_object(source_root)->children().at(0);
        const auto part = scene.game_object(pivot)->children().at(0);
        const auto second_pivot = scene.game_object(source_root)->children().at(1);
        const auto second_part = scene.game_object(second_pivot)->children().at(0);
        const std::set<GameObjectId> ids{root_id,source_root,pivot,part,second_pivot,second_part};
        const auto* renderer = scene.embedded_model_renderer(part);
        check(renderer && renderer->embedded_model()->slots.size() == 2 &&
            !scene.embedded_model_renderer(pivot) &&
            scene.query_hierarchy_location(root_id)->sibling_index == 0 &&
            scene.query_hierarchy_location(sibling.id())->sibling_index == 1 &&
            scene.game_objects().size() == 8 && ids.size() == 6 &&
            stack.undo_count() == 1 && target.revision.is_modified(),
            "Placement lost pivots, geometry slots, stable IDs or order");
        check(glm::length(glm::vec3(scene.game_object(part)->component<TransformComponent>()->world_transform()[3]) -
                glm::vec3(5.25f,3.5f,0.0f)) < 1e-4f,
            "Placement applied deep source transforms more than once");
        const auto original_request = renderer->embedded_request_generation();
        check(stack.undo(scope).success && !target.revision.is_modified() &&
            std::ranges::none_of(ids,[&](const auto& id){return scene.game_object(id) != nullptr;}),
            "One Undo did not remove the entire instance");
        check(stack.redo(scope).success &&
            std::ranges::all_of(ids,[&](const auto& id){return scene.game_object(id) != nullptr;}) &&
            scene.embedded_model_renderer(part)->embedded_request_generation() != original_request,
            "Redo did not restore the same IDs with a fresh async request token");

        const auto path = project.assets_root / "PlacementCpu.scene";
        check(scene.save_to_file(path) && scene.load_from_file(path), "Placement Scene save/reopen failed");
        const auto* link = scene.prefab_instance_link(part);
        check(link && link->source_prefab && link->instance_root_id == root_id &&
            !link->missing_prefab && model_prefab_binding(*link->source_prefab) &&
            scene.game_object(part)->parent_id() == pivot && scene.game_object(root_id)->parent_id() == parent_id,
            "Source baseline or object associations were lost on reopen");
        Scene missing;
        missing.set_project_context(sentwin::core::ProjectContext::legacy_development(root / "Missing"));
        missing.initialize_asset_manager();
        missing.initialize_asset_registry();
        check(missing.load_from_file(path) && missing.game_object(part) &&
            missing.prefab_instance_link(part)->missing_prefab && missing.embedded_model_renderer(part) &&
            !missing.extract_render_data().models.front().runtime_ready(), "Missing source did not preserve the saved part");
        std::cout << "Model Prefab placement, Undo/Redo, revision and persistence passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

int run_legacy_model_conversion_tests(const std::filesystem::path& root) {
    try {
        using namespace sentwin::assets;
        Log::init(root / "Logs", "SenTwinLegacyModelConversionTests");
        PlacementTarget target;
        auto& scene = target.scene;
        const auto project = sentwin::core::ProjectContext::legacy_development(root, "Conversion fixture", "conversion");
        scene.set_project_context(project);
        scene.initialize_asset_manager();
        scene.initialize_asset_registry();
        const auto meta_path = project.assets_root / "Parts.gltf.meta";
        ModelSourceMeta meta;
        check(load_model_source_meta(meta_path, meta), "Conversion fixture has no model metadata");
        auto& assets = scene.asset_manager();
        const auto* row = assets.persistent_artifact_registry().find_model_prefab(meta.model_prefab_uuid);
        check(row != nullptr, "Conversion fixture has no generated template");
        const auto artifact_path = project.artifact_root() / row->relative_path;
        const auto artifact_hash = calculate_model_file_hash(artifact_path);
        const auto source_hash = calculate_model_file_hash(project.assets_root / "Parts.gltf");
        const auto meta_hash = calculate_model_file_hash(meta_path);
        const auto override = assets.asset_registry().find_by_path("Override.mat")->handle.uuid;
        const auto material_hash = calculate_model_file_hash(project.assets_root / "Override.mat");

        const auto create = [&](const char* name) {
            auto& object = scene.create_game_object(name);
            object.add_component<TransformComponent>();
            return object.id();
        };
        const auto parent = create("Parent");
        const auto sibling = create("Sibling");
        const auto owner = create("Machine");
        const auto child = create("Scene-authored child");
        check(scene.set_game_object_parent_at(sibling, parent, 0) &&
            scene.set_game_object_parent_at(owner, parent, 1) &&
            scene.set_game_object_parent_at(child, owner, 0), "Could not build the legacy hierarchy");
        auto* object = scene.game_object(owner);
        object->add_component<ModelComponent>(AssetHandle{meta.model_artifact_uuid});
        auto* collider = object->add_component<BoxColliderComponent>();
        check(collider != nullptr && scene.set_game_object_layer(owner, 4), "Could not author root state");
        const auto make_link = [&](const GameObjectId& from, const GameObjectId& to) {
            check(scene.game_object(from)->add_component<BehaviorComponent>(BehaviorTypeId{"conversion/reference"}, true,
                std::vector<SerializedBehaviorProperty>{{"target", to}}) != nullptr, "Could not author object reference");
        };
        make_link(sibling, child);
        make_link(child, owner);
        auto& placement = object->component<TransformComponent>()->local_transform();
        placement.position = {1, 2, 3};
        placement.rotation = glm::angleAxis(.3f, glm::vec3(0, 1, 0));
        placement.scale = glm::vec3(1.25f);
        scene.notify_game_object_changed(owner);
        target.selection.select(owner);
        EditorCommandStack stack;
        EditorCommandContext context{"conversion", "fixture", 1, &target};
        stack.set_scope(context.command_scope());
        target.revision_enabled = true;
        target.revision.initialize_clean();
        const auto submit = [&](LegacyModelConversionPlan plan) {
            return submit_legacy_model_conversion(stack, context, context.command_scope(), std::move(plan));
        };
        const auto preflight = [&] { return LegacyModelConversion::preview(scene, owner); };
        check(!preflight().ready(), "A loading legacy model offered conversion");
        const auto documents = root / "Temp" / "LegacyConversion" / generate_asset_uuid();
        std::filesystem::create_directories(documents);
        const auto legacy_path = documents / "LegacyConversion.scene";
        check(scene.save_to_file(legacy_path), "Could not save a legacy Scene");
        const auto legacy_alias = documents / "LegacyConversion.nscene";
        std::filesystem::copy_file(legacy_path, legacy_alias, std::filesystem::copy_options::overwrite_existing);
        Scene legacy_reopen;
        legacy_reopen.set_project_context(project);
        legacy_reopen.initialize_asset_manager();
        legacy_reopen.initialize_asset_registry();
        check(legacy_reopen.load_from_file(legacy_alias) && legacy_reopen.game_object(owner)->component<ModelComponent>() &&
            !legacy_reopen.prefab_instance_link(owner) && legacy_reopen.game_object(owner)->children().size() == 1,
            "Opening the historical Scene automatically converted its model");

        PrefabData legacy_prefab;
        legacy_prefab.asset_uuid.uuid = generate_asset_uuid();
        legacy_prefab.root_node_id.value = "legacy-model";
        legacy_prefab.nodes.push_back({legacy_prefab.root_node_id, {}, 0, "Legacy",
            true, {TransformSnapshot{}, ModelSnapshot{AssetHandle{meta.model_artifact_uuid}}}});
        const auto prefab_path = documents / "LegacyConversion.prefab";
        const auto prefab_alias = documents / "LegacyConversion.nprefab";
        std::string error;
        check(PrefabAssetSerializer::save(legacy_prefab, prefab_path, &error), error);
        std::filesystem::copy_file(prefab_path, prefab_alias, std::filesystem::copy_options::overwrite_existing);
        PrefabData legacy_read;
        check(PrefabAssetSerializer::load(prefab_alias, legacy_read, &error) &&
            legacy_read.asset_uuid == legacy_prefab.asset_uuid &&
            std::get<ModelSnapshot>(legacy_read.nodes.front().components.back()).model_ref.uuid == meta.model_artifact_uuid,
            "Legacy Prefab read changed model identity or component type");
        auto inherited = PrefabInstantiationService::prepare(legacy_read, {}, 1, std::nullopt, &error);
        check(inherited && restore_subtree(legacy_reopen, inherited->snapshot, {}, 1).success &&
            legacy_reopen.attach_prefab_instance(inherited->identity, false, std::make_shared<PrefabData>(legacy_read)),
            "A legacy Prefab containing ModelComponent could not instantiate");
        const auto inherited_preview = LegacyModelConversion::preview(legacy_reopen, inherited->identity.instance_root_id);
        check(!inherited_preview.ready() && inherited_preview.diagnostic.find("belongs to a Prefab") != std::string::npos,
            "Conversion allowed a root already owned by another Prefab");

        AssetLoadJob load;
        ModelAssetLoadRequest request;
        request.model_uuid = meta.model_artifact_uuid;
        request.model_artifact_path = artifact_path;
        for (const auto& entry : assets.artifact_registry().entries())
            request.artifact_paths.emplace(entry.handle.uuid, project.artifact_root() / entry.relative_path);
        for (const auto& entry : assets.asset_registry().entries())
            if (entry.type == AssetType::Material)
                request.user_material_paths.emplace(entry.handle.uuid, project.assets_root / entry.relative_path);
        check(load.start_model(assets.cpu_asset_cache(), std::move(request)) != nullptr, "Could not load the legacy Artifact");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!load.result_ready() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        auto loaded = load.take_result();
        check(loaded && loaded->model && loaded->error.empty(), "Legacy Artifact load failed");
        ModelInstanceCreateInfo info;
        info.model = loaded->model;
        info.artifact_content_hash = loaded->model_key.content_hash;
        info.materials = loaded->materials;
        info.source_materials = loaded->source_materials;
        info.textures = loaded->textures;
        info.game_object_id = owner;
        info.transform = placement;
        info.transform_is_local = true;
        info.parent_id = parent;
        for (const auto& mesh : loaded->meshes)
            info.meshes.emplace(mesh->handle.uuid,
                ModelInstanceMeshBinding{mesh->handle, make_mesh_render_metadata(*mesh), "conversion-fixture"});
        auto* legacy = scene.create_model_instance(std::move(info), &error);
        check(legacy != nullptr, error);
        check(!preflight().ready(), "A legacy instance still waiting for GPU coverage offered conversion");
        for (const auto& mesh : loaded->meshes) {
            for (std::size_t i = 0; i < mesh->chunks.size(); ++i)
                legacy->mark_initial_chunk_resident(mesh->handle.uuid, static_cast<std::uint32_t>(i), 0);
        }
        check(legacy->render_ready(), "CPU fixture failed to provide initial coverage");
        check(scene.set_game_object_parent_at(owner, parent, 1) && scene.game_object(owner)->children().front() == child,
            "Legacy runtime attach changed the fixture hierarchy");
        const auto old_location = scene.query_hierarchy_location(owner);
        const auto world = scene.game_object(owner)->component<TransformComponent>()->world_transform();
        const auto slot = std::ranges::find(legacy->material_slots(), true, &ModelMaterialSlot::bindable);
        check(slot != legacy->material_slots().end(), "Fixture model has no provable material slot");
        const auto slot_id = slot->id;
        auto* model = object->component<ModelComponent>();
        model->set_material_overrides({{slot_id, override}, {"unmatched-old-key", override}});
        scene.resolve_model_material_bindings(owner);
        const auto blocked = preflight();
        check(!blocked.ready() && blocked.unmapped_materials.contains("unmatched-old-key") &&
            blocked.migrated_materials == 1 && model->material_overrides().size() == 2,
            "Unmatched material was lost or did not block conversion: " + blocked.diagnostic);
        model->set_material_overrides({{slot_id, override}});
        scene.resolve_model_material_bindings(owner);
        std::map<std::string, std::pair<glm::mat4, Aabb>> legacy_parts;
        for (const auto& node : scene.extract_render_data().models.front().nodes)
            if (node.mesh_range_count) legacy_parts.emplace(node.name, std::make_pair(node.transform, node.world_bounds));
        const auto preview = preflight();
        check(preview.ready() && preview.generated.identity.nodes.size() == 6 &&
            preview.scene_children == std::vector{child} && preview.migrated_materials == 1, preview.diagnostic);

        const auto unchanged = [&] {
            return scene.game_object(owner)->component<ModelComponent>()->runtime_instance() == legacy &&
                scene.game_object(owner)->children() == std::vector{child} && !scene.prefab_instance_link(owner) &&
                stack.undo_count() == 0 && !target.revision.is_modified();
        };
        stack.set_history_memory_budget(1);
        check(!submit(preview).success && unchanged(), "Budget rejection left a partial conversion");
        stack.set_history_memory_budget(1024 * 1024);
        auto wrong_scope = context.command_scope();
        ++wrong_scope.scene_generation;
        check(!submit_legacy_model_conversion(stack, context, wrong_scope, preview).success && unchanged(),
            "A preview from a different Scene scope changed the legacy instance");
        target.selection.select_model_node(owner, 0);
        check(!submit(preview).success && unchanged(), "Read-only ModelNode granted permission to convert the owner");
        target.selection.select(owner);
        target.deny_conversion_publication = true;
        check(!submit(preview).success && unchanged() && target.selection.primary_id() == owner,
            "Failed publication changed the legacy tree, selection or history");
        target.deny_conversion_publication = false;
        scene.notify_game_object_changed(owner);
        check(!submit(preview).success && unchanged(), "A stale preview changed the Scene");

        const auto confirmed = preflight();
        const auto source_path = project.assets_root / "Parts.gltf";
        const auto original_source_time = std::filesystem::last_write_time(source_path);
        const auto set_source_time = [&](const auto& time) {
            std::filesystem::last_write_time(source_path, time);
        };
        set_source_time(original_source_time + std::chrono::seconds(2));
        const auto stale_source = submit(confirmed);
        set_source_time(original_source_time);
        check(!stale_source.success && unchanged(), "Source change after preview was accepted");
        const auto converted = submit(confirmed);
        check(converted.success && stack.undo_count() == 1 && target.revision.is_modified(), converted.error);
        const auto ref = [&](const GameObjectId& id) {
            return std::get<GameObjectId>(scene.game_object(id)->component<BehaviorComponent>()->serialized_properties().front().value);
        };
        check(!scene.game_object(owner)->component<ModelComponent>() &&
            scene.game_object(owner)->component<BoxColliderComponent>() == collider &&
            scene.game_object(owner)->layer() == 4 && scene.query_hierarchy_location(owner) == old_location &&
            scene.game_object(owner)->component<TransformComponent>()->world_transform() == world &&
            scene.game_object(owner)->children().front() == child && ref(sibling) == child && ref(child) == owner &&
            scene.model_instances().empty() && scene.extract_render_data().models.size() == 2,
            "Conversion changed authored data or left the old render instance attached");
        for (const auto& proxy : scene.extract_render_data().models) {
            const auto& part = proxy.nodes.front();
            const auto& [old_matrix, old_bounds] = legacy_parts.at(part.name);
            check(glm::length(old_bounds.min - part.world_bounds.min) < 1e-4f &&
                glm::length(old_bounds.max - part.world_bounds.max) < 1e-4f &&
                proxy.mesh_ranges.size() == 2, "Converted rotated/mirrored part changed its world Bounds or ranges");
            for (int column = 0; column < 4; ++column)
                check(glm::length(old_matrix[column] - part.transform[column]) < 1e-4f,
                    "Converted rotated/mirrored part changed its world matrix");
        }
        GameObjectId overridden;
        for (const auto& link : confirmed.generated.identity.nodes) {
            const auto* renderer = scene.embedded_model_renderer(link.game_object_id);
            if (!renderer || renderer->embedded_model()->material_overrides.empty()) continue;
            overridden = link.game_object_id;
            check(renderer->embedded_model()->material_overrides.begin()->second == override &&
                renderer->embedded_model()->find_slot(renderer->embedded_model()->material_overrides.begin()->first),
                "Migrated material was not placed on a stable slot");
        }
        check(overridden.valid(), "No converted part carried the override");
        target.selection.select(overridden);
        set_source_time(original_source_time + std::chrono::seconds(2));
        const auto stale_undo = stack.undo(context);
        set_source_time(original_source_time);
        check(!stale_undo.success && stack.undo_count() == 1 && scene.game_object(overridden),
            "Undo accepted a changed model source");
        target.deny_conversion_publication = true;
        check(!stack.undo(context).success && stack.undo_count() == 1 && stack.redo_count() == 0 &&
            target.selection.primary_id() == overridden && scene.game_object(overridden),
            "A failed Undo advanced history or changed selection");
        target.deny_conversion_publication = false;
        check(stack.undo(context).success && !scene.game_object(overridden) && !target.revision.is_modified() &&
            target.selection.primary_id() == owner && ref(sibling) == child && ref(child) == owner &&
            scene.game_object(owner)->component<ModelComponent>()->material_overrides().at(slot_id) == override,
            "Undo did not restore the original model, hierarchy, material and selection");
        check(stack.redo(context).success && stack.undo_count() == 1 && scene.game_object(overridden),
            "Redo did not reuse generated part IDs");
        const auto converted_path = documents / "ConvertedModel.scene";
        check(scene.save_to_file(converted_path) && scene.load_from_file(converted_path) &&
            scene.game_object(owner)->children().front() == child && ref(sibling) == child && ref(child) == owner &&
            scene.prefab_instance_link(overridden)->instance_root_id == owner &&
            scene.embedded_model_renderer(overridden)->embedded_model()->material_overrides.begin()->second == override,
            "Converted Scene did not restore the same owner, part, authored references and material override");
        check(calculate_model_file_hash(artifact_path) == artifact_hash && calculate_model_file_hash(meta_path) == meta_hash &&
            calculate_model_file_hash(project.assets_root / "Parts.gltf") == source_hash &&
            calculate_model_file_hash(project.assets_root / "Override.mat") == material_hash,
            "Conversion wrote to model source, Artifact, metadata or material");
        std::cout << "Explicit legacy model conversion, history, failure, references and persistence passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

int run_model_prefab_override_tests(const std::filesystem::path& root) {
    try {
        using namespace sentwin::assets;
        Log::init(root / "Logs", "SenTwinModelPrefabOverrideTests");
        PlacementTarget target;
        auto& scene = target.scene;
        const auto project = sentwin::core::ProjectContext::legacy_development(root, "Override fixture", "test-overrides");
        scene.set_project_context(project);
        scene.initialize_asset_manager();
        scene.initialize_asset_registry();
        const auto meta_path = project.assets_root / "Parts.gltf.meta";
        ModelSourceMeta meta;
        check(load_model_source_meta(meta_path, meta), "Cannot read imported model sidecar");
        const auto* row = scene.asset_manager().persistent_artifact_registry().find_model_prefab(meta.model_prefab_uuid);
        check(row != nullptr, "Generated Model Prefab missing");
        const auto artifact_path = project.artifact_root() / row->relative_path;
        const auto source_hash = calculate_model_file_hash(artifact_path);
        const auto meta_hash = calculate_model_file_hash(meta_path);
        check(!source_hash.empty() && !meta_hash.empty(), "Could not fingerprint published source");
        EditorCommandStack stack;
        EditorEditSession edit;
        EditorCommandContext context{"test-overrides", "override-fixture", 1, &target};
        const auto scope = context.command_scope();
        stack.set_scope(scope);
        HierarchyController hierarchy;
        const auto generation = scene.asset_manager().artifact_registry_generation();
        const auto drop = [&](float x) {
            const auto value = hierarchy.place_model_prefab(scene, stack, context, meta.model_artifact_uuid,
                "Parts", {{}, scene.game_objects().size()}, glm::vec3{x, 0, 0}, generation);
            check(value.success, value.error);
            return target.selection.primary_id();
        };
        const auto a = drop(3);
        const auto b = drop(8);
        const auto find_part = [&](const GameObjectId& instance) {
            const auto* source = scene.game_object(scene.game_object(instance)->children().at(0));
            const auto* pivot = scene.game_object(source->children().at(0));
            return pivot->children().at(0);
        };
        const auto part_a = find_part(a);
        const auto part_b = find_part(b);
        const auto transform = [&](const GameObjectId& id) {
            return scene.game_object(id)->component<TransformComponent>()->local_transform();
        };
        const auto original = transform(part_a);
        const auto renderer = [&] { return scene.game_object(part_a)->component<MeshRendererComponent>(); };
        const auto& asset_registry = scene.asset_manager().asset_registry();
        const auto* material = asset_registry.find_by_path("Override.mat");
        const auto* mapped = asset_registry.find_by_path("Mapped.mat");
        check(material && mapped, "Fixture materials are absent");
        const auto material_uuid = material->handle.uuid;
        const auto mapped_uuid = mapped->handle.uuid;
        const auto slots = renderer()->embedded_model()->slots;
        const auto mapped_slot = std::ranges::find(slots, AssetHandle{mapped_uuid}, &EmbeddedModelSlot::material);
        const auto edited_slot = mapped_slot != slots.end() ? mapped_slot->slot_id : std::string{};
        check(slots.size() == 2 && !edited_slot.empty(), "Fixture lost the authored Project material mapping");
        const auto resource = [&] {
            return InspectorResourceTarget{scope, part_a, InspectorResourceKind::Material, edited_slot,
                renderer()->embedded_request_generation(), scene.asset_manager().artifact_registry_generation()};
        };
        const auto displayed = [&](const GameObjectId& id) {
            return InspectorResourceController::read_embedded_materials(scene, id);
        };
        const auto show_slot = [&](const GameObjectId& id) {
            const auto rows = displayed(id);
            return *std::ranges::find(rows, edited_slot, &ModelMaterialSlotDisplay::id);
        };
        check(show_slot(part_a).effective_uuid == mapped_uuid, "Mapped source was not inherited before editing");
        const auto history_before = stack.undo_count();
        check(stack.execute(std::make_unique<RenameGameObjectCommand>(
            context.scene_id, part_a, scene.game_object(part_a)->name(), "Authored name"), context).success &&
            InspectorObjectController::set_active(scene, stack, edit, context, {scope, part_a}, false, true).command.success,
            "Name or own Active command failed");
        const InspectorTransformTarget drag{scope, part_a};
        const auto operation = TransformCommandOperation::Rotation;
        auto rotated = original;
        rotated.rotation = glm::angleAxis(.55f, glm::vec3(0, 1, 0));
        const auto preview_rotation = [&] {
            check(InspectorEditController::begin(scene, stack, edit, context, drag, EditorEditSource::Inspector, operation).command.success &&
                InspectorEditController::preview(scene, edit, context, drag, EditorEditSource::Inspector, operation, 0, rotated).success,
                "Could not preview Rotation through EditSession");
        };
        preview_rotation();
        check(InspectorEditController::reconcile(&scene, stack, edit, context, part_a, true, false, true, false, false).success &&
            equal_transform_snapshot(transform(part_a), original) && stack.undo_count() == history_before + 2,
            "Escape did not restore Rotation with unchanged history");
        preview_rotation();
        check(InspectorEditController::finish_active(&scene, stack, edit, context).command.success &&
            stack.undo_count() == history_before + 3 && equal_transform_snapshot(transform(part_a), rotated),
            "Rotation drag was not one operation");
        check(InspectorResourceController::choose(scene, stack, edit, context, resource(), material_uuid, true).command.success &&
            stack.undo_count() == history_before + 4 && show_slot(part_a).uuid == material_uuid &&
            show_slot(part_b).effective_uuid == mapped_uuid && show_slot(part_b).uuid.empty() &&
            renderer()->embedded_model()->material_overrides.size() == 1,
            "Stable slot override affected another slot or instance");
        check(scene.game_object(part_b)->active() && scene.game_object(part_b)->name() != "Authored name" &&
            equal_transform_snapshot(transform(part_b), original), "Authoring A changed B");
        check(stack.undo(context).success && show_slot(part_a).effective_uuid == mapped_uuid &&
            stack.redo(context).success && show_slot(part_a).effective_uuid == material_uuid,
            "Material Undo/Redo did not restore inherited/mapped state");
        const auto stale = resource();
        auto expired = stale;
        ++expired.renderer_generation;
        check(!InspectorResourceController::choose(scene, stack, edit, context, expired, mapped_uuid, true).command.success,
            "A replaced renderer accepted the previous picker");
        expired = stale;
        ++expired.artifact_generation;
        check(!InspectorResourceController::choose(scene, stack, edit, context, expired, mapped_uuid, true).command.success,
            "A stale artifact generation accepted a picker");

        const auto find_override = [&](std::string_view property, std::string_view slot = {}) {
            const auto data = read_inspector_prefab(scene, a);
            check(data && data->generated && data->inspectable, "Read-only generated source was not identified");
            const auto row = std::ranges::find_if(data->overrides, [&](const auto& candidate) {
                return candidate.entry.property_id == property && candidate.entry.stable_slot_id == slot;
            });
            return row == data->overrides.end() ? std::optional<PrefabOverrideEntry>{} : row->entry;
        };
        const auto revert = [&](std::string_view property, std::string_view slot = {}) {
            const auto entry = find_override(property, slot);
            check(entry.has_value(), "Override is absent from Inspector");
            const auto count = stack.undo_count();
            const auto result = apply_inspector_prefab(scene, stack, edit, context, scope, a,
                InspectorPrefabAction::RevertField, true, entry);
            check(result.edit.command.success && stack.undo_count() == count + 1, "Revert did not record one command");
        };
        check(find_override("game_object.name") && find_override("game_object.active") &&
            find_override(kPrefabRotationProperty) && !find_override(kPrefabPositionProperty) &&
            !find_override(kPrefabScaleProperty), "Override list mixed root placement and authored fields");
        const auto material_property = prefab_component_override_id(ComponentPropertyId::MeshRendererMaterialReference);
        revert(material_property, edited_slot);
        check(show_slot(part_a).uuid.empty() && show_slot(part_a).effective_uuid == mapped_uuid &&
            stack.undo(context).success && show_slot(part_a).uuid == material_uuid &&
            stack.redo(context).success && show_slot(part_a).uuid.empty() && stack.undo(context).success,
            "Revert/Undo/Redo did not resume Project material inheritance");
        revert(kPrefabRotationProperty);
        check(equal_transform_snapshot(transform(part_a), original) && stack.undo(context).success &&
            equal_transform_snapshot(transform(part_a), rotated), "Rotation revert changed more than Rotation");
        revert("game_object.name");
        check(scene.game_object(part_a)->name() == scene.game_object(part_b)->name() &&
            !scene.game_object(part_a)->active() && stack.undo(context).success,
            "Name revert affected Active or failed Undo");
        revert("game_object.active");
        check(scene.game_object(part_a)->active() && scene.game_object(part_a)->name() == "Authored name" &&
            stack.undo(context).success, "Active revert affected Name or failed Undo");
        auto placement = transform(a);
        placement.position.x += 4;
        placement.rotation = glm::angleAxis(.4f, glm::vec3(0, 0, 1));
        placement.scale *= 2;
        check(stack.execute(std::make_unique<TransformCommand>(context.scene_id, a,
            transform(a), placement, TransformCommandOperation::Reset), context).success, "Root edit failed");
        revert(kPrefabScaleProperty);
        check(transform(a).position == placement.position && transform(a).rotation == placement.rotation &&
            transform(a).scale == glm::vec3(1), "Reverting root Scale reset the placement");
        check(!scene.can_reparent({part_a, {}, 0, true}) && scene.can_reparent({a, {}, 0, true}),
            "Inherited hierarchy escaped reparent protection");
        const auto state = inspect_prefab_overrides(scene, a);
        check(state.has_value(), "Missing Prefab Override State");
        const auto fov = ComponentPropertyId::CameraFieldOfViewDegrees;
        check(build_prefab_apply_plan(scene, scope, *state,
            {scope, state->baseline->root_node_id, prefab_component_override_id(fov)}, true).status == PrefabApplyStatus::ReadOnly,
            "Generated source reached Apply planning");
        PrefabApplyPlan unauthorized{};
        unauthorized.scope = scope; unauthorized.asset_uuid = state->identity.prefab_asset_uuid;
        unauthorized.initiating_instance_root_id = a; unauthorized.node_id = state->baseline->root_node_id;
        unauthorized.property_id = fov;
        check(!submit_prefab_apply_plan(unauthorized, stack, context).success, "Generated source reached Apply submission");
        const auto apply = [&](InspectorPrefabAction action) {
            return apply_inspector_prefab(scene, stack, edit, context, scope, a, action, true).edit.command;
        };
        const auto request_id = renderer()->embedded_request_generation();
        check(apply(InspectorPrefabAction::Unpack).success && !scene.prefab_instance_link(part_a) &&
            show_slot(part_a).uuid == material_uuid && scene.can_reparent({part_a, {}, 0, true}) &&
            stack.undo(context).success && scene.prefab_instance_link(part_a) &&
            stack.redo(context).success && !scene.prefab_instance_link(part_a) &&
            stack.undo(context).success && scene.prefab_instance_link(part_a) &&
            renderer()->embedded_request_generation() == request_id,
            "Unpack Undo/Redo lost identity, material or live renderer");

        // Simulate previous authoring data in a Scene whose slot is no longer present.
        const auto orphan = std::string("retained-slot");
        const auto missing = std::string("740abfba-3201-4340-a52b-8bcc17a9bdad");
        auto missing_target = resource();
        const auto other_slot = std::ranges::find_if(slots, [&](const auto& slot) { return slot.slot_id != edited_slot; });
        missing_target.stable_slot_id = other_slot->slot_id;
        check(InspectorResourceController::bind(scene, stack, edit, context, missing_target, missing, true).command.success,
            "A Missing material could not retain its UUID in a valid slot");
        renderer()->set_embedded_material_override(orphan, missing);
        const auto path = project.assets_root / "OverrideSaved.scene";
        check(scene.save_to_file(path) && scene.load_from_file(path), "Override Scene Save/reopen failed");
        const auto rows = displayed(part_a);
        const auto lost = std::ranges::find(rows, orphan, &ModelMaterialSlotDisplay::id);
        const auto missing_row = std::ranges::find(rows, other_slot->slot_id, &ModelMaterialSlotDisplay::id);
        check(lost != rows.end() && lost->orphan && !lost->bindable && lost->uuid == missing && lost->missing &&
            missing_row != rows.end() && !missing_row->orphan && missing_row->missing && missing_row->uuid == missing &&
            show_slot(part_a).uuid == material_uuid && show_slot(part_b).uuid.empty() &&
            scene.game_object(part_a)->name() == "Authored name" && !scene.game_object(part_a)->active() &&
            equal_transform_snapshot(transform(part_a), rotated) &&
            scene.prefab_instance_link(part_a)->instance_root_id == a && calculate_model_file_hash(artifact_path) == source_hash &&
            calculate_model_file_hash(meta_path) == meta_hash, "Save/reopen lost or rebound a retained override or changed the source");
        stack.clear();
        revert(material_property, orphan);
        check(!renderer()->embedded_model()->material_overrides.contains(orphan) && stack.undo(context).success &&
            renderer()->embedded_model()->material_overrides.at(orphan) == missing &&
            show_slot(part_a).uuid == material_uuid, "Orphan Revert and Undo changed a different slot");
        std::cout << "Generated Model Prefab overrides, cancellation, Revert, Unpack and persistence passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

int run_model_prefab_reimport_tests(const std::filesystem::path& root) {
    try {
        using namespace sentwin::assets;
        namespace fs = std::filesystem;
        Log::init(root / "Logs", "SenTwinModelPrefabReimportTests");
        PlacementTarget target;
        target.revision_enabled = true;
        const auto project = sentwin::core::ProjectContext::legacy_development(root, "Reimport fixture", "test-reimport");
        const auto initialize = [&](Scene& scene) {
            scene.set_project_context(project);
            scene.initialize_asset_manager();
            scene.initialize_asset_registry();
        };
        auto& scene = target.scene;
        initialize(scene);
        ModelSourceMeta old, next;
        check(load_model_source_meta(root / "Baseline.meta", old) &&
            load_model_source_meta(root / "Next.meta", next), "Could not load fixture generations");
        EditorCommandContext context{"test-reimport", "scene", 1, &target};
        const auto scope = context.command_scope();
        EditorCommandStack stack;
        stack.set_scope(scope);
        HierarchyController hierarchy;
        const auto drop = [&](float position) {
            const auto result = hierarchy.place_model_prefab(scene, stack, context, old.model_artifact_uuid, "Parts",
                {{}, scene.game_objects().size()}, glm::vec3(position, 0, 0),
                scene.asset_manager().artifact_registry_generation());
            check(result.success, result.error);
            return target.selection.primary_id();
        };
        const auto a = drop(4);
        const auto b = drop(8);
        const auto by_name = [](const Scene& world, const GameObjectId& root_id, std::string_view name) {
            std::vector<GameObjectId> matches;
            for (const auto& object : world.game_objects()) {
                const auto* link = world.prefab_instance_link(object->id());
                if (link && link->instance_root_id == root_id && object->name() == name)
                    matches.push_back(object->id());
            }
            return matches;
        };
        const auto find = [&](const GameObjectId& instance, std::string_view name) {
            const auto ids = by_name(scene, instance, name);
            check(ids.size() == 1, "Fixture requires one node named " + std::string(name));
            return ids.front();
        };
        const auto mesh_a = find(a, "Bolt A");
        const auto mesh_b = find(b, "Bolt A");
        const auto remove_mesh_b = find(b, "Bolt B");
        const auto carrier_a = find(a, "Empty B");
        const auto carrier_b = find(b, "Empty B");
        const auto original_parent_a = find(a, "Empty A");
        const auto pure = find(a, "Pure Gone");
        const auto authored = find(a, "Authored Gone");
        const auto unmodified = find(b, "Authored Gone");
        const auto referenced = find(b, "Referenced Gone");
        const auto same_a = find(a, "Same Name");
        const auto same_b = find(b, "Same Name");
        const auto suppressed_a = find(a, "Suppressed");
        const auto suppressed_b = find(b, "Suppressed");
        const auto local = [](const Scene& world, const GameObjectId& id) {
            return world.game_object(id)->component<TransformComponent>()->local_transform();
        };
        auto rotated = local(scene, mesh_a);
        rotated.rotation = glm::angleAxis(.8f, glm::vec3(0, 1, 0));
        check(stack.execute(std::make_unique<TransformCommand>(context.scene_id, mesh_a, local(scene, mesh_a),
            rotated, TransformCommandOperation::Rotation), context).success &&
            stack.execute(std::make_unique<AddComponentCommand>(context.project_id, context.scene_id,
                context.scene_generation, mesh_a, ComponentType::BoxCollider), context).success &&
            stack.execute(std::make_unique<SetGameObjectActiveCommand>(context.scene_id, same_a, true, false), context).success,
            "Could not author instance differences");
        const auto* collider = scene.game_object(mesh_a)->component<BoxColliderComponent>();
        const auto material_uuid = scene.asset_manager().asset_registry().find_by_path("Override.mat")->handle.uuid;
        const auto* mesh = scene.embedded_model_renderer(mesh_a);
        const auto slots = mesh->embedded_model()->slots;
        check(slots.size() == 2, "Fixture needs two material slots");
        EditorEditSession edit;
        for (const auto& slot : slots)
            check(InspectorResourceController::choose(scene, stack, edit, context,
                {scope, mesh_a, InspectorResourceKind::Material, slot.slot_id, mesh->embedded_request_generation(),
                    scene.asset_manager().artifact_registry_generation()}, material_uuid, true).command.success,
                "Could not author slot override");
        auto user = scene.make_game_object_snapshot(GameObjectSnapshotKind::Empty, authored);
        const auto user_id = user.id;
        check(hierarchy.create(scene, target.selection, stack, context, std::move(user)).success &&
            scene.game_object(user_id)->parent_id() == authored,
            "Could not add an authored child to a generated node");
        auto& anchor = scene.create_game_object("Reference Owner");
        const auto anchor_id = anchor.id();
        anchor.add_component<TransformComponent>();
        ScriptSnapshot script;
        script.script_asset_uuid = "fixture-script";
        script.script_type_id = "Fixture.ReferenceOwner";
        script.serialized_properties.push_back({"target", referenced});
        check(scene.restore_component(anchor_id, script).success(), "Could not create discoverable reference");
        check(stack.execute(std::make_unique<RemoveComponentCommand>(context.project_id, context.scene_id, context.scene_generation,
            remove_mesh_b, ComponentType::MeshRenderer), context).success &&
            stack.undo(context).success && scene.embedded_model_renderer(remove_mesh_b) &&
            stack.redo(context).success && !scene.embedded_model_renderer(remove_mesh_b),
            "Explicit MeshRenderer removal did not Undo/Redo");
        check(hierarchy.erase(scene, target.selection, stack, context, {suppressed_a}).success &&
            stack.undo(context).success && scene.game_object(suppressed_a) && scene.prefab_instance_link(suppressed_a) &&
            stack.redo(context).success && !scene.game_object(suppressed_a),
            "Explicit template-node deletion did not Undo/Redo its mapping");
        const auto open_after_import = project.assets_root / "BeforeReimport.scene";
        check(scene.save_to_file(open_after_import), "Could not save pre-reimport Scene");
        const auto saved_hash = calculate_model_file_hash(open_after_import);
        const auto earlier_request = scene.embedded_model_renderer(mesh_a)->embedded_request_generation();
        AssetLoadJob load;
        ModelAssetLoadRequest request;
        request.model_uuid = old.model_artifact_uuid;
        request.generated_prefab_uuid = old.model_prefab_uuid;
        const auto* old_asset = scene.asset_manager().persistent_artifact_registry().find_model_prefab(old.model_prefab_uuid);
        check(old_asset != nullptr, "Old generation is not published");
        request.model_artifact_path = project.artifact_root() / old_asset->relative_path;
        check(load.start_model(scene.asset_manager().cpu_asset_cache(), std::move(request)) != nullptr,
            "Could not start exact-version asset load");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!load.result_ready() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        auto result = load.take_result();
        check(result && result->model && result->error.empty(), "Exact-version asset load failed");
        ModelInstanceCreateInfo resources;
        resources.model = result->model;
        resources.materials = result->materials;
        resources.textures = result->textures;
        for (const auto& mesh : result->meshes)
            resources.meshes.emplace(mesh->handle.uuid,
                ModelInstanceMeshBinding{mesh->handle, make_mesh_render_metadata(*mesh), "test-old-generation"});
        const auto* old_resources = scene.publish_embedded_model(resources, old.generation,
            result->embedded_slots, nullptr);
        check(old_resources != nullptr, "Could not hold the original embedded resources");
        const auto history = stack.undo_count();
        PreparedModelPrefabSync prepared;
        check(PrefabInstanceSyncService::prepare_generated_models(scene, prepared).status == PrefabSyncStatus::NoChange,
            "Unpublished candidate affected Scene");

        fs::copy_file(root / "Next.registry", project.artifact_registry_path(), fs::copy_options::overwrite_existing);
        fs::copy_file(root / "Next.meta", model_meta_path(project.assets_root / "Parts.gltf"), fs::copy_options::overwrite_existing);
        std::string error;
        check(scene.asset_manager().apply_model_import_completed(next, &error) &&
            !scene.asset_manager().apply_model_import_completed(old, &error), "Registry did not reject late import completion");
        check(!scene.publish_embedded_model(std::move(resources), old.generation, std::move(result->embedded_slots), &error) &&
            error.find("expired") != std::string::npos, "An old runtime result replaced the held generation");
        const auto* old_a = scene.prefab_instance_link(a)->source_prefab.get();
        auto bad_state = inspect_prefab_overrides(scene, b);
        check(bad_state.has_value(), "Instance B baseline unavailable");
        const auto old_generation = bad_state->generation;
        check(scene.attach_prefab_instance(bad_state->identity, false, {}, old_generation),
            "Could not inject missing instance baseline");
        const auto rejected = PrefabInstanceSyncService::synchronize_generated_models(scene);
        scene.release_unused_embedded_models();
        check(rejected.status == PrefabSyncStatus::InvalidData && !rejected.conflicts.empty() &&
            scene.prefab_instance_link(a)->source_prefab.get() == old_a && scene.game_object(pure) &&
            scene.game_object(mesh_a)->parent_id() == original_parent_a && stack.undo_count() == history &&
            scene.has_embedded_model_resources(*scene.embedded_model_renderer(mesh_a)->embedded_model()),
            "Scene merge failure partially published the first instance");
        // Restore the original B association and its component tombstone.
        check(scene.attach_prefab_instance(bad_state->identity, false, bad_state->baseline, old_generation),
            "Could not remove the baseline fault");
        scene.set_generated_prefab_mesh_removed(remove_mesh_b, true);
        auto ambiguous = bad_state->identity;
        const auto first = std::ranges::find_if(ambiguous.nodes, [&](const auto& row) { return row.game_object_id != b; });
        const auto second = std::ranges::find_if(ambiguous.nodes, [&](const auto& row) {
            return row.game_object_id != b && row.game_object_id != first->game_object_id;
        });
        second->prefab_node_id = first->prefab_node_id;
        check(scene.attach_prefab_instance(ambiguous, false, bad_state->baseline, old_generation),
            "Could not inject ambiguous node mapping");
        const auto ambiguous_result = PrefabInstanceSyncService::synchronize_generated_models(scene);
        check(ambiguous_result.status == PrefabSyncStatus::InvalidData &&
            ambiguous_result.conflicts.front().diagnostic.find("Ambiguous") != std::string::npos &&
            scene.prefab_instance_link(a)->source_prefab.get() == old_a && scene.game_object(pure),
            "An ambiguous Scene mapping partially published a batch");
        check(scene.attach_prefab_instance(bad_state->identity, false, bad_state->baseline, old_generation),
            "Could not remove ambiguous node mapping");
        scene.set_generated_prefab_mesh_removed(remove_mesh_b, true);
        check(PrefabInstanceSyncService::prepare_generated_models(scene, prepared).instances_updated == 2,
            "Could not prepare a valid batch");
        scene.notify_game_object_changed(a);
        check(prepared.commit(scene).status == PrefabSyncStatus::AsyncResultExpired &&
            scene.prefab_instance_link(a)->source_prefab.get() == old_a &&
            scene.embedded_model_renderer(mesh_a)->embedded_request_generation() == earlier_request,
            "Stale plan changed live tree or async generation");
        scene.begin_play_runtime(1, 1);
        check(PrefabInstanceSyncService::prepare_generated_models(scene, prepared).status == PrefabSyncStatus::AsyncResultExpired,
            "Runtime Play accepted a Reimport merge");
        scene.cancel_play_runtime_enter();
        const auto merged = PrefabInstanceSyncService::synchronize_generated_models(scene);
        check(merged.instances_updated == 2 && merged.conflicts.size() >= 3, "Two-instance structural merge did not commit");
        const auto verify = [&](const Scene& world) {
            check(world.game_object(mesh_a)->parent_id() == carrier_a && world.game_object(mesh_b)->parent_id() == carrier_b &&
                world.game_object(carrier_a)->parent_id() == world.game_object(original_parent_a)->parent_id() &&
                world.query_hierarchy_location(carrier_a)->sibling_index == 0 &&
                local(world, a).position.x == 4 && local(world, b).position.x == 8,
                "Source move/reorder changed identity or instance placement");
            check(glm::length(local(world, mesh_a).rotation - rotated.rotation) < 1e-5f &&
                glm::length(local(world, mesh_b).rotation - rotated.rotation) > .1f &&
                local(world, mesh_a).position == local(world, mesh_b).position &&
                local(world, mesh_b).position.y > 5 && world.game_object(mesh_a)->component<BoxColliderComponent>(),
                "Transform inheritance and local authored component did not merge");
            check(!world.game_object(pure) && !world.game_object(unmodified) &&
                world.prefab_instance_link(referenced)->orphan && world.prefab_instance_link(authored)->orphan &&
                world.game_object(user_id)->parent_id() == authored &&
                std::get<GameObjectId>(world.game_object(anchor_id)->component<ScriptComponent>()->serialized_properties()[0].value) == referenced,
                "Source removal discarded an authored node, child, or reference");
            const auto replacement = by_name(world, b, "Same Name");
            check(replacement.size() == 1 && replacement.front() != same_b && !world.game_object(same_b) &&
                world.prefab_instance_link(same_a)->orphan && !world.game_object(same_a)->active(),
                "Same-name deletion and creation was confused with a stable node edit");
            check(!world.game_object(suppressed_a) && world.game_object(suppressed_b) &&
                !world.embedded_model_renderer(remove_mesh_b) && by_name(world, a, "New Pivot").size() == 1,
                "An explicit removal was recreated or a source addition was dropped");
            const auto& binding = *world.embedded_model_renderer(mesh_a)->embedded_model();
            const auto& inherited = *world.embedded_model_renderer(mesh_b)->embedded_model();
            check(binding.generation == next.generation && binding.slots.size() == 1 &&
                binding.material_overrides.size() == 2 && !binding.find_slot(slots[1].slot_id) &&
                binding.material_overrides.at(slots[1].slot_id) == material_uuid &&
                inherited.material_overrides.empty() && inherited.slots.front().material.uuid ==
                    "9a15123d-c47f-565b-b833-7dd35c25e794" &&
                world.embedded_model_renderer(authored)->embedded_model()->generation == old.generation,
                "Stable slot override was lost, guessed, or leaked to B");
        };
        verify(scene);
        scene.release_unused_embedded_models();
        const auto& rendered = scene.extract_render_data().models;
        const auto retained = std::ranges::find(rendered, authored, &ModelRenderProxy::game_object_id);
        check(retained != rendered.end() && retained->runtime_instance == old_resources &&
            !retained->mesh_ranges.empty(), "Conflict display lost its exact retained resources");
        check(scene.game_object(mesh_a)->component<BoxColliderComponent>() == collider &&
            scene.embedded_model_renderer(mesh_a)->embedded_request_generation() != earlier_request &&
            PrefabInstanceSyncService::synchronize_generated_models(scene).status == PrefabSyncStatus::NoChange &&
            stack.undo_count() == history, "Duplicate notification or stale runtime token regressed");
        stack.clear(); // The Editor drops pre-merge snapshots at publication.
        const auto details = read_inspector_prefab(scene, mesh_a);
        const auto override_rotation = std::ranges::find_if(details->overrides, [](const auto& row) {
            return row.entry.property_id == kPrefabRotationProperty;
        });
        check(override_rotation != details->overrides.end() &&
            apply_inspector_prefab(scene, stack, edit, context, scope, mesh_a,
                InspectorPrefabAction::RevertField, true, override_rotation->entry).edit.command.success &&
            glm::length(local(scene, mesh_a).rotation - local(scene, mesh_b).rotation) < 1e-5f &&
            stack.undo(context).success, "Revert did not use the new baseline or preserve Undo");
        const auto unpack = apply_inspector_prefab(scene, stack, edit, context, scope, a, InspectorPrefabAction::Unpack, true);
        check(unpack.edit.command.success && !scene.prefab_instance_link(authored) &&
            stack.undo(context).success && scene.prefab_instance_link(authored)->orphan &&
            !scene.game_object(suppressed_a),
            "Unpack Undo did not preserve conflicts and structural overrides");
        Scene reopened;
        initialize(reopened);
        check(reopened.load_from_file(open_after_import) && reopened.requires_save_migration(),
            "Closed Scene could not rebase from its stored baseline and request normal Save");
        verify(reopened);
        check(!reopened.has_embedded_model_resources(*reopened.embedded_model_renderer(mesh_a)->embedded_model()) &&
            !reopened.has_embedded_model_resources(*reopened.embedded_model_renderer(authored)->embedded_model()) &&
            calculate_model_file_hash(open_after_import) == saved_hash, "Scene read fabricated ready geometry or rewrote disk");
        const auto updated_scene = project.assets_root / "AfterReimport.scene";
        check(scene.save_to_file(updated_scene) && reopened.load_from_file(updated_scene), "Merged Scene did not save/reopen");
        verify(reopened);
        auto readonly = project;
        readonly.runtime_read_only = true;
        reopened.set_project_context(readonly);
        check(PrefabInstanceSyncService::prepare_generated_models(reopened, prepared).status == PrefabSyncStatus::AsyncResultExpired,
            "Read-only Scene accepted Reimport merging");
        std::cout << "Model Prefab Reimport: atomic plan, authored structure, references, artifacts and save/reopen passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

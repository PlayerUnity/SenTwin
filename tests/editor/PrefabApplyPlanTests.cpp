#include "editor/PrefabApplyPlan.h"
#include "editor/PrefabApplyCommand.h"
#include "editor/EditorCommandStack.h"
#include "editor/EditorI18n.h"
#include "editor/EditorTheme.h"
#include "editor/HierarchyController.h"
#include "editor/InspectorPanel.h"
#include "assets/AssetManager.h"
#include "assets/prefab/PrefabAssetSerializer.h"
#include "core/Log.h"
#include "scene/CameraComponent.h"
#include "scene/ModelComponent.h"
#include "scene/PrefabInstantiationService.h"
#include "scene/PrefabInstanceSyncService.h"
#include "scene/Scene.h"
#include "scene/TransformComponent.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>
#include <stdexcept>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#endif

namespace {
namespace fs = std::filesystem;
using namespace sentwin::editor;
using namespace sentwin::scene;
using sentwin::assets::PrefabAssetSerializer;
using Status = PrefabApplyStatus;

void check(bool passed, std::string message) {
    if (!passed) throw std::runtime_error(std::move(message));
}

std::string file_bytes(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    check(file.good(), "read Prefab fixture bytes");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

struct TemporaryProject {
    fs::path root = fs::temp_directory_path() /
        ("sentwin-prefab-plan-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    ~TemporaryProject() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
};

struct Instance {
    PrefabInstanceIdentity identity;
    GameObjectId camera_node;
};

struct Fixture {
    TemporaryProject temporary;
    sentwin::core::ProjectContext project = sentwin::core::ProjectContext::legacy_development(
        temporary.root, "Prefab Apply plan fixture", "prefab-apply-project");
    EditorCommandScope scope{project.project_uuid, "prefab-apply-scene", 7};
    fs::path path = project.assets_root / "Camera rig.prefab";
    PrefabData source;
    std::shared_ptr<const PrefabData> baseline;
    Scene scene;
    Instance origin;
    PrefabApplyTarget target{scope, {"camera-node"},
        prefab_component_override_id(ComponentPropertyId::CameraFieldOfViewDegrees)};

    Fixture() {
        source.asset_uuid = {"camera-rig-prefab"};
        source.root_node_id = {"root-node"};
        ModelSnapshot model;
        model.model_ref = {"template-model"};
        source.nodes = {
            {source.root_node_id, {}, 0, "Same name", true, {TransformSnapshot{}, CameraSnapshot{}, model}},
            {target.node_id, source.root_node_id, 0, "Same name", true,
                {TransformSnapshot{}, CameraSnapshot{43.0f, 0.2f, 500.0f}}}
        };
        save_fixture(source);
        scene.set_project_context(project);
        scene.initialize_asset_manager();
        std::string error;
        check(scene.asset_manager().apply_project_asset_created_or_modified(path, &error), error);
        baseline = std::make_shared<const PrefabData>(source);
        origin = instantiate(scene, baseline, 3);
        camera(origin).set_field_of_view_degrees(65.0f);
    }

    void save_fixture(const PrefabData& data) const {
        std::string error;
        const bool saved = PrefabAssetSerializer::save(data, path, &error);
        check(saved, "create temporary Prefab source: " + error);
    }

    Instance instantiate(Scene& destination, std::shared_ptr<const PrefabData> data, std::uint64_t generation) {
        std::string error;
        auto prepared = PrefabInstantiationService::prepare(*data, {}, destination.game_objects().size(),
            std::nullopt, &error);
        check(prepared.has_value(), "prepare fixture instance: " + error);
        check(restore_subtree(destination, prepared->snapshot, {}, prepared->snapshot.original_sibling_index).success,
            "restore fixture instance");
        check(destination.attach_prefab_instance(prepared->identity, false, std::move(data), generation),
            "attach Prefab fixture link");
        const auto node = std::ranges::find(prepared->identity.nodes, target.node_id,
            &PrefabInstanceNodeLink::prefab_node_id);
        check(node != prepared->identity.nodes.end(), "mapped Camera test node exists");
        return {prepared->identity, node->game_object_id};
    }

    CameraComponent& camera(const Instance& instance) {
        return *scene.game_object(instance.camera_node)->component<CameraComponent>();
    }

    PrefabOverrideState inspect() const {
        auto inspection = inspect_prefab_overrides(scene, origin.identity.instance_root_id);
        check(inspection.has_value(), "inspected Prefab fixture root");
        return std::move(*inspection);
    }

    PrefabApplyPlanResult build(const PrefabOverrideState& inspection, bool editable = true) const {
        return build_prefab_apply_plan(scene, scope, inspection, target, editable);
    }
};

const PrefabApplyImpact& impact_for(const PrefabApplyPlan& plan, const Instance& instance) {
    const auto impact = std::ranges::find(plan.current_scene_impact, instance.identity.instance_root_id,
        &PrefabApplyImpact::instance_root_id);
    check(impact != plan.current_scene_impact.end() && impact->instance_node_id == instance.camera_node,
        "impact identifies the instance root and mapped Camera node");
    return *impact;
}

void require_rejected(const PrefabApplyPlanResult& result, Status status, std::string_view reason) {
    check(result.status == status && !result.plan && result.diagnostic.find(reason) != std::string::npos,
        "expected Apply plan rejection mentioning '" + std::string(reason) + "': " + result.diagnostic);
}

void plan_and_impact_case() {
    Fixture f;
    const auto follower = f.instantiate(f.scene, f.baseline, 1);
    f.camera(follower).set_near_plane(0.35f);
    const auto override = f.instantiate(f.scene, f.baseline, 2);
    f.camera(override).set_field_of_view_degrees(75.0f);
    const auto same_value = f.instantiate(f.scene, f.baseline, 3);
    f.camera(same_value).set_field_of_view_degrees(65.0f);
    auto unrelated = f.source;
    unrelated.asset_uuid = {"another-camera-rig"};
    f.instantiate(f.scene, std::make_shared<const PrefabData>(unrelated), 3);
    Scene closed_scene;
    closed_scene.initialize_asset_manager();
    const auto elsewhere = f.instantiate(closed_scene, f.baseline, 3);

    const auto text = file_bytes(f.path);
    const auto timestamp = fs::last_write_time(f.path);
    const auto generation = f.scene.content_generation();
    const auto registry_generation = f.scene.asset_manager().asset_registry().generation();
    const auto inspection = f.inspect();
    check(std::ranges::any_of(inspection.entries, [&](const auto& row) {
        return row.node_id == f.target.node_id && row.property_id == f.target.property_id;
    }), "the chosen FOV comes from the real Overrides list");
    const auto result = f.build(inspection);
    check(result.status == Status::Ready && result.plan, "build Camera Apply plan: " + result.diagnostic);
    const auto& plan = *result.plan;
    check(plan.scope == f.scope && plan.asset_uuid == f.source.asset_uuid && plan.node_id == f.target.node_id &&
        plan.property_id == ComponentPropertyId::CameraFieldOfViewDegrees &&
        plan.initiating_instance_root_id == f.origin.identity.instance_root_id && plan.source_generation == 3 &&
        plan.template_old_value == 43.0f && plan.proposed_value == 65.0f,
        "plan addresses the source by Asset UUID, PrefabNodeId and stable PropertyId");
    PrefabData decoded;
    check(PrefabAssetSerializer::deserialize_from_utf8(plan.source_baseline_utf8, decoded) &&
        decoded.asset_uuid == plan.asset_uuid && std::get<CameraSnapshot>(decoded.nodes[1].components[1]).field_of_view_degrees == 43.0f,
        "plan keeps a readable snapshot of the complete source baseline");
    check(plan.current_scene_impact.size() == 4, "impact is limited to same-source instances in the open Scene");
    const auto inherited = impact_for(plan, follower);
    const auto kept = impact_for(plan, override);
    const auto initiating = impact_for(plan, f.origin);
    const auto already_equal = impact_for(plan, same_value);
    check(inherited.kind == PrefabApplyImpactKind::Inherits && inherited.current_value == 43.0f &&
        inherited.predicted_value == 65.0f && kept.kind == PrefabApplyImpactKind::KeepsOverride &&
        kept.current_value == 75.0f && kept.predicted_value == 75.0f,
        "plan predicts followers and preserves a different local value");
    check(initiating.kind == PrefabApplyImpactKind::Inherits && initiating.current_value == 65.0f &&
        already_equal.kind == PrefabApplyImpactKind::Inherits && already_equal.current_value == 65.0f,
        "the initiator and matching local value would no longer differ from the new baseline");
    check(file_bytes(f.path) == text && fs::last_write_time(f.path) == timestamp &&
        f.scene.content_generation() == generation && f.scene.asset_manager().asset_registry().generation() == registry_generation &&
        f.camera(follower).field_of_view_degrees() == 43.0f && f.camera(follower).near_plane() == 0.35f &&
        f.scene.prefab_instance_link(f.origin.identity.instance_root_id)->source_prefab == f.baseline &&
        closed_scene.game_object(elsewhere.camera_node)->component<CameraComponent>()->field_of_view_degrees() == 43.0f,
        "planning does not change the source, registry, Scene or instance baseline");

    // Compare the forecast with existing sync on a separate fixture Scene.
    Scene prediction_check;
    prediction_check.initialize_asset_manager();
    const Instance* fixtures[] = {&f.origin, &follower, &override, &same_value};
    for (const auto* instance : fixtures) {
        const auto snapshot = capture_subtree(f.scene, instance->identity.instance_root_id);
        check(snapshot && restore_subtree(prediction_check, *snapshot, {}, prediction_check.game_objects().size()).success &&
            prediction_check.attach_prefab_instance(instance->identity, false, f.baseline, 3),
            "copy fixture instance for independent sync");
    }
    const auto camera_node = std::ranges::find(decoded.nodes, plan.node_id, &PrefabNodeData::id);
    std::get<CameraSnapshot>(camera_node->components[1]).field_of_view_degrees = plan.proposed_value;
    const auto synced = PrefabInstanceSyncService::synchronize(prediction_check, decoded, 4);
    check(synced.success() && synced.instances_updated == 4, "sync the prospective template in memory");
    for (const auto& impact : plan.current_scene_impact) {
        const auto* object = prediction_check.game_object(impact.instance_node_id);
        check(object && object->component<CameraComponent>()->field_of_view_degrees() == impact.predicted_value,
            "predicted field value agrees with existing Prefab sync");
    }

    const auto moved = f.project.assets_root / "Moved Camera rig.prefab";
    fs::rename(f.path, moved);
    check(f.scene.asset_manager().apply_project_asset_moved(f.path, moved), "update fixture registry after source move");
    const auto renamed = f.build(inspection);
    check(renamed.plan && renamed.plan->source_baseline_utf8 == plan.source_baseline_utf8,
        "moving the source preserves plan identity and its baseline");
}

void stale_baseline_case() {
    Fixture f;
    const auto inspection = f.inspect();
    auto changed_source = f.source;
    changed_source.nodes.front().name = "Edited in another session";
    f.save_fixture(changed_source);
    require_rejected(f.build(inspection), Status::StaleBaseline, "differs from the inspected instance baseline");
    f.save_fixture(f.source);
    check(f.scene.attach_prefab_instance(f.origin.identity, false, f.baseline, 4), "simulate source refresh");
    require_rejected(f.build(inspection), Status::StaleBaseline, "baseline has changed");

    const auto peer = f.instantiate(f.scene, f.baseline, 1);
    check(f.scene.attach_prefab_instance(peer.identity, false, std::make_shared<const PrefabData>(changed_source), 1),
        "simulate an out-of-date peer baseline");
    require_rejected(f.build(f.inspect()), Status::StaleBaseline, peer.identity.instance_root_id.value());
}

void unsupported_and_unavailable_cases() {
    Fixture f;
    auto* root = f.scene.game_object(f.origin.identity.instance_root_id);
    root->component<TransformComponent>()->local_transform().position.x = 2.0f;
    root->component<ModelComponent>()->set_model_ref({"instance-model"});
    const auto inspection = f.inspect();
    const auto select_root_override = [&](const std::string& property, Status expected, std::string_view diagnostic) {
        const auto row = std::ranges::find(inspection.entries, property, &PrefabOverrideEntry::property_id);
        check(row != inspection.entries.end() && row->node_id == f.source.root_node_id, "unsupported field is a real Overrides row");
        const PrefabApplyTarget selected{f.scope, row->node_id, row->property_id};
        require_rejected(build_prefab_apply_plan(f.scene, f.scope, inspection, selected, true), expected, diagnostic);
    };
    select_root_override("transform.local", Status::UnsupportedProperty, "Scene placement");
    select_root_override(prefab_component_override_id(ComponentPropertyId::ModelReference),
        Status::UnsafeReference, "Reference overrides");
    require_rejected(f.build(inspection, false), Status::ReadOnly, "editable Project and Scene");
    auto other_scope = f.scope;
    ++other_scope.scene_generation;
    require_rejected(build_prefab_apply_plan(f.scene, other_scope, inspection, f.target, true),
        Status::ScopeExpired, "Scene Scope");
    auto wrong_node = f.target;
    wrong_node.node_id = {"unmapped-camera"};
    require_rejected(build_prefab_apply_plan(f.scene, f.scope, inspection, wrong_node, true),
        Status::FieldMismatch, "PrefabNodeId");
    f.camera(f.origin).set_field_of_view_degrees(43.0f);
    require_rejected(f.build(inspection), Status::NoOverride, "not a current override");
    f.camera(f.origin).set_field_of_view_degrees(65.0f);
    check(f.scene.remove_component(f.origin.camera_node, ComponentType::Camera).success(), "remove mapped Camera in fixture");
    require_rejected(f.build(inspection), Status::FieldMismatch, "both contain the Camera field");
    check(f.scene.restore_component(f.origin.camera_node, CameraSnapshot{65.0f, 0.2f, 500.0f}).success(),
        "restore fixture Camera");

    constexpr auto write_bits = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
    const auto original_permissions = fs::status(f.path).permissions();
    fs::permissions(f.path, write_bits, fs::perm_options::remove);
    const auto readonly_result = f.build(inspection);
    fs::permissions(f.path, original_permissions);
    require_rejected(readonly_result, Status::ReadOnly, "file or its parent directory is read-only");
    auto document = nlohmann::json::parse(file_bytes(f.path));
    document["asset_uuid"] = "wrong-prefab";
    std::ofstream(f.path, std::ios::binary | std::ios::trunc) << document;
    require_rejected(f.build(inspection), Status::InvalidSource, "differs from the registry identity");
    fs::remove(f.path);
    require_rejected(f.build(inspection), Status::SourceMissing, "registered .prefab file is missing");
}

void unsupported_structure_case() {
    Fixture f;
    const auto inspection = f.inspect();
    const auto nested = f.instantiate(f.scene, f.baseline, 3);
    check(f.scene.set_game_object_parent(nested.identity.instance_root_id, f.origin.identity.instance_root_id),
        "make a nested Prefab fixture");
    require_rejected(f.build(inspection), Status::UnsupportedStructure, "nested Prefabs");
    check(f.scene.set_game_object_parent(nested.identity.instance_root_id, {}), "unnest fixture");

    auto document = nlohmann::json::parse(file_bytes(f.path));
    document["variant_of"] = "unsupported-parent-prefab";
    std::ofstream(f.path, std::ios::binary | std::ios::trunc) << document;
    require_rejected(f.build(inspection), Status::InvalidSource, "plain version-1 Prefab");
    document.erase("variant_of");
    document["nodes"][1]["nested_prefab_uuid"] = "unsupported-nested-prefab";
    std::ofstream(f.path, std::ios::binary | std::ios::trunc) << document;
    require_rejected(f.build(inspection), Status::InvalidSource, "plain version-1 Prefab");
    document["nodes"][1].erase("nested_prefab_uuid");
    document["nodes"][1]["components"].push_back({
        {"type", "Script"}, {"version", 1}, {"script_asset_uuid", ""}, {"script_type_id", ""},
        {"enabled", true}, {"properties", nlohmann::json::array({
            {{"id", "target"}, {"type", "game_object_id"}, {"value", "external-scene-object"}}
        })}
    });
    std::ofstream(f.path, std::ios::binary | std::ios::trunc) << document;
    require_rejected(f.build(inspection), Status::InvalidSource, "contains a Scene GameObjectId");
}

struct ApplyResolver : IPrefabApplyCommandResolver {
    explicit ApplyResolver(Scene& value) : scene(value) {}
    Scene& scene;
    SceneRevisionState revision;
    bool fail_write = false, fail_sync = false, fail_revision = false;
    bool fail_revision_restore = false;
    int publications = 0;
    std::optional<std::string> external_before_publish;

    Scene* prefab_apply_scene() override { return &scene; }
    bool supports_scene_revision() const override { return true; }
    std::uint64_t current_scene_revision_state_id() const override { return revision.current_state_id(); }
    std::uint64_t record_scene_command_mutation() override {
        return fail_revision ? 0 : revision.record_command_mutation();
    }
    bool restore_scene_command_state(std::uint64_t state) override {
        if (fail_revision_restore) return false;
        revision.restore_state(state);
        return true;
    }
    std::optional<SceneRevisionState::Snapshot> capture_scene_revision_checkpoint() const override {
        return revision.snapshot();
    }
    void restore_scene_revision_checkpoint(const SceneRevisionState::Snapshot& checkpoint) noexcept override {
        revision.restore_snapshot(checkpoint);
    }
    bool publish_prefab_apply_source(const fs::path& path, std::string_view expected,
        std::string_view replacement, std::string& error) override {
        ++publications;
        if (fail_write) { error = "injected source write failure"; return false; }
        if (external_before_publish)
            std::ofstream(path, std::ios::binary | std::ios::trunc) << *external_before_publish;
        return IPrefabApplyCommandResolver::publish_prefab_apply_source(path, expected, replacement, error);
    }
    bool prepare_prefab_apply_sync(Scene& value, std::string_view expected,
        std::shared_ptr<const PrefabData> next, std::span<const PrefabCameraChange> changes,
        PreparedPrefabCameraSync& prepared, std::string& error) override {
        if (fail_sync) {
            std::vector<PrefabCameraChange> fault(changes.begin(), changes.end());
            fault.back().expected_fov = -100;
            return IPrefabApplyCommandResolver::prepare_prefab_apply_sync(value, expected,
                std::move(next), fault, prepared, error);
        }
        return IPrefabApplyCommandResolver::prepare_prefab_apply_sync(value, expected, std::move(next), changes, prepared, error);
    }
};

void write_failure_cases() {
    Fixture f;
    const auto peer = f.instantiate(f.scene, f.baseline, 1);
    const auto other = f.instantiate(f.scene, f.baseline, 2);
    f.camera(other).set_field_of_view_degrees(76.0f);
    const auto result = f.build(f.inspect());
    check(result.plan.has_value(), result.diagnostic);
    const auto& plan = *result.plan;
    EditorCommandStack history;
    history.set_scope(f.scope);
    ApplyResolver resolver(f.scene);
    EditorCommandContext context{f.scope.project_uuid, f.scope.scene_identity, f.scope.scene_generation, &resolver};
    const auto before = file_bytes(f.path);
    const auto content = f.scene.content_generation();
    const auto unchanged = [&] {
        return f.scene.content_generation() == content && f.camera(f.origin).field_of_view_degrees() == 65 &&
            f.camera(peer).field_of_view_degrees() == 43 && f.camera(other).field_of_view_degrees() == 76 &&
            f.scene.prefab_instance_link(peer.identity.instance_root_id)->source_prefab == f.baseline &&
            !history.can_undo() && !history.can_redo() && !resolver.revision.is_modified() &&
            resolver.revision.mutation_generation() == 0;
    };
    const auto attempt = [&](std::string_view diagnostic, std::string_view expected_bytes) {
        const auto applied = submit_prefab_apply_plan(plan, history, context);
        check(!applied.success && applied.error.find(diagnostic) != std::string::npos &&
            file_bytes(f.path) == expected_bytes && unchanged(), "rejected Apply must retain both domains and history: " + applied.error);
    };
    resolver.fail_write = true;
    attempt("injected source write failure", before);
    resolver.fail_write = false;
    resolver.fail_sync = true;
    attempt("Camera value", before);
    check(resolver.publications == 1, "sync failure after validating prior instances precedes any publication");
    resolver.fail_sync = false;
    resolver.fail_revision = true;
    attempt("Revision", before);
    check(resolver.publications == 1, "history reservation failure precedes publication");
    resolver.fail_revision = false;
    history.set_history_capacity(0);
    attempt("Undo", before);
    history.set_history_capacity(32);

    const auto permissions = fs::status(f.path).permissions();
    fs::permissions(f.path, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write,
        fs::perm_options::remove);
    const auto denied = submit_prefab_apply_plan(plan, history, context);
    fs::permissions(f.path, permissions);
    check(!denied.success && denied.error.find("read-only") != std::string::npos &&
        file_bytes(f.path) == before && unchanged(), "read-only source leaves both domains intact");

    const auto external = before + "\n";
    std::ofstream(f.path, std::ios::binary | std::ios::trunc) << external;
    attempt("changed", external);
    std::ofstream(f.path, std::ios::binary | std::ios::trunc) << before;
#ifdef _WIN32
    // Exercise a real source write failure after all Scene slots are prepared.
    const HANDLE locked = CreateFileW(f.path.c_str(), GENERIC_READ, FILE_SHARE_READ,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    check(locked != INVALID_HANDLE_VALUE, "open read lock on the temporary source");
    const auto locked_result = submit_prefab_apply_plan(plan, history, context);
    CloseHandle(locked);
    check(!locked_result.success && locked_result.error.find("guarded writing") != std::string::npos &&
        file_bytes(f.path) == before && unchanged(), "sharing violation leaves both domains and history intact: " + locked_result.error);
#endif
    resolver.external_before_publish = external;
    attempt("changed", external);
    resolver.external_before_publish.reset();
    std::ofstream(f.path, std::ios::binary | std::ios::trunc) << before;
    ++context.scene_generation;
    attempt("Scope", before);
}

void apply_replay_and_reopen_case() {
    Fixture f;
    const auto b = f.instantiate(f.scene, f.baseline, 1);
    const auto c = f.instantiate(f.scene, f.baseline, 2);
    auto* const a_node = f.scene.game_object(f.origin.camera_node);
    auto* const b_node = f.scene.game_object(b.camera_node);
    auto* const c_node = f.scene.game_object(c.camera_node);
    f.camera(f.origin).set_near_plane(0.3f);
    f.camera(c).set_field_of_view_degrees(78.0f);
    a_node->set_name("Local camera name");
    a_node->component<TransformComponent>()->local_transform().position.x = 12.0f;
    b_node->component<TransformComponent>()->local_transform().position.x = 9.0f;

    const auto initialize_scene = [&](Scene& scene) {
        scene.set_project_context(f.project);
        scene.initialize_asset_manager();
        check(scene.asset_manager().apply_project_asset_created_or_modified(f.path), "register source in fixture Scene");
    };
    const auto closed_path = f.temporary.root / "Closed.scene";
    GameObjectId closed_follower, closed_override;
    {
        Scene closed;
        initialize_scene(closed);
        closed_follower = f.instantiate(closed, f.baseline, 1).camera_node;
        closed_override = f.instantiate(closed, f.baseline, 2).camera_node;
        closed.game_object(closed_override)->component<CameraComponent>()->set_field_of_view_degrees(72.0f);
        closed.game_object(closed_follower)->component<TransformComponent>()->local_transform().position.x = 17.0f;
        check(closed.save_to_file(closed_path), "save unopened Scene fixture before Apply");
    }
    const auto old_scene_bytes = file_bytes(closed_path);
    const auto planned = f.build(f.inspect());
    check(planned.plan && PrefabAssetSerializer::supports_apply_transaction(f.path), "the fixture volume supports transactional Prefab writes");
    const auto& plan = *planned.plan;
    auto stale_impact = plan;
    stale_impact.current_scene_impact.front().current_value += 0.1f;
    EditorCommandStack history;
    history.set_scope(f.scope);
    ApplyResolver resolver(f.scene);
    EditorCommandContext context{f.scope.project_uuid, f.scope.scene_identity, f.scope.scene_generation, &resolver};
    const auto before = file_bytes(f.path);
    check(!submit_prefab_apply_plan(stale_impact, history, context).success &&
        resolver.publications == 0 && !history.can_undo(), "stale impact cannot enter undo history");
    const auto outcome = submit_prefab_apply_plan(plan, history, context);
    check(outcome.changed() && history.undo_count() == 1 && resolver.revision.is_modified(), "submit one dirty Apply: " + outcome.error);
    const auto after = file_bytes(f.path);
    PrefabData written;
    check(after != before && PrefabAssetSerializer::load(f.path, written) && written.asset_uuid == f.source.asset_uuid &&
        written.nodes[1].id == plan.node_id && std::get<CameraSnapshot>(written.nodes[1].components[1]).field_of_view_degrees == 65 &&
        std::get<CameraSnapshot>(written.nodes[1].components[1]).near_plane == 0.2f, "write exactly Camera FOV to source");
    const auto current_values = [&](float follower) {
        return f.scene.game_object(f.origin.camera_node) == a_node && f.scene.game_object(b.camera_node) == b_node &&
            f.scene.game_object(c.camera_node) == c_node && f.camera(f.origin).field_of_view_degrees() == 65 &&
            f.camera(b).field_of_view_degrees() == follower && f.camera(c).field_of_view_degrees() == 78 &&
            a_node->name() == "Local camera name" && f.camera(f.origin).near_plane() == 0.3f &&
            a_node->component<TransformComponent>()->local_transform().position.x == 12.0f &&
            b_node->component<TransformComponent>()->local_transform().position.x == 9.0f;
    };
    const auto fov_overridden = [&] {
        return std::ranges::any_of(f.inspect().entries, [&](const auto& row) {
            return row.node_id == plan.node_id && row.property_id == f.target.property_id;
        });
    };
    check(current_values(65) && !fov_overridden(), "A's override clears, B inherits, C keeps its own value");
    const auto watched = PrefabInstanceSyncService::synchronize(f.scene, written,
        PrefabInstanceSyncService::next_source_generation(f.scene, written.asset_uuid));
    check(watched.status == PrefabSyncStatus::NoChange && current_values(65),
        "the watcher observing our source commit cannot replay a broad Prefab merge");

    const auto saved_path = f.temporary.root / "Current.scene";
    check(f.scene.save_to_file(saved_path), "save the current Scene through normal save");
    resolver.revision.mark_saved();
    {
        Scene reopened;
        initialize_scene(reopened);
        check(reopened.load_from_file(saved_path), "reload the saved Apply Scene");
        const auto root = inspect_prefab_overrides(reopened, f.origin.identity.instance_root_id);
        check(root && !std::ranges::any_of(root->entries, [&](const auto& row) {
                return row.node_id == plan.node_id && row.property_id == f.target.property_id;
            }) && reopened.game_object(b.camera_node)->component<CameraComponent>()->field_of_view_degrees() == 65 &&
            reopened.game_object(c.camera_node)->component<CameraComponent>()->field_of_view_degrees() == 78,
            "saved current Scene preserves the post-Apply instances and baseline");
    }
    {
        Scene reopened_closed;
        initialize_scene(reopened_closed);
        check(file_bytes(closed_path) == old_scene_bytes && reopened_closed.load_from_file(closed_path) &&
            reopened_closed.game_object(closed_follower)->component<CameraComponent>()->field_of_view_degrees() == 65 &&
            reopened_closed.game_object(closed_override)->component<CameraComponent>()->field_of_view_degrees() == 72 &&
            reopened_closed.game_object(closed_follower)->component<TransformComponent>()->local_transform().position.x == 17.0f &&
            file_bytes(closed_path) == old_scene_bytes, "closed Scene resolves the newer template at load without a disk rewrite");
    }
    resolver.fail_revision_restore = true;
    check(!history.undo(context).success && current_values(65) && file_bytes(f.path) == after &&
        history.undo_count() == 1 && !history.can_redo() && !resolver.revision.is_modified(),
        "Undo revision failure leaves both domains intact");
    resolver.fail_revision_restore = false;
    auto external = after + " ";
    std::ofstream(f.path, std::ios::binary | std::ios::trunc) << external;
    check(!history.undo(context).success && current_values(65) && file_bytes(f.path) == external &&
        history.undo_count() == 1 && !history.can_redo() && !resolver.revision.is_modified(),
        "Undo refuses an external source edit without moving history");
    std::ofstream(f.path, std::ios::binary | std::ios::trunc) << after;
    check(history.undo(context).changed() && current_values(43) && fov_overridden() &&
        file_bytes(f.path) == before && history.redo_count() == 1 && resolver.revision.is_modified(),
        "Undo restores exact prior file and prior instance state");
    check(!submit_prefab_apply_plan(plan, history, context).success && history.redo_count() == 1,
        "old plans expire across Apply and Undo even when bytes are restored");
    external = before + " ";
    std::ofstream(f.path, std::ios::binary | std::ios::trunc) << external;
    check(!history.redo(context).success && current_values(43) && file_bytes(f.path) == external &&
        history.redo_count() == 1 && !history.can_undo(), "Redo also refuses external source changes");
    std::ofstream(f.path, std::ios::binary | std::ios::trunc) << before;
    check(history.redo(context).changed() && current_values(65) && !fov_overridden() &&
        file_bytes(f.path) == after && !resolver.revision.is_modified() && file_bytes(closed_path) == old_scene_bytes,
        "Redo restores the same source bytes, instance state and saved Revision");
}

void inspector_apply_case() {
    Fixture f;
    f.instantiate(f.scene, f.baseline, 1);
    const auto independent = f.instantiate(f.scene, f.baseline, 2);
    f.camera(independent).set_field_of_view_degrees(79.0f);
    ApplyResolver resolver(f.scene);
    EditorSelection selection;
    const auto root = f.origin.identity.instance_root_id;
    selection.select(root);
    HierarchyController hierarchy;
    EditorCommandStack history;
    history.set_scope(f.scope);
    EditorEditSession edit;
    EditorCommandContext context{f.scope.project_uuid, f.scope.scene_identity, f.scope.scene_generation, &resolver};
    InspectorPanel panel;
    InspectorPanelResult result;
    const std::unique_ptr<ImGuiContext, decltype(&ImGui::DestroyContext)> imgui(ImGui::CreateContext(), ImGui::DestroyContext);
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {820, 980};
    io.DeltaTime = 1.0f / 60.0f;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ImGui::GetPlatformIO().Renderer_TextureMaxWidth = 4096;
    ImGui::GetPlatformIO().Renderer_TextureMaxHeight = 4096;
    io.Fonts->AddFontDefault();
    EditorTheme::apply(1);
    i18n::set_locale(i18n::Locale::English);
    bool authoring = true;
    std::string shown;
    const auto draw = [&] {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({580, 950});
        InspectorPanelFrame frame{&f.scene, selection, hierarchy, history, edit, context, authoring, false, {}};
        ImGui::LogToBuffer();
        panel.draw(frame, result);
        shown = GImGui->LogBuffer.c_str();
        ImGui::LogFinish();
        ImGui::Render();
    };
    draw();
    draw();
    const auto window = ImGui::FindWindowByName(i18n::window("Inspector"))->ID;
    const auto click = [&](ImGuiID id, bool disabled = false) {
        for (int y = 26; y < 680; y += 4) {
            io.AddMousePosEvent(44, static_cast<float>(y));
            draw();
            if (GImGui->HoveredId != id) continue;
            check(GImGui->HoveredIdIsDisabled == disabled, "Prefab Apply button has the expected enabled state");
            io.AddMouseButtonEvent(0, true);
            draw();
            io.AddMouseButtonEvent(0, false);
            draw();
            return;
        }
        throw std::runtime_error("Prefab Apply button not reachable on the Inspector: " + shown);
    };
    const auto before = file_bytes(f.path);
    const auto row = ImHashStr(f.target.node_id.value.c_str(), 0, window);
    const auto preview = ImHashStr("Preview Apply", 0, row);
    const auto disabled_preview = ImHashStr("Preview Apply", 0, window);
    const auto confirm = ImHashStr("Apply to Prefab", 0, window);
    const auto contains = [&](std::string_view value) { return shown.find(value) != std::string::npos; };
    check(contains("Camera rig.prefab") && contains("Camera Field of View") &&
        contains("Template baseline 43.00") && contains("Instance value 65.00") &&
        contains("Revert Prefab Overrides") && contains("Unpack Prefab"),
        "the override shows field, both values, source .prefab, and distinct Revert and Unpack labels");

    const auto unlinked = f.scene.create_game_object("Unlinked fixture").id();
    selection.select(unlinked);
    draw();
    check(!contains("Preview Apply"), "unlinked objects do not expose Apply");
    selection.select(root);
    selection.select(unlinked, true);
    draw();
    check(contains("Select a single Prefab instance root"), "multiselect explains why Apply is disabled");
    click(disabled_preview, true);
    check(!result.prefab_apply, "multiselect cannot generate an Apply request");
    selection.select(root);
    authoring = false;
    draw();
    check(contains("Exit Play Mode"), "Play explains why Apply is blocked");
    click(disabled_preview, true);
    authoring = true;
    history.set_accepting_commands(false);
    draw();
    check(contains("this Scene is read-only"), "read-only command scope explains why Apply is blocked");
    click(preview, true);
    history.set_accepting_commands(true);
    selection.select(f.origin.camera_node);
    draw();
    check(contains("Select the Prefab instance root"), "a linked member points back to the root");
    click(disabled_preview, true);
    selection.select(root);

    const auto permissions = fs::status(f.path).permissions();
    fs::permissions(f.path, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write,
        fs::perm_options::remove);
    draw();
    check(contains("parent directory is read-only"), "read-only source explains why Apply is blocked");
    click(preview, true);
    fs::permissions(f.path, permissions);
    fs::remove(f.path);
    draw();
    check(contains("registered .prefab file is missing"), "missing source is disabled before preview");
    click(preview, true);
    std::ofstream(f.path, std::ios::binary | std::ios::trunc) << before;
    f.camera(f.origin).set_field_of_view_degrees(43.0f);
    f.scene.game_object(root)->set_name("Local instance name");
    draw();
    check(contains("Only Camera Field of View overrides"), "unsupported overrides remain visible with an explanation");
    click(disabled_preview, true);
    f.camera(f.origin).set_field_of_view_degrees(65.0f);
    f.scene.game_object(root)->component<CameraComponent>()->set_field_of_view_degrees(55.0f);

    click(preview);
    check(!result.prefab_apply && file_bytes(f.path) == before && !history.can_undo(),
        "preview does not write the source or create history");
    check(contains("Template value 43.00") && contains("Instance value 65.00") &&
        contains("Write to Prefab") && contains("2 follow the template, 1 keep their override") &&
        contains("Instances without their own override for this field inherit the new value"),
        "confirmation names the destination and explains only the known open-Scene effect");
    const auto external = before + "\n";
    std::ofstream(f.path, std::ios::binary | std::ios::trunc) << external;
    draw();
    check(contains("Apply preview expired"), "a stale source disables a displayed confirmation");
    click(confirm, true);
    check(!result.prefab_apply && !history.can_undo() && file_bytes(f.path) == external,
        "pressing the stale confirmation cannot produce a command");
    std::ofstream(f.path, std::ios::binary | std::ios::trunc) << before;

    click(preview);
    check(f.scene.attach_prefab_instance(f.origin.identity, false, f.baseline, 4),
        "refresh the instance baseline generation without touching source bytes");
    draw();
    check(contains("Apply preview expired"), "a baseline generation change disables confirmation");
    click(confirm, true);
    check(!result.prefab_apply && !history.can_undo(), "a preview from an earlier baseline cannot submit");
    click(preview);
    click(confirm);
    check(result.prefab_apply && file_bytes(f.path) == before, "confirmation returns a scoped plan to the host");
    const auto remains_overridden = [&] {
        return std::ranges::any_of(f.inspect().entries, [&](const auto& entry) {
            return entry.node_id == f.target.node_id && entry.property_id == f.target.property_id;
        });
    };
    std::ofstream(f.path, std::ios::binary | std::ios::trunc) << external;
    const auto changed_source = submit_prefab_apply_plan(*result.prefab_apply, history, context);
    panel.report_prefab_apply_error(changed_source.error);
    draw();
    check(!changed_source.success && contains("Apply failed") && contains("changed since the Apply preview") &&
        contains("preview the override again") && contains("Instance value 65.00") && remains_overridden() &&
        !history.can_undo() && file_bytes(f.path) == external,
        "a source change after confirmation refuses submission and the UI retains the override with a reason");
    std::ofstream(f.path, std::ios::binary | std::ios::trunc) << before;

    click(preview);
    click(confirm);
    resolver.fail_write = true;
    const auto failed_write = submit_prefab_apply_plan(*result.prefab_apply, history, context);
    panel.report_prefab_apply_error(failed_write.error);
    draw();
    check(!failed_write.success && contains("Apply failed") && contains("injected source write failure") &&
        remains_overridden() && !history.can_undo() && file_bytes(f.path) == before,
        "a failed write keeps the override, the actual failure, and the prior source and history");
    resolver.fail_write = false;
    click(preview);
    click(confirm);
    check(result.prefab_apply && result.prefab_apply->node_id == f.target.node_id &&
        submit_prefab_apply_plan(*result.prefab_apply, history, context).changed() &&
        file_bytes(f.path) != before && history.undo_count() == 1 && !remains_overridden() &&
        f.scene.game_object(root)->component<CameraComponent>()->field_of_view_degrees() == 55.0f,
        "a successful retry applies just the confirmed row");
}
} // namespace

int run_prefab_apply_plan_tests() {
    try {
        Log::init(fs::temp_directory_path() / "sentwin-prefab-apply-tests", "SenTwinPrefabApplyPlanTests");
        plan_and_impact_case();
        stale_baseline_case();
        unsupported_and_unavailable_cases();
        unsupported_structure_case();
#ifdef _WIN32
        write_failure_cases();
        apply_replay_and_reopen_case();
        inspector_apply_case();
#endif
        std::cout << "Prefab Apply plan tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

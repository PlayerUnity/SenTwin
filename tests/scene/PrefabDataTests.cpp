#include "scene/PrefabData.h"
#include "scene/PrefabDataBuilder.h"
#include "assets/prefab/PrefabAssetSerializer.h"
#include "assets/prefab/PrefabCreationService.h"
#include "assets/AssetManager.h"
#include "editor/PrefabCreationProjectUpdater.h"
#include "editor/PrefabSourceLinkService.h"
#include "editor/ProjectAssetEventQueue.h"
#include "editor/ProjectDirectoryCache.h"
#include "assets/registry/AssetRegistryScanner.h"
#include "assets/registry/AssetRegistryDiff.h"
#include "scene/PrefabInstantiationService.h"
#include "scene/PrefabInstanceSyncService.h"
#include "scene/Scene.h"
#include "scene/CameraComponent.h"
#include "scene/BehaviorComponent.h"
#include "scene/MeshRendererComponent.h"
#include "scene/ModelComponent.h"
#include "scene/TransformComponent.h"
#include "scene/ColliderComponent.h"
#include "editor/InstantiatePrefabCommand.h"
#include "editor/PrefabInstanceCommand.h"
#include "scene/PrefabOverrideService.h"
#include "core/Log.h"
#include "core/ProjectContext.h"

#include <filesystem>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <chrono>
#include <nlohmann/json.hpp>
#include <type_traits>

namespace {
bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

class PrefabCommandTarget final : public sentwin::editor::IInstantiatePrefabCommandTargetResolver,
    public sentwin::editor::IPrefabInstanceCommandResolver {
public:
    Scene scene;
    sentwin::editor::EditorCommandResult restore_prefab_instance(
        const sentwin::scene::PreparedPrefabInstance& value) override {
        const auto result = sentwin::scene::restore_subtree(scene, value.snapshot,
            value.snapshot.original_parent_id, value.snapshot.original_sibling_index);
        if (!result.success || !scene.attach_prefab_instance(value.identity, false,
                std::make_shared<sentwin::scene::PrefabData>(value.source_prefab),
                value.source_generation))
            return sentwin::editor::EditorCommandResult::failed(result.error);
        return sentwin::editor::EditorCommandResult::ok();
    }
    sentwin::editor::EditorCommandResult remove_prefab_instance(const GameObjectId& root) override {
        scene.detach_prefab_instance(root);
        return scene.remove_game_object_for_command(root)
            ? sentwin::editor::EditorCommandResult::ok()
            : sentwin::editor::EditorCommandResult::failed("missing");
    }
    bool prefab_game_object_exists(const GameObjectId& id) const override { return scene.game_object(id); }
    void select_prefab_instance(const GameObjectId&) override {}
    sentwin::editor::EditorCommandResult apply_prefab_instance_state(
        const sentwin::scene::GameObjectSubtreeSnapshot& snapshot,
        const sentwin::scene::PrefabInstanceIdentity& identity,
        std::shared_ptr<const sentwin::scene::PrefabData> baseline,
        std::uint64_t generation, bool unpacked) override {
        if (unpacked) { scene.detach_prefab_instance(identity.instance_root_id); return sentwin::editor::EditorCommandResult::ok(); }
        if (scene.game_object(identity.instance_root_id)) {
            scene.detach_prefab_instance(identity.instance_root_id);
            scene.remove_game_object_for_command(identity.instance_root_id);
            auto restored=sentwin::scene::restore_subtree(scene,snapshot,snapshot.original_parent_id,snapshot.original_sibling_index);
            if(!restored.success)return sentwin::editor::EditorCommandResult::failed(restored.error);
        }
        return scene.attach_prefab_instance(identity,false,std::move(baseline),generation)
            ? sentwin::editor::EditorCommandResult::ok()
            : sentwin::editor::EditorCommandResult::failed("attach failed");
    }
};

class UnsupportedPrefabTestComponent final : public Component {
public:
    UnsupportedPrefabTestComponent() : Component(ComponentType::Custom) {}
    std::unique_ptr<Component> clone() const override {
        return std::make_unique<UnsupportedPrefabTestComponent>();
    }
};
} // namespace

int run_hierarchy_controller_tests();
int run_hierarchy_panel_tests();
int run_inspector_panel_tests();
int run_camera_light_drawer_tests();
int run_local_light_data_tests();
int run_local_light_performance_tests();
int run_inspector_transform_tests();
int run_inspector_resource_tests();
int run_physics_drawer_tests();
int run_ui_component_drawer_tests();
int run_ui_editor_overlap_menu_tests();
int run_script_inspector_drawer_tests();
int run_asset_inspector_panel_tests();
int run_inspector_ui_tests(int argc,char** argv);
int run_hierarchy_ui_tests(int argc, char** argv);
int run_runtime_camera_query_tests();
int run_prefab_apply_plan_tests();
int run_model_prefab_placement_tests(const std::filesystem::path&);
int run_model_prefab_override_tests(const std::filesystem::path&);
int run_model_prefab_reimport_tests(const std::filesystem::path&);
int run_model_prefab_variant_tests(const std::filesystem::path&);
int run_nested_model_prefab_tests(const std::filesystem::path&);
int run_legacy_model_conversion_tests(const std::filesystem::path&);
int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--model-prefab-placement")
        return run_model_prefab_placement_tests(std::filesystem::u8path(argv[2]));
    if (argc == 3 && std::string_view(argv[1]) == "--model-prefab-overrides")
        return run_model_prefab_override_tests(std::filesystem::u8path(argv[2]));
    if (argc == 3 && std::string_view(argv[1]) == "--model-prefab-reimport")
        return run_model_prefab_reimport_tests(std::filesystem::u8path(argv[2]));
    if (argc == 3 && std::string_view(argv[1]) == "--model-prefab-variant")
        return run_model_prefab_variant_tests(std::filesystem::u8path(argv[2]));
    if (argc == 3 && std::string_view(argv[1]) == "--model-prefab-nesting")
        return run_nested_model_prefab_tests(std::filesystem::u8path(argv[2]));
    if (argc == 3 && std::string_view(argv[1]) == "--legacy-model-conversion")
        return run_legacy_model_conversion_tests(std::filesystem::u8path(argv[2]));
    if (argc == 2 && std::string_view(argv[1]) == "--prefab-apply-plan") return run_prefab_apply_plan_tests();
    if(argc==2 && std::string(argv[1])=="--local-lights-performance")return run_local_light_performance_tests();
    if(argc==2 && std::string(argv[1])=="--runtime-camera-query") return run_runtime_camera_query_tests();
    if(argc>=2 && std::string(argv[1])=="--inspector-ui")return run_inspector_ui_tests(argc,argv);
    if(argc==2 && std::string(argv[1])=="--asset-inspector") return run_asset_inspector_panel_tests();
    if(argc==2 && std::string(argv[1])=="--script-inspector-drawer") return run_script_inspector_drawer_tests();
    if (argc == 2 && std::string(argv[1]) == "--inspector-transform") return run_inspector_transform_tests();
    if (argc == 2 && std::string(argv[1]) == "--inspector-resource") return run_inspector_resource_tests();
    if (argc == 2 && std::string(argv[1]) == "--physics-drawers") return run_physics_drawer_tests();
    if (argc == 2 && std::string(argv[1]) == "--ui-component-drawers") return run_ui_component_drawer_tests();
    if (argc == 2 && std::string(argv[1]) == "--ui-overlap-menu") return run_ui_editor_overlap_menu_tests();
    if (argc == 2 && std::string(argv[1]) == "--camera-light-drawers") return run_camera_light_drawer_tests();
    if (argc == 2 && std::string(argv[1]) == "--local-lights") return run_local_light_data_tests();
    if (argc == 2 && std::string(argv[1]) == "--inspector-panel") return run_inspector_panel_tests();
    if (argc >= 2 && std::string(argv[1]) == "--hierarchy-ui") return run_hierarchy_ui_tests(argc, argv);
    if (argc == 2 && std::string(argv[1]) == "--hierarchy-controller") return run_hierarchy_controller_tests();
    if (argc == 2 && std::string(argv[1]) == "--hierarchy-panel") return run_hierarchy_panel_tests();
    using namespace sentwin::scene;
    static_assert(!std::is_pointer_v<PrefabNodeData> &&
        !std::is_pointer_v<PrefabInstanceNodeLink>);
    bool passed = true;
    Log::init(std::filesystem::temp_directory_path() / "sentwin_prefab_test_logs",
        "SenTwinPrefabDataTests");

    Scene builder_scene;
    builder_scene.initialize_asset_manager();
    GameObject& builder_root = builder_scene.create_primitive_object(PrimitiveMeshType::Cube);
    builder_root.set_name("中文立方体");
    auto* builder_renderer = builder_root.component<MeshRendererComponent>();
    builder_renderer->material_ref().handle = {"material-prefab-test"};
    GameObject& builder_child = builder_scene.create_game_object("子对象");
    builder_child.add_component<TransformComponent>();
    builder_child.add_component<ModelComponent>(AssetHandle{"model-prefab-test"}, nullptr);
    auto* builder_collider = builder_child.add_component<BoxColliderComponent>();
    passed &= require(builder_collider && builder_collider->set_size({2.0f, 3.0f, 4.0f}),
        "Prefab builder could not configure Box Collider");
    passed &= require(builder_scene.set_game_object_parent_at(
        builder_child.id(), builder_root.id(), 0),
        "Prefab builder test hierarchy setup failed");
    builder_root.add_component<sentwin::scene::BehaviorComponent>(
        sentwin::scene::BehaviorTypeId{"test.reference"}, true,
        std::vector<sentwin::scene::SerializedBehaviorProperty>{
            {"target", builder_child.id()}});
    builder_root.add_component<UICanvasComponent>();
    builder_root.add_component<UIRectComponent>();
    passed &= require(builder_root.set_layer(6) && builder_child.set_layer(12),
        "Prefab node layers could not be assigned");
    const auto built = PrefabDataBuilder::build(builder_scene, builder_root.id(),
        AssetHandle{"prefab-builder-test"});
    passed &= require(built.success() && built.data->nodes.size() == 2 &&
        built.game_object_to_prefab_node.size() == 2 &&
        built.data->nodes[0].name == "中文立方体" &&
        built.data->nodes[0].layer == 6 && built.data->nodes[1].layer == 12 &&
        built.data->nodes[1].parent_id == built.data->root_node_id &&
        built.data->nodes[1].sibling_index == 0 &&
        built.data->object_references.size() == 1 &&
        std::any_of(built.data->nodes[0].components.begin(),
            built.data->nodes[0].components.end(), [](const auto& component) {
                return std::holds_alternative<UICanvasSnapshot>(component);
            }) &&
        std::any_of(built.data->nodes[0].components.begin(),
            built.data->nodes[0].components.end(), [](const auto& component) {
                return std::holds_alternative<UIRectSnapshot>(component);
            }) &&
        std::get<MeshRendererSnapshot>(built.data->nodes[0].components[1]).material_ref.uuid ==
            "material-prefab-test" &&
        std::get<ModelSnapshot>(built.data->nodes[1].components[1]).model_ref.uuid ==
            "model-prefab-test" &&
        std::get<BoxColliderSnapshot>(built.data->nodes[1].components[2]).size ==
            glm::vec3(2.0f, 3.0f, 4.0f) &&
        built.game_object_to_prefab_node.at(builder_root.id()).value != builder_root.id().value(),
        "PrefabDataBuilder lost hierarchy, components, UUIDs, UTF-8 name or local identity");
    passed &= require(built.success() && validate_prefab_data(*built.data).success(),
        "PrefabDataBuilder produced data rejected by validate_prefab_data");

    GameObject& external = builder_scene.create_game_object("External");
    external.add_component<TransformComponent>();
    auto* behavior = builder_root.component<sentwin::scene::BehaviorComponent>();
    behavior->serialized_properties()[0].value = external.id();
    const auto external_result = PrefabDataBuilder::build(builder_scene,
        builder_root.id(), AssetHandle{"prefab-external-test"});
    passed &= require(!external_result.success() &&
        external_result.status == PrefabDataBuildStatus::UnsupportedExternalReference &&
        !external_result.data.has_value() && external_result.game_object_to_prefab_node.empty(),
        "External Scene GameObject reference was serialized into Prefab data");

    GameObject& unsupported = builder_scene.create_game_object("Unsupported");
    unsupported.add_component<TransformComponent>();
    unsupported.add_component<UnsupportedPrefabTestComponent>();
    const auto unsupported_result = PrefabDataBuilder::build(builder_scene,
        unsupported.id(), AssetHandle{"prefab-unsupported-test"});
    passed &= require(!unsupported_result.success() &&
        unsupported_result.status == PrefabDataBuildStatus::UnsupportedComponent &&
        !unsupported_result.data.has_value(),
        "Unsupported Component produced a partial Prefab");
    passed &= require(PrefabDataBuilder::build(builder_scene,
        GameObjectId::from_string("missing-object"), AssetHandle{"prefab-missing-test"}).status ==
            PrefabDataBuildStatus::TargetMissing,
        "Missing Prefab source object was not rejected");

    PrefabData prefab;
    prefab.asset_uuid = {"prefab-stable-uuid"};
    prefab.root_node_id = {"root"};
    PrefabNodeData root;
    root.id = {"root"};
    root.name = "Vehicle";
    root.components = {TransformSnapshot{},
        MeshRendererSnapshot{AssetHandle{"missing-mesh-uuid"},
            AssetHandle{"missing-material-uuid"}, Material{}},
        CameraSnapshot{}, DirectionalLightSnapshot{},
        ModelSnapshot{AssetHandle{"missing-model-uuid"}},
        BehaviorSnapshot{BehaviorTypeId{"sentwin.builtin.rotator"}, true,
            {{"target", GameObjectId{}},
             {"asset", BehaviorAssetUuid{"missing-texture-uuid"}}}},
        ScriptSnapshot{"missing-script-uuid", "Example", true, {}},
        SphereColliderSnapshot{{true, {0.0f, 0.0f, 0.0f}, false, 2, true,
            0.65f, 0.35f}, 0.75f},
        RigidbodySnapshot{RigidbodyMotionType::Dynamic, 4.0f, true,
            0.05f, 0.05f, {}, {}, false, true, kComponentSnapshotVersion,
            false, RigidbodyInterpolation::Interpolate,
            RigidbodyCollisionDetection::Continuous, 20.0f, 8.0f},
        UICanvasSnapshot{{true, {1440.0f, 900.0f},
            sentwin::runtime::ui::UiCanvasScaleMode::ScaleWithScreenSize,
            0.3f, 7}},
        UIRectSnapshot{{true, {0.0f, 0.0f}, {1.0f, 1.0f},
            {0.5f, 0.5f}, {12.0f, 8.0f}, {-10.0f, -10.0f},
            {25.0f, 20.0f}, 37.0f}},
        UIImageSnapshot{{true, AssetHandle{"missing-ui-texture-uuid"},
            {0.2f, 0.3f, 0.4f, 0.8f}, 0.5f, false, true}},
        UIButtonSnapshot{}};
    PrefabNodeData child;
    child.id = {"wheel"};
    child.parent_id = {"root"};
    child.name = "Wheel";
    child.components = {TransformSnapshot{}};
    prefab.nodes = {root, child};
    prefab.object_references = {{PrefabNodeId{"root"},
        ComponentType::Behavior, "target", PrefabNodeId{"wheel"}}};

    passed &= require(validate_prefab_data(prefab).success(),
        "Valid Prefab with all persisted component types and missing UUIDs rejected");
    const auto bytes = estimate_prefab_data_bytes(prefab);
    passed &= require(bytes > sizeof(PrefabData),
        "Prefab memory estimate omitted node/component data");

    PrefabInstanceIdentity first{{"prefab-stable-uuid"},
        GameObjectId::from_string("scene-instance-1"),
        {{{"root"}, GameObjectId::from_string("scene-instance-1")},
         {{"wheel"}, GameObjectId::from_string("scene-wheel-1")}}};
    PrefabInstanceIdentity second{{"prefab-stable-uuid"},
        GameObjectId::from_string("scene-instance-2"),
        {{{"root"}, GameObjectId::from_string("scene-instance-2")},
         {{"wheel"}, GameObjectId::from_string("scene-wheel-2")}}};
    passed &= require(validate_prefab_instance_identity(prefab, first).success() &&
        validate_prefab_instance_identity(prefab, second).success() &&
        first.nodes[0].game_object_id != second.nodes[0].game_object_id,
        "PrefabNodeId was confused with per-instance GameObjectId");

    auto changed = prefab;
    changed.version++;
    passed &= require(validate_prefab_data(changed).status ==
        PrefabDataStatus::InvalidVersion, "Unsupported format version accepted");
    changed = prefab;
    changed.nodes.push_back(changed.nodes.back());
    passed &= require(validate_prefab_data(changed).status ==
        PrefabDataStatus::DuplicateNodeId, "Duplicate PrefabNodeId accepted");
    changed = prefab;
    PrefabNodeData grandchild;
    grandchild.id = {"bolt"};
    grandchild.parent_id = {"wheel"};
    grandchild.components = {TransformSnapshot{}};
    changed.nodes.push_back(grandchild);
    changed.nodes[1].parent_id = {"bolt"};
    passed &= require(validate_prefab_data(changed).status ==
        PrefabDataStatus::InvalidHierarchy, "Cyclic hierarchy accepted");
    changed = prefab;
    changed.nodes[1].parent_id = {"missing"};
    passed &= require(validate_prefab_data(changed).status ==
        PrefabDataStatus::InvalidHierarchy, "Missing parent accepted");
    changed = prefab;
    changed.nodes[1].sibling_index = 4;
    passed &= require(validate_prefab_data(changed).status ==
        PrefabDataStatus::InvalidHierarchy, "Invalid sibling order accepted");
    changed = prefab;
    changed.nodes[1].components.clear();
    passed &= require(validate_prefab_data(changed).status ==
        PrefabDataStatus::InvalidComponent, "Missing Transform accepted");
    changed = prefab;
    std::get<TransformSnapshot>(changed.nodes[1].components[0]).version++;
    passed &= require(validate_prefab_data(changed).status ==
        PrefabDataStatus::InvalidComponent, "Damaged Component version accepted");
    changed = prefab;
    std::get<BehaviorSnapshot>(changed.nodes[0].components[5]).
        serialized_properties[0].value = GameObjectId::from_string("scene-id");
    passed &= require(validate_prefab_data(changed).status ==
        PrefabDataStatus::InvalidReference,
        "A Scene GameObjectId leaked into Prefab data");
    changed = prefab;
    changed.object_references[0].target_node_id = {"missing"};
    passed &= require(validate_prefab_data(changed).status ==
        PrefabDataStatus::InvalidReference, "Missing reference target accepted");
    changed = prefab;
    std::get<ModelSnapshot>(changed.nodes[0].components[4]).model_ref.uuid =
        "invalid/path";
    passed &= require(validate_prefab_data(changed).status ==
        PrefabDataStatus::InvalidAssetUuid, "Invalid resource UUID accepted");
    first.nodes[1].game_object_id = first.instance_root_id;
    passed &= require(validate_prefab_instance_identity(prefab, first).status ==
        PrefabDataStatus::InvalidInstance, "Duplicate Scene ID mapping accepted");

    namespace fs = std::filesystem;
    namespace assets = sentwin::assets;
    const fs::path root_path = fs::temp_directory_path() /
        ("sentwin_prefab_serialization_tests_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    std::string error;
    fs::create_directories(root_path / fs::u8path(u8"中文目录"), ec);

    const fs::path creation_project_root = root_path / "CreationProject";
    auto creation_project = sentwin::core::ProjectContext::legacy_development(
        creation_project_root, "CreationProject", "creation-project-uuid");
    fs::create_directories(creation_project.assets_root / fs::u8path(u8"中文目录"), ec);
    AssetManager creation_asset_manager;
    creation_asset_manager.init(creation_project);
    ProjectDirectoryCache creation_directory_cache;
    creation_directory_cache.set_root(creation_project.assets_root);
    behavior->serialized_properties()[0].value = builder_child.id();
    const auto created_prefab = assets::PrefabCreationService::create(
        creation_project, builder_scene, builder_root.id(),
        fs::u8path(u8"中文目录"), AssetHandle{"created-prefab-uuid"});
    PrefabData reloaded_created;
    passed &= require(created_prefab.success() &&
        created_prefab.final_path.filename() == fs::u8path(u8"中文立方体.prefab") &&
        fs::exists(created_prefab.final_path) &&
        assets::PrefabAssetSerializer::load(created_prefab.final_path,
            reloaded_created, &error) &&
        reloaded_created.asset_uuid.uuid == "created-prefab-uuid",
        "PrefabCreationService did not publish and reload a UTF-8 Prefab");

    ProjectAssetEventQueue creation_events;
    auto pending_registration =
        sentwin::editor::PrefabCreationProjectUpdater::enqueue_created(
            created_prefab, creation_events);
    auto queued_creation_events = creation_events.drain_ready(
        8, std::chrono::milliseconds(20), true);
    passed &= require(
        pending_registration.status == assets::PrefabCreationStatus::RegistryPending &&
        queued_creation_events.size() == 1 &&
        queued_creation_events.front().type == ProjectAssetEventType::Created &&
        queued_creation_events.front().guid_hint == "created-prefab-uuid",
        "Prefab creation did not enqueue one Created event with its embedded UUID");
    auto committed_registration =
        sentwin::editor::PrefabCreationProjectUpdater::commit_created(
            std::move(pending_registration), queued_creation_events.front(),
            &creation_asset_manager, creation_directory_cache);
    const auto* created_entry = creation_asset_manager.asset_registry().find_by_uuid(
        "created-prefab-uuid");
    const auto& created_directory_entries = creation_directory_cache.entries(
        created_prefab.final_path.parent_path());
    passed &= require(committed_registration.success() && created_entry &&
        created_entry->type == assets::AssetType::Prefab &&
        std::ranges::any_of(created_directory_entries,
            [&](const ProjectDirectoryCache::Entry& entry) {
                return entry.path.lexically_normal() ==
                    created_prefab.final_path.lexically_normal();
            }),
        "Created Prefab was not incrementally registered and inserted into the directory cache");

    auto invalid_link_creation = committed_registration;
    invalid_link_creation.game_object_to_prefab_node.erase(builder_child.id());
    const auto invalid_source_link =
        sentwin::editor::PrefabSourceLinkService::link_existing_subtree(
            builder_scene, invalid_link_creation, 1);
    passed &= require(!invalid_source_link.success() &&
        builder_scene.prefab_instance_link(builder_root.id()) == nullptr &&
        builder_scene.prefab_instance_link(builder_child.id()) == nullptr,
        "Failed source linking left a partial Prefab association");

    const GameObjectId original_root_id = builder_root.id();
    const GameObjectId original_child_id = builder_child.id();
    const auto original_child_location =
        builder_scene.query_hierarchy_location(original_child_id);
    const auto source_link =
        sentwin::editor::PrefabSourceLinkService::link_existing_subtree(
            builder_scene, committed_registration, 1);
    const auto source_overrides = inspect_prefab_overrides(
        builder_scene, original_root_id);
    passed &= require(source_link.success(),
        "Linking the source subtree failed");
    passed &= require(source_link.identity.instance_root_id == original_root_id &&
        builder_scene.game_object(original_root_id) &&
        builder_scene.game_object(original_child_id),
        "Linking the source subtree changed stable GameObject IDs");
    passed &= require(builder_scene.query_hierarchy_location(original_child_id) ==
        original_child_location,
        "Linking the source subtree changed its hierarchy location");
    passed &= require(source_overrides && source_overrides->entries.empty(),
        "Linking the source subtree created false overrides");

    const fs::path linked_source_scene_path =
        creation_project.assets_root / "linked-source.nscene";
    passed &= require(builder_scene.save_to_file(linked_source_scene_path),
        "Linked source Scene save failed");
    Scene linked_source_reopened;
    const bool linked_source_loaded =
        linked_source_reopened.load_from_file(linked_source_scene_path);
    const auto reopened_source_overrides = linked_source_loaded
        ? inspect_prefab_overrides(linked_source_reopened, original_root_id)
        : std::nullopt;
    passed &= require(linked_source_loaded &&
        linked_source_reopened.prefab_instance_link(original_root_id) &&
        linked_source_reopened.prefab_instance_link(original_child_id) &&
        reopened_source_overrides && reopened_source_overrides->entries.empty(),
        "Source Prefab association or empty baseline did not survive Scene reopen");
    const auto same_name = assets::PrefabCreationService::create(
        creation_project, builder_scene, builder_root.id(),
        fs::u8path(u8"中文目录"), AssetHandle{"created-prefab-uuid-2"});
    passed &= require(same_name.success() && same_name.final_path != created_prefab.final_path &&
        same_name.final_path.filename() == fs::u8path(u8"中文立方体 (1).prefab"),
        "PrefabCreationService silently overwrote an existing file");

    ProjectAssetEventQueue failed_registration_events;
    auto pending_failed_registration =
        sentwin::editor::PrefabCreationProjectUpdater::enqueue_created(
            same_name, failed_registration_events);
    auto failed_events = failed_registration_events.drain_ready(
        8, std::chrono::milliseconds(20), true);
    auto failed_registration =
        sentwin::editor::PrefabCreationProjectUpdater::commit_created(
            std::move(pending_failed_registration), failed_events.front(), nullptr,
            creation_directory_cache);
    passed &= require(
        failed_registration.status == assets::PrefabCreationStatus::RegistryCommitFailed &&
        fs::exists(same_name.final_path) &&
        failed_registration.user_error.find("Refresh/Rebuild Registry") != std::string::npos,
        "Registry failure did not preserve the saved Prefab and provide repair guidance");

    const fs::path moved_created_prefab =
        created_prefab.final_path.parent_path() / fs::u8path(u8"移动后的预制体.prefab");
    fs::rename(created_prefab.final_path, moved_created_prefab, ec);
    std::string move_error;
    creation_directory_cache.move(created_prefab.final_path, moved_created_prefab);
    const bool moved_registered = creation_asset_manager.apply_project_asset_moved(
        created_prefab.final_path, moved_created_prefab, &move_error);
    const auto* moved_created_entry = creation_asset_manager.asset_registry().find_by_uuid(
        "created-prefab-uuid");
    passed &= require(!ec && moved_registered && moved_created_entry &&
        moved_created_entry->type == assets::AssetType::Prefab &&
        (creation_project.assets_root / moved_created_entry->relative_path).
            lexically_normal() == moved_created_prefab.lexically_normal(),
        "Moving a Prefab did not preserve its embedded UUID identity");
    builder_root.set_name("CON. ");
    const auto sanitized_name = assets::PrefabCreationService::create(
        creation_project, builder_scene, builder_root.id(), {},
        AssetHandle{"sanitized-prefab-uuid"});
    passed &= require(sanitized_name.success() &&
        sanitized_name.final_path.filename() == "CON_.prefab",
        "PrefabCreationService did not sanitize a Windows reserved filename");
    builder_root.set_name("中文立方体");
    const auto duplicate_uuid = assets::PrefabCreationService::create(
        creation_project, builder_scene, builder_root.id(),
        fs::u8path(u8"中文目录/Other.prefab"), AssetHandle{"created-prefab-uuid"});
    passed &= require(duplicate_uuid.status == assets::PrefabCreationStatus::AssetUuidConflict,
        "PrefabCreationService allowed an existing Prefab UUID to be replaced");
    const auto escaped = assets::PrefabCreationService::create(
        creation_project, builder_scene, builder_root.id(),
        creation_project_root / "outside.prefab");
    passed &= require(escaped.status == assets::PrefabCreationStatus::OutsideAssetsRoot,
        "PrefabCreationService allowed a path outside AssetsRoot");
    const auto wrong_extension = assets::PrefabCreationService::create(
        creation_project, builder_scene, builder_root.id(), "wrong.scene");
    passed &= require(wrong_extension.status == assets::PrefabCreationStatus::InvalidExtension,
        "PrefabCreationService accepted a non-.prefab target");

    const fs::path readonly_dir = creation_project.assets_root / "ReadOnly";
    fs::create_directories(readonly_dir, ec);
    fs::permissions(readonly_dir, fs::perms::owner_read | fs::perms::owner_exec,
        fs::perm_options::replace, ec);
    const auto readonly_result = assets::PrefabCreationService::create(
        creation_project, builder_scene, builder_root.id(),
        readonly_dir / "ReadOnly.prefab");
    passed &= require(readonly_result.status == assets::PrefabCreationStatus::DirectoryNotWritable,
        "PrefabCreationService did not reject a read-only target directory");
    fs::permissions(readonly_dir, fs::perms::owner_all,
        fs::perm_options::replace, ec);

    const fs::path blocked_parent = creation_project.assets_root / "Blocked";
    { std::ofstream blocked(blocked_parent, std::ios::binary); blocked << "file"; }
    const auto temporary_failure = assets::PrefabCreationService::create(
        creation_project, builder_scene, builder_root.id(),
        blocked_parent / "CannotWrite.prefab");
    passed &= require(temporary_failure.status ==
            assets::PrefabCreationStatus::TemporaryWriteFailed,
        "PrefabCreationService did not report temporary path failure");

    behavior->serialized_properties().push_back({"invalid_utf8", std::string(1, '\xFF')});
    const auto serialization_failure = assets::PrefabCreationService::create(
        creation_project, builder_scene, builder_root.id(),
        "InvalidUtf8.prefab", AssetHandle{"invalid-utf8-prefab"});
    passed &= require(serialization_failure.status ==
            assets::PrefabCreationStatus::SerializationFailed &&
        !fs::exists(creation_project.assets_root / "InvalidUtf8.prefab"),
        "PrefabCreationService left output after serialization failure");
    behavior->serialized_properties().pop_back();
    creation_asset_manager.cleanup();

    const fs::path path = root_path / fs::u8path(u8"中文目录/载具.nprefab");
    prefab.nodes[0].name = "载具";
    prefab.nodes[0].layer = 11;
    passed &= require(assets::PrefabAssetSerializer::save(prefab, path, &error),
        "UTF-8 Prefab save failed");
    PrefabData loaded;
    passed &= require(assets::PrefabAssetSerializer::load(path, loaded, &error),
        "Prefab subtree roundtrip failed");
    passed &= require(loaded.nodes.size() == 2 && loaded.nodes[0].name == "载具" &&
        loaded.nodes[0].layer == 11 &&
        loaded.nodes[1].parent_id.value == "root" &&
        std::get<ModelSnapshot>(loaded.nodes[0].components[4]).model_ref.uuid ==
            "missing-model-uuid" &&
        std::get<SphereColliderSnapshot>(loaded.nodes[0].components[7]).radius ==
            0.75f &&
        std::get<SphereColliderSnapshot>(loaded.nodes[0].components[7]).common.friction ==
            0.65f &&
        std::get<RigidbodySnapshot>(loaded.nodes[0].components[8]).mass == 4.0f &&
        std::get<RigidbodySnapshot>(loaded.nodes[0].components[8]).collision_detection ==
            RigidbodyCollisionDetection::Continuous &&
        std::get<RigidbodySnapshot>(loaded.nodes[0].components[8]).max_linear_velocity == 20.0f &&
        std::get<UICanvasSnapshot>(loaded.nodes[0].components[9]).data.sort_order == 7 &&
        std::get<UICanvasSnapshot>(loaded.nodes[0].components[9]).data.reference_resolution.x == 1440.0f &&
        std::get<UIRectSnapshot>(loaded.nodes[0].components[10]).data.minimum_size.x == 25.0f &&
        std::get<UIRectSnapshot>(loaded.nodes[0].components[10]).data.rotation_degrees == 37.0f &&
        std::get<UIImageSnapshot>(loaded.nodes[0].components[11]).data.color.b == 0.4f &&
        std::get<UIImageSnapshot>(loaded.nodes[0].components[11]).data.opacity == 0.5f &&
        std::get<UIImageSnapshot>(loaded.nodes[0].components[11]).data.texture_ref.uuid ==
            "missing-ui-texture-uuid" &&
        !std::get<UIImageSnapshot>(loaded.nodes[0].components[11]).data.maintain_aspect &&
        std::get<UIButtonSnapshot>(loaded.nodes[0].components[12]).data.interactable &&
        std::get<MeshRendererSnapshot>(loaded.nodes[0].components[1]).material_ref.uuid ==
            "missing-material-uuid", "Prefab data or missing UUID lost in roundtrip");
    const auto before_registry = assets::scan_asset_registry(root_path);
    passed &= require(before_registry.registry.find_by_uuid(prefab.asset_uuid.uuid) != nullptr,
        "Prefab was not registered by its embedded UUID");
    const fs::path moved = root_path / fs::u8path(u8"中文目录/重命名.nprefab");
    fs::rename(path, moved, ec);
    passed &= require(!ec, "Prefab rename failed");
    const auto after_registry = assets::scan_asset_registry(root_path);
    const auto* moved_entry = after_registry.registry.find_by_uuid(prefab.asset_uuid.uuid);
    const auto changes = assets::diff_asset_registries(before_registry.registry,
        after_registry.registry);
    passed &= require(moved_entry && moved_entry->relative_path.filename() == moved.filename() &&
        changes.size() == 1 && changes[0].type == assets::AssetRegistryChangeType::Moved,
        "Prefab UUID changed or registry did not report a move");
    auto damaged = prefab;
    damaged.asset_uuid.uuid = "different-uuid";
    passed &= require(!assets::PrefabAssetSerializer::save(damaged, moved, &error),
        "Save overwrote an existing Prefab UUID");
    for (const auto& file : fs::directory_iterator(moved.parent_path()))
        passed &= require(file.path().filename().string().find(".tmp.") == std::string::npos,
            "Failed Prefab save left a temporary file");
    auto original_json = nlohmann::json::parse(std::ifstream(moved));
    passed &= require(original_json.value("asset_type", std::string{}) == "Prefab",
        "new Prefab assets must not serialize a product-prefixed type");
    auto legacy_json = original_json;
    legacy_json["asset_type"] = "\x4e\x65\x78\x75\x73.Prefab";
    PrefabData legacy_prefab;
    passed &= require(assets::PrefabAssetSerializer::deserialize_from_utf8(
            legacy_json.dump(), legacy_prefab, &error),
        "legacy Prefab asset_type must remain readable");
    const auto check_damaged = [&](nlohmann::json doc, const char* message) {
        const fs::path broken = root_path / "broken.nprefab";
        { std::ofstream out(broken, std::ios::binary | std::ios::trunc); out << doc.dump(); }
        PrefabData untouched = prefab;
        const bool rejected = !assets::PrefabAssetSerializer::load(broken, untouched, &error);
        passed &= require(rejected && untouched.nodes[0].name == "载具", message);
        fs::remove(broken, ec);
    };
    auto invalid = original_json;
    invalid["format_version"] = 2;
    check_damaged(invalid, "Incompatible Prefab version accepted");
    invalid = original_json;
    invalid["nodes"][1]["id"] = "root";
    check_damaged(invalid, "Duplicate PrefabNodeId accepted from file");
    invalid = original_json;
    invalid["nodes"][1]["parent_id"] = "missing";
    check_damaged(invalid, "Damaged Prefab hierarchy accepted from file");
    invalid = original_json;
    invalid["nodes"][0]["components"][0]["version"] = 999;
    check_damaged(invalid, "Incompatible Component version accepted from file");
    {
        const fs::path broken = root_path / "truncated.nprefab";
        { std::ofstream out(broken, std::ios::binary); out << "{\"asset_type\":"; }
        PrefabData untouched = prefab;
        passed &= require(!assets::PrefabAssetSerializer::load(broken, untouched, &error) &&
            untouched.nodes.size() == 2, "Truncated Prefab changed loaded data");
        fs::remove(broken, ec);
    }
    auto model_prepared = PrefabInstantiationService::prepare(prefab, {}, 0, std::nullopt, &error);
    passed &= require(model_prepared && std::get<ModelSnapshot>(
        model_prepared->snapshot.root.components[4]).model_ref.uuid == "missing-model-uuid" &&
        std::get<SphereColliderSnapshot>(
            model_prepared->snapshot.root.components[7]).radius == 0.75f &&
        std::get<RigidbodySnapshot>(
            model_prepared->snapshot.root.components[8]).mass == 4.0f,
        "Prefab service did not preserve Model UUID or Sphere Collider");
    auto instance_prefab = prefab;
    instance_prefab.nodes[0].components = {TransformSnapshot{}, CameraSnapshot{}};
    instance_prefab.object_references.clear();
    auto first_instance = PrefabInstantiationService::prepare(instance_prefab, {}, 0, std::nullopt, &error);
    auto second_instance = PrefabInstantiationService::prepare(instance_prefab, {}, 1, std::nullopt, &error);
    passed &= require(first_instance && second_instance &&
        first_instance->identity.instance_root_id != second_instance->identity.instance_root_id &&
        first_instance->identity.nodes[1].game_object_id != second_instance->identity.nodes[1].game_object_id,
        "Two Prefab instances shared Scene GameObjectIds");
    Scene instance_scene;
    instance_scene.initialize_asset_manager();
    if (first_instance && second_instance) {
        auto restored = restore_subtree(instance_scene, first_instance->snapshot, {}, 0);
        passed &= require(restored.success && instance_scene.attach_prefab_instance(first_instance->identity, false,
            std::make_shared<PrefabData>(first_instance->source_prefab), first_instance->source_generation),
            "Single Prefab instance restore failed");
        restored = restore_subtree(instance_scene, second_instance->snapshot, {}, 1);
        passed &= require(restored.success && instance_scene.attach_prefab_instance(second_instance->identity, false,
            std::make_shared<PrefabData>(second_instance->source_prefab), second_instance->source_generation),
            "Second Prefab instance restore failed");
        const fs::path scene_path = root_path / "instances.nscene";
        passed &= require(instance_scene.save_to_file(scene_path), "Prefab instance Scene save failed");
        Scene reopened;
        passed &= require(reopened.load_from_file(scene_path), "Prefab instance Scene reopen failed");
        const auto* reopened_link = reopened.prefab_instance_link(first_instance->identity.instance_root_id);
        passed &= require(reopened_link && reopened_link->prefab_asset_uuid.uuid == prefab.asset_uuid.uuid &&
            reopened_link->missing_prefab && reopened_link->source_prefab,
            "Missing Prefab association/baseline was not preserved on reopen");

        auto updated = instance_prefab;
        updated.nodes[0].name = "Updated Root";
        updated.nodes[0].active = false;
        auto& updated_camera = std::get<CameraSnapshot>(updated.nodes[0].components[1]);
        updated_camera.field_of_view_degrees = 50.0f;
        updated_camera.near_plane = 0.25f;
        instance_scene.game_object(second_instance->identity.instance_root_id)->set_name("Instance Override");
        auto* overridden_camera = instance_scene.game_object(
            second_instance->identity.instance_root_id)->component<CameraComponent>();
        overridden_camera->set_field_of_view_degrees(60.0f);
        const auto synced = PrefabInstanceSyncService::synchronize(instance_scene, updated, 2);
        const auto* first_camera = instance_scene.game_object(
            first_instance->identity.instance_root_id)->component<CameraComponent>();
        const auto* second_camera = instance_scene.game_object(
            second_instance->identity.instance_root_id)->component<CameraComponent>();
        passed &= require(synced.success() && synced.instances_updated == 2 &&
            instance_scene.game_object(first_instance->identity.instance_root_id)->name() == "Updated Root" &&
            instance_scene.game_object(second_instance->identity.instance_root_id)->name() == "Instance Override" &&
            !instance_scene.game_object(first_instance->identity.instance_root_id)->active() &&
            first_camera->field_of_view_degrees() == 50.0f &&
            second_camera->field_of_view_degrees() == 60.0f &&
            second_camera->near_plane() == 0.25f,
            "Prefab property sync overwrote an override or failed to update followers");
        const fs::path override_scene_path = root_path / "instance-overrides.nscene";
        passed &= require(instance_scene.save_to_file(override_scene_path),
            "Prefab override Scene save failed");
        Scene override_reopened;
        passed &= require(override_reopened.load_from_file(override_scene_path),
            "Prefab override Scene reopen failed");
        const auto reopened_overrides = inspect_prefab_overrides(
            override_reopened, second_instance->identity.instance_root_id);
        passed &= require(reopened_overrides && reopened_overrides->entries.size() >= 2 &&
            override_reopened.game_object(second_instance->identity.instance_root_id)->name() ==
                "Instance Override",
            "Prefab overrides were not preserved across Scene save/reopen");
        passed &= require(PrefabInstanceSyncService::synchronize(instance_scene, updated, 1).status ==
            PrefabSyncStatus::AsyncResultExpired, "Old Prefab generation was accepted");
        auto structural_update = updated;
        PrefabNodeData added; added.id = {"new-node"}; added.parent_id = {"root"};
        added.sibling_index = 1; added.name = "New"; added.components = {TransformSnapshot{}};
        structural_update.nodes.push_back(added);
        const auto structural_result = PrefabInstanceSyncService::synchronize(
            instance_scene, structural_update, 3);
        passed &= require(structural_result.status == PrefabSyncStatus::StructuralConflict &&
            instance_scene.game_object(first_instance->identity.instance_root_id),
            "Structural Prefab conflict silently removed an instance");
        instance_scene.remove_game_object_for_command(first_instance->identity.instance_root_id);
        passed &= require(instance_scene.game_object(first_instance->identity.instance_root_id) == nullptr &&
            instance_scene.game_object(second_instance->identity.instance_root_id) != nullptr,
            "Deleting a loading Prefab instance affected another instance");

        PrefabCommandTarget target;
        target.scene.initialize_asset_manager();
        sentwin::editor::EditorCommandScope scope{"project", "scene", 7};
        sentwin::editor::EditorCommandContext context{"project", "scene", 7, &target};
        const GameObjectId stable_root = first_instance->identity.instance_root_id;
        sentwin::editor::InstantiatePrefabCommand command(scope, *first_instance);
        passed &= require(command.execute(context).success && target.scene.game_object(stable_root),
            "Instantiate Prefab command execute failed");
        passed &= require(command.undo(context).success && !target.scene.game_object(stable_root),
            "Instantiate Prefab command undo failed");
        passed &= require(command.redo(context).success && target.scene.game_object(stable_root),
            "Instantiate Prefab command redo did not reuse stable IDs");
        target.scene.game_object(stable_root)->set_name("Overridden Name");
        auto overrides = inspect_prefab_overrides(target.scene, stable_root);
        passed &= require(overrides && !overrides->entries.empty(),
            "Prefab instance override was not detected");
        std::string revert_error;
        auto before_revert = capture_subtree(target.scene, stable_root, &revert_error);
        auto after_revert = overrides ? build_revert_all_prefab_snapshot(
            target.scene, *overrides, &revert_error) : std::nullopt;
        if (overrides && before_revert && after_revert) {
            sentwin::editor::PrefabInstanceCommand revert(scope, *before_revert,
                *after_revert, overrides->identity, overrides->baseline,
                overrides->generation,
                sentwin::editor::PrefabInstanceCommand::Action::RevertAll);
            passed &= require(revert.execute(context).success &&
                target.scene.game_object(stable_root)->name() == "载具",
                "Prefab Revert did not restore baseline");
            passed &= require(revert.undo(context).success &&
                target.scene.game_object(stable_root)->name() == "Overridden Name",
                "Prefab Revert Undo failed");
            sentwin::editor::PrefabInstanceCommand unpack(scope, *before_revert,
                std::nullopt, overrides->identity, overrides->baseline,
                overrides->generation,
                sentwin::editor::PrefabInstanceCommand::Action::Unpack);
            passed &= require(unpack.execute(context).success &&
                !target.scene.prefab_instance_link(stable_root) && target.scene.game_object(stable_root),
                "Prefab Unpack removed objects or retained association");
            passed &= require(unpack.undo(context).success &&
                target.scene.prefab_instance_link(stable_root), "Prefab Unpack Undo failed");
        }
    }
    fs::remove_all(root_path, ec);
    Log::shutdown();
    return passed ? 0 : 1;
}

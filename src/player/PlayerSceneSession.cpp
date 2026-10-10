#include "PlayerSceneSession.h"
#include "../scene/Scene.h"
#include "../scene/SceneAuthoringSnapshot.h"
#include "../scene/ScriptComponent.h"
#include "../scene/TransformComponent.h"
#include "../assets/RuntimeAssetRegistrySnapshot.h"
#include "../assets/input/InputActionAssetSerializer.h"
#include "../core/Utf8Path.h"
#include "../core/Log.h"
#include "../runtime/RuntimeBehaviorWorld.h"
#include "../runtime/RotatorBehavior.h"
#include "../runtime/ValidationBehaviors.h"
#include "../runtime/SceneRuntimeMutation.h"
#include "../runtime/DotNetHost.h"
#include "../runtime/CSharpScriptRuntime.h"
#include "../runtime/ui/RuntimeUiSession.h"
#include "../runtime/ui/SceneUILayoutSnapshot.h"
#include "../runtime/ui/SceneUIImageVisuals.h"
#include "../runtime/ui/SceneUIButtonHitRouting.h"
#include "../runtime/ui/RuntimeUIPointerEventSystem.h"
#include "../runtime/ui/RuntimeUIKeyboardEventSystem.h"
#include "../scene/UIButtonComponent.h"
#include "../physics/PhysicsSceneBridge.h"
#include "../physics/PhysicsScriptAccess.h"
#include "../input/InputRouter.h"
#include "../input/InputActionRuntime.h"
#include "../input/InputActionSnapshot.h"
#include "../input/InputSystem.h"
#include <atomic>
#include <nlohmann/json.hpp>
#include <fstream>
#include <map>
#include <set>
#include <cmath>
#include <algorithm>
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>

namespace nexus::player {
namespace {
namespace fs = std::filesystem;
using namespace nexus::runtime;
using namespace nexus::assets;
bool inside(const fs::path& root, const fs::path& path) {
    const auto relative = fs::weakly_canonical(path).lexically_relative(fs::weakly_canonical(root));
    return !relative.empty() && !relative.is_absolute() && *relative.begin() != "..";
}
fs::path package_path(const fs::path& root, const std::string& relative) {
    const auto value = nexus::core::path_from_utf8(relative);
    if (value.empty() || value.is_absolute() || !inside(root, root / value))
        throw std::runtime_error("Package path escapes Data: " + relative);
    return root / value;
}
nlohmann::json read_json(const fs::path& path) {
    if (!fs::is_regular_file(path) || fs::file_size(path) > 256ull * 1024 * 1024)
        throw std::runtime_error("Missing or oversized package JSON: " + nexus::core::path_to_utf8(path));
    std::ifstream file(path, std::ios::binary);
    return nlohmann::json::parse(file);
}
void validate_scene_file(const fs::path& path) {
    const auto root = read_json(path);
    const int version = root.at("version").get<int>();
    if (version != 4 && version != 5) throw std::runtime_error("Unsupported packaged Scene version (expected 4 or 5)");
    if (!root.at("game_objects").is_array()) throw std::runtime_error("Scene object table must be an array");
    std::map<std::string, std::string> parents;
    const std::set<std::string> types{"Transform", "Camera", "DirectionalLight", "MeshRenderer", "Model", "Behavior", "Script", "BoxCollider", "SphereCollider", "Rigidbody", "UICanvas", "UIRect", "UIImage", "UIText", "UIButton"};
    for (const auto& object : root.at("game_objects")) {
        const auto id = object.at("id").get<std::string>();
        if (!GameObjectId::from_string(id).valid() || !parents.emplace(id, object.value("parent_id", "")).second)
            throw std::runtime_error("Scene contains invalid/duplicate GameObjectId");
        std::set<std::string> components;
        for (const auto& component : object.at("components")) {
            const auto type = component.at("type").get<std::string>();
            if (!types.contains(type) || !components.insert(type).second)
                throw std::runtime_error("Unsupported or duplicate Scene component: " + type);
        }
        if (!components.contains("Transform")) throw std::runtime_error("Scene object has no Transform");
    }
    for (const auto& [id, parent] : parents) {
        std::set<std::string> chain{id};
        auto next = parent;
        while (!next.empty()) {
            if (!parents.contains(next) || !chain.insert(next).second)
                throw std::runtime_error("Scene parent is missing or hierarchy has a cycle");
            next = parents.at(next);
        }
    }
}
}

struct PlayerSceneSession::Impl final : IRuntimeMutation, IRuntimeInputProvider {
    PlayerRuntimeContext context;
    nexus::core::ProjectContext project;
    std::unique_ptr<Scene> scene;
    RuntimeBehaviorRegistry registry;
    RuntimeBehaviorWorld behaviors;
    RuntimeFixedStepClock clock;
    std::unique_ptr<nexus::physics::PhysicsRuntimeSession> physics;
    nexus::physics::PhysicsSceneBridge physics_bridge;
    nexus::input::InputRouter router;
    nexus::input::InputActionRuntime actions;
    nexus::input::InputSystem* host_input = nullptr; // Synchronous host, detached before window teardown.
    nexus::input::InputActionRuntime& action_runtime() { return host_input ? host_input->actions() : actions; }
    nexus::input::InputRouter& input_router() { return host_input ? host_input->router() : router; }
    nexus::input::InputActionSnapshot input;
    ui::RuntimeUiSession ui_session;
    ui::UIRuntimeLayoutSystem layout;
    ui::RuntimeUIPointerEventSystem pointer_events;
    ui::RuntimeUIKeyboardEventSystem keyboard_events;
    DotNetHost dotnet;
    std::unique_ptr<PublishedScriptAssemblyCatalog> catalog;
    std::unique_ptr<CSharpScriptRuntime> scripts;
    bool active = false;
    bool paused = false, step_pending = false;
    std::uint64_t session = 0;
    std::uint64_t epoch = 1;
    std::uint64_t frame = 0;
    std::uint64_t contacts_received = 0;
    double dropped_time = 0;
    RuntimeBehaviorResult apply(const RuntimeMutationRequest& request) override {
        return apply_scene_runtime_mutation(*scene, request, active);
    }
    std::optional<Transform> read_local_transform(const GameObjectId& id) const override {
        const auto* object = scene->game_object(id);
        const auto* transform = object ? object->component<TransformComponent>() : nullptr;
        return transform ? std::optional<Transform>(transform->local_transform()) : std::nullopt;
    }
    bool capture_runtime_input(InputActionSnapshot& output) override { output = input; return active; }
};
PlayerSceneSession::PlayerSceneSession() : impl_(std::make_unique<Impl>()) {}
PlayerSceneSession::~PlayerSceneSession() { shutdown(); }
fs::path player_user_data_root(const PlayerRuntimeContext& context) {
    std::string identity = context.scene_mode ? context.project_uuid : "ClearOnly";
    if (identity.empty() || identity.size() > 128 || identity.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") != std::string::npos)
        throw std::runtime_error("ProjectUuid is unsafe for a user-data directory");
    PWSTR directory = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &directory)))
        throw std::runtime_error("Cannot resolve Windows LocalAppData");
    const fs::path base(directory);
    CoTaskMemFree(directory);
    const auto result = base / "NexusPlayer" / identity;
    if (inside(context.content_root, result) || inside(result, context.content_root))
        throw std::runtime_error("User data directory overlaps the Player installation");
    return result;
}
PlayerStartupResult PlayerSceneSession::load(const PlayerRuntimeContext& context, const fs::path& user_root) {
    if (impl_->scene) return {PlayerStartupStatus::InternalError, "Scene session is already loaded"};
    auto status = PlayerStartupStatus::InvalidAssetIndex;
    try {
        if (!context.scene_mode) return {PlayerStartupStatus::InvalidManifest, "Scene mode is required"};
        if (!user_root.is_absolute() || inside(context.content_root, user_root) || inside(user_root, context.content_root))
            return {PlayerStartupStatus::UserDataUnavailable, "User data must be outside the package"};
        auto index = nlohmann::json{};
        if (context.packaged_manifest) {
            const auto& manifest = *context.packaged_manifest;
            const auto verified = verify_player_data(manifest, context.data_root);
            if (!verified.success()) throw std::runtime_error(verified.message);
            if (manifest.project_uuid != context.project_uuid || manifest.startup_scene_uuid != context.startup_scene_uuid)
                throw std::runtime_error("Player context differs from its published manifest");
            index = {{"FormatVersion", 1}, {"ProjectUuid", manifest.project_uuid},
                {"Assets", nlohmann::json::array()}, {"Artifacts", nlohmann::json::array()}};
            for (const auto& resource : manifest.resources) {
                if (resource.storage == PlayerResourceStorage::Builtin) continue;
                const auto artifact = resource.storage == PlayerResourceStorage::Artifact;
                const auto relative = artifact ? resource.relative_path.lexically_relative("Artifacts") : resource.relative_path;
                index[artifact ? "Artifacts" : "Assets"].push_back({{"AssetUuid", resource.asset_uuid},
                    {"RelativePath", nexus::core::path_to_utf8(relative)}});
            }
        } else index = read_json(context.data_root / "AssetIndex.json");
        if (index.at("FormatVersion") != 1 || index.at("ProjectUuid") != context.project_uuid)
            throw std::runtime_error("AssetIndex version/project does not match PlayerManifest");
        RuntimeAssetRegistrySnapshot registries;
        registries.project_uuid = context.project_uuid;
        for (const bool artifact : {false, true}) {
            const auto root = artifact ? context.data_root / "Artifacts" : context.data_root;
            const auto& entries = index.at(artifact ? "Artifacts" : "Assets");
            if (!entries.is_array()) throw std::runtime_error("AssetIndex entries must be arrays");
            for (const auto& item : entries) {
                const auto relative = item.at("RelativePath").get<std::string>();
                const auto path = package_path(root, relative);
                AssetRegistryEntry entry;
                entry.handle.uuid = item.at("AssetUuid").get<std::string>();
                entry.relative_path = nexus::core::path_from_utf8(relative);
                entry.type = asset_type_from_extension(nexus::core::path_to_utf8(path.extension()));
                entry.missing = !fs::is_regular_file(path);
                std::string error;
                auto& registry = artifact ? registries.artifacts : registries.assets;
                if (registry.contains_uuid(entry.handle.uuid) || registry.contains_path(entry.relative_path) ||
                    registry.register_asset(entry, &error) != AssetRegistrationResult::Added)
                    throw std::runtime_error("Invalid/duplicate AssetIndex entry: " + error);
            }
        }
        auto dependency_path = context.data_root / "ArtifactRegistry.registry";
        if (!fs::exists(dependency_path))
            dependency_path = context.data_root / "ArtifactRegistry.nregistry";
        if (context.packaged_manifest) {
            for (const auto& resource : context.packaged_manifest->resources) {
                if (resource.storage != PlayerResourceStorage::Artifact) continue;
                nexus::assets::PersistentArtifactEntry dependency;
                dependency.uuid = resource.asset_uuid;
                dependency.type = resource.type;
                dependency.relative_path = resource.relative_path.lexically_relative("Artifacts");
                dependency.dependencies = resource.dependencies;
                dependency.format_version = resource.format_version;
                registries.dependencies.upsert(std::move(dependency));
            }
        } else if (fs::exists(dependency_path)) {
            std::string error;
            if (!inside(context.data_root, dependency_path) || !registries.dependencies.load(dependency_path, &error))
                throw std::runtime_error("Packaged Artifact Registry is invalid: " + error);
            for (const auto& [uuid, entry] : registries.dependencies.entries()) {
                (void)package_path(context.data_root / "Artifacts", nexus::core::path_to_utf8(entry.relative_path));
                if (!entry.source_path.empty())
                    (void)package_path(context.data_root, nexus::core::path_to_utf8(entry.source_path));
            }
        }
        status = PlayerStartupStatus::StartupSceneMissing;
        const auto* entry = registries.assets.find_by_uuid(context.startup_scene_uuid);
        if (!entry || entry->missing || entry->type != AssetType::Scene)
            throw std::runtime_error("Startup Scene UUID has no available Scene in AssetIndex");
        const auto scene_path = package_path(context.data_root, nexus::core::path_to_utf8(entry->relative_path));
        status = PlayerStartupStatus::InvalidScene;
        validate_scene_file(scene_path);
        auto project = make_player_data_context(context, user_root);
        std::string error;
        if (!project.valid(&error)) throw std::runtime_error(error);
        auto candidate = std::make_unique<Scene>();
        candidate->set_project_context(project);
        if (!candidate->asset_manager().install_runtime_registry_snapshot(project, std::move(registries), &error))
            throw std::runtime_error(error);
        if (!candidate->load_from_file(scene_path)) throw std::runtime_error("Scene loading failed");
        nexus::scene::SceneAuthoringSnapshot snapshot;
        auto capture = nexus::scene::capture_authoring_snapshot(*candidate, snapshot);
        if (!capture.success()) throw std::runtime_error(capture.diagnostic);
        const auto document = read_json(scene_path);
        if (snapshot.game_objects.size() != document.at("game_objects").size())
            throw std::runtime_error("Scene loader did not preserve the complete packaged object table");
        for (const auto& saved : document.at("game_objects")) {
            const auto id = GameObjectId::from_string(saved.at("id").get<std::string>());
            const auto found = std::find_if(snapshot.game_objects.begin(), snapshot.game_objects.end(),
                [&](const auto& object) { return object.id == id; });
            if (found == snapshot.game_objects.end() || found->components.size() != saved.at("components").size())
                throw std::runtime_error("Scene loader rejected one or more packaged components");
        }
        const auto valid = nexus::scene::validate_authoring_snapshot(snapshot);
        if (!valid.success()) throw std::runtime_error(valid.diagnostic);
        impl_->context = context;
        impl_->project = project;
        impl_->scene = std::move(candidate);
        return {};
    } catch (const std::exception& error) { return {status, error.what()}; }
}
nexus::core::ProjectContext make_player_data_context(const PlayerRuntimeContext& context, const fs::path& user_root) {
    if (!context.scene_mode || !context.data_root.is_absolute() || !user_root.is_absolute() ||
        inside(context.content_root, user_root) || inside(user_root, context.content_root))
        throw std::runtime_error("Player data/user context is invalid or overlaps the installation");
    nexus::core::ProjectContext project;
    project.runtime_read_only = true;
    project.project_uuid = context.project_uuid; project.project_name = context.product_name;
    project.project_root = context.data_root; project.assets_root = context.data_root;
    project.project_file = context.data_root / "AssetIndex.json";
    project.packaged_artifact_root = context.data_root / "Artifacts";
    project.logs_root = user_root / "Logs"; project.temp_root = user_root / "Temp";
    std::string error;
    if (!project.valid(&error)) throw std::runtime_error(error);
    return project;
}
PlayerStartupResult PlayerSceneSession::start() {
    auto& p = *impl_;
    if (p.active) return {};
    if (!p.scene) return {PlayerStartupStatus::InvalidScene, "No Startup Scene loaded"};
    try {
        static std::atomic<std::uint64_t> next_session{1};
        p.session = next_session.fetch_add(1);
        p.contacts_received = 0;
        p.scene->begin_play_runtime(++p.epoch, p.session);
        p.active = true;
        // A reused window host must not retain the previous package's bindings.
        p.action_runtime() = nexus::input::InputActionRuntime{};
        if (!p.context.input_asset_uuid.empty()) {
            const auto* entry = p.scene->asset_manager().asset_registry().find_by_uuid(p.context.input_asset_uuid);
            if (!entry || entry->type != AssetType::InputAction || entry->missing) throw std::runtime_error("Input Action UUID missing");
            nexus::input::InputActionAsset asset;
            const auto result = InputActionAssetSerializer::load(p.project, package_path(p.context.data_root, nexus::core::path_to_utf8(entry->relative_path)), asset);
            std::string error;
            if (!result.success() || !p.action_runtime().set_asset(asset, {}, &error)) throw std::runtime_error("Cannot load Input Actions: " + error);
        }
        p.keyboard_events.configure(p.action_runtime(), 1);
        // Publish a valid empty/current input before Awake, including headless tests.
        nexus::input::build_input_action_snapshot_into(p.input, p.context.project_uuid, p.session, p.input_router().input_generation(), 1, 1, p.action_runtime(), false);
        nexus::physics::PhysicsWorldScope scope{p.context.project_uuid, {p.context.startup_scene_uuid}, PlaySessionGeneration{p.session}, RuntimeEpoch{p.epoch}};
        p.physics = std::make_unique<nexus::physics::PhysicsRuntimeSession>(scope);
        if (!p.physics->initialize().success() || !p.physics_bridge.reconcile(*p.scene, *p.physics).success()) throw std::runtime_error("Player Physics initialization failed");
        bool needs_scripts = false;
        for (const auto& object : p.scene->game_objects()) if (object->component<nexus::scene::ScriptComponent>()) needs_scripts = true;
        RuntimeScriptBinding binding;
        if (needs_scripts || !p.context.dotnet_runtime_version.empty()) {
            if (p.context.dotnet_runtime_version.empty()) throw std::runtime_error("Scene has scripts but no packaged ScriptRuntime");
            RuntimeResourcePaths paths;
            paths.installation_root = p.context.content_root;
            paths.dotnet_root = p.context.data_root / "DotNet";
            paths.hostfxr_path = package_path(p.context.data_root, "DotNet/host/fxr/" + p.context.dotnet_runtime_version + "/hostfxr.dll");
            paths.managed_assemblies_root = p.context.data_root / "Managed";
            paths.script_host_assembly = package_path(p.context.data_root, "Managed/Nexus.ScriptHost.dll");
            paths.script_host_runtime_config = package_path(p.context.data_root, "Managed/Nexus.ScriptHost.runtimeconfig.json");
            const auto host = p.dotnet.initialize(paths);
            if (!host.success()) throw std::runtime_error(host.diagnostic);
            ScriptCompilationSnapshot assembly;
            assembly.project_uuid = p.context.project_uuid; assembly.project_generation = 1;
            assembly.compile_generation = p.context.script_generation;
            assembly.assembly_path = package_path(p.context.data_root, p.context.script_assembly_path);
            assembly.manifest_path = package_path(p.context.data_root, p.context.script_manifest_path);
            assembly.available = true;
            if (!fs::is_regular_file(assembly.assembly_path) || !fs::is_regular_file(assembly.manifest_path)) throw std::runtime_error("Published Script Assembly/Manifest missing");
            p.catalog = std::make_unique<PublishedScriptAssemblyCatalog>(assembly);
            p.scripts = std::make_unique<CSharpScriptRuntime>(p.context.project_uuid, *p.catalog, p.dotnet.create_script_host());
            if (!p.scripts->begin_play(p.context.script_generation).success()) throw std::runtime_error("Published Script Assembly initialization failed");
            binding = {p.scripts.get(), p.context.script_generation};
        }
        ui::UiScope ui_scope;
        ui_scope.project_uuid = p.context.project_uuid; ui_scope.scene_identity = {p.context.startup_scene_uuid};
        // Existing UI identity contract first establishes the loaded document
        // baseline. This creates no Editor Scene or editing services.
        ui_scope.authoring_generation = AuthoringScopeGeneration{1};
        const auto baseline = p.ui_session.begin_authoring(ui_scope);
        if (!baseline.success()) throw std::runtime_error(std::string(baseline.diagnostic));
        ui_scope.play_session_generation = PlaySessionGeneration{p.session}; ui_scope.runtime_epoch = RuntimeEpoch{p.epoch};
        if (!p.ui_session.begin_play(ui_scope).success()) throw std::runtime_error("Runtime UI session failed");
        register_builtin_runtime_behaviors(p.registry);
        register_builtin_validation_behaviors(p.registry);
        p.behaviors.set_input_provider(&p);
        nexus::physics::PhysicsScriptAccess access(*p.scene, *p.physics);
        p.behaviors.set_physics_provider(&access);
        struct ClearProvider { RuntimeBehaviorWorld& world; ~ClearProvider() { world.set_physics_provider(nullptr); } } clear{p.behaviors};
        auto result = p.behaviors.initialize(*p.scene, p.registry,
            {p.context.project_uuid, {p.context.startup_scene_uuid}, PlaySessionGeneration{p.session}, RuntimeEpoch{p.epoch}}, p,
            [](std::string_view trace) { NEXUS_TRACE("PlayerBehavior: {}", trace); }, binding);
        p.behaviors.set_physics_provider(nullptr);
        if (!result.success()) throw std::runtime_error(result.diagnostic);
        return {};
    } catch (const std::exception& error) { shutdown(); return {PlayerStartupStatus::InternalError, error.what()}; }
}
PlayerStartupResult PlayerSceneSession::start(nexus::input::InputSystem& input) {
    if (impl_->active && impl_->host_input != &input)
        return {PlayerStartupStatus::InternalError, "Cannot replace a running Player input host"};
    impl_->host_input = &input;
    auto result = start();
    if (!result.success() && !impl_->active) impl_->host_input = nullptr;
    return result;
}
bool PlayerSceneSession::pause_runtime() noexcept {
    if (!impl_->active) return false;
    if (impl_->paused) return true;
    impl_->paused = true; impl_->step_pending = false; impl_->clock.reset(); return true;
}
bool PlayerSceneSession::resume_runtime() noexcept {
    if (!impl_->active) return false;
    if (!impl_->paused) return true;
    impl_->paused = false; impl_->step_pending = false; impl_->clock.reset(); return true;
}
bool PlayerSceneSession::step_runtime() noexcept {
    if (!impl_->active || !impl_->paused || impl_->step_pending) return false;
    impl_->step_pending = true; return true;
}
void PlayerSceneSession::tick(const nexus::input::InputDeviceState& device, float delta, unsigned width, unsigned height) {
    auto& p = *impl_;
    if (!p.active) return;
    nexus::input::PlayerInputRoutingContext routing;
    routing.runtime_active = true; routing.session_generation = p.session; routing.viewport_size_valid = width && height;
    routing.paused = p.paused; routing.stepping = p.step_pending;
    routing.pointer_position_pixels = device.mouse_game_view_position();
    if (p.host_input) p.host_input->publish_device_snapshot(device);
    const auto& routed = p.host_input ? p.host_input->route_player_input(routing) : p.router.route_player_frame(device, routing);
    const bool ui_active = routed.ui_pointer_allowed && width && height && (!p.paused || p.step_pending);
    const ui::UiVec2 game_size{float(width), float(height)};
    const ui::UIPointerScope ui_scope{p.context.project_uuid, p.context.startup_scene_uuid,
        p.scene->lifetime_generation(), p.session, routed.input_generation};
    std::vector<ui::UIPointerEvent> pending_ui_events;
    std::vector<ui::UIKeyboardCandidate> button_candidates;
    bool consume_left = false;
    if (ui_active) {
        p.layout.update(ui::capture_scene_ui_layout_snapshot(*p.scene, p.context.project_uuid,
            p.context.startup_scene_uuid, p.epoch), game_size);
        auto commands = ui::build_ui_draw_commands(p.layout.entries(),
            ui::capture_scene_ui_image_visuals(*p.scene));
        ui::route_button_hit_targets(*p.scene, commands);
        for (const auto& command : commands) {
            const auto* owner = p.scene->game_object(command.game_object_id);
            const auto* button = owner ? owner->component<UIButtonComponent>() : nullptr;
            if (!button || !button->data().enabled || !button->data().interactable ||
                !command.active || command.color.a <= 0 ||
                !p.scene->game_object_active_in_hierarchy(owner->id())) continue;
            if (std::any_of(button_candidates.begin(), button_candidates.end(),
                [&](const auto& candidate) { return candidate.button_id == owner->id(); })) continue;
            button_candidates.push_back({owner->id(),
                {command.screen_rect.min.x + command.screen_rect.size.x * .5f,
                 command.screen_rect.min.y + command.screen_rect.size.y * .5f}});
        }
        auto pointer = p.pointer_events.evaluate(ui_scope, commands, game_size, routed);
        pending_ui_events = std::move(pointer.events);
        consume_left = pointer.consume_left_button;
    } else { p.pointer_events.reset(); p.keyboard_events.reset(); }
    const auto gameplay = consume_left ? routed.runtime.without_mouse_button(nexus::input::NexusMouseButton::Left) : routed.runtime;
    if (!p.paused || p.step_pending) p.action_runtime().evaluate(gameplay);
    nexus::input::build_input_action_snapshot_into(p.input, p.context.project_uuid, p.session, routed.input_generation, ++p.frame, 1, p.action_runtime(), routed.runtime_allowed);
    const auto keyboard = p.keyboard_events.evaluate(ui_scope, button_candidates, p.input, ui_active);
    if (keyboard.clicked.valid() && !std::any_of(pending_ui_events.begin(), pending_ui_events.end(),
        [&](const auto& event) { return event.type == ui::UIPointerEventType::Click && event.target == keyboard.clicked; }))
        pending_ui_events.push_back({ui::UIPointerEventType::Click, keyboard.clicked, keyboard.click_pixel, p.frame});
    if (keyboard.consume_submit || keyboard.consume_navigate)
        for (auto& action : p.input.actions)
            if ((keyboard.consume_submit && action.action_uuid_hash == p.keyboard_events.submit_action_hash()) ||
                (keyboard.consume_navigate && action.action_uuid_hash == p.keyboard_events.navigate_action_hash())) {
                action.flags = 0; action.value_x = action.value_y = 0;
            }
    std::vector<ui::UiButtonPresentation> button_visuals;
    for (const auto& object : p.scene->game_objects()) {
        if (!object) continue;
        const auto* button = object->component<UIButtonComponent>();
        if (!button) continue;
        button_visuals.push_back({object->id(), ui::resolve_button_visual_state(object->id(),
            button->data().enabled && button->data().interactable && p.scene->game_object_active_in_hierarchy(object->id()),
            p.pointer_events.pressed_target(), p.pointer_events.hovered_target(), keyboard.pressed, keyboard.selected)});
    }
    p.scene->set_runtime_ui_button_presentation(std::move(button_visuals));
    if (p.paused && !p.step_pending) return;
    const bool fresh_input = p.input_router().consume_runtime_frame(p.session).has_value();
    if (!fresh_input)
        for (auto& action : p.input.actions) action.flags &= static_cast<std::uint8_t>(nexus::input::InputActionSnapshotFlag::Pressed);
    const bool stepping = p.step_pending;
    p.step_pending = false;
    delta = stepping ? p.clock.fixed_delta() : (std::isfinite(delta) && delta > 0 ? delta : 0);
    const auto play = PlaySessionGeneration{p.session}; const auto epoch = RuntimeEpoch{p.epoch};
    nexus::physics::PhysicsScriptAccess access(*p.scene, *p.physics);
    p.behaviors.set_physics_provider(&access);
    struct ClearProvider { RuntimeBehaviorWorld& world; ~ClearProvider() { world.set_physics_provider(nullptr); } } clear{p.behaviors};
    p.physics_bridge.restore_authoritative_render_pose(*p.scene);
    if (!p.behaviors.begin_frame(*p.scene, p.registry, play, epoch).success())
        throw std::runtime_error("Player Behavior frame scope expired");
    if (!pending_ui_events.empty()) p.behaviors.dispatch_ui_pointer_events(*p.scene, pending_ui_events);
    const auto steps = stepping ? p.clock.consume_step() : p.clock.consume_frame(delta);
    for (unsigned i = 0; i < steps; ++i) {
        if (i > 0) {
            for (auto& action : p.input.actions) action.flags &= static_cast<std::uint8_t>(nexus::input::InputActionSnapshotFlag::Pressed);
            p.behaviors.refresh_runtime_input();
        }
        p.behaviors.fixed_update(play, epoch, p.clock.fixed_delta());
        if (!p.behaviors.commit_pending_mutations(*p.scene, p.registry).success())
            throw std::runtime_error("Player Runtime mutation commit failed");
        if (!p.physics_bridge.reconcile(*p.scene, *p.physics).success() || !p.physics->fixed_step(p.physics->scope(), p.physics->generation(), p.clock.fixed_delta()).success()) throw std::runtime_error("Player Physics step failed");
        p.physics_bridge.write_back_dynamic(*p.scene, *p.physics);
        auto contacts = p.physics->take_contact_events(p.physics->scope(), p.physics->generation());
        p.contacts_received += contacts.size();
        p.behaviors.dispatch_physics_events(*p.scene, contacts, p.physics->generation());
    }
    nexus::input::build_input_action_snapshot_into(p.input, p.context.project_uuid, p.session,
        routed.input_generation, p.frame, 1, p.action_runtime(), routed.runtime_allowed);
    if (keyboard.consume_submit || keyboard.consume_navigate)
        for (auto& action : p.input.actions)
            if ((keyboard.consume_submit && action.action_uuid_hash == p.keyboard_events.submit_action_hash()) ||
                (keyboard.consume_navigate && action.action_uuid_hash == p.keyboard_events.navigate_action_hash())) {
                action.flags = 0; action.value_x = action.value_y = 0;
            }
    if (!fresh_input)
        for (auto& action : p.input.actions) action.flags &= static_cast<std::uint8_t>(nexus::input::InputActionSnapshotFlag::Pressed);
    p.behaviors.refresh_runtime_input();
    p.behaviors.update(play, epoch, delta);
    p.scene->update(delta);
    p.behaviors.late_update(play, epoch, delta);
    p.behaviors.end_frame(*p.scene, p.registry);
    p.physics_bridge.apply_render_interpolation(*p.scene,
        stepping ? 1.0f : static_cast<float>(p.clock.accumulator() / p.clock.fixed_delta()));
    p.dropped_time += p.clock.take_dropped_seconds();
    if (p.frame % 120 == 0) {
        // Aggregate only; never write per-callback or per-contact Console messages.
        NEXUS_TRACE("PlayerRuntime session={} frame={} fixedSteps={} objects={} contacts={} droppedSeconds={}",
            p.session, p.frame, steps, p.scene->game_objects().size(), p.contacts_received, p.dropped_time);
        p.dropped_time = 0;
    }
    p.layout.update(ui::capture_scene_ui_layout_snapshot(*p.scene, p.context.project_uuid, p.context.startup_scene_uuid, p.epoch), {float(width), float(height)});
}
void PlayerSceneSession::stop_runtime() noexcept {
    auto& p = *impl_;
    if (!p.active) return;
    p.active = false;
    p.behaviors.set_physics_provider(nullptr);
    if (p.scene) p.scene->begin_stop_runtime(++p.epoch);
    // Behaviors must release subscriptions/instances while Scene, VM and Physics live.
    if (p.scene && p.physics) {
        nexus::physics::PhysicsScriptAccess access(*p.scene, *p.physics);
        p.behaviors.set_physics_provider(&access);
        p.behaviors.stop(*p.scene);
        p.behaviors.set_physics_provider(nullptr);
    } else if (p.scene) p.behaviors.stop(*p.scene);
    p.ui_session.invalidate(); p.layout.invalidate();
    p.pointer_events.reset(); p.keyboard_events.reset();
    if (p.scripts) { p.scripts->end_play(); p.scripts->shutdown(); p.scripts.reset(); }
    p.catalog.reset(); p.dotnet.shutdown();
    p.physics_bridge.clear();
    if (p.physics) { p.physics->shutdown(); p.physics.reset(); }
    p.input_router().invalidate_runtime(nexus::input::RuntimeInputInvalidationReason::Stop);
    p.action_runtime().reset();
    if (p.host_input) p.host_input->release_runtime_capture();
    p.host_input = nullptr;
    p.paused = p.step_pending = false; p.frame = 0; p.input = {}; p.clock.reset();
}
void PlayerSceneSession::shutdown() noexcept {
    stop_runtime();
    if (impl_->scene) { impl_->scene->cleanup(); impl_->scene.reset(); }
}
std::size_t PlayerSceneSession::object_count() const noexcept { return impl_->scene ? impl_->scene->game_objects().size() : 0; }
bool PlayerSceneSession::running() const noexcept { return impl_->active; }
std::uint64_t PlayerSceneSession::completed_physics_steps() const noexcept { return impl_->physics ? impl_->physics->completed_steps() : 0; }
std::optional<Transform> PlayerSceneSession::local_transform(const GameObjectId& id) const {
    return impl_->scene ? impl_->read_local_transform(id) : std::nullopt;
}
std::uint64_t PlayerSceneSession::contact_event_count() const noexcept { return impl_->contacts_received; }
nexus::runtime::RuntimeGameObjectCreateResult PlayerSceneSession::create_runtime_game_object(
    const nexus::runtime::RuntimeGameObjectCreateRequest& request) {
    if (!impl_->active) return {RuntimeBehaviorResult::failed("Player is not running", RuntimeBehaviorStatus::InvalidContext), {}};
    return impl_->behaviors.create_runtime_game_object(request);
}
nexus::runtime::RuntimeBehaviorResult PlayerSceneSession::submit_runtime_mutation(
    const nexus::runtime::RuntimeMutationRequest& request) {
    if (!impl_->active) return RuntimeBehaviorResult::failed("Player is not running", RuntimeBehaviorStatus::InvalidContext);
    return impl_->behaviors.apply(request);
}
std::uint64_t PlayerSceneSession::play_session_generation() const noexcept { return impl_->active ? impl_->session : 0; }
std::uint64_t PlayerSceneSession::runtime_epoch() const noexcept { return impl_->active ? impl_->epoch : 0; }
Scene& PlayerSceneSession::render_scene() {
    if (!impl_->scene) throw std::runtime_error("Player Scene is not loaded");
    return *impl_->scene;
}
const nexus::core::ProjectContext& PlayerSceneSession::data_context() const { return impl_->project; }
}

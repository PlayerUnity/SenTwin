#include "player/PlayerSceneSession.h"
#include "player/PlayerRuntimeContext.h"
#include "core/ProjectContext.h"
#include "core/Log.h"
#include "core/Utf8Path.h"
#include "input/InputDeviceState.h"
#include "input/InputSystem.h"
#include "assets/input/InputActionAssetSerializer.h"
#include "scene/TransformComponent.h"
#include "scene/ColliderComponent.h"
#include "scene/RigidbodyComponent.h"
#include "scene/BehaviorComponent.h"
#include "runtime/ValidationBehaviors.h"
#include "runtime/DotNetHost.h"
#include "scene/ScriptComponent.h"
#include "scene/Scene.h"
#include "BuildVersion.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#define NOMINMAX
#include <windows.h>
namespace fs = std::filesystem;
using namespace nexus::player;
using Json = nlohmann::json;
namespace {
void require(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
void save(const fs::path& file, const Json& data) { std::ofstream(file, std::ios::binary) << data.dump(2); }
std::map<fs::path, std::string> files(const fs::path& root) {
    std::map<fs::path, std::string> result;
    for (const auto& entry : fs::recursive_directory_iterator(root)) if (entry.is_regular_file()) {
        std::ifstream stream(entry.path(), std::ios::binary);
        result.emplace(entry.path().lexically_relative(root), std::string(std::istreambuf_iterator<char>(stream), {}));
    }
    return result;
}
struct Fixture {
    fs::path root = fs::temp_directory_path() / ("NexusPlayerScene-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
    Fixture() { fs::create_directories(root); }
    ~Fixture() { std::error_code error; fs::remove_all(root, error); }
};
struct Backend final : nexus::input::IPlatformInputBackend {
    nexus::input::InputDeviceState state;
    bool locked = false, captured = false;
    unsigned polls = 0;
    void begin_frame() override { state.begin_frame(); }
    void poll_platform_input() override { ++polls; }
    void end_frame() override { state.end_frame(); }
    void reset() override { state.reset(); }
    nexus::input::InputDeviceState snapshot() const override { return state; }
    bool set_cursor_capture(nexus::input::CursorCaptureMode mode) override {
        locked = mode == nexus::input::CursorCaptureMode::Locked; return true;
    }
    nexus::input::CursorCaptureMode cursor_capture() const noexcept override {
        return locked ? nexus::input::CursorCaptureMode::Locked : nexus::input::CursorCaptureMode::Free;
    }
    bool set_cursor_locked(bool value) override { locked = value; return true; }
    bool set_editor_mouse_capture(bool value) override { captured = value; return true; }
    bool cursor_locked() const noexcept override { return locked; }
    bool editor_mouse_capture() const noexcept override { return captured; }
};
}
int main(int argc, char** argv) {
    try {
        Fixture fixture;
        const auto package = fixture.root / nexus::core::path_from_utf8("中文 包");
        const auto data = package / "Data";
        const auto user = fixture.root / "User";
        fs::create_directories(data / "Scenes"); fs::create_directories(data / "Artifacts");
        Log::init(user / "Logs", "PlayerSceneTests", false);
        struct Logs { ~Logs() { Log::shutdown(); } } logs;
        PlayerRuntimeContext context;
        context.scene_mode = true; context.content_root = package; context.data_root = data;
        context.product_name = "测试"; context.project_uuid = "project-a";
        context.startup_scene_uuid = "startup-scene";
        // Diagnostic Manifest path is intentionally wrong: UUID index is authoritative.
        context.scenes = {{"startup-scene", "old-name.nscene", true}};
        Json index{{"FormatVersion", 1}, {"ProjectUuid", "project-a"},
            {"Assets", Json::array({{{"AssetUuid", "startup-scene"}, {"RelativePath", "Scenes/main.nscene"}}})},
            {"Artifacts", Json::array()}};
        save(data / "AssetIndex.json", index);
        const Json scene{{"version", 5}, {"game_objects", Json::array({{
            {"id", "test-cube"}, {"parent_id", ""}, {"name", "中文 Cube"}, {"active", true},
            {"components", Json::array({{{"type", "Transform"},
                {"position", {0, 0, 0}}, {"rotation", {0, 0, 0}}, {"scale", {1, 1, 1}}}})}
        }})}};
        save(data / "Scenes/main.nscene", scene);
        const auto initial = files(package);
        PlayerSceneSession session;
        auto result = session.load(context, user);
        if (!result.success()) throw std::runtime_error(result.message);
        require(session.object_count() == 1 && !session.running(), "Scene not loaded transactionally by UUID");
        result = session.start();
        if (!result.success()) throw std::runtime_error("Runtime start failed: " + result.message);
        require(session.running(), "Runtime start failed");
        require(session.start().success(), "Duplicate start failed");
        nexus::input::InputDeviceState input;
        session.tick(input, 1.0f / 60.0f, 1280, 720);
        require(session.completed_physics_steps() == 1, "Player did not execute one fixed step");
        require(!session.step_runtime(), "Step accepted while playing");
        require(session.pause_runtime(), "Pause rejected");
        session.tick(input, 1.0f, 1280, 720);
        require(session.completed_physics_steps() == 1, "Paused Player advanced Physics");
        require(session.step_runtime() && !session.step_runtime(), "Duplicate Step accepted");
        session.tick(input, 10.0f, 1280, 720);
        require(session.completed_physics_steps() == 2, "Step did not run exactly one fixed step");
        session.tick(input, 1.0f, 1280, 720);
        require(session.completed_physics_steps() == 2, "Step did not return to Pause");
        require(session.resume_runtime(), "Resume rejected");
        session.tick(input, 10.0f, 1280, 720);
        require(session.completed_physics_steps() == 10, "Maximum fixed-step budget not respected");
        session.shutdown(); session.shutdown();
        require(!session.running() && session.object_count() == 0, "Shutdown retained Scene/Runtime");
        session.tick(input, 1.0f, 1280, 720);
        require(session.completed_physics_steps() == 0, "Stopped Player continued physics");
        require(files(package) == initial, "Player wrote to published Data");
        require(!fs::exists(data / "Assets") && !fs::exists(data / "Library") && !fs::exists(data / "ProjectSettings"), "Player bootstrapped editor project directories");
        PlayerSceneSession failed_runtime;
        auto missing_input = context; missing_input.input_asset_uuid = "missing-input";
        require(failed_runtime.load(missing_input, user).success(), "Scene with missing runtime input did not load");
        require(!failed_runtime.start().success() && !failed_runtime.running() && failed_runtime.object_count() == 0,
            "Runtime initialization failure did not roll back Scene");
        failed_runtime.shutdown();
        auto missing_vm = context; missing_vm.dotnet_runtime_version = "10.0.0";
        require(failed_runtime.load(missing_vm, user).success(), "Scene session could not reopen after rollback");
        require(!failed_runtime.start().success() && failed_runtime.object_count() == 0, "Missing packaged VM did not roll back");
        require(files(package) == initial, "Failed runtime initialization modified Data");
        PlayerSceneSession missing;
        fs::remove(data / "Scenes/main.nscene");
        require(missing.load(context, user).status == PlayerStartupStatus::StartupSceneMissing, "Missing Scene classification failed");
        save(data / "Scenes/main.nscene", {{"version", 999}, {"game_objects", Json::array()}});
        require(missing.load(context, user).status == PlayerStartupStatus::InvalidScene, "Future Scene version accepted");
        std::ofstream(data / "Scenes/main.nscene") << "{corrupt";
        require(missing.load(context, user).status == PlayerStartupStatus::InvalidScene && missing.object_count() == 0, "Corrupt Scene partially committed");
        auto cyclic = scene; cyclic["game_objects"][0]["parent_id"] = "test-cube";
        save(data / "Scenes/main.nscene", cyclic);
        require(missing.load(context, user).status == PlayerStartupStatus::InvalidScene, "Cyclic Scene accepted");
        save(data / "Scenes/main.nscene", scene);
        auto duplicate = index; duplicate["Assets"].push_back(index["Assets"][0]);
        save(data / "AssetIndex.json", duplicate);
        require(missing.load(context, user).status == PlayerStartupStatus::InvalidAssetIndex, "Duplicate asset UUID accepted");
        index["ProjectUuid"] = "project-b"; save(data / "AssetIndex.json", index);
        require(missing.load(context, user).status == PlayerStartupStatus::InvalidAssetIndex, "Project isolation failed");
        require(missing.load(context, data / "Logs").status == PlayerStartupStatus::UserDataUnavailable, "Package writable root accepted");
        nexus::core::ProjectContext readonly;
        readonly.runtime_read_only = true;
        std::string error;
        require(!readonly.ensure_writable_directories(&error) && !error.empty(), "Readonly bootstrap allowed");
        Scene readonly_scene;
        readonly_scene.set_project_context(readonly);
        const auto forbidden_save = data / "must-not-save.nscene";
        require(!readonly_scene.save_to_file(forbidden_save) && !fs::exists(forbidden_save), "Readonly Scene save allowed");
        // A published input asset, real Jolt gravity/collision, and Runtime mutation
        // run together through the Player host rather than an Editor routing context.
        index["ProjectUuid"] = "project-a";
        index["Assets"].push_back({{"AssetUuid", "player-input"}, {"RelativePath", "Gameplay.ninput"}});
        save(data / "AssetIndex.json", index);
        auto input_asset = nexus::assets::make_default_input_action_asset("player-input");
        std::string input_bytes;
        require(nexus::assets::InputActionAssetSerializer::serialize_to_utf8(
            make_player_data_context(context, user), input_asset, input_bytes).success(), "Input serialization failed");
        std::ofstream(data / "Gameplay.ninput", std::ios::binary) << input_bytes;
        Scene authoring;
        authoring.create_empty_scene();
        auto& ground = authoring.create_game_object("Ground");
        ground.add_component<TransformComponent>()->local_position().y = -0.5f;
        ground.add_component<BoxColliderComponent>()->set_size({20, 1, 20});
        auto& falling = authoring.create_game_object("Falling Cube");
        falling.add_component<TransformComponent>()->local_position().y = 3;
        falling.add_component<BoxColliderComponent>(); falling.add_component<RigidbodyComponent>();
        const auto falling_id = falling.id();
        auto& spawner = authoring.create_game_object("Runtime Spawner");
        spawner.add_component<TransformComponent>();
        spawner.add_component<nexus::scene::BehaviorComponent>(
            nexus::scene::BehaviorTypeId{nexus::runtime::kSpawnerBehaviorTypeId}, true,
            std::vector<nexus::scene::SerializedBehaviorProperty>{});
        require(authoring.save_to_file(data / "Scenes/main.nscene"), "Physics test Scene save failed");
        const auto physics_initial = files(package);
        Backend backend; nexus::input::InputSystem system(backend);
        PlayerSceneSession physics_player;
        auto input_context = context; input_context.input_asset_uuid = "player-input";
        require(physics_player.load(input_context, user).success(), "Physics Player load failed");
        require(physics_player.start(system).success(), "Physics Player start failed");
        auto host_frame = [&](float delta) {
            system.begin_input_frame(); system.poll_platform_input(); system.publish_device_snapshot();
            physics_player.tick(system.device_snapshot(), delta, 800, 600); system.end_input_frame();
        };
        backend.state.set_window_focused(true);
        backend.state.set_key(nexus::input::NexusKey::W, true);
        host_frame(1.0f / 60.0f);
        require(system.router().last_frame().runtime_allowed && !system.router().last_frame().editor_shortcuts_allowed &&
            !system.router().last_frame().scene_camera_allowed, "Player borrowed Editor input routing");
        const auto* move = system.actions().find_by_name("Move");
        require(move && move->axis2d.y > 0.9f, "Project .ninput WASD Binding did not evaluate");
        require(physics_player.object_count() > authoring.game_objects().size(), "Runtime Spawner did not commit creation");
        backend.locked = backend.captured = true;
        const auto input_generation = system.router().input_generation();
        backend.state.set_window_focused(false); host_frame(1.0f / 60.0f);
        require(!backend.locked && !backend.captured && !system.router().last_frame().runtime_allowed &&
            system.router().input_generation() > input_generation, "Focus loss did not release capture/input generation");
        require(!system.router().last_frame().runtime.key_down(nexus::input::NexusKey::W), "Focus loss stuck W");
        move = system.actions().find_by_name("Move");
        require(move && move->axis2d == nexus::input::InputVector2{}, "Focus loss did not clear Gameplay Action value");
        backend.state.set_window_focused(true); backend.set_cursor_locked(true);
        host_frame(1.0f / 60.0f);
        require(backend.locked && system.router().last_frame().runtime_allowed, "Explicit recapture after focus recovery failed");
        for (int frame = 0; frame < 150; ++frame) host_frame(1.0f / 60.0f);
        const auto pose = physics_player.local_transform(falling_id);
        require(pose && pose->position.y > 0.35f && pose->position.y < 0.65f,
            "Jolt gravity/collision did not settle Cube on Static ground");
        require(physics_player.contact_event_count() > 0, "Player did not collect collision events");
        require(backend.polls == 153, "Host polled platform events more than once per frame");
        const auto created = physics_player.create_runtime_game_object({"Runtime child"});
        require(created.result.success() && !physics_player.local_transform(created.game_object_id), "Creation did not stay deferred");
        host_frame(1.0f / 60.0f);
        require(physics_player.local_transform(created.game_object_id).has_value(), "Runtime creation did not commit");
        nexus::runtime::RuntimeMutationRequest removal;
        removal.kind = nexus::runtime::RuntimeMutationRequest::Kind::RemoveGameObject;
        removal.target_id = created.game_object_id;
        removal.play_session_generation = nexus::runtime::PlaySessionGeneration{physics_player.play_session_generation()};
        removal.runtime_epoch = nexus::runtime::RuntimeEpoch{physics_player.runtime_epoch()};
        auto expired_removal = removal;
        expired_removal.runtime_epoch = nexus::runtime::RuntimeEpoch{physics_player.runtime_epoch() + 1};
        require(!physics_player.submit_runtime_mutation(expired_removal).success(), "Expired Player mutation accepted");
        require(physics_player.submit_runtime_mutation(removal).success(), "Runtime removal did not enqueue");
        host_frame(1.0f / 60.0f);
        require(!physics_player.local_transform(created.game_object_id), "Runtime removal did not commit");
        physics_player.shutdown(); physics_player.shutdown();
        require(!backend.locked && !backend.captured && physics_player.object_count() == 0,
            "Shutdown retained runtime objects or mouse capture");
        require(files(package) == physics_initial, "Runtime physics/mutations changed package files");
#ifdef NEXUS_PLAYER_TEST_DOTNET
        if (argc > 1 && std::string_view(argv[1]) == "--managed") {
            std::cout << "Player managed lifecycle: staging private runtime, compiling and executing real C#\n";
            const auto managed = data / "Managed";
            fs::create_directories(managed);
            fs::create_directories(data / "DotNet/shared/Microsoft.NETCore.App");
            fs::create_directories(data / "DotNet/host/fxr");
            const fs::path runtime_source(NEXUS_PLAYER_TEST_RUNTIME), fxr_source(NEXUS_PLAYER_TEST_FXR);
            fs::copy(runtime_source, data / "DotNet/shared/Microsoft.NETCore.App" / runtime_source.filename(),
                fs::copy_options::recursive);
            fs::copy(fxr_source, data / "DotNet/host/fxr" / fxr_source.filename(), fs::copy_options::recursive);
            for (const auto* name : {"Nexus.ScriptCore.dll", "Nexus.ScriptHost.dll", "Nexus.ScriptHost.runtimeconfig.json", "Nexus.ScriptHost.deps.json"})
                fs::copy_file(fs::path(NEXUS_PLAYER_TEST_MANAGED) / name, managed / name);
            const auto compile_project = fixture.root / "CompilationProject";
            fs::create_directories(compile_project / "Assets");
            const auto assemblies = compile_project / "Library/ScriptAssemblies";
            const auto source = compile_project / "Assets/PlayerProbe.cs";
            std::ofstream(source) << R"cs(
using System;
using Nexus.ScriptCore;
[ScriptTypeId("player.probe")]
public sealed class Probe : NexusBehaviour {
    public override void Awake() { _ = Input.ReadVector2("Gameplay/Move"); Debug.Log("player.awake"); }
    public override void Start() { Debug.Log("player.start"); }
    public override void FixedUpdate() { Debug.Log("player.fixed"); }
    public override void Update() { _ = Input.ReadVector2("Gameplay/Move"); Debug.Log("player.update"); }
    public override void OnCollisionEnter(Collision collision) { Debug.Log("player.collision"); }
    public override void OnDisable() { Debug.Log("player.disable"); }
    public override void OnDestroy() { Debug.Log("player.destroy"); }
}
[ScriptTypeId("player.failure")]
public sealed class Failure : NexusBehaviour {
    public override void Update() { Debug.Log("player.failure"); throw new Exception("isolated player probe"); }
}
)cs";
            const auto request = fixture.root / "compile.json";
            save(request, {{"projectUuid", context.project_uuid}, {"projectRoot", nexus::core::path_to_utf8(compile_project)},
                {"sources", Json::array({{{"assetUuid", "player-probe"}, {"path", nexus::core::path_to_utf8(source)}}})},
                {"scriptCoreAssemblyPath", nexus::core::path_to_utf8(managed / "Nexus.ScriptCore.dll")},
                {"outputDirectory", nexus::core::path_to_utf8(assemblies)}, {"requestGeneration", 1}, {"buildConfiguration", "Debug"}});
            const fs::path dotnet(NEXUS_PLAYER_TEST_DOTNET), compiler(NEXUS_PLAYER_TEST_COMPILER);
            std::wstring command = L"\"" + dotnet.wstring() + L"\" \"" + compiler.wstring() + L"\" \"" + request.wstring() + L"\"";
            STARTUPINFOW startup{}; startup.cb = sizeof(startup); PROCESS_INFORMATION process{};
            require(CreateProcessW(dotnet.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                nullptr, fixture.root.c_str(), &startup, &process), "Managed Player compiler launch failed");
            const auto wait = WaitForSingleObject(process.hProcess, 30000);
            DWORD code = 1; GetExitCodeProcess(process.hProcess, &code);
            if (wait != WAIT_OBJECT_0) { TerminateProcess(process.hProcess, 1); WaitForSingleObject(process.hProcess, 5000); }
            CloseHandle(process.hThread); CloseHandle(process.hProcess);
            require(wait == WAIT_OBJECT_0 && code == 0, "Managed Player compilation failed");
            for (const auto* name : {"ProjectScripts.dll", "ProjectScripts.pdb", "ScriptManifest.json"})
                fs::copy_file(assemblies / name, managed / name);
            falling.add_component<nexus::scene::ScriptComponent>("player-probe", "player.probe");
            auto& failure = authoring.create_game_object("Failing Script");
            failure.add_component<TransformComponent>();
            failure.add_component<nexus::scene::ScriptComponent>("player-probe", "player.failure");
            require(authoring.save_to_file(data / "Scenes/main.nscene"), "Managed Scene save failed");
            auto script_context = input_context;
            script_context.dotnet_runtime_version = NEXUS_PLAYER_TEST_RUNTIME_VERSION;
            script_context.script_generation = 1;
            script_context.script_assembly_path = "Managed/ProjectScripts.dll";
            script_context.script_manifest_path = "Managed/ScriptManifest.json";
            std::map<std::string, unsigned> callbacks;
            nexus::runtime::set_native_managed_log_handler([&](std::uint32_t, std::string_view message) { ++callbacks[std::string(message)]; });
            struct ClearLogs { ~ClearLogs() { nexus::runtime::set_native_managed_log_handler({}); } } clear_logs;
            PlayerSceneSession scripted;
            require(scripted.load(script_context, user).success(), "Managed Player Scene load failed");
            const auto started = scripted.start(system);
            if (!started.success()) throw std::runtime_error("Managed Player start: " + started.message);
            require(callbacks["player.awake"] == 1, "Managed Awake did not receive valid Input Snapshot");
            auto script_tick = [&](float delta) {
                system.begin_input_frame(); system.publish_device_snapshot();
                scripted.tick(system.device_snapshot(), delta, 800, 600); system.end_input_frame();
            };
            script_tick(1.0f / 60.0f);
            require(callbacks["player.start"] == 1 && callbacks["player.update"] == 1 && callbacks["player.fixed"] == 1,
                "Managed Start/FixedUpdate/Update lifecycle incorrect");
            scripted.pause_runtime(); script_tick(1.0f);
            require(callbacks["player.update"] == 1, "Pause advanced Managed Update");
            scripted.step_runtime(); script_tick(1.0f);
            require(callbacks["player.update"] == 2 && callbacks["player.fixed"] == 2, "Step advanced Managed callbacks more than once");
            scripted.resume_runtime();
            for (int frame = 0; frame < 150; ++frame) script_tick(1.0f / 60.0f);
            require(callbacks["player.failure"] == 1 && callbacks["player.update"] == 152,
                "Failing script was not isolated from remaining scripts");
            require(callbacks["player.collision"] >= 1, "Jolt event did not reach Managed collision callback");
            removal.target_id = falling_id;
            removal.play_session_generation = nexus::runtime::PlaySessionGeneration{scripted.play_session_generation()};
            removal.runtime_epoch = nexus::runtime::RuntimeEpoch{scripted.runtime_epoch()};
            require(scripted.submit_runtime_mutation(removal).success(), "Managed object removal did not enqueue");
            script_tick(1.0f / 60.0f);
            require(!scripted.local_transform(falling_id) && callbacks["player.update"] == 152 &&
                callbacks["player.disable"] == 1 && callbacks["player.destroy"] == 1,
                "Deleted script object continued updating or did not destroy safely");
            scripted.shutdown(); scripted.shutdown();
            require(callbacks["player.disable"] == 1 && callbacks["player.destroy"] == 1,
                "Managed teardown callbacks missing or duplicated");
        }
#endif
        std::cout << "Player Scene lifecycle, UUID, corruption, version, project isolation, read-only and shutdown checks passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

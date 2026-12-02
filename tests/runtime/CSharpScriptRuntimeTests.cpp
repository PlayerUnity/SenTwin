#include "runtime/CSharpScriptRuntime.h"

#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <vector>
#include <thread>

namespace {

using namespace sentwin::runtime;

bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

struct TemporaryDirectory {
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("sentwin-csharp-runtime-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    TemporaryDirectory() { std::filesystem::create_directories(path); }
    ~TemporaryDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

class CompilationQuery final
    : public sentwin::runtime::IScriptCompilationQuery {
public:
    sentwin::runtime::ScriptCompilationSnapshot
    script_compilation_snapshot() const override { return snapshot; }
    sentwin::runtime::ScriptCompilationSnapshot snapshot;
    int synchronous_compile_calls = 0;
};

class Mutation final : public IRuntimeMutation {
public:
    RuntimeBehaviorResult apply(const RuntimeMutationRequest&) override {
        return {};
    }
};

class ManagedHost final : public ICSharpScriptHost {
public:
    RuntimeBehaviorResult load_module(
        const std::filesystem::path& assembly,
        std::uint64_t generation) override {
        ++load_count;
        loaded_assembly = assembly;
        loaded_generation = generation;
        return load_failure
            ? RuntimeBehaviorResult::failed("expected load failure")
            : RuntimeBehaviorResult::ok();
    }

    CSharpHostInstanceResult create_instance(
        const std::string& type_id,
        const sentwin::scene::ScriptComponent&,
        const RuntimeBehaviorContext& context,
        std::uint64_t generation) override {
        ++create_count;
        created_type = type_id;
        created_play_session = context.play_session_generation.value();
        ManagedScriptInstanceHandle handle{next_handle++, generation};
        live_handles.insert(handle.value);
        return {ScriptResultStatus::Success, handle, {}};
    }

    RuntimeBehaviorResult invoke(
        ManagedScriptInstanceHandle handle,
        ScriptLifecycleCallback callback,
        RuntimeBehaviorContext&) override {
        calls.emplace_back(handle.value, callback);
        if (block_invocation.load()) {
            invocation_entered.store(true);
            while (block_invocation.load())
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (handle.value == throwing_handle && callback == throwing_callback)
            throw std::runtime_error("managed callback exploded");
        if (handle.value == failing_handle && callback == failing_callback)
        {
            auto result = RuntimeBehaviorResult::failed("managed callback failed");
            result.managed_stack = "at Player.Update() in 玩家.cs:line 12";
            result.interop_calls = 2;
            result.managed_alloc_bytes = 64;
            return result;
        }
        return {};
    }

    void release_instance(ManagedScriptInstanceHandle handle) noexcept override {
        ++release_count[handle.value];
        live_handles.erase(handle.value);
    }

    CSharpHostUnloadResult unload_module(
        std::uint64_t generation) noexcept override {
        ++unload_count;
        unloaded_generations.push_back(generation);
        if (!live_handles.empty())
            return {false, false,
                "Managed instances were still alive during unload"};
        if (unload_failure)
            return {false, false, unload_diagnostic.empty()
                ? "expected unload failure" : unload_diagnostic};
        return {true, unload_collected, unload_collected
            ? std::string{} : (unload_diagnostic.empty()
                ? "collectible context is still rooted"
                : unload_diagnostic)};
    }

    int load_count = 0;
    int create_count = 0;
    bool load_failure = false;
    bool unload_failure = false;
    bool unload_collected = true;
    std::string unload_diagnostic;
    int unload_count = 0;
    std::uint64_t next_handle = 1;
    std::uint64_t loaded_generation = 0;
    std::uint64_t created_play_session = 0;
    std::uint64_t failing_handle = 0;
    std::uint64_t throwing_handle = 0;
    ScriptLifecycleCallback failing_callback = ScriptLifecycleCallback::Update;
    ScriptLifecycleCallback throwing_callback = ScriptLifecycleCallback::Update;
    std::filesystem::path loaded_assembly;
    std::string created_type;
    std::vector<std::pair<std::uint64_t, ScriptLifecycleCallback>> calls;
    std::map<std::uint64_t, int> release_count;
    std::set<std::uint64_t> live_handles;
    std::vector<std::uint64_t> unloaded_generations;
    std::atomic_bool block_invocation{false};
    std::atomic_bool invocation_entered{false};
};

void publish(
    CompilationQuery& query,
    const TemporaryDirectory& temporary,
    std::uint64_t generation) {
    const auto output = temporary.path / "Library" / "ScriptAssemblies";
    std::filesystem::create_directories(output);
    query.snapshot.project_uuid = "project-csharp";
    query.snapshot.project_generation = 5;
    query.snapshot.compile_generation = generation;
    query.snapshot.assembly_path = output / "ProjectScripts.dll";
    query.snapshot.manifest_path = output / "ScriptManifest.json";
    query.snapshot.available = true;
    query.snapshot.latest_failed = false;
    std::ofstream(query.snapshot.assembly_path, std::ios::binary) << "assembly";
    std::ofstream(query.snapshot.manifest_path, std::ios::binary) <<
        nlohmann::json{
            {"projectUuid", "project-csharp"},
            {"generation", generation},
            {"sources", nlohmann::json::array({
                {{"assetUuid", "asset-player"}}})},
            {"types", nlohmann::json::array({
                {{"typeId", "game.Player"},
                 {"sourceAssetUuids", nlohmann::json::array({"asset-player"})}}})}
        }.dump(2);
}

RuntimeBehaviorContext valid_context(Mutation& mutation) {
    auto input = std::make_shared<sentwin::runtime::InputActionSnapshot>();
    input->project_uuid = "project-csharp";
    input->play_session_generation = 31;
    input->input_generation = 1;
    input->frame_sequence = 4;
    input->action_asset_generation = 1;
    input->game_view_focused = true;
    input->move_axis = {1.0f, 0.0f};
    RuntimeBehaviorContext context;
    context.project_uuid = "project-csharp";
    context.scene_identity = {"scene"};
    context.play_session_generation = sentwin::runtime::PlaySessionGeneration{31};
    context.runtime_epoch = sentwin::runtime::RuntimeEpoch{9};
    context.game_object_id = GameObjectId::generate();
    context.delta_time = 0.016f;
    context.fixed_delta_time = 0.02f;
    context.input = std::move(input);
    context.runtime_mutation = &mutation;
    return context;
}

} // namespace

int main() {
    bool passed = true;
    const std::array diagnostic_categories{
        ScriptDiagnosticCategory::RuntimeMissing,
        ScriptDiagnosticCategory::CompileError,
        ScriptDiagnosticCategory::AssemblyLoadFailed,
        ScriptDiagnosticCategory::TypeMissing,
        ScriptDiagnosticCategory::PropertyMigrationFailed,
        ScriptDiagnosticCategory::InstanceCreateFailed,
        ScriptDiagnosticCategory::CallbackException,
        ScriptDiagnosticCategory::GenerationExpired,
        ScriptDiagnosticCategory::UnloadFailed,
        ScriptDiagnosticCategory::ApiMisuse,
        ScriptDiagnosticCategory::Cancelled};
    for (const auto category : diagnostic_categories)
        passed &= require(
            std::string_view(script_diagnostic_category_name(category)) !=
                "ApiMisuse" || category == ScriptDiagnosticCategory::ApiMisuse,
            "ScriptDiagnostic category name mapping is incomplete");
    TemporaryDirectory temporary;
    CompilationQuery query;
    query.snapshot.project_uuid = "project-csharp";
    auto host = std::make_shared<ManagedHost>();
    CSharpScriptRuntime runtime("project-csharp", query, host);

    const auto pending = runtime.compile("asset-player", 7);
    passed &= require(pending.status == ScriptResultStatus::Pending &&
            host->load_count == 0 && query.synchronous_compile_calls == 0,
        "compile() must only query ScriptCompilationService and never compile synchronously");

    publish(query, temporary, 7);
    passed &= require(runtime.compile("asset-player", 7).success(),
        "published C# Script compilation was not queryable");
    passed &= require(runtime.compile("asset-player", 6).status ==
            ScriptResultStatus::GenerationExpired,
        "stale compilation generation was accepted");
    passed &= require(runtime.load("missing", "game.Player", 7).status ==
            ScriptResultStatus::AssetMissing,
        "missing Script Asset UUID was accepted");
    passed &= require(runtime.load("asset-player", "game.Missing", 7).status ==
            ScriptResultStatus::TypeMissing,
        "missing C# Script TypeId was accepted");

    auto loaded = runtime.load("asset-player", "game.Player", 7);
    passed &= require(loaded.success() && loaded.module->generation() == 7 &&
            loaded.module->asset_uuid() == "asset-player" &&
            loaded.module->type_id() == "game.Player" &&
            host->load_count == 1,
        "CSharpScriptModule did not preserve validated module identity");

    auto factory = std::dynamic_pointer_cast<CSharpScriptBehaviorFactory>(
        loaded.module->behavior_factory());
    Mutation mutation;
    auto context = valid_context(mutation);
    sentwin::scene::ScriptComponent component(
        "asset-player", "game.Player", true, {{"speed", 2.0f}});
    auto invalid_play_context = context;
    invalid_play_context.play_session_generation = {};
    passed &= require(!factory->create_instance(
            component, 7, invalid_play_context).success(),
        "create_instance() accepted an invalid Play Session");
    auto first = factory->create_instance(component, 7, context);
    auto second = factory->create_instance(component, 7, context);
    passed &= require(first.success() && second.success() &&
            first.handle != second.handle && host->created_play_session == 31,
        "create_instance() did not validate and preserve Play Session identity");
    sentwin::scene::ScriptComponent wrong_component("other", "game.Player");
    passed &= require(!factory->create_instance(
            wrong_component, 7, context).success(),
        "create_instance() accepted a mismatched ScriptComponent identity");

    const std::vector<ScriptLifecycleCallback> lifecycle_callbacks{
        ScriptLifecycleCallback::Awake, ScriptLifecycleCallback::Enable,
        ScriptLifecycleCallback::Start, ScriptLifecycleCallback::FixedUpdate,
        ScriptLifecycleCallback::Update, ScriptLifecycleCallback::LateUpdate,
        ScriptLifecycleCallback::Disable, ScriptLifecycleCallback::Destroy};
    for (const auto callback : lifecycle_callbacks)
        passed &= require(factory->invoke(first.handle, callback, context).success(),
            "Script lifecycle callback mapping failed");
    passed &= require(host->calls.size() == lifecycle_callbacks.size(),
        "Not all ScriptLifecycleCallbacks reached the Managed host");

    host->failing_handle = second.handle.value;
    const auto failed = factory->invoke(
        second.handle, ScriptLifecycleCallback::Update, context);
    const auto calls_after_failure = host->calls.size();
    const auto disabled = factory->invoke(
        second.handle, ScriptLifecycleCallback::LateUpdate, context);
    passed &= require(!failed.success() && disabled.success() &&
            failed.managed_stack.find("Player.Update") != std::string::npos &&
            host->calls.size() == calls_after_failure &&
            factory->invoke(first.handle, ScriptLifecycleCallback::Update,
                context).success(),
        "one Managed Script failure did not remain isolated to its instance");

    host->throwing_handle = first.handle.value;
    const auto exception = factory->invoke(
        first.handle, ScriptLifecycleCallback::Update, context);
    passed &= require(!exception.success() &&
            exception.diagnostic.find("managed callback exploded") !=
                std::string::npos && exception.script_diagnostic &&
            exception.script_diagnostic->category ==
                ScriptDiagnosticCategory::CallbackException &&
            runtime.statistics().managed_tick_ms >= 0.0 &&
            runtime.statistics().interop_calls >= host->calls.size() &&
            runtime.statistics().managed_alloc_bytes == 64 &&
            runtime.statistics().exception_count == 2 &&
            runtime.statistics().loaded_context_count == 1,
        "Managed exception was not converted to RuntimeBehaviorResult");

    factory->release_instance(first.handle);
    factory->release_instance(first.handle);
    passed &= require(host->release_count[first.handle.value] == 1,
        "release_instance() was not idempotent");

    factory->release_instance(second.handle);
    publish(query, temporary, 8);
    auto replacement = runtime.load("asset-player", "game.Player", 8);
    const auto expired_generation = factory->invoke(
        second.handle, ScriptLifecycleCallback::Update, context);
    if (!replacement.success())
        std::cerr << "replacement diagnostic: " << replacement.diagnostic << '\n';
    if (expired_generation.status != RuntimeBehaviorStatus::AsyncResultExpired)
        std::cerr << "expired status: " << static_cast<int>(expired_generation.status)
                  << " diagnostic: " << expired_generation.diagnostic << '\n';
    passed &= require(replacement.success() &&
            expired_generation.status == RuntimeBehaviorStatus::AsyncResultExpired,
        "old CSharpScriptModule generation did not return AsyncResultExpired");
    auto adapter_factory = std::dynamic_pointer_cast<CSharpScriptBehaviorFactory>(
        replacement.module->behavior_factory());
    sentwin::scene::ScriptComponent adapter_component(
        "asset-player", "game.Player", true, {{"speed", 2.0f}});
    auto adapter = create_script_behavior_adapter(
        replacement.module, std::move(adapter_component), 8);
    RuntimeBehaviorLifecycle lifecycle(*adapter);
    passed &= require(lifecycle.synchronize_enabled(context, true, true).success() &&
            lifecycle.update(context).success() &&
            lifecycle.destroy(context).success(),
        "CSharpScriptRuntime did not integrate with ScriptBehaviorAdapter");
    (void)adapter_factory;

    passed &= require(runtime.begin_play(8).success(),
        "CSharpScriptRuntime could not pin the loaded generation for Play");
    const int loads_before_play_save = host->load_count;
    const int unloads_before_play_save = host->unload_count;
    publish(query, temporary, 9);
    passed &= require(runtime.synchronize_compilation().success() &&
            runtime.reload_snapshot().state ==
                CSharpReloadState::PendingReload &&
            runtime.reload_snapshot().loaded_generation == 8 &&
            runtime.reload_snapshot().pending_generation == 9 &&
            host->load_count == loads_before_play_save &&
            host->unload_count == unloads_before_play_save,
        "Compilation during Play replaced or unloaded the running assembly");
    const auto pending_load = runtime.load(
        "asset-player", "game.Player", 9);
    passed &= require(pending_load.status == ScriptResultStatus::Pending &&
            host->load_count == loads_before_play_save,
        "Play-time load did not remain PendingReload");
    passed &= require(runtime.end_play().success() &&
            runtime.reload_snapshot().state == CSharpReloadState::Ready &&
            runtime.reload_snapshot().loaded_generation == 9 &&
            runtime.reload_snapshot().pending_generation == 0 &&
            host->unload_count == unloads_before_play_save + 1 &&
            host->load_count == loads_before_play_save + 1,
        "Stop did not unload the old context and load the pending generation");

    passed &= require(runtime.begin_play(9).success(),
        "Second Play Session could not pin its generation");
    publish(query, temporary, 10);
    passed &= require(runtime.synchronize_compilation().success(),
        "First continuous Play compilation was not staged");
    publish(query, temporary, 11);
    passed &= require(runtime.synchronize_compilation().success() &&
            runtime.reload_snapshot().pending_generation == 11,
        "Newer continuous compilation did not replace the older pending result");
    const auto newest_snapshot = query.snapshot;
    query.snapshot.compile_generation = 10;
    passed &= require(!runtime.synchronize_compilation().success() &&
            runtime.reload_snapshot().pending_generation == 11,
        "Older asynchronous compilation result replaced a newer Generation");
    query.snapshot = newest_snapshot;
    host->unload_collected = false;
    host->unload_diagnostic =
        "Static event retained collectible AssemblyLoadContext";
    const int loads_before_leak = host->load_count;
    const int unloads_before_leak = host->unload_count;
    const auto leaked = runtime.end_play();
    passed &= require(!leaked.success() &&
            leaked.script_diagnostic &&
            leaked.script_diagnostic->category ==
                ScriptDiagnosticCategory::UnloadFailed &&
            runtime.reload_snapshot().state ==
                CSharpReloadState::UnloadFailed &&
            runtime.reload_snapshot().reload_blocked &&
            runtime.reload_snapshot().diagnostic.find("Static event") !=
                std::string::npos &&
            host->load_count == loads_before_leak &&
            host->unload_count == unloads_before_leak + 1,
        "Static-event leak was not reported as a bounded unload failure");
    publish(query, temporary, 12);
    passed &= require(!runtime.synchronize_compilation().success() &&
            host->load_count == loads_before_leak &&
            host->unload_count == unloads_before_leak + 1,
        "Unload failure allowed later generations to accumulate modules");
    (void)runtime.shutdown();
    passed &= require(host->unload_count == unloads_before_leak + 1,
        "Shutdown retried a blocked collectible context indefinitely");

    CompilationQuery timeout_query;
    auto timeout_host = std::make_shared<ManagedHost>();
    CSharpScriptRuntime timeout_runtime(
        "project-csharp", timeout_query, timeout_host);
    publish(timeout_query, temporary, 19);
    auto timeout_module = timeout_runtime.load(
        "asset-player", "game.Player", 19);
    auto timeout_factory = std::dynamic_pointer_cast<
        CSharpScriptBehaviorFactory>(timeout_module.module->behavior_factory());
    auto timeout_instance = timeout_factory->create_instance(
        component, 19, context);
    timeout_host->block_invocation.store(true);
    std::thread active_call([&] {
        (void)timeout_factory->invoke(
            timeout_instance.handle, ScriptLifecycleCallback::Update, context);
    });
    for (int attempt = 0;
         attempt < 1000 && !timeout_host->invocation_entered.load(); ++attempt)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const auto timed_shutdown = timeout_runtime.shutdown_for(
        std::chrono::milliseconds(1));
    passed &= require(!timed_shutdown.success() &&
            timed_shutdown.diagnostic.find("active Managed Script calls") !=
                std::string::npos &&
            timeout_runtime.reload_snapshot().state !=
                CSharpReloadState::Shutdown &&
            timeout_host->unload_count == 0,
        "Shutdown forcibly released an active Managed Script invocation");
    timeout_host->block_invocation.store(false);
    active_call.join();
    timeout_factory->release_instance(timeout_instance.handle);
    passed &= require(timeout_runtime.shutdown().success() &&
            timeout_host->unload_count == 1,
        "Managed Runtime did not close safely after the active call completed");

    CompilationQuery shutdown_query;
    auto shutdown_host = std::make_shared<ManagedHost>();
    CSharpScriptRuntime shutdown_runtime(
        "project-csharp", shutdown_query, shutdown_host);
    publish(shutdown_query, temporary, 20);
    passed &= require(shutdown_runtime.synchronize_compilation().success() &&
            shutdown_runtime.shutdown().success() &&
            shutdown_host->unload_count == 1 &&
            shutdown_runtime.reload_snapshot().state ==
                CSharpReloadState::Shutdown,
        "Project switch/Editor shutdown did not use the safe unload path");

    return passed ? 0 : 1;
}

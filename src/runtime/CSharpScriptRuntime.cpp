#include "CSharpScriptRuntime.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <nlohmann/json.hpp>
#include <thread>
#include <utility>
#include <vector>

namespace sentwin::runtime {

namespace {

const char* script_callback_name(ScriptLifecycleCallback callback) noexcept {
    switch (callback) {
    case ScriptLifecycleCallback::Awake: return "Awake";
    case ScriptLifecycleCallback::Enable: return "OnEnable";
    case ScriptLifecycleCallback::Start: return "Start";
    case ScriptLifecycleCallback::FixedUpdate: return "FixedUpdate";
    case ScriptLifecycleCallback::Update: return "Update";
    case ScriptLifecycleCallback::LateUpdate: return "LateUpdate";
    case ScriptLifecycleCallback::Disable: return "OnDisable";
    case ScriptLifecycleCallback::Destroy: return "OnDestroy";
    case ScriptLifecycleCallback::CollisionEnter: return "OnCollisionEnter";
    case ScriptLifecycleCallback::CollisionStay: return "OnCollisionStay";
    case ScriptLifecycleCallback::CollisionExit: return "OnCollisionExit";
    case ScriptLifecycleCallback::TriggerEnter: return "OnTriggerEnter";
    case ScriptLifecycleCallback::TriggerStay: return "OnTriggerStay";
    case ScriptLifecycleCallback::TriggerExit: return "OnTriggerExit";
    case ScriptLifecycleCallback::UIButtonClick: return "UIButtonClick";
    case ScriptLifecycleCallback::UIInputFieldChanged: return "UIInputFieldChanged";
    case ScriptLifecycleCallback::UIInputFieldEndEdit: return "UIInputFieldEndEdit";
    case ScriptLifecycleCallback::UIInputFieldSubmit: return "UIInputFieldSubmit";
    }
    return "Unknown";
}

ScriptDiagnostic make_diagnostic(
    ScriptDiagnosticCategory category, std::string text,
    std::uint64_t generation = 0) {
    ScriptDiagnostic diagnostic;
    diagnostic.category = category;
    diagnostic.summary = text;
    diagnostic.detail = std::move(text);
    diagnostic.generation = generation;
    return diagnostic;
}

class ManagedCallScope {
public:
    explicit ManagedCallScope(
        const std::shared_ptr<CSharpScriptRuntimeState>& state)
        : state_(state) {
        if (state_) state_->active_managed_calls.fetch_add(1);
    }
    ~ManagedCallScope() {
        if (state_) state_->active_managed_calls.fetch_sub(1);
    }
private:
    std::shared_ptr<CSharpScriptRuntimeState> state_;
};

RuntimeBehaviorResult diagnosed_failure(
    ScriptDiagnosticCategory category, std::string text,
    RuntimeBehaviorStatus status = RuntimeBehaviorStatus::CallbackFailed) {
    RuntimeBehaviorResult result = RuntimeBehaviorResult::failed(text, status);
    result.script_diagnostic = make_diagnostic(category, result.diagnostic);
    return result;
}

} // namespace

const char* csharp_reload_state_name(CSharpReloadState state) noexcept {
    switch (state) {
    case CSharpReloadState::Empty: return "Empty";
    case CSharpReloadState::Ready: return "Ready";
    case CSharpReloadState::Playing: return "Playing";
    case CSharpReloadState::PendingReload: return "PendingReload";
    case CSharpReloadState::Unloading: return "Unloading";
    case CSharpReloadState::UnloadFailed: return "UnloadFailed";
    case CSharpReloadState::Shutdown: return "Shutdown";
    }
    return "Unknown";
}

CSharpScriptBehaviorFactory::CSharpScriptBehaviorFactory(
    std::shared_ptr<ICSharpScriptHost> host,
    std::shared_ptr<CSharpScriptRuntimeState> runtime_state,
    std::string asset_uuid,
    std::string type_id,
    std::uint64_t module_generation,
    std::filesystem::path assembly_path)
    : host_(std::move(host)), runtime_state_(std::move(runtime_state)),
      asset_uuid_(std::move(asset_uuid)), type_id_(std::move(type_id)),
      module_generation_(module_generation),
      assembly_path_(std::move(assembly_path)) {}

CSharpScriptBehaviorFactory::~CSharpScriptBehaviorFactory() {
    std::vector<ManagedScriptInstanceHandle> instances;
    {
        std::scoped_lock lock(mutex_);
        instances.reserve(instances_.size());
        for (const auto& [_, record] : instances_)
            instances.push_back(record.managed);
        instances_.clear();
    }
    for (const auto handle : instances) {
        try {
            if (host_) {
                runtime_state_->interop_calls.fetch_add(1);
                host_->release_instance(handle);
            }
        } catch (...) {
            // Destruction cannot propagate a Managed boundary failure.
        }
    }
}

bool CSharpScriptBehaviorFactory::generation_current() const noexcept {
    return runtime_state_ && module_generation_ != 0 &&
        runtime_state_->active_generation.load() == module_generation_;
}

RuntimeBehaviorResult CSharpScriptBehaviorFactory::expired() const {
    return diagnosed_failure(ScriptDiagnosticCategory::GenerationExpired,
        "C# Script module generation expired",
        RuntimeBehaviorStatus::AsyncResultExpired);
}

ScriptInstanceResult CSharpScriptBehaviorFactory::create_instance(
    const sentwin::scene::ScriptComponent& component,
    std::uint64_t module_generation,
    RuntimeBehaviorContext& context) {
    const auto failure = [&](ScriptResultStatus status, std::string text) {
        ScriptInstanceResult result{status, {}, std::move(text)};
        result.script_diagnostic = make_diagnostic(
            script_diagnostic_category(status), result.diagnostic,
            module_generation);
        result.script_diagnostic->runtime.script_asset_uuid = asset_uuid_;
        result.script_diagnostic->runtime.script_type_id = type_id_;
        result.script_diagnostic->runtime.game_object_id =
            context.game_object_id;
        return result;
    };
    if (!runtime_state_->accepting_managed_calls.load())
        return failure(ScriptResultStatus::InstanceFailed,
            "Managed Script instance creation is stopped for Project shutdown");
    if (!generation_current() || module_generation != module_generation_)
        return failure(ScriptResultStatus::GenerationExpired,
            "C# Script module generation expired");
    if (!host_ || !std::filesystem::is_regular_file(assembly_path_))
        return failure(ScriptResultStatus::LoadFailed,
            "C# Script assembly is unavailable");
    if (component.script_asset_uuid() != asset_uuid_ ||
        component.script_type_id() != type_id_)
        return failure(ScriptResultStatus::InstanceFailed,
            "ScriptComponent identity does not match the C# Script module");
    if (!context.valid() || !context.play_session_generation.valid() ||
        !context.runtime_epoch.valid() || !context.game_object_id.valid())
        return failure(ScriptResultStatus::InstanceFailed,
            "C# Script instance requires a valid Play Session and component owner");
    try {
        runtime_state_->interop_calls.fetch_add(1);
        ManagedCallScope managed_call(runtime_state_);
        CSharpHostInstanceResult created = host_->create_instance(
            type_id_, component, context, module_generation_);
        if (!created.success() ||
            created.handle.generation != module_generation_) {
            const auto status = created.status == ScriptResultStatus::Success
                ? ScriptResultStatus::InstanceFailed
                : created.status;
            return failure(status, created.diagnostic.empty()
                ? "Managed C# Script instance creation failed"
                : std::move(created.diagnostic));
        }
        std::scoped_lock lock(mutex_);
        if (instances_.contains(created.handle.value)) {
            host_->release_instance(created.handle);
            return failure(ScriptResultStatus::InstanceFailed,
                "Managed C# Script instance Handle was reused");
        }
        instances_.emplace(created.handle.value, InstanceRecord{
            created.handle, context.play_session_generation,
            context.runtime_epoch, context.game_object_id, true});
        return {ScriptResultStatus::Success,
            {created.handle.value, created.handle.generation}, {}};
    } catch (const std::exception& error) {
        runtime_state_->exception_count.fetch_add(1);
        return failure(ScriptResultStatus::InstanceFailed, error.what());
    } catch (...) {
        runtime_state_->exception_count.fetch_add(1);
        return failure(ScriptResultStatus::InstanceFailed,
            "Unknown exception while creating Managed C# Script instance");
    }
}

RuntimeBehaviorResult CSharpScriptBehaviorFactory::invoke(
    ScriptInstanceHandle handle,
    ScriptLifecycleCallback callback,
    RuntimeBehaviorContext& context) {
    if (!generation_current() || handle.generation != module_generation_)
        return expired();
    ManagedScriptInstanceHandle managed;
    {
        std::scoped_lock lock(mutex_);
        const auto found = instances_.find(handle.value);
        if (found == instances_.end() ||
            found->second.managed.generation != handle.generation)
            return diagnosed_failure(ScriptDiagnosticCategory::ApiMisuse,
                "Managed C# Script instance Handle is invalid",
                RuntimeBehaviorStatus::InvalidContext);
        if (!found->second.enabled)
            return RuntimeBehaviorResult::no_change(
                "Managed C# Script instance is disabled after a callback failure");
        if (!context.valid() ||
            context.play_session_generation != found->second.play_session ||
            context.runtime_epoch != found->second.runtime_epoch ||
            context.game_object_id != found->second.game_object_id)
            return diagnosed_failure(ScriptDiagnosticCategory::ApiMisuse,
                "Managed C# Script instance context identity is invalid",
                RuntimeBehaviorStatus::InvalidContext);
        managed = found->second.managed;
    }
    RuntimeBehaviorResult result;
    const auto started_at = std::chrono::steady_clock::now();
    try {
        if (!runtime_state_->accepting_managed_calls.load())
            return diagnosed_failure(
                ScriptDiagnosticCategory::Cancelled,
                "Managed Script calls are stopped for Project shutdown");
        runtime_state_->interop_calls.fetch_add(1);
        ManagedCallScope managed_call(runtime_state_);
        if (!runtime_state_->accepting_managed_calls.load())
            return diagnosed_failure(
                ScriptDiagnosticCategory::Cancelled,
                "Managed Script call was cancelled before invocation");
        result = host_->invoke(managed, callback, context);
    } catch (const std::exception& error) {
        result = diagnosed_failure(ScriptDiagnosticCategory::CallbackException,
            std::string("Managed C# Script exception: ") + error.what());
        result.managed_stack = error.what();
    } catch (...) {
        result = diagnosed_failure(ScriptDiagnosticCategory::CallbackException,
            "Unknown Managed C# Script exception");
        result.managed_stack = "Unknown native exception at Managed boundary";
    }
    runtime_state_->managed_tick_ms.fetch_add(
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - started_at).count());
    runtime_state_->interop_calls.fetch_add(result.interop_calls);
    runtime_state_->managed_alloc_bytes.fetch_add(result.managed_alloc_bytes);
    if (!result.success()) {
        if (!result.script_diagnostic)
            result.script_diagnostic = make_diagnostic(
                result.status == RuntimeBehaviorStatus::AsyncResultExpired
                    ? ScriptDiagnosticCategory::GenerationExpired
                    : result.status == RuntimeBehaviorStatus::InvalidContext
                        ? ScriptDiagnosticCategory::ApiMisuse
                        : ScriptDiagnosticCategory::CallbackException,
                result.diagnostic, module_generation_);
        result.script_diagnostic->runtime.script_asset_uuid = asset_uuid_;
        result.script_diagnostic->runtime.script_type_id = type_id_;
        result.script_diagnostic->runtime.game_object_id =
            context.game_object_id;
        result.script_diagnostic->runtime.lifecycle =
            script_callback_name(callback);
        if (!result.managed_stack.empty())
            result.script_diagnostic->runtime.managed_stack =
                result.managed_stack;
        runtime_state_->exception_count.fetch_add(1);
        std::scoped_lock lock(mutex_);
        if (auto found = instances_.find(handle.value);
            found != instances_.end())
            found->second.enabled = false;
    }
    return result;
}

void CSharpScriptBehaviorFactory::release_instance(
    ScriptInstanceHandle handle) noexcept {
    ManagedScriptInstanceHandle managed;
    {
        std::scoped_lock lock(mutex_);
        const auto found = instances_.find(handle.value);
        if (found == instances_.end() ||
            found->second.managed.generation != handle.generation)
            return;
        managed = found->second.managed;
        instances_.erase(found);
    }
    try {
        if (host_) {
            runtime_state_->interop_calls.fetch_add(1);
            host_->release_instance(managed);
        }
    } catch (...) {
        // Release is idempotent and noexcept by contract.
    }
}

CSharpScriptModule::CSharpScriptModule(
    std::string asset_uuid,
    std::string type_id,
    std::uint64_t generation,
    std::filesystem::path assembly_path,
    std::shared_ptr<CSharpScriptBehaviorFactory> factory)
    : asset_uuid_(std::move(asset_uuid)), type_id_(std::move(type_id)),
      generation_(generation), assembly_path_(std::move(assembly_path)),
      factory_(std::move(factory)) {}

CSharpScriptRuntime::CSharpScriptRuntime(
    std::string project_uuid,
    const sentwin::runtime::IScriptCompilationQuery& compilation_query,
    std::shared_ptr<ICSharpScriptHost> host)
    : project_uuid_(std::move(project_uuid)),
      compilation_query_(&compilation_query), host_(std::move(host)),
      state_(std::make_shared<CSharpScriptRuntimeState>()) {}

CSharpScriptRuntime::~CSharpScriptRuntime() { (void)shutdown(); }

ScriptCompileResult CSharpScriptRuntime::compile(
    const std::string& script_asset_uuid,
    std::uint64_t request_generation) {
    if (script_asset_uuid.empty())
        return {ScriptResultStatus::AssetMissing, request_generation,
            "C# Script Asset UUID is empty",
            make_diagnostic(ScriptDiagnosticCategory::TypeMissing,
                "C# Script Asset UUID is empty", request_generation)};
    if (!compilation_query_)
        return {ScriptResultStatus::CompileFailed, request_generation,
            "ScriptCompilationService is unavailable",
            make_diagnostic(ScriptDiagnosticCategory::RuntimeMissing,
                "ScriptCompilationService is unavailable", request_generation)};
    const auto snapshot = compilation_query_->script_compilation_snapshot();
    if (snapshot.project_uuid != project_uuid_)
        return {ScriptResultStatus::GenerationExpired, request_generation,
            "Script compilation belongs to another Project",
            make_diagnostic(ScriptDiagnosticCategory::GenerationExpired,
                "Script compilation belongs to another Project",
                request_generation)};
    if (!snapshot.available) {
        return {snapshot.latest_failed
                ? ScriptResultStatus::CompileFailed
                : ScriptResultStatus::Pending,
            request_generation,
            snapshot.latest_diagnostic.empty()
                ? "C# Script compilation is queued or still running"
                : snapshot.latest_diagnostic};
    }
    if (snapshot.compile_generation != request_generation)
        return {ScriptResultStatus::GenerationExpired, request_generation,
            "Requested C# Script compilation generation is no longer current",
            make_diagnostic(ScriptDiagnosticCategory::GenerationExpired,
                "Requested C# Script compilation generation is no longer current",
                request_generation)};
    if (!std::filesystem::is_regular_file(snapshot.assembly_path) ||
        !std::filesystem::is_regular_file(snapshot.manifest_path))
        return {ScriptResultStatus::CompileFailed, request_generation,
            "Published C# Script compilation outputs are missing"};
    const auto synchronized = observe_compilation(snapshot, true);
    if (!synchronized.success())
        return {synchronized.status == RuntimeBehaviorStatus::AsyncResultExpired
                ? ScriptResultStatus::GenerationExpired
                : ScriptResultStatus::LoadFailed,
            request_generation, synchronized.diagnostic};
    return {ScriptResultStatus::Success, request_generation, {}};
}

CSharpScriptRuntime::ManifestLookupResult
CSharpScriptRuntime::validate_manifest_identity(
    const std::filesystem::path& manifest_path,
    const std::string& project_uuid,
    const std::string& asset_uuid,
    const std::string& type_id,
    std::uint64_t generation) {
    try {
        std::ifstream stream(manifest_path, std::ios::binary);
        if (!stream) return {ScriptResultStatus::LoadFailed,
            "Cannot open ScriptManifest.json"};
        const auto manifest = nlohmann::json::parse(stream);
        if (manifest.value("projectUuid", std::string{}) != project_uuid ||
            manifest.value("generation", std::uint64_t{0}) != generation)
            return {ScriptResultStatus::GenerationExpired,
                "ScriptManifest Project or Generation is stale"};
        bool asset_seen = false;
        for (const auto& source : manifest.value(
                 "sources", nlohmann::json::array()))
            asset_seen = asset_seen ||
                source.value("assetUuid", std::string{}) == asset_uuid;
        if (!asset_seen) return {ScriptResultStatus::AssetMissing,
            "C# Script Asset UUID is absent from ScriptManifest"};
        for (const auto& type : manifest.value(
                 "types", nlohmann::json::array())) {
            if (type.value("typeId", std::string{}) != type_id) continue;
            const auto source_uuids = type.value(
                "sourceAssetUuids", nlohmann::json::array());
            if (std::find(source_uuids.begin(), source_uuids.end(), asset_uuid)
                != source_uuids.end())
                return {ScriptResultStatus::Success, {}};
        }
        return {ScriptResultStatus::TypeMissing,
            "C# Script TypeId does not belong to the requested Script Asset"};
    } catch (const std::exception& error) {
        return {ScriptResultStatus::LoadFailed,
            std::string("Invalid ScriptManifest.json: ") + error.what()};
    }
}

ScriptLoadResult CSharpScriptRuntime::load(
    const std::string& script_asset_uuid,
    const std::string& script_type_id,
    std::uint64_t request_generation) {
    const auto compiled = compile(script_asset_uuid, request_generation);
    if (!compiled.success())
        return {compiled.status, request_generation, {}, compiled.diagnostic,
            compiled.script_diagnostic};
    if (script_type_id.empty())
        return {ScriptResultStatus::TypeMissing, request_generation, {},
            "C# Script TypeId is empty",
            make_diagnostic(ScriptDiagnosticCategory::TypeMissing,
                "C# Script TypeId is empty", request_generation)};
    const auto snapshot = compilation_query_->script_compilation_snapshot();
    const auto identity = validate_manifest_identity(
        snapshot.manifest_path, project_uuid_, script_asset_uuid,
        script_type_id, request_generation);
    if (!identity.success())
        return {identity.status, request_generation, {}, identity.diagnostic,
            make_diagnostic(script_diagnostic_category(identity.status),
                identity.diagnostic, request_generation)};
    if (!host_)
        return {ScriptResultStatus::LoadFailed, request_generation, {},
            "Managed C# Script host is unavailable",
            make_diagnostic(ScriptDiagnosticCategory::RuntimeMissing,
                "Managed C# Script host is unavailable", request_generation)};
    std::scoped_lock lock(reload_mutex_);
    if (reload_blocked_ || reload_state_ == CSharpReloadState::Shutdown)
        return {ScriptResultStatus::LoadFailed, request_generation, {},
            reload_diagnostic_.empty()
                ? "C# Script reload is in a safe blocked state"
                : reload_diagnostic_};
    if (playing_ && loaded_generation_ != 0 &&
        request_generation != loaded_generation_) {
        if (request_generation > loaded_generation_) {
            pending_generation_ = request_generation;
            pending_snapshot_ = snapshot;
            reload_state_ = CSharpReloadState::PendingReload;
            return {ScriptResultStatus::Pending, request_generation, {},
                "C# Script reload is pending until Play stops"};
        }
        return {ScriptResultStatus::GenerationExpired, request_generation, {},
            "C# Script module generation expired"};
    }
    if (loaded_generation_ != request_generation) {
        const auto loaded = load_generation(snapshot);
        if (!loaded.success())
            return {ScriptResultStatus::LoadFailed, request_generation, {},
                loaded.diagnostic, loaded.script_diagnostic};
    }
    const std::string module_key = script_asset_uuid + "\n" +
        script_type_id + "\n" + std::to_string(request_generation);
    if (const auto found = modules_.find(module_key); found != modules_.end())
        if (auto existing = found->second.lock())
            return {ScriptResultStatus::Success, request_generation,
                std::move(existing), {}};
    auto factory = std::make_shared<CSharpScriptBehaviorFactory>(
        host_, state_, script_asset_uuid, script_type_id,
        request_generation, snapshot.assembly_path);
    auto module = std::make_shared<CSharpScriptModule>(
        script_asset_uuid, script_type_id, request_generation,
        snapshot.assembly_path, std::move(factory));
    modules_[module_key] = module;
    return {ScriptResultStatus::Success, request_generation,
        std::move(module), {}};
}

RuntimeBehaviorResult CSharpScriptRuntime::synchronize_compilation() {
    if (!compilation_query_)
        return RuntimeBehaviorResult::failed(
            "ScriptCompilationService is unavailable");
    return observe_compilation(
        compilation_query_->script_compilation_snapshot(), true);
}

RuntimeBehaviorResult CSharpScriptRuntime::observe_compilation(
    const sentwin::runtime::ScriptCompilationSnapshot& snapshot,
    bool load_in_edit_mode) {
    if (!snapshot.available)
        return snapshot.latest_failed
            ? RuntimeBehaviorResult::failed(snapshot.latest_diagnostic.empty()
                  ? "C# Script compilation failed"
                  : snapshot.latest_diagnostic)
            : RuntimeBehaviorResult::no_change(
                  "C# Script compilation is not yet available");
    if (snapshot.project_uuid != project_uuid_)
        return RuntimeBehaviorResult::failed(
            "C# Script compilation belongs to another Project",
            RuntimeBehaviorStatus::AsyncResultExpired);
    if (!std::filesystem::is_regular_file(snapshot.assembly_path) ||
        !std::filesystem::is_regular_file(snapshot.manifest_path))
        return RuntimeBehaviorResult::failed(
            "Published C# Script compilation outputs are missing");

    std::scoped_lock lock(reload_mutex_);
    if (reload_state_ == CSharpReloadState::Shutdown)
        return RuntimeBehaviorResult::failed("C# Script Runtime is shut down");
    if (reload_blocked_)
        return RuntimeBehaviorResult::failed(reload_diagnostic_.empty()
            ? "C# Script reload is blocked after an unload failure"
            : reload_diagnostic_);
    if (snapshot.compile_generation < newest_observed_generation_)
        return RuntimeBehaviorResult::failed(
            "Older C# Script compilation result was rejected",
            RuntimeBehaviorStatus::AsyncResultExpired);
    if (snapshot.compile_generation == newest_observed_generation_) {
        if (loaded_generation_ == snapshot.compile_generation)
            return RuntimeBehaviorResult::ok();
        if (pending_generation_ == snapshot.compile_generation && playing_)
            return RuntimeBehaviorResult::no_change(
                "C# Script reload remains pending until Play stops");
    }
    newest_observed_generation_ = std::max(
        newest_observed_generation_, snapshot.compile_generation);
    if (playing_) {
        if (snapshot.compile_generation <= loaded_generation_)
            return RuntimeBehaviorResult::failed(
                "C# Script compilation generation expired",
                RuntimeBehaviorStatus::AsyncResultExpired);
        pending_generation_ = snapshot.compile_generation;
        pending_snapshot_ = snapshot;
        reload_state_ = CSharpReloadState::PendingReload;
        reload_diagnostic_ =
            "Compilation succeeded during Play; reload is pending until Stop";
        return RuntimeBehaviorResult::ok();
    }
    if (!load_in_edit_mode) {
        pending_generation_ = snapshot.compile_generation;
        pending_snapshot_ = snapshot;
        return RuntimeBehaviorResult::ok();
    }
    if (loaded_generation_ != 0 &&
        loaded_generation_ != snapshot.compile_generation) {
        const auto unloaded = unload_current();
        if (!unloaded.success()) return unloaded;
    }
    return load_generation(snapshot);
}

RuntimeBehaviorResult CSharpScriptRuntime::load_generation(
    const sentwin::runtime::ScriptCompilationSnapshot& snapshot) {
    if (!host_)
        return diagnosed_failure(ScriptDiagnosticCategory::RuntimeMissing,
            "Managed C# Script host is unavailable");
    if (reload_blocked_)
        return RuntimeBehaviorResult::failed(reload_diagnostic_);
    try {
        const auto started_at = std::chrono::steady_clock::now();
        state_->interop_calls.fetch_add(1);
        ManagedCallScope managed_call(state_);
        auto loaded = host_->load_module(
            snapshot.assembly_path, snapshot.compile_generation);
        state_->load_ms.fetch_add(std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - started_at).count());
        if (!loaded.success()) {
            reload_state_ = CSharpReloadState::Empty;
            reload_diagnostic_ = loaded.diagnostic;
            if (!loaded.script_diagnostic) {
                ScriptDiagnostic diagnostic;
                diagnostic.category =
                    ScriptDiagnosticCategory::AssemblyLoadFailed;
                diagnostic.summary = loaded.diagnostic;
                diagnostic.detail = loaded.diagnostic;
                loaded.script_diagnostic = std::move(diagnostic);
            }
            return loaded;
        }
    } catch (const std::exception& error) {
        reload_state_ = CSharpReloadState::Empty;
        reload_diagnostic_ = error.what();
        return diagnosed_failure(
            ScriptDiagnosticCategory::AssemblyLoadFailed, error.what());
    } catch (...) {
        reload_state_ = CSharpReloadState::Empty;
        reload_diagnostic_ =
            "Unknown exception while loading Managed C# Script module";
        return diagnosed_failure(
            ScriptDiagnosticCategory::AssemblyLoadFailed,
            reload_diagnostic_);
    }
    loaded_generation_ = snapshot.compile_generation;
    state_->loaded_context_count.store(1);
    loaded_snapshot_ = snapshot;
    pending_generation_ = 0;
    pending_snapshot_ = {};
    state_->active_generation.store(loaded_generation_);
    reload_state_ = playing_ ? CSharpReloadState::Playing
                             : CSharpReloadState::Ready;
    reload_diagnostic_.clear();
    return RuntimeBehaviorResult::ok();
}

void CSharpScriptRuntime::clear_expired_modules() {
    modules_.clear();
}

RuntimeBehaviorResult CSharpScriptRuntime::unload_current() noexcept {
    if (loaded_generation_ == 0) return RuntimeBehaviorResult::ok();
    if (reload_blocked_)
        return diagnosed_failure(
            ScriptDiagnosticCategory::UnloadFailed, reload_diagnostic_);
    reload_state_ = CSharpReloadState::Unloading;
    state_->active_generation.store(0);
    clear_expired_modules();
    CSharpHostUnloadResult unloaded;
    try {
        if (host_) state_->interop_calls.fetch_add(1);
        ManagedCallScope managed_call(state_);
        unloaded = host_ ? host_->unload_module(loaded_generation_)
                         : CSharpHostUnloadResult{false, false,
                               "Managed C# Script host is unavailable"};
    } catch (const std::exception& error) {
        unloaded = {false, false, error.what()};
    } catch (...) {
        unloaded = {false, false,
            "Unknown exception while unloading Managed C# Script module"};
    }
    if (!unloaded.success || !unloaded.load_context_collected) {
        reload_blocked_ = true;
        reload_state_ = CSharpReloadState::UnloadFailed;
        reload_diagnostic_ = unloaded.diagnostic.empty()
            ? "Collectible AssemblyLoadContext was not reclaimed"
            : unloaded.diagnostic;
        return diagnosed_failure(
            ScriptDiagnosticCategory::UnloadFailed, reload_diagnostic_);
    }
    loaded_generation_ = 0;
    state_->loaded_context_count.store(0);
    loaded_snapshot_ = {};
    reload_state_ = CSharpReloadState::Empty;
    reload_diagnostic_.clear();
    return RuntimeBehaviorResult::ok();
}

RuntimeBehaviorResult CSharpScriptRuntime::begin_play(
    std::uint64_t generation) {
    if (generation == 0)
        return RuntimeBehaviorResult::failed(
            "Play requires a valid C# Script module generation");
    const auto synchronized = synchronize_compilation();
    if (!synchronized.success()) return synchronized;
    std::scoped_lock lock(reload_mutex_);
    if (reload_blocked_ || loaded_generation_ != generation)
        return RuntimeBehaviorResult::failed(reload_diagnostic_.empty()
            ? "Requested Play generation is not loaded"
            : reload_diagnostic_);
    playing_ = true;
    state_->accepting_managed_calls.store(true);
    reload_state_ = CSharpReloadState::Playing;
    state_->active_generation.store(loaded_generation_);
    return RuntimeBehaviorResult::ok();
}

RuntimeBehaviorResult CSharpScriptRuntime::end_play() noexcept {
    std::scoped_lock lock(reload_mutex_);
    if (reload_state_ == CSharpReloadState::Shutdown)
        return RuntimeBehaviorResult::no_change();
    playing_ = false;
    if (reload_blocked_) return RuntimeBehaviorResult::failed(reload_diagnostic_);
    if (pending_generation_ == 0) {
        reload_state_ = loaded_generation_ == 0
            ? CSharpReloadState::Empty : CSharpReloadState::Ready;
        return RuntimeBehaviorResult::ok();
    }
    const auto pending = pending_snapshot_;
    const auto unloaded = unload_current();
    if (!unloaded.success()) return unloaded;
    return load_generation(pending);
}

RuntimeBehaviorResult CSharpScriptRuntime::shutdown() noexcept {
    return shutdown_for(std::chrono::seconds(2));
}

RuntimeBehaviorResult CSharpScriptRuntime::shutdown_for(
    std::chrono::milliseconds timeout) noexcept {
    if (state_) state_->accepting_managed_calls.store(false);
    const auto deadline = std::chrono::steady_clock::now() +
        std::max(timeout, std::chrono::milliseconds::zero());
    while (state_ && state_->active_managed_calls.load() != 0) {
        if (std::chrono::steady_clock::now() >= deadline)
            return diagnosed_failure(
                ScriptDiagnosticCategory::UnloadFailed,
                "Timed out waiting for active Managed Script calls; instances and LoadContext remain retained");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::scoped_lock lock(reload_mutex_);
    if (reload_state_ == CSharpReloadState::Shutdown)
        return RuntimeBehaviorResult::no_change();
    playing_ = false;
    pending_generation_ = 0;
    pending_snapshot_ = {};
    const auto unloaded = unload_current();
    if (!unloaded.success()) return unloaded;
    reload_state_ = CSharpReloadState::Shutdown;
    state_->active_generation.store(0);
    return RuntimeBehaviorResult::ok();
}

CSharpReloadSnapshot CSharpScriptRuntime::reload_snapshot() const {
    std::scoped_lock lock(reload_mutex_);
    return {reload_state_, loaded_generation_, pending_generation_,
        newest_observed_generation_, playing_, reload_blocked_,
        reload_diagnostic_};
}

ScriptStatistics CSharpScriptRuntime::statistics() const noexcept {
    ScriptStatistics value;
    if (!state_) return value;
    value.load_ms = state_->load_ms.load();
    value.managed_tick_ms = state_->managed_tick_ms.load();
    value.interop_calls = state_->interop_calls.load();
    value.managed_alloc_bytes = state_->managed_alloc_bytes.load();
    value.exception_count = state_->exception_count.load();
    value.loaded_context_count = state_->loaded_context_count.load();
    return value;
}

} // namespace sentwin::runtime

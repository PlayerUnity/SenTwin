#pragma once

#include "ScriptRuntime.h"
#include "ScriptAssemblyCatalog.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>

namespace sentwin::runtime {

struct ManagedScriptInstanceHandle {
    std::uint64_t value = 0;
    std::uint64_t generation = 0;
    bool valid() const noexcept { return value != 0 && generation != 0; }
    friend bool operator==(const ManagedScriptInstanceHandle&,
                           const ManagedScriptInstanceHandle&) = default;
};

struct CSharpHostInstanceResult {
    ScriptResultStatus status = ScriptResultStatus::InstanceFailed;
    ManagedScriptInstanceHandle handle;
    std::string diagnostic;
    bool success() const noexcept {
        return status == ScriptResultStatus::Success && handle.valid();
    }
};

struct CSharpHostUnloadResult {
    bool success = false;
    bool load_context_collected = false;
    std::string diagnostic;
};

class ICSharpScriptHost {
public:
    virtual ~ICSharpScriptHost() = default;
    virtual RuntimeBehaviorResult load_module(
        const std::filesystem::path& assembly_path,
        std::uint64_t generation) = 0;
    virtual CSharpHostInstanceResult create_instance(
        const std::string& script_type_id,
        const sentwin::scene::ScriptComponent& component,
        const RuntimeBehaviorContext& context,
        std::uint64_t module_generation) = 0;
    virtual RuntimeBehaviorResult invoke(
        ManagedScriptInstanceHandle handle,
        ScriptLifecycleCallback callback,
        RuntimeBehaviorContext& context) = 0;
    virtual void release_instance(
        ManagedScriptInstanceHandle handle) noexcept = 0;
    // The host must cancel generation-owned work, detach callbacks/events,
    // release GCHandles, unload the collectible ALC, force bounded GC checks,
    // and report whether the context was actually collected.
    virtual CSharpHostUnloadResult unload_module(
        std::uint64_t generation) noexcept = 0;
};

enum class CSharpReloadState : std::uint8_t {
    Empty,
    Ready,
    Playing,
    PendingReload,
    Unloading,
    UnloadFailed,
    Shutdown,
};

struct CSharpReloadSnapshot {
    CSharpReloadState state = CSharpReloadState::Empty;
    std::uint64_t loaded_generation = 0;
    std::uint64_t pending_generation = 0;
    std::uint64_t newest_observed_generation = 0;
    bool playing = false;
    bool reload_blocked = false;
    std::string diagnostic;
};

struct CSharpScriptRuntimeState {
    std::atomic_uint64_t active_generation{0};
    std::atomic_uint64_t interop_calls{0};
    std::atomic_uint64_t managed_alloc_bytes{0};
    std::atomic_uint64_t exception_count{0};
    std::atomic_uint64_t loaded_context_count{0};
    std::atomic_uint64_t active_managed_calls{0};
    std::atomic_bool accepting_managed_calls{true};
    std::atomic<double> load_ms{0.0};
    std::atomic<double> managed_tick_ms{0.0};
};

class CSharpScriptBehaviorFactory final : public IScriptBehaviorFactory {
public:
    CSharpScriptBehaviorFactory(
        std::shared_ptr<ICSharpScriptHost> host,
        std::shared_ptr<CSharpScriptRuntimeState> runtime_state,
        std::string asset_uuid,
        std::string type_id,
        std::uint64_t module_generation,
        std::filesystem::path assembly_path);
    ~CSharpScriptBehaviorFactory() override;

    ScriptInstanceResult create_instance(
        const sentwin::scene::ScriptComponent& component,
        std::uint64_t module_generation,
        RuntimeBehaviorContext& context) override;
    RuntimeBehaviorResult invoke(
        ScriptInstanceHandle handle,
        ScriptLifecycleCallback callback,
        RuntimeBehaviorContext& context) override;
    void release_instance(ScriptInstanceHandle handle) noexcept override;

private:
    struct InstanceRecord {
        ManagedScriptInstanceHandle managed;
        sentwin::runtime::PlaySessionGeneration play_session;
        sentwin::runtime::RuntimeEpoch runtime_epoch;
        GameObjectId game_object_id;
        bool enabled = true;
    };

    RuntimeBehaviorResult expired() const;
    bool generation_current() const noexcept;

    std::shared_ptr<ICSharpScriptHost> host_;
    std::shared_ptr<CSharpScriptRuntimeState> runtime_state_;
    std::string asset_uuid_;
    std::string type_id_;
    std::uint64_t module_generation_ = 0;
    std::filesystem::path assembly_path_;
    std::mutex mutex_;
    std::map<std::uint64_t, InstanceRecord> instances_;
};

class CSharpScriptModule final : public IScriptModule {
public:
    CSharpScriptModule(
        std::string asset_uuid,
        std::string type_id,
        std::uint64_t generation,
        std::filesystem::path assembly_path,
        std::shared_ptr<CSharpScriptBehaviorFactory> factory);

    const std::string& asset_uuid() const noexcept override {
        return asset_uuid_;
    }
    const std::string& type_id() const noexcept override { return type_id_; }
    std::uint64_t generation() const noexcept override { return generation_; }
    std::shared_ptr<IScriptBehaviorFactory> behavior_factory() const override {
        return factory_;
    }
    const std::filesystem::path& assembly_path() const noexcept {
        return assembly_path_;
    }

private:
    std::string asset_uuid_;
    std::string type_id_;
    std::uint64_t generation_ = 0;
    std::filesystem::path assembly_path_;
    std::shared_ptr<CSharpScriptBehaviorFactory> factory_;
};

class CSharpScriptRuntime final : public IScriptRuntime {
public:
    CSharpScriptRuntime(
        std::string project_uuid,
        const sentwin::runtime::IScriptCompilationQuery& compilation_query,
        std::shared_ptr<ICSharpScriptHost> host);
    ~CSharpScriptRuntime() override;

    ScriptCompileResult compile(
        const std::string& script_asset_uuid,
        std::uint64_t request_generation) override;
    ScriptLoadResult load(
        const std::string& script_asset_uuid,
        const std::string& script_type_id,
        std::uint64_t request_generation) override;
    RuntimeBehaviorResult begin_play(
        std::uint64_t generation) override;
    RuntimeBehaviorResult end_play() noexcept override;
    RuntimeBehaviorResult shutdown() noexcept override;
    RuntimeBehaviorResult shutdown_for(
        std::chrono::milliseconds timeout) noexcept;
    RuntimeBehaviorResult synchronize_compilation();
    CSharpReloadSnapshot reload_snapshot() const;
    ScriptStatistics statistics() const noexcept;

public:
    // Pure published catalog validation; does not create a VM or script instances.
    struct ManifestLookupResult {
        ScriptResultStatus status = ScriptResultStatus::TypeMissing;
        std::string diagnostic;
        bool success() const noexcept {
            return status == ScriptResultStatus::Success;
        }
    };
    static ManifestLookupResult validate_manifest_identity(
        const std::filesystem::path& manifest_path,
        const std::string& project_uuid,
        const std::string& asset_uuid,
        const std::string& type_id,
        std::uint64_t generation);
private:
    RuntimeBehaviorResult observe_compilation(
        const sentwin::runtime::ScriptCompilationSnapshot& snapshot,
        bool load_in_edit_mode);
    RuntimeBehaviorResult load_generation(
        const sentwin::runtime::ScriptCompilationSnapshot& snapshot);
    RuntimeBehaviorResult unload_current() noexcept;
    void clear_expired_modules();

    std::string project_uuid_;
    const sentwin::runtime::IScriptCompilationQuery* compilation_query_ = nullptr;
    std::shared_ptr<ICSharpScriptHost> host_;
    std::shared_ptr<CSharpScriptRuntimeState> state_;
    mutable std::mutex reload_mutex_;
    CSharpReloadState reload_state_ = CSharpReloadState::Empty;
    std::uint64_t loaded_generation_ = 0;
    std::uint64_t pending_generation_ = 0;
    std::uint64_t newest_observed_generation_ = 0;
    bool playing_ = false;
    bool reload_blocked_ = false;
    std::string reload_diagnostic_;
    sentwin::runtime::ScriptCompilationSnapshot loaded_snapshot_{};
    sentwin::runtime::ScriptCompilationSnapshot pending_snapshot_{};
    std::map<std::string, std::weak_ptr<CSharpScriptModule>> modules_;
};

const char* csharp_reload_state_name(CSharpReloadState state) noexcept;

} // namespace sentwin::runtime

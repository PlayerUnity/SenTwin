#pragma once

#include "RuntimeBehavior.h"
#include "../scene/ScriptComponent.h"

#include <cstdint>
#include <memory>
#include <string>

namespace sentwin::runtime {

enum class ScriptResultStatus : std::uint8_t {
    Success,
    Unsupported,
    AssetMissing,
    CompileFailed,
    Pending,
    LoadFailed,
    TypeMissing,
    GenerationExpired,
    InstanceFailed,
};

inline ScriptDiagnosticCategory script_diagnostic_category(
    ScriptResultStatus status) noexcept {
    switch (status) {
    case ScriptResultStatus::AssetMissing:
    case ScriptResultStatus::TypeMissing:
        return ScriptDiagnosticCategory::TypeMissing;
    case ScriptResultStatus::CompileFailed:
        return ScriptDiagnosticCategory::CompileError;
    case ScriptResultStatus::LoadFailed:
        return ScriptDiagnosticCategory::AssemblyLoadFailed;
    case ScriptResultStatus::GenerationExpired:
        return ScriptDiagnosticCategory::GenerationExpired;
    case ScriptResultStatus::InstanceFailed:
        return ScriptDiagnosticCategory::InstanceCreateFailed;
    case ScriptResultStatus::Pending:
        return ScriptDiagnosticCategory::Cancelled;
    case ScriptResultStatus::Success:
    case ScriptResultStatus::Unsupported:
        return ScriptDiagnosticCategory::ApiMisuse;
    }
    return ScriptDiagnosticCategory::ApiMisuse;
}

struct ScriptCompileResult {
    ScriptResultStatus status = ScriptResultStatus::Unsupported;
    std::uint64_t generation = 0;
    std::string diagnostic;
    std::optional<ScriptDiagnostic> script_diagnostic;
    bool success() const noexcept { return status == ScriptResultStatus::Success; }
};

struct ScriptInstanceHandle {
    std::uint64_t value = 0;
    std::uint64_t generation = 0;
    bool valid() const noexcept { return value != 0 && generation != 0; }
    friend bool operator==(const ScriptInstanceHandle&,
                           const ScriptInstanceHandle&) = default;
};

enum class ScriptLifecycleCallback : std::uint8_t {
    Awake, Enable, Start, FixedUpdate, Update, LateUpdate, Disable, Destroy,
    CollisionEnter, CollisionStay, CollisionExit,
    TriggerEnter, TriggerStay, TriggerExit,
    UIButtonClick,
    UIInputFieldChanged, UIInputFieldEndEdit, UIInputFieldSubmit,
};

struct ScriptInstanceResult {
    ScriptResultStatus status = ScriptResultStatus::Success;
    ScriptInstanceHandle handle;
    std::string diagnostic;
    std::optional<ScriptDiagnostic> script_diagnostic;
    bool success() const noexcept { return status == ScriptResultStatus::Success; }
};

class IScriptBehaviorFactory {
public:
    virtual ~IScriptBehaviorFactory() = default;
    virtual ScriptInstanceResult create_instance(
        const sentwin::scene::ScriptComponent& component,
        std::uint64_t module_generation,
        RuntimeBehaviorContext& context) = 0;
    virtual RuntimeBehaviorResult invoke(
        ScriptInstanceHandle handle, ScriptLifecycleCallback callback,
        RuntimeBehaviorContext& context) = 0;
    virtual void release_instance(ScriptInstanceHandle handle) noexcept = 0;
};

class IScriptModule {
public:
    virtual ~IScriptModule() = default;
    virtual const std::string& asset_uuid() const noexcept = 0;
    virtual const std::string& type_id() const noexcept = 0;
    virtual std::uint64_t generation() const noexcept = 0;
    virtual std::shared_ptr<IScriptBehaviorFactory> behavior_factory() const = 0;
};

struct ScriptLoadResult {
    ScriptResultStatus status = ScriptResultStatus::LoadFailed;
    std::uint64_t request_generation = 0;
    std::shared_ptr<IScriptModule> module;
    std::string diagnostic;
    std::optional<ScriptDiagnostic> script_diagnostic;
    bool success() const noexcept {
        return status == ScriptResultStatus::Success && module != nullptr;
    }
};

class IScriptRuntime {
public:
    virtual ~IScriptRuntime() = default;
    virtual ScriptCompileResult compile(
        const std::string& script_asset_uuid,
        std::uint64_t request_generation) = 0;
    virtual ScriptLoadResult load(
        const std::string& script_asset_uuid,
        const std::string& script_type_id,
        std::uint64_t request_generation) = 0;
    // Play lifecycle hooks are intentionally separate from compile/load. They
    // let runtimes pin one module generation for a complete Play Session.
    virtual RuntimeBehaviorResult begin_play(
        std::uint64_t) { return RuntimeBehaviorResult::ok(); }
    virtual RuntimeBehaviorResult end_play() noexcept {
        return RuntimeBehaviorResult::ok();
    }
    virtual RuntimeBehaviorResult shutdown() noexcept {
        return RuntimeBehaviorResult::ok();
    }
};

std::unique_ptr<IRuntimeBehavior> create_script_behavior_adapter(
    std::shared_ptr<IScriptModule> module,
    sentwin::scene::ScriptComponent component,
    std::uint64_t expected_generation,
    std::string* diagnostic = nullptr);

// Applies an asynchronous load result to persistent identity without retaining
// the loaded module. Generation mismatches are always treated as expired.
void apply_script_load_result(
    sentwin::scene::ScriptComponent& component,
    const ScriptLoadResult& result,
    std::uint64_t expected_request_generation);

} // namespace sentwin::runtime

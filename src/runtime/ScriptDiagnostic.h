#pragma once

#include "../scene/GameObjectId.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace sentwin::runtime {

enum class ScriptDiagnosticCategory : std::uint8_t {
    RuntimeMissing,
    CompileError,
    AssemblyLoadFailed,
    TypeMissing,
    PropertyMigrationFailed,
    InstanceCreateFailed,
    CallbackException,
    GenerationExpired,
    UnloadFailed,
    ApiMisuse,
    Cancelled,
};

enum class ScriptDiagnosticSeverity : std::uint8_t {
    Info,
    Warning,
    Error,
};

inline const char* script_diagnostic_category_name(
    ScriptDiagnosticCategory category) noexcept {
    switch (category) {
    case ScriptDiagnosticCategory::RuntimeMissing: return "RuntimeMissing";
    case ScriptDiagnosticCategory::CompileError: return "CompileError";
    case ScriptDiagnosticCategory::AssemblyLoadFailed:
        return "AssemblyLoadFailed";
    case ScriptDiagnosticCategory::TypeMissing: return "TypeMissing";
    case ScriptDiagnosticCategory::PropertyMigrationFailed:
        return "PropertyMigrationFailed";
    case ScriptDiagnosticCategory::InstanceCreateFailed:
        return "InstanceCreateFailed";
    case ScriptDiagnosticCategory::CallbackException:
        return "CallbackException";
    case ScriptDiagnosticCategory::GenerationExpired:
        return "GenerationExpired";
    case ScriptDiagnosticCategory::UnloadFailed: return "UnloadFailed";
    case ScriptDiagnosticCategory::ApiMisuse: return "ApiMisuse";
    case ScriptDiagnosticCategory::Cancelled: return "Cancelled";
    }
    return "ApiMisuse";
}

struct ScriptSourceDiagnosticContext {
    std::string asset_uuid;
    std::filesystem::path path;
    std::uint32_t line = 0;
    std::uint32_t column = 0;
    std::string error_code;
};

struct ScriptRuntimeDiagnosticContext {
    std::string script_asset_uuid;
    std::string script_type_id;
    GameObjectId game_object_id;
    std::string lifecycle;
    std::string managed_stack;
};

// One representation is shared by the compiler, native runtime and Editor.
// It contains identities only; it never retains a Scene, Component or Managed
// object.
struct ScriptDiagnostic {
    ScriptDiagnosticCategory category = ScriptDiagnosticCategory::ApiMisuse;
    ScriptDiagnosticSeverity severity = ScriptDiagnosticSeverity::Error;
    std::string summary;
    std::string detail;
    ScriptSourceDiagnosticContext source;
    ScriptRuntimeDiagnosticContext runtime;
    std::uint64_t generation = 0;
    std::uint64_t repeat_count = 1;
};

struct ScriptStatistics {
    double compile_ms = 0.0;
    double load_ms = 0.0;
    double managed_tick_ms = 0.0;
    std::uint64_t interop_calls = 0;
    std::uint64_t managed_alloc_bytes = 0;
    std::uint64_t exception_count = 0;
    std::uint64_t loaded_context_count = 0;
};

} // namespace sentwin::runtime

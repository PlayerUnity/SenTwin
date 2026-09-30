#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace nexus::editor {

struct ScriptCompilationSnapshot {
    std::string project_uuid;
    std::uint64_t project_generation = 0;
    std::uint64_t compile_generation = 0;
    std::filesystem::path assembly_path;
    std::filesystem::path manifest_path;
    std::string latest_diagnostic;
    bool available = false;
    bool latest_failed = false;
};

class IScriptCompilationQuery {
public:
    virtual ~IScriptCompilationQuery() = default;
    virtual ScriptCompilationSnapshot script_compilation_snapshot() const = 0;
};

} // namespace nexus::editor

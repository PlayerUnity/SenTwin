#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>

namespace sentwin::runtime {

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

// Published-only source for an independent host. Loading this snapshot does
// not spawn a compiler, watch Assets, or install Editor project services.
class PublishedScriptAssemblyCatalog final : public IScriptCompilationQuery {
public:
    explicit PublishedScriptAssemblyCatalog(ScriptCompilationSnapshot snapshot)
        : snapshot_(std::move(snapshot)) {}
    ScriptCompilationSnapshot script_compilation_snapshot() const override { return snapshot_; }
private:
    const ScriptCompilationSnapshot snapshot_;
};

} // namespace sentwin::runtime

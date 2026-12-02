#pragma once
#include "ScriptCompileJob.h"
#include "ProjectAssetEventQueue.h"
#include <map>
#include <atomic>

namespace sentwin::editor {
struct ScriptSourceFile {
    std::string hash, uuid;
    std::uint64_t file_id = 0, volume = 0;
};
using ScriptSourceInventory = std::map<std::filesystem::path, ScriptSourceFile>;
std::string script_file_sha256(const std::filesystem::path& path, const std::atomic_bool* cancelled = nullptr);
ScriptSourceInventory collect_script_sources(const std::filesystem::path& assets, const std::atomic_bool* cancelled = nullptr);
std::vector<ProjectAssetEvent> diff_script_sources(const ScriptSourceInventory& before,
    const ScriptSourceInventory& after);
// Worker-only: reads/hashes files. Never invoke from an ImGui drawing function.
bool script_manifest_current(const std::filesystem::path& project,
    const std::filesystem::path& manifest, const std::filesystem::path& core,
    const ScriptSourceInventory& sources, std::string& error, std::string_view project_uuid = {});
}

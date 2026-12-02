#include "editor/ScriptSourceMonitor.h"
#include "runtime/NativeManagedBridge.h"
#include "editor/ScriptPlayGate.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#include <thread>
using namespace sentwin::editor;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
int main() {
    int failures = 0;
    const auto check = [&](bool ok, const char* what) { if (!ok) { ++failures; std::cerr << what << '\n'; } };
    check(script_play_readiness(ScriptCompileJobState::Completed, false, false, true) == ScriptPlayReadiness::Ready,
        "Verified current scripts could not enter Play");
    check(script_play_readiness(ScriptCompileJobState::Completed, false, false, false) == ScriptPlayReadiness::Checking,
        "Old DLL could enter Play without integrity validation");
    check(script_play_readiness(ScriptCompileJobState::Completed, true, false, true) == ScriptPlayReadiness::Failed,
        "Failed latest build fell back to old DLL");
    for (const auto state : {ScriptCompileJobState::Queued, ScriptCompileJobState::CollectingSources,
            ScriptCompileJobState::Compiling, ScriptCompileJobState::Publishing})
        check(script_play_readiness(state, false, false, true) == ScriptPlayReadiness::Compiling,
            "Unsettled compilation entered Play");
    const auto root = fs::temp_directory_path() / (L"脚本 自动刷新 " + std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root / "Assets" / L"脚本");
    auto source = root / "Assets" / L"脚本" / "Test.cs";
    auto meta = source; meta += ".meta";
    std::ofstream(source) << "AAAA";
    std::ofstream(meta) << R"({"uuid":"script-source","assetType":"CSharpScript"})";
    const auto first = collect_script_sources(root / "Assets");
    check(first.size() == 1 && first.begin()->second.uuid == "script-source", "Unicode source/identity collection failed");
    check(diff_script_sources(first, collect_script_sources(root / "Assets")).empty(), "Unchanged source produced changes");
    const auto stamp = fs::last_write_time(source);
    std::ofstream(source) << "BBBB";
    fs::last_write_time(source, stamp);
    const auto second = collect_script_sources(root / "Assets");
    auto events = diff_script_sources(first, second);
    check(events.size() == 1 && events[0].type == ProjectAssetEventType::Modified, "Same-size/same-timestamp save was missed");
    const auto replacement = source.parent_path() / "save.tmp";
    std::ofstream(replacement) << "CCCC";
    fs::remove(source); fs::rename(replacement, source);
    const auto atomic_save = collect_script_sources(root / "Assets");
    events = diff_script_sources(second, atomic_save);
    check(events.size() == 1 && events[0].type == ProjectAssetEventType::Modified && events[0].guid_hint == "script-source", "Atomic save changed identity");
    auto moved = source.parent_path() / "Moved.cs";
    fs::rename(source, moved); // IDE rename leaves the sidecar behind.
    events = diff_script_sources(atomic_save, collect_script_sources(root / "Assets"));
    check(events.size() == 1 && events[0].type == ProjectAssetEventType::Moved && events[0].guid_hint == "script-source", "Filesystem identity did not preserve an IDE rename");
    auto moved_meta = moved; moved_meta += ".meta";
    fs::rename(meta, moved_meta);
    const auto renamed = collect_script_sources(root / "Assets");
    auto folder = moved.parent_path(); auto new_folder = folder.parent_path() / L"移动后的目录";
    fs::rename(folder, new_folder);
    events = diff_script_sources(renamed, collect_script_sources(root / "Assets"));
    check(events.size() == 1 && events[0].type == ProjectAssetEventType::Moved, "Folder rename was not incremental");
    source = new_folder / "Moved.cs";
    const auto current = collect_script_sources(root / "Assets");
    const auto output = root / "Library" / "ScriptAssemblies";
    fs::create_directories(output);
    std::ofstream(output / "ProjectScripts.dll") << "dll";
    std::ofstream(output / "ProjectScripts.pdb") << "pdb";
    const auto core = root / "ScriptCore.dll"; std::ofstream(core) << "api";
    nlohmann::json manifest = {
        {"formatVersion", 2}, {"scriptApiVersion", SENTWIN_MANAGED_BRIDGE_ABI_VERSION}, {"projectUuid", "project"}, {"generation", 1},
        {"assemblySha256", script_file_sha256(output / "ProjectScripts.dll")},
        {"pdbSha256", script_file_sha256(output / "ProjectScripts.pdb")},
        {"scriptCoreSha256", script_file_sha256(core)}};
    manifest["sources"] = nlohmann::json::array({{
        {"path", std::string(reinterpret_cast<const char*>(source.lexically_relative(root).generic_u8string().c_str()))},
        {"assetUuid", "script-source"}, {"sha256", current.begin()->second.hash}}});
    const auto manifest_path = output / "ScriptManifest.json";
    std::ofstream(manifest_path) << manifest.dump();
    std::string error;
    check(script_manifest_current(root, manifest_path, core, current, error, "project"), "Current manifest was rejected");
    check(!script_manifest_current(root, manifest_path, core, current, error, "other-project"), "Foreign project manifest accepted");
    ScriptCompilationSnapshot snapshot; snapshot.available = true; snapshot.project_uuid = "project";
    snapshot.compile_generation = 1; snapshot.manifest_path = manifest_path;
    sentwin::core::ProjectContext project; project.project_uuid = "project"; project.project_root = root; project.assets_root = root / "Assets";
    ScriptSourceMonitor monitor; monitor.configure(project, core);
    const auto pump = [&] {
        std::vector<ProjectAssetEvent> changes;
        for (int i = 0; i < 500; ++i) {
            auto result = monitor.update(snapshot);
            changes.insert(changes.end(), result.begin(), result.end());
            if (!monitor.checking()) return changes;
            std::this_thread::sleep_for(1ms);
        }
        check(false, "Monitor did not settle"); return changes;
    };
    pump(); monitor.request_check();
    check(pump().empty() && monitor.current(snapshot), "Focus recheck retriggered an unchanged source");
    std::ofstream(source) << "DDDD";
    monitor.request_check();
    check(pump().size() == 1 && !monitor.current(snapshot), "Focus/Play integrity check accepted old DLL");
    check(!script_manifest_current(root, manifest_path, core, collect_script_sources(root / "Assets"), error), "Changed source accepted old DLL");
    std::ofstream(output / "ProjectScripts.dll") << "corrupt";
    check(!script_manifest_current(root, manifest_path, core, current, error), "Corrupt output accepted");
    auto before_delete = collect_script_sources(root / "Assets");
    auto current_meta = source; current_meta += ".meta";
    fs::remove(current_meta);
    events = diff_script_sources(before_delete, collect_script_sources(root / "Assets"));
    check(events.size() == 1 && events[0].type == ProjectAssetEventType::MetaDeleted, "Missing metadata regenerated a false identity");
    fs::remove(source);
    events = diff_script_sources(before_delete, collect_script_sources(root / "Assets"));
    check(events.size() == 1 && events[0].type == ProjectAssetEventType::Deleted, "Deleted source missed");
    monitor.request_check(); monitor.update(snapshot); monitor.close();
    project.project_uuid = "second-project"; project.project_root = root / "Second"; project.assets_root = project.project_root / "Assets";
    fs::create_directories(project.assets_root); snapshot = {}; snapshot.project_uuid = project.project_uuid;
    monitor.configure(project, core);
    check(pump().empty() && monitor.current(snapshot), "Old project result leaked into new project");
    monitor.close();
    fs::remove_all(root);
    return failures ? 1 : 0;
}

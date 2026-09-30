#include "../../src/editor/ProjectAssetEventQueue.h"

#include <chrono>
#include <iostream>
#include <thread>
#include <vector>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

ProjectAssetEvent event(
    ProjectAssetEventType type,
    const char* path,
    const char* destination = "",
    const char* guid = "") {
    ProjectAssetEvent result;
    result.type = type;
    result.path = path;
    result.destination = destination;
    result.guid_hint = guid;
    return result;
}

} // namespace

int main() {
    bool passed = true;
    ProjectAssetEventQueueOptions options;
    options.debounce = std::chrono::milliseconds(5);
    options.delete_grace = std::chrono::milliseconds(100);
    options.meta_delete_grace = std::chrono::milliseconds(50);
    auto now = std::chrono::steady_clock::time_point(
        std::chrono::seconds(100));
    ProjectAssetEventQueue queue(options, [&now] { return now; });

    for (int index = 0; index < 20; ++index)
        queue.submit(event(
            ProjectAssetEventType::Modified,
            "assets/materials/live.mat"));
    passed &= require(
        queue.pending_count() == 1 &&
        queue.drain_ready(32, std::chrono::milliseconds(2), true)
                .size() == 1,
        "Repeated Modified events were not coalesced");

    queue.submit(event(
        ProjectAssetEventType::Created,
        "assets/materials/transient.mat"));
    queue.submit(event(
        ProjectAssetEventType::Deleted,
        "assets/materials/transient.mat"));
    passed &= require(
        queue.pending_count() == 0,
        "Created then Deleted temporary asset did not cancel out");

    queue.submit(event(
        ProjectAssetEventType::Deleted,
        "assets/models/old.fbx", "", "stable-guid"));
    queue.submit(event(
        ProjectAssetEventType::Created,
        "assets/models/new.fbx", "", "stable-guid"));
    queue.submit(event(
        ProjectAssetEventType::Moved,
        "assets/models/new.fbx",
        "assets/archive/final.fbx",
        "stable-guid"));
    const auto moved =
        queue.drain_ready(32, std::chrono::milliseconds(2), true);
    passed &= require(
        moved.size() == 1 &&
        moved[0].type == ProjectAssetEventType::Moved &&
        moved[0].path.filename() == "old.fbx" &&
        moved[0].destination.filename() == "final.fbx",
        "GUID move pair or chained move was not merged");

    queue.submit(event(
        ProjectAssetEventType::Deleted,
        "assets/models/grace.fbx"));
    queue.submit(event(
        ProjectAssetEventType::MetaDeleted,
        "assets/models/meta.fbx.meta"));
    now += std::chrono::milliseconds(60);
    const auto meta_ready = queue.drain_ready();
    passed &= require(
        meta_ready.size() == 1 &&
        meta_ready[0].type == ProjectAssetEventType::MetaDeleted,
        "Meta delete grace was not independent from asset delete grace");
    now += std::chrono::milliseconds(50);
    const auto delete_ready = queue.drain_ready();
    passed &= require(
        delete_ready.size() == 1 &&
        delete_ready[0].type == ProjectAssetEventType::Deleted,
        "Asset delete grace did not delay deletion");

    passed &= require(
        !queue.submit(event(
            ProjectAssetEventType::Created,
            "assets/materials/save.mat.tmp.123.4")) &&
        queue.submit(event(
            ProjectAssetEventType::Moved,
            "assets/materials/save.mat.tmp.123.4",
            "assets/materials/save.mat")),
        "Temporary file filtering rejected an atomic publish");
    const auto atomic =
        queue.drain_ready(32, std::chrono::milliseconds(2), true);
    passed &= require(
        atomic.size() == 1 &&
        atomic[0].type == ProjectAssetEventType::Modified &&
        atomic[0].path.filename() == "save.mat",
        "Atomic temporary move was not normalized to Modified");

    for (int index = 0; index < 5; ++index) {
        queue.submit(event(
            ProjectAssetEventType::ImportCompleted,
            ("assets/models/model-" +
             std::to_string(index) + ".fbx").c_str()));
    }
    passed &= require(
        queue.drain_ready(2).size() == 2 &&
        queue.pending_count() == 3,
        "Main-thread event budget was not enforced");
    queue.clear();

    queue.submit(event(ProjectAssetEventType::Created,
        "assets/scripts/创建.cs", "", "script-created"));
    queue.submit(event(ProjectAssetEventType::Modified,
        "assets/scripts/修改.cs", "", "script-modified"));
    queue.submit(event(ProjectAssetEventType::Moved,
        "assets/scripts/Before.cs", "assets/scripts/After.cs", "script-moved"));
    queue.submit(event(ProjectAssetEventType::Deleted,
        "assets/scripts/删除.cs", "", "script-deleted"));
    queue.submit(event(ProjectAssetEventType::MetaDeleted,
        "assets/scripts/Metadata.cs.meta", "", "script-meta-deleted"));
    const auto script_events = queue.drain_ready(
        32, std::chrono::milliseconds(2), true);
    bool script_created = false, script_modified = false,
        script_moved = false, script_deleted = false,
        script_meta_deleted = false;
    for (const auto& script_event : script_events) {
        script_created |= script_event.type == ProjectAssetEventType::Created;
        script_modified |= script_event.type == ProjectAssetEventType::Modified;
        script_moved |= script_event.type == ProjectAssetEventType::Moved;
        script_deleted |= script_event.type == ProjectAssetEventType::Deleted;
        script_meta_deleted |= script_event.type == ProjectAssetEventType::MetaDeleted;
    }
    passed &= require(script_events.size() == 5 && script_created &&
        script_modified && script_moved && script_deleted && script_meta_deleted,
        "C# Script Created/Modified/Moved/Deleted/MetaDeleted events did not survive the queue");

    std::vector<std::thread> workers;
    for (int worker = 0; worker < 8; ++worker) {
        workers.emplace_back([&queue] {
            for (int index = 0; index < 100; ++index) {
                queue.submit(event(
                    ProjectAssetEventType::Modified,
                    "assets/materials/concurrent.mat"));
            }
        });
    }
    for (auto& worker : workers) worker.join();
    passed &= require(
        queue.pending_count() == 1 &&
        queue.drain_ready(
            32, std::chrono::milliseconds(2), true).size() == 1,
        "Concurrent watcher-style submissions were not thread safe");

    return passed ? 0 : 1;
}

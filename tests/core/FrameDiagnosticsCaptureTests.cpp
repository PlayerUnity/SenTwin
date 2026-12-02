#include "../../src/core/FrameDiagnosticsExport.h"
#include <nlohmann/json.hpp>
#include <iostream>
#include <sstream>
#include <thread>
#include <vector>
#include <limits>

using namespace sentwin::core::diagnostics;
static bool check(bool value, const char* message) { if (!value) std::cerr << message << '\n'; return value; }
int main() {
    bool ok = true;
    set_capture(true, true); clear_capture_history();
    { Frame frame(false, nullptr); Scope outer(Stage::EditorUi); { DetailScope inner(Stage::Inspector); } }
    auto snap = freeze_capture();
    const auto& first = snap->frames.at(0);
    const auto ui = size_t(Stage::EditorUi), inspector = size_t(Stage::Inspector);
    ok &= check(first.valid && first.recorded[inspector] && first.inclusive[ui] >= first.exclusive[ui] &&
        std::abs(first.inclusive[ui] - first.exclusive[ui] - first.inclusive[inspector]) < .001, "Inclusive/exclusive nested scopes do not reconcile");
    const auto frozen_size = snap->frames.size;
    for (size_t i = 0; i < 1030; ++i) { Frame frame(false, nullptr); Scope event(Stage::Events); }
    auto rolling = freeze_capture();
    ok &= check(snap->frames.size == frozen_size && rolling->frames.size == 1024 && rolling->frames.overwritten == 7 &&
        rolling->frames.at(0).id < rolling->frames.at(1023).id, "Bounded chronological history or immutable freeze failed");
    TaskTrace task; task.queue(TaskType::ModelLoad, {11, 12, 13, 14}, 64);
    std::thread worker([&] { TaskExecution run(task); task.awaiting_commit(32, 16); }); worker.join();
    { TaskCommit commit(task); }
    task.finish(TaskState::Completed);
    task.cancel_requested(); task.finish(TaskState::Failed); // terminal state must be stable
    auto tasks = freeze_capture(); size_t matching = 0; bool saw_worker = false, terminal = false;
    for (size_t i = 0; i < tasks->tasks.size; ++i) { const auto& e = tasks->tasks.at(i);
        if (e.id != task.id()) continue;
        ++matching; saw_worker |= e.kind == TaskEventKind::Started;
        terminal |= e.kind == TaskEventKind::Terminal && e.state == TaskState::Completed;
        ok &= check(e.owner.project == 11 && e.owner.scene == 12 && e.owner.operation == 13 && e.owner.generation == 14, "Task ownership changed across threads");
    }
    ok &= check(matching == 6 && saw_worker && terminal, "Task lifecycle/commit correlation lost or duplicated");
    { TaskTrace cancelled; cancelled.queue(TaskType::PreviewCpu); cancelled.cancel_requested(TaskReason::NoConsumers);
      TaskExecution run(cancelled); }
    { TaskTrace waiting; waiting.queue(TaskType::PreviewCpu); waiting.start(); waiting.awaiting_commit(); waiting.wait(TaskReason::Budget);
      ok &= check(waiting.status()==TaskState::Waiting,"Temporary wait was recorded as a failure");
      waiting.cancel_requested(TaskReason::Superseded); waiting.finish(TaskState::Cancelled,TaskReason::Superseded); }
    uint64_t destroyed_id=0;
    { TaskTrace destroyed; destroyed.queue(TaskType::SceneValidate); destroyed_id=destroyed.id(); }
    auto destroyed_snapshot=freeze_capture(); bool owner_destroyed=false;
    for(size_t i=0;i<destroyed_snapshot->tasks.size;++i) { const auto& e=destroyed_snapshot->tasks.at(i);
        owner_destroyed |= e.id==destroyed_id && e.kind==TaskEventKind::Terminal && e.state==TaskState::Cancelled && e.reason==TaskReason::OwnerDestroyed; }
    ok &= check(owner_destroyed,"Task destruction did not produce a safe terminal event");
    const auto dropped_before = task_light_metrics().dropped;
    for (int i = 0; i < 600; ++i) { TaskTrace overflow; overflow.queue(TaskType::TextureDecode); overflow.start(); overflow.finish(TaskState::Failed); }
    ok &= check(task_light_metrics().dropped > dropped_before, "Full producer buffer did not report dropped events");
    freeze_capture();
    set_capture(true, false);
    const auto before = freeze_capture()->tasks.size;
    { TaskTrace light; light.queue(TaskType::SceneValidate); light.start(); light.finish(TaskState::Completed); }
    { Frame frame(false, nullptr); DetailScope detail(Stage::Project); Scope base(Stage::Events); }
    auto light = freeze_capture();
    ok &= check(light->tasks.size == before && !light->frames.at(light->frames.size - 1).recorded[size_t(Stage::Project)], "Disabled detail still recorded events/scopes");
    const auto frames_before = light->frames.size;
    set_capture(false); { Frame frame(false, nullptr); Scope scope(Stage::Events); }
    ok &= check(freeze_capture()->frames.size == frames_before, "Disabled capture recorded frames");
    set_capture(true, true);
    auto orphan = std::make_unique<Scope>(Stage::Events); // inactive: must stay harmless
    { Frame frame(false, nullptr); orphan = std::make_unique<Scope>(Stage::Events); }
    { Frame frame(false, nullptr); orphan.reset(); Scope event(Stage::Events); }
    auto invalid = freeze_capture();
    ok &= check(!invalid->frames.at(invalid->frames.size - 2).valid && invalid->frames.at(invalid->frames.size - 1).valid && invalid->scope_faults > 0,
        "Expired scope contaminated a new frame or invalid frame was not marked");
    auto synthetic = std::make_shared<CaptureSnapshot>();
    for (unsigned i = 1; i <= 100; ++i) { FrameSample f; f.valid = true; f.recorded[ui] = true; f.exclusive[ui] = i; synthetic->frames.push(f); }
    FrameSample bad; bad.valid = true; bad.recorded[ui] = true; bad.exclusive[ui] = std::numeric_limits<double>::quiet_NaN(); synthetic->frames.push(bad);
    const auto summary = synthetic->summary(Stage::EditorUi);
    ok &= check(summary.valid && summary.samples == 100 && summary.p50 == 50 && summary.p95 == 95 && !synthetic->summary(Stage::Physics).valid,
        "Percentile or invalid/missing sample contract failed");
    std::ostringstream json; ok &= check(write_capture_json(json, *synthetic), "Export failed");
    const auto parsed = nlohmann::json::parse(json.str());
    ok &= check(parsed["version"] == CaptureSnapshot::schema_version && parsed["gpu_frames"].is_array() && parsed["frames"].size() == 101 && parsed["frames"][100]["exclusive_ms"][ui].is_null() &&
        parsed["frames"][0]["exclusive_ms"][size_t(Stage::Physics)].is_null(), "Structured export omitted invalid/missing markers");
    ok &= check(parsed["counter_names"].size()==counter_count && parsed["stage_names"].size()==stage_count,
        "Export schema does not describe all counter/stage columns");
    std::ostringstream task_json; ok &= check(write_capture_json(task_json, *tasks), "Task export failed");
    ok &= check(nlohmann::json::parse(task_json.str())["task_events"].size() == tasks->tasks.size, "Frozen task export is incomplete");
    // Many independent producers; no shared worker lock or dangling task owner.
    std::vector<std::thread> workers;
    for (unsigned i = 0; i < 8; ++i) workers.emplace_back([i] { for (unsigned j = 0; j < 10; ++j) {
        TaskTrace t; t.queue(TaskType::ScriptCompile, {i + 1, 0, 1, j + 1}); TaskExecution run(t); t.awaiting_commit(); t.finish(TaskState::Completed);
    }});
    for (auto& w : workers) w.join();
    auto concurrent = freeze_capture();
    ok &= check(concurrent->tasks.size > light->tasks.size, "Worker events were not published");
    std::atomic<unsigned> registered{0}; std::atomic_bool release{false};
    const auto overflow_before = task_light_metrics().producer_overflow;
    workers.clear();
    for (unsigned i=0;i<34;++i) workers.emplace_back([&] {
        TaskTrace t; t.queue(TaskType::PreviewCpu); ++registered;
        while (!release.load()) std::this_thread::yield();
        t.finish(TaskState::Cancelled,TaskReason::NoConsumers);
    });
    while (registered.load()!=34) std::this_thread::yield();
    release=true; for (auto& w:workers) w.join();
    ok &= check(task_light_metrics().producer_overflow>overflow_before,"Producer registration overflow was not bounded/counted");
    freeze_capture();
    bool refused_foreign = false;
    std::thread foreign([&] { refused_foreign = !freeze_capture(); }); foreign.join();
    ok &= check(refused_foreign,"A second consumer could race the host snapshot/drain");
    request_capture(false); { Frame frame(false,nullptr); }
    ok &= check(!capture_enabled.load(),"Capture switch was not applied at host boundary");
    request_capture(true,true); { Frame frame(false,nullptr); }
    ok &= check(capture_enabled.load() && !freeze_capture()->frames.at(freeze_capture()->frames.size-1).interval_valid,
        "New capture reused an old interval across a disabled gap");
    { Frame frame(false,nullptr); std::array<std::optional<Scope>,65> nested;
      for(auto& scope:nested)scope.emplace(Stage::Events); }
    ok &= check(!freeze_capture()->frames.at(freeze_capture()->frames.size-1).valid,"Scope stack overflow was silently treated as a valid sample");
    const auto fault_before=task_light_metrics().faults;
    state.last_report=Clock::now()-std::chrono::seconds(6);
    { Frame frame(true,+[](unsigned,const Window&){throw std::runtime_error("test-only recorder fault");}); }
    ok &= check(task_light_metrics().faults>fault_before,"Recorder exception escaped or was not counted");
    CaptureExporter exporter;
    const auto folder = std::filesystem::temp_directory_path() / ("SenTwinCapture-" + std::to_string(monotonic_nanoseconds()));
    std::filesystem::create_directory(folder); const auto path = folder / "capture.json";
    ok &= check(exporter.start(path, tasks) && !exporter.start(path, tasks), "Exporter accepted multiple simultaneous snapshots");
    std::optional<CaptureExportResult> result;
    while (!(result = exporter.poll())) std::this_thread::yield();
    std::ifstream file(path); nlohmann::json exported; file >> exported; file.close();
    ok &= check(*result == CaptureExportResult::Saved && exported["version"] == CaptureSnapshot::schema_version, "Asynchronous export failed");
    const auto original_size=std::filesystem::file_size(path);
    ok &= check(exporter.start(path,tasks),"Existing-file refusal test could not start");
    while(!(result=exporter.poll()))std::this_thread::yield();
    ok &= check(*result==CaptureExportResult::IoError && std::filesystem::file_size(path)==original_size,
        "Export overwrote an existing capture");
    ok &= check(exporter.start(folder/"missing"/"capture.json",tasks),"Failed export was not admitted for the IO test");
    while (!(result=exporter.poll())) std::this_thread::yield();
    ok &= check(*result==CaptureExportResult::IoError,"Unwritable/missing destination was reported as saved");
    std::cout << "FixedDiagnosticsBytes=" << sizeof(host_windows)+sizeof(host_history)+sizeof(host_task_history)+sizeof(host_gpu_history)+sizeof(task_detail::producers)
        << " SnapshotBytes=" << sizeof(CaptureSnapshot) << '\n';
    std::filesystem::remove(path); std::filesystem::remove(folder);
    set_capture(false);
    return ok ? 0 : 1;
}

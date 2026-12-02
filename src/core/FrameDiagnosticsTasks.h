#pragma once

// Value-only task extension of FrameDiagnostics. No resource/Scene ownership,
// dynamic event names, error strings, or user input is captured here.
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <limits>
#include <memory>

namespace sentwin::core::diagnostics {
using Clock = std::chrono::steady_clock;
inline std::atomic_bool capture_enabled{false}, detailed_capture_enabled{false};
inline std::atomic<uint64_t> capture_generation{1};
inline std::atomic<int> pending_capture_mode{-1};
inline void request_capture(bool enabled, bool detailed = false) noexcept { pending_capture_mode.store(enabled ? (detailed ? 2 : 1) : 0); }
inline void set_capture(bool enabled, bool detailed = false) noexcept {
    // Applied by the host at a frame boundary. Existing task IDs remain valid;
    // events born in another capture are explicitly marked partial.
    if (capture_enabled.exchange(enabled) != enabled || detailed_capture_enabled.load() != (enabled && detailed))
        capture_generation.fetch_add(1);
    detailed_capture_enabled.store(enabled && detailed);
}
inline bool begin_host_capture(bool legacy_enabled) noexcept {
    const auto requested = pending_capture_mode.exchange(-1);
    if (requested >= 0) set_capture(requested != 0, requested == 2);
    return legacy_enabled || capture_enabled.load();
}
inline uint64_t monotonic_nanoseconds() noexcept {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count());
}
enum class TaskType : uint8_t { ModelLoad, ChunkRead, ModelImport, ModelDelete, PreviewCpu,
    TextureDecode, RegistryVerify, EnvironmentPrepare, SceneValidate, ScriptCompile, Count };
inline constexpr std::array task_type_names{"ModelLoad", "ChunkRead", "ModelImport", "ModelDelete", "PreviewCpu",
    "TextureDecode", "RegistryVerify", "EnvironmentPrepare", "SceneValidate", "ScriptCompile"};
enum class TaskState : uint8_t { Queued, Running, AwaitingCommit, Committing, Waiting, Completed, Failed, Cancelled, Count };
inline constexpr std::array task_state_names{"Queued", "Running", "AwaitingCommit", "Committing", "Waiting", "Completed", "Failed", "Cancelled"};
enum class TaskReason : uint8_t { None, UserOrLifecycle, Superseded, NoConsumers, DataOrIoError,
    Budget, OwnerDestroyed, PublicationRejected, Count };
inline constexpr std::array task_reason_names{"None", "UserOrLifecycle", "Superseded", "NoConsumers", "DataOrIoError",
    "Budget", "OwnerDestroyed", "PublicationRejected"};
enum class TaskEventKind : uint8_t { Enqueued, Started, ExecutionEnded, CancelRequested, CommitBegin, CommitEnd, Terminal, Memory, Waiting };
struct TaskOwner {
    uint64_t project = 0, scene = 0, operation = 0, generation = 0;
};
// Hash only a stable public UUID, never arbitrary paths, secrets or UI input.
inline uint64_t diagnostic_identity(const char* uuid) noexcept {
    uint64_t hash = 1469598103934665603ull;
    if (uuid) for (; *uuid; ++uuid) { hash ^= static_cast<unsigned char>(*uuid); hash *= 1099511628211ull; }
    return hash;
}
struct TaskEvent {
    uint64_t id = 0, capture = 0, born_capture = 0, time_ns = 0;
    TaskOwner owner{};
    uint64_t queued_ns = 0, started_ns = 0, execution_end_ns = 0, commit_ns = 0;
    uint64_t estimated_bytes = UINT64_MAX, actual_bytes = UINT64_MAX, result_bytes = UINT64_MAX;
    uint64_t first_commit_ns = 0;
    uint64_t execution_ns = 0;
    uint32_t producer = 0;
    TaskType type{};
    TaskState state{};
    TaskReason reason{};
    TaskEventKind kind{};
};
struct TaskLightMetrics {
    std::array<uint64_t, static_cast<size_t>(TaskState::Count)> states{};
    std::array<std::array<uint64_t,size_t(TaskState::Count)>,size_t(TaskType::Count)> types{};
    uint64_t publication_rejections=0;
    uint64_t dropped = 0, producer_overflow = 0, faults = 0;
};
namespace task_detail {
inline constexpr size_t producer_count = 32, producer_capacity = 256;
struct Producer {
    std::atomic_bool claimed{false};
    std::atomic<uint64_t> read{0}, written{0};
    std::array<TaskEvent, producer_capacity> events{};
};
inline std::array<Producer, producer_count> producers{};
inline std::array<std::atomic<uint64_t>, static_cast<size_t>(TaskState::Count)> counts{};
inline std::array<std::array<std::atomic<uint64_t>,size_t(TaskState::Count)>,size_t(TaskType::Count)> type_counts{};
inline std::atomic<uint64_t> publication_rejections{0};
inline std::atomic<uint64_t> sequence{1}, dropped{0}, producer_overflow{0}, faults{0};
struct Registration {
    int slot = -1;
    ~Registration() { if (slot >= 0) producers[slot].claimed.store(false, std::memory_order_release); }
};
inline thread_local Registration registration;
inline void emit(TaskEvent event) noexcept {
    if (!detailed_capture_enabled.load(std::memory_order_relaxed)) return;
    if (registration.slot < 0) {
        for (size_t i = 0; i < producers.size(); ++i) {
            auto& p = producers[i];
            bool expected = false;
            if (p.read.load(std::memory_order_acquire) != p.written.load(std::memory_order_acquire)) continue;
            if (p.claimed.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
                registration.slot = static_cast<int>(i); break;
            }
        }
        if (registration.slot < 0) { ++producer_overflow; ++dropped; return; }
    }
    auto& p = producers[registration.slot];
    const auto write = p.written.load(std::memory_order_relaxed);
    if (write - p.read.load(std::memory_order_acquire) >= producer_capacity) { ++dropped; return; }
    event.producer = static_cast<uint32_t>(registration.slot);
    p.events[write % producer_capacity] = event;
    p.written.store(write + 1, std::memory_order_release);
}
} // namespace task_detail
inline TaskLightMetrics task_light_metrics() noexcept {
    TaskLightMetrics result;
    for (size_t i = 0; i < result.states.size(); ++i) result.states[i] = task_detail::counts[i].load();
    for(size_t t=0;t<result.types.size();++t)for(size_t s=0;s<result.states.size();++s)result.types[t][s]=task_detail::type_counts[t][s].load();
    result.publication_rejections=task_detail::publication_rejections.load();
    result.dropped = task_detail::dropped.load(); result.producer_overflow = task_detail::producer_overflow.load();
    result.faults = task_detail::faults.load(); return result;
}
// Exactly one host consumer drains; producers never lock or wait for that host.
template<class Consumer> inline void drain_task_events(Consumer&& consume) noexcept {
    for (auto& p : task_detail::producers) {
        auto read = p.read.load(std::memory_order_relaxed);
        const auto end = p.written.load(std::memory_order_acquire);
        for (; read < end; ++read) consume(p.events[read % task_detail::producer_capacity]);
        p.read.store(read, std::memory_order_release);
    }
}
class TaskTrace {
public:
    TaskTrace() = default;
    TaskTrace(const TaskTrace&) = delete;
    TaskTrace& operator=(const TaskTrace&) = delete;
    ~TaskTrace() { if (id_ && !terminal(state_.load())) finish(TaskState::Cancelled, cancellation_requested() ? cancel_reason_.load() : TaskReason::OwnerDestroyed); }
    void queue(TaskType type, TaskOwner owner = {}, uint64_t estimated = UINT64_MAX, uint64_t enqueued_ns = 0) noexcept {
        if(size_t(type)>=size_t(TaskType::Count)){++task_detail::faults;return;}
        if (id_ && !terminal(state_.load())) return;
        // A coordinator may reuse its control only after consuming the old
        // future. Terminal counters are cumulative, not retained live objects.
        state_ = TaskState::Queued; cancel_reason_ = TaskReason::None;
        queued_ = 0; started_ = 0; execution_end_ = 0; commit_started_ = 0; commit_total_ = 0; first_commit_ = 0; actual_ = UINT64_MAX; result_ = UINT64_MAX;
        execution_total_ = 0; segment_started_ = 0;
        auto next = task_detail::sequence.load();
        while (next && next != UINT64_MAX && !task_detail::sequence.compare_exchange_weak(next, next + 1)) {}
        if (!next || next == UINT64_MAX) { id_ = 0; ++task_detail::faults; return; }
        id_ = next;
        type_ = type; owner_ = owner; estimated_ = estimated;
        born_ = detailed_capture_enabled.load() ? capture_generation.load() : 0;
        queued_ = detailed_capture_enabled.load() && enqueued_ns ? enqueued_ns : stamp(); ++task_detail::counts[static_cast<size_t>(TaskState::Queued)];
        ++task_detail::type_counts[size_t(type_)][size_t(TaskState::Queued)];
        emit(TaskEventKind::Enqueued);
    }
    uint64_t id() const noexcept { return id_; }
    TaskState status() const noexcept { return state_.load(); }
    bool cancellation_requested() const noexcept { return cancel_reason_.load() != TaskReason::None; }
    TaskReason cancellation_reason() const noexcept { return cancel_reason_.load(); }
    void start() noexcept {
        if (!id_ || terminal(state_.load()) || state_.load() == TaskState::Running) return;
        const auto now = stamp(); segment_started_ = now;
        uint64_t expected = 0; started_.compare_exchange_strong(expected, now);
        transition(TaskState::Running, TaskEventKind::Started);
    }
    void cancel_requested(TaskReason why = TaskReason::UserOrLifecycle) noexcept {
        if (!id_ || terminal(state_.load())) return;
        if (why == TaskReason::None) why = TaskReason::UserOrLifecycle;
        auto expected = TaskReason::None;
        if (!cancel_reason_.compare_exchange_strong(expected, why)) return;
        emit(TaskEventKind::CancelRequested, why);
    }
    void awaiting_commit(uint64_t actual = UINT64_MAX, uint64_t result = UINT64_MAX) noexcept {
        actual_ = actual; result_ = result; end_execution();
        transition(TaskState::AwaitingCommit, TaskEventKind::ExecutionEnded);
    }
    void memory(uint64_t actual, uint64_t result = UINT64_MAX) noexcept { actual_ = actual; result_ = result; emit(TaskEventKind::Memory); }
    void wait(TaskReason why) noexcept {
        if (state_.load() == TaskState::Committing) end_commit();
        transition(TaskState::Waiting, TaskEventKind::Waiting, why);
    }
    void begin_commit() noexcept {
        if (!id_ || terminal(state_.load())) return;
        const auto now = stamp(); commit_started_ = now;
        uint64_t expected = 0; first_commit_.compare_exchange_strong(expected, now);
        transition(TaskState::Committing, TaskEventKind::CommitBegin);
    }
    void end_commit() noexcept {
        const auto end = stamp(), begin = commit_started_.exchange(0);
        if (begin && end >= begin) commit_total_.fetch_add(end - begin);
        transition(TaskState::AwaitingCommit, TaskEventKind::CommitEnd);
    }
    void finish(TaskState outcome, TaskReason why = TaskReason::None) noexcept {
        if (!terminal(outcome)) return;
        if (state_.load() == TaskState::Committing) end_commit();
        if (state_.load() == TaskState::Running) end_execution();
        transition(outcome, TaskEventKind::Terminal, why);
    }
private:
    void end_execution() noexcept {
        const auto end = stamp(), begin = segment_started_.exchange(0);
        if (begin && end >= begin) { execution_total_.fetch_add(end - begin); execution_end_ = end; }
    }
    static bool terminal(TaskState s) noexcept { return s == TaskState::Completed || s == TaskState::Failed || s == TaskState::Cancelled; }
    static uint64_t stamp() noexcept { return detailed_capture_enabled.load(std::memory_order_relaxed) ? monotonic_nanoseconds() : 0; }
    void transition(TaskState next, TaskEventKind kind, TaskReason reason = TaskReason::None) noexcept {
        if (!id_) return;
        auto old = state_.load();
        do { if (terminal(old)) return; } while (!state_.compare_exchange_weak(old, next));
        if (old != next) {
            --task_detail::counts[static_cast<size_t>(old)]; ++task_detail::counts[static_cast<size_t>(next)];
            --task_detail::type_counts[size_t(type_)][size_t(old)];++task_detail::type_counts[size_t(type_)][size_t(next)];
            if(terminal(next)&&reason==TaskReason::PublicationRejected)++task_detail::publication_rejections;
        }
        emit(kind, reason);
    }
    void emit(TaskEventKind kind, TaskReason reason = TaskReason::None) const noexcept {
        if (!id_ || !detailed_capture_enabled.load(std::memory_order_relaxed)) return;
        task_detail::emit({id_, capture_generation.load(), born_, monotonic_nanoseconds(), owner_,
            queued_.load(), started_.load(), execution_end_.load(), commit_total_.load(), estimated_, actual_.load(), result_.load(),
            first_commit_.load(), execution_total_.load(), 0, type_, state_.load(), reason, kind});
    }
    uint64_t id_ = 0, born_ = 0, estimated_ = UINT64_MAX;
    TaskType type_{}; TaskOwner owner_{};
    std::atomic<TaskState> state_{TaskState::Queued};
    std::atomic<TaskReason> cancel_reason_{TaskReason::None};
    std::atomic<uint64_t> queued_{0}, started_{0}, execution_end_{0}, commit_started_{0}, commit_total_{0}, first_commit_{0}, actual_{UINT64_MAX}, result_{UINT64_MAX};
    std::atomic<uint64_t> execution_total_{0}, segment_started_{0};
};
// CPU attempt only. Publication is deliberately a separate explicit interval.
class TaskExecution {
public:
    explicit TaskExecution(TaskTrace& task) noexcept : task_(task) { task_.start(); }
    ~TaskExecution() {
        if (task_.status() == TaskState::Running)
            task_.finish(task_.cancellation_requested() ? TaskState::Cancelled : TaskState::Failed,
                task_.cancellation_requested() ? task_.cancellation_reason() : TaskReason::DataOrIoError);
    }
private: TaskTrace& task_;
};
inline std::shared_ptr<TaskTrace> make_task_trace() noexcept {
    try { return std::make_shared<TaskTrace>(); } catch (...) { ++task_detail::faults; return {}; }
}
class TaskCommit {
public:
    explicit TaskCommit(TaskTrace& task) noexcept : task_(task) { task_.begin_commit(); }
    ~TaskCommit() { if (task_.status() == TaskState::Committing) task_.end_commit(); }
private: TaskTrace& task_;
};
// Adapter for existing jobs whose original terminal state is authoritative.
// The predicate is local to the running job, never stored by the recorder.
template<class Outcome> class TaskAttempt {
public:
    TaskAttempt(TaskTrace& task, Outcome outcome) noexcept : task_(task), outcome_(outcome) { task_.start(); }
    ~TaskAttempt() noexcept {
        const auto state = outcome_();
        if (state == TaskState::AwaitingCommit) task_.awaiting_commit();
        else task_.finish(state, state == TaskState::Cancelled ? TaskReason::UserOrLifecycle : TaskReason::DataOrIoError);
    }
private: TaskTrace& task_; Outcome outcome_;
};
} // namespace sentwin::core::diagnostics

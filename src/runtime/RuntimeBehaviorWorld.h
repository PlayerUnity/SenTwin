#pragma once

#include "RuntimeBehaviorRegistry.h"
#include "RuntimeFixedStepClock.h"
#include "ScriptRuntime.h"
#include "RuntimeIdentity.h"

#include <cstddef>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <utility>

class Scene;

namespace sentwin::runtime {

struct RuntimeBehaviorInstanceId {
    GameObjectId game_object_id;
    std::size_t component_slot = 0;
    auto operator<=>(const RuntimeBehaviorInstanceId&) const = default;
};

struct RuntimeBehaviorWorldIdentity {
    std::string project_uuid;
    sentwin::runtime::SceneIdentity scene_identity;
    sentwin::runtime::PlaySessionGeneration play_session_generation;
    sentwin::runtime::RuntimeEpoch runtime_epoch;

    bool valid() const noexcept {
        return !project_uuid.empty() && scene_identity.valid() &&
            play_session_generation.valid() && runtime_epoch.valid();
    }
};

struct RuntimeBehaviorWorldStatistics {
    std::uint64_t instances_created = 0;
    std::uint64_t instance_create_failures = 0;
    std::uint64_t awake_calls = 0;
    std::uint64_t enable_calls = 0;
    std::uint64_t start_calls = 0;
    std::uint64_t fixed_update_calls = 0;
    std::uint64_t update_calls = 0;
    std::uint64_t late_update_calls = 0;
    std::uint64_t disable_calls = 0;
    std::uint64_t destroy_calls = 0;
    std::uint64_t queued_mutations = 0;
    std::uint64_t applied_mutations = 0;
    std::uint64_t rejected_expired_requests = 0;
    std::uint64_t dropped_expired_physics_events = 0;
    std::size_t active_scripts = 0;
    std::uint64_t script_update_count = 0;
    std::uint64_t script_exception_count = 0;
    double script_callback_milliseconds = 0.0;
};

struct RuntimeBehaviorError {
    sentwin::runtime::PlaySessionGeneration play_session_generation;
    GameObjectId game_object_id;
    sentwin::scene::BehaviorTypeId behavior_type_id;
    std::string callback;
    std::string message;
    std::uint64_t repeat_count = 1;
    ScriptDiagnostic diagnostic;
};

struct RuntimeBehaviorFrameStatistics {
    std::uint64_t frame_sequence = 0;
    std::size_t behavior_count = 0;
    std::size_t update_count = 0;
    std::size_t mutation_count = 0;
    double cpu_behavior_milliseconds = 0.0;
    std::size_t active_scripts = 0;
    std::size_t script_update_count = 0;
    std::size_t script_exception_count = 0;
    double script_callback_milliseconds = 0.0;
    bool budget_exceeded = false;
};

struct RuntimeScriptBinding {
    IScriptRuntime* runtime = nullptr;
    std::uint64_t generation = 0;

    bool valid() const noexcept {
        return runtime != nullptr && generation != 0;
    }
};

enum class RuntimeBehaviorWorldStatus : std::uint8_t {
    Success,
    NoChange,
    InvalidIdentity,
    AlreadyInitialized,
    NotInitialized,
    ExpiredSession,
    MutationFailed,
};

struct RuntimeBehaviorWorldResult {
    RuntimeBehaviorWorldStatus status = RuntimeBehaviorWorldStatus::Success;
    std::size_t affected_instances = 0;
    std::size_t failed_instances = 0;
    std::string diagnostic;

    bool success() const noexcept {
        return status == RuntimeBehaviorWorldStatus::Success ||
            status == RuntimeBehaviorWorldStatus::NoChange;
    }
};

using RuntimeBehaviorTraceSink = std::function<void(std::string_view)>;
using RuntimeBehaviorErrorSink = std::function<void(const RuntimeBehaviorError&)>;


class RuntimeBehaviorWorld final : public IRuntimeMutation {
public:
    RuntimeBehaviorWorld();
    ~RuntimeBehaviorWorld() override;
    RuntimeBehaviorWorld(const RuntimeBehaviorWorld&) = delete;
    RuntimeBehaviorWorld& operator=(const RuntimeBehaviorWorld&) = delete;

    RuntimeBehaviorWorldResult initialize(
        Scene& scene,
        const RuntimeBehaviorRegistry& registry,
        RuntimeBehaviorWorldIdentity identity,
        IRuntimeMutation& mutation_sink,
        RuntimeBehaviorTraceSink trace_sink = {},
        RuntimeScriptBinding script_binding = {});
    void set_input_provider(IRuntimeInputProvider* provider) noexcept {
        input_provider_ = provider;
    }
    void set_physics_provider(sentwin::physics::IRuntimePhysics* provider) noexcept {
        physics_provider_ = provider;
    }
    void set_camera_query(const IRuntimeCameraQuery* provider) noexcept { camera_query_ = provider; }
    void set_error_sink(RuntimeBehaviorErrorSink sink) {
        error_sink_ = std::move(sink);
    }
    void set_error_pause_enabled(bool enabled) noexcept {
        error_pause_enabled_ = enabled;
    }
    bool consume_error_pause_request() noexcept {
        return std::exchange(error_pause_requested_, false);
    }
    void set_cpu_budget_milliseconds(double value) noexcept {
        cpu_budget_milliseconds_ = value > 0.0 ? value : 0.0;
    }
    const RuntimeBehaviorFrameStatistics& frame_statistics() const noexcept {
        return frame_statistics_;
    }
    std::size_t folded_error_count() const noexcept { return errors_.size(); }

    RuntimeBehaviorWorldResult begin_frame(
        Scene& scene,
        const RuntimeBehaviorRegistry& registry,
        sentwin::runtime::PlaySessionGeneration play_session,
        sentwin::runtime::RuntimeEpoch runtime_epoch);
    RuntimeBehaviorWorldResult fixed_update(
        sentwin::runtime::PlaySessionGeneration play_session,
        sentwin::runtime::RuntimeEpoch runtime_epoch,
        float fixed_delta_time);
    RuntimeBehaviorWorldResult update(
        sentwin::runtime::PlaySessionGeneration play_session,
        sentwin::runtime::RuntimeEpoch runtime_epoch,
        float delta_time);
    RuntimeBehaviorWorldResult late_update(
        sentwin::runtime::PlaySessionGeneration play_session,
        sentwin::runtime::RuntimeEpoch runtime_epoch,
        float delta_time);
    RuntimeBehaviorWorldResult dispatch_physics_events(Scene& scene,
        std::span<const sentwin::physics::PhysicsContactEvent> events,
        sentwin::physics::PhysicsGeneration expected_generation);
    RuntimeBehaviorWorldResult dispatch_ui_pointer_events(Scene& scene,
        std::span<const ui::UIPointerEvent> events);
    RuntimeBehaviorWorldResult end_frame(
        Scene& scene,
        const RuntimeBehaviorRegistry& registry);
    RuntimeBehaviorWorldResult stop(Scene& scene) noexcept;
    // Explicit host safe boundaries; never called from inside a callback.
    RuntimeBehaviorWorldResult commit_pending_mutations(Scene& scene, const RuntimeBehaviorRegistry& registry) {
        if (dispatching_) return {RuntimeBehaviorWorldStatus::MutationFailed,
            0, 0, "Cannot commit mutations during a Behavior callback"};
        auto result = flush_mutations();
        return result.success() ? synchronize_instances(scene, registry) : result;
    }
    RuntimeBehaviorWorldResult refresh_runtime_input() { return capture_input_snapshot(); }

    SceneSwitchReply scene_switch(const SceneSwitchCommand& command) override {
        return mutation_sink_ ? mutation_sink_->scene_switch(command) : scene_switch_not_supported();
    }
    RuntimeBehaviorResult apply(
        const RuntimeMutationRequest& request) override;
    RuntimeGameObjectCreateResult create_runtime_game_object(
        const RuntimeGameObjectCreateRequest& request) override;
    std::optional<Transform> read_local_transform(
        const GameObjectId& object_id) const override;
    std::optional<RuntimeLocalLightState> read_local_light(const RuntimeLocalLightIdentity&) const override;

    bool initialized() const noexcept { return initialized_; }
    std::optional<ui::RuntimeTextRead> read_input_field(const GameObjectId& id,std::uint64_t instance) const override {
        return initialized_ && accepting_mutations_ && mutation_sink_ ? mutation_sink_->read_input_field(id,instance) : std::nullopt;
    }
    std::size_t instance_count() const noexcept { return instances_.size(); }
    const RuntimeBehaviorWorldStatistics& statistics() const noexcept {
        return statistics_;
    }
    const RuntimeBehaviorWorldIdentity& identity() const noexcept {
        return identity_;
    }

private:
    struct InstanceEntry;
    using InstanceTable =
        std::map<RuntimeBehaviorInstanceId, std::unique_ptr<InstanceEntry>>;

    RuntimeBehaviorWorldResult synchronize_instances(
        Scene& scene, const RuntimeBehaviorRegistry& registry);
    RuntimeBehaviorWorldResult capture_input_snapshot();
    RuntimeBehaviorWorldResult flush_mutations();
    RuntimeBehaviorWorldResult dispatch_fixed(float delta_time);
    RuntimeBehaviorWorldResult dispatch_update(float delta_time, bool late);
    RuntimeBehaviorContext callback_context(
        const RuntimeBehaviorInstanceId& id,
        float delta_time,
        float fixed_delta_time);
    std::vector<RuntimeBehaviorInstanceId> execution_order() const;
    bool current_session(
        sentwin::runtime::PlaySessionGeneration play_session,
        sentwin::runtime::RuntimeEpoch runtime_epoch) const noexcept;
    void trace_summary(std::string_view event) const;
    void record_callback_error(
        InstanceEntry& entry, const RuntimeBehaviorInstanceId& id,
        std::string_view callback, const RuntimeBehaviorResult& result);
    void disable_failed_instances();
    void refresh_active_script_count() noexcept;
    void record_script_callback_time(
        const InstanceEntry& entry,
        std::chrono::steady_clock::time_point started_at) noexcept;

    RuntimeBehaviorWorldIdentity identity_;
    InstanceTable instances_;
    std::vector<RuntimeMutationRequest> pending_mutations_;
    IRuntimeMutation* mutation_sink_ = nullptr;
    RuntimeBehaviorTraceSink trace_sink_;
    RuntimeBehaviorErrorSink error_sink_;
    IRuntimeInputProvider* input_provider_ = nullptr;
    sentwin::physics::IRuntimePhysics* physics_provider_ = nullptr;
    const IRuntimeCameraQuery* camera_query_ = nullptr;
    RuntimeScriptBinding script_binding_;
    std::shared_ptr<const InputActionSnapshot> frame_input_;
    RuntimeBehaviorWorldStatistics statistics_;
    RuntimeBehaviorFrameStatistics frame_statistics_;
    std::map<std::string, RuntimeBehaviorError> errors_;
    bool initialized_ = false;
    bool dispatching_ = false;
    bool accepting_mutations_ = false;
    std::uint64_t next_mutation_sequence_ = 1;
    std::uint64_t frame_sequence_ = 0;
    double cpu_budget_milliseconds_ = 2.0;
    bool error_pause_enabled_ = false;
    bool error_pause_requested_ = false;
    bool frame_open_ = false;
    bool update_dispatched_ = false;
    bool late_update_dispatched_ = false;
};

} // namespace sentwin::runtime

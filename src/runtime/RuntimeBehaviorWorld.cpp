#include "RuntimeBehaviorWorld.h"

#include "../scene/BehaviorComponent.h"
#include "../scene/GameObject.h"
#include "../scene/Scene.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <functional>
#include <set>
#include <sstream>
#include <unordered_map>

namespace nexus::runtime {

std::uint32_t RuntimeFixedStepClock::consume_frame(float delta_time) noexcept {
    if (!std::isfinite(delta_time) || delta_time <= 0.0f ||
        !std::isfinite(fixed_delta_) || fixed_delta_ <= 0.0f ||
        maximum_steps_ == 0) return 0;
    accumulator_ += std::clamp(delta_time, 0.0f, 0.25f);
    std::uint32_t steps = 0;
    while (accumulator_ + 1e-9 >= fixed_delta_ && steps < maximum_steps_) {
        accumulator_ -= fixed_delta_;
        ++steps;
    }
    if (steps == maximum_steps_)
        accumulator_ = std::min(accumulator_, static_cast<double>(fixed_delta_));
    return steps;
}

struct RuntimeBehaviorWorld::InstanceEntry {
    explicit InstanceEntry(std::unique_ptr<IRuntimeBehavior> value)
        : behavior(std::move(value)), lifecycle(*behavior) {}

    std::unique_ptr<IRuntimeBehavior> behavior;
    RuntimeBehaviorLifecycle lifecycle;
    nexus::scene::BehaviorTypeId type_id;
    std::uint64_t runtime_instance_generation = 0;
    std::int32_t execution_order = 0;
    bool object_active = true;
    bool behavior_enabled = true;
    bool failed = false;
};

RuntimeBehaviorWorld::~RuntimeBehaviorWorld() = default;
RuntimeBehaviorWorld::RuntimeBehaviorWorld() = default;

namespace {

RuntimeBehaviorWorldResult failed(
    RuntimeBehaviorWorldStatus status, std::string diagnostic) {
    return {status, 0, 0, std::move(diagnostic)};
}

} // namespace

RuntimeBehaviorWorldResult RuntimeBehaviorWorld::initialize(
    Scene& scene,
    const RuntimeBehaviorRegistry& registry,
    RuntimeBehaviorWorldIdentity identity,
    IRuntimeMutation& mutation_sink,
    RuntimeBehaviorTraceSink trace_sink) {
    if (initialized_)
        return failed(RuntimeBehaviorWorldStatus::AlreadyInitialized,
            "RuntimeBehaviorWorld is already initialized");
    if (!identity.valid())
        return failed(RuntimeBehaviorWorldStatus::InvalidIdentity,
            "RuntimeBehaviorWorld identity is invalid");

    // Build a complete candidate table without changing the active table.
    InstanceTable candidate;
    std::size_t failures = 0;
    for (const std::unique_ptr<GameObject>& object : scene.game_objects()) {
        if (!object) continue;
        auto* component = object->component<nexus::scene::BehaviorComponent>();
        if (!component) continue;
        const auto validation = registry.validate_component(*component);
        if (!validation.success()) {
            ++failures;
            continue;
        }
        auto created = registry.create_instance(
            component->behavior_type_id(), *component);
        if (!created.success() || !created.instance) {
            ++failures;
            continue;
        }
        const RuntimeBehaviorDescriptor* descriptor = registry.find(
            component->behavior_type_id());
        auto entry = std::make_unique<InstanceEntry>(std::move(created.instance));
        entry->type_id = component->behavior_type_id();
        entry->execution_order = component->execution_order() +
            (descriptor ? descriptor->execution_order : 0);
        entry->object_active = object->active();
        entry->behavior_enabled = component->enabled();
        candidate.emplace(RuntimeBehaviorInstanceId{object->id(), 0},
            std::move(entry));
    }

    identity_ = std::move(identity);
    mutation_sink_ = &mutation_sink;
    trace_sink_ = std::move(trace_sink);
    instances_ = std::move(candidate);
    initialized_ = true;
    accepting_mutations_ = true;
    next_mutation_sequence_ = 1;
    errors_.clear();
    frame_statistics_ = {};
    statistics_ = {};
    frame_sequence_ = 0;
    error_pause_requested_ = false;
    statistics_.instance_create_failures += failures;

    for (const std::unique_ptr<GameObject>& object : scene.game_objects()) {
        if (!object) continue;
        auto* component = object->component<nexus::scene::BehaviorComponent>();
        if (component && !registry.validate_component(*component).success())
            component->resolve_runtime_type(false);
    }

    RuntimeBehaviorWorldResult result;
    result.affected_instances = instances_.size();
    result.failed_instances = failures;
    for (const RuntimeBehaviorInstanceId& id : execution_order()) {
        InstanceEntry& entry = *instances_.at(id);
        const auto before = entry.lifecycle.state();
        auto context = callback_context(id, 0.0f, 0.0f);
        const auto lifecycle_result = entry.lifecycle.synchronize_enabled(
            context, entry.object_active, entry.behavior_enabled);
        if (!lifecycle_result.success()) {
            ++result.failed_instances;
            record_callback_error(entry, id,
                before.awake_called ? "OnEnable" : "Awake",
                lifecycle_result);
        }
        const auto after = entry.lifecycle.state();
        statistics_.awake_calls += !before.awake_called && after.awake_called;
        statistics_.enable_calls += !before.enabled && after.enabled;
        ++statistics_.instances_created;
        if (GameObject* object = scene.game_object(id.game_object_id)) {
            if (auto* component =
                    object->component<nexus::scene::BehaviorComponent>()) {
                component->resolve_runtime_type(true);
                component->set_runtime_state(after.enabled
                    ? nexus::scene::BehaviorRuntimeState::Running
                    : nexus::scene::BehaviorRuntimeState::Disabled);
                entry.runtime_instance_generation =
                    component->runtime_instance_generation();
            }
        }
    }
    trace_summary("initialized");
    return result;
}

bool RuntimeBehaviorWorld::current_session(
    nexus::editor::PlaySessionGeneration play_session,
    nexus::editor::RuntimeEpoch runtime_epoch) const noexcept {
    return initialized_ && play_session == identity_.play_session_generation &&
        runtime_epoch == identity_.runtime_epoch;
}

RuntimeBehaviorWorldResult RuntimeBehaviorWorld::begin_frame(
    Scene& scene,
    const RuntimeBehaviorRegistry& registry,
    nexus::editor::PlaySessionGeneration play_session,
    nexus::editor::RuntimeEpoch runtime_epoch) {
    if (!current_session(play_session, runtime_epoch)) {
        ++statistics_.rejected_expired_requests;
        return failed(RuntimeBehaviorWorldStatus::ExpiredSession,
            "Runtime Behavior frame belongs to an expired Play Session");
    }
    frame_statistics_ = {};
    frame_statistics_.frame_sequence = ++frame_sequence_;
    frame_statistics_.behavior_count = instances_.size();
    frame_input_ = input_provider_ != nullptr
        ? input_provider_->capture_runtime_input()
        : RuntimeInputSnapshot{};
    if (!frame_input_.game_view_focused)
        frame_input_.move_axis = glm::vec2(0.0f);
    if (auto flushed = flush_mutations(); !flushed.success()) return flushed;
    return synchronize_instances(scene, registry);
}

RuntimeBehaviorWorldResult RuntimeBehaviorWorld::fixed_update(
    nexus::editor::PlaySessionGeneration play_session,
    nexus::editor::RuntimeEpoch runtime_epoch,
    float fixed_delta_time) {
    if (!current_session(play_session, runtime_epoch)) {
        ++statistics_.rejected_expired_requests;
        return failed(RuntimeBehaviorWorldStatus::ExpiredSession,
            "FixedUpdate belongs to an expired Play Session");
    }
    return dispatch_fixed(fixed_delta_time);
}

RuntimeBehaviorWorldResult RuntimeBehaviorWorld::update(
    nexus::editor::PlaySessionGeneration play_session,
    nexus::editor::RuntimeEpoch runtime_epoch,
    float delta_time) {
    if (!current_session(play_session, runtime_epoch)) {
        ++statistics_.rejected_expired_requests;
        return failed(RuntimeBehaviorWorldStatus::ExpiredSession,
            "Update belongs to an expired Play Session");
    }
    return dispatch_update(delta_time, false);
}

RuntimeBehaviorWorldResult RuntimeBehaviorWorld::late_update(
    nexus::editor::PlaySessionGeneration play_session,
    nexus::editor::RuntimeEpoch runtime_epoch,
    float delta_time) {
    if (!current_session(play_session, runtime_epoch)) {
        ++statistics_.rejected_expired_requests;
        return failed(RuntimeBehaviorWorldStatus::ExpiredSession,
            "LateUpdate belongs to an expired Play Session");
    }
    return dispatch_update(delta_time, true);
}

RuntimeBehaviorWorldResult RuntimeBehaviorWorld::end_frame(
    Scene& scene,
    const RuntimeBehaviorRegistry& registry) {
    if (!initialized_)
        return failed(RuntimeBehaviorWorldStatus::NotInitialized,
            "RuntimeBehaviorWorld is not initialized");
    if (auto flushed = flush_mutations(); !flushed.success()) return flushed;
    return synchronize_instances(scene, registry);
}

RuntimeBehaviorResult RuntimeBehaviorWorld::apply(
    const RuntimeMutationRequest& request) {
    if (!initialized_ || !accepting_mutations_)
        return RuntimeBehaviorResult::failed(
            "RuntimeBehaviorWorld is not accepting mutations",
            RuntimeBehaviorStatus::InvalidContext);
    if (request.play_session_generation != identity_.play_session_generation ||
        request.runtime_epoch != identity_.runtime_epoch) {
        ++statistics_.rejected_expired_requests;
        return RuntimeBehaviorResult::failed(
            "Runtime mutation belongs to an expired Play Session",
            RuntimeBehaviorStatus::AsyncResultExpired);
    }
    if (!request.target_id.valid())
        return RuntimeBehaviorResult::failed(
            "Runtime mutation target is invalid",
            RuntimeBehaviorStatus::InvalidContext);
    RuntimeMutationRequest queued = request;
    if (queued.sequence == 0) queued.sequence = next_mutation_sequence_++;
    pending_mutations_.push_back(std::move(queued));
    ++statistics_.queued_mutations;
    return RuntimeBehaviorResult::ok();
}

RuntimeGameObjectCreateResult RuntimeBehaviorWorld::create_runtime_game_object(
    const RuntimeGameObjectCreateRequest& request) {
    if (!initialized_ || !accepting_mutations_)
        return {RuntimeBehaviorResult::failed(
            "RuntimeBehaviorWorld is not accepting mutations",
            RuntimeBehaviorStatus::InvalidContext), {}};
    const std::uint64_t sequence = next_mutation_sequence_++;
    const GameObjectId id = GameObjectId::from_string(
        "runtime:" + std::to_string(identity_.play_session_generation.value()) +
        ":" + std::to_string(sequence));
    RuntimeMutationRequest mutation;
    mutation.kind = RuntimeMutationRequest::Kind::CreateGameObject;
    mutation.sequence = sequence;
    mutation.play_session_generation = identity_.play_session_generation;
    mutation.runtime_epoch = identity_.runtime_epoch;
    mutation.target_id = id;
    mutation.parent_id = request.parent_id;
    mutation.name = request.name.empty() ? "GameObject" : request.name;
    mutation.active = request.active;
    mutation.value = request.local_transform;
    pending_mutations_.push_back(std::move(mutation));
    ++statistics_.queued_mutations;
    return {RuntimeBehaviorResult::ok(), id};
}

std::optional<Transform> RuntimeBehaviorWorld::read_local_transform(
    const GameObjectId& object_id) const {
    if (!initialized_ || !accepting_mutations_ || !mutation_sink_)
        return std::nullopt;
    return mutation_sink_->read_local_transform(object_id);
}

RuntimeBehaviorWorldResult RuntimeBehaviorWorld::flush_mutations() {
    if (dispatching_)
        return failed(RuntimeBehaviorWorldStatus::MutationFailed,
            "Runtime mutations cannot be flushed during Behavior traversal");
    if (!mutation_sink_ || pending_mutations_.empty())
        return {RuntimeBehaviorWorldStatus::NoChange};
    std::vector<RuntimeMutationRequest> mutations;
    mutations.swap(pending_mutations_);
    std::ranges::stable_sort(mutations, {},
        &RuntimeMutationRequest::sequence);
    std::size_t failures = 0;
    for (const RuntimeMutationRequest& mutation : mutations) {
        const RuntimeBehaviorResult result = mutation_sink_->apply(mutation);
        if (result.success()) ++statistics_.applied_mutations;
        else ++failures;
    }
    frame_statistics_.mutation_count += mutations.size();
    if (failures != 0)
        return {RuntimeBehaviorWorldStatus::MutationFailed,
            mutations.size() - failures, failures,
            "One or more deferred Runtime mutations failed"};
    return {RuntimeBehaviorWorldStatus::Success, mutations.size()};
}

std::vector<RuntimeBehaviorInstanceId>
RuntimeBehaviorWorld::execution_order() const {
    std::vector<RuntimeBehaviorSortEntry> sortable;
    sortable.reserve(instances_.size());
    for (const auto& [id, entry] : instances_)
        sortable.push_back(
            {id.game_object_id, id.component_slot, entry->execution_order});
    sort_runtime_behaviors(sortable);
    std::vector<RuntimeBehaviorInstanceId> result;
    result.reserve(sortable.size());
    for (const auto& entry : sortable)
        result.push_back({entry.game_object_id, entry.component_slot});
    return result;
}

RuntimeBehaviorContext RuntimeBehaviorWorld::callback_context(
    const RuntimeBehaviorInstanceId& id,
    float delta_time,
    float fixed_delta_time) {
    return {identity_.project_uuid, identity_.scene_identity,
        identity_.play_session_generation, identity_.runtime_epoch,
        id.game_object_id, delta_time, fixed_delta_time, frame_input_, this};
}

RuntimeBehaviorWorldResult RuntimeBehaviorWorld::dispatch_fixed(
    float delta_time) {
    const auto started_at = std::chrono::steady_clock::now();
    dispatching_ = true;
    std::size_t affected = 0;
    std::size_t failures = 0;
    for (const RuntimeBehaviorInstanceId& id : execution_order()) {
        InstanceEntry& entry = *instances_.at(id);
        if (entry.failed) continue;
        const bool started = entry.lifecycle.state().start_called;
        auto context = callback_context(id, 0.0f, delta_time);
        const auto result = entry.lifecycle.fixed_update(context);
        if (!started && entry.lifecycle.state().start_called)
            ++statistics_.start_calls;
        if (result.status != RuntimeBehaviorStatus::NoChange) {
            ++statistics_.fixed_update_calls;
            ++affected;
        }
        if (!result.success()) {
            ++failures;
            record_callback_error(entry, id, "FixedUpdate", result);
        }
    }
    dispatching_ = false;
    disable_failed_instances();
    frame_statistics_.cpu_behavior_milliseconds +=
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - started_at).count();
    return {RuntimeBehaviorWorldStatus::Success, affected, failures};
}

RuntimeBehaviorWorldResult RuntimeBehaviorWorld::dispatch_update(
    float delta_time, bool late) {
    const auto started_at = std::chrono::steady_clock::now();
    dispatching_ = true;
    std::size_t affected = 0;
    std::size_t failures = 0;
    for (const RuntimeBehaviorInstanceId& id : execution_order()) {
        InstanceEntry& entry = *instances_.at(id);
        if (entry.failed) continue;
        const bool started = entry.lifecycle.state().start_called;
        auto context = callback_context(id, delta_time, 0.0f);
        const auto result = late
            ? entry.lifecycle.late_update(context)
            : entry.lifecycle.update(context);
        if (!started && entry.lifecycle.state().start_called)
            ++statistics_.start_calls;
        if (result.status != RuntimeBehaviorStatus::NoChange) {
            late ? ++statistics_.late_update_calls : ++statistics_.update_calls;
            ++affected;
            if (!late) ++frame_statistics_.update_count;
        }
        if (!result.success()) {
            ++failures;
            record_callback_error(entry, id, late ? "LateUpdate" : "Update",
                result);
        }
    }
    dispatching_ = false;
    disable_failed_instances();
    frame_statistics_.cpu_behavior_milliseconds +=
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - started_at).count();
    if (cpu_budget_milliseconds_ > 0.0 &&
        frame_statistics_.cpu_behavior_milliseconds > cpu_budget_milliseconds_) {
        frame_statistics_.budget_exceeded = true;
        if (trace_sink_ && frame_statistics_.frame_sequence % 120 == 1) {
            std::ostringstream text;
            text << "Runtime Behavior CPU budget exceeded frame="
                 << frame_statistics_.frame_sequence << " time_ms="
                 << frame_statistics_.cpu_behavior_milliseconds
                 << " budget_ms=" << cpu_budget_milliseconds_;
            trace_sink_(text.str());
        }
    }
    return {RuntimeBehaviorWorldStatus::Success, affected, failures};
}

RuntimeBehaviorWorldResult RuntimeBehaviorWorld::synchronize_instances(
    Scene& scene, const RuntimeBehaviorRegistry& registry) {
    struct Desired {
        nexus::scene::BehaviorTypeId type_id;
        bool object_active = true;
        bool enabled = true;
        std::int32_t execution_order = 0;
    };
    std::map<GameObjectId, bool> active_cache;
    std::set<GameObjectId> active_visiting;
    std::function<bool(const GameObject&)> effective_active =
        [&](const GameObject& object) -> bool {
        if (const auto cached = active_cache.find(object.id());
            cached != active_cache.end()) return cached->second;
        if (!active_visiting.insert(object.id()).second) return false;
        bool active = object.active();
        if (active && object.parent_id().valid()) {
            const GameObject* parent = scene.game_object(object.parent_id());
            active = parent != nullptr && effective_active(*parent);
        }
        active_visiting.erase(object.id());
        active_cache.emplace(object.id(), active);
        return active;
    };
    std::map<RuntimeBehaviorInstanceId, Desired> desired;
    for (const std::unique_ptr<GameObject>& object : scene.game_objects()) {
        if (!object) continue;
        const auto* component =
            object->component<nexus::scene::BehaviorComponent>();
        if (!component || !registry.validate_component(*component).success())
            continue;
        const auto* descriptor = registry.find(component->behavior_type_id());
        desired.emplace(RuntimeBehaviorInstanceId{object->id(), 0}, Desired{
            component->behavior_type_id(), effective_active(*object),
            component->enabled(),
            component->execution_order() +
                (descriptor ? descriptor->execution_order : 0)});
    }

    std::vector<RuntimeBehaviorInstanceId> remove;
    for (const auto& [id, entry] : instances_) {
        const auto found = desired.find(id);
        if (found == desired.end() || found->second.type_id != entry->type_id)
            remove.push_back(id);
    }
    for (const RuntimeBehaviorInstanceId& id : remove) {
        auto found = instances_.find(id);
        auto context = callback_context(id, 0.0f, 0.0f);
        const auto before = found->second->lifecycle.state();
        const auto destroy_result = found->second->lifecycle.destroy(context);
        if (!destroy_result.success())
            record_callback_error(*found->second, id,
                destroy_result.diagnostic.starts_with("on_disable")
                    ? "OnDisable" : "OnDestroy",
                destroy_result);
        statistics_.disable_calls += before.enabled;
        ++statistics_.destroy_calls;
        instances_.erase(found);
    }

    std::size_t failures = 0;
    for (const auto& [id, wanted] : desired) {
        auto found = instances_.find(id);
        if (found == instances_.end()) {
            GameObject* object = scene.game_object(id.game_object_id);
            auto* component = object
                ? object->component<nexus::scene::BehaviorComponent>()
                : nullptr;
            if (!component) {
                ++failures;
                continue;
            }
            auto created = registry.create_instance(wanted.type_id, *component);
            if (!created.success() || !created.instance) {
                ++failures;
                ++statistics_.instance_create_failures;
                continue;
            }
            auto entry = std::make_unique<InstanceEntry>(std::move(created.instance));
            entry->type_id = wanted.type_id;
            entry->execution_order = wanted.execution_order;
            entry->object_active = wanted.object_active;
            entry->behavior_enabled = wanted.enabled;
            found = instances_.emplace(id, std::move(entry)).first;
            ++statistics_.instances_created;
            if (GameObject* object = scene.game_object(id.game_object_id)) {
                auto* component = object->component<nexus::scene::BehaviorComponent>();
                component->resolve_runtime_type(true);
                found->second->runtime_instance_generation =
                    component->runtime_instance_generation();
            }
        } else {
            found->second->execution_order = wanted.execution_order;
            found->second->object_active = wanted.object_active;
            found->second->behavior_enabled = wanted.enabled;
        }
        if (found->second->failed) continue;
        const auto before = found->second->lifecycle.state();
        auto context = callback_context(id, 0.0f, 0.0f);
        const auto lifecycle_result = found->second->lifecycle.synchronize_enabled(
            context, wanted.object_active, wanted.enabled);
        const auto after = found->second->lifecycle.state();
        statistics_.awake_calls += !before.awake_called && after.awake_called;
        statistics_.enable_calls += !before.enabled && after.enabled;
        statistics_.disable_calls += before.enabled && !after.enabled;
        if (!lifecycle_result.success()) {
            ++failures;
            record_callback_error(*found->second, id,
                wanted.object_active && wanted.enabled
                    ? (before.awake_called ? "OnEnable" : "Awake")
                    : "OnDisable",
                lifecycle_result);
        }
    }
    return {RuntimeBehaviorWorldStatus::Success,
        remove.size() + desired.size(), failures};
}

RuntimeBehaviorWorldResult RuntimeBehaviorWorld::stop(Scene& scene) noexcept {
    if (!initialized_)
        return {RuntimeBehaviorWorldStatus::NoChange};
    accepting_mutations_ = false;
    dispatching_ = false;
    std::size_t destroyed = 0;
    const auto ordered = execution_order();
    for (auto iterator = ordered.rbegin(); iterator != ordered.rend();
         ++iterator) {
        const RuntimeBehaviorInstanceId& id = *iterator;
        InstanceEntry& entry = *instances_.at(id);
        const auto before = entry.lifecycle.state();
        auto context = callback_context(id, 0.0f, 0.0f);
        const auto destroy_result = entry.lifecycle.destroy(context);
        if (!destroy_result.success())
            record_callback_error(entry, id,
                destroy_result.diagnostic.starts_with("on_disable")
                    ? "OnDisable" : "OnDestroy",
                destroy_result);
        statistics_.disable_calls += before.enabled;
        ++statistics_.destroy_calls;
        ++destroyed;
        if (GameObject* object = scene.game_object(id.game_object_id)) {
            if (auto* component =
                    object->component<nexus::scene::BehaviorComponent>())
                component->set_runtime_state(
                    nexus::scene::BehaviorRuntimeState::Destroyed);
        }
    }
    pending_mutations_.clear();
    instances_.clear();
    mutation_sink_ = nullptr;
    initialized_ = false;
    next_mutation_sequence_ = 1;
    trace_summary("stopped");
    trace_sink_ = {};
    error_sink_ = {};
    errors_.clear();
    frame_statistics_ = {};
    statistics_ = {};
    frame_sequence_ = 0;
    error_pause_requested_ = false;
    return {RuntimeBehaviorWorldStatus::Success, destroyed};
}

void RuntimeBehaviorWorld::record_callback_error(
    InstanceEntry& entry, const RuntimeBehaviorInstanceId& id,
    std::string_view callback, const RuntimeBehaviorResult& result) {
    entry.failed = true;
    std::string key = id.game_object_id.value() + "|" + entry.type_id.value +
        "|" + std::string(callback) + "|" + result.diagnostic;
    auto [found, inserted] = errors_.try_emplace(key, RuntimeBehaviorError{
        identity_.play_session_generation, id.game_object_id, entry.type_id,
        std::string(callback), result.diagnostic, 1});
    if (!inserted) ++found->second.repeat_count;
    if (trace_sink_) {
        std::ostringstream text;
        const auto& error = found->second;
        text << "Runtime Behavior error play="
             << error.play_session_generation.value() << " object="
             << error.game_object_id.value() << " type="
             << error.behavior_type_id.value << " callback="
             << error.callback << " repeats=" << error.repeat_count
             << " message=" << error.message;
        trace_sink_(text.str());
    }
    if (inserted && error_sink_) error_sink_(found->second);
    if (error_pause_enabled_) error_pause_requested_ = true;
}

void RuntimeBehaviorWorld::disable_failed_instances() {
    for (const auto& id : execution_order()) {
        InstanceEntry& entry = *instances_.at(id);
        if (!entry.failed || !entry.lifecycle.state().enabled) continue;
        auto context = callback_context(id, 0.0f, 0.0f);
        (void)entry.lifecycle.synchronize_enabled(context, false, false);
        ++statistics_.disable_calls;
    }
}

void RuntimeBehaviorWorld::trace_summary(std::string_view event) const {
    if (!trace_sink_) return;
    std::ostringstream text;
    text << "RuntimeBehaviorWorld " << event
         << " play=" << identity_.play_session_generation.value()
         << " instances=" << instances_.size()
         << " created=" << statistics_.instances_created
         << " failed=" << statistics_.instance_create_failures
         << " updates=" << statistics_.update_calls
         << " destroyed=" << statistics_.destroy_calls;
    trace_sink_(text.str());
}

} // namespace nexus::runtime

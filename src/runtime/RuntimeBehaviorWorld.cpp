#include "RuntimeBehaviorWorld.h"
#include "../core/FrameDiagnostics.h"

#include "../scene/BehaviorComponent.h"
#include "../scene/ColliderComponent.h"
#include "../scene/GameObject.h"
#include "../scene/Scene.h"
#include "../scene/ScriptComponent.h"
#include "../scene/UICanvasComponent.h"
#include "../scene/UIImageComponent.h"
#include "../scene/UIButtonComponent.h"
#include "../scene/UIInputFieldComponent.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <functional>
#include <set>
#include <sstream>
#include <unordered_map>

namespace sentwin::runtime {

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
    if (steps == maximum_steps_ && accumulator_ > fixed_delta_) {
        dropped_seconds_ += accumulator_ - fixed_delta_;
        accumulator_ = fixed_delta_;
    }
    return steps;
}

struct RuntimeBehaviorWorld::InstanceEntry {
    explicit InstanceEntry(std::unique_ptr<IRuntimeBehavior> value)
        : behavior(std::move(value)), lifecycle(*behavior) {}

    std::unique_ptr<IRuntimeBehavior> behavior;
    RuntimeBehaviorLifecycle lifecycle;
    sentwin::scene::BehaviorTypeId type_id;
    std::uint64_t runtime_instance_generation = 0;
    std::int32_t execution_order = 0;
    bool object_active = true;
    bool behavior_enabled = true;
    bool failed = false;
    bool is_script = false;
    std::string script_asset_uuid;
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
    RuntimeBehaviorTraceSink trace_sink,
    RuntimeScriptBinding script_binding) {
    core::diagnostics::Scope diagnostic_script_start(core::diagnostics::Stage::Script);
    if (initialized_)
        return failed(RuntimeBehaviorWorldStatus::AlreadyInitialized,
            "RuntimeBehaviorWorld is already initialized");
    if (!identity.valid())
        return failed(RuntimeBehaviorWorldStatus::InvalidIdentity,
            "RuntimeBehaviorWorld identity is invalid");
    if (script_binding.valid()) {
        const auto script_begin = script_binding.runtime->begin_play(
            script_binding.generation);
        if (!script_begin.success())
            return failed(RuntimeBehaviorWorldStatus::MutationFailed,
                script_begin.diagnostic.empty()
                    ? "C# Script Runtime could not enter Play"
                    : script_begin.diagnostic);
    }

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

    // Build one candidate table for native Behaviors and Managed scripts.
    InstanceTable candidate;
    std::size_t failures = 0;
    for (const std::unique_ptr<GameObject>& object : scene.game_objects()) {
        if (!object) continue;
        auto* component = object->component<sentwin::scene::BehaviorComponent>();
        if (component) {
            const auto validation = registry.validate_component(*component);
            if (!validation.success()) {
                ++failures;
            } else {
                auto created = registry.create_instance(
                    component->behavior_type_id(), *component);
                if (!created.success() || !created.instance) {
                    ++failures;
                } else {
                    const RuntimeBehaviorDescriptor* descriptor = registry.find(
                        component->behavior_type_id());
                    auto entry = std::make_unique<InstanceEntry>(
                        std::move(created.instance));
                    entry->type_id = component->behavior_type_id();
                    entry->execution_order = component->execution_order() +
                        (descriptor ? descriptor->execution_order : 0);
                    entry->object_active = effective_active(*object);
                    entry->behavior_enabled = component->enabled();
                    candidate.emplace(
                        RuntimeBehaviorInstanceId{object->id(), 0},
                        std::move(entry));
                }
            }
        }

        auto* script = object->component<sentwin::scene::ScriptComponent>();
        if (!script) continue;
        if (!script_binding.valid()) {
            script->set_runtime_status(
                sentwin::scene::ScriptRuntimeState::Failed,
                "C# Script Runtime is unavailable for this Play Session");
            ++failures;
            continue;
        }
        const auto loaded = script_binding.runtime->load(
            script->script_asset_uuid(), script->script_type_id(),
            script_binding.generation);
        apply_script_load_result(*script, loaded, script_binding.generation);
        if (!loaded.success()) {
            ++failures;
            continue;
        }
        sentwin::scene::ScriptComponent component_copy(
            script->script_asset_uuid(), script->script_type_id(),
            script->enabled(), script->serialized_properties());
        std::string diagnostic;
        auto behavior = create_script_behavior_adapter(
            loaded.module, std::move(component_copy),
            script_binding.generation, &diagnostic);
        if (!behavior) {
            script->set_runtime_status(
                sentwin::scene::ScriptRuntimeState::Failed,
                std::move(diagnostic));
            ++failures;
            continue;
        }
        auto entry = std::make_unique<InstanceEntry>(std::move(behavior));
        entry->type_id = {script->script_type_id()};
        entry->object_active = effective_active(*object);
        entry->behavior_enabled = script->enabled();
        entry->is_script = true;
        entry->script_asset_uuid = script->script_asset_uuid();
        candidate.emplace(RuntimeBehaviorInstanceId{object->id(), 1},
            std::move(entry));
    }

    identity_ = std::move(identity);
    mutation_sink_ = &mutation_sink;
    trace_sink_ = std::move(trace_sink);
    script_binding_ = script_binding;
    instances_ = std::move(candidate);
    initialized_ = true;
    accepting_mutations_ = true;
    next_mutation_sequence_ = 1;
    errors_.clear();
    frame_statistics_ = {};
    statistics_ = {};
    frame_sequence_ = 0;
    frame_input_ = std::make_shared<InputActionSnapshot>();
    error_pause_requested_ = false;
    frame_open_ = false;
    update_dispatched_ = false;
    late_update_dispatched_ = false;
    statistics_.instance_create_failures += failures;

    // Awake/OnEnable may query Input. Publish a neutral but fully identified
    // snapshot before the first lifecycle callback rather than waiting for the
    // first Runtime tick. When an input provider is available this also lets
    // it publish the already resolved Action layout for this Play Session.
    if (auto input_result = capture_input_snapshot(); !input_result.success()) {
        (void)stop(scene);
        return input_result;
    }

    for (const std::unique_ptr<GameObject>& object : scene.game_objects()) {
        if (!object) continue;
        auto* component = object->component<sentwin::scene::BehaviorComponent>();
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
        const auto callback_started = std::chrono::steady_clock::now();
        const auto lifecycle_result = entry.lifecycle.synchronize_enabled(
            context, entry.object_active, entry.behavior_enabled);
        record_script_callback_time(entry, callback_started);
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
        if (!entry.is_script) {
            if (GameObject* object = scene.game_object(id.game_object_id)) {
                if (auto* component =
                        object->component<sentwin::scene::BehaviorComponent>()) {
                    component->resolve_runtime_type(true);
                    component->set_runtime_state(after.enabled
                        ? sentwin::scene::BehaviorRuntimeState::Running
                        : sentwin::scene::BehaviorRuntimeState::Disabled);
                    entry.runtime_instance_generation =
                        component->runtime_instance_generation();
                }
            }
        }
    }
    refresh_active_script_count();
    trace_summary("initialized");
    return result;
}

bool RuntimeBehaviorWorld::current_session(
    sentwin::runtime::PlaySessionGeneration play_session,
    sentwin::runtime::RuntimeEpoch runtime_epoch) const noexcept {
    return initialized_ && play_session == identity_.play_session_generation &&
        runtime_epoch == identity_.runtime_epoch;
}

RuntimeBehaviorWorldResult RuntimeBehaviorWorld::begin_frame(
    Scene& scene,
    const RuntimeBehaviorRegistry& registry,
    sentwin::runtime::PlaySessionGeneration play_session,
    sentwin::runtime::RuntimeEpoch runtime_epoch) {
    core::diagnostics::Scope diagnostic_script_frame(core::diagnostics::Stage::Script);
    if (!current_session(play_session, runtime_epoch)) {
        ++statistics_.rejected_expired_requests;
        return failed(RuntimeBehaviorWorldStatus::ExpiredSession,
            "Runtime Behavior frame belongs to an expired Play Session");
    }
    if (frame_open_)
        return {RuntimeBehaviorWorldStatus::NoChange, 0, 0,
            "Runtime Behavior frame is already open"};
    frame_open_ = true;
    update_dispatched_ = false;
    late_update_dispatched_ = false;
    frame_statistics_ = {};
    frame_statistics_.frame_sequence = ++frame_sequence_;
    frame_statistics_.behavior_count = instances_.size();
    if (auto input_result = capture_input_snapshot(); !input_result.success()) {
        frame_open_ = false;
        return input_result;
    }
    if (auto flushed = flush_mutations(); !flushed.success()) {
        frame_open_ = false;
        return flushed;
    }
    auto synchronized = synchronize_instances(scene, registry);
    frame_statistics_.active_scripts = statistics_.active_scripts;
    return synchronized;
}

RuntimeBehaviorWorldResult RuntimeBehaviorWorld::capture_input_snapshot() {
    if (!frame_input_ || frame_input_.use_count() != 1)
        frame_input_ = std::make_shared<InputActionSnapshot>();
    auto& captured = *std::const_pointer_cast<InputActionSnapshot>(frame_input_);
    captured = {};
    const bool input_available = input_provider_ != nullptr &&
        input_provider_->capture_runtime_input(captured);

    // A provider may omit identity only for legacy/native tests. An identity
    // it does publish must always match the active Project and Play Session.
    if (input_available && ((!captured.project_uuid.empty() &&
         captured.project_uuid != identity_.project_uuid) ||
        (captured.play_session_generation != 0 &&
         captured.play_session_generation !=
             identity_.play_session_generation.value()))) {
        ++statistics_.rejected_expired_requests;
        return failed(RuntimeBehaviorWorldStatus::ExpiredSession,
            "Input Action Snapshot belongs to an expired Project or Play Session");
    }
    if (captured.project_uuid.empty())
        captured.project_uuid = identity_.project_uuid;
    if (captured.play_session_generation == 0)
        captured.play_session_generation =
            identity_.play_session_generation.value();
    if (captured.input_generation == 0) captured.input_generation = 1;
    // The managed bridge treats zero as malformed. A session with no selected
    // An Input Action asset still has a valid empty Action layout generation.
    if (captured.action_asset_generation == 0)
        captured.action_asset_generation = 1;
    if (!captured.game_view_focused) captured.move_axis = {};
    return {};
}

RuntimeBehaviorWorldResult RuntimeBehaviorWorld::fixed_update(
    sentwin::runtime::PlaySessionGeneration play_session,
    sentwin::runtime::RuntimeEpoch runtime_epoch,
    float fixed_delta_time) {
    core::diagnostics::Scope diagnostic_script(core::diagnostics::Stage::Script);
    if (!current_session(play_session, runtime_epoch)) {
        ++statistics_.rejected_expired_requests;
        return failed(RuntimeBehaviorWorldStatus::ExpiredSession,
            "FixedUpdate belongs to an expired Play Session");
    }
    return dispatch_fixed(fixed_delta_time);
}

RuntimeBehaviorWorldResult RuntimeBehaviorWorld::update(
    sentwin::runtime::PlaySessionGeneration play_session,
    sentwin::runtime::RuntimeEpoch runtime_epoch,
    float delta_time) {
    core::diagnostics::Scope diagnostic_script(core::diagnostics::Stage::Script);
    if (!current_session(play_session, runtime_epoch)) {
        ++statistics_.rejected_expired_requests;
        return failed(RuntimeBehaviorWorldStatus::ExpiredSession,
            "Update belongs to an expired Play Session");
    }
    if (frame_open_ && std::exchange(update_dispatched_, true))
        return {RuntimeBehaviorWorldStatus::NoChange, 0, 0,
            "Runtime Update was already dispatched for this frame"};
    return dispatch_update(delta_time, false);
}

RuntimeBehaviorWorldResult RuntimeBehaviorWorld::late_update(
    sentwin::runtime::PlaySessionGeneration play_session,
    sentwin::runtime::RuntimeEpoch runtime_epoch,
    float delta_time) {
    core::diagnostics::Scope diagnostic_script(core::diagnostics::Stage::Script);
    if (!current_session(play_session, runtime_epoch)) {
        ++statistics_.rejected_expired_requests;
        return failed(RuntimeBehaviorWorldStatus::ExpiredSession,
            "LateUpdate belongs to an expired Play Session");
    }
    if (frame_open_ && std::exchange(late_update_dispatched_, true))
        return {RuntimeBehaviorWorldStatus::NoChange, 0, 0,
            "Runtime LateUpdate was already dispatched for this frame"};
    return dispatch_update(delta_time, true);
}

RuntimeBehaviorWorldResult RuntimeBehaviorWorld::dispatch_physics_events(
    Scene& scene, std::span<const sentwin::physics::PhysicsContactEvent> events,
    sentwin::physics::PhysicsGeneration expected_generation) {
    core::diagnostics::Scope diagnostic_script_events(core::diagnostics::Stage::Script);
    if (!initialized_ || !frame_open_ || !expected_generation.valid())
        return failed(RuntimeBehaviorWorldStatus::ExpiredSession,
            "Physics events have no active Runtime frame or PhysicsGeneration");
    std::size_t delivered = 0, failures = 0;
    dispatching_ = true;
    const auto order = execution_order();
    for (const auto& event : events) {
        if (event.scope.project_uuid != identity_.project_uuid ||
            event.scope.scene_identity != identity_.scene_identity ||
            event.scope.play_session_generation != identity_.play_session_generation ||
            event.scope.runtime_epoch != identity_.runtime_epoch ||
            event.physics_generation != expected_generation ||
            !scene.game_object(event.game_object_a) ||
            !scene.game_object(event.game_object_b)) {
            ++statistics_.dropped_expired_physics_events;
            continue;
        }
        for (const auto& id : order) {
            if (id.game_object_id != event.game_object_a &&
                id.game_object_id != event.game_object_b) continue;
            const GameObject* target = scene.game_object(id.game_object_id);
            const auto* box = target ? target->component<BoxColliderComponent>() : nullptr;
            const auto* sphere = target ? target->component<SphereColliderComponent>() : nullptr;
            const ColliderComponent* collider = box ? static_cast<const ColliderComponent*>(box)
                : static_cast<const ColliderComponent*>(sphere);
            if (!collider || !collider->contact_enabled()) continue;
            auto found = instances_.find(id);
            if (found == instances_.end() || found->second->failed ||
                !found->second->lifecycle.state().enabled) continue;
            InstanceEntry& entry = *found->second;
            auto context = callback_context(id, 0.0f, 0.0f);
            const bool was_started = entry.lifecycle.state().start_called;
            const auto started_at = std::chrono::steady_clock::now();
            const auto result = entry.lifecycle.physics_event(context, event);
            record_script_callback_time(entry, started_at);
            if (!was_started && entry.lifecycle.state().start_called)
                ++statistics_.start_calls;
            ++delivered;
            if (!result.success()) {
                ++failures;
                record_callback_error(entry, id, "PhysicsContact", result);
            }
        }
    }
    dispatching_ = false;
    disable_failed_instances();
    return {RuntimeBehaviorWorldStatus::Success, delivered, failures};
}

RuntimeBehaviorWorldResult RuntimeBehaviorWorld::dispatch_ui_pointer_events(
    Scene& scene, std::span<const ui::UIPointerEvent> events) {
    core::diagnostics::Scope diagnostic_script_events(core::diagnostics::Stage::Script);
    if (!initialized_ || !frame_open_)
        return failed(RuntimeBehaviorWorldStatus::ExpiredSession,
            "UI pointer events have no active Runtime frame");
    std::size_t delivered = 0, failures = 0;
    dispatching_ = true;
    const auto order = execution_order();
    for (const auto& event : events) {
        if (!event.target.valid() ||
            !scene.game_object(event.target) ||
            !scene.game_object_active_in_hierarchy(event.target))
            continue;
        const auto* target = scene.game_object(event.target);
        const bool text_event=event.type==ui::UIPointerEventType::TextChanged||event.type==ui::UIPointerEventType::TextEndEdit||event.type==ui::UIPointerEventType::TextSubmit;
        if(text_event) {
            const auto* field=target->component<UIInputFieldComponent>();
            if(!field||!field->data().enabled||field->instance_identity()!=event.component_identity)continue;
        }
        const auto* button = target->component<UIButtonComponent>();
        if(!text_event&&button&&event.component_identity&&event.component_identity!=button->instance_identity())continue;
        if (event.type == ui::UIPointerEventType::Click && !button)
            continue;
        if (button && (!button->data().enabled || !button->data().interactable))
            continue;
        const auto graphic_id = button && button->data().target_graphic_id.valid()
            ? button->data().target_graphic_id : event.target;
        const auto* graphic = scene.game_object(graphic_id);
        const auto* image = graphic ? graphic->component<UIImageComponent>() : nullptr;
        if (!text_event && (!image || !image->data().enabled || !image->data().raycast_target))
            continue;
        bool canvas_enabled = false;
        GameObjectId parent = event.target;
        while (parent.valid()) {
            const auto* object = scene.game_object(parent);
            if (!object) break;
            if (const auto* canvas = object->component<UICanvasComponent>()) {
                canvas_enabled = canvas->data().enabled;
                break;
            }
            parent = object->parent_id();
        }
        if (!canvas_enabled) continue;
        for (const auto& id : order) {
            auto found = instances_.find(id);
            if (found == instances_.end() || found->second->failed ||
                !found->second->lifecycle.state().enabled) continue;
            InstanceEntry& entry = *found->second;
            if (id.game_object_id != event.target &&
                !(entry.is_script && (event.type == ui::UIPointerEventType::Click || text_event)))
                continue;
            auto context = callback_context(id, 0.0f, 0.0f);
            const auto started_at = std::chrono::steady_clock::now();
            const auto result = entry.lifecycle.ui_pointer_event(context, event);
            record_script_callback_time(entry, started_at);
            ++delivered;
            if (!result.success()) {
                ++failures;
                record_callback_error(entry, id, "UIPointer", result);
            }
        }
    }
    dispatching_ = false;
    disable_failed_instances();
    return {RuntimeBehaviorWorldStatus::Success, delivered, failures};
}

RuntimeBehaviorWorldResult RuntimeBehaviorWorld::end_frame(
    Scene& scene,
    const RuntimeBehaviorRegistry& registry) {
    core::diagnostics::Scope diagnostic_script_frame(core::diagnostics::Stage::Script);
    if (!initialized_)
        return failed(RuntimeBehaviorWorldStatus::NotInitialized,
            "RuntimeBehaviorWorld is not initialized");
    if (auto flushed = flush_mutations(); !flushed.success()) {
        frame_open_ = false;
        return flushed;
    }
    auto synchronized = synchronize_instances(scene, registry);
    frame_open_ = false;
    refresh_active_script_count();
    frame_statistics_.active_scripts = statistics_.active_scripts;
    return synchronized;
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

std::optional<RuntimeLocalLightState> RuntimeBehaviorWorld::read_local_light(const RuntimeLocalLightIdentity& expected) const {
    if (!initialized_ || !accepting_mutations_ || !mutation_sink_) return {};
    auto state=mutation_sink_->read_local_light(expected);
    if (!state || state->identity.play!=identity_.play_session_generation.value() ||
        state->identity.epoch!=identity_.runtime_epoch.value()) return {};
    // No second light store: overlay the existing ordered queue so consecutive
    // angle setters in one callback cannot overwrite each other's partner angle.
    const auto belongs=[&](const RuntimeMutationRequest& request) {
        if (request.kind!=RuntimeMutationRequest::Kind::SetValue || request.target_id!=state->identity.object ||
            request.component_type!=state->identity.type || request.component_identity!=state->identity.component ||
            request.scene_scope!=state->identity.scene_scope || request.play_session_generation.value()!=state->identity.play ||
            request.runtime_epoch.value()!=state->identity.epoch) return false;
        return true;
    };
    const auto overlay=[&](const RuntimeMutationRequest& request) {
        if(const auto* value=std::get_if<scene::ComponentPropertyValue>(&request.value))
            (void)preview_local_light_property(*state,static_cast<scene::ComponentPropertyId>(request.property_id),*value);
    };
    const auto by_sequence=[](const auto& a,const auto& b){return a.sequence<b.sequence;};
    if(std::is_sorted(pending_mutations_.begin(),pending_mutations_.end(),by_sequence)) {
        for(const auto& request:pending_mutations_)if(belongs(request))overlay(request);
    } else {
        // Explicit native sequence numbers may arrive out of insertion order.
        // Match flush_mutations' stable order without modifying the real queue.
        std::vector<const RuntimeMutationRequest*> ordered;
        for(const auto& request:pending_mutations_)if(belongs(request))ordered.push_back(&request);
        std::stable_sort(ordered.begin(),ordered.end(),[](const auto* a,const auto* b){return a->sequence<b->sequence;});
        for(const auto* request:ordered)overlay(*request);
    }
    return state;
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
    RuntimeBehaviorContext context{identity_.project_uuid, identity_.scene_identity,
        identity_.play_session_generation, identity_.runtime_epoch,
        id.game_object_id, delta_time, fixed_delta_time, frame_input_, this};
    context.runtime_physics = physics_provider_;
    context.camera_query = camera_query_;
    return context;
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
        const auto callback_started = std::chrono::steady_clock::now();
        const auto result = entry.lifecycle.fixed_update(context);
        record_script_callback_time(entry, callback_started);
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
        const auto callback_started = std::chrono::steady_clock::now();
        const auto result = late
            ? entry.lifecycle.late_update(context)
            : entry.lifecycle.update(context);
        record_script_callback_time(entry, callback_started);
        if (!started && entry.lifecycle.state().start_called)
            ++statistics_.start_calls;
        if (result.status != RuntimeBehaviorStatus::NoChange) {
            late ? ++statistics_.late_update_calls : ++statistics_.update_calls;
            ++affected;
            if (!late) {
                ++frame_statistics_.update_count;
                if (entry.is_script) {
                    ++statistics_.script_update_count;
                    ++frame_statistics_.script_update_count;
                }
            }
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
        sentwin::scene::BehaviorTypeId type_id;
        bool object_active = true;
        bool enabled = true;
        std::int32_t execution_order = 0;
        bool is_script = false;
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
            object->component<sentwin::scene::BehaviorComponent>();
        if (component && registry.validate_component(*component).success()) {
            const auto* descriptor = registry.find(component->behavior_type_id());
            desired.emplace(RuntimeBehaviorInstanceId{object->id(), 0}, Desired{
                component->behavior_type_id(), effective_active(*object),
                component->enabled(),
                component->execution_order() +
                    (descriptor ? descriptor->execution_order : 0), false});
        }
        const auto* script = object->component<sentwin::scene::ScriptComponent>();
        if (script && script_binding_.valid()) {
            const RuntimeBehaviorInstanceId id{object->id(), 1};
            const bool already_loaded = instances_.contains(id);
            const bool retryable = script->runtime_state() ==
                    sentwin::scene::ScriptRuntimeState::Unloaded ||
                script->runtime_state() ==
                    sentwin::scene::ScriptRuntimeState::Ready;
            if (already_loaded || retryable)
                desired.emplace(id, Desired{{script->script_type_id()},
                    effective_active(*object), script->enabled(), 0, true});
        }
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
        const auto callback_started = std::chrono::steady_clock::now();
        const auto destroy_result = found->second->lifecycle.destroy(context);
        record_script_callback_time(*found->second, callback_started);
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
            std::unique_ptr<IRuntimeBehavior> behavior;
            if (wanted.is_script) {
                auto* script = object
                    ? object->component<sentwin::scene::ScriptComponent>()
                    : nullptr;
                if (!script || !script_binding_.valid()) {
                    ++failures;
                    continue;
                }
                const auto loaded = script_binding_.runtime->load(
                    script->script_asset_uuid(), script->script_type_id(),
                    script_binding_.generation);
                apply_script_load_result(
                    *script, loaded, script_binding_.generation);
                if (loaded.success()) {
                    sentwin::scene::ScriptComponent component_copy(
                        script->script_asset_uuid(), script->script_type_id(),
                        script->enabled(), script->serialized_properties());
                    std::string diagnostic;
                    behavior = create_script_behavior_adapter(
                        loaded.module, std::move(component_copy),
                        script_binding_.generation, &diagnostic);
                    if (!behavior)
                        script->set_runtime_status(
                            sentwin::scene::ScriptRuntimeState::Failed,
                            std::move(diagnostic));
                }
            } else {
                auto* component = object
                    ? object->component<sentwin::scene::BehaviorComponent>()
                    : nullptr;
                if (component) {
                    auto created = registry.create_instance(
                        wanted.type_id, *component);
                    if (created.success())
                        behavior = std::move(created.instance);
                }
            }
            if (!behavior) {
                ++failures;
                ++statistics_.instance_create_failures;
                continue;
            }
            auto entry = std::make_unique<InstanceEntry>(std::move(behavior));
            entry->type_id = wanted.type_id;
            entry->execution_order = wanted.execution_order;
            entry->object_active = wanted.object_active;
            entry->behavior_enabled = wanted.enabled;
            entry->is_script = wanted.is_script;
            if (wanted.is_script && object) {
                if (const auto* script =
                        object->component<sentwin::scene::ScriptComponent>())
                    entry->script_asset_uuid = script->script_asset_uuid();
            }
            found = instances_.emplace(id, std::move(entry)).first;
            ++statistics_.instances_created;
            if (!wanted.is_script) {
                if (GameObject* object =
                        scene.game_object(id.game_object_id)) {
                    auto* component =
                        object->component<sentwin::scene::BehaviorComponent>();
                    component->resolve_runtime_type(true);
                    found->second->runtime_instance_generation =
                        component->runtime_instance_generation();
                }
            }
        } else {
            found->second->execution_order = wanted.execution_order;
            found->second->object_active = wanted.object_active;
            found->second->behavior_enabled = wanted.enabled;
        }
        if (found->second->failed) continue;
        const auto before = found->second->lifecycle.state();
        auto context = callback_context(id, 0.0f, 0.0f);
        const auto callback_started = std::chrono::steady_clock::now();
        const auto lifecycle_result = found->second->lifecycle.synchronize_enabled(
            context, wanted.object_active, wanted.enabled);
        record_script_callback_time(*found->second, callback_started);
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
    refresh_active_script_count();
    return {RuntimeBehaviorWorldStatus::Success,
        remove.size() + desired.size(), failures};
}

RuntimeBehaviorWorldResult RuntimeBehaviorWorld::stop(Scene& scene) noexcept {
    core::diagnostics::Scope diagnostic_script_stop(core::diagnostics::Stage::Script);
    camera_query_ = nullptr; // No borrowed view survives Stop, including destroy callbacks.
    if (!initialized_)
        return {RuntimeBehaviorWorldStatus::NoChange};
    accepting_mutations_ = false;
    dispatching_ = false;
    frame_open_ = false;
    std::size_t destroyed = 0;
    const auto ordered = execution_order();
    for (auto iterator = ordered.rbegin(); iterator != ordered.rend();
         ++iterator) {
        const RuntimeBehaviorInstanceId& id = *iterator;
        InstanceEntry& entry = *instances_.at(id);
        const auto before = entry.lifecycle.state();
        auto context = callback_context(id, 0.0f, 0.0f);
        const auto callback_started = std::chrono::steady_clock::now();
        const auto destroy_result = entry.lifecycle.destroy(context);
        record_script_callback_time(entry, callback_started);
        if (!destroy_result.success())
            record_callback_error(entry, id,
                destroy_result.diagnostic.starts_with("on_disable")
                    ? "OnDisable" : "OnDestroy",
                destroy_result);
        statistics_.disable_calls += before.enabled;
        ++statistics_.destroy_calls;
        ++destroyed;
        if (GameObject* object = scene.game_object(id.game_object_id)) {
            if (entry.is_script) {
                if (auto* component =
                        object->component<sentwin::scene::ScriptComponent>())
                    component->set_runtime_status(
                        sentwin::scene::ScriptRuntimeState::Unloaded);
            } else if (auto* component =
                    object->component<sentwin::scene::BehaviorComponent>()) {
                component->set_runtime_state(
                    sentwin::scene::BehaviorRuntimeState::Destroyed);
            }
        }
    }
    pending_mutations_.clear();
    instances_.clear();
    frame_input_.reset();
    RuntimeBehaviorResult script_stop = RuntimeBehaviorResult::ok();
    if (script_binding_.runtime)
        script_stop = script_binding_.runtime->end_play();
    mutation_sink_ = nullptr;
    script_binding_ = {};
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
    update_dispatched_ = false;
    late_update_dispatched_ = false;
    return {script_stop.success()
            ? RuntimeBehaviorWorldStatus::Success
            : RuntimeBehaviorWorldStatus::MutationFailed,
        destroyed, script_stop.success() ? 0u : 1u,
        script_stop.diagnostic};
}

void RuntimeBehaviorWorld::record_callback_error(
    InstanceEntry& entry, const RuntimeBehaviorInstanceId& id,
    std::string_view callback, const RuntimeBehaviorResult& result) {
    entry.failed = true;
    if (entry.is_script) {
        ++statistics_.script_exception_count;
        ++frame_statistics_.script_exception_count;
    }
    std::string key = id.game_object_id.value() + "|" + entry.type_id.value +
        "|" + std::string(callback) + "|" + result.diagnostic;
    RuntimeBehaviorError candidate{
        identity_.play_session_generation, id.game_object_id, entry.type_id,
        std::string(callback), result.diagnostic, 1};
    if (result.script_diagnostic)
        candidate.diagnostic = *result.script_diagnostic;
    else
        candidate.diagnostic.category =
            entry.is_script ? ScriptDiagnosticCategory::CallbackException
                            : ScriptDiagnosticCategory::ApiMisuse;
    candidate.diagnostic.severity = ScriptDiagnosticSeverity::Error;
    if (candidate.diagnostic.summary.empty())
        candidate.diagnostic.summary = result.diagnostic.empty()
            ? "Managed script callback failed" : result.diagnostic;
    if (candidate.diagnostic.detail.empty())
        candidate.diagnostic.detail = candidate.diagnostic.summary;
    candidate.diagnostic.runtime.script_asset_uuid = entry.script_asset_uuid;
    candidate.diagnostic.runtime.script_type_id = entry.type_id.value;
    candidate.diagnostic.runtime.game_object_id = id.game_object_id;
    candidate.diagnostic.runtime.lifecycle = callback;
    if (!result.managed_stack.empty())
        candidate.diagnostic.runtime.managed_stack = result.managed_stack;
    candidate.diagnostic.generation = script_binding_.generation;
    auto [found, inserted] = errors_.try_emplace(key, std::move(candidate));
    if (!inserted) {
        ++found->second.repeat_count;
        found->second.diagnostic.repeat_count = found->second.repeat_count;
    }
    if (inserted && trace_sink_) {
        std::ostringstream text;
        const auto& error = found->second;
        text << "ScriptDiagnostic Category='"
             << script_diagnostic_category_name(error.diagnostic.category)
             << "' PlaySession="
             << error.play_session_generation.value() << " object="
             << error.game_object_id.value() << " type="
             << error.behavior_type_id.value << " callback="
             << error.callback << " repeats=" << error.repeat_count
             << " AssetUuid='"
             << error.diagnostic.runtime.script_asset_uuid
             << "' message=" << error.message;
        if (!error.diagnostic.runtime.managed_stack.empty())
            text << " managed_stack="
                 << error.diagnostic.runtime.managed_stack;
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
        const auto callback_started = std::chrono::steady_clock::now();
        (void)entry.lifecycle.synchronize_enabled(context, false, false);
        record_script_callback_time(entry, callback_started);
        ++statistics_.disable_calls;
    }
    refresh_active_script_count();
}

void RuntimeBehaviorWorld::refresh_active_script_count() noexcept {
    statistics_.active_scripts = 0;
    for (const auto& [_, entry] : instances_) {
        if (entry->is_script && !entry->failed &&
            entry->lifecycle.state().enabled)
            ++statistics_.active_scripts;
    }
}

void RuntimeBehaviorWorld::record_script_callback_time(
    const InstanceEntry& entry,
    std::chrono::steady_clock::time_point started_at) noexcept {
    if (!entry.is_script) return;
    const double milliseconds = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - started_at).count();
    statistics_.script_callback_milliseconds += milliseconds;
    frame_statistics_.script_callback_milliseconds += milliseconds;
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
         << " active_scripts=" << statistics_.active_scripts
         << " script_updates=" << statistics_.script_update_count
         << " script_exceptions=" << statistics_.script_exception_count
         << " script_callback_ms="
         << statistics_.script_callback_milliseconds
         << " destroyed=" << statistics_.destroy_calls;
    trace_sink_(text.str());
}

} // namespace sentwin::runtime

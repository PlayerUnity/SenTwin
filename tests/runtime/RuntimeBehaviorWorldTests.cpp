#include "runtime/RuntimeBehaviorWorld.h"
// Exercise shared runtime identities without an Editor namespace dependency.
#include "runtime/RotatorBehavior.h"
#include "runtime/ScriptRuntime.h"
#include "runtime/ValidationBehaviors.h"

#include "core/Log.h"
#include "scene/BehaviorComponent.h"
#include "scene/ColliderComponent.h"
#include "scene/Scene.h"
#include "scene/ScriptComponent.h"
#include "scene/TransformComponent.h"
#include "scene/UICanvasComponent.h"
#include "scene/UIImageComponent.h"
#include "scene/UIButtonComponent.h"

#include <algorithm>
#include <glm/gtc/quaternion.hpp>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {

bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

struct SharedLog { std::vector<std::string> calls; };

const char* script_callback_name(
    sentwin::runtime::ScriptLifecycleCallback callback) {
    using Callback = sentwin::runtime::ScriptLifecycleCallback;
    switch (callback) {
    case Callback::Awake: return "awake";
    case Callback::Enable: return "enable";
    case Callback::Start: return "start";
    case Callback::FixedUpdate: return "fixed";
    case Callback::Update: return "update";
    case Callback::LateUpdate: return "late";
    case Callback::Disable: return "disable";
    case Callback::Destroy: return "destroy";
    case Callback::UIButtonClick: return "ui-click";
    }
    return "unknown";
}

struct ScriptTestState {
    std::vector<std::string> calls;
    std::map<std::uint64_t, std::string> instances;
    std::shared_ptr<SharedLog> combined_log;
    std::uint64_t next_handle = 1;
    std::size_t releases = 0;
    std::size_t begin_play_calls = 0;
    std::size_t end_play_calls = 0;
    bool end_play_saw_no_instances = false;
};

class TestScriptFactory final
    : public sentwin::runtime::IScriptBehaviorFactory {
public:
    TestScriptFactory(
        std::shared_ptr<ScriptTestState> state,
        std::string type_id,
        bool fail_update)
        : state_(std::move(state)), type_id_(std::move(type_id)),
          fail_update_(fail_update) {}

    sentwin::runtime::ScriptInstanceResult create_instance(
        const sentwin::scene::ScriptComponent& component,
        std::uint64_t generation,
        sentwin::runtime::RuntimeBehaviorContext& context) override {
        if (!context.valid() || component.script_type_id() != type_id_)
            return {sentwin::runtime::ScriptResultStatus::InstanceFailed, {},
                "invalid test script identity"};
        const auto handle = state_->next_handle++;
        state_->instances.emplace(handle, type_id_);
        return {sentwin::runtime::ScriptResultStatus::Success,
            {handle, generation}, {}};
    }

    sentwin::runtime::RuntimeBehaviorResult invoke(
        sentwin::runtime::ScriptInstanceHandle handle,
        sentwin::runtime::ScriptLifecycleCallback callback,
        sentwin::runtime::RuntimeBehaviorContext&) override {
        if (!state_->instances.contains(handle.value))
            return sentwin::runtime::RuntimeBehaviorResult::failed(
                "unknown test script handle");
        const std::string call =
            std::string(script_callback_name(callback)) + ":" + type_id_;
        state_->calls.push_back(call);
        if (state_->combined_log) state_->combined_log->calls.push_back(call);
        if (fail_update_ &&
            callback == sentwin::runtime::ScriptLifecycleCallback::Update) {
            auto result = sentwin::runtime::RuntimeBehaviorResult::failed(
                "expected managed script failure");
            result.managed_stack =
                "at Game.Failing.Update() in 故障脚本.cs:line 8";
            return result;
        }
        return {};
    }

    void release_instance(
        sentwin::runtime::ScriptInstanceHandle handle) noexcept override {
        if (state_->instances.erase(handle.value) != 0) ++state_->releases;
    }

private:
    std::shared_ptr<ScriptTestState> state_;
    std::string type_id_;
    bool fail_update_ = false;
};

class TestScriptModule final : public sentwin::runtime::IScriptModule {
public:
    TestScriptModule(
        std::string asset_uuid,
        std::string type_id,
        std::uint64_t generation,
        std::shared_ptr<sentwin::runtime::IScriptBehaviorFactory> factory)
        : asset_uuid_(std::move(asset_uuid)), type_id_(std::move(type_id)),
          generation_(generation), factory_(std::move(factory)) {}
    const std::string& asset_uuid() const noexcept override {
        return asset_uuid_;
    }
    const std::string& type_id() const noexcept override { return type_id_; }
    std::uint64_t generation() const noexcept override { return generation_; }
    std::shared_ptr<sentwin::runtime::IScriptBehaviorFactory>
    behavior_factory() const override { return factory_; }
private:
    std::string asset_uuid_;
    std::string type_id_;
    std::uint64_t generation_ = 0;
    std::shared_ptr<sentwin::runtime::IScriptBehaviorFactory> factory_;
};

class TestScriptRuntime final : public sentwin::runtime::IScriptRuntime {
public:
    explicit TestScriptRuntime(std::shared_ptr<ScriptTestState> state)
        : state_(std::move(state)) {}
    sentwin::runtime::ScriptCompileResult compile(
        const std::string&, std::uint64_t generation) override {
        return {sentwin::runtime::ScriptResultStatus::Success, generation, {}};
    }
    sentwin::runtime::ScriptLoadResult load(
        const std::string& asset_uuid,
        const std::string& type_id,
        std::uint64_t generation) override {
        using Status = sentwin::runtime::ScriptResultStatus;
        if (asset_uuid == "missing")
            return {Status::AssetMissing, generation, {}, "missing script"};
        if (asset_uuid == "compile-failed")
            return {Status::CompileFailed, generation, {}, "compile failed"};
        if (type_id == "missing.Type")
            return {Status::TypeMissing, generation, {}, "type missing"};
        auto factory = std::make_shared<TestScriptFactory>(
            state_, type_id, type_id == "game.Failing");
        auto module = std::make_shared<TestScriptModule>(
            asset_uuid, type_id, generation, std::move(factory));
        return {Status::Success, generation, std::move(module), {}};
    }
    sentwin::runtime::RuntimeBehaviorResult begin_play(
        std::uint64_t) override {
        ++state_->begin_play_calls;
        return sentwin::runtime::RuntimeBehaviorResult::ok();
    }
    sentwin::runtime::RuntimeBehaviorResult end_play() noexcept override {
        ++state_->end_play_calls;
        state_->end_play_saw_no_instances = state_->instances.empty();
        return sentwin::runtime::RuntimeBehaviorResult::ok();
    }
private:
    std::shared_ptr<ScriptTestState> state_;
};

class RecordingBehavior final : public sentwin::runtime::IRuntimeBehavior {
public:
    RecordingBehavior(
        std::shared_ptr<SharedLog> log, std::string label,
        bool remove_on_update = false)
        : log_(std::move(log)), label_(std::move(label)),
          remove_on_update_(remove_on_update) {}

    sentwin::runtime::RuntimeBehaviorResult on_awake(
        sentwin::runtime::RuntimeBehaviorContext&) override {
        log_->calls.push_back("awake:" + label_); return {};
    }
    sentwin::runtime::RuntimeBehaviorResult on_enable(
        sentwin::runtime::RuntimeBehaviorContext&) override {
        log_->calls.push_back("enable:" + label_); return {};
    }
    sentwin::runtime::RuntimeBehaviorResult on_start(
        sentwin::runtime::RuntimeBehaviorContext&) override {
        log_->calls.push_back("start:" + label_); return {};
    }
    sentwin::runtime::RuntimeBehaviorResult on_update(
        sentwin::runtime::RuntimeBehaviorContext& context) override {
        log_->calls.push_back("update:" + label_);
        if (remove_on_update_) {
            sentwin::runtime::RuntimeMutationRequest request;
            request.kind = sentwin::runtime::RuntimeMutationRequest::Kind::RemoveGameObject;
            request.target_id = context.game_object_id;
            context.submit_runtime_mutation(std::move(request));
            remove_on_update_ = false;
        }
        return {};
    }
    sentwin::runtime::RuntimeBehaviorResult on_fixed_update(
        sentwin::runtime::RuntimeBehaviorContext&) override {
        log_->calls.push_back("fixed:" + label_); return {};
    }
    sentwin::runtime::RuntimeBehaviorResult on_late_update(
        sentwin::runtime::RuntimeBehaviorContext&) override {
        log_->calls.push_back("late:" + label_); return {};
    }
    sentwin::runtime::RuntimeBehaviorResult on_disable(
        sentwin::runtime::RuntimeBehaviorContext&) override {
        log_->calls.push_back("disable:" + label_); return {};
    }
    sentwin::runtime::RuntimeBehaviorResult on_destroy(
        sentwin::runtime::RuntimeBehaviorContext&) override {
        log_->calls.push_back("destroy:" + label_); return {};
    }

private:
    std::shared_ptr<SharedLog> log_;
    std::string label_;
    bool remove_on_update_ = false;
};

struct InitialInputProbeState {
    bool awake_saw_valid_snapshot = false;
    std::uint64_t action_asset_generation = 0;
};

class InitialInputProbeBehavior final
    : public sentwin::runtime::IRuntimeBehavior {
public:
    explicit InitialInputProbeBehavior(
        std::shared_ptr<InitialInputProbeState> state)
        : state_(std::move(state)) {}

    sentwin::runtime::RuntimeBehaviorResult on_awake(
        sentwin::runtime::RuntimeBehaviorContext& context) override {
        state_->awake_saw_valid_snapshot = context.input &&
            context.input->project_uuid == context.project_uuid &&
            context.input->play_session_generation ==
                context.play_session_generation.value() &&
            context.input->input_generation != 0 &&
            context.input->action_asset_generation != 0;
        state_->action_asset_generation = context.input
            ? context.input->action_asset_generation : 0;
        return state_->awake_saw_valid_snapshot
            ? sentwin::runtime::RuntimeBehaviorResult::ok()
            : sentwin::runtime::RuntimeBehaviorResult::failed(
                "Awake received an invalid Input Action Snapshot");
    }

private:
    std::shared_ptr<InitialInputProbeState> state_;
};

struct MutationScenarioState {
    GameObjectId parent;
    GameObjectId ephemeral;
    int phase = 0;
    int destroyed = 0;
};

class MutationScenarioBehavior final : public sentwin::runtime::IRuntimeBehavior {
public:
    explicit MutationScenarioBehavior(std::shared_ptr<MutationScenarioState> state)
        : state_(std::move(state)) {}
    sentwin::runtime::RuntimeBehaviorResult on_update(
        sentwin::runtime::RuntimeBehaviorContext& context) override {
        if (state_->phase++ == 0) {
            auto parent = context.create_runtime_game_object({"Runtime Parent"});
            auto ephemeral = context.create_runtime_game_object({"Ephemeral"});
            state_->parent = parent.game_object_id;
            state_->ephemeral = ephemeral.game_object_id;
            context.destroy_runtime_game_object(state_->ephemeral);
            return parent.result.success() && ephemeral.result.success()
                ? sentwin::runtime::RuntimeBehaviorResult::ok()
                : sentwin::runtime::RuntimeBehaviorResult::failed("create failed");
        }
        sentwin::runtime::RuntimeGameObjectCreateRequest child;
        child.name = "Runtime Child";
        child.parent_id = state_->parent;
        Transform transform;
        transform.position = {1.0f, 2.0f, 3.0f};
        auto child_result = context.create_runtime_game_object(child);
        context.set_runtime_active(state_->parent, false);
        context.set_runtime_transform(child_result.game_object_id, transform);
        context.destroy_runtime_game_object(state_->parent);
        context.destroy_runtime_game_object(state_->parent);
        return context.destroy_runtime_game_object();
    }
    sentwin::runtime::RuntimeBehaviorResult on_destroy(
        sentwin::runtime::RuntimeBehaviorContext&) override {
        ++state_->destroyed;
        return {};
    }
private:
    std::shared_ptr<MutationScenarioState> state_;
};

class SceneMutationSink final : public sentwin::runtime::IRuntimeMutation {
public:
    explicit SceneMutationSink(Scene& scene) : scene_(scene) {}
    sentwin::runtime::RuntimeBehaviorResult apply(
        const sentwin::runtime::RuntimeMutationRequest& request) override {
        applied.push_back(request.kind);
        applied_sequences.push_back(request.sequence);
        if (request.kind == sentwin::runtime::RuntimeMutationRequest::Kind::RemoveGameObject)
            return scene_.destroy_runtime_game_object(request.target_id)
                ? sentwin::runtime::RuntimeBehaviorResult::ok()
                : sentwin::runtime::RuntimeBehaviorResult::failed("remove failed");
        if (request.kind == sentwin::runtime::RuntimeMutationRequest::Kind::CreateGameObject) {
            const auto* transform = std::get_if<Transform>(&request.value);
            return transform && scene_.create_runtime_game_object(
                    request.target_id, request.name, request.parent_id,
                    *transform, request.active)
                ? sentwin::runtime::RuntimeBehaviorResult::ok()
                : sentwin::runtime::RuntimeBehaviorResult::failed("create failed");
        }
        if (request.kind == sentwin::runtime::RuntimeMutationRequest::Kind::SetActive) {
            const auto* active = std::get_if<bool>(&request.value);
            return active && scene_.set_runtime_game_object_active(
                    request.target_id, *active)
                ? sentwin::runtime::RuntimeBehaviorResult::ok()
                : sentwin::runtime::RuntimeBehaviorResult::failed("active failed");
        }
        if ((request.kind == sentwin::runtime::RuntimeMutationRequest::Kind::SetValue ||
             request.kind == sentwin::runtime::RuntimeMutationRequest::Kind::SetTransform) &&
            request.component_type == ComponentType::Transform) {
            auto* object = scene_.game_object(request.target_id);
            auto* transform = object ? object->component<TransformComponent>() : nullptr;
            const auto* value = std::get_if<Transform>(&request.value);
            if (!transform || !value)
                return sentwin::runtime::RuntimeBehaviorResult::failed("transform missing");
            if (!scene_.set_runtime_game_object_transform(
                    request.target_id, *value))
                return sentwin::runtime::RuntimeBehaviorResult::failed(
                    "transform write failed");
        }
        return sentwin::runtime::RuntimeBehaviorResult::ok();
    }
    std::optional<Transform> read_local_transform(
        const GameObjectId& id) const override {
        const auto* object = scene_.game_object(id);
        const auto* transform = object
            ? object->component<TransformComponent>() : nullptr;
        return transform
            ? std::optional<Transform>(transform->local_transform())
            : std::nullopt;
    }
    std::vector<sentwin::runtime::RuntimeMutationRequest::Kind> applied;
    std::vector<std::uint64_t> applied_sequences;
private:
    Scene& scene_;
};

class TestInputProvider final : public sentwin::runtime::IRuntimeInputProvider {
public:
    bool capture_runtime_input(
        sentwin::runtime::InputActionSnapshot& output) override {
        snapshot.sequence = ++sequence;
        output = snapshot;
        return true;
    }
    sentwin::runtime::RuntimeInputSnapshot snapshot;
    std::uint64_t sequence = 0;
};

struct ErrorIsolationState {
    int failing_updates = 0;
    int healthy_updates = 0;
};

class FailingUpdateBehavior final : public sentwin::runtime::IRuntimeBehavior {
public:
    explicit FailingUpdateBehavior(std::shared_ptr<ErrorIsolationState> state)
        : state_(std::move(state)) {}
    sentwin::runtime::RuntimeBehaviorResult on_update(
        sentwin::runtime::RuntimeBehaviorContext&) override {
        ++state_->failing_updates;
        return sentwin::runtime::RuntimeBehaviorResult::failed("expected failure");
    }
private:
    std::shared_ptr<ErrorIsolationState> state_;
};

class HealthyUpdateBehavior final : public sentwin::runtime::IRuntimeBehavior {
public:
    explicit HealthyUpdateBehavior(std::shared_ptr<ErrorIsolationState> state)
        : state_(std::move(state)) {}
    sentwin::runtime::RuntimeBehaviorResult on_update(
        sentwin::runtime::RuntimeBehaviorContext&) override {
        ++state_->healthy_updates;
        return {};
    }
private:
    std::shared_ptr<ErrorIsolationState> state_;
};

sentwin::runtime::RuntimeBehaviorDescriptor descriptor(
    std::string id, std::string label, std::int32_t order,
    std::shared_ptr<SharedLog> log, bool remove_on_update = false) {
    sentwin::runtime::RuntimeBehaviorDescriptor result;
    result.stable_behavior_type_id = {std::move(id)};
    result.display_name = label;
    result.category = "Tests";
    result.execution_order = order;
    result.factory = [log = std::move(log), label = std::move(label),
                      remove_on_update](const sentwin::scene::BehaviorComponent&) {
        return std::make_unique<RecordingBehavior>(
            log, label, remove_on_update);
    };
    return result;
}

GameObject& add_behavior(
    Scene& scene, const char* id, const char* type,
    std::int32_t component_order = 0) {
    GameObject& object = scene.create_game_object_for_snapshot(
        id, GameObjectId::from_string(id), static_cast<std::size_t>(-1));
    object.add_component<TransformComponent>();
    object.add_component<sentwin::scene::BehaviorComponent>(
        sentwin::scene::BehaviorTypeId{type}, true,
        std::vector<sentwin::scene::SerializedBehaviorProperty>{},
        component_order);
    return object;
}

GameObject& add_script(
    Scene& scene, const char* id, const char* asset_uuid,
    const char* type_id, bool enabled = true) {
    GameObject& object = scene.create_game_object_for_snapshot(
        id, GameObjectId::from_string(id), static_cast<std::size_t>(-1));
    object.add_component<TransformComponent>();
    object.add_component<sentwin::scene::ScriptComponent>(
        asset_uuid, type_id, enabled);
    return object;
}

struct PhysicsProbeState {
    int enter = 0;
    int stay = 0;
    int exit = 0;
    int trigger_enter = 0;
};

class PhysicsProbeBehavior final : public sentwin::runtime::IRuntimeBehavior {
public:
    PhysicsProbeBehavior(std::shared_ptr<PhysicsProbeState> state, bool fail)
        : state_(std::move(state)), fail_(fail) {}
    sentwin::runtime::RuntimeBehaviorResult on_collision_enter(
        sentwin::runtime::RuntimeBehaviorContext&,
        const sentwin::physics::PhysicsContactEvent&) override {
        ++state_->enter;
        if (fail_) return sentwin::runtime::RuntimeBehaviorResult::failed("probe failed");
        return {};
    }
    sentwin::runtime::RuntimeBehaviorResult on_collision_stay(
        sentwin::runtime::RuntimeBehaviorContext&,
        const sentwin::physics::PhysicsContactEvent&) override {
        ++state_->stay; return {};
    }
    sentwin::runtime::RuntimeBehaviorResult on_collision_exit(
        sentwin::runtime::RuntimeBehaviorContext&,
        const sentwin::physics::PhysicsContactEvent&) override {
        ++state_->exit; return {};
    }
    sentwin::runtime::RuntimeBehaviorResult on_trigger_enter(
        sentwin::runtime::RuntimeBehaviorContext&,
        const sentwin::physics::PhysicsContactEvent&) override {
        ++state_->trigger_enter; return {};
    }
private:
    std::shared_ptr<PhysicsProbeState> state_;
    bool fail_ = false;
};

bool physics_event_dispatch() {
    using namespace sentwin::runtime;
    using namespace sentwin::physics;
    Scene scene;
    scene.create_empty_scene();
    auto failed_probe = std::make_shared<PhysicsProbeState>();
    auto healthy_probe = std::make_shared<PhysicsProbeState>();
    RuntimeBehaviorRegistry registry;
    RuntimeBehaviorDescriptor failing;
    failing.stable_behavior_type_id = {"behavior.contact-failing"};
    failing.display_name = "Contact Failing";
    failing.category = "Tests";
    failing.factory = [failed_probe](const sentwin::scene::BehaviorComponent&) {
        return std::make_unique<PhysicsProbeBehavior>(failed_probe, true);
    };
    RuntimeBehaviorDescriptor healthy;
    healthy.stable_behavior_type_id = {"behavior.contact-healthy"};
    healthy.display_name = "Contact Healthy";
    healthy.category = "Tests";
    healthy.factory = [healthy_probe](const sentwin::scene::BehaviorComponent&) {
        return std::make_unique<PhysicsProbeBehavior>(healthy_probe, false);
    };
    if (!registry.register_behavior(std::move(failing)).success() ||
        !registry.register_behavior(std::move(healthy)).success()) return false;
    GameObject& a = add_behavior(scene, "contact-A", "behavior.contact-failing");
    GameObject& b = add_behavior(scene, "contact-B", "behavior.contact-healthy");
    a.add_component<BoxColliderComponent>();
    b.add_component<BoxColliderComponent>();
    const auto a_id = a.id(), b_id = b.id();
    const sentwin::runtime::PlaySessionGeneration play{71};
    const sentwin::runtime::RuntimeEpoch epoch{73};
    scene.begin_play_runtime(epoch.value(), play.value());
    SceneMutationSink sink(scene);
    RuntimeBehaviorWorld world;
    if (!world.initialize(scene, registry,
        {"contact-project", {"contact-scene"}, play, epoch}, sink).success() ||
        !world.begin_frame(scene, registry, play, epoch).success()) return false;
    PhysicsContactEvent event;
    event.scope = {"contact-project", {"contact-scene"}, play, epoch};
    event.physics_generation = {5};
    event.game_object_a = a_id; event.game_object_b = b_id;
    event.type = PhysicsContactEventType::CollisionEnter;
    if (!world.dispatch_physics_events(scene, std::span(&event, 1), {5}).success() ||
        failed_probe->enter != 1 || healthy_probe->enter != 1 ||
        world.folded_error_count() != 1) return false;
    event.type = PhysicsContactEventType::CollisionStay;
    if (!world.dispatch_physics_events(scene, std::span(&event, 1), {5}).success() ||
        failed_probe->stay != 0 || healthy_probe->stay != 1) return false;
    event.type = PhysicsContactEventType::CollisionExit;
    event.physics_generation = {4};
    if (!world.dispatch_physics_events(scene, std::span(&event, 1), {5}).success() ||
        healthy_probe->exit != 0) return false;
    event.physics_generation = {5};
    event.game_object_b = GameObjectId("deleted");
    if (!world.dispatch_physics_events(scene, std::span(&event, 1), {5}).success() ||
        healthy_probe->exit != 0) return false;
    event.game_object_b = b_id;
    if (!world.dispatch_physics_events(scene, std::span(&event, 1), {5}).success() ||
        healthy_probe->exit != 1) return false;
    event.type = PhysicsContactEventType::TriggerEnter;
    event.is_trigger = true;
    if (!world.dispatch_physics_events(scene, std::span(&event, 1), {5}).success() ||
        healthy_probe->trigger_enter != 1 || failed_probe->trigger_enter != 0)
        return false;
    return world.stop(scene).success();
}
} // namespace

int main() {
    using namespace sentwin::runtime;
    Log::init(std::filesystem::temp_directory_path() /
        "sentwin-runtime-behavior-world-logs", "RuntimeBehaviorWorldTests");
    bool passed = true;
    passed &= require(physics_event_dispatch(),
        "Physics events were not isolated, scoped, or delivered to Runtime Behaviors");
    RuntimeFixedStepClock fixed_clock;
    passed &= require(fixed_clock.consume_frame(0.005f) == 0 &&
            fixed_clock.consume_frame(0.005f) == 0 &&
            fixed_clock.consume_frame(0.01f) == 1 &&
            fixed_clock.consume_step() == 1,
        "Runtime fixed-step accumulation or single-step rule is incorrect");
    fixed_clock.reset();
    passed &= require(fixed_clock.accumulator() == 0.0,
        "Runtime fixed-step clock did not reset between Play Sessions");
    RuntimeFixedStepClock bounded_clock(1.0f / 60.0f, 8);
    passed &= require(bounded_clock.consume_frame(0.0f) == 0 &&
            bounded_clock.consume_frame(1.0f / 60.0f) == 1 &&
            bounded_clock.consume_frame(0.055f) == 3,
        "Runtime fixed clock zero/one/multiple step counts are incorrect");
    passed &= require(bounded_clock.consume_frame(0.25f) == 8 &&
            bounded_clock.take_dropped_seconds() > 0.0 &&
            bounded_clock.take_dropped_seconds() == 0.0,
        "Runtime fixed clock failed to bound catch-up or report dropped time");

    // initialize() dispatches Awake before the first Runtime tick. Verify that
    // callbacks already receive the provider's fully identified Action layout.
    {
        Scene input_scene;
        input_scene.create_empty_scene();
        const sentwin::runtime::PlaySessionGeneration input_play{17};
        const sentwin::runtime::RuntimeEpoch input_epoch{19};
        input_scene.begin_play_runtime(input_epoch.value(), input_play.value());
        RuntimeBehaviorRegistry input_registry;
        auto probe = std::make_shared<InitialInputProbeState>();
        RuntimeBehaviorDescriptor probe_descriptor;
        probe_descriptor.stable_behavior_type_id = {"behavior.input-probe"};
        probe_descriptor.display_name = "Input Probe";
        probe_descriptor.category = "Tests";
        probe_descriptor.factory = [probe](
            const sentwin::scene::BehaviorComponent&) {
            return std::make_unique<InitialInputProbeBehavior>(probe);
        };
        passed &= require(input_registry.register_behavior(
                std::move(probe_descriptor)).success(),
            "Initial input probe registration failed");
        add_behavior(input_scene, "input-probe", "behavior.input-probe");
        SceneMutationSink input_sink(input_scene);
        TestInputProvider input_provider;
        input_provider.snapshot.project_uuid = "input-project";
        input_provider.snapshot.play_session_generation = input_play.value();
        input_provider.snapshot.input_generation = 23;
        input_provider.snapshot.action_asset_generation = 29;
        RuntimeBehaviorWorld input_world;
        input_world.set_input_provider(&input_provider);
        const auto input_initialized = input_world.initialize(
            input_scene, input_registry,
            {"input-project", {"input-scene"}, input_play, input_epoch},
            input_sink);
        passed &= require(input_initialized.success() &&
                probe->awake_saw_valid_snapshot &&
                probe->action_asset_generation == 29 &&
                input_provider.sequence == 1,
            "Awake did not receive the initial Input Action Snapshot");
        passed &= require(input_world.stop(input_scene).success(),
            "Initial input probe world did not stop safely");
    }

    Scene scene;
    scene.create_empty_scene();
    auto log = std::make_shared<SharedLog>();
    RuntimeBehaviorRegistry registry;
    registry.register_behavior(descriptor("behavior.a", "A", 10, log));
    registry.register_behavior(descriptor("behavior.b", "B", -10, log, true));
    auto failing_descriptor = descriptor(
        "behavior.factory-fail", "Fail", 0, log);
    failing_descriptor.factory = [](const sentwin::scene::BehaviorComponent&) {
        return std::unique_ptr<IRuntimeBehavior>{};
    };
    registry.register_behavior(std::move(failing_descriptor));

    GameObject& a = add_behavior(scene, "object-a", "behavior.a");
    GameObject& b = add_behavior(scene, "object-b", "behavior.b");
    add_behavior(scene, "object-failed", "behavior.factory-fail");

    SceneMutationSink sink(scene);
    RuntimeBehaviorWorld world;
    const sentwin::runtime::PlaySessionGeneration play{7};
    const sentwin::runtime::RuntimeEpoch epoch{11};
    scene.begin_play_runtime(epoch.value(), play.value());
    std::vector<std::string> traces;
    auto initialized = world.initialize(scene, registry,
        {"project", {"scene"}, play, epoch}, sink,
        [&](std::string_view value) { traces.emplace_back(value); });
    passed &= require(initialized.success() && world.instance_count() == 2 &&
            initialized.failed_instances == 1 && !traces.empty(),
        "World candidate initialization did not isolate a failed instance");
    passed &= require(
        a.component<sentwin::scene::BehaviorComponent>()->
                runtime_instance_generation() != 0 &&
        b.component<sentwin::scene::BehaviorComponent>()->
                runtime_instance_generation() != 0,
        "Runtime Instance Generation was not established");
    passed &= require(log->calls == std::vector<std::string>{
            "awake:B", "enable:B", "awake:A", "enable:A"},
        "Initial lifecycle execution order was unstable");
    RuntimeMutationRequest expired_mutation;
    expired_mutation.kind = RuntimeMutationRequest::Kind::RemoveGameObject;
    expired_mutation.play_session_generation =
        sentwin::runtime::PlaySessionGeneration{6};
    expired_mutation.runtime_epoch = epoch;
    expired_mutation.target_id = a.id();
    passed &= require(world.apply(expired_mutation).status ==
            RuntimeBehaviorStatus::AsyncResultExpired,
        "Mutation from an old Play Session was accepted");

    passed &= require(world.update(play, epoch, 1.0f / 60.0f).success(),
        "World Update failed");
    passed &= require(log->calls[4] == "start:B" && log->calls[5] == "update:B" &&
            log->calls[6] == "start:A" && log->calls[7] == "update:A" &&
            scene.game_object(GameObjectId::from_string("object-b")) != nullptr,
        "Behavior order changed or callback mutation was applied during traversal");

    passed &= require(world.fixed_update(play, epoch, 1.0f / 60.0f).success() &&
            world.late_update(play, epoch, 1.0f / 60.0f).success() &&
            std::ranges::find(log->calls, "fixed:B") != log->calls.end() &&
            std::ranges::find(log->calls, "fixed:A") != log->calls.end() &&
            std::ranges::find(log->calls, "late:B") != log->calls.end() &&
            std::ranges::find(log->calls, "late:A") != log->calls.end(),
        "FixedUpdate or LateUpdate was not dispatched in stable order");

    passed &= require(world.end_frame(scene, registry).success() &&
            scene.game_object(GameObjectId::from_string("object-b")) == nullptr &&
            world.instance_count() == 1 &&
            std::ranges::find(log->calls, "destroy:B") != log->calls.end(),
        "Deferred callback deletion was not committed safely at frame end");

    add_behavior(scene, "object-c", "behavior.a", -30);
    passed &= require(world.begin_frame(scene, registry, play, epoch).success() &&
            world.instance_count() == 2,
        "Runtime-added Behavior was not synchronized at a frame boundary");
    passed &= require(world.update(
            sentwin::runtime::PlaySessionGeneration{8}, epoch, 0.016f).status ==
            RuntimeBehaviorWorldStatus::ExpiredSession,
        "Expired Play Session callback was accepted");

    const auto stopped = world.stop(scene);
    passed &= require(stopped.success() && stopped.affected_instances == 2 &&
            world.instance_count() == 0 && !world.initialized() &&
            world.statistics().destroy_calls == 0 && traces.size() == 2,
        "Stop did not destroy and release every Runtime Behavior instance");
    passed &= require(world.update(play, epoch, 0.016f).status ==
            RuntimeBehaviorWorldStatus::ExpiredSession,
        "Stopped RuntimeWorld accepted another callback");

    Scene rotator_scene;
    rotator_scene.create_empty_scene();
    rotator_scene.begin_play_runtime(epoch.value(), play.value());
    RuntimeBehaviorRegistry rotator_registry;
    passed &= require(register_builtin_runtime_behaviors(rotator_registry).success(),
        "RotatorBehavior registration failed");
    GameObject& positive = add_behavior(
        rotator_scene, "rotator-positive", kRotatorBehaviorTypeId);
    const GameObjectId positive_id = positive.id();
    positive.component<sentwin::scene::BehaviorComponent>()->serialized_properties() = {
        {kRotatorAngularVelocityProperty, glm::vec3(0.0f, 90.0f, 0.0f)},
        {kRotatorUseLocalSpaceProperty, true}};
    GameObject& negative = add_behavior(
        rotator_scene, "rotator-negative", kRotatorBehaviorTypeId);
    negative.component<sentwin::scene::BehaviorComponent>()->serialized_properties() = {
        {kRotatorAngularVelocityProperty, glm::vec3(0.0f, -90.0f, 0.0f)},
        {kRotatorUseLocalSpaceProperty, true}};
    SceneMutationSink rotator_sink(rotator_scene);
    RuntimeBehaviorWorld rotator_world;
    passed &= require(rotator_world.initialize(rotator_scene, rotator_registry,
            {"project", {"scene-rotator"}, play, epoch}, rotator_sink).success(),
        "RotatorBehavior World initialization failed");
    const auto tick_rotators = [&](float delta) {
        return rotator_world.begin_frame(rotator_scene, rotator_registry, play, epoch).success() &&
            rotator_world.update(play, epoch, delta).success() &&
            rotator_world.late_update(play, epoch, delta).success() &&
            rotator_world.end_frame(rotator_scene, rotator_registry).success();
    };
    passed &= require(tick_rotators(0.25f) && tick_rotators(0.25f),
        "RotatorBehavior rejected varying DeltaTime ticks");
    const glm::quat positive_rotation =
        positive.component<TransformComponent>()->local_transform().rotation;
    const glm::quat negative_rotation =
        negative.component<TransformComponent>()->local_transform().rotation;
    passed &= require(positive_rotation.y > 0.35f && positive_rotation.y < 0.42f &&
            negative_rotation.y < -0.35f && negative_rotation.y > -0.42f,
        "RotatorBehavior ignored DeltaTime or negative angular velocity");
    rotator_scene.remove_game_object_for_command(positive_id);
    passed &= require(rotator_world.begin_frame(
            rotator_scene, rotator_registry, play, epoch).success(),
        "RotatorBehavior did not safely handle target deletion");
    passed &= require(rotator_world.stop(rotator_scene).success(),
        "RotatorBehavior did not stop safely");

    Scene validation_scene;
    validation_scene.create_empty_scene();
    validation_scene.begin_play_runtime(epoch.value(), play.value());
    RuntimeBehaviorRegistry validation_registry;
    passed &= require(register_builtin_runtime_behaviors(
            validation_registry).success(),
        "Built-in validation Behavior registration failed");
    GameObject& mover = add_behavior(
        validation_scene, "mover", kMoverBehaviorTypeId);
    mover.component<sentwin::scene::BehaviorComponent>()->serialized_properties() = {
        {kMoverMoveSpeedProperty, 2.0f},
        {kMoverDirectionProperty, glm::vec3(0.0f, 0.0f, 1.0f)},
        {kMoverLocalSpaceProperty, false},
        {kMoverUseInputAxisProperty, true}};
    GameObject& spawner = add_behavior(
        validation_scene, "spawner", kSpawnerBehaviorTypeId);
    spawner.component<sentwin::scene::BehaviorComponent>()->serialized_properties() = {
        {kSpawnerSpawnOnStartProperty, true},
        {kSpawnerSpawnIntervalProperty, 0.5f},
        {kSpawnerMaxCountProperty, std::int32_t{2}}};
    SceneMutationSink validation_sink(validation_scene);
    TestInputProvider input;
    RuntimeBehaviorWorld validation_world;
    passed &= require(validation_world.initialize(
            validation_scene, validation_registry,
            {"project", {"scene-validation"}, play, epoch},
            validation_sink).success(),
        "Validation Behavior World initialization failed");
    validation_world.set_input_provider(&input);
    const auto tick_validation = [&](float delta) {
        return validation_world.begin_frame(validation_scene,
                   validation_registry, play, epoch).success() &&
            validation_world.update(play, epoch, delta).success() &&
            validation_world.end_frame(validation_scene,
                validation_registry).success();
    };
    input.snapshot = {};
    input.snapshot.game_view_focused = false;
    input.snapshot.move_axis = {1.0f, 0.0f};
    passed &= require(tick_validation(0.25f) &&
            std::abs(mover.component<TransformComponent>()->
                local_transform().position.x) < 0.0001f,
        "Unfocused Game View supplied Runtime movement input");
    input.snapshot = {};
    input.snapshot.game_view_focused = true;
    input.snapshot.move_axis = {1.0f, 0.0f};
    passed &= require(tick_validation(0.25f) &&
            std::abs(mover.component<TransformComponent>()->
                local_transform().position.x - 0.5f) < 0.0001f,
        "Focused Runtime input did not move MoverBehavior");
    const glm::vec3 paused_position = mover.component<TransformComponent>()->
        local_transform().position;
    passed &= require(mover.component<TransformComponent>()->
            local_transform().position == paused_position,
        "Pause simulation changed MoverBehavior without a Runtime tick");
    passed &= require(tick_validation(1.0f / 60.0f) &&
            mover.component<TransformComponent>()->local_transform().position.x >
                paused_position.x,
        "Single-step input snapshot did not advance MoverBehavior once");
    std::size_t runtime_only_count = 0;
    for (const auto& object : validation_scene.game_objects())
        if (object && object->runtime_only()) ++runtime_only_count;
    passed &= require(runtime_only_count == 2,
        "Spawner interval/count or RuntimeOnly marking failed");
    passed &= require(validation_world.stop(validation_scene).success(),
        "Validation Behavior World did not stop safely");

    Scene error_scene;
    error_scene.create_empty_scene();
    error_scene.begin_play_runtime(epoch.value(), play.value());
    RuntimeBehaviorRegistry error_registry;
    auto error_state = std::make_shared<ErrorIsolationState>();
    RuntimeBehaviorDescriptor error_failing_descriptor;
    error_failing_descriptor.stable_behavior_type_id = {"behavior.failing-update"};
    error_failing_descriptor.display_name = "Failing";
    error_failing_descriptor.category = "Tests";
    error_failing_descriptor.factory = [error_state](const auto&) {
        return std::make_unique<FailingUpdateBehavior>(error_state);
    };
    error_registry.register_behavior(std::move(error_failing_descriptor));
    RuntimeBehaviorDescriptor healthy_descriptor;
    healthy_descriptor.stable_behavior_type_id = {"behavior.healthy-update"};
    healthy_descriptor.display_name = "Healthy";
    healthy_descriptor.category = "Tests";
    healthy_descriptor.factory = [error_state](const auto&) {
        return std::make_unique<HealthyUpdateBehavior>(error_state);
    };
    error_registry.register_behavior(std::move(healthy_descriptor));
    add_behavior(error_scene, "error-failing", "behavior.failing-update");
    add_behavior(error_scene, "error-healthy", "behavior.healthy-update");
    SceneMutationSink error_mutations(error_scene);
    std::vector<RuntimeBehaviorError> console_errors;
    std::vector<std::string> error_traces;
    RuntimeBehaviorWorld error_world;
    passed &= require(error_world.initialize(error_scene, error_registry,
            {"project", {"scene-error"}, play, epoch}, error_mutations,
            [&](std::string_view value) { error_traces.emplace_back(value); })
            .success(),
        "Error isolation World initialization failed");
    error_world.set_error_sink([&](const RuntimeBehaviorError& error) {
        console_errors.push_back(error);
    });
    error_world.set_error_pause_enabled(true);
    error_world.set_cpu_budget_milliseconds(0.000001);
    passed &= require(error_world.begin_frame(
            error_scene, error_registry, play, epoch).success() &&
            error_world.update(play, epoch, 0.016f).success() &&
            error_state->failing_updates == 1 &&
            error_state->healthy_updates == 1 &&
            console_errors.size() == 1 &&
            console_errors.front().play_session_generation == play &&
            console_errors.front().behavior_type_id.value ==
                "behavior.failing-update" &&
            console_errors.front().callback == "Update" &&
            error_world.consume_error_pause_request() &&
            error_world.frame_statistics().behavior_count == 2 &&
            error_world.frame_statistics().update_count >= 1 &&
            error_world.frame_statistics().budget_exceeded,
        "Error isolation, structured error, Error Pause, or frame budget failed");
    passed &= require(error_world.end_frame(error_scene, error_registry).success() &&
            error_world.begin_frame(error_scene, error_registry, play, epoch).success() &&
            error_world.update(play, epoch, 0.016f).success() &&
            error_state->failing_updates == 1 &&
            error_state->healthy_updates == 2 &&
            console_errors.size() == 1 && error_world.folded_error_count() == 1,
        "Failed Behavior was not isolated or duplicate error was not folded");
    passed &= require(error_world.stop(error_scene).success() &&
            error_world.folded_error_count() == 0 &&
            error_world.frame_statistics().behavior_count == 0,
        "Stop did not clear Runtime Behavior error/performance history");

    Scene mutation_scene;
    mutation_scene.create_empty_scene();
    mutation_scene.begin_play_runtime(epoch.value(), play.value());
    RuntimeBehaviorRegistry mutation_registry;
    auto mutation_state = std::make_shared<MutationScenarioState>();
    RuntimeBehaviorDescriptor mutation_descriptor;
    mutation_descriptor.stable_behavior_type_id = {"behavior.mutation-scenario"};
    mutation_descriptor.display_name = "Mutation Scenario";
    mutation_descriptor.category = "Tests";
    mutation_descriptor.factory = [mutation_state](const sentwin::scene::BehaviorComponent&) {
        return std::make_unique<MutationScenarioBehavior>(mutation_state);
    };
    mutation_registry.register_behavior(std::move(mutation_descriptor));
    GameObject& mutation_owner = add_behavior(
        mutation_scene, "mutation-owner", "behavior.mutation-scenario");
    const GameObjectId mutation_owner_id = mutation_owner.id();
    SceneMutationSink mutation_sink(mutation_scene);
    RuntimeBehaviorWorld mutation_world;
    passed &= require(mutation_world.initialize(mutation_scene, mutation_registry,
            {"project", {"scene-mutation"}, play, epoch}, mutation_sink).success(),
        "Runtime mutation test World initialization failed");
    auto tick_mutations = [&] {
        return mutation_world.begin_frame(
                   mutation_scene, mutation_registry, play, epoch).success() &&
            mutation_world.update(play, epoch, 1.0f / 60.0f).success() &&
            mutation_world.end_frame(mutation_scene, mutation_registry).success();
    };
    passed &= require(tick_mutations() &&
            mutation_scene.game_object(mutation_state->parent) != nullptr &&
            mutation_scene.game_object(mutation_state->ephemeral) == nullptr,
        "Callback create or same-frame create/destroy was not committed safely");
    passed &= require(tick_mutations() &&
            mutation_scene.game_object(mutation_state->parent) == nullptr &&
            mutation_scene.game_object(mutation_owner_id) == nullptr &&
            mutation_state->destroyed == 1 &&
            std::ranges::is_sorted(mutation_sink.applied_sequences),
        "Self-delete, subtree delete, duplicate delete, or mutation order failed");
    mutation_world.stop(mutation_scene);

    Scene script_scene;
    script_scene.create_empty_scene();
    script_scene.begin_play_runtime(epoch.value(), play.value());
    auto unified_log = std::make_shared<SharedLog>();
    RuntimeBehaviorRegistry script_registry;
    script_registry.register_behavior(descriptor(
        "behavior.native-alongside-script", "native", 0, unified_log));
    auto script_state = std::make_shared<ScriptTestState>();
    script_state->combined_log = unified_log;
    TestScriptRuntime script_runtime(script_state);

    GameObject& combined = add_behavior(
        script_scene, "aaa-script-combined", "behavior.native-alongside-script");
    combined.add_component<sentwin::scene::ScriptComponent>(
        "good", "game.Good", true);
    GameObject& disabled_script = add_script(
        script_scene, "script-disabled", "good-disabled", "game.Disabled", false);
    GameObject& inactive_parent = script_scene.create_game_object_for_snapshot(
        "script-parent", GameObjectId::from_string("script-parent"),
        static_cast<std::size_t>(-1));
    inactive_parent.add_component<TransformComponent>();
    inactive_parent.set_active(false);
    GameObject& inactive_child = add_script(
        script_scene, "script-child", "good-child", "game.Child");
    inactive_child.set_parent_id(inactive_parent.id());
    inactive_parent.add_child_id(inactive_child.id());
    GameObject& failing_script = add_script(
        script_scene, "script-failing", "good-failing", "game.Failing");
    GameObject& missing_script = add_script(
        script_scene, "script-missing", "missing", "game.MissingAsset");
    GameObject& compile_failed_script = add_script(
        script_scene, "script-compile", "compile-failed", "game.CompileFailed");
    GameObject& type_missing_script = add_script(
        script_scene, "script-type", "good-type", "missing.Type");

    SceneMutationSink script_mutations(script_scene);
    RuntimeBehaviorWorld script_world;
    auto script_initialized = script_world.initialize(
        script_scene, script_registry,
        {"project", {"scene-script"}, play, epoch}, script_mutations, {},
        {&script_runtime, 42});
    std::vector<RuntimeBehaviorError> script_errors;
    script_world.set_error_sink([&](const RuntimeBehaviorError& error) {
        script_errors.push_back(error);
    });
    passed &= require(script_initialized.success() &&
            script_initialized.failed_instances == 3 &&
            script_world.instance_count() == 5 &&
            script_world.statistics().active_scripts == 2 &&
            missing_script.component<sentwin::scene::ScriptComponent>()->
                runtime_state() == sentwin::scene::ScriptRuntimeState::Missing &&
            compile_failed_script.component<sentwin::scene::ScriptComponent>()->
                runtime_state() == sentwin::scene::ScriptRuntimeState::Failed &&
            type_missing_script.component<sentwin::scene::ScriptComponent>()->
                runtime_state() == sentwin::scene::ScriptRuntimeState::Missing,
        "Script resolution failures were not isolated at Play entry");
    passed &= require(unified_log->calls.size() >= 4 &&
            unified_log->calls[0] == "awake:native" &&
            unified_log->calls[1] == "enable:native" &&
            unified_log->calls[2] == "awake:game.Good" &&
            unified_log->calls[3] == "enable:game.Good",
        "BehaviorComponent and ScriptComponent did not share lifecycle order");

    passed &= require(script_world.begin_frame(
            script_scene, script_registry, play, epoch).success() &&
            script_world.update(play, epoch, 0.016f).success(),
        "Unified Script frame failed");
    const auto calls_after_first_update = script_state->calls.size();
    passed &= require(script_world.update(play, epoch, 0.016f).status ==
            RuntimeBehaviorWorldStatus::NoChange &&
            script_state->calls.size() == calls_after_first_update,
        "A second view dispatched Script Update twice in one Runtime frame");
    passed &= require(script_world.late_update(play, epoch, 0.016f).success() &&
            script_world.end_frame(script_scene, script_registry).success() &&
            script_world.frame_statistics().active_scripts == 1 &&
            script_world.frame_statistics().script_update_count == 2 &&
            script_world.frame_statistics().script_exception_count == 1 &&
            script_world.frame_statistics().script_callback_milliseconds >= 0.0 &&
            script_world.statistics().script_exception_count == 1,
        "Script Active/Update/Exception/Callback metrics are incorrect");
    passed &= require(script_errors.size() == 1 &&
            script_errors.front().diagnostic.category ==
                sentwin::runtime::ScriptDiagnosticCategory::CallbackException &&
            script_errors.front().diagnostic.runtime.script_asset_uuid ==
                "good-failing" &&
            script_errors.front().diagnostic.runtime.script_type_id ==
                "game.Failing" &&
            script_errors.front().diagnostic.runtime.game_object_id ==
                failing_script.id() &&
            script_errors.front().diagnostic.runtime.lifecycle == "Update" &&
            script_errors.front().diagnostic.runtime.managed_stack.find(
                "故障脚本.cs") != std::string::npos,
        "Unified ScriptDiagnostic lost runtime identity or Managed stack");

    inactive_parent.set_active(true);
    disabled_script.component<sentwin::scene::ScriptComponent>()->set_enabled(true);
    passed &= require(script_world.begin_frame(
            script_scene, script_registry, play, epoch).success() &&
            script_world.statistics().active_scripts == 3 &&
            script_world.fixed_update(play, epoch, 1.0f / 60.0f).success() &&
            script_world.update(play, epoch, 1.0f / 60.0f).success() &&
            script_world.late_update(play, epoch, 1.0f / 60.0f).success() &&
            script_world.end_frame(script_scene, script_registry).success(),
        "Enabled Script or parent Active state did not join the shared Step lifecycle");

    auto& ui_canvas = script_scene.create_game_object_for_snapshot(
        "ui-canvas", GameObjectId::from_string("ui-canvas"),
        static_cast<std::size_t>(-1));
    ui_canvas.add_component<TransformComponent>();
    ui_canvas.add_component<UICanvasComponent>();
    const auto ui_canvas_id = ui_canvas.id();
    auto& ui_button = script_scene.create_game_object_for_snapshot(
        "ui-button", GameObjectId::from_string("ui-button"),
        static_cast<std::size_t>(-1));
    const auto ui_button_id = ui_button.id();
    ui_button.add_component<TransformComponent>();
    ui_button.add_component<UIImageComponent>();
    ui_button.add_component<UIButtonComponent>();
    ui_button.set_parent_id(ui_canvas_id);
    script_scene.game_object(ui_canvas_id)->add_child_id(ui_button_id);
    const auto clicks_before = std::ranges::count_if(script_state->calls,
        [](const std::string& call) { return call.starts_with("ui-click:"); });
    sentwin::runtime::ui::UIPointerEvent click;
    click.type = sentwin::runtime::ui::UIPointerEventType::Click;
    click.target = ui_button_id;
    click.frame_sequence = 19;
    passed &= require(script_world.begin_frame(
            script_scene, script_registry, play, epoch).success() &&
            script_world.dispatch_ui_pointer_events(script_scene,
                std::span<const sentwin::runtime::ui::UIPointerEvent>(&click, 1))
                .success() &&
            script_world.end_frame(script_scene, script_registry).success() &&
            std::ranges::count_if(script_state->calls,
                [](const std::string& call) { return call.starts_with("ui-click:"); }) ==
                clicks_before + 3,
        "A Button Click did not reach active Script instances on other GameObjects");
    click.target = GameObjectId::from_string("deleted-ui-button");
    passed &= require(script_world.begin_frame(
            script_scene, script_registry, play, epoch).success() &&
            script_world.dispatch_ui_pointer_events(script_scene,
                std::span<const sentwin::runtime::ui::UIPointerEvent>(&click, 1))
                .affected_instances == 0 &&
            script_world.end_frame(script_scene, script_registry).success(),
        "Deleted Button target delivered a stale Click");

    combined.set_active(false);
    passed &= require(script_world.begin_frame(
            script_scene, script_registry, play, epoch).success() &&
            script_world.statistics().active_scripts == 2 &&
            script_world.update(play, epoch, 0.016f).success() &&
            script_world.end_frame(script_scene, script_registry).success(),
        "Inactive Script owner was not removed from Runtime Update");
    const auto stopped_scripts = script_world.stop(script_scene);
    passed &= require(stopped_scripts.success() &&
            stopped_scripts.affected_instances == 5 &&
            script_state->instances.empty() && script_state->releases == 4 &&
            script_state->begin_play_calls == 1 &&
            script_state->end_play_calls == 1 &&
            script_state->end_play_saw_no_instances &&
            script_world.instance_count() == 0,
        "Stop did not run Script OnDisable/OnDestroy and release Managed instances");

    scene.cleanup();
    rotator_scene.cleanup();
    mutation_scene.cleanup();
    validation_scene.cleanup();
    error_scene.cleanup();
    script_scene.cleanup();
    Log::shutdown();
    return passed ? 0 : 1;
}

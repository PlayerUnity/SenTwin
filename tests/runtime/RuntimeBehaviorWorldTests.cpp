#include "runtime/RuntimeBehaviorWorld.h"
#include "runtime/RotatorBehavior.h"
#include "runtime/ValidationBehaviors.h"

#include "core/Log.h"
#include "scene/BehaviorComponent.h"
#include "scene/Scene.h"
#include "scene/TransformComponent.h"

#include <algorithm>
#include <glm/gtc/quaternion.hpp>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {

bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

struct SharedLog { std::vector<std::string> calls; };

class RecordingBehavior final : public nexus::runtime::IRuntimeBehavior {
public:
    RecordingBehavior(
        std::shared_ptr<SharedLog> log, std::string label,
        bool remove_on_update = false)
        : log_(std::move(log)), label_(std::move(label)),
          remove_on_update_(remove_on_update) {}

    nexus::runtime::RuntimeBehaviorResult on_awake(
        nexus::runtime::RuntimeBehaviorContext&) override {
        log_->calls.push_back("awake:" + label_); return {};
    }
    nexus::runtime::RuntimeBehaviorResult on_enable(
        nexus::runtime::RuntimeBehaviorContext&) override {
        log_->calls.push_back("enable:" + label_); return {};
    }
    nexus::runtime::RuntimeBehaviorResult on_start(
        nexus::runtime::RuntimeBehaviorContext&) override {
        log_->calls.push_back("start:" + label_); return {};
    }
    nexus::runtime::RuntimeBehaviorResult on_update(
        nexus::runtime::RuntimeBehaviorContext& context) override {
        log_->calls.push_back("update:" + label_);
        if (remove_on_update_) {
            nexus::runtime::RuntimeMutationRequest request;
            request.kind = nexus::runtime::RuntimeMutationRequest::Kind::RemoveGameObject;
            request.target_id = context.game_object_id;
            context.submit_runtime_mutation(std::move(request));
            remove_on_update_ = false;
        }
        return {};
    }
    nexus::runtime::RuntimeBehaviorResult on_fixed_update(
        nexus::runtime::RuntimeBehaviorContext&) override {
        log_->calls.push_back("fixed:" + label_); return {};
    }
    nexus::runtime::RuntimeBehaviorResult on_late_update(
        nexus::runtime::RuntimeBehaviorContext&) override {
        log_->calls.push_back("late:" + label_); return {};
    }
    nexus::runtime::RuntimeBehaviorResult on_disable(
        nexus::runtime::RuntimeBehaviorContext&) override {
        log_->calls.push_back("disable:" + label_); return {};
    }
    nexus::runtime::RuntimeBehaviorResult on_destroy(
        nexus::runtime::RuntimeBehaviorContext&) override {
        log_->calls.push_back("destroy:" + label_); return {};
    }

private:
    std::shared_ptr<SharedLog> log_;
    std::string label_;
    bool remove_on_update_ = false;
};

struct MutationScenarioState {
    GameObjectId parent;
    GameObjectId ephemeral;
    int phase = 0;
    int destroyed = 0;
};

class MutationScenarioBehavior final : public nexus::runtime::IRuntimeBehavior {
public:
    explicit MutationScenarioBehavior(std::shared_ptr<MutationScenarioState> state)
        : state_(std::move(state)) {}
    nexus::runtime::RuntimeBehaviorResult on_update(
        nexus::runtime::RuntimeBehaviorContext& context) override {
        if (state_->phase++ == 0) {
            auto parent = context.create_runtime_game_object({"Runtime Parent"});
            auto ephemeral = context.create_runtime_game_object({"Ephemeral"});
            state_->parent = parent.game_object_id;
            state_->ephemeral = ephemeral.game_object_id;
            context.destroy_runtime_game_object(state_->ephemeral);
            return parent.result.success() && ephemeral.result.success()
                ? nexus::runtime::RuntimeBehaviorResult::ok()
                : nexus::runtime::RuntimeBehaviorResult::failed("create failed");
        }
        nexus::runtime::RuntimeGameObjectCreateRequest child;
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
    nexus::runtime::RuntimeBehaviorResult on_destroy(
        nexus::runtime::RuntimeBehaviorContext&) override {
        ++state_->destroyed;
        return {};
    }
private:
    std::shared_ptr<MutationScenarioState> state_;
};

class SceneMutationSink final : public nexus::runtime::IRuntimeMutation {
public:
    explicit SceneMutationSink(Scene& scene) : scene_(scene) {}
    nexus::runtime::RuntimeBehaviorResult apply(
        const nexus::runtime::RuntimeMutationRequest& request) override {
        applied.push_back(request.kind);
        applied_sequences.push_back(request.sequence);
        if (request.kind == nexus::runtime::RuntimeMutationRequest::Kind::RemoveGameObject)
            return scene_.destroy_runtime_game_object(request.target_id)
                ? nexus::runtime::RuntimeBehaviorResult::ok()
                : nexus::runtime::RuntimeBehaviorResult::failed("remove failed");
        if (request.kind == nexus::runtime::RuntimeMutationRequest::Kind::CreateGameObject) {
            const auto* transform = std::get_if<Transform>(&request.value);
            return transform && scene_.create_runtime_game_object(
                    request.target_id, request.name, request.parent_id,
                    *transform, request.active)
                ? nexus::runtime::RuntimeBehaviorResult::ok()
                : nexus::runtime::RuntimeBehaviorResult::failed("create failed");
        }
        if (request.kind == nexus::runtime::RuntimeMutationRequest::Kind::SetActive) {
            const auto* active = std::get_if<bool>(&request.value);
            return active && scene_.set_runtime_game_object_active(
                    request.target_id, *active)
                ? nexus::runtime::RuntimeBehaviorResult::ok()
                : nexus::runtime::RuntimeBehaviorResult::failed("active failed");
        }
        if ((request.kind == nexus::runtime::RuntimeMutationRequest::Kind::SetValue ||
             request.kind == nexus::runtime::RuntimeMutationRequest::Kind::SetTransform) &&
            request.component_type == ComponentType::Transform) {
            auto* object = scene_.game_object(request.target_id);
            auto* transform = object ? object->component<TransformComponent>() : nullptr;
            const auto* value = std::get_if<Transform>(&request.value);
            if (!transform || !value)
                return nexus::runtime::RuntimeBehaviorResult::failed("transform missing");
            if (!scene_.set_runtime_game_object_transform(
                    request.target_id, *value))
                return nexus::runtime::RuntimeBehaviorResult::failed(
                    "transform write failed");
        }
        return nexus::runtime::RuntimeBehaviorResult::ok();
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
    std::vector<nexus::runtime::RuntimeMutationRequest::Kind> applied;
    std::vector<std::uint64_t> applied_sequences;
private:
    Scene& scene_;
};

class TestInputProvider final : public nexus::runtime::IRuntimeInputProvider {
public:
    nexus::runtime::RuntimeInputSnapshot capture_runtime_input() override {
        snapshot.sequence = ++sequence;
        return snapshot;
    }
    nexus::runtime::RuntimeInputSnapshot snapshot;
    std::uint64_t sequence = 0;
};

struct ErrorIsolationState {
    int failing_updates = 0;
    int healthy_updates = 0;
};

class FailingUpdateBehavior final : public nexus::runtime::IRuntimeBehavior {
public:
    explicit FailingUpdateBehavior(std::shared_ptr<ErrorIsolationState> state)
        : state_(std::move(state)) {}
    nexus::runtime::RuntimeBehaviorResult on_update(
        nexus::runtime::RuntimeBehaviorContext&) override {
        ++state_->failing_updates;
        return nexus::runtime::RuntimeBehaviorResult::failed("expected failure");
    }
private:
    std::shared_ptr<ErrorIsolationState> state_;
};

class HealthyUpdateBehavior final : public nexus::runtime::IRuntimeBehavior {
public:
    explicit HealthyUpdateBehavior(std::shared_ptr<ErrorIsolationState> state)
        : state_(std::move(state)) {}
    nexus::runtime::RuntimeBehaviorResult on_update(
        nexus::runtime::RuntimeBehaviorContext&) override {
        ++state_->healthy_updates;
        return {};
    }
private:
    std::shared_ptr<ErrorIsolationState> state_;
};

nexus::runtime::RuntimeBehaviorDescriptor descriptor(
    std::string id, std::string label, std::int32_t order,
    std::shared_ptr<SharedLog> log, bool remove_on_update = false) {
    nexus::runtime::RuntimeBehaviorDescriptor result;
    result.stable_behavior_type_id = {std::move(id)};
    result.display_name = label;
    result.category = "Tests";
    result.execution_order = order;
    result.factory = [log = std::move(log), label = std::move(label),
                      remove_on_update](const nexus::scene::BehaviorComponent&) {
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
    object.add_component<nexus::scene::BehaviorComponent>(
        nexus::scene::BehaviorTypeId{type}, true,
        std::vector<nexus::scene::SerializedBehaviorProperty>{},
        component_order);
    return object;
}

} // namespace

int main() {
    using namespace nexus::runtime;
    Log::init(std::filesystem::temp_directory_path() /
        "nexus-runtime-behavior-world-logs", "RuntimeBehaviorWorldTests");
    bool passed = true;
    RuntimeFixedStepClock fixed_clock;
    passed &= require(fixed_clock.consume_frame(0.005f) == 0 &&
            fixed_clock.consume_frame(0.005f) == 0 &&
            fixed_clock.consume_frame(0.01f) == 1 &&
            fixed_clock.consume_step() == 1,
        "Runtime fixed-step accumulation or single-step rule is incorrect");
    fixed_clock.reset();
    passed &= require(fixed_clock.accumulator() == 0.0,
        "Runtime fixed-step clock did not reset between Play Sessions");
    Scene scene;
    scene.create_empty_scene();
    auto log = std::make_shared<SharedLog>();
    RuntimeBehaviorRegistry registry;
    registry.register_behavior(descriptor("behavior.a", "A", 10, log));
    registry.register_behavior(descriptor("behavior.b", "B", -10, log, true));
    auto failing_descriptor = descriptor(
        "behavior.factory-fail", "Fail", 0, log);
    failing_descriptor.factory = [](const nexus::scene::BehaviorComponent&) {
        return std::unique_ptr<IRuntimeBehavior>{};
    };
    registry.register_behavior(std::move(failing_descriptor));

    GameObject& a = add_behavior(scene, "object-a", "behavior.a");
    GameObject& b = add_behavior(scene, "object-b", "behavior.b");
    add_behavior(scene, "object-failed", "behavior.factory-fail");

    SceneMutationSink sink(scene);
    RuntimeBehaviorWorld world;
    const nexus::editor::PlaySessionGeneration play{7};
    const nexus::editor::RuntimeEpoch epoch{11};
    scene.begin_play_runtime(epoch.value(), play.value());
    std::vector<std::string> traces;
    auto initialized = world.initialize(scene, registry,
        {"project", {"scene"}, play, epoch}, sink,
        [&](std::string_view value) { traces.emplace_back(value); });
    passed &= require(initialized.success() && world.instance_count() == 2 &&
            initialized.failed_instances == 1 && !traces.empty(),
        "World candidate initialization did not isolate a failed instance");
    passed &= require(
        a.component<nexus::scene::BehaviorComponent>()->
                runtime_instance_generation() != 0 &&
        b.component<nexus::scene::BehaviorComponent>()->
                runtime_instance_generation() != 0,
        "Runtime Instance Generation was not established");
    passed &= require(log->calls == std::vector<std::string>{
            "awake:B", "enable:B", "awake:A", "enable:A"},
        "Initial lifecycle execution order was unstable");
    RuntimeMutationRequest expired_mutation;
    expired_mutation.kind = RuntimeMutationRequest::Kind::RemoveGameObject;
    expired_mutation.play_session_generation =
        nexus::editor::PlaySessionGeneration{6};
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
            nexus::editor::PlaySessionGeneration{8}, epoch, 0.016f).status ==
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
    positive.component<nexus::scene::BehaviorComponent>()->serialized_properties() = {
        {kRotatorAngularVelocityProperty, glm::vec3(0.0f, 90.0f, 0.0f)},
        {kRotatorUseLocalSpaceProperty, true}};
    GameObject& negative = add_behavior(
        rotator_scene, "rotator-negative", kRotatorBehaviorTypeId);
    negative.component<nexus::scene::BehaviorComponent>()->serialized_properties() = {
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
    mover.component<nexus::scene::BehaviorComponent>()->serialized_properties() = {
        {kMoverMoveSpeedProperty, 2.0f},
        {kMoverDirectionProperty, glm::vec3(0.0f, 0.0f, 1.0f)},
        {kMoverLocalSpaceProperty, false},
        {kMoverUseInputAxisProperty, true}};
    GameObject& spawner = add_behavior(
        validation_scene, "spawner", kSpawnerBehaviorTypeId);
    spawner.component<nexus::scene::BehaviorComponent>()->serialized_properties() = {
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
    input.snapshot = {false, {1.0f, 0.0f}, 0};
    passed &= require(tick_validation(0.25f) &&
            std::abs(mover.component<TransformComponent>()->
                local_transform().position.x) < 0.0001f,
        "Unfocused Game View supplied Runtime movement input");
    input.snapshot = {true, {1.0f, 0.0f}, 0};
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
    mutation_descriptor.factory = [mutation_state](const nexus::scene::BehaviorComponent&) {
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

    scene.cleanup();
    rotator_scene.cleanup();
    mutation_scene.cleanup();
    validation_scene.cleanup();
    error_scene.cleanup();
    Log::shutdown();
    return passed ? 0 : 1;
}

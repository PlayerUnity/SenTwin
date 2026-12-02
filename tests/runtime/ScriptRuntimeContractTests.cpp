#include "runtime/ScriptRuntime.h"

#include <iostream>
#include <vector>

namespace {
bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

class Mutation final : public sentwin::runtime::IRuntimeMutation {
public:
    sentwin::runtime::RuntimeBehaviorResult apply(
        const sentwin::runtime::RuntimeMutationRequest&) override { return {}; }
};

class FakeFactory final : public sentwin::runtime::IScriptBehaviorFactory {
public:
    sentwin::runtime::ScriptInstanceResult create_instance(
        const sentwin::scene::ScriptComponent&, std::uint64_t generation,
        sentwin::runtime::RuntimeBehaviorContext&) override {
        return {sentwin::runtime::ScriptResultStatus::Success, {42, generation}, {}};
    }
    sentwin::runtime::RuntimeBehaviorResult invoke(
        sentwin::runtime::ScriptInstanceHandle,
        sentwin::runtime::ScriptLifecycleCallback callback,
        sentwin::runtime::RuntimeBehaviorContext&) override {
        calls.push_back(callback);
        return {};
    }
    void release_instance(sentwin::runtime::ScriptInstanceHandle) noexcept override {
        ++released;
    }
    std::vector<sentwin::runtime::ScriptLifecycleCallback> calls;
    int released = 0;
};

class FakeModule final : public sentwin::runtime::IScriptModule {
public:
    FakeModule(std::shared_ptr<FakeFactory> factory, std::uint64_t generation)
        : factory_(std::move(factory)), generation_(generation) {}
    const std::string& asset_uuid() const noexcept override { return asset_; }
    const std::string& type_id() const noexcept override { return type_; }
    std::uint64_t generation() const noexcept override { return generation_; }
    std::shared_ptr<sentwin::runtime::IScriptBehaviorFactory>
        behavior_factory() const override { return factory_; }
    void set_generation(std::uint64_t value) { generation_ = value; }
private:
    std::string asset_ = "script-uuid";
    std::string type_ = "game.Player";
    std::shared_ptr<FakeFactory> factory_;
    std::uint64_t generation_ = 0;
};

class FakeRuntime final : public sentwin::runtime::IScriptRuntime {
public:
    sentwin::runtime::ScriptCompileResult compile(
        const std::string&, std::uint64_t generation) override {
        return {sentwin::runtime::ScriptResultStatus::Unsupported, generation,
            "Fake runtime has no compiler"};
    }
    sentwin::runtime::ScriptLoadResult load(
        const std::string&, const std::string&,
        std::uint64_t generation) override {
        if (fail_load) return {sentwin::runtime::ScriptResultStatus::LoadFailed,
            generation, {}, "expected load failure"};
        return {sentwin::runtime::ScriptResultStatus::Success,
            generation, module, {}};
    }
    bool fail_load = false;
    std::shared_ptr<FakeModule> module;
};
}

int main() {
    using namespace sentwin::runtime;
    bool passed = true;
    auto factory = std::make_shared<FakeFactory>();
    auto module = std::make_shared<FakeModule>(factory, 7);
    FakeRuntime runtime;
    runtime.module = module;
    passed &= require(runtime.compile("script-uuid", 7).status ==
            ScriptResultStatus::Unsupported,
        "Language-neutral runtime unexpectedly implemented a compiler");
    runtime.fail_load = true;
    passed &= require(!runtime.load("script-uuid", "game.Player", 7).success(),
        "Script load failure was not preserved");
    runtime.fail_load = false;
    auto loaded = runtime.load("script-uuid", "game.Player", 7);
    passed &= require(loaded.success(), "Fake Script module did not load");

    sentwin::scene::ScriptComponent status_component(
        "script-uuid", "game.Player");
    apply_script_load_result(status_component,
        {ScriptResultStatus::LoadFailed, 7, {}, "load failed"}, 7);
    passed &= require(status_component.runtime_state() ==
            sentwin::scene::ScriptRuntimeState::Failed &&
            status_component.runtime_diagnostic() == "load failed",
        "Script load failure did not produce Failed Script state");
    apply_script_load_result(status_component,
        {ScriptResultStatus::AssetMissing, 8, {}, "asset missing"}, 8);
    passed &= require(status_component.runtime_state() ==
            sentwin::scene::ScriptRuntimeState::Missing,
        "Missing Script Asset did not preserve a Missing state");
    apply_script_load_result(status_component, loaded, 9);
    passed &= require(status_component.runtime_state() ==
            sentwin::scene::ScriptRuntimeState::Expired,
        "Stale Script load result was not rejected by request generation");
    apply_script_load_result(status_component, loaded, 7);
    passed &= require(status_component.runtime_state() ==
            sentwin::scene::ScriptRuntimeState::Ready,
        "Current Script load result did not produce Ready state");

    sentwin::scene::ScriptComponent component(
        "script-uuid", "game.Player", true,
        {{"speed", 2.0f}});
    std::string diagnostic;
    auto behavior = create_script_behavior_adapter(
        loaded.module, std::move(component), 7, &diagnostic);
    Mutation mutation;
    RuntimeBehaviorContext context{
        "project", {"scene"}, sentwin::runtime::PlaySessionGeneration{3},
        sentwin::runtime::RuntimeEpoch{4}, GameObjectId::generate(),
        0.016f, 0.02f, {}, &mutation};
    RuntimeBehaviorLifecycle lifecycle(*behavior);
    sentwin::physics::PhysicsContactEvent contact;
    contact.scope = {context.project_uuid, context.scene_identity,
        context.play_session_generation, context.runtime_epoch};
    contact.physics_generation = {5};
    contact.game_object_a = context.game_object_id;
    contact.game_object_b = GameObjectId::generate();
    contact.collider_a = {1}; contact.collider_b = {2};
    passed &= require(lifecycle.synchronize_enabled(context, true, true).success() &&
            lifecycle.fixed_update(context).success() &&
            lifecycle.update(context).success() &&
            lifecycle.late_update(context).success() &&
            lifecycle.physics_event(context, contact).success() &&
            lifecycle.destroy(context).success(),
        "Script lifecycle adapter mapping failed");
    passed &= require(factory->calls == std::vector<ScriptLifecycleCallback>{
            ScriptLifecycleCallback::Awake, ScriptLifecycleCallback::Enable,
            ScriptLifecycleCallback::Start, ScriptLifecycleCallback::FixedUpdate,
            ScriptLifecycleCallback::Update, ScriptLifecycleCallback::LateUpdate,
            ScriptLifecycleCallback::CollisionEnter,
            ScriptLifecycleCallback::Disable, ScriptLifecycleCallback::Destroy} &&
            factory->released == 1,
        "Script callbacks were not mapped in Runtime Behavior order");

    auto expired_factory = std::make_shared<FakeFactory>();
    auto expired_module = std::make_shared<FakeModule>(expired_factory, 8);
    sentwin::scene::ScriptComponent expired_component(
        "script-uuid", "game.Player");
    auto expired = create_script_behavior_adapter(
        expired_module, std::move(expired_component), 7);
    RuntimeBehaviorLifecycle expired_lifecycle(*expired);
    passed &= require(expired_lifecycle.synchronize_enabled(
            context, true, true).status == RuntimeBehaviorStatus::AsyncResultExpired &&
            expired_factory->calls.empty(),
        "Expired Script module generation reached a Runtime instance");

    sentwin::scene::ScriptComponent cloned_source(
        "script-uuid", "game.Player", false, {{"name", std::string("Player")}});
    auto clone = cloned_source.clone();
    const auto* cloned = dynamic_cast<const sentwin::scene::ScriptComponent*>(clone.get());
    passed &= require(cloned && cloned->script_asset_uuid() == "script-uuid" &&
            cloned->script_type_id() == "game.Player" && !cloned->enabled() &&
            cloned->runtime_state() == sentwin::scene::ScriptRuntimeState::Unloaded,
        "ScriptComponent persistent identity clone leaked Runtime state");
    return passed ? 0 : 1;
}

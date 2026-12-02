#include "runtime/RuntimeBehavior.h"

#include <iostream>
#include <algorithm>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

struct Mutation final : sentwin::runtime::IRuntimeMutation {
    sentwin::runtime::RuntimeBehaviorResult apply(
        const sentwin::runtime::RuntimeMutationRequest&) override { return {}; }
};

struct RecordingBehavior final : sentwin::runtime::IRuntimeBehavior {
    std::vector<std::string> calls;
    bool fail_update = false;
    sentwin::runtime::RuntimeBehaviorResult on_awake(
        sentwin::runtime::RuntimeBehaviorContext&) override { calls.push_back("awake"); return {}; }
    sentwin::runtime::RuntimeBehaviorResult on_enable(
        sentwin::runtime::RuntimeBehaviorContext&) override { calls.push_back("enable"); return {}; }
    sentwin::runtime::RuntimeBehaviorResult on_start(
        sentwin::runtime::RuntimeBehaviorContext&) override { calls.push_back("start"); return {}; }
    sentwin::runtime::RuntimeBehaviorResult on_fixed_update(
        sentwin::runtime::RuntimeBehaviorContext&) override { calls.push_back("fixed"); return {}; }
    sentwin::runtime::RuntimeBehaviorResult on_update(
        sentwin::runtime::RuntimeBehaviorContext&) override {
        calls.push_back("update");
        if (fail_update) throw std::runtime_error("isolated failure");
        return {};
    }
    sentwin::runtime::RuntimeBehaviorResult on_late_update(
        sentwin::runtime::RuntimeBehaviorContext&) override { calls.push_back("late"); return {}; }
    sentwin::runtime::RuntimeBehaviorResult on_disable(
        sentwin::runtime::RuntimeBehaviorContext&) override { calls.push_back("disable"); return {}; }
    sentwin::runtime::RuntimeBehaviorResult on_destroy(
        sentwin::runtime::RuntimeBehaviorContext&) override { calls.push_back("destroy"); return {}; }
};
}

int main() {
    using namespace sentwin::runtime;
    bool passed = true;
    Mutation mutation;
    RuntimeBehaviorContext context{
        "project", {"scene"}, sentwin::runtime::PlaySessionGeneration{2},
        sentwin::runtime::RuntimeEpoch{3}, GameObjectId::generate(),
        1.0f / 60.0f, 1.0f / 50.0f, {}, &mutation};

    RecordingBehavior behavior;
    RuntimeBehaviorLifecycle lifecycle(behavior);
    passed &= require(lifecycle.synchronize_enabled(context, true, true).success(),
        "Enable failed");
    passed &= require(lifecycle.synchronize_enabled(context, true, true).status ==
            RuntimeBehaviorStatus::NoChange,
        "Repeated enable was not protected");
    passed &= require(lifecycle.fixed_update(context).success() &&
            lifecycle.update(context).success() && lifecycle.late_update(context).success(),
        "Enabled ticks failed");
    passed &= require(behavior.calls == std::vector<std::string>{
            "awake", "enable", "start", "fixed", "update", "late"},
        "Lifecycle order is incorrect");
    passed &= require(lifecycle.synchronize_enabled(context, false, true).success() &&
            lifecycle.update(context).status == RuntimeBehaviorStatus::NoChange &&
            lifecycle.synchronize_enabled(context, false, true).status ==
                RuntimeBehaviorStatus::NoChange,
        "Disabled Behavior executed or repeated OnDisable");
    passed &= require(lifecycle.synchronize_enabled(context, true, false).status ==
            RuntimeBehaviorStatus::NoChange,
        "Behavior Enabled=false was not respected");
    passed &= require(lifecycle.synchronize_enabled(context, true, true).success() &&
            lifecycle.update(context).success(),
        "Re-enable failed");
    passed &= require(lifecycle.destroy(context).success() &&
            lifecycle.destroy(context).status == RuntimeBehaviorStatus::NoChange,
        "Destroy was not exactly once");
    passed &= require(lifecycle.state().awake_called && lifecycle.state().start_called &&
            lifecycle.state().destroy_called && !lifecycle.state().enabled,
        "Final lifecycle state is invalid");
    passed &= require(std::count(behavior.calls.begin(), behavior.calls.end(), "awake") == 1 &&
            std::count(behavior.calls.begin(), behavior.calls.end(), "start") == 1 &&
            std::count(behavior.calls.begin(), behavior.calls.end(), "destroy") == 1 &&
            std::count(behavior.calls.begin(), behavior.calls.end(), "disable") == 2,
        "Exactly-once or transition callback protection failed");

    RecordingBehavior failing;
    failing.fail_update = true;
    RecordingBehavior healthy;
    RuntimeBehaviorLifecycle failing_lifecycle(failing);
    RuntimeBehaviorLifecycle healthy_lifecycle(healthy);
    failing_lifecycle.synchronize_enabled(context, true, true);
    healthy_lifecycle.synchronize_enabled(context, true, true);
    const auto failed = failing_lifecycle.update(context);
    const auto healthy_result = healthy_lifecycle.update(context);
    passed &= require(failed.status == RuntimeBehaviorStatus::CallbackFailed &&
            healthy_result.success() && healthy.calls.back() == "update",
        "One callback failure interrupted another Behavior");

    RuntimeBehaviorContext invalid = context;
    invalid.runtime_mutation = nullptr;
    RecordingBehavior invalid_behavior;
    RuntimeBehaviorLifecycle invalid_lifecycle(invalid_behavior);
    passed &= require(invalid_lifecycle.synchronize_enabled(invalid, true, true).status ==
            RuntimeBehaviorStatus::InvalidContext,
        "Invalid callback context was accepted");
    passed &= require(!invalid_lifecycle.state().awake_called &&
            !invalid_lifecycle.state().enabled,
        "Invalid context mutated lifecycle state");
    return passed ? 0 : 1;
}

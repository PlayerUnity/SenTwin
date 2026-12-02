#include "RuntimeBehavior.h"

#include <exception>

namespace sentwin::runtime {

RuntimeBehaviorResult RuntimeBehaviorLifecycle::invoke(
    Callback callback, RuntimeBehaviorContext& context,
    const char* callback_name) noexcept {
    if (!context.valid())
        return RuntimeBehaviorResult::failed(
            std::string(callback_name) + ": invalid RuntimeBehaviorContext",
            RuntimeBehaviorStatus::InvalidContext);
    try {
        return (behavior_.*callback)(context);
    } catch (const std::exception& error) {
        return RuntimeBehaviorResult::failed(
            std::string(callback_name) + ": " + error.what());
    } catch (...) {
        return RuntimeBehaviorResult::failed(
            std::string(callback_name) + ": unknown exception");
    }
}

RuntimeBehaviorResult RuntimeBehaviorLifecycle::synchronize_enabled(
    RuntimeBehaviorContext& context,
    bool game_object_active,
    bool behavior_enabled) noexcept {
    if (!context.valid())
        return RuntimeBehaviorResult::failed(
            "synchronize_enabled: invalid RuntimeBehaviorContext",
            RuntimeBehaviorStatus::InvalidContext);
    if (state_.destroy_called)
        return RuntimeBehaviorResult::failed(
            "Behavior is already destroyed", RuntimeBehaviorStatus::Destroyed);
    if (!state_.awake_called) {
        state_.awake_called = true;
        const auto awakened = invoke(
            &IRuntimeBehavior::on_awake, context, "on_awake");
        if (!awakened.success()) return awakened;
    }
    const bool should_enable = game_object_active && behavior_enabled;
    if (should_enable == state_.enabled)
        return RuntimeBehaviorResult::no_change();
    if (should_enable) {
        state_.enabled = true;
        return invoke(&IRuntimeBehavior::on_enable, context, "on_enable");
    }
    state_.enabled = false;
    return invoke(&IRuntimeBehavior::on_disable, context, "on_disable");
}

RuntimeBehaviorResult RuntimeBehaviorLifecycle::ensure_started(
    RuntimeBehaviorContext& context) noexcept {
    if (state_.start_called) return RuntimeBehaviorResult::no_change();
    state_.start_called = true;
    return invoke(&IRuntimeBehavior::on_start, context, "on_start");
}

#define SENTWIN_BEHAVIOR_TICK(method) \
    if (!context.valid()) return RuntimeBehaviorResult::failed( \
        #method ": invalid RuntimeBehaviorContext", \
        RuntimeBehaviorStatus::InvalidContext); \
    if (state_.destroy_called) return RuntimeBehaviorResult::failed( \
        "Behavior is already destroyed", RuntimeBehaviorStatus::Destroyed); \
    if (!state_.enabled) return RuntimeBehaviorResult::no_change(); \
    { const auto started = ensure_started(context); \
      if (!started.success()) return started; } \
    return invoke(&IRuntimeBehavior::method, context, #method)

RuntimeBehaviorResult RuntimeBehaviorLifecycle::fixed_update(
    RuntimeBehaviorContext& context) noexcept { SENTWIN_BEHAVIOR_TICK(on_fixed_update); }
RuntimeBehaviorResult RuntimeBehaviorLifecycle::update(
    RuntimeBehaviorContext& context) noexcept { SENTWIN_BEHAVIOR_TICK(on_update); }
RuntimeBehaviorResult RuntimeBehaviorLifecycle::late_update(
    RuntimeBehaviorContext& context) noexcept { SENTWIN_BEHAVIOR_TICK(on_late_update); }

RuntimeBehaviorResult RuntimeBehaviorLifecycle::physics_event(
    RuntimeBehaviorContext& context,
    const sentwin::physics::PhysicsContactEvent& event) noexcept {
    if (!context.valid()) return RuntimeBehaviorResult::failed(
        "physics_event: invalid RuntimeBehaviorContext",
        RuntimeBehaviorStatus::InvalidContext);
    if (state_.destroy_called) return RuntimeBehaviorResult::failed(
        "Behavior is already destroyed", RuntimeBehaviorStatus::Destroyed);
    if (!state_.enabled) return RuntimeBehaviorResult::no_change();
    const auto started = ensure_started(context);
    if (!started.success()) return started;
    try {
        using Type = sentwin::physics::PhysicsContactEventType;
        switch (event.type) {
        case Type::CollisionEnter: return behavior_.on_collision_enter(context, event);
        case Type::CollisionStay: return behavior_.on_collision_stay(context, event);
        case Type::CollisionExit: return behavior_.on_collision_exit(context, event);
        case Type::TriggerEnter: return behavior_.on_trigger_enter(context, event);
        case Type::TriggerStay: return behavior_.on_trigger_stay(context, event);
        case Type::TriggerExit: return behavior_.on_trigger_exit(context, event);
        }
    } catch (const std::exception& error) {
        return RuntimeBehaviorResult::failed(error.what());
    } catch (...) {
        return RuntimeBehaviorResult::failed("Unknown physics callback exception");
    }
    return RuntimeBehaviorResult::failed("Unknown physics event type");
}

RuntimeBehaviorResult RuntimeBehaviorLifecycle::ui_pointer_event(
    RuntimeBehaviorContext& context,
    const ui::UIPointerEvent& event) noexcept {
    if (!context.valid()) return RuntimeBehaviorResult::failed(
        "ui_pointer_event: invalid RuntimeBehaviorContext",
        RuntimeBehaviorStatus::InvalidContext);
    if (state_.destroy_called) return RuntimeBehaviorResult::failed(
        "Behavior is already destroyed", RuntimeBehaviorStatus::Destroyed);
    if (!state_.enabled) return RuntimeBehaviorResult::no_change();
    const auto started = ensure_started(context);
    if (!started.success()) return started;
    try {
        return behavior_.on_ui_pointer_event(context, event);
    } catch (const std::exception& error) {
        return RuntimeBehaviorResult::failed(error.what());
    } catch (...) {
        return RuntimeBehaviorResult::failed("Unknown UI pointer callback exception");
    }
}

#undef SENTWIN_BEHAVIOR_TICK

RuntimeBehaviorResult RuntimeBehaviorLifecycle::destroy(
    RuntimeBehaviorContext& context) noexcept {
    if (!context.valid())
        return RuntimeBehaviorResult::failed(
            "destroy: invalid RuntimeBehaviorContext",
            RuntimeBehaviorStatus::InvalidContext);
    if (state_.destroy_called) return RuntimeBehaviorResult::no_change();
    RuntimeBehaviorResult disabled;
    if (state_.enabled) {
        state_.enabled = false;
        disabled = invoke(&IRuntimeBehavior::on_disable, context, "on_disable");
    }
    state_.destroy_called = true;
    const auto destroyed = invoke(
        &IRuntimeBehavior::on_destroy, context, "on_destroy");
    return disabled.success() ? destroyed : disabled;
}

} // namespace sentwin::runtime

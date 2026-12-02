#include "RuntimeUIKeyboardEventSystem.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace sentwin::runtime::ui {
namespace {

std::uint64_t action_hash(const sentwin::input::InputActionAsset& asset,
    std::string_view action_name) noexcept {
    for (const auto& map : asset.maps) {
        if (map.name != "UI") continue;
        for (const auto& action : map.actions)
            if (action.name == action_name && !action.uuid.empty())
                return sentwin::input::stable_input_identifier_hash(action.uuid);
    }
    return 0;
}

std::uint32_t runtime_index(
    std::span<const sentwin::input::InputActionRuntime::SnapshotActionDescriptor> descriptors,
    std::uint64_t hash) noexcept {
    for (const auto& descriptor : descriptors)
        if (descriptor.action_uuid_hash == hash)
            return descriptor.runtime_index;
    return UINT32_MAX;
}

int navigation_direction(const sentwin::input::InputActionStateSnapshot* action) noexcept {
    if (!action || action->runtime_state == sentwin::input::InputActionRuntimeState::Disabled ||
        action->value_type != sentwin::input::InputValueType::Axis2D ||
        !std::isfinite(action->value_x) || !std::isfinite(action->value_y))
        return 0;
    const float x = action->value_x;
    const float y = action->value_y;
    if (std::abs(x) < 0.5f && std::abs(y) < 0.5f) return 0;
    return std::abs(x) > std::abs(y) ? (x > 0.0f ? 1 : -1)
        : (y < 0.0f ? 1 : -1);
}

} // namespace

void RuntimeUIKeyboardEventSystem::configure(
    const sentwin::input::InputActionRuntime& actions,
    std::uint64_t asset_generation) noexcept {
    reset();
    asset_generation_ = asset_generation;
    navigate_hash_ = action_hash(actions.asset(), "Navigate");
    submit_hash_ = action_hash(actions.asset(), "Submit");
    const auto descriptors = std::span(actions.snapshot_descriptors());
    navigate_index_ = runtime_index(descriptors, navigate_hash_);
    submit_index_ = runtime_index(descriptors, submit_hash_);
}

const sentwin::input::InputActionStateSnapshot*
RuntimeUIKeyboardEventSystem::action_state(
    const sentwin::input::InputActionSnapshot& snapshot,
    std::uint32_t index, std::uint64_t hash) const noexcept {
    if (hash == 0 || index == UINT32_MAX || index >= snapshot.actions.size())
        return nullptr;
    const auto& action = snapshot.actions[index];
    return action.runtime_index == index && action.action_uuid_hash == hash
        ? &action : nullptr;
}

UIKeyboardFrameResult RuntimeUIKeyboardEventSystem::evaluate(
    const UIPointerScope& scope,
    std::span<const UIKeyboardCandidate> candidates,
    const sentwin::input::InputActionSnapshot& snapshot,
    bool game_view_keyboard_allowed) noexcept {
    UIKeyboardFrameResult result;
    if (!has_scope_ || scope_ != scope) {
        reset();
        scope_ = scope;
        has_scope_ = true;
    }
    if (!game_view_keyboard_allowed || scope.play_session_generation == 0 ||
        snapshot.action_asset_generation != asset_generation_ ||
        !snapshot.valid_for(scope.project_uuid, scope.play_session_generation,
            scope.input_generation)) {
        selected_ = {};
        pressed_ = {};
        last_navigation_direction_ = 0;
        return result;
    }
    if (last_frame_sequence_ == snapshot.frame_sequence)
        return {selected_, pressed_};
    last_frame_sequence_ = snapshot.frame_sequence;
    if (candidates.empty()) {
        selected_ = {};
        pressed_ = {};
        last_navigation_direction_ = 0;
        return result;
    }
    const auto find_candidate = [&](GameObjectId id) {
        return std::find_if(candidates.begin(), candidates.end(),
            [&](const UIKeyboardCandidate& candidate) {
                return candidate.button_id == id;
            });
    };
    if (find_candidate(selected_) == candidates.end()) selected_ = candidates.front().button_id;
    if (find_candidate(pressed_) == candidates.end()) pressed_ = {};

    const auto* navigate = action_state(snapshot, navigate_index_, navigate_hash_);
    const auto* submit = action_state(snapshot, submit_index_, submit_hash_);
    if ((!navigate || navigate->runtime_state == sentwin::input::InputActionRuntimeState::Disabled) &&
        (!submit || submit->runtime_state == sentwin::input::InputActionRuntimeState::Disabled)) {
        selected_ = {};
        pressed_ = {};
        last_navigation_direction_ = 0;
        actions_were_unavailable_ = true;
        return result;
    }
    if (actions_were_unavailable_) {
        ignore_submit_until_released_ = submit && submit->pressed();
        actions_were_unavailable_ = false;
    }
    const int direction = navigation_direction(navigate);
    result.consume_navigate = direction != 0 && selected_.valid();
    if (direction != 0 && direction != last_navigation_direction_) {
        const auto current = find_candidate(selected_);
        const auto index = static_cast<std::size_t>(current - candidates.begin());
        const auto size = candidates.size();
        selected_ = candidates[(index + size + direction) % size].button_id;
        pressed_ = {};
    }
    last_navigation_direction_ = direction;

    if (submit && submit->value_type == sentwin::input::InputValueType::Button &&
        submit->runtime_state != sentwin::input::InputActionRuntimeState::Disabled) {
        if (!submit->pressed()) ignore_submit_until_released_ = false;
        if (submit->pressed_this_frame() && !ignore_submit_until_released_) {
            pressed_ = selected_;
            result.clicked = selected_; // One confirmation per Pressed edge.
            result.click_pixel = find_candidate(selected_)->center;
        } else if (!submit->pressed()) {
            pressed_ = {};
        }
        result.consume_submit = selected_.valid() && submit->pressed();
    } else {
        pressed_ = {};
    }
    result.selected = selected_;
    result.pressed = pressed_;
    return result;
}

void RuntimeUIKeyboardEventSystem::reset() noexcept {
    scope_ = {};
    selected_ = {};
    pressed_ = {};
    last_frame_sequence_ = 0;
    last_navigation_direction_ = 0;
    has_scope_ = false;
    actions_were_unavailable_ = false;
    ignore_submit_until_released_ = false;
}

} // namespace sentwin::runtime::ui

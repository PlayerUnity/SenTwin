#include "InputActionSnapshot.h"

namespace sentwin::input {
namespace {

constexpr std::uint8_t flag(InputActionSnapshotFlag value) noexcept {
    return static_cast<std::uint8_t>(value);
}

} // namespace

bool InputActionStateSnapshot::pressed() const noexcept {
    return (flags & flag(InputActionSnapshotFlag::Pressed)) != 0;
}

bool InputActionStateSnapshot::pressed_this_frame() const noexcept {
    return (flags & flag(InputActionSnapshotFlag::PressedThisFrame)) != 0;
}

bool InputActionStateSnapshot::released_this_frame() const noexcept {
    return (flags & flag(InputActionSnapshotFlag::ReleasedThisFrame)) != 0;
}

std::uint64_t stable_input_identifier_hash(std::string_view utf8) noexcept {
    std::uint64_t hash = 14695981039346656037ull;
    for (const unsigned char byte : utf8) {
        hash ^= byte;
        hash *= 1099511628211ull;
    }
    return hash == 0 ? 1 : hash;
}

const InputActionStateSnapshot* InputActionSnapshot::find_by_uuid(
    std::string_view action_uuid) const noexcept {
    const auto hash = stable_input_identifier_hash(action_uuid);
    for (const auto& action : actions)
        if (action.action_uuid_hash == hash) return &action;
    return nullptr;
}

const InputActionStateSnapshot* InputActionSnapshot::find_by_name(
    std::string_view qualified_name) const noexcept {
    const auto hash = stable_input_identifier_hash(qualified_name);
    for (const auto& action : actions)
        if (action.action_name_hash == hash) return &action;
    return nullptr;
}

bool InputActionSnapshot::valid_for(
    std::string_view expected_project_uuid,
    std::uint64_t expected_play_session,
    std::uint64_t expected_input_generation) const noexcept {
    return !project_uuid.empty() && project_uuid == expected_project_uuid &&
        play_session_generation != 0 &&
        play_session_generation == expected_play_session &&
        input_generation != 0 &&
        (expected_input_generation == 0 ||
         input_generation == expected_input_generation);
}

InputActionSnapshot build_input_action_snapshot(
    std::string project_uuid,
    std::uint64_t play_session_generation,
    std::uint64_t input_generation,
    std::uint64_t frame_sequence,
    std::uint64_t action_asset_generation,
    const InputActionRuntime& runtime,
    bool game_view_focused) {
    InputActionSnapshot snapshot;
    build_input_action_snapshot_into(snapshot, project_uuid,
        play_session_generation, input_generation, frame_sequence,
        action_asset_generation, runtime, game_view_focused);
    return snapshot;
}

void build_input_action_snapshot_into(
    InputActionSnapshot& snapshot,
    std::string_view project_uuid,
    std::uint64_t play_session_generation,
    std::uint64_t input_generation,
    std::uint64_t frame_sequence,
    std::uint64_t action_asset_generation,
    const InputActionRuntime& runtime,
    bool game_view_focused) {
    snapshot.project_uuid.assign(project_uuid);
    snapshot.play_session_generation = play_session_generation;
    snapshot.input_generation = input_generation;
    snapshot.frame_sequence = frame_sequence;
    snapshot.action_asset_generation = action_asset_generation;
    snapshot.game_view_focused = game_view_focused;
    snapshot.sequence = frame_sequence;
    snapshot.source_frame_sequence = frame_sequence;
    snapshot.pointer_screen_valid = false;
    snapshot.pointer_screen_position = snapshot.pointer_screen_extent = {};

    const auto& descriptors = runtime.snapshot_descriptors();
    snapshot.actions.clear();
    snapshot.actions.resize(descriptors.size());
    for (std::size_t index = 0; index < descriptors.size(); ++index) {
            const auto& descriptor = descriptors[index];
            InputActionStateSnapshot state;
            state.runtime_index = descriptor.runtime_index;
            state.value_type = descriptor.value_type;
            state.action_uuid_hash = descriptor.action_uuid_hash;
            state.action_name_hash = descriptor.qualified_name_hash;
            if (const auto* value = runtime.value_at(index)) {
                state.runtime_state = value->state;
                state.value_x = descriptor.value_type == InputValueType::Axis2D
                    ? value->axis2d.x : value->axis1d;
                state.value_y = descriptor.value_type == InputValueType::Axis2D
                    ? value->axis2d.y : 0.0f;
                const bool pressed = value->phase == InputButtonPhase::Pressed ||
                    value->phase == InputButtonPhase::Held;
                if (pressed) state.flags |= flag(InputActionSnapshotFlag::Pressed);
                if (value->pressed_this_frame)
                    state.flags |= flag(InputActionSnapshotFlag::PressedThisFrame);
                if (value->released_this_frame)
                    state.flags |= flag(InputActionSnapshotFlag::ReleasedThisFrame);
            }
            snapshot.actions[index] = state;
    }

    if (const auto* move = snapshot.find_by_name("Gameplay/Move"))
        snapshot.move_axis = {move->value_x, move->value_y};
}

} // namespace sentwin::input

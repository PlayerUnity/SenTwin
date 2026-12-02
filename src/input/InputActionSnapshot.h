#pragma once

#include "InputActionRuntime.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace sentwin::input {

enum class InputActionSnapshotFlag : std::uint8_t {
    Pressed = 1u << 0,
    PressedThisFrame = 1u << 1,
    ReleasedThisFrame = 1u << 2,
};

struct InputActionStateSnapshot {
    std::uint32_t runtime_index = 0;
    InputValueType value_type = InputValueType::Button;
    InputActionRuntimeState runtime_state = InputActionRuntimeState::Waiting;
    std::uint8_t flags = 0;
    std::uint8_t reserved = 0;
    std::uint64_t action_uuid_hash = 0;
    std::uint64_t action_name_hash = 0;
    float value_x = 0.0f;
    float value_y = 0.0f;

    [[nodiscard]] bool pressed() const noexcept;
    [[nodiscard]] bool pressed_this_frame() const noexcept;
    [[nodiscard]] bool released_this_frame() const noexcept;
};

// Immutable after publication. Strings and vectors remain native-only; the
// Managed bridge exposes a callback-scoped POD array view instead.
struct InputActionSnapshot {
    std::string project_uuid;
    std::uint64_t play_session_generation = 0;
    std::uint64_t input_generation = 0;
    std::uint64_t frame_sequence = 0;
    std::uint64_t action_asset_generation = 0;
    std::vector<InputActionStateSnapshot> actions;

    // Deprecated compatibility fields. Remove after MoverBehavior and user
    // scripts have migrated to Gameplay/Move.
    bool game_view_focused = false;
    InputVector2 move_axis{};
    std::uint64_t sequence = 0;
    std::uint64_t source_frame_sequence = 0;
    // Derived once from the existing routed pointer; not another input source.
    InputVector2 pointer_screen_position{}, pointer_screen_extent{};
    bool pointer_screen_valid = false;

    [[nodiscard]] const InputActionStateSnapshot* find_by_uuid(
        std::string_view action_uuid) const noexcept;
    [[nodiscard]] const InputActionStateSnapshot* find_by_name(
        std::string_view qualified_name) const noexcept;
    [[nodiscard]] bool valid_for(
        std::string_view expected_project_uuid,
        std::uint64_t expected_play_session,
        std::uint64_t expected_input_generation = 0) const noexcept;
};

[[nodiscard]] std::uint64_t stable_input_identifier_hash(
    std::string_view utf8) noexcept;

[[nodiscard]] InputActionSnapshot build_input_action_snapshot(
    std::string project_uuid,
    std::uint64_t play_session_generation,
    std::uint64_t input_generation,
    std::uint64_t frame_sequence,
    std::uint64_t action_asset_generation,
    const InputActionRuntime& runtime,
    bool game_view_focused = true);

void build_input_action_snapshot_into(
    InputActionSnapshot& snapshot,
    std::string_view project_uuid,
    std::uint64_t play_session_generation,
    std::uint64_t input_generation,
    std::uint64_t frame_sequence,
    std::uint64_t action_asset_generation,
    const InputActionRuntime& runtime,
    bool game_view_focused = true);

} // namespace sentwin::input

#include "SceneRevisionState.h"

namespace sentwin::editor {

void SceneRevisionState::initialize_clean() noexcept {
    current_state_id_ = saved_state_id_ = 1;
    next_state_id_ = 2;
    mutation_generation_ = 0;
}

SceneRevisionState::StateId SceneRevisionState::allocate_state() noexcept {
    StateId result = next_state_id_++;
    if (result == 0) result = next_state_id_++;
    return result;
}

SceneRevisionState::StateId SceneRevisionState::record_command_mutation() noexcept {
    current_state_id_ = allocate_state();
    ++mutation_generation_;
    return current_state_id_;
}

SceneRevisionState::StateId SceneRevisionState::record_external_mutation() noexcept {
    return record_command_mutation();
}

void SceneRevisionState::restore_state(StateId state_id) noexcept {
    if (state_id == 0) return;
    current_state_id_ = state_id;
    ++mutation_generation_;
}

void SceneRevisionState::mark_saved() noexcept {
    saved_state_id_ = current_state_id_;
}

bool SceneRevisionState::restore_snapshot(const Snapshot& snapshot) noexcept {
    if (snapshot.current_state_id == 0 || snapshot.saved_state_id == 0 ||
        snapshot.next_state_id == 0 ||
        snapshot.next_state_id <= snapshot.current_state_id ||
        snapshot.next_state_id <= snapshot.saved_state_id) {
        return false;
    }
    current_state_id_ = snapshot.current_state_id;
    saved_state_id_ = snapshot.saved_state_id;
    next_state_id_ = snapshot.next_state_id;
    mutation_generation_ = snapshot.mutation_generation;
    return true;
}

} // namespace sentwin::editor

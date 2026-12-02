#pragma once

namespace sentwin::editor {

struct ScenePickingCandidateState {
    bool active = true;
    bool hidden = false;
    bool runtime_detached = false;
    bool runtime_ready = true;
};

inline bool scene_picking_candidate_allowed(
    const ScenePickingCandidateState& state) {
    return state.active && !state.hidden &&
        !state.runtime_detached && state.runtime_ready;
}

} // namespace sentwin::editor

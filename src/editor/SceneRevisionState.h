#pragma once

#include <cstdint>

namespace sentwin::editor {

class SceneRevisionState {
public:
    using StateId = std::uint64_t;
    struct Snapshot {
        StateId current_state_id = 1;
        StateId saved_state_id = 1;
        StateId next_state_id = 2;
        std::uint64_t mutation_generation = 0;
    };
    void initialize_clean() noexcept;
    StateId record_command_mutation() noexcept;
    StateId record_external_mutation() noexcept;
    void restore_state(StateId state_id) noexcept;
    void mark_saved() noexcept;
    bool restore_snapshot(const Snapshot& snapshot) noexcept;
    Snapshot snapshot() const noexcept {
        return {current_state_id_, saved_state_id_, next_state_id_, mutation_generation_};
    }
    bool is_modified() const noexcept { return current_state_id_ != saved_state_id_; }
    StateId current_state_id() const noexcept { return current_state_id_; }
    StateId saved_state_id() const noexcept { return saved_state_id_; }
    StateId next_state_id() const noexcept { return next_state_id_; }
    std::uint64_t mutation_generation() const noexcept { return mutation_generation_; }
private:
    StateId allocate_state() noexcept;
    StateId current_state_id_ = 1;
    StateId saved_state_id_ = 1;
    StateId next_state_id_ = 2;
    std::uint64_t mutation_generation_ = 0;
};

} // namespace sentwin::editor

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace sentwin::editor {

enum class EditorPlayState : std::uint8_t {
    Edit,
    EnteringPlay,
    Playing,
    Paused,
    Stepping,
    ExitingPlay,
    RestoreFailed,
};

enum class EditorPlayTransition : std::uint8_t {
    RequestEnter,
    CompleteEnter,
    FailEnter,
    RequestPause,
    RequestResume,
    RequestStep,
    CompleteStep,
    RequestExit,
    CompleteExit,
    FailRestore,
    RetryRestore,
};

enum class EditorPlayRequestStatus : std::uint8_t {
    Success,
    NoChange,
    InvalidTransition,
    Failed,
};

struct EditorPlayRequestResult {
    EditorPlayRequestStatus status = EditorPlayRequestStatus::Success;
    EditorPlayState state = EditorPlayState::Edit;
    std::string diagnostic;

    bool success() const noexcept {
        return status == EditorPlayRequestStatus::Success;
    }
    bool no_change() const noexcept {
        return status == EditorPlayRequestStatus::NoChange;
    }
};

struct EditorPlayModeEvent {
    std::uint64_t sequence = 0;
    EditorPlayState previous_state = EditorPlayState::Edit;
    EditorPlayState state = EditorPlayState::Edit;
    EditorPlayTransition transition = EditorPlayTransition::RequestEnter;
    std::string diagnostic;
};

// Pure Editor Play state machine. External systems drive asynchronous work and
// report completion/failure through this API; the controller owns no Scene,
// Renderer, Asset, command, or UI object.
class EditorPlayModeController {
public:
    EditorPlayState state() const noexcept { return state_; }
    bool is_editing() const noexcept { return state_ == EditorPlayState::Edit; }
    bool is_playing() const noexcept {
        return state_ == EditorPlayState::Playing ||
            state_ == EditorPlayState::Paused ||
            state_ == EditorPlayState::Stepping;
    }
    bool is_transitioning() const noexcept {
        return state_ == EditorPlayState::EnteringPlay ||
            state_ == EditorPlayState::ExitingPlay;
    }
    const std::string& last_error() const noexcept { return last_error_; }
    std::uint64_t event_sequence() const noexcept { return event_sequence_; }

    EditorPlayRequestResult request_enter();
    EditorPlayRequestResult complete_enter();
    EditorPlayRequestResult fail_enter(std::string diagnostic);
    EditorPlayRequestResult request_pause();
    EditorPlayRequestResult request_resume();
    EditorPlayRequestResult request_step();
    EditorPlayRequestResult complete_step();
    EditorPlayRequestResult request_exit();
    EditorPlayRequestResult complete_exit();
    EditorPlayRequestResult fail_restore(std::string diagnostic);
    EditorPlayRequestResult retry_restore();
    void reset_for_lifecycle() noexcept;

    const std::vector<EditorPlayModeEvent>& events() const noexcept {
        return events_;
    }
    std::vector<EditorPlayModeEvent> take_events();
    void clear_events() noexcept { events_.clear(); }

    static const char* state_name(EditorPlayState state) noexcept;
    static const char* transition_name(EditorPlayTransition transition) noexcept;

private:
    EditorPlayRequestResult transition_to(
        EditorPlayState target,
        EditorPlayTransition transition,
        std::string diagnostic = {});
    EditorPlayRequestResult no_change(const char* diagnostic) const;
    EditorPlayRequestResult invalid(
        EditorPlayTransition transition,
        const char* expected) const;
    EditorPlayRequestResult failure(
        EditorPlayState target,
        EditorPlayTransition transition,
        std::string diagnostic);

    EditorPlayState state_ = EditorPlayState::Edit;
    std::string last_error_;
    std::uint64_t event_sequence_ = 0;
    std::vector<EditorPlayModeEvent> events_;
};

} // namespace sentwin::editor

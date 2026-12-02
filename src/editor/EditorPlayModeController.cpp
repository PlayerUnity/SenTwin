#include "EditorPlayModeController.h"

#include <utility>

namespace sentwin::editor {

namespace {

std::string invalid_transition_diagnostic(
    EditorPlayTransition transition,
    EditorPlayState current,
    const char* expected) {
    return std::string(EditorPlayModeController::transition_name(transition)) +
        " is invalid while state is " +
        EditorPlayModeController::state_name(current) +
        "; expected " + expected;
}

} // namespace

EditorPlayRequestResult EditorPlayModeController::request_enter() {
    if (state_ == EditorPlayState::EnteringPlay)
        return no_change("Enter Play is already in progress");
    if (state_ != EditorPlayState::Edit)
        return invalid(EditorPlayTransition::RequestEnter, "Edit");
    last_error_.clear();
    return transition_to(
        EditorPlayState::EnteringPlay, EditorPlayTransition::RequestEnter);
}

EditorPlayRequestResult EditorPlayModeController::complete_enter() {
    if (state_ == EditorPlayState::Playing)
        return no_change("Play Mode is already active");
    if (state_ != EditorPlayState::EnteringPlay)
        return invalid(
            EditorPlayTransition::CompleteEnter, "EnteringPlay");
    last_error_.clear();
    return transition_to(
        EditorPlayState::Playing, EditorPlayTransition::CompleteEnter);
}

EditorPlayRequestResult EditorPlayModeController::fail_enter(
    std::string diagnostic) {
    if (state_ != EditorPlayState::EnteringPlay)
        return invalid(EditorPlayTransition::FailEnter, "EnteringPlay");
    return failure(
        EditorPlayState::Edit, EditorPlayTransition::FailEnter,
        diagnostic.empty() ? "Enter Play failed" : std::move(diagnostic));
}

EditorPlayRequestResult EditorPlayModeController::request_pause() {
    if (state_ == EditorPlayState::Paused)
        return no_change("Play Mode is already paused");
    if (state_ != EditorPlayState::Playing)
        return invalid(EditorPlayTransition::RequestPause, "Playing");
    return transition_to(
        EditorPlayState::Paused, EditorPlayTransition::RequestPause);
}

EditorPlayRequestResult EditorPlayModeController::request_resume() {
    if (state_ == EditorPlayState::Playing)
        return no_change("Play Mode is already running");
    if (state_ != EditorPlayState::Paused)
        return invalid(EditorPlayTransition::RequestResume, "Paused");
    return transition_to(
        EditorPlayState::Playing, EditorPlayTransition::RequestResume);
}

EditorPlayRequestResult EditorPlayModeController::request_step() {
    if (state_ == EditorPlayState::Stepping)
        return no_change("A Play Mode step is already in progress");
    if (state_ != EditorPlayState::Paused)
        return invalid(EditorPlayTransition::RequestStep, "Paused");
    return transition_to(
        EditorPlayState::Stepping, EditorPlayTransition::RequestStep);
}

EditorPlayRequestResult EditorPlayModeController::complete_step() {
    if (state_ == EditorPlayState::Paused)
        return no_change("Play Mode is already paused after stepping");
    if (state_ != EditorPlayState::Stepping)
        return invalid(EditorPlayTransition::CompleteStep, "Stepping");
    return transition_to(
        EditorPlayState::Paused, EditorPlayTransition::CompleteStep);
}

EditorPlayRequestResult EditorPlayModeController::request_exit() {
    if (state_ == EditorPlayState::ExitingPlay)
        return no_change("Exit Play is already in progress");
    if (state_ != EditorPlayState::Playing &&
        state_ != EditorPlayState::Paused &&
        state_ != EditorPlayState::Stepping) {
        return invalid(
            EditorPlayTransition::RequestExit,
            "Playing, Paused, or Stepping");
    }
    return transition_to(
        EditorPlayState::ExitingPlay, EditorPlayTransition::RequestExit);
}

EditorPlayRequestResult EditorPlayModeController::complete_exit() {
    if (state_ == EditorPlayState::Edit)
        return no_change("Play Mode is already stopped");
    if (state_ != EditorPlayState::ExitingPlay)
        return invalid(EditorPlayTransition::CompleteExit, "ExitingPlay");
    last_error_.clear();
    return transition_to(
        EditorPlayState::Edit, EditorPlayTransition::CompleteExit);
}

EditorPlayRequestResult EditorPlayModeController::fail_restore(
    std::string diagnostic) {
    if (state_ == EditorPlayState::RestoreFailed)
        return no_change("Authoring Scene restore has already failed");
    if (state_ != EditorPlayState::ExitingPlay)
        return invalid(EditorPlayTransition::FailRestore, "ExitingPlay");
    return failure(EditorPlayState::RestoreFailed,
        EditorPlayTransition::FailRestore,
        diagnostic.empty() ? "Authoring Scene restore failed" :
                             std::move(diagnostic));
}

EditorPlayRequestResult EditorPlayModeController::retry_restore() {
    if (state_ == EditorPlayState::ExitingPlay)
        return no_change("Authoring Scene restore is already in progress");
    if (state_ != EditorPlayState::RestoreFailed)
        return invalid(EditorPlayTransition::RetryRestore, "RestoreFailed");
    return transition_to(
        EditorPlayState::ExitingPlay, EditorPlayTransition::RetryRestore);
}

void EditorPlayModeController::reset_for_lifecycle() noexcept {
    state_ = EditorPlayState::Edit;
    last_error_.clear();
}

std::vector<EditorPlayModeEvent> EditorPlayModeController::take_events() {
    std::vector<EditorPlayModeEvent> result = std::move(events_);
    events_.clear();
    return result;
}

EditorPlayRequestResult EditorPlayModeController::transition_to(
    EditorPlayState target,
    EditorPlayTransition transition,
    std::string diagnostic) {
    const EditorPlayState previous = state_;
    state_ = target;
    ++event_sequence_;
    if (event_sequence_ == 0) ++event_sequence_;
    events_.push_back({event_sequence_, previous, target, transition,
        diagnostic});
    return {EditorPlayRequestStatus::Success, state_,
        std::move(diagnostic)};
}

EditorPlayRequestResult EditorPlayModeController::no_change(
    const char* diagnostic) const {
    return {EditorPlayRequestStatus::NoChange, state_, diagnostic};
}

EditorPlayRequestResult EditorPlayModeController::invalid(
    EditorPlayTransition transition,
    const char* expected) const {
    return {EditorPlayRequestStatus::InvalidTransition, state_,
        invalid_transition_diagnostic(transition, state_, expected)};
}

EditorPlayRequestResult EditorPlayModeController::failure(
    EditorPlayState target,
    EditorPlayTransition transition,
    std::string diagnostic) {
    last_error_ = diagnostic;
    EditorPlayRequestResult result = transition_to(
        target, transition, diagnostic);
    result.status = EditorPlayRequestStatus::Failed;
    return result;
}

const char* EditorPlayModeController::state_name(
    EditorPlayState state) noexcept {
    switch (state) {
    case EditorPlayState::Edit: return "Edit";
    case EditorPlayState::EnteringPlay: return "EnteringPlay";
    case EditorPlayState::Playing: return "Playing";
    case EditorPlayState::Paused: return "Paused";
    case EditorPlayState::Stepping: return "Stepping";
    case EditorPlayState::ExitingPlay: return "ExitingPlay";
    case EditorPlayState::RestoreFailed: return "RestoreFailed";
    }
    return "Unknown";
}

const char* EditorPlayModeController::transition_name(
    EditorPlayTransition transition) noexcept {
    switch (transition) {
    case EditorPlayTransition::RequestEnter: return "RequestEnter";
    case EditorPlayTransition::CompleteEnter: return "CompleteEnter";
    case EditorPlayTransition::FailEnter: return "FailEnter";
    case EditorPlayTransition::RequestPause: return "RequestPause";
    case EditorPlayTransition::RequestResume: return "RequestResume";
    case EditorPlayTransition::RequestStep: return "RequestStep";
    case EditorPlayTransition::CompleteStep: return "CompleteStep";
    case EditorPlayTransition::RequestExit: return "RequestExit";
    case EditorPlayTransition::CompleteExit: return "CompleteExit";
    case EditorPlayTransition::FailRestore: return "FailRestore";
    case EditorPlayTransition::RetryRestore: return "RetryRestore";
    }
    return "Unknown";
}

} // namespace sentwin::editor

#include "editor/EditorPlayModeController.h"

#include <iostream>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

} // namespace

int main() {
    using namespace sentwin::editor;
    bool passed = true;

    EditorPlayModeController controller;
    passed &= require(controller.state() == EditorPlayState::Edit && controller.is_editing(),
        "Controller did not start in Edit");

    const auto invalid_pause = controller.request_pause();
    passed &= require(
        invalid_pause.status == EditorPlayRequestStatus::InvalidTransition &&
            invalid_pause.diagnostic.find("Edit") != std::string::npos &&
            controller.events().empty(),
        "Invalid Pause did not preserve state/event history or diagnostic");

    passed &= require(controller.request_enter().success() &&
            controller.state() == EditorPlayState::EnteringPlay && !controller.is_editing(),
        "Edit -> EnteringPlay failed");
    const std::uint64_t enter_sequence = controller.event_sequence();
    passed &= require(controller.request_enter().no_change() &&
            controller.event_sequence() == enter_sequence,
        "Repeated Enter was not idempotent");
    passed &= require(controller.complete_enter().success() &&
            controller.state() == EditorPlayState::Playing && !controller.is_editing(),
        "EnteringPlay -> Playing failed");
    passed &= require(controller.complete_enter().no_change(),
        "Repeated enter completion was not idempotent");

    passed &= require(controller.request_pause().success() &&
            controller.state() == EditorPlayState::Paused && !controller.is_editing(),
        "Playing -> Paused failed");
    passed &= require(controller.request_pause().no_change(),
        "Repeated Pause was not idempotent");
    passed &= require(controller.request_step().success() &&
            controller.state() == EditorPlayState::Stepping && !controller.is_editing(),
        "Paused -> Stepping failed");
    passed &= require(controller.request_step().no_change(),
        "Repeated Step was not idempotent");
    passed &= require(controller.complete_step().success() &&
            controller.state() == EditorPlayState::Paused,
        "Stepping -> Paused failed");
    passed &= require(controller.complete_step().no_change(),
        "Repeated step completion was not idempotent");
    passed &= require(controller.request_resume().success() &&
            controller.state() == EditorPlayState::Playing,
        "Paused -> Playing failed");
    passed &= require(controller.request_resume().no_change(),
        "Repeated Resume was not idempotent");

    passed &= require(controller.request_exit().success() &&
            controller.state() == EditorPlayState::ExitingPlay && !controller.is_editing(),
        "Playing -> ExitingPlay failed");
    const std::uint64_t exit_sequence = controller.event_sequence();
    passed &= require(controller.request_exit().no_change() &&
            controller.event_sequence() == exit_sequence,
        "Repeated Exit was not idempotent");
    const auto restore_failure = controller.fail_restore("snapshot corrupt");
    passed &= require(
        restore_failure.status == EditorPlayRequestStatus::Failed &&
            controller.state() == EditorPlayState::RestoreFailed &&
            !controller.is_editing() &&
            controller.last_error() == "snapshot corrupt",
        "Restore failure state/error was not retained");
    passed &= require(controller.fail_restore("ignored").no_change() &&
            controller.last_error() == "snapshot corrupt",
        "Repeated restore failure overwrote the original error");
    passed &= require(controller.retry_restore().success() &&
            controller.state() == EditorPlayState::ExitingPlay,
        "RestoreFailed -> ExitingPlay retry failed");
    passed &= require(controller.retry_restore().no_change(),
        "Repeated restore retry was not idempotent");
    passed &= require(controller.complete_exit().success() &&
            controller.state() == EditorPlayState::Edit && controller.is_editing() &&
            controller.last_error().empty(),
        "Successful restore did not return to clean Edit state");
    passed &= require(controller.complete_exit().no_change(),
        "Repeated exit completion was not idempotent");

    passed &= require(controller.request_enter().success(),
        "Second Enter request failed");
    const auto enter_failure = controller.fail_enter("preflight blocked");
    passed &= require(
        enter_failure.status == EditorPlayRequestStatus::Failed &&
            controller.state() == EditorPlayState::Edit && controller.is_editing() &&
            controller.last_error() == "preflight blocked",
        "Enter failure did not return safely to Edit");

    auto events = controller.take_events();
    passed &= require(!events.empty() && controller.events().empty(),
        "Event queue could not be consumed");
    for (std::size_t index = 1; index < events.size(); ++index) {
        passed &= require(events[index].sequence > events[index - 1].sequence,
            "Events do not have strictly increasing sequence IDs");
        passed &= require(
            events[index].previous_state == events[index - 1].state,
            "Event state chain is inconsistent");
    }
    passed &= require(
        events.back().transition == EditorPlayTransition::FailEnter &&
            events.back().diagnostic == "preflight blocked",
        "Failure event did not retain transition diagnostics");

    EditorPlayModeController step_exit;
    passed &= require(step_exit.request_enter().success() &&
            step_exit.complete_enter().success() &&
            step_exit.request_pause().success() &&
            step_exit.request_step().success() &&
            step_exit.request_exit().success() &&
            step_exit.state() == EditorPlayState::ExitingPlay,
        "Stop request was not accepted during Stepping");
    step_exit.reset_for_lifecycle();
    passed &= require(step_exit.state() == EditorPlayState::Edit &&
            step_exit.last_error().empty(),
        "Scene/Project lifecycle did not reset Play controller");

    return passed ? 0 : 1;
}

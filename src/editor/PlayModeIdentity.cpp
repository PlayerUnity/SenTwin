#include "PlayModeIdentity.h"

namespace sentwin::editor {

PlayIdentityTransitionResult PlayIdentityModel::begin_authoring_scope(
    SceneIdentity identity) noexcept {
    if (!identity.valid())
        return {PlayIdentityTransitionStatus::InvalidSceneIdentity};
    if (play_session_active())
        return {PlayIdentityTransitionStatus::PlaySessionAlreadyActive};

    scene_identity_ = std::move(identity);
    authoring_scope_generation_ = advance(authoring_scope_generation_);
    runtime_epoch_ = advance(runtime_epoch_);
    render_generation_ = advance(render_generation_);
    play_session_generation_ = {};
    exit_started_ = false;
    return {};
}

PlayIdentityTransitionResult PlayIdentityModel::begin_play_session() noexcept {
    if (!scene_identity_.valid() || !authoring_scope_generation_.valid())
        return {PlayIdentityTransitionStatus::InvalidSceneIdentity};
    if (play_session_active())
        return {PlayIdentityTransitionStatus::PlaySessionAlreadyActive};

    next_play_session_generation_ = advance(next_play_session_generation_);
    play_session_generation_ = next_play_session_generation_;
    runtime_epoch_ = advance(runtime_epoch_);
    render_generation_ = advance(render_generation_);
    exit_started_ = false;
    return {};
}

PlayIdentityTransitionResult PlayIdentityModel::cancel_enter_play() noexcept {
    if (!play_session_generation_.valid() || exit_started_)
        return {PlayIdentityTransitionStatus::PlaySessionInactive};
    play_session_generation_ = {};
    return {};
}

PlayIdentityTransitionResult PlayIdentityModel::begin_exit_play() noexcept {
    if (!play_session_active())
        return {PlayIdentityTransitionStatus::PlaySessionInactive};
    if (exit_started_)
        return {PlayIdentityTransitionStatus::ExitAlreadyStarted};

    runtime_epoch_ = advance(runtime_epoch_);
    exit_started_ = true;
    return {};
}

PlayIdentityTransitionResult
PlayIdentityModel::complete_authoring_restore() noexcept {
    if (!play_session_active())
        return {PlayIdentityTransitionStatus::PlaySessionInactive};
    if (!exit_started_)
        return {PlayIdentityTransitionStatus::ExitNotStarted};

    runtime_epoch_ = advance(runtime_epoch_);
    render_generation_ = advance(render_generation_);
    play_session_generation_ = {};
    exit_started_ = false;
    return {};
}

void PlayIdentityModel::abandon_runtime_session() noexcept {
    runtime_epoch_ = advance(runtime_epoch_);
    render_generation_ = advance(render_generation_);
    play_session_generation_ = {};
    exit_started_ = false;
}

PlayIdentityTransitionResult
PlayIdentityModel::advance_runtime_render() noexcept {
    if (!play_session_active() || exit_started_)
        return {PlayIdentityTransitionStatus::PlaySessionInactive};
    render_generation_ = advance(render_generation_);
    return {};
}

} // namespace sentwin::editor

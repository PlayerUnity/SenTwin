#include "RuntimeUiSession.h"

#include <utility>

namespace sentwin::runtime::ui {

UiSessionResult RuntimeUiSession::begin_authoring(UiScope scope) noexcept {
    if (!scope.valid_authoring() || scope.play_session_generation.valid() ||
        scope.runtime_epoch.valid())
        return {UiSessionResultCode::InvalidScope, "invalid authoring UI scope"};
    if (state_ != UiSessionState::Inactive)
        return {UiSessionResultCode::InvalidTransition, "UI session is already active"};
    scope_ = std::move(scope);
    state_ = UiSessionState::Authoring;
    ++generation_;
    return {};
}

UiSessionResult RuntimeUiSession::begin_play(UiScope scope) noexcept {
    if (state_ != UiSessionState::Authoring)
        return {UiSessionResultCode::InvalidTransition, "UI session is not authoring"};
    if (!scope.valid_runtime() || scope.project_uuid != scope_.project_uuid ||
        scope.scene_identity != scope_.scene_identity ||
        scope.authoring_generation != scope_.authoring_generation)
        return {UiSessionResultCode::InvalidScope, "Play UI scope differs from authoring"};
    scope_ = std::move(scope);
    state_ = UiSessionState::Playing;
    ++generation_;
    return {};
}

UiSessionResult RuntimeUiSession::pause() noexcept {
    if (state_ == UiSessionState::Paused)
        return {UiSessionResultCode::NoChange, "UI session already paused"};
    if (state_ != UiSessionState::Playing)
        return {UiSessionResultCode::InvalidTransition, "UI session is not playing"};
    state_ = UiSessionState::Paused;
    return {};
}

UiSessionResult RuntimeUiSession::resume() noexcept {
    if (state_ == UiSessionState::Playing)
        return {UiSessionResultCode::NoChange, "UI session already playing"};
    if (state_ != UiSessionState::Paused)
        return {UiSessionResultCode::InvalidTransition, "UI session is not paused"};
    state_ = UiSessionState::Playing;
    return {};
}

UiSessionResult RuntimeUiSession::begin_stop() noexcept {
    if (state_ == UiSessionState::ExitingPlay)
        return {UiSessionResultCode::NoChange, "UI session already stopping"};
    if (state_ != UiSessionState::Playing && state_ != UiSessionState::Paused)
        return {UiSessionResultCode::InvalidTransition, "UI session is not in Play"};
    state_ = UiSessionState::ExitingPlay;
    ++generation_; // Reject in-flight runtime UI/asset results immediately.
    return {};
}

UiSessionResult RuntimeUiSession::finish_stop(UiScope authoring_scope) noexcept {
    if (state_ != UiSessionState::ExitingPlay)
        return {UiSessionResultCode::InvalidTransition, "UI session is not stopping"};
    if (!authoring_scope.valid_authoring() ||
        authoring_scope.play_session_generation.valid() ||
        authoring_scope.runtime_epoch.valid() ||
        authoring_scope.project_uuid != scope_.project_uuid ||
        authoring_scope.scene_identity != scope_.scene_identity ||
        authoring_scope.authoring_generation != scope_.authoring_generation)
        return {UiSessionResultCode::InvalidScope, "restored authoring UI scope differs"};
    scope_ = std::move(authoring_scope);
    state_ = UiSessionState::Authoring;
    ++generation_;
    return {};
}

void RuntimeUiSession::invalidate() noexcept {
    scope_ = {};
    state_ = UiSessionState::Inactive;
    ++generation_;
}

void RuntimeUiSession::invalidate_derived_cache() noexcept { ++generation_; }

bool RuntimeUiSession::accepts(const UiScope& scope) const noexcept {
    return state_ != UiSessionState::Inactive &&
        state_ != UiSessionState::ExitingPlay && scope_ == scope;
}

UiSessionResult RuntimeUiSession::validate_async_result(
    const UiAsyncRequestIdentity& result,
    const GameObjectId& current_owner,
    std::string_view current_asset_uuid,
    std::uint64_t current_asset_generation,
    std::uint64_t current_request_generation) const noexcept {
    if (!(accepts(result.scope) && result.ui_generation == generation_ &&
        result.game_object_id.valid() && result.game_object_id == current_owner &&
        !result.asset_uuid.empty() && result.asset_generation != 0 &&
        result.request_generation != 0 &&
        result.asset_uuid == current_asset_uuid &&
        result.asset_generation == current_asset_generation &&
        result.request_generation == current_request_generation))
        return {UiSessionResultCode::AsyncResultExpired,
            "UI scope, owner, asset or request generation expired"};
    return {};
}

bool RuntimeUiSession::accepts_async_result(const UiAsyncRequestIdentity& result,
    const GameObjectId& current_owner,
    std::string_view current_asset_uuid,
    std::uint64_t current_asset_generation,
    std::uint64_t current_request_generation) const noexcept {
    return validate_async_result(result, current_owner, current_asset_uuid,
        current_asset_generation, current_request_generation).success();
}

} // namespace sentwin::runtime::ui

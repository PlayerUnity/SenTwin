#pragma once

#include "RuntimeUiTypes.h"

#include <cstdint>
#include <string_view>

namespace sentwin::runtime::ui {

enum class UiSessionState : std::uint8_t {
    Inactive, Authoring, Playing, Paused, ExitingPlay
};
enum class UiSessionResultCode : std::uint8_t {
    Success, NoChange, InvalidScope, InvalidTransition, AsyncResultExpired
};
struct UiSessionResult {
    UiSessionResultCode code = UiSessionResultCode::Success;
    std::string_view diagnostic;
    bool success() const noexcept { return code == UiSessionResultCode::Success; }
};

// Identity/derived-cache lifecycle only. It never ticks a Scene, draws, handles
// input, creates GPU resources, or changes SceneRevisionState/Undo history.
class RuntimeUiSession {
public:
    UiSessionResult begin_authoring(UiScope scope) noexcept;
    UiSessionResult begin_play(UiScope scope) noexcept;
    UiSessionResult pause() noexcept;
    UiSessionResult resume() noexcept;
    UiSessionResult begin_stop() noexcept;
    UiSessionResult finish_stop(UiScope authoring_scope) noexcept;
    void invalidate() noexcept;
    void invalidate_derived_cache() noexcept;

    bool accepts(const UiScope& scope) const noexcept;
    UiSessionResult validate_async_result(const UiAsyncRequestIdentity& result,
        const GameObjectId& current_owner,
        std::string_view current_asset_uuid,
        std::uint64_t current_asset_generation,
        std::uint64_t current_request_generation) const noexcept;
    bool accepts_async_result(const UiAsyncRequestIdentity& result,
        const GameObjectId& current_owner,
        std::string_view current_asset_uuid,
        std::uint64_t current_asset_generation,
        std::uint64_t current_request_generation) const noexcept;
    UiSessionState state() const noexcept { return state_; }
    const UiScope& scope() const noexcept { return scope_; }
    std::uint64_t generation() const noexcept { return generation_; }

private:
    UiScope scope_;
    UiSessionState state_ = UiSessionState::Inactive;
    std::uint64_t generation_ = 1;
};

} // namespace sentwin::runtime::ui
